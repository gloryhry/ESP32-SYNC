#include "network.h"
#include <string.h>
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/ip4_addr.h"
#include "dhcpserver/dhcpserver.h"
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "network";
static SemaphoreHandle_t mutex;
static TaskHandle_t apply_task;
static network_status_t state;
static sync_wifi_config_t staged;

static esp_err_t persist(const sync_wifi_config_t *cfg)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("sync", NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(nvs, "wifi_v1", cfg, sizeof(*cfg));
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

static esp_err_t configure_ap(const sync_wifi_config_t *cfg)
{
    wifi_config_t wifi = {0};
    memcpy(wifi.ap.ssid, cfg->ssid, strlen(cfg->ssid));
    memcpy(wifi.ap.password, cfg->password, strlen(cfg->password));
    wifi.ap.ssid_len = strlen(cfg->ssid);
    wifi.ap.channel = 1;
    wifi.ap.max_connection = 4;
    wifi.ap.authmode = cfg->password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wifi.ap.pmf_cfg.required = false;
    return esp_wifi_set_config(WIFI_IF_AP, &wifi);
}

/* Enforce the policy at the common start point for boot, updates and rollback. */
static esp_err_t start_ap(unsigned attempts)
{
    esp_err_t err;
    while ((err = esp_wifi_start()) != ESP_OK) {
        if (--attempts == 0) {
            ESP_LOGE(TAG, "AP start failed: %s", esp_err_to_name(err));
            return err;
        }
        ESP_LOGW(TAG, "AP start failed: %s; retry in 500 ms", esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    err = esp_wifi_set_max_tx_power(CONFIG_SYNC_WIFI_TX_POWER_QDBM);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TX power request=%d qdBm failed: %s; stopping AP",
                 CONFIG_SYNC_WIFI_TX_POWER_QDBM, esp_err_to_name(err));
        esp_err_t stopped = esp_wifi_stop();
        if (stopped != ESP_OK) ESP_LOGE(TAG, "AP stop after power failure: %s", esp_err_to_name(stopped));
        return err;
    }

    /* Diagnostic reads must not take a working AP down. Never print passwords. */
    wifi_config_t actual = {0};
    uint8_t mac[6], primary = 0;
    /* The pinned C3 driver writes one byte to the secondary-channel output.
     * Initialize the whole enum so its upper bytes cannot contain stack data. */
    wifi_second_chan_t secondary = WIFI_SECOND_CHAN_NONE;
    int8_t power;
    err = esp_wifi_get_config(WIFI_IF_AP, &actual);
    if (err == ESP_OK) {
        int length = actual.ap.ssid_len;
        if (!length || length > (int)sizeof(actual.ap.ssid))
            length = strnlen((const char *)actual.ap.ssid, sizeof(actual.ap.ssid));
        ESP_LOGI(TAG, "AP config: SSID=\"%.*s\" bytes=%d hidden=%u channel=%u auth=%d",
                 length, (const char *)actual.ap.ssid, length, actual.ap.ssid_hidden,
                 actual.ap.channel, actual.ap.authmode);
    } else ESP_LOGW(TAG, "AP config readback: %s", esp_err_to_name(err));
    err = esp_wifi_get_mac(WIFI_IF_AP, mac);
    if (err == ESP_OK) ESP_LOGI(TAG, "AP BSSID=" MACSTR, MAC2STR(mac));
    else ESP_LOGW(TAG, "AP MAC readback: %s", esp_err_to_name(err));
    err = esp_wifi_get_channel(&primary, &secondary);
    if (err == ESP_OK) {
        if (primary >= 1 && primary <= 14 &&
            (secondary == WIFI_SECOND_CHAN_NONE || secondary == WIFI_SECOND_CHAN_ABOVE ||
             secondary == WIFI_SECOND_CHAN_BELOW))
            ESP_LOGI(TAG, "AP actual channel=%u secondary=%d", primary, secondary);
        else ESP_LOGW(TAG, "AP channel readback invalid: primary=%u secondary=%d", primary, secondary);
    } else ESP_LOGW(TAG, "AP channel readback: %s", esp_err_to_name(err));
    err = esp_wifi_get_max_tx_power(&power);
    if (err == ESP_OK) ESP_LOGI(TAG, "AP TX power: requested=%d actual=%d qdBm (0.25 dBm units)",
                              CONFIG_SYNC_WIFI_TX_POWER_QDBM, power);
    else ESP_LOGW(TAG, "AP TX power readback: %s", esp_err_to_name(err));
    return ESP_OK;
}

static void network_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_AP_START) ESP_LOGI(TAG, "event: AP_START");
        else if (id == WIFI_EVENT_AP_STOP) ESP_LOGW(TAG, "event: AP_STOP");
        else if (id == WIFI_EVENT_AP_STACONNECTED && data) {
            const wifi_event_ap_staconnected_t *event = data;
            ESP_LOGI(TAG, "event: station connected " MACSTR " aid=%d", MAC2STR(event->mac), event->aid);
        } else if (id == WIFI_EVENT_AP_STADISCONNECTED && data) {
            const wifi_event_ap_stadisconnected_t *event = data;
            ESP_LOGI(TAG, "event: station disconnected " MACSTR " aid=%d reason=%d",
                     MAC2STR(event->mac), event->aid, event->reason);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_AP_STAIPASSIGNED && data) {
        const ip_event_ap_staipassigned_t *event = data;
        ESP_LOGI(TAG, "event: DHCP assigned " IPSTR " to " MACSTR,
                 IP2STR(&event->ip), MAC2STR(event->mac));
    }
}

