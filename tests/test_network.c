/* Run the real network module. Radio starts intentionally reset power to 20 dBm
 * so a missing policy on update or rollback is observable. No real RF is used. */
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "../main/network.c"

const char test_wifi_base[] = "wifi", test_ip_base[] = "ip";
static int fake_mutex, fake_task;
static esp_netif_t fake_netif;
static bool locked, radio_on, saved_present, handle_open, create_task_fail;
static wifi_config_t radio_config;
static sync_wifi_config_t saved_config, pending_config;
static esp_netif_ip_info_t netif_ip;
static unsigned bandwidth_sets, starts, stops, power_sets, fail_start, fail_power, notifications;
static bool fail_all_power, fail_reads, fail_all_starts;
static esp_err_t write_error, commit_error;
static int8_t radio_power;
static uint8_t reported_secondary;
static esp_event_handler_t wifi_handler, ip_handler;
static char logs[16384];
static size_t logs_size;
static jmp_buf worker_exit;

const char *esp_err_to_name(esp_err_t err) { return err == ESP_OK ? "ESP_OK" : "ESP_FAIL"; }
void test_network_log(const char *tag, const char *format, ...)
{
    assert(tag && format && logs_size < sizeof(logs));
    va_list args;
    va_start(args, format);
    int size = vsnprintf(logs + logs_size, sizeof(logs) - logs_size, format, args);
    va_end(args);
    assert(size >= 0 && (size_t)size + 2 < sizeof(logs) - logs_size);
    logs_size += size;
    logs[logs_size++] = '\n';
    logs[logs_size] = 0;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &fake_mutex; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t handle, TickType_t wait)
{ assert(handle == &fake_mutex && wait == portMAX_DELAY && !locked); locked = true; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t handle)
{ assert(handle == &fake_mutex && locked); locked = false; return pdTRUE; }
BaseType_t xTaskCreate(void (*task)(void *), const char *name, uint32_t stack,
                      void *arg, unsigned priority, TaskHandle_t *handle)
{
    assert(task == apply_worker && !strcmp(name, "ap_apply") && stack >= 4096);
    assert(!arg && priority == 4 && handle && !locked);
    if (create_task_fail) return 0;
    *handle = &fake_task;
    return pdPASS;
}
void xTaskNotifyGive(TaskHandle_t handle) { assert(handle == &fake_task); ++notifications; }
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait)
{
    assert(clear == pdTRUE && wait == portMAX_DELAY && !locked);
    if (!notifications) longjmp(worker_exit, 1);
    notifications = 0;
    return 1;
}
void vTaskDelay(TickType_t ticks) { assert((ticks == 1200 || ticks == 500) && !locked); }
esp_err_t esp_event_loop_create_default(void) { return ESP_OK; }
esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id,
                                      esp_event_handler_t handler, void *arg)
{
    assert(handler && !arg);
    if (base == WIFI_EVENT) { assert(id == ESP_EVENT_ANY_ID); wifi_handler = handler; }
    else { assert(base == IP_EVENT && id == IP_EVENT_AP_STAIPASSIGNED); ip_handler = handler; }
    return ESP_OK;
}
esp_err_t esp_netif_init(void) { return ESP_OK; }
esp_netif_t *esp_netif_create_default_wifi_ap(void) { return &fake_netif; }
esp_err_t esp_netif_dhcps_stop(esp_netif_t *netif)
{ assert(netif == &fake_netif); return ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED; }
esp_err_t esp_netif_dhcps_start(esp_netif_t *netif)
{ assert(netif == &fake_netif); return ESP_OK; }
esp_err_t esp_netif_set_ip_info(esp_netif_t *netif, const esp_netif_ip_info_t *ip)
{
    esp_ip4_addr_t expected;
    IP4_ADDR(&expected, 192, 168, 0, 1);
    assert(netif == &fake_netif && ip->ip.addr == expected.addr && ip->gw.addr == expected.addr);
    IP4_ADDR(&expected, 255, 255, 255, 0);
    assert(ip->netmask.addr == expected.addr);
    netif_ip = *ip;
    return ESP_OK;
}
esp_err_t esp_netif_dhcps_option(esp_netif_t *netif, int op, int id, void *data, uint32_t size)
{
    assert(netif == &fake_netif && op == ESP_NETIF_OP_SET && id == ESP_NETIF_REQUESTED_IP_ADDRESS);
    assert(size == sizeof(dhcps_lease_t));
    const dhcps_lease_t *lease = data;
    esp_ip4_addr_t first, last;
    IP4_ADDR(&first, 192, 168, 0, 100); IP4_ADDR(&last, 192, 168, 0, 150);
    assert(lease->enable && lease->start_ip.addr == first.addr && lease->end_ip.addr == last.addr);
    return ESP_OK;
}
esp_err_t esp_wifi_init(const wifi_init_config_t *init) { assert(init->marker == 123); return ESP_OK; }
esp_err_t esp_wifi_set_storage(int storage) { assert(storage == WIFI_STORAGE_RAM); return ESP_OK; }
esp_err_t esp_wifi_set_mode(int mode) { assert(mode == WIFI_MODE_AP); return ESP_OK; }
esp_err_t esp_wifi_set_config(int interface, wifi_config_t *config)
{
    assert(interface == WIFI_IF_AP && !radio_on && config->ap.channel == 1);
    assert(config->ap.ssid_hidden == 0 && config->ap.max_connection == 4);
    radio_config = *config;
    return ESP_OK;
}
esp_err_t esp_wifi_set_bandwidth(int interface, int width)
{
    assert(interface == WIFI_IF_AP && width == WIFI_BW_HT20 && !radio_on);
    ++bandwidth_sets;
    return ESP_OK;
}
esp_err_t esp_wifi_start(void)
{
    assert(!radio_on && wifi_handler && ip_handler);
    ++starts;
    if (fail_all_starts || starts == fail_start) return ESP_FAIL;
    radio_on = true;
    radio_power = 80;
    wifi_handler(NULL, WIFI_EVENT, WIFI_EVENT_AP_START, NULL);
    return ESP_OK;
}
esp_err_t esp_wifi_stop(void)
{
    ++stops;
    radio_on = false;
    wifi_handler(NULL, WIFI_EVENT, WIFI_EVENT_AP_STOP, NULL);
    return ESP_OK;
}
esp_err_t esp_wifi_set_max_tx_power(int8_t power)
{
    assert(radio_on && power == CONFIG_SYNC_WIFI_TX_POWER_QDBM && !locked);
    ++power_sets;
    if (fail_all_power || power_sets == fail_power) return ESP_FAIL;
    radio_power = power;
    return ESP_OK;
}
esp_err_t esp_wifi_get_config(int interface, wifi_config_t *config)
{ assert(interface == WIFI_IF_AP && radio_on); *config = radio_config; return fail_reads ? ESP_FAIL : ESP_OK; }
esp_err_t esp_wifi_get_max_tx_power(int8_t *power)
{ assert(radio_on); *power = radio_power; return fail_reads ? ESP_FAIL : ESP_OK; }
esp_err_t esp_wifi_get_mac(int interface, uint8_t mac[6])
{
    assert(interface == WIFI_IF_AP && radio_on);
    const uint8_t expected[] = {0x9c, 0x96, 0xd5, 0xb0, 0x97, 0xb9};
    memcpy(mac, expected, 6);
    return fail_reads ? ESP_FAIL : ESP_OK;
}
esp_err_t esp_wifi_get_channel(uint8_t *primary, wifi_second_chan_t *secondary)
{
    assert(radio_on);
    *primary = radio_config.ap.channel;
    /* Match the byte-sized writes observed in this build's C3 Wi-Fi driver. */
    memcpy(secondary, &reported_secondary, sizeof(reported_secondary));
    return fail_reads ? ESP_FAIL : ESP_OK;
}
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *handle)
{
    assert(!strcmp(name, "sync") && !handle_open);
    if (mode == NVS_READONLY && !saved_present) return ESP_ERR_NVS_NOT_FOUND;
    assert(mode == NVS_READONLY || mode == NVS_READWRITE);
    handle_open = true;
    *handle = 1;
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *data, size_t *size)
{
    assert(handle == 1 && handle_open && !strcmp(key, "wifi_v1") && *size == sizeof(saved_config));
    memcpy(data, &saved_config, *size);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *data, size_t size)
{
    assert(handle == 1 && handle_open && !strcmp(key, "wifi_v1") && size == sizeof(saved_config));
    if (write_error == ESP_OK) memcpy(&pending_config, data, size);
    return write_error;
}
esp_err_t nvs_commit(nvs_handle_t handle)
{
    assert(handle == 1 && handle_open);
    if (commit_error == ESP_OK) { saved_config = pending_config; saved_present = true; }
    return commit_error;
}
void nvs_close(nvs_handle_t handle) { assert(handle == 1 && handle_open); handle_open = false; }

