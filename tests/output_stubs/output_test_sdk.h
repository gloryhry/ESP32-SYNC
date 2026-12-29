#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define IRAM_ATTR
#define DRAM_ATTR
#define BIT(n) (UINT32_C(1) << (n))
#define GPIO_OUT_W1TS_REG 1
#define GPIO_OUT_W1TC_REG 2
void output_test_reg_write(unsigned address, uint32_t value);
#define REG_WRITE(address, value) output_test_reg_write(address, value)

typedef int portMUX_TYPE;
typedef int BaseType_t;
typedef void *QueueHandle_t;
typedef int StaticQueue_t;
extern unsigned output_test_lock_depth;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(lock) ((void)(lock), ++output_test_lock_depth)
#define portEXIT_CRITICAL(lock) ((void)(lock), --output_test_lock_depth)
#define portENTER_CRITICAL_ISR(lock) portENTER_CRITICAL(lock)
#define portEXIT_CRITICAL_ISR(lock) portEXIT_CRITICAL(lock)
#define pdFALSE 0
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define pdMS_TO_TICKS(n) (n)
QueueHandle_t xQueueCreateStatic(unsigned count, unsigned size, uint8_t *bytes, StaticQueue_t *storage);
BaseType_t xQueueSendFromISR(QueueHandle_t queue, const void *item, BaseType_t *wake);
BaseType_t xQueueReceive(QueueHandle_t queue, void *item, uint32_t wait);
BaseType_t xTaskCreate(void (*task)(void *), const char *name, unsigned stack,
                      void *arg, unsigned priority, void *handle);
void vTaskDelay(uint32_t ticks);

typedef struct { uint64_t pin_bit_mask; int mode; } gpio_config_t;
#define GPIO_MODE_OUTPUT 1
#define GPIO_DRIVE_CAP_2 2
esp_err_t gpio_config(const gpio_config_t *pins);
esp_err_t gpio_set_drive_capability(int pin, int capability);
void esp_rom_gpio_connect_out_signal(unsigned pin, unsigned signal, bool invert, bool oe_invert);

typedef struct output_test_timer *gptimer_handle_t;
typedef struct { uint64_t alarm_count; } gptimer_alarm_config_t;
typedef struct { uint64_t alarm_value, count_value; } gptimer_alarm_event_data_t;
typedef struct {
    int clk_src, direction, resolution_hz, intr_priority;
} gptimer_config_t;
typedef struct {
    bool (*on_alarm)(gptimer_handle_t, const gptimer_alarm_event_data_t *, void *);
} gptimer_event_callbacks_t;
#define GPTIMER_CLK_SRC_DEFAULT 0
#define GPTIMER_COUNT_UP 0
esp_err_t gptimer_get_raw_count(gptimer_handle_t timer, uint64_t *count);
esp_err_t gptimer_set_alarm_action(gptimer_handle_t timer, const gptimer_alarm_config_t *alarm);
esp_err_t gptimer_new_timer(const gptimer_config_t *config, gptimer_handle_t *timer);
esp_err_t gptimer_register_event_callbacks(gptimer_handle_t timer,
                                         const gptimer_event_callbacks_t *callbacks, void *arg);
esp_err_t gptimer_enable(gptimer_handle_t timer);
esp_err_t gptimer_start(gptimer_handle_t timer);

typedef struct { unsigned unused; } uart_dev_t;
extern uart_dev_t output_test_uart[2];
#define UART_LL_GET_HW(port) (&output_test_uart[(port)])
#define SOC_UART_FIFO_LEN 128
#define UART_NUM_0 0
#define UART_NUM_1 1
#define U0TXD_OUT_IDX 6
#define U1TXD_OUT_IDX 9
#define UART_DATA_8_BITS 8
#define UART_PARITY_DISABLE 0
#define UART_STOP_BITS_1 1
#define UART_HW_FLOWCTRL_DISABLE 0
#define UART_SCLK_DEFAULT 0
typedef struct {
    int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk;
} uart_config_t;
esp_err_t uart_driver_install(int port, int rx, int tx, int queue_size, void *queue, int flags);
esp_err_t uart_param_config(int port, const uart_config_t *config);
esp_err_t uart_disable_rx_intr(int port);
bool uart_ll_is_tx_idle(uart_dev_t *uart);
uint32_t uart_ll_get_txfifo_len(uart_dev_t *uart);
void uart_ll_write_txfifo(uart_dev_t *uart, const uint8_t *bytes, unsigned count);

#define ESP_RETURN_ON_ERROR(expression, tag, message) do { \
    esp_err_t test_error = (expression); \
    if (test_error != ESP_OK) return test_error; \
} while (0)
