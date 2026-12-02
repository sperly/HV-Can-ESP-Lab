#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#include "can_types.h"

typedef enum {
    CAN_HEALTH_OK,
    CAN_HEALTH_WARN,
    CAN_HEALTH_OFF,
} can_health_t;

typedef struct {
    uint32_t rx;
    uint32_t tx;
    uint32_t drops;
    can_health_t health;
} can_status_t;

/* Starts the CAN task and opens the TWAI node. */
esp_err_t can_bus_start(const can_config_t *initial);

/* Applies new bitrate, filter mode and rules. Takes effect on the CAN task. */
void can_bus_apply_config(const can_config_t *cfg);

/* Queues one frame for transmission. Returns false if the queue is full. */
bool can_bus_send(const can_frame_t *frame);

void can_bus_get_status(can_status_t *out);

/* Copies up to max accepted frames, newest first. version changes whenever a frame is added. */
size_t can_bus_snapshot(can_frame_t *out, size_t max, uint32_t *version);
