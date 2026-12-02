#pragma once

#include "esp_err.h"
#include "lvgl.h"

/* Creates the I2C bus and resets the AXS5106L. */
esp_err_t board_touch_init(void);

/* Registers the touch input with LVGL. Call with the LVGL lock held. */
esp_err_t board_touch_register(lv_display_t *disp);
