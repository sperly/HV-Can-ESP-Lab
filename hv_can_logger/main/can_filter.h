#pragma once

#include <stdbool.h>

#include "esp_twai.h"

#include "can_types.h"

/* Software decision for a received frame. Transmitted frames are never filtered. */
bool can_filter_accepts(const can_config_t *cfg, const can_frame_t *frame);

/* Hardware acceptance filter. Always a superset of the software rules. */
twai_mask_filter_config_t can_filter_hw_config(const can_config_t *cfg);
