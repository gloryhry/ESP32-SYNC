idf_component_register(
    SRCS "core_log.c" "app_main.c" "sync_core.c" "sync_output.c" "settings.c" "network.c" "web_server.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_driver_rmt esp_ringbuf esp_app_format esp_driver_gpio esp_driver_gptimer esp_driver_uart esp_timer
                  esp_wifi esp_netif nvs_flash esp_http_server json
    EMBED_TXTFILES "web/index.html" "web/style.css" "web/app.js" "web/time.js")
