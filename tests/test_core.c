#include "sync_core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void expect_rmc(int64_t sec, const char *time, const char *date)
{
    char rmc[SYNC_RMC_CAP];
    int n = sync_format_rmc(sec, rmc, sizeof(rmc));
    assert(n > 0 && n < 128 && rmc[0] == '$');
    assert(strstr(rmc, time) && strstr(rmc, date));
    char *star = strchr(rmc, '*');
    assert(star && !strcmp(star + 3, "\r\n"));
    unsigned x = 0, received = 0;
    for (char *p = rmc + 1; p < star; ++p) x ^= (unsigned char)*p;
    assert(sscanf(star + 1, "%2x", &received) == 1 && received == x);
    assert(sync_format_rmc(sec, rmc, 8) == -1);
}

static void test_schedule(void)
{
    sync_core_t s;
    sync_core_init(&s, SYNC_BOOT_ALARM_US, SYNC_BOOT_UTC_SEC);
    for (uint64_t i = 0; i < 10000; ++i) {
        uint64_t edge = SYNC_BOOT_ALARM_US + i * SYNC_PERIOD_US;
        assert(s.deadline_us == edge);
        assert(sync_core_alarm(&s, edge + (i % 77)) == SYNC_RISE);
        assert(s.frame.utc_sec == SYNC_BOOT_UTC_SEC + (int64_t)i);
        assert(s.frame.sequence == i + 1);
        assert(s.deadline_us == s.frame.edge_us + 5000);
        assert(sync_core_alarm(&s, s.deadline_us) == SYNC_SEEKER_FALL);
        assert(s.deadline_us == s.frame.edge_us + SYNC_SEND_US);
        assert(sync_core_alarm(&s, s.deadline_us) == SYNC_SEND);
        assert(s.deadline_us == edge + SYNC_MID360_HIGH_US);
        assert(sync_core_alarm(&s, s.deadline_us) == SYNC_MID360_FALL);
        assert(s.deadline_us == edge + SYNC_PERIOD_US);
        assert(sync_frame_is_current(&s, &s.frame, edge + 99999));
        assert(!sync_frame_is_current(&s, &s.frame, edge + 100000));
    }
    assert(sync_core_alarm(&s, s.deadline_us + 5001) == SYNC_FAULT);
    assert(!sync_frame_is_current(&s, &s.frame, s.frame.edge_us + 200000));
    sync_core_init(&s, 100000, SYNC_MAX_UTC_MS / 1000 + 1);
    assert(sync_core_alarm(&s, 100000) == SYNC_FAULT);
}

static void test_rephase(void)
{
    for (int direction = -1; direction <= 1; direction += 2) {
        sync_core_t s;
        sync_core_init(&s, 100000, SYNC_BOOT_UTC_SEC);
        assert(sync_core_alarm(&s, 100000) == SYNC_RISE);
        assert(!sync_core_rephase(&s, 150000, 140000, SYNC_MIN_UTC_MS));
        assert(sync_core_alarm(&s, 105000) == SYNC_SEEKER_FALL);
        assert(!sync_core_rephase(&s, 110000, 105000, SYNC_MIN_UTC_MS));
        assert(sync_core_alarm(&s, 120000) == SYNC_SEND);
        assert(!sync_core_rephase(&s, 150000, 140000, SYNC_MIN_UTC_MS));
        assert(sync_core_alarm(&s, 200000) == SYNC_MID360_FALL);
        sync_frame_t old = s.frame;
        int64_t request_ms = SYNC_BOOT_UTC_SEC * 1000 + direction * INT64_C(86400123);
        assert(sync_core_rephase(&s, 390000, 180000, request_ms));
        assert(s.generation == 1 && s.deadline_us >= old.edge_us + SYNC_PERIOD_US);
        assert(s.deadline_us >= 390000 + SYNC_CALIBRATION_WAIT_US &&
               s.deadline_us < 390000 + SYNC_CALIBRATION_WAIT_US + SYNC_PERIOD_US);
        assert(sync_core_now_ms(&s, 390000) == request_ms + 210);
        assert(!sync_frame_is_current(&s, &old, 400000));
        uint64_t next = s.deadline_us;
        int64_t expected = s.next_utc_sec;
        assert(sync_core_alarm(&s, next) == SYNC_RISE);
        assert(s.frame.utc_sec == expected && s.frame.sequence == 2 && s.frame.generation == 1);
        assert(sync_core_now_ms(&s, next) == expected * 1000);
    }
    sync_core_t s;
    sync_core_init(&s, SYNC_BOOT_ALARM_US, SYNC_BOOT_UTC_SEC);
    assert(sync_core_rephase(&s, 0, 0, SYNC_BOOT_UTC_SEC * 1000 + 123));
    assert(s.deadline_us == 10877000 && s.next_utc_sec == SYNC_BOOT_UTC_SEC + 11);
    sync_core_t before = s;
    assert(!sync_core_rephase(&s, 600000, 600000, SYNC_MAX_UTC_MS));
    assert(!memcmp(&s, &before, sizeof(s)));
}

