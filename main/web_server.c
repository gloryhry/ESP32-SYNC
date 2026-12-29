#ifdef ESP_PLATFORM
#include "esp_app_desc.h"
#endif
#include "web_server.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_http_server.h"
#include "network.h"
#include "settings.h"
#include "sync_output.h"

#define BODY_LIMIT 1024
extern const char index_html[] asm("_binary_index_html_start");
extern const char style_css[] asm("_binary_style_css_start");
extern const char app_js[] asm("_binary_app_js_start");
extern const char time_js[] asm("_binary_time_js_start");

static esp_err_t reply(httpd_req_t *req, const char *status, cJSON *json)
{
    char *body = json ? cJSON_PrintUnformatted(json) : NULL;
    cJSON_Delete(json);
    if (!body) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
    free(body);
    return err;
}

static esp_err_t message(httpd_req_t *req, const char *status, const char *text)
{
    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "message", text);
    return reply(req, status, json);
}

static cJSON *read_json(httpd_req_t *req)
{
    if (!req->content_len || req->content_len > BODY_LIMIT) {
        message(req, "413 Payload Too Large", "请求长度必须为 1–1024 字节");
        return NULL;
    }
    char type[64];
    if (httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof(type)) != ESP_OK ||
        (strcmp(type, "application/json") && strcmp(type, "application/json; charset=utf-8"))) {
        message(req, "415 Unsupported Media Type", "需要 application/json");
        return NULL;
    }
    if (httpd_req_get_hdr_value_len(req, "Origin")) {
        char origin[64];
        if (httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK ||
            (strcmp(origin, "http://192.168.0.1") && strcmp(origin, "http://192.168.0.1:80"))) {
            message(req, "403 Forbidden", "请从设备本地网页提交设置");
            return NULL;
        }
    }
    char body[BODY_LIMIT + 1];
    size_t received = 0;
    while (received < req->content_len) {
        int n = httpd_req_recv(req, body + received, req->content_len - received);
        if (n <= 0) {
            message(req, "408 Request Timeout", "请求未完整接收，请重试");
            return NULL;
        }
        received += n;
    }
    body[received] = 0;
    if (memchr(body, 0, received) || strstr(body, "\\u0000")) {
        message(req, "400 Bad Request", "输入不能包含空字符");
        return NULL;
    }
    /* Bound cJSON recursion before parsing; byte limits alone do not bound stack use. */
    unsigned depth = 0;
    bool in_string = false, escape = false;
    for (size_t i = 0; i < received; ++i) {
        char ch = body[i];
        if (in_string) {
            if (escape) escape = false;
            else if (ch == '\\') escape = true;
            else if (ch == '"') in_string = false;
        } else if (ch == '"') in_string = true;
        else if (ch == '{' || ch == '[') {
            if (++depth > 4) {
                message(req, "400 Bad Request", "JSON 嵌套过深");
                return NULL;
            }
        } else if ((ch == '}' || ch == ']') && depth) --depth;
    }
    cJSON *root = cJSON_ParseWithLengthOpts(body, received + 1, NULL, true);
    if (!cJSON_IsObject(root)) {
        cJSON_Delete(root);
        message(req, "400 Bad Request", "JSON 格式错误");
        return NULL;
    }
    /* Duplicate keys have no ambiguous first/last-wins interpretation. */
    for (cJSON *a = root->child; a; a = a->next)
        for (cJSON *b = a->next; b; b = b->next)
            if (!strcmp(a->string, b->string)) {
                cJSON_Delete(root);
                message(req, "400 Bad Request", "字段不能重复");
                return NULL;
            }
    return root;
}

static esp_err_t get_status(httpd_req_t *req)
{
    sync_status_t s;
    network_status_t n;
    sync_output_status(&s);
    network_status(&n);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "utc_ms", s.utc_ms);
    cJSON_AddNumberToObject(j, "uptime_ms", s.uptime_us / 1000);
    cJSON_AddStringToObject(j, "board", SYNC_BOARD_NAME);
#ifdef ESP_PLATFORM
    cJSON_AddStringToObject(j, "version", esp_app_get_description()->version);
