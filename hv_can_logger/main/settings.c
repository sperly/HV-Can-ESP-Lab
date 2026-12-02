#include <string.h>

#include "esp_check.h"
#include "nvs.h"

#include "can_types.h"
#include "settings.h"

#define TAG "settings"
#define NVS_NAMESPACE "can"
#define NVS_KEY "cfg"
#define DEFAULT_BITRATE_IDX 2 /* 500 kbit/s */

static void set_defaults(can_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->bitrate_idx = DEFAULT_BITRATE_IDX;
    cfg->mode = CAN_FILTER_ALL;
}

static bool is_sane(const can_config_t *cfg)
{
    return cfg->bitrate_idx < CAN_BITRATE_COUNT &&
           cfg->rule_count <= CAN_MAX_RULES &&
           cfg->mode <= CAN_FILTER_LIST;
}

esp_err_t settings_load(can_config_t *cfg)
{
    set_defaults(cfg);

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) {
        return ESP_OK;
    }

    can_config_t stored;
    size_t len = sizeof(stored);
    if (nvs_get_blob(h, NVS_KEY, &stored, &len) == ESP_OK && len == sizeof(stored) && is_sane(&stored)) {
        *cfg = stored;
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t settings_save(const can_config_t *cfg)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h), TAG, "open NVS failed");
    esp_err_t err = nvs_set_blob(h, NVS_KEY, cfg, sizeof(*cfg));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}