static void test_config(void)
{
    sync_wifi_config_t c;
    sync_wifi_defaults(&c); assert(sync_wifi_valid(&c));
    strcpy(c.password, "1234567"); assert(!sync_wifi_valid(&c));
    strcpy(c.password, "12345678"); assert(sync_wifi_valid(&c));
    memset(c.password, 'x', 63); c.password[63] = 0; assert(sync_wifi_valid(&c));
    memset(c.password, 'x', 64); assert(!sync_wifi_valid(&c));
    sync_wifi_defaults(&c); strcpy(c.ssid, "同步测试"); assert(sync_wifi_valid(&c));
    strcpy(c.ssid, "\xed\xa0\x80"); assert(!sync_wifi_valid(&c));
    c.ssid[0] = 0; assert(!sync_wifi_valid(&c));
    memset(c.ssid, 's', 32); c.ssid[32] = 0; assert(sync_wifi_valid(&c));
    c.ssid[32] = 's'; assert(!sync_wifi_valid(&c));
    assert(sync_valid_time_ms(SYNC_MIN_UTC_MS) && sync_valid_time_ms(SYNC_MAX_UTC_MS));
    assert(!sync_valid_time_ms(SYNC_MIN_UTC_MS - 1) && !sync_valid_time_ms(SYNC_MAX_UTC_MS + 1));
}

static void test_led_deadlines(void)
{
    const uint32_t durations[] = {0, 1, 100, 200, SYNC_LED_DEFAULT_MS, SYNC_LED_MAX_MS};
    const uint64_t edge = UINT64_C(9000000003);
    for (size_t i = 0; i < sizeof(durations) / sizeof(*durations); ++i) {
        sync_led_t led = {0};
        assert(sync_led_set_duration_ms(&led, durations[i]));
        sync_led_trigger(&led, edge);
        assert(led.on == (durations[i] != 0));
        uint64_t next_pps = edge + SYNC_PERIOD_US;
        uint64_t end = edge + (uint64_t)durations[i] * 1000;
        assert(sync_led_next_deadline(&led, next_pps) == (led.on ? end : next_pps));
        if (!led.on) {
            assert(!sync_led_expire(&led, next_pps));
            continue;
        }
        assert(sync_led_next_deadline(&led, edge + 1) == edge + 1);
        assert(!sync_led_expire(&led, end - 1));
        assert(sync_led_set_duration_ms(&led, 0));
        assert(led.on && led.off_deadline_us == end);
        assert(!sync_led_set_duration_ms(&led, SYNC_LED_MAX_MS + 1));
        assert(led.duration_ms == 0 && led.off_deadline_us == end);
        assert(sync_led_expire(&led, end));
        assert(!led.on && !led.off_deadline_us);
        assert(!sync_led_expire(&led, end + 1));
        sync_led_trigger(&led, next_pps);
        assert(!led.on && !led.off_deadline_us);
    }
    sync_led_t led = {.duration_ms = 999};
    sync_led_trigger(&led, edge + 5000);
    uint64_t old_end = led.off_deadline_us;
    sync_led_trigger(&led, edge + SYNC_PERIOD_US);
    assert(!sync_led_expire(&led, old_end));
    assert(led.on && led.off_deadline_us == edge + SYNC_PERIOD_US + 999000);
}

static void test_zda(void)
{
    static const struct { int64_t sec; const char *sentence; } vectors[] = {
        {946684800, "$GPZDA,000000.00,01,01,2000,00,00*64\r\n"},
        {1709164799, "$GPZDA,235959.00,28,02,2024,00,00*6B\r\n"},
        {1709164800, "$GPZDA,000000.00,29,02,2024,00,00*6B\r\n"},
        {1709251200, "$GPZDA,000000.00,01,03,2024,00,00*60\r\n"},
        {1767225599, "$GPZDA,235959.00,31,12,2025,00,00*63\r\n"},
        {1767225600, "$GPZDA,000000.00,01,01,2026,00,00*60\r\n"},
        {4102444799, "$GPZDA,235959.00,31,12,2099,00,00*64\r\n"},
    };
    char out[SYNC_ZDA_SIZE + 1];
    for (size_t i = 0; i < sizeof(vectors) / sizeof(*vectors); ++i) {
        assert(sync_format_zda(vectors[i].sec, out, sizeof(out)) == 38);
        assert(!strcmp(out, vectors[i].sentence));
    }
    assert(sync_format_zda(SYNC_BOOT_UTC_SEC, out, sizeof(out) - 1) == -1);
    assert(sync_format_zda(INT64_MIN, out, sizeof(out)) == -1);
    assert(sync_format_zda(INT64_MAX, out, sizeof(out)) == -1);
    assert(sync_format_zda(SYNC_BOOT_UTC_SEC, NULL, sizeof(out)) == -1);
}

int main(void)
{
    expect_rmc(1767225600, "000000.000", "010126");
    expect_rmc(1767225599, "235959.000", "311225");
    expect_rmc(1709164799, "235959.000", "280224");
    expect_rmc(1709164800, "000000.000", "290224");
    expect_rmc(1709251200, "000000.000", "010324");
    expect_rmc(4102444799, "235959.000", "311299");
    test_schedule(); test_rephase(); test_config(); test_led_deadlines(); test_zda();
    char rmc[SYNC_RMC_CAP];
    assert(sync_format_rmc(INT64_MAX, rmc, sizeof(rmc)) == -1);
    assert(sync_format_rmc(INT64_MIN, rmc, sizeof(rmc)) == -1);
    puts("Core: calendar/checksum, GPZDA whole seconds/XOR, 10000 absolute periods, deadline, rephase, Wi-Fi and LED timing passed.");
}
