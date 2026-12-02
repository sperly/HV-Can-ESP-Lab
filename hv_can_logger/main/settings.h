#pragma once

#include "esp_err.h"

#include "can_types.h"

/* Loads settings from NVS. Falls back to defaults if none are stored or the layout changed. */
esp_err_t settings_load(can_config_t *cfg);
esp_err_t settings_save(const can_config_t *cfg);
