#pragma once
#include <stdint.h>
#include "esp_err.h"

/* Initializes NVS once at boot. Read errors retain the default LED duration;
 * an initialization error still leaves *led_duration_ms set to the default. */
esp_err_t settings_init(uint32_t *led_duration_ms);

/* Commit first, then publish the setting for subsequent PPS edges. */
esp_err_t settings_save_led_duration_ms(uint32_t led_duration_ms);
