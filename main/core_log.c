#include "sdkconfig.h"
#if CONFIG_SYNC_BOARD_CORE
#include <stdatomic.h>
#include <stdio.h>
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "esp_rom_uart.h"
#include "esp_rom_sys.h"
#include "esp_rom_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/task.h"
#include "core_log.h"

static RingbufHandle_t log_queue;
static rmt_channel_handle_t channel;
static rmt_encoder_handle_t encoder;
static atomic_uint drops;
static atomic_flag formatting = ATOMIC_FLAG_INIT;

unsigned core_log_drops(void)
{
    return atomic_load(&drops);
}

// Called from multiple tasks. Never wait on a stalled terminal or another logger.
static int enqueue_log(const char *format, va_list args)
{
    static char text[1024];
    if (atomic_flag_test_and_set(&formatting)) {
        atomic_fetch_add(&drops, 1);
        return 0;
    }
    int n = vsnprintf(text, sizeof(text), format, args);
    if (n > 0 && ((size_t)n >= sizeof(text) || !xRingbufferSend(log_queue, text, n, 0)))
        atomic_fetch_add(&drops, 1);
    atomic_flag_clear(&formatting);
    return n;
}

static void log_worker(void *unused)
{
    (void)unused;
    const rmt_transmit_config_t tx = { .flags.eot_level = 1 };
    // Eight 8N1 frames fit in 40 of the C3's 48 symbols, including stop bits.
    // No mid-byte refill needed during a flash write. 80 MHz / 694 = 115274 baud.
    rmt_symbol_word_t symbols[40];
    for (;;) {
        size_t len;
        uint8_t *data = xRingbufferReceive(log_queue, &len, portMAX_DELAY);
        for (size_t pos = 0; pos < len;) {
            size_t used = 0;
            while (pos < len && used < 40) {
                unsigned frame = 0x200 | (data[pos++] << 1);
                for (unsigned bit = 0; bit < 10; bit += 2) {
                    symbols[used++] = (rmt_symbol_word_t){
                        .level0 = (frame >> bit) & 1, .duration0 = 694,
                        .level1 = (frame >> (bit + 1)) & 1, .duration1 = 694 };
                }
            }
            if (rmt_transmit(channel, encoder, symbols, used * sizeof(*symbols), &tx) != ESP_OK ||
                rmt_tx_wait_all_done(channel, -1) != ESP_OK) {
                atomic_fetch_add(&drops, 1);
                break;
            }
        }
        vRingbufferReturnItem(log_queue, data);
    }
}

void core_log_start(void)
{
    esp_rom_output_set_as_console(ESP_ROM_USB_SERIAL_DEVICE_NUM);
    esp_rom_install_uart_printf();
    const rmt_tx_channel_config_t cfg = {
        .gpio_num = 21, .clk_src = RMT_CLK_SRC_APB, .resolution_hz = 80000000,
        .mem_block_symbols = 48, .trans_queue_depth = 1, .intr_priority = 1,
        .flags.init_level = 1,
    };
    const rmt_copy_encoder_config_t copy = {0};
    log_queue = xRingbufferCreate(8192, RINGBUF_TYPE_NOSPLIT);
    if (!log_queue || rmt_new_tx_channel(&cfg, &channel) != ESP_OK ||
        rmt_new_copy_encoder(&copy, &encoder) != ESP_OK || rmt_enable(channel) != ESP_OK ||
        xTaskCreate(log_worker, "core_log", 3072, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE("core", "GPIO21 log unavailable");
        return;
    }
    esp_log_set_vprintf(enqueue_log);
    /* Delimit any partial ROM output from the serial pin handover. */
    xRingbufferSend(log_queue, "\r\n", 2, 0);
}
#endif
