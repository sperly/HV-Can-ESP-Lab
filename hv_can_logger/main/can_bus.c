#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "app_config.h"
#include "can_bus.h"
#include "can_filter.h"
#include "clock.h"

#define TAG "can_bus"

static const uint32_t can_bitrate_hz[CAN_BITRATE_COUNT] = {125000, 250000, 500000, 1000000};

typedef enum {
    EV_RX,
    EV_TX,
    EV_CONFIG,
} can_ev_type_t;

typedef struct {
    can_ev_type_t type;
    union {
        can_frame_t frame;
        can_config_t config;
    } u;
} can_event_t;

typedef struct {
    twai_frame_t frame;
    uint8_t buf[8];
} tx_slot_t;

/* Shared between the CAN task, ISRs and the UI. */
static QueueHandle_t s_evq;
static SemaphoreHandle_t s_lock;
static tx_slot_t s_tx_slots[CAN_TX_SLOTS];
static atomic_bool s_slot_busy[CAN_TX_SLOTS];
static atomic_bool s_tx_ok = true;
static atomic_uint s_drops;

/* CAN task only. */
static twai_node_handle_t s_node;
static can_config_t s_applied;
static twai_mask_filter_config_t s_hw;
static bool s_recovering;

/* Guarded by s_lock. */
static bool s_running;
static twai_error_state_t s_state = TWAI_ERROR_ACTIVE;
static uint32_t s_rx;
static uint32_t s_tx;
static can_frame_t s_ring[CAN_LOG_RING];
static uint32_t s_ring_head;

static void print_frame(const can_frame_t *f)
{
    char ts[40];
    char line[128];
    clock_format_full(f->timestamp_us, ts, sizeof(ts));
    size_t n = (size_t)snprintf(line, sizeof(line), "(%s) %s %0*lX [%u]",
                                ts, f->tx ? "TX" : "RX", f->ext ? 8 : 3, (unsigned long)f->id, f->dlc);
    if (f->rtr) {
        n += (size_t)snprintf(line + n, sizeof(line) - n, " RTR");
    } else {
        for (uint8_t i = 0; i < f->dlc && i < 8; i++) {
            n += (size_t)snprintf(line + n, sizeof(line) - n, " %02X", f->data[i]);
        }
    }
    printf("%s\n", line);
}

static void ring_push(const can_frame_t *f)
{
    s_ring[s_ring_head % CAN_LOG_RING] = *f;
    s_ring_head++;
}

static bool hw_equal(const twai_mask_filter_config_t *a, const twai_mask_filter_config_t *b)
{
    return a->id == b->id && a->mask == b->mask && a->is_ext == b->is_ext;
}

static void set_running(bool running)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_running = running;
    xSemaphoreGive(s_lock);
}

static bool IRAM_ATTR on_rx_done(twai_node_handle_t handle, const twai_rx_done_event_data_t *edata, void *user_ctx)
{
    (void)edata;
    (void)user_ctx;

    uint8_t buf[8] = {0};
    twai_frame_t rx = {
        .buffer = buf,
        .buffer_len = sizeof(buf),
    };
    if (twai_node_receive_from_isr(handle, &rx) != ESP_OK) {
        return false;
    }

    /* The C6 classic TWAI driver does not fill header.timestamp, so take the time here. */
    can_event_t ev = {.type = EV_RX};
    ev.u.frame.timestamp_us = (uint64_t)esp_timer_get_time();
    ev.u.frame.id = rx.header.id;
    ev.u.frame.dlc = rx.header.dlc > 8 ? 8 : (uint8_t)rx.header.dlc;
    ev.u.frame.ext = rx.header.ide;
    ev.u.frame.rtr = rx.header.rtr;
    memcpy(ev.u.frame.data, buf, sizeof(buf));

    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(s_evq, &ev, &woken) != pdTRUE) {
        atomic_fetch_add(&s_drops, 1);
    }
    return woken == pdTRUE;
}

