#include "sync_output.h"
#include <string.h>
#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_rom_gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/uart_ll.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "soc/soc.h"

#ifndef CONFIG_SYNC_SEEKER_TIME_PACKET
#define CONFIG_SYNC_SEEKER_TIME_PACKET 0
#endif

#define PPS_MASK (BIT(4) | BIT(6))
#define GEMINI_MASK BIT(SYNC_GEMINI_GPIO)
#define PPS_RISE_MASK (PPS_MASK | GEMINI_MASK)
#define TX_MASK (BIT(5) | BIT(7))
#define LED_MASK BIT(SYNC_LED_GPIO)
#if defined(ESP_PLATFORM) && (!defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG) || \
    !defined(CONFIG_ESP_CONSOLE_SECONDARY_NONE))
#error "UART0 is Seeker TX; keep the console exclusively on USB Serial/JTAG"
#endif

typedef enum { TX_SEEKER, TX_MID360, TX_CHANNELS, TX_WAKE = TX_CHANNELS } tx_channel_t;
typedef struct { tx_channel_t channel; sync_frame_t frame; } tx_event_t;
typedef struct {
    bool busy, settled;
    uint64_t submitted_us;
    sync_frame_t in_flight;
} tx_lane_t;
#define TX_QUEUE_LENGTH 2
_Static_assert(SYNC_RMC_CAP <= SOC_UART_FIFO_LEN, "RMC must fit in one hardware FIFO");
_Static_assert(SYNC_ZDA_SIZE < SYNC_RMC_CAP && SYNC_ZDA_SIZE <= SOC_UART_FIFO_LEN, "Seeker packet must fit in FIFO");
_Static_assert(SYNC_GEMINI_PERIOD_US * SYNC_GEMINI_PULSES == SYNC_PERIOD_US,
               "Gemini slots must fill exactly one PPS period");

static DRAM_ATTR portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static DRAM_ATTR sync_core_t core;
static DRAM_ATTR sync_led_t led;
static DRAM_ATTR sync_status_t status;
static DRAM_ATTR gptimer_handle_t timer;
static DRAM_ATTR QueueHandle_t frames;
static DRAM_ATTR StaticQueue_t queue_storage;
static DRAM_ATTR uint8_t queue_bytes[TX_QUEUE_LENGTH * sizeof(tx_event_t)];
static DRAM_ATTR tx_lane_t lanes[TX_CHANNELS];
/* Zero disables the auxiliary alarm. High pulses retain their fall deadline
 * during calibration; low pulses have their remaining rises cancelled. */
static DRAM_ATTR uint64_t gemini_deadline_us;

static sync_uart_status_t *IRAM_ATTR channel_status(tx_channel_t channel)
{
    return channel == TX_SEEKER ? &status.seeker : &status.mid360;
}

static uart_dev_t *channel_hw(tx_channel_t channel)
{
    return channel == TX_SEEKER ? UART_LL_GET_HW(UART_NUM_0) : UART_LL_GET_HW(UART_NUM_1);
}

/* Only a result for the current snapshot may satisfy the calibration barrier.
 * Draining old queue entries must never settle a newer PPS. */
static void IRAM_ATTR settle_locked(tx_channel_t channel, const sync_frame_t *frame)
{
    if (frame->sequence == core.frame.sequence && frame->generation == core.generation)
        lanes[channel].settled = true;
}

static void IRAM_ATTR drop_locked(tx_channel_t channel, const sync_frame_t *frame, bool queue_drop)
{
    sync_uart_status_t *out = channel_status(channel);
    ++out->dropped;
    ++status.dropped_count;
    if (queue_drop) { ++out->queue_drops; ++status.queue_drops; }
    settle_locked(channel, frame);
}

static void IRAM_ATTR enqueue_locked(tx_channel_t channel, BaseType_t *wake)
{
    tx_event_t event = { .channel = channel, .frame = core.frame };
    if (xQueueSendFromISR(frames, &event, wake) != pdTRUE) {
        if (channel == TX_SEEKER && !CONFIG_SYNC_SEEKER_TIME_PACKET)
            settle_locked(channel, &event.frame);
        else drop_locked(channel, &event.frame, true);
    }
}

