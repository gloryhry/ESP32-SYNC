/* Real HTTP handlers and cJSON parser; only the transport, radio and clock are stubbed. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/web_server.c"

const char index_html[] = "page", style_css[] = "style", app_js[] = "app", time_js[] = "time";
static network_status_t net;
static sync_status_t output;
static esp_err_t save_error, clock_error, led_save_error, response_error;
static int apply_calls, clock_calls, led_save_calls;
static int64_t received_time;
static int route_capacity, route_count;
static httpd_uri_t registered[16];
const char *esp_err_to_name(esp_err_t e) { return e == ESP_OK ? "ESP_OK" : "ESP_FAIL"; }
void network_status(network_status_t *out) { *out = net; }
esp_err_t network_save(const sync_wifi_config_t *cfg) {
    if (save_error) return save_error;
    net.config = *cfg; return ESP_OK;
}
void network_apply_saved(void) { ++apply_calls; }
void sync_output_status(sync_status_t *out) { *out = output; }
esp_err_t settings_save_led_duration_ms(uint32_t duration_ms) {
    ++led_save_calls;
    if (led_save_error) return led_save_error;
    output.led_duration_ms = duration_ms;
    return ESP_OK;
}
esp_err_t sync_output_set_time(int64_t ms, sync_time_source_t source) {
    assert(source == TIME_BROWSER || source == TIME_MANUAL);
    ++clock_calls; received_time = ms; return clock_error;
}
esp_err_t httpd_resp_set_status(httpd_req_t *r, const char *s) { strcpy(r->status, s); return 0; }
esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *s) { strcpy(r->response_type, s); return 0; }
esp_err_t httpd_resp_set_hdr(httpd_req_t *r, const char *k, const char *v) { (void)r;(void)k;(void)v;return 0; }
esp_err_t httpd_resp_send(httpd_req_t *r, const char *s, int length) {
    (void)length; assert(strlen(s) < sizeof(r->response)); strcpy(r->response,s); return response_error;
}
esp_err_t httpd_resp_send_err(httpd_req_t *r, int code, const char *s) {
    snprintf(r->status,sizeof(r->status),"%d",code); return httpd_resp_send(r,s,-1);
}
static const char *header(httpd_req_t *r, const char *key) {
    return !strcmp(key,"Origin") ? r->origin : r->type;
}
size_t httpd_req_get_hdr_value_len(httpd_req_t *r, const char *key) {
    const char *s=header(r,key);return s?strlen(s):0;
}
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r,const char *key,char *out,size_t cap) {
    const char *s=header(r,key);if(!s||strlen(s)>=cap)return ESP_FAIL;strcpy(out,s);return 0;
}
int httpd_req_recv(httpd_req_t *r,char *out,size_t capacity) {
    size_t available=strlen(r->body)-r->read_offset;
    size_t n=available<capacity?available:capacity;
    if(n>7)n=7; /* Exercise fragmented request bodies. */
    memcpy(out,r->body+r->read_offset,n);r->read_offset+=n;return (int)n;
}
esp_err_t httpd_start(httpd_handle_t *h,const httpd_config_t *c){
    *h = &route_count; route_count = 0; route_capacity = c->max_uri_handlers;
    assert(route_capacity <= (int)(sizeof(registered)/sizeof(*registered))); return 0;
}
esp_err_t httpd_stop(httpd_handle_t h){(void)h;return 0;}
esp_err_t httpd_register_uri_handler(httpd_handle_t h,const httpd_uri_t *r){
    assert(h == &route_count);
    if (route_count >= route_capacity) return ESP_FAIL;
    for (int i = 0; i < route_count; ++i)
        assert(strcmp(registered[i].uri, r->uri) || registered[i].method != r->method);
    registered[route_count++] = *r; return 0;
}

