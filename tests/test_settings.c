/* Exercise the real settings implementation and boot orchestration. Only the
 * flash driver, RTOS mutex, and output/network endpoints are substituted. */
#include <assert.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "settings.h"
#include "sync_output.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/semphr.h"

void app_main(void);

enum event { INIT, ERASE, OPEN_READ, READ, CLOSE, START, NETWORK, WEB,
             OPEN_WRITE, WRITE, COMMIT, PUBLISH };
static enum event events[64];
static size_t event_count;
static esp_err_t init_results[2], erase_error, open_error, read_error;
static esp_err_t write_error, commit_error, network_error, web_error;
static unsigned init_calls, erase_calls, read_calls, write_calls, commit_calls;
static unsigned publish_calls, start_calls, network_calls, web_calls, log_calls;
static unsigned open_handles;
static nvs_open_mode_t opened_mode;
static bool create_mutex_fail, mutex_taken, saved_present, output_running, output_on;
static uint32_t saved_value, runtime_value, wifi_blob;
static int mutex_object;

int esp_reset_reason(void) { return 1; }
int64_t esp_timer_get_time(void) { return INT64_C(5000000); }
BaseType_t xTaskCreate(void (*task)(void *), const char *name, uint32_t stack,
                       void *arg, unsigned priority, void *handle)
{
    assert(task && !strcmp(name, "sync_health") && stack >= 3072 && priority == 1);
    assert(!arg && !handle && output_running && !mutex_taken);
    return pdPASS;
}
void vTaskDelay(TickType_t ticks) { (void)ticks; assert(!"Health task is not run by boot tests"); }
void sync_output_status(sync_status_t *out) { *out = (sync_status_t){ .running = output_running }; }

static void record(enum event event)
{
    assert(event_count < sizeof(events) / sizeof(events[0]));
    events[event_count++] = event;
}

static void reset_case(void)
{
    assert(!mutex_taken && !open_handles);
    memset(events, 0, sizeof(events));
    event_count = 0;
    init_results[0] = init_results[1] = ESP_OK;
    erase_error = open_error = read_error = write_error = commit_error = ESP_OK;
    network_error = web_error = ESP_OK;
    init_calls = erase_calls = read_calls = write_calls = commit_calls = 0;
    publish_calls = start_calls = network_calls = web_calls = log_calls = 0;
    create_mutex_fail = false;
    saved_present = false;
    saved_value = 0;
    runtime_value = SYNC_LED_DEFAULT_MS;
    output_running = output_on = false;
    wifi_blob = 0xa51c23d4;
}

const char *esp_err_to_name(esp_err_t err)
{
    return err == ESP_OK ? "ESP_OK" : "ESP_FAIL";
}

void test_settings_log(const char *tag, const char *format, ...)
{
    assert(tag && format);
    ++log_calls;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    return create_mutex_fail ? NULL : &mutex_object;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t wait)
{
    assert(mutex == &mutex_object && wait == portMAX_DELAY && !mutex_taken);
    mutex_taken = true;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex)
{
    assert(mutex == &mutex_object && mutex_taken);
    mutex_taken = false;
    return pdTRUE;
}

esp_err_t nvs_flash_init(void)
{
    assert(mutex_taken);
    record(INIT);
    return init_results[init_calls++ == 0 ? 0 : 1];
}

esp_err_t nvs_flash_erase(void)
{
    assert(mutex_taken);
    record(ERASE);
    ++erase_calls;
    if (erase_error == ESP_OK) { saved_present = false; wifi_blob = 0; }
    return erase_error;
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *out)
{
    assert(mutex_taken && !strcmp(name, "sync") && !open_handles);
    record(mode == NVS_READONLY ? OPEN_READ : OPEN_WRITE);
    if (open_error != ESP_OK) return open_error;
    opened_mode = mode;
    *out = ++open_handles;
    return ESP_OK;
}

esp_err_t nvs_get_u32(nvs_handle_t handle, const char *key, uint32_t *out)
{
    assert(mutex_taken && handle == 1 && open_handles == 1);
    assert(opened_mode == NVS_READONLY && !strcmp(key, "led_ms_v1"));
    record(READ);
    ++read_calls;
    if (read_error != ESP_OK) return read_error;
    if (!saved_present) return ESP_ERR_NVS_NOT_FOUND;
    *out = saved_value;
    return ESP_OK;
}