static void IRAM_ATTR wake_tx_locked(BaseType_t *wake)
{
    tx_event_t event = { .channel = TX_WAKE };
    /* A full queue already guarantees a worker wake. Control events never
     * count as UART submissions, queue drops, or settled frames. */
    xQueueSendFromISR(frames, &event, wake);
}
static DRAM_ATTR struct {
    bool pending, waiting;
    uint64_t requested_us;
    int64_t utc_ms;
    sync_time_source_t source;
} pending_time;

/* Dedicated symbols make the atomic shared rising edge auditable in objdump. */
void IRAM_ATTR __attribute__((noinline)) sync_pps_and_gemini_raise(void)
{
    REG_WRITE(GPIO_OUT_W1TS_REG, PPS_RISE_MASK);
}
void IRAM_ATTR __attribute__((noinline)) sync_pps_lower_both(void)
{
    REG_WRITE(GPIO_OUT_W1TC_REG, PPS_MASK);
}

void IRAM_ATTR __attribute__((noinline)) sync_seeker_lower(void)
{
    REG_WRITE(GPIO_OUT_W1TC_REG, BIT(4));
}

void IRAM_ATTR __attribute__((noinline)) sync_mid360_lower(void)
{
    REG_WRITE(GPIO_OUT_W1TC_REG, BIT(6));
}

void IRAM_ATTR __attribute__((noinline)) sync_gemini_raise(void)
{
    REG_WRITE(GPIO_OUT_W1TS_REG, GEMINI_MASK);
}

void IRAM_ATTR __attribute__((noinline)) sync_gemini_lower(void)
{
    REG_WRITE(GPIO_OUT_W1TC_REG, GEMINI_MASK);
}

static void IRAM_ATTR record_gemini_rise_locked(uint32_t pulse_index)
{
    status.gemini_trigger.high = true;
    ++status.gemini_trigger.count;
    status.gemini_trigger.pps_sequence = core.frame.sequence;
    status.gemini_trigger.pulse_index = pulse_index;
    status.gemini_trigger.generation = core.frame.generation;
}

void IRAM_ATTR __attribute__((noinline)) sync_led_turn_on(void)
{
    REG_WRITE(SYNC_LED_ACTIVE_HIGH ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG, LED_MASK);
}

void IRAM_ATTR __attribute__((noinline)) sync_led_turn_off(void)
{
    REG_WRITE(SYNC_LED_ACTIVE_HIGH ? GPIO_OUT_W1TC_REG : GPIO_OUT_W1TS_REG, LED_MASK);
}

static esp_err_t IRAM_ATTR __attribute__((noinline)) arm_next_locked(void)
{
    uint64_t deadline = core.deadline_us;
    if (gemini_deadline_us && gemini_deadline_us < deadline) deadline = gemini_deadline_us;
    gptimer_alarm_config_t alarm = {
        .alarm_count = sync_led_next_deadline(&led, deadline)
    };
    return gptimer_set_alarm_action(timer, &alarm);
}

static void IRAM_ATTR fail_locked(void)
{
    if (core.phase == SYNC_FAULT && !status.running) return;
    sync_pps_lower_both();
    sync_gemini_lower();
    status.gemini_trigger.high = false;
    gemini_deadline_us = 0;
    sync_led_turn_off();
    led.on = false;
    led.off_deadline_us = 0;
    core.phase = SYNC_FAULT;
    status.running = false;
    status.pps_high = status.seeker_pps_high = false;
    lanes[TX_SEEKER].busy = lanes[TX_MID360].busy = false;
    if (pending_time.pending) status.time_error = ESP_ERR_INVALID_STATE;
    pending_time.pending = pending_time.waiting = false;
    ++status.timer_faults;
    gptimer_set_alarm_action(timer, NULL);
}

static bool IRAM_ATTR deadline_ok_locked(uint64_t now, uint64_t deadline)
{
    if (now < deadline) return true;
    uint64_t late = now - deadline;
    if (late > status.max_alarm_late_us) status.max_alarm_late_us = late;
    return late <= SYNC_MAX_ISR_LATE_US;
}

