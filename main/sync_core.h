#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define SYNC_IRAM IRAM_ATTR
#else
#define SYNC_IRAM
#endif

#define SYNC_PERIOD_US UINT64_C(1000000)
/* Start on the first timer tick; count zero could miss the alarm match. */
#define SYNC_BOOT_ALARM_US UINT64_C(1)
#define SYNC_CALIBRATION_WAIT_US UINT64_C(10000000)
#define SYNC_HIGH_US UINT64_C(100000)
#define SYNC_SEND_US UINT64_C(20000)
#define SYNC_MID360_TX_MIN_US UINT64_C(10000)
#define SYNC_MID360_TX_MAX_US UINT64_C(50000)
#define SYNC_TX_DEADLINE_US UINT64_C(430000)
#define SYNC_TX_GUARD_US UINT64_C(100)
#define SYNC_TX_TIMEOUT_US UINT64_C(150000)
#define SYNC_MAX_ISR_LATE_US UINT64_C(5000)
#define SYNC_BOOT_UTC_SEC INT64_C(1767225600)
#define SYNC_MIN_UTC_MS INT64_C(946684800000)
#define SYNC_MAX_UTC_MS INT64_C(4102444799999)
#define SYNC_RMC_CAP 96
#define SYNC_SEEKER_PACKET_SIZE 24
#define SYNC_SEEKER_HEX_CAP (SYNC_SEEKER_PACKET_SIZE * 3)
#define SYNC_LED_DEFAULT_MS 300
#define SYNC_LED_MAX_MS 999
#define SYNC_LED_GPIO 8

/* SEND notifies MID360 before FALL notifies Seeker. */
typedef enum { SYNC_RISE, SYNC_SEND, SYNC_FALL, SYNC_FAULT } sync_phase_t;
typedef struct {
    uint64_t sequence, scheduled_us, edge_us;
    int64_t utc_sec;
    uint32_t generation;
} sync_frame_t;
typedef struct {
    sync_phase_t phase;
    uint64_t deadline_us, anchor_us, sequence;
    int64_t anchor_utc_sec, next_utc_sec;
    uint32_t generation;
    sync_frame_t frame;
} sync_core_t;
/* Configuration applies on the next edge; an active deadline is a snapshot. */
typedef struct {
    uint32_t duration_ms;
    bool on;
    uint64_t off_deadline_us;
} sync_led_t;
typedef struct { char ssid[33]; char password[64]; } sync_wifi_config_t;

void sync_core_init(sync_core_t *s, uint64_t first_us, int64_t utc_sec);
sync_phase_t sync_core_alarm(sync_core_t *s, uint64_t now_us);
bool sync_frame_is_current(const sync_core_t *s, const sync_frame_t *frame,
                                    uint64_t now_us);
/* PPS low and both lanes settled: wait >=10s, then align to the new UTC second. */
bool sync_core_rephase(sync_core_t *s, uint64_t now_us, uint64_t request_us,
                       int64_t request_utc_ms);
int64_t sync_core_now_ms(const sync_core_t *s, uint64_t now_us);
bool sync_led_set_duration_ms(sync_led_t *led, uint32_t duration_ms);
void sync_led_trigger(sync_led_t *led, uint64_t edge_us);
bool sync_led_expire(sync_led_t *led, uint64_t now_us);
uint64_t sync_led_next_deadline(const sync_led_t *led, uint64_t primary_deadline_us);
int sync_format_rmc(int64_t utc_sec, char *out, size_t capacity);
/* Seeker's 24-byte little-endian PPS timestamp packet; no text terminator. */
int sync_format_seeker_packet(int64_t utc_sec, uint32_t utc_nsec,
                              uint8_t *out, size_t capacity);
bool sync_valid_time_ms(int64_t value);
bool sync_wifi_valid(const sync_wifi_config_t *cfg);
void sync_wifi_defaults(sync_wifi_config_t *cfg);