#endif
    cJSON_AddBoolToObject(j, "running", s.running);
    cJSON_AddBoolToObject(j, "time_pending", s.time_pending);
    cJSON_AddStringToObject(j, "wait_reason", s.wait_reason == SYNC_WAIT_BOOT ? "boot" :
        s.wait_reason == SYNC_WAIT_DRAIN ? "drain" : s.wait_reason == SYNC_WAIT_TIME ? "time" : "none");
    cJSON_AddNumberToObject(j, "resume_in_ms", s.resume_in_ms);
    cJSON_AddStringToObject(j, "time_error", esp_err_to_name(s.time_error));
    cJSON_AddStringToObject(j, "time_source", s.source == TIME_BROWSER ? "browser" : s.source == TIME_MANUAL ? "manual" : "boot");
    cJSON_AddNumberToObject(j, "generation", s.generation);
    cJSON_AddNumberToObject(j, "calibration_count", s.calibration_count);
    cJSON *led = cJSON_AddObjectToObject(j, "led");
    cJSON_AddNumberToObject(led, "pin", SYNC_LED_GPIO);
    cJSON_AddBoolToObject(led, "on", s.led_on);
    cJSON_AddNumberToObject(led, "duration_ms", s.led_duration_ms);
    cJSON *pps = cJSON_AddObjectToObject(j, "pps");
    cJSON_AddNumberToObject(pps, "sequence", s.pps_sequence);
    cJSON_AddNumberToObject(pps, "utc_ms", s.pps_utc_sec * 1000);
    cJSON_AddBoolToObject(pps, "high", s.pps_high);
    cJSON_AddNumberToObject(pps, "period_us", SYNC_PERIOD_US);
    cJSON_AddNumberToObject(pps, "high_us", SYNC_MID360_HIGH_US);
    cJSON *gemini = cJSON_AddObjectToObject(j, "gemini_trigger");
    cJSON_AddBoolToObject(gemini, "enabled", true);
    cJSON_AddNumberToObject(gemini, "pin", SYNC_GEMINI_GPIO);
    cJSON_AddNumberToObject(gemini, "period_us", SYNC_GEMINI_PERIOD_US);
    cJSON_AddNumberToObject(gemini, "high_us", SYNC_GEMINI_HIGH_US);
    cJSON_AddBoolToObject(gemini, "high", s.gemini_trigger.high);
    cJSON_AddNumberToObject(gemini, "count", s.gemini_trigger.count);
    cJSON_AddNumberToObject(gemini, "pps_sequence", s.gemini_trigger.pps_sequence);
    cJSON_AddNumberToObject(gemini, "pulse_index", s.gemini_trigger.pulse_index);
    cJSON_AddNumberToObject(gemini, "generation", s.gemini_trigger.generation);
    const int pps_pins[] = {4, 6}, mid360_pins[] = {7}, seeker_pins[] = {5};
    cJSON_AddItemToObject(pps, "pins", cJSON_CreateIntArray(pps_pins, 2));
    /* Keep the historical uart object for MID360 clients. */
    cJSON *uart = cJSON_AddObjectToObject(j, "uart");
    cJSON_AddStringToObject(uart, "protocol", "GPRMC");
    cJSON_AddStringToObject(uart, "last_sentence", s.last_rmc);
    cJSON_AddNumberToObject(uart, "sequence", s.mid360.sequence);
    cJSON_AddNumberToObject(uart, "utc_ms", s.mid360.utc_sec * 1000);
    cJSON_AddNumberToObject(uart, "count", s.mid360.count);
    cJSON_AddNumberToObject(uart, "tx_delay_us", s.mid360.tx_delay_us);
    cJSON_AddNumberToObject(uart, "baud", 9600);
    cJSON_AddNumberToObject(uart, "pps_pin", 6);
    cJSON_AddBoolToObject(uart, "pps_high", s.pps_high);
    cJSON_AddNumberToObject(uart, "pps_high_us", SYNC_MID360_HIGH_US);
    cJSON_AddNumberToObject(uart, "target_delay_us", SYNC_SEND_US);
    cJSON_AddNumberToObject(uart, "generation", s.mid360.generation);
    cJSON_AddNumberToObject(uart, "dropped", s.mid360.dropped);
    cJSON_AddNumberToObject(uart, "queue_drops", s.mid360.queue_drops);
    cJSON_AddNumberToObject(uart, "tx_errors", s.mid360.tx_errors);
    cJSON_AddItemToObject(uart, "pins", cJSON_CreateIntArray(mid360_pins, 1));
    cJSON *seeker = cJSON_AddObjectToObject(j, "seeker_uart");
    cJSON_AddBoolToObject(seeker, "enabled", s.seeker_tx_enabled);
    cJSON_AddStringToObject(seeker, "protocol", "GPZDA");
    cJSON_AddStringToObject(seeker, "last_sentence", s.last_zda);
    cJSON_AddNumberToObject(seeker, "packet_size", SYNC_ZDA_SIZE);
    cJSON_AddNumberToObject(seeker, "sequence", s.seeker.sequence);
    cJSON_AddNumberToObject(seeker, "sec", s.seeker.utc_sec);
    cJSON_AddNumberToObject(seeker, "nsec", 0);
    cJSON_AddNumberToObject(seeker, "count", s.seeker.count);
    cJSON_AddNumberToObject(seeker, "tx_delay_us", s.seeker.tx_delay_us);
    cJSON_AddNumberToObject(seeker, "baud", 9600);
    cJSON_AddNumberToObject(seeker, "pps_pin", 4);
    cJSON_AddBoolToObject(seeker, "pps_high", s.seeker_pps_high);
    cJSON_AddNumberToObject(seeker, "pps_high_us", SYNC_SEEKER_HIGH_US);
    cJSON_AddNumberToObject(seeker, "target_delay_us", SYNC_SEEKER_HIGH_US);
    cJSON_AddNumberToObject(seeker, "generation", s.seeker.generation);
    cJSON_AddNumberToObject(seeker, "dropped", s.seeker.dropped);
    cJSON_AddNumberToObject(seeker, "queue_drops", s.seeker.queue_drops);
    cJSON_AddNumberToObject(seeker, "tx_errors", s.seeker.tx_errors);
    cJSON_AddItemToObject(seeker, "pins", cJSON_CreateIntArray(seeker_pins, 1));
    cJSON *counts = cJSON_AddObjectToObject(j, "counters");
    cJSON_AddNumberToObject(counts, "dropped", s.dropped_count);
    cJSON_AddNumberToObject(counts, "queue_drops", s.queue_drops);
    cJSON_AddNumberToObject(counts, "timer_faults", s.timer_faults);
    cJSON_AddNumberToObject(counts, "tx_errors", s.tx_errors);
    cJSON_AddNumberToObject(counts, "max_alarm_late_us", s.max_alarm_late_us);
    cJSON_AddBoolToObject(j, "ap_applying", n.applying);
    cJSON_AddStringToObject(j, "ap_error", esp_err_to_name(n.last_error));
    return reply(req, "200 OK", j);
}