static void reset_case(void)
{
    assert(!locked && !handle_open);
    memset(&state, 0, sizeof(state));
    memset(&staged, 0, sizeof(staged));
    mutex = NULL; apply_task = NULL;
    radio_on = saved_present = create_task_fail = fail_all_power = fail_reads = fail_all_starts = false;
    bandwidth_sets = starts = stops = power_sets = fail_start = fail_power = notifications = 0;
    reported_secondary = WIFI_SECOND_CHAN_NONE;
    write_error = commit_error = ESP_OK;
    wifi_handler = ip_handler = NULL;
    memset(&radio_config, 0, sizeof(radio_config));
    logs_size = 0; logs[0] = 0;
}
static void run_apply(void)
{
    network_apply_saved();
    if (!setjmp(worker_exit)) apply_worker(NULL);
    assert(!locked && !handle_open && !state.applying);
}
static void assert_power(void)
{ assert(radio_on && radio_power == CONFIG_SYNC_WIFI_TX_POWER_QDBM); }
static void test_boot(void)
{
    reset_case();
    assert(network_start() == ESP_OK);
    assert_power();
    assert(starts == 1 && power_sets == 1 && !strcmp(state.config.ssid, "ESP32_SYNC"));
    assert(!state.config.password[0] && radio_config.ap.authmode == WIFI_AUTH_OPEN);
    assert(strstr(logs, "SSID=\"ESP32_SYNC\" bytes=10 hidden=0 channel=1"));
    assert(strstr(logs, "9c:96:d5:b0:97:b9") && strstr(logs, "actual="));
    assert(strstr(logs, "AP actual channel=1 secondary=0"));

    reset_case(); saved_present = true;
    memset(saved_config.ssid, 'S', 32); saved_config.ssid[32] = 0;
    memset(saved_config.password, 'P', 63); saved_config.password[63] = 0;
    assert(network_start() == ESP_OK); assert_power();
    assert(radio_config.ap.ssid_len == 32 && radio_config.ap.authmode == WIFI_AUTH_WPA2_PSK);
    assert(strstr(logs, saved_config.ssid) && !strstr(logs, saved_config.password));

    reset_case(); saved_present = true; saved_config = (sync_wifi_config_t){0};
    assert(network_start() == ESP_OK && !strcmp(state.config.ssid, "ESP32_SYNC"));
}
static void test_channel_readback(void)
{
    const uint8_t channels[] = { WIFI_SECOND_CHAN_ABOVE, WIFI_SECOND_CHAN_BELOW };
    for (unsigned i = 0; i < sizeof(channels) / sizeof(channels[0]); ++i) {
        reset_case(); reported_secondary = channels[i];
        assert(network_start() == ESP_OK); assert_power();
        char expected[64];
        snprintf(expected, sizeof(expected), "AP actual channel=1 secondary=%u", channels[i]);
        assert(strstr(logs, expected) && !strstr(logs, "AP channel readback invalid"));
    }
    reset_case(); reported_secondary = 255;
    assert(network_start() == ESP_OK); assert_power();
    assert(strstr(logs, "AP channel readback invalid: primary=1 secondary=255"));
}
static void test_update_and_rollback(void)
{
    const sync_wifi_config_t next = { .ssid = "Changed", .password = "never-log-this-password" };
    reset_case(); assert(network_start() == ESP_OK);
    assert(network_save(&next) == ESP_OK && state.applying);
    assert(network_save(&next) == ESP_ERR_INVALID_STATE);
    run_apply(); assert_power();
    assert(starts == 2 && power_sets == 2 && !strcmp(state.config.ssid, next.ssid));
    assert(!strcmp(saved_config.ssid, next.ssid) && !strstr(logs, next.password));

    reset_case(); assert(network_start() == ESP_OK);
    fail_start = 2;
    assert(network_save(&next) == ESP_OK); run_apply(); assert_power();
    assert(starts == 3 && power_sets == 2 && state.last_error == ESP_FAIL);
    assert(!strcmp(state.config.ssid, "ESP32_SYNC") && !strcmp(saved_config.ssid, "ESP32_SYNC"));

    reset_case(); assert(network_start() == ESP_OK);
    fail_power = 2;
    assert(network_save(&next) == ESP_OK); run_apply(); assert_power();
    assert(starts == 3 && power_sets == 3 && state.last_error == ESP_FAIL);
    assert(!strcmp(saved_config.ssid, "ESP32_SYNC") && strstr(logs, "stopping AP"));

    reset_case(); assert(network_start() == ESP_OK);
    fail_all_power = true;
    assert(network_save(&next) == ESP_OK); run_apply();
    assert(!radio_on && strstr(logs, "Rollback: radio=ESP_FAIL"));
}
static void test_errors_and_events(void)
{
    reset_case(); fail_start = 1;
#if CONFIG_SYNC_BOARD_CORE
    assert(network_start() == ESP_OK && starts == 2 && bandwidth_sets == 1);
    assert_power();
    reset_case(); fail_all_starts = true;
    assert(network_start() == ESP_FAIL && starts == 3 && !radio_on && !apply_task);
    assert(!power_sets && !strstr(logs, "AP ready"));
#else
    assert(network_start() == ESP_FAIL && starts == 1 && !bandwidth_sets);
#endif
    reset_case(); fail_power = 1;
    assert(network_start() == ESP_FAIL && !radio_on && !apply_task);
    assert(starts == 1 && power_sets == 1 && stops == 1 && !strstr(logs, "AP ready"));

    reset_case(); fail_reads = true;
    assert(network_start() == ESP_OK); assert_power();
    assert(strstr(logs, "AP config readback: ESP_FAIL") && strstr(logs, "AP TX power readback: ESP_FAIL"));

    reset_case(); assert(network_start() == ESP_OK);
    write_error = ESP_FAIL;
    const sync_wifi_config_t next = { .ssid = "Unsaved" };
    assert(network_save(&next) == ESP_FAIL && !state.applying && starts == 1);
    write_error = ESP_OK; commit_error = ESP_FAIL;
    assert(network_save(&next) == ESP_FAIL && !state.applying && starts == 1);
    assert(!strcmp(state.config.ssid, "ESP32_SYNC"));

    wifi_event_ap_staconnected_t joined = { .mac = {1, 2, 3, 4, 5, 6}, .aid = 2 };
    wifi_event_ap_stadisconnected_t left = { .mac = {1, 2, 3, 4, 5, 6}, .aid = 2, .reason = 8 };
    ip_event_ap_staipassigned_t assigned = { .esp_netif = &fake_netif, .mac = {1, 2, 3, 4, 5, 6} };
    IP4_ADDR(&assigned.ip, 192, 168, 0, 100);
    wifi_handler(NULL, WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, &joined);
    wifi_handler(NULL, WIFI_EVENT, WIFI_EVENT_AP_STADISCONNECTED, &left);
    ip_handler(NULL, IP_EVENT, IP_EVENT_AP_STAIPASSIGNED, &assigned);
    assert(strstr(logs, "station connected 01:02:03:04:05:06 aid=2"));
    assert(strstr(logs, "reason=8") && strstr(logs, "DHCP assigned 192.168.0.100"));
}
int main(void)
{
    test_boot(); test_channel_readback(); test_update_and_rollback(); test_errors_and_events();
    assert(!locked && !handle_open);
    printf("Network: TX power %d qdBm on boot/update/rollback, byte-sized channel readback, radio failures, persistence and event logs passed.\n",
           CONFIG_SYNC_WIFI_TX_POWER_QDBM);
}