static bool IRAM_ATTR on_tx_done(twai_node_handle_t handle, const twai_tx_done_event_data_t *edata, void *user_ctx)
{
    (void)handle;
    (void)user_ctx;

    atomic_store(&s_tx_ok, edata->is_tx_success);
    for (int i = 0; i < CAN_TX_SLOTS; i++) {
        if (edata->done_tx_frame == &s_tx_slots[i].frame) {
            atomic_store(&s_slot_busy[i], false);
        }
    }
    return false;
}

static esp_err_t node_open(const can_config_t *cfg)
{
    twai_onchip_node_config_t node_cfg = {
        .io_cfg = {
            .tx = PIN_TWAI_TX,
            .rx = PIN_TWAI_RX,
            .quanta_clk_out = GPIO_NUM_NC,
            .bus_off_indicator = GPIO_NUM_NC,
        },
        .bit_timing = {
            .bitrate = can_bitrate_hz[cfg->bitrate_idx],
        },
        .fail_retry_cnt = 3,
        .tx_queue_depth = CAN_TX_SLOTS,
    };

    twai_node_handle_t node = NULL;
    ESP_RETURN_ON_ERROR(twai_new_node_onchip(&node_cfg, &node), TAG, "create TWAI node failed");

    s_hw = can_filter_hw_config(cfg);
    esp_err_t err = twai_node_config_mask_filter(node, 0, &s_hw);
    if (err == ESP_OK) {
        twai_event_callbacks_t cbs = {
            .on_rx_done = on_rx_done,
            .on_tx_done = on_tx_done,
        };
        err = twai_node_register_event_callbacks(node, &cbs, NULL);
    }
    if (err == ESP_OK) {
        err = twai_node_enable(node);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TWAI node setup failed: %s", esp_err_to_name(err));
        twai_node_delete(node);
        return err;
    }

    s_node = node;
    return ESP_OK;
}

static void node_close(void)
{
    if (!s_node) {
        return;
    }
    twai_node_transmit_wait_all_done(s_node, 100);
    if (twai_node_disable(s_node) != ESP_OK) {
        ESP_LOGW(TAG, "node did not disable cleanly");
    }
    if (twai_node_delete(s_node) != ESP_OK) {
        ESP_LOGW(TAG, "node delete failed");
    }
    s_node = NULL;
}

/* Changes the hardware filter only when it differs. This restarts the node briefly. */
static void filter_apply(const can_config_t *cfg)
{
    twai_mask_filter_config_t hw = can_filter_hw_config(cfg);
    if (hw_equal(&hw, &s_hw)) {
        return;
    }
    if (twai_node_disable(s_node) != ESP_OK) {
        ESP_LOGW(TAG, "cannot stop node for filter change");
        return;
    }
    if (twai_node_config_mask_filter(s_node, 0, &hw) == ESP_OK) {
        s_hw = hw;
    } else {
        ESP_LOGE(TAG, "hardware filter update failed, keeping previous filter");
    }
    if (twai_node_enable(s_node) != ESP_OK) {
        ESP_LOGE(TAG, "node failed to restart after filter change");
    }
}

static void handle_rx(const can_frame_t *f)
{
    bool shown = can_filter_accepts(&s_applied, f);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_rx++;
    if (shown) {
        ring_push(f);
    }
    xSemaphoreGive(s_lock);

    if (shown) {
        print_frame(f);
    }
}

static void handle_tx(const can_frame_t *req)
{
    if (!s_node || req->dlc > 8) {
        return;
    }

    int slot = -1;
    for (int i = 0; i < CAN_TX_SLOTS; i++) {
        if (!atomic_load(&s_slot_busy[i])) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        atomic_store(&s_tx_ok, false);
        return;
    }

    tx_slot_t *s = &s_tx_slots[slot];
    memset(s, 0, sizeof(*s));
    s->frame.header.id = req->id;
    s->frame.header.ide = req->ext;
    s->frame.header.rtr = req->rtr;
    s->frame.header.dlc = req->dlc;
    s->frame.buffer = s->buf;
    s->frame.buffer_len = req->rtr ? 0 : req->dlc;
    if (!req->rtr) {
        memcpy(s->buf, req->data, req->dlc);
    }

    atomic_store(&s_slot_busy[slot], true);
    if (twai_node_transmit(s_node, &s->frame, 0) != ESP_OK) {
        atomic_store(&s_slot_busy[slot], false);
        atomic_store(&s_tx_ok, false);
        return;
    }

    can_frame_t f = *req;
    f.tx = true;
    f.timestamp_us = (uint64_t)esp_timer_get_time();

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_tx++;
    ring_push(&f);
    xSemaphoreGive(s_lock);

    print_frame(&f);
}

