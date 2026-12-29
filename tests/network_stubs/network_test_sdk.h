#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NVS_NOT_FOUND 0x1102
#define ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED 0x5005
const char *esp_err_to_name(esp_err_t err);
void test_network_log(const char *tag, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
#define ESP_LOGI(...) test_network_log(__VA_ARGS__)
#define ESP_LOGW(...) test_network_log(__VA_ARGS__)
#define ESP_LOGE(...) test_network_log(__VA_ARGS__)
#define ESP_RETURN_ON_ERROR(expression, tag, ...) do { \
    esp_err_t test_result = (expression); \
    if (test_result != ESP_OK) { test_network_log(tag, __VA_ARGS__); return test_result; } \
} while (0)

typedef int BaseType_t;
typedef uint32_t TickType_t;
typedef void *SemaphoreHandle_t;
typedef void *TaskHandle_t;
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(n) (n)
SemaphoreHandle_t xSemaphoreCreateMutex(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t wait);
BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex);
BaseType_t xTaskCreate(void (*task)(void *), const char *name, uint32_t stack,
                       void *arg, unsigned priority, TaskHandle_t *handle);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait);
void xTaskNotifyGive(TaskHandle_t task);
void vTaskDelay(TickType_t ticks);

typedef const char *esp_event_base_t;
extern const char test_wifi_base[], test_ip_base[];
#define WIFI_EVENT test_wifi_base
#define IP_EVENT test_ip_base
#define ESP_EVENT_ANY_ID (-1)
enum { WIFI_EVENT_AP_START = 1, WIFI_EVENT_AP_STOP,
       WIFI_EVENT_AP_STACONNECTED, WIFI_EVENT_AP_STADISCONNECTED };
#define IP_EVENT_AP_STAIPASSIGNED 10
typedef void (*esp_event_handler_t)(void *, esp_event_base_t, int32_t, void *);
esp_err_t esp_event_loop_create_default(void);
esp_err_t esp_event_handler_register(esp_event_base_t base, int32_t id,
                                      esp_event_handler_t handler, void *arg);

typedef struct { uint32_t addr; } esp_ip4_addr_t;
typedef struct { esp_ip4_addr_t ip, gw, netmask; } esp_netif_ip_info_t;
typedef struct { bool enable; esp_ip4_addr_t start_ip, end_ip; } dhcps_lease_t;
typedef struct { int unused; } esp_netif_t;
typedef struct { esp_netif_t *esp_netif; esp_ip4_addr_t ip; uint8_t mac[6]; }
    ip_event_ap_staipassigned_t;
#define ESP_NETIF_OP_SET 1
#define ESP_NETIF_REQUESTED_IP_ADDRESS 50
#define IP4_ADDR(p, a, b, c, d) ((p)->addr = (uint32_t)(a) | (uint32_t)(b) << 8 | \
                                          (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define IPSTR "%u.%u.%u.%u"
#define IP2STR(p) ((p)->addr & 255), (((p)->addr >> 8) & 255), \
                  (((p)->addr >> 16) & 255), (((p)->addr >> 24) & 255)
esp_err_t esp_netif_init(void);
esp_netif_t *esp_netif_create_default_wifi_ap(void);
esp_err_t esp_netif_dhcps_stop(esp_netif_t *netif);
esp_err_t esp_netif_dhcps_start(esp_netif_t *netif);
esp_err_t esp_netif_set_ip_info(esp_netif_t *netif, const esp_netif_ip_info_t *ip);
esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *ip);
esp_err_t esp_netif_dhcps_option(esp_netif_t *netif, int op, int id, void *data, uint32_t size);

typedef struct { int marker; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() ((wifi_init_config_t){ .marker = 123 })
enum { WIFI_IF_AP = 1, WIFI_MODE_AP = 2, WIFI_STORAGE_RAM = 1 };
enum { WIFI_AUTH_OPEN, WIFI_AUTH_WPA2_PSK = 3 };
typedef enum { WIFI_SECOND_CHAN_NONE = 0, WIFI_SECOND_CHAN_ABOVE, WIFI_SECOND_CHAN_BELOW }
    wifi_second_chan_t;
typedef union {
    struct {
        uint8_t ssid[32], password[64];
        uint8_t ssid_len, channel, ssid_hidden, max_connection;
        int authmode;
        struct { bool capable, required; } pmf_cfg;
    } ap;
} wifi_config_t;
typedef struct { uint8_t mac[6], aid; bool is_mesh_child; } wifi_event_ap_staconnected_t;
typedef struct { uint8_t mac[6], aid; bool is_mesh_child; uint16_t reason; }
    wifi_event_ap_stadisconnected_t;
#define MACSTR "%02x:%02x:%02x:%02x:%02x:%02x"
#define MAC2STR(p) (p)[0], (p)[1], (p)[2], (p)[3], (p)[4], (p)[5]
esp_err_t esp_wifi_init(const wifi_init_config_t *init);
esp_err_t esp_wifi_set_storage(int storage);
esp_err_t esp_wifi_set_mode(int mode);
esp_err_t esp_wifi_set_config(int interface, wifi_config_t *config);
esp_err_t esp_wifi_get_config(int interface, wifi_config_t *config);
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_stop(void);
esp_err_t esp_wifi_set_max_tx_power(int8_t power);
esp_err_t esp_wifi_get_max_tx_power(int8_t *power);
esp_err_t esp_wifi_get_mac(int interface, uint8_t mac[6]);
esp_err_t esp_wifi_get_channel(uint8_t *primary, wifi_second_chan_t *secondary);

typedef unsigned nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *handle);
esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *data, size_t *size);
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *data, size_t size);
esp_err_t nvs_commit(nvs_handle_t handle);
void nvs_close(nvs_handle_t handle);

#define WIFI_BW_HT20 1
esp_err_t esp_wifi_set_bandwidth(int interface, int width);
