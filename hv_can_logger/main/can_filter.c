#include "can_filter.h"

static bool rule_matches(const can_rule_t *rule, const can_frame_t *frame)
{
    if (!rule->on || rule->ext != frame->ext) {
        return false;
    }
    return ((frame->id ^ rule->id) & rule->mask) == 0;
}

bool can_filter_accepts(const can_config_t *cfg, const can_frame_t *frame)
{
    if (cfg->mode == CAN_FILTER_ALL) {
        return true;
    }
    for (uint8_t i = 0; i < cfg->rule_count; i++) {
        if (rule_matches(&cfg->rules[i], frame)) {
            return true;
        }
    }
    return false;
}

twai_mask_filter_config_t can_filter_hw_config(const can_config_t *cfg)
{
    /* id = 0, mask = 0 accepts everything. Only a single enabled rule can be
     * expressed exactly in the one hardware filter; anything else falls back
     * to accept-all and the software check does the rest. */
    twai_mask_filter_config_t hw = {0};
    if (cfg->mode != CAN_FILTER_LIST) {
        return hw;
    }

    uint8_t enabled = 0;
    const can_rule_t *only = NULL;
    for (uint8_t i = 0; i < cfg->rule_count; i++) {
        if (cfg->rules[i].on) {
            enabled++;
            only = &cfg->rules[i];
        }
    }
    if (enabled == 1) {
        hw.id = only->id;
        hw.mask = only->mask;
        hw.is_ext = only->ext;
    }
    return hw;
}