static bool IRAM_ATTR alarm_callback(gptimer_handle_t handle,
                                     const gptimer_alarm_event_data_t *event, void *arg)
{
    (void)event;
    (void)arg;
    BaseType_t wake = pdFALSE;
    uint64_t now;
    portENTER_CRITICAL_ISR(&lock);
    /* A callback already pending when the engine failed must remain inert. */
    if (core.phase == SYNC_FAULT) {
        portEXIT_CRITICAL_ISR(&lock);
        return false;
    }
    if (gptimer_get_raw_count(handle, &now) != ESP_OK) {
        fail_locked();
        portEXIT_CRITICAL_ISR(&lock);
        return false;
    }
    /* Check both timing lanes before any GPIO write. A new PPS must not hide
     * an overdue trigger from the preceding cycle. LED expiry is best effort. */
    if (!deadline_ok_locked(now, core.deadline_us) ||
        (gemini_deadline_us && !deadline_ok_locked(now, gemini_deadline_us))) {
        fail_locked();
        portEXIT_CRITICAL_ISR(&lock);
        return false;
    }
    /* Auxiliary alarms must not advance the primary state machine. At a shared
     * deadline the primary event goes first, so a new rise replaces any old
     * LED deadline before expiry is considered. */
    if (now >= core.deadline_us) {
        /* A slow TX worker must never allow another old-time rising edge.
         * Keep the pins low until the worker can settle/drop both lanes and
         * install the new 10s deadline. This is not a new PPS cycle. */
        bool draining = core.phase == SYNC_RISE && pending_time.pending && !pending_time.waiting;
        sync_phase_t action;
        if (draining) {
            core.deadline_us = now + 1000;
            action = SYNC_RISE; /* handled only by the !draining branch below */
        } else action = sync_core_alarm(&core, now);
        if (action == SYNC_FAULT) {
            fail_locked();
            portEXIT_CRITICAL_ISR(&lock);
            return false;
        }
        if (action == SYNC_RISE && !draining) {
            sync_pps_and_gemini_raise();
            record_gemini_rise_locked(0);
            if (gptimer_get_raw_count(handle, &core.frame.edge_us) != ESP_OK) {
                fail_locked();
                portEXIT_CRITICAL_ISR(&lock);
                return false;
            }
            /* Time the short Seeker pulse from the measured shared edge. */
            core.deadline_us = core.frame.edge_us + SYNC_SEEKER_HIGH_US;
            gemini_deadline_us = core.frame.edge_us + SYNC_GEMINI_HIGH_US;
            if (pending_time.pending && pending_time.waiting) {
                pending_time.pending = pending_time.waiting = false;
                ++status.calibration_count;
            }
            lanes[TX_SEEKER].settled = lanes[TX_MID360].settled = false;
            status.pps_high = status.seeker_pps_high = true;
            sync_led_trigger(&led, core.frame.edge_us);
            if (led.on) sync_led_turn_on();
            else sync_led_turn_off();
        } else if (action == SYNC_SEEKER_FALL) {
            sync_seeker_lower();
            status.seeker_pps_high = false;
            enqueue_locked(TX_SEEKER, &wake);
        } else if (action == SYNC_SEND) {
            enqueue_locked(TX_MID360, &wake);
        } else if (action == SYNC_MID360_FALL) {
            sync_mid360_lower();
            status.pps_high = false;
            /* Both UARTs normally finish before the final PPS fall. */
            if (pending_time.pending && !pending_time.waiting) wake_tx_locked(&wake);
        }
    }
    if (gemini_deadline_us && now >= gemini_deadline_us) {
        if (status.gemini_trigger.high) {
            sync_gemini_lower();
            status.gemini_trigger.high = false;
            if (!pending_time.pending && status.gemini_trigger.pulse_index + 1 < SYNC_GEMINI_PULSES)
                gemini_deadline_us = core.frame.scheduled_us +
                    (status.gemini_trigger.pulse_index + 1) * SYNC_GEMINI_PERIOD_US;
            else gemini_deadline_us = 0;
            /* If both UARTs are idle their worker may be blocked indefinitely.
             * It must recheck the calibration barrier after this final fall. */
            if (pending_time.pending && !pending_time.waiting && !status.pps_high &&
                core.phase == SYNC_RISE) wake_tx_locked(&wake);
        } else {
            sync_gemini_raise();
            record_gemini_rise_locked(status.gemini_trigger.pulse_index + 1);
            uint64_t edge;
            if (gptimer_get_raw_count(handle, &edge) != ESP_OK) {
                fail_locked();
                portEXIT_CRITICAL_ISR(&lock);
                return false;
            }
            gemini_deadline_us = edge + SYNC_GEMINI_HIGH_US;
        }
    }
    if (sync_led_expire(&led, now)) sync_led_turn_off();
    if (arm_next_locked() != ESP_OK) fail_locked();
    portEXIT_CRITICAL_ISR(&lock);
    return wake == pdTRUE;
}