static httpd_req_t request(const char *body) {
    return (httpd_req_t){.body=body,.content_len=strlen(body),.type="application/json",
        .origin="http://192.168.0.1",.uri="/",.status="200 OK"};
}
static void time_case(const char *body,int expected) {
    httpd_req_t r=request(body);post_time(&r);assert(atoi(r.status)==expected);
}
static void led_case(const char *body,int expected) {
    httpd_req_t r=request(body);post_led(&r);assert(atoi(r.status)==expected);
}
static void expect_led_config(uint32_t expected) {
    httpd_req_t r=request("");get_config(&r);
    cJSON *j=cJSON_Parse(r.response);assert(j);
    assert(cJSON_GetObjectItem(j,"led_duration_ms")->valuedouble==expected);
    assert(!cJSON_GetObjectItem(j,"password"));cJSON_Delete(j);
    r=request("");get_status(&r);j=cJSON_Parse(r.response);assert(j);
    cJSON *led=cJSON_GetObjectItem(j,"led");assert(led);
    assert(!strcmp(cJSON_GetObjectItem(j,"board")->valuestring, CONFIG_SYNC_BOARD_CORE ? "CORE" : "SuperMini"));
    assert(cJSON_GetObjectItem(led,"pin")->valuedouble==(CONFIG_SYNC_BOARD_CORE ? 12 : 8));
    assert(cJSON_GetObjectItem(led,"duration_ms")->valuedouble==expected);
    assert(cJSON_IsBool(cJSON_GetObjectItem(led,"on")));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(led,"on"))==output.led_on);
    cJSON_Delete(j);
}
static void test_led(void) {
    int ap_before=apply_calls;
    output.led_duration_ms=SYNC_LED_DEFAULT_MS;
    output.running=true;
    output.led_on=true;
    expect_led_config(300);
    const char *valid[]={"{\"led_duration_ms\":0}","{\"led_duration_ms\":1}",
        "{\"led_duration_ms\":300}","{\"led_duration_ms\":999}"};
    const uint32_t expected[]={0,1,300,999};
    for(size_t i=0;i<sizeof(valid)/sizeof(*valid);i++) {
        led_case(valid[i],200);expect_led_config(expected[i]);
    }
    int calls_before=led_save_calls;
    const char *bad[]={"{}","[]","null","{\"led_duration_ms\":-1}",
        "{\"led_duration_ms\":1000}","{\"led_duration_ms\":0.3}",
        "{\"led_duration_ms\":1e99}","{\"led_duration_ms\":1e999}",
        "{\"led_duration_ms\":\"300\"}","{\"led_duration_ms\":true}",
        "{\"led_duration_ms\":null}","{\"led_duration_ms\":[]}",
        "{\"duration_ms\":300}","{\"led_duration_ms\":300,\"extra\":1}",
        "{\"led_duration_ms\":300,\"led_duration_ms\":0}"};
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++)led_case(bad[i],400);
    assert(led_save_calls==calls_before);expect_led_config(999);
    httpd_req_t r=request("{\"led_duration_ms\":300}");
    r.origin="http://other.example";post_led(&r);assert(atoi(r.status)==403);
    r=request("{}");r.type="text/plain";post_led(&r);assert(atoi(r.status)==415);
    r=request("{}");r.content_len=1025;post_led(&r);assert(atoi(r.status)==413);
    r=request("{}");r.content_len=10;post_led(&r);assert(atoi(r.status)==408);
    assert(led_save_calls==calls_before);
    led_save_error=ESP_FAIL;led_case("{\"led_duration_ms\":100}",500);
    expect_led_config(999);led_save_error=ESP_OK;
    output.running=false;output.led_on=false;
    r=request("{\"led_duration_ms\":100}");post_led(&r);
    assert(atoi(r.status)==200&&strstr(r.response,"重启"));expect_led_config(100);
    assert(!output.running&&!output.led_on);
    response_error=ESP_FAIL;
    r=request("{\"led_duration_ms\":450}");assert(post_led(&r)==ESP_FAIL);
    response_error=ESP_OK;expect_led_config(450);
    led_case("{\"led_duration_ms\":450}",200);expect_led_config(450);
    assert(apply_calls==ap_before);
    r=request("{\"ssid\":\"new\",\"password_action\":\"keep\",\"led_duration_ms\":300}");
    post_config(&r);assert(atoi(r.status)==400);expect_led_config(450);
    assert(web_server_start()==ESP_OK&&route_capacity==9&&route_count==9);
    int found=0;
    for(int i=0;i<route_count;++i)
        if(!strcmp(registered[i].uri,"/api/led")&&registered[i].method==HTTP_POST) {
            assert(registered[i].handler==post_led);++found;
        }
    assert(found==1);
}
static void test_uart_status(void) {
    output.seeker_tx_enabled=true;
    output.mid360=(sync_uart_status_t){.sequence=12,.count=11,.utc_sec=1767225611,
        .tx_delay_us=20000,.generation=2,.dropped=1,.queue_drops=1,.tx_errors=0};
    output.seeker=(sync_uart_status_t){.sequence=11,.count=10,.utc_sec=1767225610,
        .tx_delay_us=5004,.generation=2,.dropped=2,.tx_errors=1};
    strcpy(output.last_rmc,"$GPRMC,test*00\r\n");
    assert(sync_format_zda(output.seeker.utc_sec, output.last_zda, sizeof(output.last_zda)) == 38);
    output.dropped_count=3;output.queue_drops=1;output.tx_errors=1;
    httpd_req_t r=request("");get_status(&r);
    assert(atoi(r.status)==200);
    cJSON *j=cJSON_Parse(r.response);assert(j);
    cJSON *mid=cJSON_GetObjectItem(j,"uart"),*seeker=cJSON_GetObjectItem(j,"seeker_uart");
    assert(mid&&seeker);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(seeker,"enabled")));
    assert(!strcmp(cJSON_GetObjectItem(mid,"protocol")->valuestring,"GPRMC"));
    assert(cJSON_GetObjectItem(mid,"baud")->valuedouble==9600);
    assert(cJSON_GetObjectItem(mid,"target_delay_us")->valuedouble==20000);
    assert(cJSON_GetObjectItem(mid,"sequence")->valuedouble==12);
    assert(cJSON_GetObjectItem(mid,"utc_ms")->valuedouble==1767225611000.0);
    assert(cJSON_GetObjectItem(mid,"count")->valuedouble==11);
    assert(cJSON_GetObjectItem(mid,"dropped")->valuedouble==1);
    assert(!strcmp(cJSON_GetObjectItem(mid,"last_sentence")->valuestring,output.last_rmc));
    cJSON *pins=cJSON_GetObjectItem(mid,"pins");
    assert(cJSON_GetArraySize(pins)==1&&cJSON_GetArrayItem(pins,0)->valuedouble==7);
    assert(cJSON_GetObjectItem(seeker,"baud")->valuedouble==9600);
    assert(cJSON_GetObjectItem(seeker,"packet_size")->valuedouble==38);
    assert(!strcmp(cJSON_GetObjectItem(seeker,"protocol")->valuestring,"GPZDA"));
    assert(cJSON_GetObjectItem(seeker,"pps_high_us")->valuedouble==5000);
    assert(cJSON_GetObjectItem(mid,"pps_high_us")->valuedouble==100000);
    assert(cJSON_GetObjectItem(seeker,"sequence")->valuedouble==11);
    assert(cJSON_GetObjectItem(seeker,"sec")->valuedouble==1767225610);
    assert(cJSON_GetObjectItem(seeker,"nsec")->valuedouble==0);
    assert(cJSON_GetObjectItem(seeker,"tx_delay_us")->valuedouble==5004);
    assert(cJSON_GetObjectItem(seeker,"count")->valuedouble==10);
    assert(cJSON_GetObjectItem(seeker,"dropped")->valuedouble==2);
    assert(cJSON_GetObjectItem(seeker,"tx_errors")->valuedouble==1);
    assert(!strcmp(cJSON_GetObjectItem(seeker,"last_sentence")->valuestring,output.last_zda));
    pins=cJSON_GetObjectItem(seeker,"pins");
    assert(cJSON_GetArraySize(pins)==1&&cJSON_GetArrayItem(pins,0)->valuedouble==5);
    cJSON *counts=cJSON_GetObjectItem(j,"counters");
    assert(cJSON_GetObjectItem(counts,"dropped")->valuedouble==3);
    assert(cJSON_GetObjectItem(counts,"tx_errors")->valuedouble==1);
    cJSON_Delete(j);
    output.seeker_tx_enabled=false;
    output.seeker=(sync_uart_status_t){0};
    output.last_zda[0]=0;
    r=request("");get_status(&r);j=cJSON_Parse(r.response);assert(j);
    seeker=cJSON_GetObjectItem(j,"seeker_uart");
    assert(cJSON_IsFalse(cJSON_GetObjectItem(seeker,"enabled")));
    assert(cJSON_GetObjectItem(seeker,"count")->valuedouble==0);
    assert(!cJSON_GetObjectItem(seeker,"last_sentence")->valuestring[0]);
    assert(cJSON_GetObjectItem(cJSON_GetObjectItem(j,"uart"),"count")->valuedouble==11);
    cJSON_Delete(j);
}
static void test_wait_status(void) {
    const sync_wait_reason_t reasons[]={SYNC_WAIT_NONE,SYNC_WAIT_BOOT,SYNC_WAIT_DRAIN,SYNC_WAIT_TIME};
    const char *names[]={"none","boot","drain","time"};
    for(unsigned i=0;i<4;++i) {
        output.running=true;output.wait_reason=reasons[i];output.resume_in_ms=i==1?1:i==3?10217:0;
        output.time_pending=i>=2;
        httpd_req_t r=request("");get_status(&r);
        cJSON *j=cJSON_Parse(r.response);assert(j);
        assert(!strcmp(cJSON_GetObjectItem(j,"wait_reason")->valuestring,names[i]));
        assert(cJSON_GetObjectItem(j,"resume_in_ms")->valuedouble==output.resume_in_ms);
        assert(cJSON_IsTrue(cJSON_GetObjectItem(j,"running")));
        assert(cJSON_IsTrue(cJSON_GetObjectItem(j,"time_pending"))==output.time_pending);
        cJSON_Delete(j);
    }
}
static void test_gemini_status(void) {
    output.gemini_trigger=(sync_trigger_status_t){.count=123,.pps_sequence=13,
        .pulse_index=2,.generation=4,.high=true};
    for (unsigned stopped=0;stopped<2;++stopped) {
        output.running=!stopped;
        output.gemini_trigger.high=!stopped;
        httpd_req_t r=request("");get_status(&r);
        cJSON *j=cJSON_Parse(r.response);assert(j);
        cJSON *g=cJSON_GetObjectItem(j,"gemini_trigger");assert(g);
        assert(cJSON_IsTrue(cJSON_GetObjectItem(g,"enabled")));
        assert(cJSON_GetObjectItem(g,"pin")->valuedouble==10);
        assert(cJSON_GetObjectItem(g,"period_us")->valuedouble==100000);
        assert(cJSON_GetObjectItem(g,"high_us")->valuedouble==1000);
        assert(cJSON_IsTrue(cJSON_GetObjectItem(g,"high"))==!stopped);
        assert(cJSON_GetObjectItem(g,"count")->valuedouble==123);
        assert(cJSON_GetObjectItem(g,"pps_sequence")->valuedouble==13);
        assert(cJSON_GetObjectItem(g,"pulse_index")->valuedouble==2);
        assert(cJSON_GetObjectItem(g,"generation")->valuedouble==4);
        cJSON *pins=cJSON_GetObjectItem(cJSON_GetObjectItem(j,"pps"),"pins");
        assert(cJSON_GetArraySize(pins)==2);
        assert(cJSON_GetArrayItem(pins,0)->valuedouble==4&&cJSON_GetArrayItem(pins,1)->valuedouble==6);
        assert(cJSON_GetObjectItem(j,"uart")&&cJSON_GetObjectItem(j,"seeker_uart"));
        cJSON_Delete(j);
    }
}
int main(void) {
    sync_wifi_defaults(&net.config);
    strcpy(net.config.password,"secret123");
    httpd_req_t r=request("");get_config(&r);
    assert(strstr(r.response,"password_set")&&!strstr(r.response,"secret123"));
    r=request("{\"ssid\":\"new\",\"password_action\":\"keep\"}");post_config(&r);
    assert(atoi(r.status)==202&&!strcmp(net.config.password,"secret123")&&apply_calls==1);
    r=request("{\"ssid\":\"new\",\"password_action\":\"clear\"}");post_config(&r);
    assert(atoi(r.status)==202&&!net.config.password[0]);
    r=request("{\"ssid\":\"new\",\"password_action\":\"replace\",\"password\":\"short\"}");post_config(&r);
    assert(atoi(r.status)==400&&!net.config.password[0]);
    r=request("{\"ssid\":\"new\",\"password_action\":\"replace\",\"password\":\"valid123\"}");post_config(&r);
    assert(atoi(r.status)==202&&!strcmp(net.config.password,"valid123"));
    save_error=ESP_FAIL;int old_calls=apply_calls;
    r=request("{\"ssid\":\"failed\",\"password_action\":\"clear\"}");post_config(&r);
    assert(atoi(r.status)==500&&!strcmp(net.config.ssid,"new")&&apply_calls==old_calls);
    time_case("{\"utc_ms\":1767225600123,\"source\":\"manual\"}",202);
    assert(received_time==1767225600123&&clock_calls==1);
    const char *bad[]={"{}","[]","null","{\"utc_ms\":1e99,\"source\":\"manual\"}",
        "{\"utc_ms\":1767225600000.5,\"source\":\"browser\"}",
        "{\"utc_ms\":1767225600000,\"source\":\"manual\",\"source\":\"browser\"}",
        "{\"utc_ms\":1767225600000,\"source\":\"manual\\u0000bad\"}",
        "{\"utc_ms\":1767225600000,\"source\":\"bad\"}",
        "{\"utc_ms\":1767225600000,\"source\":\"manual\"}garbage", "{\"x\":[[[[[]]]]]}"};
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++)time_case(bad[i],400);
    assert(clock_calls==1);
    r=request("{}");r.origin="http://other.example";post_time(&r);assert(atoi(r.status)==403);
    r=request("{}");r.type="text/plain";post_time(&r);assert(atoi(r.status)==415);
    r=request("{}");r.content_len=1025;post_time(&r);assert(atoi(r.status)==413);
    r=request("{}");r.content_len=10;post_time(&r);assert(atoi(r.status)==408);
    clock_error=ESP_ERR_INVALID_STATE;
    time_case("{\"utc_ms\":1767225600000,\"source\":\"browser\"}",409);
    r=request("");r.uri="/?test=1";r.user_ctx=(void *)index_html;asset(&r);
    assert(!strcmp(r.response_type,"text/html; charset=utf-8"));
    test_led();
    test_uart_status();
    test_wait_status();
    test_gemini_status();
    puts("HTTP handlers: Gemini trigger and per-channel status/compatibility, parser, LED bounds/save/readback/failure, nine routes, Wi-Fi isolation and time validation passed.");
}
