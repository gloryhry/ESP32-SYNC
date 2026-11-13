#pragma once
#include "esp_err.h"
#include "sync_core.h"

typedef struct {
    sync_wifi_config_t config;
    bool applying;
    esp_err_t last_error;
} network_status_t;
esp_err_t network_start(void);
void network_status(network_status_t *out);
esp_err_t network_save(const sync_wifi_config_t *config);
/* Call after the HTTP response has been sent, even if the peer disconnected. */
void network_apply_saved(void);
