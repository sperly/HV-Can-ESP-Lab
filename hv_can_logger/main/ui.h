#pragma once

#include "can_types.h"

/* Builds the screens. Call with the LVGL lock held. */
void ui_init(const can_config_t *cfg);
