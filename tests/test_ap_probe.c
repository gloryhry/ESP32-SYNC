/* Run the independent probe with substituted radio/RTOS/NVS transports. */
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "../diagnostics/softap/main/ap_probe.c"

const char test_wifi_base[] = "wifi", test_ip_base[] = "ip";
static esp_netif_t netif;
static esp_err_t nvs_error;
static bool radio_on, fail_power, fail_reads;
static unsigned starts, delays;
static int8_t radio_power;
static char logs[8192];
static size_t log_size;
static jmp_buf heartbeat_exit;

const char *esp_err_to_name(esp_err_t err) { return err == ESP_OK ? "ESP_OK" : "ESP_FAIL"; }
void test_network_log(const char *tag, const char *format, ...)
{
    assert(tag && format);
    va_list args;
    va_start(args, format);
    int size = vsnprintf(logs + log_size, sizeof(logs) - log_size, format, args);
    va_end(args);
    assert(size >= 0 && (size_t)size + 2 < sizeof(logs) - log_size);
    log_size += size;
    logs[log_size++] = '\n';
    logs[log_size] = 0;
}
int esp_reset_reason(void) { return 1; }
int64_t esp_timer_get_time(void) { return INT64_C(5000000); }
void vTaskDelay(TickType_t ticks)
{
    assert(ticks == 5000);
    if (++delays > 1) longjmp(heartbeat_exit, 1);
}
esp_err_t nvs_flash_init(void) { return nvs_error; }
esp_err_t nvs_flash_erase(void) { assert(!"Probe must never erase production NVS"); return ESP_FAIL; }
esp_err_t esp_netif_init(void) { assert(nvs_error == ESP_OK); return ESP_OK; }
esp_err_t esp_event_loop_create_default(void) { return ESP_OK; }
esp_netif_t *esp_netif_create_default_wifi_ap(void) { return &netif; }
esp_err_t esp_netif_get_ip_info(esp_netif_t *ap, esp_netif_ip_info_t *ip)
{
    assert(ap == &netif);
    IP4_ADDR(&ip->ip, 192, 168, 4, 1);
    return fail_reads ? ESP_FAIL : ESP_OK;
}
esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id,
                                      esp_event_handler_t handler, void *arg)
{
    assert(handler == probe_event && !arg);
    assert((base == WIFI_EVENT && id == ESP_EVENT_ANY_ID) ||
           (base == IP_EVENT && id == IP_EVENT_AP_STAIPASSIGNED));
    return ESP_OK;
}
esp_err_t esp_wifi_init(const wifi_init_config_t *init) { assert(init->marker == 123); return ESP_OK; }
esp_err_t esp_wifi_set_storage(int storage) { assert(storage == WIFI_STORAGE_RAM); return ESP_OK; }
esp_err_t esp_wifi_set_mode(int mode) { assert(mode == WIFI_MODE_AP); return ESP_OK; }
esp_err_t esp_wifi_set_config(int interface, wifi_config_t *config)
{
    assert(interface == WIFI_IF_AP && !radio_on);
    assert(config->ap.ssid_len == strlen("ESP32_SYNC_DIAG"));
    assert(!memcmp(config->ap.ssid, "ESP32_SYNC_DIAG", config->ap.ssid_len));
    assert(!config->ap.password[0] && !config->ap.ssid_hidden && !config->ap.pmf_cfg.required);
    assert(config->ap.channel == 1 && config->ap.authmode == WIFI_AUTH_OPEN);
    return ESP_OK;
}
esp_err_t esp_wifi_start(void) { radio_on = true; ++starts; return ESP_OK; }
esp_err_t esp_wifi_stop(void) { radio_on = false; return ESP_OK; }
esp_err_t esp_wifi_set_max_tx_power(int8_t power)
{
    assert(radio_on && power == CONFIG_SYNC_WIFI_TX_POWER_QDBM);
    radio_power = power;
    return fail_power ? ESP_FAIL : ESP_OK;
}
esp_err_t esp_wifi_get_max_tx_power(int8_t *power)
{ assert(radio_on); *power = radio_power; return fail_reads ? ESP_FAIL : ESP_OK; }
esp_err_t esp_wifi_get_mac(int interface, uint8_t mac[6])
{ assert(interface == WIFI_IF_AP && radio_on); memset(mac, 0x12, 6); return fail_reads ? ESP_FAIL : ESP_OK; }

static void reset_case(void)
{
    nvs_error = ESP_OK;
    radio_on = fail_power = fail_reads = false;
    starts = delays = log_size = 0;
    logs[0] = 0;
}

int main(void)
{
    reset_case();
    if (!setjmp(heartbeat_exit)) app_main();
    assert(radio_on && radio_power == CONFIG_SYNC_WIFI_TX_POWER_QDBM);
    assert(strstr(logs, "AP ready: SSID=ESP32_SYNC_DIAG"));
    assert(strstr(logs, "AP IPv4=192.168.4.1") && strstr(logs, "health uptime_ms=5000 startup=ESP_OK"));

    const esp_err_t nvs_errors[] = {ESP_ERR_NVS_NO_FREE_PAGES, ESP_ERR_NVS_NEW_VERSION_FOUND};
    for (unsigned i = 0; i < sizeof(nvs_errors) / sizeof(nvs_errors[0]); ++i) {
        reset_case(); nvs_error = nvs_errors[i];
        assert(probe_start() == nvs_error && !radio_on && starts == 0);
        assert(strstr(logs, "existing NVS was not erased"));
    }

    reset_case(); fail_power = true;
    assert(probe_start() == ESP_FAIL && !radio_on && !strstr(logs, "AP ready"));
    reset_case(); fail_reads = true;
    assert(probe_start() == ESP_OK && radio_on && strstr(logs, "AP TX power readback: ESP_FAIL"));
    printf("AP probe: %d qdBm, independent open AP, heartbeat, NVS preservation and failure paths passed.\n",
           CONFIG_SYNC_WIFI_TX_POWER_QDBM);
}
