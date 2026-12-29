#pragma once
#include "esp_err.h"
#include "sync_core.h"

typedef enum { TIME_BOOT, TIME_BROWSER, TIME_MANUAL } sync_time_source_t;
typedef enum { SYNC_WAIT_NONE, SYNC_WAIT_BOOT, SYNC_WAIT_DRAIN, SYNC_WAIT_TIME } sync_wait_reason_t;
typedef struct {
    uint64_t sequence, count, dropped, queue_drops, tx_errors, tx_delay_us;
    int64_t utc_sec;
    uint32_t generation;
} sync_uart_status_t;
/* Last emitted trigger, with a zero-based slot within its PPS cycle. */
typedef struct {
    uint64_t count, pps_sequence;
    uint32_t pulse_index, generation;
    bool high;
} sync_trigger_status_t;
typedef struct {
    int64_t utc_ms;
    uint64_t uptime_us, pps_sequence, dropped_count;
    uint64_t queue_drops, timer_faults, tx_errors, max_alarm_late_us;
    int64_t pps_utc_sec;
    uint32_t generation, calibration_count, led_duration_ms;
    uint32_t resume_in_ms;
    esp_err_t time_error;
    bool running, pps_high, seeker_pps_high, time_pending, led_on, seeker_tx_enabled;
    sync_time_source_t source;
    sync_wait_reason_t wait_reason;
    sync_uart_status_t mid360, seeker;
    sync_trigger_status_t gemini_trigger;
    char last_rmc[SYNC_RMC_CAP];
    char last_zda[SYNC_ZDA_SIZE + 1];
} sync_status_t;

esp_err_t sync_output_start(uint32_t led_duration_ms);
/* Valid settings are accepted even after an output fault; this never restarts it. */
esp_err_t sync_output_set_led_duration_ms(uint32_t led_duration_ms);
esp_err_t sync_output_set_time(int64_t utc_ms, sync_time_source_t source);
void sync_output_status(sync_status_t *out);