/* Called only from tasks with the lock held; never do calendar math in ISR. */
static void apply_pending_time_locked(void)
{
    if (pending_time.pending && !pending_time.waiting && core.phase == SYNC_RISE &&
        !status.pps_high && !status.gemini_trigger.high && (!core.sequence ||
            (lanes[TX_SEEKER].settled && lanes[TX_MID360].settled)) &&
        !lanes[TX_SEEKER].busy && !lanes[TX_MID360].busy &&
        (!CONFIG_SYNC_SEEKER_TIME_PACKET || uart_ll_is_tx_idle(channel_hw(TX_SEEKER))) &&
        uart_ll_is_tx_idle(channel_hw(TX_MID360))) {
        uint64_t now;
        if (gptimer_get_raw_count(timer, &now) != ESP_OK) {
            fail_locked();
        } else if (sync_core_rephase(&core, now, pending_time.requested_us, pending_time.utc_ms)) {
            if (arm_next_locked() != ESP_OK) fail_locked();
            else {
                status.source = pending_time.source;
                pending_time.waiting = true;
            }
        } else {
            status.time_error = ESP_ERR_INVALID_ARG;
            pending_time.pending = false;
        }
    }
}

/* Both ports progress independently. This task never waits for one port to
 * finish before it can submit the other port's event. */
static void service_tx(void)
{
    portENTER_CRITICAL(&lock);
    if (status.running) {
        uint64_t now;
        if (gptimer_get_raw_count(timer, &now) != ESP_OK) fail_locked();
        else for (unsigned ch = 0; ch < TX_CHANNELS; ++ch) {
            tx_lane_t *lane = &lanes[ch];
            if (!lane->busy) continue;
            if (uart_ll_is_tx_idle(channel_hw((tx_channel_t)ch))) {
                ++channel_status((tx_channel_t)ch)->count;
                settle_locked((tx_channel_t)ch, &lane->in_flight);
                lane->busy = false;
            } else if (now - lane->submitted_us > SYNC_TX_TIMEOUT_US) {
                ++channel_status((tx_channel_t)ch)->tx_errors;
                ++status.tx_errors;
                fail_locked();
                break;
            }
        }
    }
    apply_pending_time_locked();
    portEXIT_CRITICAL(&lock);
}

static void submit_event(const tx_event_t *event)
{
    if (event->channel == TX_WAKE) return;
    const sync_frame_t *frame = &event->frame;
    tx_channel_t channel = event->channel;
    if (channel == TX_SEEKER && !CONFIG_SYNC_SEEKER_TIME_PACKET) {
        portENTER_CRITICAL(&lock);
        settle_locked(channel, frame);
        portEXIT_CRITICAL(&lock);
        return;
    }
    char bytes[SYNC_RMC_CAP];
    int length = channel == TX_MID360 ?
        sync_format_rmc(frame->utc_sec, bytes, sizeof(bytes)) :
        sync_format_zda(frame->utc_sec, bytes, sizeof(bytes));
    uart_dev_t *hw = channel_hw(channel);
    portENTER_CRITICAL(&lock);
    uint64_t submitted;
    if (gptimer_get_raw_count(timer, &submitted) != ESP_OK) {
        drop_locked(channel, frame, false);
        fail_locked();
    } else {
        uint64_t delay = submitted >= frame->edge_us ? submitted - frame->edge_us : UINT64_MAX;
        bool in_window = channel == TX_MID360 ?
            delay >= SYNC_MID360_TX_MIN_US && delay <= SYNC_MID360_TX_MAX_US - SYNC_TX_GUARD_US :
            !status.seeker_pps_high && delay >= SYNC_SEEKER_HIGH_US &&
            submitted - frame->scheduled_us < SYNC_SEEKER_TX_LIMIT_US - SYNC_TX_GUARD_US;
        /* Check-to-FIFO-fill is bounded and cannot be preempted by Wi-Fi/flash.
         * No UART driver TX API or software byte ring is used. */
        if (length > 0 && in_window && sync_frame_is_current(&core, frame, submitted) &&
            !lanes[channel].busy && uart_ll_is_tx_idle(hw) &&
            uart_ll_get_txfifo_len(hw) >= (uint32_t)length) {
            uart_ll_write_txfifo(hw, (const uint8_t *)bytes, (uint32_t)length);
            lanes[channel].busy = true;
            lanes[channel].submitted_us = submitted;
            lanes[channel].in_flight = *frame;
            sync_uart_status_t *out = channel_status(channel);
            out->sequence = frame->sequence;
            out->utc_sec = frame->utc_sec;
            out->generation = frame->generation;
            out->tx_delay_us = delay;
            if (channel == TX_MID360) memcpy(status.last_rmc, bytes, (size_t)length + 1);
            else memcpy(status.last_zda, bytes, (size_t)length + 1);
        } else drop_locked(channel, frame, false);
    }
    portEXIT_CRITICAL(&lock);
}

