/*
 * Sends a rising counter on CAN ID 1337 once a second and prints every
 * frame on the USB serial port.
 *
 * GPIO6 is TX, GPIO5 is RX, 500 kbit/s. The payload is a little-endian
 * uint32. Another node has to acknowledge frames, otherwise each send
 * fails and the controller recovers from bus-off on its own.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_twai.h"
#include "esp_twai_onchip.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TWAI_TX_PIN   GPIO_NUM_6
#define TWAI_RX_PIN   GPIO_NUM_5
#define TWAI_BITRATE  500000
#define FRAME_ID      1337
#define LOG_LEN       16

typedef struct {
    uint32_t id;
    uint8_t data[8];
    uint8_t dlc;
    bool ext;
    bool rtr;
    bool tx;
    bool ok;
} log_item_t;

static twai_node_handle_t s_node;
static uint8_t s_tx_data[4];
static twai_frame_t s_tx_frame;
static volatile bool s_tx_busy;
static bool s_recovering;

static log_item_t s_log[LOG_LEN];
static volatile uint8_t s_head;
static volatile uint8_t s_tail;

static void log_push(const log_item_t *item)
{
    uint8_t next = (uint8_t)((s_head + 1) % LOG_LEN);
    if (next == s_tail) {
        return;
    }
    s_log[s_head] = *item;
    s_head = next;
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

    log_item_t item = {
        .id = rx.header.id,
        .dlc = rx.header.dlc > 8 ? 8 : (uint8_t)rx.header.dlc,
        .ext = rx.header.ide,
        .rtr = rx.header.rtr,
    };
    for (uint8_t i = 0; i < item.dlc; i++) {
        item.data[i] = buf[i];
    }
    log_push(&item);
    return false;
}

static bool IRAM_ATTR on_tx_done(twai_node_handle_t handle, const twai_tx_done_event_data_t *edata, void *user_ctx)
{
    (void)handle;
    (void)user_ctx;

    log_item_t item = {
        .id = FRAME_ID,
        .dlc = 4,
        .tx = true,
        .ok = edata->is_tx_success,
    };
    for (uint8_t i = 0; i < 4; i++) {
        item.data[i] = s_tx_data[i];
    }
    log_push(&item);
    s_tx_busy = false;
    return false;
}

static void print_logs(void)
{
    while (s_tail != s_head) {
        log_item_t item = s_log[s_tail];
        s_tail = (uint8_t)((s_tail + 1) % LOG_LEN);

        printf("%s %lu [%u]", item.tx ? "TX" : "RX", (unsigned long)item.id, item.dlc);
        if (item.ext) {
            printf(" EXT");
        }
        if (item.rtr) {
            printf(" RTR");
        } else {
            for (uint8_t i = 0; i < item.dlc; i++) {
                printf(" %02X", item.data[i]);
            }
        }
        if (item.tx && !item.ok) {
            printf(" failed");
        }
        printf("\n");
    }
}

static void recover_if_bus_off(void)
{
    twai_node_status_t status;
    if (twai_node_get_info(s_node, &status, NULL) != ESP_OK) {
        return;
    }
    if (status.state == TWAI_ERROR_BUS_OFF) {
        if (!s_recovering && twai_node_recover(s_node) == ESP_OK) {
            s_recovering = true;
            printf("bus-off, recovering\n");
        }
    } else {
        s_recovering = false;
    }
}

static void send_counter(uint32_t counter)
{
    if (s_tx_busy) {
        printf("TX %u still in flight\n", FRAME_ID);
        return;
    }

    s_tx_data[0] = (uint8_t)counter;
    s_tx_data[1] = (uint8_t)(counter >> 8);
    s_tx_data[2] = (uint8_t)(counter >> 16);
    s_tx_data[3] = (uint8_t)(counter >> 24);

    s_tx_frame = (twai_frame_t){
        .header = {
            .id = FRAME_ID,
            .dlc = 4,
        },
        .buffer = s_tx_data,
        .buffer_len = sizeof(s_tx_data),
    };

    s_tx_busy = true;
    if (twai_node_transmit(s_node, &s_tx_frame, 0) != ESP_OK) {
        s_tx_busy = false;
        printf("TX %u rejected\n", FRAME_ID);
    }
}

static void start_can(void)
{
    twai_onchip_node_config_t node_cfg = {
        .io_cfg = {
            .tx = TWAI_TX_PIN,
            .rx = TWAI_RX_PIN,
            .quanta_clk_out = GPIO_NUM_NC,
            .bus_off_indicator = GPIO_NUM_NC,
        },
        .bit_timing = {
            .bitrate = TWAI_BITRATE,
            .sp_permill = 875, /* match the can0 adapter (sample point 0.875) */
        },
        .fail_retry_cnt = 3,
        .tx_queue_depth = 1,
    };
    ESP_ERROR_CHECK(twai_new_node_onchip(&node_cfg, &s_node));

    twai_mask_filter_config_t accept_all = {0};
    ESP_ERROR_CHECK(twai_node_config_mask_filter(s_node, 0, &accept_all));

    twai_event_callbacks_t callbacks = {
        .on_rx_done = on_rx_done,
        .on_tx_done = on_tx_done,
    };
    ESP_ERROR_CHECK(twai_node_register_event_callbacks(s_node, &callbacks, NULL));
    ESP_ERROR_CHECK(twai_node_enable(s_node));
    printf("CAN up, %u kbit/s, sending id %u\n", TWAI_BITRATE / 1000, FRAME_ID);
}

void app_main(void)
{
    start_can();

    uint32_t counter = 0;
    int waited_ms = 1000;
    while (true) {
        print_logs();
        if (waited_ms >= 1000) {
            waited_ms = 0;
            recover_if_bus_off();
            send_counter(counter++);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
        waited_ms += 50;
    }
}
