#include "settings.h"
#include <stdbool.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sync_output.h"

static const char *TAG = "settings";
static SemaphoreHandle_t mutex;
static bool storage_ready;

esp_err_t settings_init(uint32_t *led_duration_ms)
{
    if (!led_duration_ms) return ESP_ERR_INVALID_ARG;
    *led_duration_ms = SYNC_LED_DEFAULT_MS;
    if (!mutex) mutex = xSemaphoreCreateMutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    xSemaphoreTake(mutex, portMAX_DELAY);
    storage_ready = false;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS incompatible/full; resetting configuration partition");
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS unavailable: %s; using default LED duration", esp_err_to_name(err));
        xSemaphoreGive(mutex);
        return err;
    }
    storage_ready = true;

    nvs_handle_t nvs;
    err = nvs_open("sync", NVS_READONLY, &nvs);
    if (err == ESP_OK) {
        uint32_t saved = 0;
        err = nvs_get_u32(nvs, "led_ms_v1", &saved);
        nvs_close(nvs);
        if (err == ESP_OK && saved <= SYNC_LED_MAX_MS) *led_duration_ms = saved;
        else ESP_LOGW(TAG, "No valid saved LED duration (%s, value=%lu); using %lu ms",
            esp_err_to_name(err), (unsigned long)saved, (unsigned long)SYNC_LED_DEFAULT_MS);
    } else {
        ESP_LOGW(TAG, "LED configuration unavailable: %s; using %lu ms",
            esp_err_to_name(err), (unsigned long)SYNC_LED_DEFAULT_MS);
    }
    xSemaphoreGive(mutex);
    return ESP_OK;
}

esp_err_t settings_save_led_duration_ms(uint32_t led_duration_ms)
{
    if (led_duration_ms > SYNC_LED_MAX_MS) return ESP_ERR_INVALID_ARG;
    if (!mutex) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (!storage_ready) {
        xSemaphoreGive(mutex);
        return ESP_ERR_INVALID_STATE;
    }
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("sync", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_u32(nvs, "led_ms_v1", led_duration_ms);
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    /* NVS may disable the flash cache. Do not hold the output spinlock during
     * storage operations; the setter takes it only for the in-memory publish.
     * It also accepts a stopped engine without restarting its outputs. */
    if (err == ESP_OK) err = sync_output_set_led_duration_ms(led_duration_ms);
    xSemaphoreGive(mutex);
    return err;
}
