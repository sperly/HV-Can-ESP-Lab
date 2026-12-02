#include "esp_err.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"
#include "nvs_flash.h"

#include "board_display.h"
#include "board_touch.h"
#include "can_bus.h"
#include "can_types.h"
#include "settings.h"
#include "ui.h"

#define TAG "app"

static void nvs_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void app_main(void)
{
    nvs_init();

    can_config_t cfg;
    ESP_ERROR_CHECK(settings_load(&cfg));
    ESP_ERROR_CHECK(can_bus_start(&cfg));

    ESP_ERROR_CHECK(board_touch_init());

    lv_display_t *disp = NULL;
    ESP_ERROR_CHECK(board_display_init(&disp));

    lvgl_port_lock(0);
    ESP_ERROR_CHECK(board_touch_register(disp));
    ui_init(&cfg);
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    ESP_LOGI(TAG, "LVGL pool: %u of %u bytes used (peak %u%%)",
             (unsigned)(mon.total_size - mon.free_size), (unsigned)mon.total_size,
             (unsigned)mon.max_used * 100u / (unsigned)mon.total_size);
    lvgl_port_unlock();

    ESP_LOGI(TAG, "ready");
}