static esp_err_t get_config(httpd_req_t *req)
{
    network_status_t n;
    sync_status_t s;
    network_status(&n);
    sync_output_status(&s);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "ssid", n.config.ssid);
    cJSON_AddBoolToObject(j, "password_set", n.config.password[0] != 0);
    cJSON_AddBoolToObject(j, "applying", n.applying);
    cJSON_AddNumberToObject(j, "led_duration_ms", s.led_duration_ms);
    return reply(req, "200 OK", j);
}

static esp_err_t post_led(httpd_req_t *req)
{
    cJSON *j = read_json(req);
    if (!j) return ESP_FAIL;
    cJSON *value = cJSON_GetObjectItemCaseSensitive(j, "led_duration_ms");
    if (cJSON_GetArraySize(j) != 1 || !cJSON_IsNumber(value) ||
        !isfinite(value->valuedouble) || value->valuedouble < 0 ||
        value->valuedouble > SYNC_LED_MAX_MS ||
        floor(value->valuedouble) != value->valuedouble) {
        cJSON_Delete(j);
        return message(req, "400 Bad Request", "亮灯时长需为 0–999 的整数毫秒，0 表示关闭");
    }
    uint32_t duration_ms = (uint32_t)value->valuedouble;
    cJSON_Delete(j);
    if (settings_save_led_duration_ms(duration_ms) != ESP_OK)
        return message(req, "500 Internal Server Error", "保存失败，运行设置未更改");
    sync_status_t s;
    sync_output_status(&s);
    j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "led_duration_ms", duration_ms);
    cJSON_AddStringToObject(j, "message", s.running ?
        "已保存，从下一次 PPS 上升沿起使用新时长，当前亮灯按原时长结束" :
        "已保存；同步输出已停止，重启后使用新时长");
    return reply(req, "200 OK", j);
}

static esp_err_t post_time(httpd_req_t *req)
{
    cJSON *j = read_json(req);
    if (!j) return ESP_FAIL; /* Close requests whose body could not be consumed safely. */
    cJSON *value = cJSON_GetObjectItemCaseSensitive(j, "utc_ms");
    cJSON *source = cJSON_GetObjectItemCaseSensitive(j, "source");
    if (cJSON_GetArraySize(j) != 2 || !cJSON_IsNumber(value) || !isfinite(value->valuedouble) ||
        value->valuedouble < SYNC_MIN_UTC_MS || value->valuedouble > SYNC_MAX_UTC_MS ||
        floor(value->valuedouble) != value->valuedouble || !cJSON_IsString(source) ||
        (strcmp(source->valuestring, "browser") && strcmp(source->valuestring, "manual"))) {
        cJSON_Delete(j);
        return message(req, "400 Bad Request", "需要 2000–2099 年的整数 utc_ms 和 browser/manual 来源");
    }
    esp_err_t err = sync_output_set_time((int64_t)value->valuedouble,
        !strcmp(source->valuestring, "browser") ? TIME_BROWSER : TIME_MANUAL);
    cJSON_Delete(j);
    if (err != ESP_OK) return message(req, "409 Conflict", "校时正在进行或输出已停止，请检查首页状态");
    return message(req, "202 Accepted", "已接收：当前脉冲及已启用的报文输出完成后停发至少 10 秒，再于新 UTC 整秒恢复");
}

