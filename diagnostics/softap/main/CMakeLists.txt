idf_component_register(SRCS "ap_probe.c" "../../../main/core_log.c" INCLUDE_DIRS "." "../../../main"
                       PRIV_REQUIRES esp_driver_rmt esp_ringbuf esp_wifi esp_netif nvs_flash esp_timer)