esp_err_t nvs_set_u32(nvs_handle_t handle, const char *key, uint32_t value)
{
    assert(mutex_taken && handle == 1 && open_handles == 1);
    assert(opened_mode == NVS_READWRITE && !strcmp(key, "led_ms_v1"));
    record(WRITE);
    ++write_calls;
    if (write_error == ESP_OK) {
        /* A failed commit cannot promise that prior flash writes are undone. */
        saved_present = true;
        saved_value = value;
    }
    return write_error;
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    assert(mutex_taken && handle == 1 && open_handles == 1);
    record(COMMIT);
    ++commit_calls;
    return commit_error;
}

void nvs_close(nvs_handle_t handle)
{
    assert(mutex_taken && handle == 1 && open_handles == 1);
    record(CLOSE);
    --open_handles;
}

esp_err_t sync_output_set_led_duration_ms(uint32_t value)
{
    assert(value <= SYNC_LED_MAX_MS && mutex_taken && !open_handles);
    assert(commit_calls && commit_error == ESP_OK);
    record(PUBLISH);
    ++publish_calls;
    runtime_value = value;
    return ESP_OK;
}

esp_err_t sync_output_start(uint32_t value)
{
    assert(value <= SYNC_LED_MAX_MS && !mutex_taken && !open_handles);
    record(START);
    ++start_calls;
    runtime_value = value;
    output_running = true;
    return ESP_OK;
}

esp_err_t network_start(void)
{
    assert(output_running && !mutex_taken);
    record(NETWORK);
    ++network_calls;
    return network_error;
}

esp_err_t web_server_start(void)
{
    assert(output_running && network_calls == 1 && network_error == ESP_OK);
    record(WEB);
    ++web_calls;
    return web_error;
}

static void test_initialization(void)
{
    uint32_t duration = 7;
    reset_case();
    assert(settings_init(NULL) == ESP_ERR_INVALID_ARG);
    assert(settings_save_led_duration_ms(300) == ESP_ERR_INVALID_STATE);
    create_mutex_fail = true;
    assert(settings_init(&duration) == ESP_ERR_NO_MEM && duration == 300);
    assert(init_calls == 0);

    reset_case();
    assert(settings_init(&duration) == ESP_OK && duration == 300);
    assert(read_calls == 1 && log_calls && erase_calls == 0);
    const uint32_t valid[] = {0, 1, 300, 999};
    for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); ++i) {
        reset_case(); saved_present = true; saved_value = valid[i];
        assert(settings_init(&duration) == ESP_OK && duration == valid[i]);
        assert(!log_calls && !erase_calls && !write_calls && wifi_blob == 0xa51c23d4);
    }
    const uint32_t invalid[] = {1000, UINT32_MAX};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        reset_case(); saved_present = true; saved_value = invalid[i];
        assert(settings_init(&duration) == ESP_OK && duration == 300 && log_calls);
        assert(!erase_calls && saved_value == invalid[i]);
    }
    reset_case(); read_error = ESP_ERR_NVS_TYPE_MISMATCH;
    assert(settings_init(&duration) == ESP_OK && duration == 300 && log_calls);
    reset_case(); read_error = ESP_FAIL;
    assert(settings_init(&duration) == ESP_OK && duration == 300 && log_calls);
    reset_case(); open_error = ESP_FAIL;
    assert(settings_init(&duration) == ESP_OK && duration == 300 && log_calls);
    assert(!read_calls && !open_handles);

    const esp_err_t recoverable[] = {ESP_ERR_NVS_NO_FREE_PAGES, ESP_ERR_NVS_NEW_VERSION_FOUND};
    for (size_t i = 0; i < sizeof(recoverable) / sizeof(recoverable[0]); ++i) {
        reset_case(); init_results[0] = recoverable[i];
        saved_present = true; saved_value = 500;
        assert(settings_init(&duration) == ESP_OK && duration == 300);
        assert(init_calls == 2 && erase_calls == 1 && !saved_present && !wifi_blob);
    }
    reset_case(); init_results[0] = ESP_FAIL;
    assert(settings_init(&duration) == ESP_FAIL && duration == 300);
    assert(settings_save_led_duration_ms(500) == ESP_ERR_INVALID_STATE);
    assert(!erase_calls && !read_calls && !write_calls);
    reset_case(); init_results[0] = ESP_ERR_NVS_NO_FREE_PAGES; erase_error = ESP_FAIL;
    assert(settings_init(&duration) == ESP_FAIL && duration == 300);
    assert(init_calls == 1 && erase_calls == 1 && !read_calls);
    reset_case(); init_results[0] = ESP_ERR_NVS_NEW_VERSION_FOUND; init_results[1] = ESP_FAIL;
    assert(settings_init(&duration) == ESP_FAIL && duration == 300);
    assert(init_calls == 2 && erase_calls == 1 && !read_calls);
}