static void apply_worker(void *arg)
{
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(1200));
        xSemaphoreTake(mutex, portMAX_DELAY);
        sync_wifi_config_t previous = state.config;
        sync_wifi_config_t next = staged;
        xSemaphoreGive(mutex);
        esp_err_t err = esp_wifi_stop();
        if (err == ESP_OK) err = configure_ap(&next);
        if (err == ESP_OK) err = start_ap(1);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "AP update failed: %s; restoring previous configuration", esp_err_to_name(err));
            esp_wifi_stop();
            esp_err_t rollback = configure_ap(&previous);
            if (rollback == ESP_OK) rollback = start_ap(1);
            esp_err_t saved = persist(&previous);
            if (rollback != ESP_OK || saved != ESP_OK)
                ESP_LOGE(TAG, "Rollback: radio=%s, storage=%s", esp_err_to_name(rollback), esp_err_to_name(saved));
        }
        xSemaphoreTake(mutex, portMAX_DELAY);
        if (err == ESP_OK) state.config = next;
        state.last_error = err;
        state.applying = false;
        xSemaphoreGive(mutex);
    }
}

esp_err_t network_start(void)
{
    mutex = xSemaphoreCreateMutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    /* app_main initializes shared NVS before starting either subsystem. */
    esp_err_t err;
    sync_wifi_defaults(&state.config);
    nvs_handle_t nvs;
    if (nvs_open("sync", NVS_READONLY, &nvs) == ESP_OK) {
        sync_wifi_config_t saved = {0};
        size_t size = sizeof(saved);
        err = nvs_get_blob(nvs, "wifi_v1", &saved, &size);
        if (err == ESP_OK && size == sizeof(saved) && sync_wifi_valid(&saved)) state.config = saved;
        else ESP_LOGW(TAG, "No valid saved Wi-Fi configuration; using defaults");
        nvs_close(nvs);
    }
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    if (!ap) return ESP_ERR_NO_MEM;
    err = esp_netif_dhcps_stop(ap);
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) return err;
    esp_netif_ip_info_t ip;
    IP4_ADDR(&ip.ip, 192, 168, 0, 1);
    IP4_ADDR(&ip.gw, 192, 168, 0, 1);
    IP4_ADDR(&ip.netmask, 255, 255, 255, 0);
    ESP_RETURN_ON_ERROR(esp_netif_set_ip_info(ap, &ip), TAG, "AP address");
    dhcps_lease_t lease = { .enable = true };
    IP4_ADDR(&lease.start_ip, 192, 168, 0, 100);
    IP4_ADDR(&lease.end_ip, 192, 168, 0, 150);
    ESP_RETURN_ON_ERROR(esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET,
        ESP_NETIF_REQUESTED_IP_ADDRESS, &lease, sizeof(lease)), TAG, "DHCP pool");
    ESP_RETURN_ON_ERROR(esp_netif_dhcps_start(ap), TAG, "DHCP start");
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "Wi-Fi init");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                  network_event, NULL), TAG, "Wi-Fi events");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_AP_STAIPASSIGNED,
                                                  network_event, NULL), TAG, "DHCP events");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "Wi-Fi storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "AP mode");
    ESP_RETURN_ON_ERROR(configure_ap(&state.config), TAG, "AP config");
#if CONFIG_SYNC_BOARD_CORE
    /* This control page needs no secondary channel. Keep the AP usable even
     * if a future radio driver rejects the optional bandwidth preference. */
    err = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT20);
    if (err != ESP_OK) ESP_LOGW(TAG, "HT20 unavailable: %s", esp_err_to_name(err));
    ESP_RETURN_ON_ERROR(start_ap(3), TAG, "AP start/power policy");
#else
    ESP_RETURN_ON_ERROR(start_ap(1), TAG, "AP start/power policy");
#endif
    if (xTaskCreate(apply_worker, "ap_apply", 4096, NULL, 4, &apply_task) != pdPASS)
        return ESP_ERR_NO_MEM;
    ESP_LOGI(TAG, "AP ready at http://192.168.0.1/ (DHCP .100-.150)");
    return ESP_OK;
}

void network_status(network_status_t *out)
{
    xSemaphoreTake(mutex, portMAX_DELAY);
    *out = state;
    xSemaphoreGive(mutex);
}

esp_err_t network_save(const sync_wifi_config_t *config)
{
    if (!sync_wifi_valid(config)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (state.applying) { xSemaphoreGive(mutex); return ESP_ERR_INVALID_STATE; }
    esp_err_t err = persist(config);
    if (err == ESP_OK) {
        staged = *config;
        state.applying = true;
    }
    state.last_error = err;
    xSemaphoreGive(mutex);
    return err;
}

void network_apply_saved(void)
{
    xTaskNotifyGive(apply_task);
}