static void tx_worker(void *arg)
{
    (void)arg;
    tx_event_t event;
    for (;;) {
        service_tx();
        portENTER_CRITICAL(&lock);
        bool active = lanes[TX_SEEKER].busy || lanes[TX_MID360].busy;
        portEXIT_CRITICAL(&lock);
        if (xQueueReceive(frames, &event, active ? pdMS_TO_TICKS(1) : portMAX_DELAY) == pdTRUE) {
            service_tx();
            submit_event(&event);
        }
        service_tx();
    }
}

esp_err_t sync_output_start(uint32_t led_duration_ms)
{
    if (led_duration_ms > SYNC_LED_MAX_MS) return ESP_ERR_INVALID_ARG;
    led = (sync_led_t){ .duration_ms = led_duration_ms };
    /* Preload the inactive level before enabling the LED output. */
    sync_led_turn_off();
    sync_pps_lower_both();
    sync_gemini_lower();
    gemini_deadline_us = 0;
    gpio_config_t pins = { .pin_bit_mask = PPS_MASK | GEMINI_MASK | LED_MASK, .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&pins), "sync", "PPS/Gemini/LED GPIO");
    ESP_RETURN_ON_ERROR(gpio_set_drive_capability(4, GPIO_DRIVE_CAP_2), "sync", "drive A");
    ESP_RETURN_ON_ERROR(gpio_set_drive_capability(6, GPIO_DRIVE_CAP_2), "sync", "drive B");
    ESP_RETURN_ON_ERROR(gpio_set_drive_capability(SYNC_GEMINI_GPIO, GPIO_DRIVE_CAP_2), "sync", "Gemini drive");
    pins.pin_bit_mask = TX_MASK;
    /* Preload UART idle before GPIO output enable, including PPS-only mode.
     * Hold both RX lines high throughout UART setup until the matrix takes over. */
    REG_WRITE(GPIO_OUT_W1TS_REG, TX_MASK);
    ESP_RETURN_ON_ERROR(gpio_config(&pins), "sync", "TX GPIO");
    ESP_RETURN_ON_ERROR(gpio_set_drive_capability(5, GPIO_DRIVE_CAP_2), "sync", "TX A drive");
    ESP_RETURN_ON_ERROR(gpio_set_drive_capability(7, GPIO_DRIVE_CAP_2), "sync", "TX B drive");
    for (int port = UART_NUM_0; port <= UART_NUM_1; ++port) {
        uart_config_t uart = { .baud_rate = 9600,
            .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
            .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
            .source_clk = UART_SCLK_DEFAULT };
        ESP_RETURN_ON_ERROR(uart_driver_install(port, 256, 0, 0, NULL, 0), "sync", "UART driver");
        ESP_RETURN_ON_ERROR(uart_param_config(port, &uart), "sync", "UART config");
        ESP_RETURN_ON_ERROR(uart_disable_rx_intr(port), "sync", "RX disable");
    }
    esp_rom_gpio_connect_out_signal(5, U0TXD_OUT_IDX, false, false);
    esp_rom_gpio_connect_out_signal(7, U1TXD_OUT_IDX, false, false);
    frames = xQueueCreateStatic(TX_QUEUE_LENGTH, sizeof(tx_event_t), queue_bytes, &queue_storage);
    if (!frames) return ESP_ERR_NO_MEM;
    gptimer_config_t config = { .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP, .resolution_hz = 1000000, .intr_priority = 3 };
    ESP_RETURN_ON_ERROR(gptimer_new_timer(&config, &timer), "sync", "timer create");
    gptimer_event_callbacks_t callbacks = { .on_alarm = alarm_callback };
    ESP_RETURN_ON_ERROR(gptimer_register_event_callbacks(timer, &callbacks, NULL), "sync", "timer callback");
    sync_core_init(&core, SYNC_BOOT_ALARM_US, SYNC_BOOT_UTC_SEC);
    ESP_RETURN_ON_ERROR(arm_next_locked(), "sync", "timer alarm");
    if (xTaskCreate(tx_worker, "sync_tx", 4096, NULL, 20, NULL) != pdPASS) return ESP_ERR_NO_MEM;
    ESP_RETURN_ON_ERROR(gptimer_enable(timer), "sync", "timer enable");
    status.running = true;
    esp_err_t err = gptimer_start(timer);
    if (err != ESP_OK) {
        portENTER_CRITICAL(&lock);
        fail_locked();
        portEXIT_CRITICAL(&lock);
    }
    return err;
}