static void handle_config(const can_config_t *cfg)
{
    bool bitrate_changed = cfg->bitrate_idx != s_applied.bitrate_idx;
    s_applied = *cfg;

    if (bitrate_changed) {
        node_close();
        esp_err_t err = node_open(&s_applied);
        set_running(err == ESP_OK);
        return;
    }
    if (s_node) {
        filter_apply(&s_applied);
    }
}

static void poll_status(void)
{
    if (!s_node) {
        return;
    }
    twai_node_status_t st;
    if (twai_node_get_info(s_node, &st, NULL) != ESP_OK) {
        return;
    }

    if (st.state == TWAI_ERROR_BUS_OFF) {
        if (!s_recovering && twai_node_recover(s_node) == ESP_OK) {
            s_recovering = true;
        }
    } else {
        s_recovering = false;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = st.state;
    xSemaphoreGive(s_lock);
}

static void can_task(void *arg)
{
    (void)arg;

    esp_err_t err = node_open(&s_applied);
    set_running(err == ESP_OK);

    TickType_t last_poll = xTaskGetTickCount();
    for (;;) {
        can_event_t ev;
        if (xQueueReceive(s_evq, &ev, pdMS_TO_TICKS(50)) == pdTRUE) {
            switch (ev.type) {
            case EV_RX:
                handle_rx(&ev.u.frame);
                break;
            case EV_TX:
                handle_tx(&ev.u.frame);
                break;
            case EV_CONFIG:
                handle_config(&ev.u.config);
                break;
            }
        }
        if (xTaskGetTickCount() - last_poll >= pdMS_TO_TICKS(200)) {
            last_poll = xTaskGetTickCount();
            poll_status();
        }
    }
}

esp_err_t can_bus_start(const can_config_t *initial)
{
    s_evq = xQueueCreate(CAN_EVENT_DEPTH, sizeof(can_event_t));
    s_lock = xSemaphoreCreateMutex();
    if (!s_evq || !s_lock) {
        return ESP_ERR_NO_MEM;
    }
    s_applied = *initial;

    BaseType_t ok = xTaskCreate(can_task, "can", 4096, NULL, 5, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void can_bus_apply_config(const can_config_t *cfg)
{
    can_event_t ev = {.type = EV_CONFIG, .u.config = *cfg};
    if (xQueueSend(s_evq, &ev, pdMS_TO_TICKS(100)) != pdTRUE) {
        ESP_LOGW(TAG, "config queue full, change not applied");
    }
}

bool can_bus_send(const can_frame_t *frame)
{
    can_event_t ev = {.type = EV_TX, .u.frame = *frame};
    return xQueueSend(s_evq, &ev, 0) == pdTRUE;
}

void can_bus_get_status(can_status_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool running = s_running;
    twai_error_state_t state = s_state;
    out->rx = s_rx;
    out->tx = s_tx;
    xSemaphoreGive(s_lock);

    out->drops = atomic_load(&s_drops);
    bool tx_ok = atomic_load(&s_tx_ok);

    if (!running || state == TWAI_ERROR_BUS_OFF) {
        out->health = CAN_HEALTH_OFF;
    } else if (state != TWAI_ERROR_ACTIVE || !tx_ok) {
        out->health = CAN_HEALTH_WARN;
    } else {
        out->health = CAN_HEALTH_OK;
    }
}

size_t can_bus_snapshot(can_frame_t *out, size_t max, uint32_t *version)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    size_t count = s_ring_head < CAN_LOG_RING ? s_ring_head : CAN_LOG_RING;
    if (count > max) {
        count = max;
    }
    for (size_t i = 0; i < count; i++) {
        out[i] = s_ring[(s_ring_head - 1 - i) % CAN_LOG_RING];
    }
    if (version) {
        *version = s_ring_head;
    }
    xSemaphoreGive(s_lock);
    return count;
}
