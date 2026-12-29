#include "sync_core.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

void sync_core_init(sync_core_t *s, uint64_t first_us, int64_t utc_sec)
{
    *s = (sync_core_t){ .phase = SYNC_RISE, .deadline_us = first_us,
        .anchor_us = first_us, .anchor_utc_sec = utc_sec, .next_utc_sec = utc_sec };
}

sync_phase_t SYNC_IRAM sync_core_alarm(sync_core_t *s, uint64_t now_us)
{
    if (s->phase == SYNC_FAULT || now_us < s->deadline_us ||
        now_us - s->deadline_us > SYNC_MAX_ISR_LATE_US) {
        s->phase = SYNC_FAULT;
        return SYNC_FAULT;
    }
    sync_phase_t event = s->phase;
    if (event == SYNC_RISE && s->next_utc_sec > INT64_C(4102444799)) {
        s->phase = SYNC_FAULT;
        return SYNC_FAULT;
    }
    switch (event) {
    case SYNC_RISE:
        s->frame.sequence = ++s->sequence;
        s->frame.scheduled_us = s->deadline_us;
        s->frame.edge_us = now_us;
        s->frame.utc_sec = s->next_utc_sec++;
        s->frame.generation = s->generation;
        s->deadline_us = now_us + SYNC_SEEKER_HIGH_US;
        s->phase = SYNC_SEEKER_FALL;
        break;
    case SYNC_SEEKER_FALL:
        s->deadline_us = s->frame.edge_us + SYNC_SEND_US;
        s->phase = SYNC_SEND;
        break;
    case SYNC_SEND:
        s->deadline_us = s->frame.scheduled_us + SYNC_MID360_HIGH_US;
        s->phase = SYNC_MID360_FALL;
        break;
    case SYNC_MID360_FALL:
        s->deadline_us = s->frame.scheduled_us + SYNC_PERIOD_US;
        s->phase = SYNC_RISE;
        break;
    default: break;
    }
    return event;
}

bool SYNC_IRAM sync_frame_is_current(const sync_core_t *s, const sync_frame_t *f,
                                    uint64_t now_us)
{
    return s->phase != SYNC_FAULT && f->generation == s->generation &&
        f->sequence == s->sequence && now_us >= f->edge_us &&
        now_us - f->scheduled_us < SYNC_SEEKER_TX_LIMIT_US;
}

bool sync_valid_time_ms(int64_t value)
{
    return value >= SYNC_MIN_UTC_MS && value <= SYNC_MAX_UTC_MS;
}

bool sync_core_rephase(sync_core_t *s, uint64_t now_us, uint64_t request_us,
                       int64_t request_utc_ms)
{
    if (s->phase != SYNC_RISE || now_us < request_us ||
        !sync_valid_time_ms(request_utc_ms)) return false;
    int64_t utc_now_us = request_utc_ms * 1000 + (int64_t)(now_us - request_us);
    uint64_t earliest = now_us + SYNC_CALIBRATION_WAIT_US;
    int64_t utc_earliest = utc_now_us + (int64_t)(earliest - now_us);
    int64_t next_sec = (utc_earliest + 999999) / 1000000;
    if (!sync_valid_time_ms(next_sec * 1000)) return false;
    s->deadline_us = now_us + (uint64_t)(next_sec * 1000000 - utc_now_us);
    s->anchor_us = s->deadline_us;
    s->anchor_utc_sec = next_sec;
    s->next_utc_sec = next_sec;
    ++s->generation;
    return true;
}

int64_t sync_core_now_ms(const sync_core_t *s, uint64_t now_us)
{
    return s->anchor_utc_sec * 1000 + ((int64_t)now_us - (int64_t)s->anchor_us) / 1000;
}

bool sync_led_set_duration_ms(sync_led_t *led, uint32_t duration_ms)
{
    if (duration_ms > SYNC_LED_MAX_MS) return false;
    led->duration_ms = duration_ms;
    return true;
}

void SYNC_IRAM sync_led_trigger(sync_led_t *led, uint64_t edge_us)
{
    led->on = led->duration_ms != 0;
    led->off_deadline_us = led->on ? edge_us + (uint64_t)led->duration_ms * 1000 : 0;
}