esp_err_t sync_output_set_led_duration_ms(uint32_t led_duration_ms)
{
    if (led_duration_ms > SYNC_LED_MAX_MS) return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&lock);
    sync_led_set_duration_ms(&led, led_duration_ms);
    portEXIT_CRITICAL(&lock);
    return ESP_OK;
}

esp_err_t sync_output_set_time(int64_t utc_ms, sync_time_source_t source)
{
    if (!sync_valid_time_ms(utc_ms) || (source != TIME_BROWSER && source != TIME_MANUAL))
        return ESP_ERR_INVALID_ARG;
    portENTER_CRITICAL(&lock);
    if (!status.running || pending_time.pending) {
        portEXIT_CRITICAL(&lock);
        return ESP_ERR_INVALID_STATE;
    }
    pending_time.utc_ms = utc_ms;
    status.time_error = ESP_OK;
    pending_time.source = source;
    if (gptimer_get_raw_count(timer, &pending_time.requested_us) != ESP_OK) {
        fail_locked();
        portEXIT_CRITICAL(&lock);
        return ESP_ERR_INVALID_STATE;
    }
    pending_time.pending = true;
    pending_time.waiting = false;
    if (!status.gemini_trigger.high) gemini_deadline_us = 0;
    /* An idle worker sleeps on the queue. Apply immediately when no frame is
     * active, including before the first PPS; otherwise its TX events wake it. */
    apply_pending_time_locked();
    if (status.running && !pending_time.waiting && arm_next_locked() != ESP_OK) fail_locked();
    portEXIT_CRITICAL(&lock);
    return ESP_OK;
}

void sync_output_status(sync_status_t *out)
{
    portENTER_CRITICAL(&lock);
    *out = status;
    out->seeker_tx_enabled = CONFIG_SYNC_SEEKER_TIME_PACKET;
    out->led_duration_ms = led.duration_ms;
    out->led_on = led.on;
    gptimer_get_raw_count(timer, &out->uptime_us);
    out->utc_ms = sync_core_now_ms(&core, out->uptime_us);
    out->pps_sequence = core.sequence;
    out->pps_utc_sec = core.frame.utc_sec;
    out->generation = core.generation;
    out->time_pending = pending_time.pending;
    out->wait_reason = !status.running ? SYNC_WAIT_NONE : pending_time.pending ?
        (pending_time.waiting ? SYNC_WAIT_TIME : SYNC_WAIT_DRAIN) :
        !core.sequence ? SYNC_WAIT_BOOT : SYNC_WAIT_NONE;
    out->resume_in_ms = (out->wait_reason == SYNC_WAIT_BOOT || out->wait_reason == SYNC_WAIT_TIME) &&
        core.deadline_us > out->uptime_us ?
        (uint32_t)((core.deadline_us - out->uptime_us + 999) / 1000) : 0;
    portEXIT_CRITICAL(&lock);
}
