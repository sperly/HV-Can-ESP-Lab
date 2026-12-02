#include "board_touch.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_config.h"

#define TAG "board_touch"
#define REG_TOUCH_REPORT 0x01

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;

/* The AXS5106L report is 6 bytes from register 0x01: gesture, point count,
 * X high, X low, Y high, Y low. The address write and the read are separate
 * transactions because the chip does not accept a repeated start. */
static bool touch_read_raw(uint16_t *x, uint16_t *y)
{
    if (!s_dev) {
        return false;
    }
    uint8_t reg = REG_TOUCH_REPORT;
    uint8_t buf[6] = {0};
    if (i2c_master_transmit(s_dev, &reg, 1, 10) != ESP_OK) {
        return false;
    }
    esp_rom_delay_us(100);
    if (i2c_master_receive(s_dev, buf, sizeof(buf), 10) != ESP_OK) {
        return false;
    }
    if ((buf[1] & 0x0F) != 1) {
        return false;
    }
    *x = (uint16_t)(((buf[2] & 0x0F) << 8) | buf[3]);
    *y = (uint16_t)(((buf[4] & 0x0F) << 8) | buf[5]);
    return true;
}

/* Maps raw controller coordinates to the LVGL portrait space (172x320). */
static void map_touch(uint16_t rx, uint16_t ry, lv_coord_t *out_x, lv_coord_t *out_y)
{
    int32_t x = rx;
    int32_t y = ry;
#if TOUCH_SWAP_XY
    int32_t t = x;
    x = y;
    y = t;
#endif
    if (x < 0) x = 0;
    if (x > LCD_H_RES - 1) x = LCD_H_RES - 1;
    if (y < 0) y = 0;
    if (y > LCD_V_RES - 1) y = LCD_V_RES - 1;
#if TOUCH_MIRROR_X
    x = (LCD_H_RES - 1) - x;
#endif
#if TOUCH_MIRROR_Y
    y = (LCD_V_RES - 1) - y;
#endif
    *out_x = (lv_coord_t)x;
    *out_y = (lv_coord_t)y;
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    uint16_t rx = 0;
    uint16_t ry = 0;
    if (touch_read_raw(&rx, &ry)) {
        lv_coord_t x;
        lv_coord_t y;
        map_touch(rx, ry, &x, &y);
        data->point.x = x;
        data->point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

esp_err_t board_touch_init(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_TOUCH_SDA,
        .scl_io_num = PIN_TOUCH_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = 1,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_bus), TAG, "I2C bus");

    gpio_config_t rst = {
        .pin_bit_mask = 1ULL << PIN_TOUCH_RST,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&rst), TAG, "touch reset pin");
    gpio_set_level(PIN_TOUCH_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_TOUCH_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(100));

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TOUCH_I2C_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev), TAG, "touch device");

    if (i2c_master_probe(s_bus, TOUCH_I2C_ADDR, 50) != ESP_OK) {
        ESP_LOGW(TAG, "no touch controller answering at 0x%02X", TOUCH_I2C_ADDR);
    }
    return ESP_OK;
}

esp_err_t board_touch_register(lv_display_t *disp)
{
    lv_indev_t *indev = lv_indev_create();
    if (!indev) {
        return ESP_ERR_NO_MEM;
    }
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(indev, disp);
    lv_indev_set_read_cb(indev, touch_read_cb);
    return ESP_OK;
}