bool SYNC_IRAM sync_led_expire(sync_led_t *led, uint64_t now_us)
{
    if (!led->on || now_us < led->off_deadline_us) return false;
    led->on = false;
    led->off_deadline_us = 0;
    return true;
}

uint64_t SYNC_IRAM sync_led_next_deadline(const sync_led_t *led,
                                         uint64_t primary_deadline_us)
{
    return led->on && led->off_deadline_us < primary_deadline_us ?
        led->off_deadline_us : primary_deadline_us;
}

static int format_nmea(const char *body, int n, char *out, size_t capacity)
{
    if (n < 0 || (size_t)n >= SYNC_RMC_CAP) return -1;
    unsigned checksum = 0;
    for (int i = 0; i < n; ++i) checksum ^= (unsigned char)body[i];
    int total = snprintf(out, capacity, "$%s*%02X\r\n", body, checksum);
    return total < 0 || (size_t)total >= capacity ? -1 : total;
}

int sync_format_rmc(int64_t utc_sec, char *out, size_t capacity)
{
    if (!out || utc_sec < SYNC_MIN_UTC_MS / 1000 || utc_sec > SYNC_MAX_UTC_MS / 1000) return -1;
    time_t raw = (time_t)utc_sec;
    struct tm utc;
    if (!gmtime_r(&raw, &utc)) return -1;
    char body[SYNC_RMC_CAP];
    int n = snprintf(body, sizeof(body),
        "GPRMC,%02d%02d%02d.000,A,0000.0000,N,00000.0000,E,0.00,0.00,%02d%02d%02d,,,A",
        utc.tm_hour, utc.tm_min, utc.tm_sec, utc.tm_mday, utc.tm_mon + 1,
        (utc.tm_year + 1900) % 100);
    return format_nmea(body, n, out, capacity);
}

int sync_format_zda(int64_t utc_sec, char *out, size_t capacity)
{
    if (!out || capacity <= SYNC_ZDA_SIZE ||
        utc_sec < SYNC_MIN_UTC_MS / 1000 || utc_sec > SYNC_MAX_UTC_MS / 1000) return -1;
    time_t raw = (time_t)utc_sec;
    struct tm utc;
    if (!gmtime_r(&raw, &utc)) return -1;
    char body[SYNC_RMC_CAP];
    int n = snprintf(body, sizeof(body), "GPZDA,%02d%02d%02d.00,%02d,%02d,%04d,00,00",
                     utc.tm_hour, utc.tm_min, utc.tm_sec, utc.tm_mday, utc.tm_mon + 1,
                     utc.tm_year + 1900);
    return format_nmea(body, n, out, capacity);
}

static bool valid_utf8_ssid(const unsigned char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned c = s[i++];
        if (c < 0x20 || c == 0x7f) return false;
        if (c < 0x80) continue;
        unsigned tail, cp, min;
        if (c >= 0xc2 && c <= 0xdf) { tail = 1; cp = c & 31; min = 0x80; }
        else if (c >= 0xe0 && c <= 0xef) { tail = 2; cp = c & 15; min = 0x800; }
        else if (c >= 0xf0 && c <= 0xf4) { tail = 3; cp = c & 7; min = 0x10000; }
        else return false;
        if (i + tail > n) return false;
        while (tail--) {
            c = s[i++];
            if ((c & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (c & 63);
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
    }
    return true;
}

bool sync_wifi_valid(const sync_wifi_config_t *cfg)
{
    size_t n = strnlen(cfg->ssid, sizeof(cfg->ssid));
    size_t p = strnlen(cfg->password, sizeof(cfg->password));
    if (n == 0 || n > 32 || !valid_utf8_ssid((const unsigned char *)cfg->ssid, n)) return false;
    if (p == 0) return true;
    if (p < 8 || p > 63) return false;
    for (size_t i = 0; i < p; ++i)
        if ((unsigned char)cfg->password[i] < 32 || (unsigned char)cfg->password[i] > 126)
            return false;
    return true;
}

void sync_wifi_defaults(sync_wifi_config_t *cfg)
{
    *cfg = (sync_wifi_config_t){ .ssid = "ESP32_SYNC", .password = "" };
}