static esp_err_t post_config(httpd_req_t *req)
{
    cJSON *j = read_json(req);
    if (!j) return ESP_FAIL;
    cJSON *ssid = cJSON_GetObjectItemCaseSensitive(j, "ssid");
    cJSON *mode = cJSON_GetObjectItemCaseSensitive(j, "password_action");
    cJSON *password = cJSON_GetObjectItemCaseSensitive(j, "password");
    bool replace = cJSON_IsString(mode) && !strcmp(mode->valuestring, "replace");
    bool keep = cJSON_IsString(mode) && !strcmp(mode->valuestring, "keep");
    bool clear = cJSON_IsString(mode) && !strcmp(mode->valuestring, "clear");
    if (!cJSON_IsString(ssid) || strlen(ssid->valuestring) > 32 ||
        (!replace && !keep && !clear) || cJSON_GetArraySize(j) != (replace ? 3 : 2) ||
        (replace && (!cJSON_IsString(password) || strlen(password->valuestring) > 63)) ||
        (!replace && password)) {
        cJSON_Delete(j);
        return message(req, "400 Bad Request", "Wi-Fi 字段无效，请检查名称和密码操作");
    }
    network_status_t current;
    network_status(&current);
    sync_wifi_config_t next = current.config;
    memset(next.ssid, 0, sizeof(next.ssid));
    strcpy(next.ssid, ssid->valuestring);
    if (!keep) {
        memset(next.password, 0, sizeof(next.password));
        if (replace) strcpy(next.password, password->valuestring);
    }
    cJSON_Delete(j);
    if (!sync_wifi_valid(&next) || (replace && !next.password[0]))
        return message(req, "400 Bad Request", "名称需 1–32 字节；新密码需 8–63 个可打印 ASCII 字符");
    esp_err_t err = network_save(&next);
    if (err == ESP_ERR_INVALID_STATE) return message(req, "409 Conflict", "Wi-Fi 配置正在应用，请稍后重试");
    if (err != ESP_OK) return message(req, "500 Internal Server Error", "保存失败，仍使用旧配置");
    esp_err_t sent = message(req, "202 Accepted", "已保存，约 1 秒后重启 AP；请使用新配置重新连接，三路输出持续运行");
    network_apply_saved();
    return sent;
}

static esp_err_t asset(httpd_req_t *req)
{
    const char *body = req->user_ctx;
    const char *type = body == index_html ? "text/html; charset=utf-8" :
        body == style_css ? "text/css; charset=utf-8" : "application/javascript; charset=utf-8";
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Content-Security-Policy", "default-src 'self'; style-src 'self'; script-src 'self'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'");
    return httpd_resp_send(req, body, HTTPD_RESP_USE_STRLEN);
}

esp_err_t web_server_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = 80;
    config.stack_size = 8192;
    config.max_uri_handlers = 9;
    config.max_open_sockets = 7;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 2;
    config.send_wait_timeout = 2;
    httpd_handle_t server;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) return err;
    const httpd_uri_t routes[] = {
        { .uri = "/", .method = HTTP_GET, .handler = asset, .user_ctx = (void *)index_html },
        { .uri = "/style.css", .method = HTTP_GET, .handler = asset, .user_ctx = (void *)style_css },
        { .uri = "/app.js", .method = HTTP_GET, .handler = asset, .user_ctx = (void *)app_js },
        { .uri = "/time.js", .method = HTTP_GET, .handler = asset, .user_ctx = (void *)time_js },
        { .uri = "/api/status", .method = HTTP_GET, .handler = get_status },
        { .uri = "/api/config", .method = HTTP_GET, .handler = get_config },
        { .uri = "/api/config", .method = HTTP_POST, .handler = post_config },
        { .uri = "/api/time", .method = HTTP_POST, .handler = post_time },
        { .uri = "/api/led", .method = HTTP_POST, .handler = post_led }
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); ++i) {
        err = httpd_register_uri_handler(server, &routes[i]);
        if (err != ESP_OK) { httpd_stop(server); return err; }
    }
    return ESP_OK;
}
