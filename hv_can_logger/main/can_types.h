#pragma once

#include <stdbool.h>
#include <stdint.h>

#define CAN_MAX_RULES       8
#define CAN_BITRATE_COUNT   4

typedef enum {
    CAN_FILTER_ALL = 0,
    CAN_FILTER_LIST = 1,
} can_filter_mode_t;

typedef struct {
    uint64_t timestamp_us;
    uint32_t id;
    uint8_t dlc;
    bool ext;
    bool rtr;
    bool tx;
    uint8_t data[8];
} can_frame_t;

typedef struct {
    bool on;
    bool ext;
    uint32_t id;
    uint32_t mask;   /* a 1 bit means that ID bit must match */
} can_rule_t;

/* Persisted user settings. Plain data so it can be stored as an NVS blob. */
typedef struct {
    uint8_t bitrate_idx;
    can_filter_mode_t mode;
    uint8_t rule_count;
    can_rule_t rules[CAN_MAX_RULES];
} can_config_t;
