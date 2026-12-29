/* Independent diagnostic based on ESP-IDF v5.5.5's CC0 SoftAP example:
 * https://github.com/espressif/esp-idf/tree/v5.5.5/examples/wifi/getting_started/softAP
 * Shares only the board log transport with production. */
#include <inttypes.h>
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#define PROBE_SSID "ESP32_SYNC_DIAG"
static const char *TAG = "ap_probe";

static void probe_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_AP_START) ESP_LOGI(TAG, "event: AP_START");
        else if (id == WIFI_EVENT_AP_STOP) ESP_LOGW(TAG, "event: AP_STOP");
        else if (id == WIFI_EVENT_AP_STACONNECTED && data) {
            const wifi_event_ap_staconnected_t *event = data;
            ESP_LOGI(TAG, "station connected " MACSTR " aid=%d", MAC2STR(event->mac), event->aid);
        } else if (id == WIFI_EVENT_AP_STADISCONNECTED && data) {
            const wifi_event_ap_stadisconnected_t *event = data;
            ESP_LOGI(TAG, "station disconnected " MACSTR " aid=%d reason=%d",
                     MAC2STR(event->mac), event->aid, event->reason);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_AP_STAIPASSIGNED && data) {
        const ip_event_ap_staipassigned_t *event = data;
        ESP_LOGI(TAG, "DHCP assigned " IPSTR " to " MACSTR,
                 IP2STR(&event->ip), MAC2STR(event->mac));
    }
}

static esp_err_t probe_start(void)
{
    /* Preserve the production sync namespace. Never erase NVS implicitly. */
    ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "NVS init; existing NVS was not erased");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    if (!ap) return ESP_ERR_NO_MEM;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "Wi-Fi init");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                  probe_event, NULL), TAG, "Wi-Fi events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_AP_STAIPASSIGNED,
                                                  probe_event, NULL), TAG, "DHCP events");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "Wi-Fi RAM storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "AP mode");
    wifi_config_t config = {
        .ap = { .ssid = PROBE_SSID, .ssid_len = sizeof(PROBE_SSID) - 1,
                .channel = 1, .ssid_hidden = 0, .max_connection = 4,
                .authmode = WIFI_AUTH_OPEN, .pmf_cfg = { .required = false } }
    };
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &config), TAG, "AP config");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "AP start");
    esp_err_t err = esp_wifi_set_max_tx_power(CONFIG_SYNC_WIFI_TX_POWER_QDBM);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TX power request=%d qdBm failed: %s; stopping AP",
                 CONFIG_SYNC_WIFI_TX_POWER_QDBM, esp_err_to_name(err));
        esp_err_t stopped = esp_wifi_stop();
        if (stopped != ESP_OK) ESP_LOGE(TAG, "AP stop: %s", esp_err_to_name(stopped));
        return err;
    }
    uint8_t mac[6];
    err = esp_wifi_get_mac(WIFI_IF_AP, mac);
    if (err == ESP_OK) ESP_LOGI(TAG, "AP BSSID=" MACSTR, MAC2STR(mac));
    else ESP_LOGW(TAG, "AP MAC readback: %s", esp_err_to_name(err));
    int8_t power;
    err = esp_wifi_get_max_tx_power(&power);
    if (err == ESP_OK) ESP_LOGI(TAG, "AP TX power: requested=%d actual=%d qdBm (0.25 dBm units)",
                              CONFIG_SYNC_WIFI_TX_POWER_QDBM, power);
    else ESP_LOGW(TAG, "AP TX power readback: %s", esp_err_to_name(err));
    esp_netif_ip_info_t ip;
    err = esp_netif_get_ip_info(ap, &ip);
    if (err == ESP_OK) ESP_LOGI(TAG, "AP IPv4=" IPSTR " (default DHCP; no HTTP server)", IP2STR(&ip.ip));
    else ESP_LOGW(TAG, "AP IP readback: %s", esp_err_to_name(err));
    ESP_LOGI(TAG, "AP ready: SSID=" PROBE_SSID " hidden=0 channel=1 auth=OPEN");
    return ESP_OK;
}

#if CONFIG_SYNC_BOARD_CORE && defined(ESP_PLATFORM)
#include "core_log.h"
#endif
void app_main(void)
{
#if CONFIG_SYNC_BOARD_CORE && defined(ESP_PLATFORM)
    core_log_start();
#endif
    ESP_LOGI(TAG, "Independent SoftAP probe; esp_reset_reason=%d", esp_reset_reason());
    esp_err_t result = probe_start();
    ESP_LOGI(TAG, "probe_start: %s", esp_err_to_name(result));
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        ESP_LOGI(TAG, "health uptime_ms=%" PRId64 " startup=%s",
                 esp_timer_get_time() / 1000, esp_err_to_name(result));
    }
}