static void test_save(void)
{
    uint32_t duration;
    reset_case();
    assert(settings_init(&duration) == ESP_OK);
    assert(settings_save_led_duration_ms(1000) == ESP_ERR_INVALID_ARG);
    assert(settings_save_led_duration_ms(UINT32_MAX) == ESP_ERR_INVALID_ARG);
    assert(!write_calls && !publish_calls);
    assert(settings_save_led_duration_ms(0) == ESP_OK && runtime_value == 0);
    assert(settings_save_led_duration_ms(999) == ESP_OK && runtime_value == 999);
    assert(settings_save_led_duration_ms(999) == ESP_OK && runtime_value == 999);
    assert(saved_value == 999 && publish_calls == 3 && commit_calls == 3);
    assert(wifi_blob == 0xa51c23d4 && !erase_calls);
    assert(events[event_count - 3] == COMMIT && events[event_count - 2] == CLOSE &&
           events[event_count - 1] == PUBLISH);
    assert(settings_init(&duration) == ESP_OK && duration == 999);

    const unsigned published = publish_calls;
    open_error = ESP_FAIL;
    assert(settings_save_led_duration_ms(50) == ESP_FAIL && runtime_value == 999);
    assert(publish_calls == published && !open_handles);
    open_error = ESP_OK; write_error = ESP_FAIL;
    unsigned commits = commit_calls;
    assert(settings_save_led_duration_ms(50) == ESP_FAIL && runtime_value == 999);
    assert(commit_calls == commits && publish_calls == published && !open_handles);
    write_error = ESP_OK; commit_error = ESP_FAIL;
    assert(settings_save_led_duration_ms(50) == ESP_FAIL && runtime_value == 999);
    assert(saved_value == 50 && publish_calls == published && !open_handles);

    /* A stopped/faulted engine accepts a saved setting without lighting or
     * restarting. Response-loss retries can repeat the same value safely. */
    commit_error = ESP_OK; output_running = false; output_on = false;
    assert(settings_save_led_duration_ms(700) == ESP_OK);
    assert(settings_save_led_duration_ms(700) == ESP_OK);
    assert(runtime_value == 700 && !output_running && !output_on);
    assert(settings_init(&duration) == ESP_OK && duration == 700);
}

static void test_boot(void)
{
    reset_case(); saved_present = true; saved_value = 420;
    app_main();
    assert(start_calls == 1 && runtime_value == 420 && network_calls == 1 && web_calls == 1);
    assert(events[event_count - 3] == START && events[event_count - 2] == NETWORK &&
           events[event_count - 1] == WEB);
    assert(init_calls == 1 && !publish_calls);

    reset_case(); init_results[0] = ESP_FAIL;
    app_main();
    assert(start_calls == 1 && runtime_value == 300 && output_running);
    assert(!network_calls && !web_calls && log_calls);
    reset_case(); network_error = ESP_FAIL;
    app_main();
    assert(start_calls == 1 && output_running && network_calls == 1 && !web_calls && log_calls);
    reset_case(); web_error = ESP_FAIL;
    app_main();
    assert(start_calls == 1 && output_running && web_calls == 1 && log_calls);
}

int main(void)
{
    test_initialization();
    test_save();
    test_boot();
    assert(!mutex_taken && !open_handles);
    puts("Settings: boot fallback, NVS recovery/read/write failures, commit-before-publish, persistence and faulted-engine saves passed.");
}
