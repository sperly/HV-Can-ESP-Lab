#pragma once

#include "esp_err.h"
#include "lvgl.h"

/* Brings up the SPI panel, backlight and LVGL display. Turns the backlight on last. */
esp_err_t board_display_init(lv_display_t **disp_out);
