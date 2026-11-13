#include <inttypes.h>
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network.h"
#include "settings.h"
#include "sync_output.h"
#include "web_server.h"

static const char *TAG = "app";

static void health_worker(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        sync_status_t s;
        sync_output_status(&s);
        /* Snapshot first; no logging inside the output spinlock or ISR. */
        ESP_LOGI(TAG, "health uptime_ms=%" PRId64 " running=%d pps=%" PRIu64
                 " tx=%" PRIu64 " dropped=%" PRIu64 " timer_faults=%" PRIu64
                 " tx_errors=%" PRIu64 " max_alarm_late_us=%" PRIu64
                 " tx_seq=%" PRIu64 " queue_drops=%" PRIu64 " generation=%" PRIu32
                 " calibrations=%" PRIu32 " tx_delay_us=%" PRIu64
                 " seeker_tx=%" PRIu64 " seeker_seq=%" PRIu64 " seeker_delay_us=%" PRIu64
                 " seeker_dropped=%" PRIu64 " seeker_queue_drops=%" PRIu64 " seeker_errors=%" PRIu64
                 " mid360_dropped=%" PRIu64 " mid360_queue_drops=%" PRIu64 " mid360_errors=%" PRIu64
                 " wait_reason=%d resume_in_ms=%" PRIu32 " time_pending=%d",
                 esp_timer_get_time() / 1000, s.running, s.pps_sequence, s.mid360.count,
                 s.dropped_count, s.timer_faults, s.tx_errors, s.max_alarm_late_us,
                 s.mid360.sequence, s.queue_drops, s.generation, s.calibration_count, s.mid360.tx_delay_us,
                 s.seeker.count, s.seeker.sequence, s.seeker.tx_delay_us,
                 s.seeker.dropped, s.seeker.queue_drops, s.seeker.tx_errors,
                 s.mid360.dropped, s.mid360.queue_drops, s.mid360.tx_errors,
                 s.wait_reason, s.resume_in_ms, s.time_pending);
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Boot esp_reset_reason=%d", esp_reset_reason());
    uint32_t led_duration_ms;
    esp_err_t err = settings_init(&led_duration_ms);
    ESP_LOGI(TAG, "settings_init: %s; LED=%" PRIu32 " ms", esp_err_to_name(err), led_duration_ms);
    /* Storage failure must not prevent the PPS engine from starting. */
    esp_err_t output = sync_output_start(led_duration_ms);
    ESP_LOGI(TAG, "sync_output_start: %s", esp_err_to_name(output));
    ESP_ERROR_CHECK(output);
    if (xTaskCreate(health_worker, "sync_health", 3072, NULL, 1, NULL) != pdPASS)
        ESP_LOGW(TAG, "Health logging unavailable: task allocation failed");
    /* The output engine keeps running if AP/HTTP initialization fails. */
    if (err == ESP_OK) {
        err = network_start();
        ESP_LOGI(TAG, "network_start: %s", esp_err_to_name(err));
    }
    if (err == ESP_OK) {
        err = web_server_start();
        ESP_LOGI(TAG, "web_server_start: %s", esp_err_to_name(err));
    }
    if (err != ESP_OK) ESP_LOGE(TAG, "Web/AP unavailable: %s; PPS engine remains active", esp_err_to_name(err));
}
