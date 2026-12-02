#include "board_display.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_config.h"

#define TAG "board_lcd"

/* The JD9853 is not in ESP-IDF, so its vendor init runs after the generic ST7789
 * init. The sequence is the one Waveshare and Arduino_GFX use. Window and MADCTL
 * are owned by the esp_lcd driver, so they are not in this table. */
typedef struct {
    uint8_t cmd;
    uint8_t len;
    uint8_t data[32];
    uint16_t wait_ms;
} lcd_cmd_t;

static const lcd_cmd_t s_jd9853_init[] = {
    {0x11, 0, {0}, 120},
    {0xDF, 2, {0x98, 0x53}, 0},
    {0xB2, 1, {0x23}, 0},
    {0xB7, 4, {0x00, 0x47, 0x00, 0x6F}, 0},
    {0xBB, 6, {0x1C, 0x1A, 0x55, 0x73, 0x63, 0xF0}, 0},
    {0xC0, 2, {0x44, 0xA4}, 0},
    {0xC1, 1, {0x16}, 0},
    {0xC3, 8, {0x7D, 0x07, 0x14, 0x06, 0xCF, 0x71, 0x72, 0x77}, 0},
    {0xC4, 12, {0x00, 0x00, 0xA0, 0x79, 0x0B, 0x0A, 0x16, 0x79, 0x0B, 0x0A, 0x16, 0x82}, 0},
    {0xC8, 32, {0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00,
                0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00}, 0},
    {0xD0, 5, {0x04, 0x06, 0x6B, 0x0F, 0x00}, 0},
    {0xD7, 2, {0x00, 0x30}, 0},
    {0xE6, 1, {0x14}, 0},
    {0xDE, 1, {0x01}, 0},
    {0xB7, 5, {0x03, 0x13, 0xEF, 0x35, 0x35}, 0},
    {0xC1, 3, {0x14, 0x15, 0xC0}, 0},
    {0xC2, 2, {0x06, 0x3A}, 0},
    {0xC4, 2, {0x72, 0x12}, 0},
    {0xBE, 1, {0x00}, 0},
    {0xDE, 1, {0x02}, 0},
    {0xE5, 3, {0x00, 0x02, 0x00}, 0},
    {0xE5, 3, {0x01, 0x02, 0x00}, 0},
    {0xDE, 1, {0x00}, 0},
    {0x35, 1, {0x00}, 0},
    {0x3A, 1, {0x05}, 0},
    {0xDE, 1, {0x02}, 0},
    {0xE5, 3, {0x00, 0x02, 0x00}, 0},
    {0xDE, 1, {0x00}, 0},
    {0x21, 0, {0}, 10},
    {0x29, 0, {0}, 0},
};

static esp_err_t send_jd9853_init(esp_lcd_panel_io_handle_t io)
{
    for (size_t i = 0; i < sizeof(s_jd9853_init) / sizeof(s_jd9853_init[0]); i++) {
        const lcd_cmd_t *c = &s_jd9853_init[i];
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(io, c->cmd, c->len ? c->data : NULL, c->len),
                            TAG, "init command 0x%02X failed", c->cmd);
        if (c->wait_ms) {
            vTaskDelay(pdMS_TO_TICKS(c->wait_ms));
        }
    }
    return ESP_OK;
}

esp_err_t board_display_init(lv_display_t **disp_out)
{
    gpio_config_t sd_cs = {
        .pin_bit_mask = 1ULL << PIN_SD_CS,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&sd_cs), TAG, "SD CS pin");
    gpio_set_level(PIN_SD_CS, 1);

    spi_bus_config_t bus_cfg = {
        .sclk_io_num = PIN_LCD_SCLK,
        .mosi_io_num = PIN_LCD_MOSI,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_H_RES * LVGL_BUF_ROWS * 2,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO), TAG, "SPI bus");

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = PIN_LCD_CS,
        .dc_gpio_num = PIN_LCD_DC,
        .spi_mode = 0,
        .pclk_hz = LCD_SPI_HZ,
        .trans_queue_depth = 10,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    esp_lcd_panel_io_handle_t io = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &io),
                        TAG, "panel IO");

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_BGR ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    esp_lcd_panel_handle_t panel = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_st7789(io, &panel_cfg, &panel), TAG, "panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "panel reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "panel init");
    ESP_RETURN_ON_ERROR(send_jd9853_init(io), TAG, "JD9853 init");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_set_gap(panel, LCD_X_OFFSET, 0), TAG, "panel gap");

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port_cfg), TAG, "LVGL port");

    /* Rotation tells the port the panel is already mirrored 180 degrees, so it
     * does not reset the orientation to its default. */
    lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = LCD_H_RES * LVGL_BUF_ROWS,
        .double_buffer = false,
        .hres = LCD_H_RES,
        .vres = LCD_V_RES,
        .rotation = {
            .swap_xy = false,
            .mirror_x = true,
            .mirror_y = true,
        },
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma = true,
            .swap_bytes = true,
        },
    };
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "lvgl_port_add_disp failed");
        return ESP_FAIL;
    }
    *disp_out = disp;

    gpio_config_t bl = {
        .pin_bit_mask = 1ULL << PIN_LCD_BL,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&bl), TAG, "backlight pin");
    gpio_set_level(PIN_LCD_BL, 1);
    return ESP_OK;
}
