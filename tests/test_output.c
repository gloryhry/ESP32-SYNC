/* Run the production ISR and TX service against deterministic timer/GPIO/UART
 * devices. These tests prove dispatch and ownership, not physical timing. */
#include <setjmp.h>
#include <stdio.h>
#include "../main/sync_output.c"

struct output_test_timer { unsigned unused; } fake_timer;
uart_dev_t output_test_uart[2];
unsigned output_test_lock_depth;
static uint64_t fake_now, armed_deadline, uart_until[2];
#define LED_IDLE (SYNC_LED_ACTIVE_HIGH ? 0u : LED_MASK)
static uint32_t gpio_levels, gpio_outputs;
static unsigned rise_cost_us, queued_events[TX_CHANNELS], led_off_writes, arm_calls;
static unsigned baud[2], routed[8], installs[2], writes[2], byte_count[2], fifo_space[2];
static uint8_t transmitted[2][SYNC_RMC_CAP];
static uint64_t write_at[2];
static bool alarm_enabled, timer_started, fail_alarm, fail_count, fail_start, queue_fail;
static bool forced_busy[2];
static tx_event_t queue_items[TX_QUEUE_LENGTH];
static unsigned queue_head, queue_used;
static jmp_buf worker_exit;
static bool run_worker;
static unsigned worker_waits;
static unsigned tx_preloads;
static int fail_uart_port;
static unsigned fail_uart_stage;
static unsigned gemini_rise_cost_us, control_events;
static unsigned count_calls, fail_count_call;
typedef struct { uint64_t at; uint32_t value, before; unsigned address; } gpio_write_t;
static gpio_write_t gpio_writes[128];
static unsigned gpio_write_count;

static void assert_tx_idle_gpio(void)
{
    assert((gpio_outputs & TX_MASK) == TX_MASK);
    assert((gpio_levels & TX_MASK) == TX_MASK);
}

void output_test_reg_write(unsigned address, uint32_t value)
{
    assert(value == BIT(4) || value == BIT(6) || value == PPS_MASK || value == PPS_RISE_MASK || value == GEMINI_MASK ||
           value == LED_MASK || value == TX_MASK);
    if (gpio_write_count < sizeof(gpio_writes) / sizeof(*gpio_writes))
        gpio_writes[gpio_write_count++] = (gpio_write_t){fake_now, value, gpio_levels, address};
    if (value == LED_MASK && address == (SYNC_LED_ACTIVE_HIGH ? GPIO_OUT_W1TC_REG : GPIO_OUT_W1TS_REG))
        ++led_off_writes;
    if (address == GPIO_OUT_W1TS_REG) {
        if (value == TX_MASK) {
            assert(!timer_started && !(gpio_outputs & TX_MASK));
            ++tx_preloads;
        }
        gpio_levels |= value;
        if (value == PPS_RISE_MASK) fake_now += rise_cost_us;
        if (value == GEMINI_MASK) fake_now += gemini_rise_cost_us;

    } else {
        assert(address == GPIO_OUT_W1TC_REG);
        gpio_levels &= ~value;
    }
}
esp_err_t gpio_config(const gpio_config_t *pins)
{
    if (pins->pin_bit_mask & LED_MASK) assert(((gpio_levels & LED_MASK) == LED_IDLE));
    if (pins->pin_bit_mask & PPS_RISE_MASK) {
        assert((pins->pin_bit_mask & PPS_RISE_MASK) == PPS_RISE_MASK);
        assert(!(gpio_levels & PPS_RISE_MASK));
    }
    if (pins->pin_bit_mask & TX_MASK) {
        assert(pins->pin_bit_mask == TX_MASK && tx_preloads == 1);
        assert((gpio_levels & TX_MASK) == TX_MASK);
    }
    assert(pins->mode == GPIO_MODE_OUTPUT);
    gpio_outputs |= (uint32_t)pins->pin_bit_mask;
    return ESP_OK;
}
esp_err_t gpio_set_drive_capability(int pin, int capability)
{ (void)pin; (void)capability; return ESP_OK; }
void esp_rom_gpio_connect_out_signal(unsigned pin, unsigned signal, bool invert, bool oe_invert)
{
    assert(pin == 5 || pin == 7);
    assert_tx_idle_gpio();
    assert(installs[0] == 1 && installs[1] == 1);
    assert(baud[0] == 9600 && baud[1] == 9600);
    assert(!invert && !oe_invert);
    routed[pin] = signal;
}
esp_err_t gptimer_get_raw_count(gptimer_handle_t handle, uint64_t *count)
{
    assert(handle == &fake_timer);
    ++count_calls;
    if (fail_count || (fail_count_call && count_calls == fail_count_call)) return ESP_FAIL;
    *count = fake_now;
    return ESP_OK;
}
esp_err_t gptimer_set_alarm_action(gptimer_handle_t handle, const gptimer_alarm_config_t *alarm)
{
    assert(handle == &fake_timer);
    assert(!timer_started || output_test_lock_depth == 1);
    ++arm_calls;
    if (alarm && fail_alarm) return ESP_FAIL;
    alarm_enabled = alarm != NULL;
    armed_deadline = alarm ? alarm->alarm_count : 0;
    return ESP_OK;
}
esp_err_t gptimer_new_timer(const gptimer_config_t *config, gptimer_handle_t *handle)
{
    assert(config->resolution_hz == 1000000 && config->intr_priority == 3);
    *handle = &fake_timer;
    return ESP_OK;
}
esp_err_t gptimer_register_event_callbacks(gptimer_handle_t handle,
                                         const gptimer_event_callbacks_t *callbacks, void *arg)
{
    assert(handle == &fake_timer && callbacks->on_alarm == alarm_callback && !arg);
    return ESP_OK;
}
esp_err_t gptimer_enable(gptimer_handle_t handle)
{ assert(handle == &fake_timer); return ESP_OK; }
esp_err_t gptimer_start(gptimer_handle_t handle)
{
    assert(handle == &fake_timer);
    if (fail_start) return ESP_FAIL;
    timer_started = true;
    return ESP_OK;
}
QueueHandle_t xQueueCreateStatic(unsigned count, unsigned size, uint8_t *bytes, StaticQueue_t *storage)
{
    assert(count == 2 && size == sizeof(tx_event_t) && bytes && storage);
    return storage;
}
BaseType_t xQueueSendFromISR(QueueHandle_t queue, const void *item, BaseType_t *wake)
{
    assert(queue && output_test_lock_depth == 1);
    *wake = pdFALSE;
    if (queue_fail || queue_used == TX_QUEUE_LENGTH) return pdFALSE;
    const tx_event_t *event = item;
    queue_items[(queue_head + queue_used++) % TX_QUEUE_LENGTH] = *event;
    if (event->channel == TX_WAKE) ++control_events;
    else ++queued_events[event->channel];
    return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t queue, void *item, uint32_t wait)
{
    assert(queue && !output_test_lock_depth);
    if (queue_used) {
        *(tx_event_t *)item = queue_items[queue_head];
        queue_head = (queue_head + 1) % TX_QUEUE_LENGTH;
        --queue_used;
        return pdTRUE;
    }
    if (run_worker) {
        if (wait == portMAX_DELAY) longjmp(worker_exit, 1);
        assert(wait == 1); /* The real worker must never block >1ms while busy. */
        ++worker_waits;
        assert(worker_waits <= 151);
        fake_now += 1000;
    }
    return pdFALSE;
}
BaseType_t xTaskCreate(void (*task)(void *), const char *name, unsigned stack,
                      void *arg, unsigned priority, void *handle)
{
    assert(task == tx_worker && !strcmp(name, "sync_tx") && stack >= 4096 && priority == 20);
    assert(!arg && !handle);
    return pdPASS;
}
void vTaskDelay(uint32_t ticks) { (void)ticks; assert(!"TX must not wait on a single UART"); }
esp_err_t uart_driver_install(int port, int rx, int tx, int queue_size, void *queue, int flags)
{
    assert(port >= 0 && port < 2 && rx == 256 && !tx && !queue_size && !queue && !flags);
    assert_tx_idle_gpio();
    ++installs[port];
    return port == fail_uart_port && fail_uart_stage == 1 ? ESP_FAIL : ESP_OK;
}
esp_err_t uart_param_config(int port, const uart_config_t *config)
{
    assert(port >= 0 && port < 2 && config->baud_rate == 9600);
    assert_tx_idle_gpio();
    assert(config->data_bits == 8 && config->parity == 0 && config->stop_bits == 1 && !config->flow_ctrl);
    if (port == fail_uart_port && fail_uart_stage == 2) return ESP_FAIL;
    baud[port] = (unsigned)config->baud_rate; return ESP_OK;
}
esp_err_t uart_disable_rx_intr(int port)
{
    assert(port >= 0 && port < 2);
    assert_tx_idle_gpio();
    return port == fail_uart_port && fail_uart_stage == 3 ? ESP_FAIL : ESP_OK;
}
static unsigned port_of(uart_dev_t *hw)
{
    assert(hw == &output_test_uart[0] || hw == &output_test_uart[1]);
    return (unsigned)(hw - output_test_uart);
}
bool uart_ll_is_tx_idle(uart_dev_t *uart)
{
    unsigned port = port_of(uart);
    return !forced_busy[port] && fake_now >= uart_until[port];
}
uint32_t uart_ll_get_txfifo_len(uart_dev_t *uart) { return fifo_space[port_of(uart)]; }
void uart_ll_write_txfifo(uart_dev_t *uart, const uint8_t *bytes, unsigned count)
{
    unsigned port = port_of(uart);
    assert(output_test_lock_depth == 1 && uart_ll_is_tx_idle(uart));
    assert(count <= sizeof(transmitted[port]) && count <= fifo_space[port]);
    memcpy(transmitted[port], bytes, count);
    byte_count[port] = count;
    write_at[port] = fake_now;
    uart_until[port] = fake_now + ((uint64_t)count * 10 * 1000000 + baud[port] - 1) / baud[port];
    ++writes[port];
}
static void reset_state(void)
{
    memset(&core, 0, sizeof(core)); memset(&led, 0, sizeof(led));
    memset(&status, 0, sizeof(status)); memset(&pending_time, 0, sizeof(pending_time));
    memset(lanes, 0, sizeof(lanes)); memset(queued_events, 0, sizeof(queued_events));
    memset(installs, 0, sizeof(installs)); memset(writes, 0, sizeof(writes));
    memset(routed, 0, sizeof(routed)); memset(baud, 0, sizeof(baud));
    memset(uart_until, 0, sizeof(uart_until)); memset(forced_busy, 0, sizeof(forced_busy));
    fake_now = armed_deadline = 0;
    gpio_levels = gpio_outputs = led_off_writes = arm_calls = output_test_lock_depth = 0;
    tx_preloads = fail_uart_stage = 0;
    gemini_deadline_us = gemini_rise_cost_us = control_events = gpio_write_count = 0;
    count_calls = fail_count_call = 0;
    fail_uart_port = -1;
    queue_head = queue_used = worker_waits = 0;
    rise_cost_us = 3;
    fifo_space[0] = fifo_space[1] = SOC_UART_FIFO_LEN;
    alarm_enabled = timer_started = fail_alarm = fail_count = fail_start = queue_fail = run_worker = false;
}
// Keep relative timing cases anchored to the first hardware timer tick.
#define T(us) (SYNC_BOOT_ALARM_US + UINT64_C(us) - UINT64_C(100000))
static void start(uint32_t duration_ms)
{
    reset_state();
    assert(sync_output_start(duration_ms) == ESP_OK);
    assert(status.running && !led.on && !led.off_deadline_us && gpio_levels == (LED_IDLE | TX_MASK));
    assert(tx_preloads == 1);
    assert(alarm_enabled && armed_deadline == T(100000));
    assert(installs[0] == 1 && installs[1] == 1);
    assert(routed[5] == U0TXD_OUT_IDX && routed[7] == U1TXD_OUT_IDX && routed[5] != routed[7]);
}
static void raw_alarm_at(uint64_t now)
{
    fake_now = now;
    gptimer_alarm_event_data_t event = {.alarm_value = armed_deadline, .count_value = now};
    alarm_enabled = false;
    assert(!alarm_callback(timer, &event, NULL));
    assert(output_test_lock_depth == 0);
}
/* UART tests manually deliver primary events. Deliver intervening
 * auxiliary alarms too, without servicing their UART queues or concealing
 * lateness of the explicitly requested primary event. Fault tests can invoke
 * raw_alarm_at() to withhold an auxiliary interrupt deliberately. */
static void alarm_at(uint64_t now)
{
    while (alarm_enabled && armed_deadline < now && armed_deadline < core.deadline_us)
        raw_alarm_at(armed_deadline);
    raw_alarm_at(now);
}
static void drain_tx(void)
{
    tx_event_t event;
    service_tx();
    while (xQueueReceive(frames, &event, 0) == pdTRUE) {
        service_tx(); submit_event(&event); service_tx();
    }
}
static void first_fall_and_send(void)
{
    alarm_at(core.deadline_us); /* Seeker */
    alarm_at(core.deadline_us); /* MID360, measured rise +20ms. */
    assert(status.pps_high && queued_events[TX_MID360] == 1);
    alarm_at(T(200000));
    assert(!status.pps_high && !(gpio_levels & PPS_MASK));
    assert(queued_events[TX_SEEKER] == 1 && queue_used == 2);
}
static void test_normal_and_worker(void)
{
    start(300); alarm_at(T(100000));
    assert(core.frame.edge_us == T(100003) && armed_deadline == T(101003));
    assert(led.off_deadline_us == T(400003) && status.pps_high);
    assert(!writes[0] && !writes[1] && status.seeker_pps_high);
    alarm_at(T(105003)); drain_tx();
    assert((gpio_levels & PPS_MASK) == BIT(6) && !status.seeker_pps_high && status.pps_high);
    if (CONFIG_SYNC_SEEKER_TIME_PACKET) {
        assert(writes[0] == 1 && byte_count[0] == 38 && status.seeker.tx_delay_us == 5000);
        assert(!strcmp(status.last_zda, "$GPZDA,000000.00,01,01,2026,00,00*60\r\n"));
        assert(!memcmp(transmitted[0], status.last_zda, 38));
    } else assert(!writes[0] && !status.last_zda[0]);
    alarm_at(T(120003));
    /* Execute the actual worker loop, exiting only at its idle queue wait. */
    run_worker = true;
    if (!setjmp(worker_exit)) tx_worker(NULL);
    run_worker = false;
    assert(worker_waits == 73 && status.mid360.count == 1);
    assert(write_at[1] == T(120003) && byte_count[1] == 70 && status.mid360.tx_delay_us == 20000);
    assert(!memcmp(transmitted[1], "$GPRMC,000000.000,", 17));
    alarm_at(T(200000)); drain_tx();
    assert(status.seeker.count == CONFIG_SYNC_SEEKER_TIME_PACKET && lanes[0].settled && lanes[1].settled);
    alarm_at(T(400003));
    assert(!led.on && ((gpio_levels & LED_MASK) == LED_IDLE) && core.deadline_us == T(1100000));
}
static void test_led_and_configuration(void)
{
    const unsigned durations[] = {0, 1, 5, 20, 100, 200, 300, 999};
    for (size_t i = 0; i < sizeof(durations) / sizeof(*durations); ++i) {
        start(durations[i]); alarm_at(T(100000));
        while (core.sequence == 1 && (core.phase != SYNC_RISE || led.on)) {
            sync_core_t before = core;
            uint64_t next = armed_deadline;
            bool led_only = next < core.deadline_us;
            alarm_at(next);
            if (led_only) assert(!memcmp(&before, &core, sizeof(core)));
        }
        assert(core.deadline_us == T(1100000) && !led.on && queued_events[0] == 1 && queued_events[1] == 1);
    }
    start(300); alarm_at(T(100000));
    uint64_t end = led.off_deadline_us;
    assert(sync_output_set_led_duration_ms(0) == ESP_OK);
    assert(sync_output_set_led_duration_ms(700) == ESP_OK);
    assert(sync_output_set_led_duration_ms(1000) == ESP_ERR_INVALID_ARG);
    assert(led.on && led.off_deadline_us == end && led.duration_ms == 700);
    first_fall_and_send(); drain_tx();
    alarm_at(end); alarm_at(T(1100000));
    assert(led.on && led.off_deadline_us == core.frame.edge_us + 700000);
    end = led.off_deadline_us;
    assert(sync_output_set_led_duration_ms(0) == ESP_OK && led.on);
    sync_status_t snapshot; sync_output_status(&snapshot);
    assert(snapshot.led_on && !snapshot.led_duration_ms);
    alarm_at(core.deadline_us); alarm_at(core.deadline_us); alarm_at(T(1200000)); alarm_at(end); alarm_at(T(2100000));
    assert(!led.on && !led.off_deadline_us && ((gpio_levels & LED_MASK) == LED_IDLE));
    /* Late LED-only expiry is harmless; coincident PPS retriggers first. */
    start(7); alarm_at(T(100000)); alarm_at(T(105003)); sync_core_t before = core;
    alarm_at(T(107002)); assert(led.on && !memcmp(&before, &core, sizeof(core)));
    raw_alarm_at(T(117003)); assert(!led.on && status.running && !status.max_alarm_late_us);
    start(999); alarm_at(T(105000)); first_fall_and_send();
    end = led.off_deadline_us; unsigned offs = led_off_writes;
    alarm_at(end);
    assert(core.sequence == 2 && led.on && led.off_deadline_us == core.frame.edge_us + 999000);
    assert(led_off_writes == offs && status.running);
}
static tx_event_t current_event(tx_channel_t channel)
{ return (tx_event_t){.channel = channel, .frame = core.frame}; }
static void test_immediate_boot(void)
{
    start(300);
    sync_status_t s; sync_output_status(&s);
    assert(s.running && s.wait_reason == SYNC_WAIT_BOOT && !s.time_pending);
    assert(s.seeker_tx_enabled == CONFIG_SYNC_SEEKER_TIME_PACKET);
    assert(armed_deadline == 1 && s.resume_in_ms <= 1 && !s.pps_sequence);
    alarm_at(0);
    assert(!core.sequence && !writes[0] && !writes[1] && !led.on);
    alarm_at(1);
    sync_output_status(&s);
    assert(s.pps_sequence == 1 && s.pps_utc_sec == SYNC_BOOT_UTC_SEC);
    assert(s.wait_reason == SYNC_WAIT_NONE && !s.resume_in_ms && s.pps_high);
    assert(s.led_on && core.frame.edge_us < 1000);
    alarm_at(core.deadline_us); drain_tx();
    assert(writes[0] == CONFIG_SYNC_SEEKER_TIME_PACKET && !writes[1]);
    alarm_at(core.deadline_us); drain_tx();
    assert(writes[1] == 1 && write_at[1] < 25000);
    assert(!memcmp(transmitted[1], "$GPRMC,000000.000,", 17));
    alarm_at(core.deadline_us); drain_tx();
    assert(writes[0] == CONFIG_SYNC_SEEKER_TIME_PACKET);
}
static void test_windows_and_fifo(void)
{
    const uint64_t delays[] = {9999, 10000, 20000, 49900, 49901, 50000};
    for (size_t i = 0; i < sizeof(delays) / sizeof(*delays); ++i) {
        start(0); alarm_at(T(100000));
        tx_event_t event = current_event(TX_MID360);
        fake_now = event.frame.edge_us + delays[i]; submit_event(&event);
        bool accepted = delays[i] >= 10000 && delays[i] <= 49900;
        assert(writes[1] == (unsigned)accepted);
        assert(status.mid360.dropped == (unsigned)!accepted && status.dropped_count == (unsigned)!accepted);
    }
    for (unsigned port = 0; port < 2; ++port) {
        start(0); alarm_at(T(100000)); alarm_at(T(105003));
        tx_event_t event = current_event(port == 0 ? TX_SEEKER : TX_MID360);
        fake_now = event.frame.edge_us + (port ? 20000 : 5000);
        fifo_space[port] = 1; submit_event(&event);
        assert(!writes[port] && status.dropped_count == 1 && lanes[event.channel].settled);
    }
    /* A late ISR leaves GPIO4 high, even if the nominal 5 ms has elapsed. */
    start(0); alarm_at(T(100000)); alarm_at(T(101003));
    fake_now = core.frame.edge_us + SYNC_SEEKER_HIGH_US;
    tx_event_t early = current_event(TX_SEEKER);
    submit_event(&early);
    assert(!writes[0] && status.seeker.dropped == 1 && status.seeker_pps_high);
    const uint64_t seeker_delays[] = {99899, 99900};
    for (unsigned i = 0; i < 2; ++i) {
        start(0); alarm_at(T(100000)); alarm_at(T(105003));
        tx_event_t event = current_event(TX_SEEKER);
        fake_now = event.frame.scheduled_us + seeker_delays[i]; submit_event(&event);
        assert(writes[0] == (unsigned)(i == 0));
    }
}
static void test_independent_and_timeout(void)
{
    start(0); alarm_at(T(100000)); alarm_at(T(105003)); drain_tx();
    alarm_at(T(120003)); drain_tx(); /* GPZDA is still on the wire. */
    forced_busy[1] = true;
    assert(writes[0] == 1 && writes[1] == 1 && lanes[0].busy && lanes[1].busy);
    alarm_at(T(200000)); service_tx();
    assert(status.seeker.count == 1 && status.mid360.count == 0 && status.running);
    fake_now = write_at[1] + SYNC_TX_TIMEOUT_US; service_tx(); assert(status.running);
    ++fake_now; service_tx();
    assert(!status.running && status.tx_errors == 1 && status.mid360.tx_errors == 1);
    assert(!status.seeker.tx_errors && !(gpio_levels & PPS_MASK) && ((gpio_levels & LED_MASK) == LED_IDLE));
    unsigned faults = (unsigned)status.timer_faults; service_tx();
    assert(status.timer_faults == faults);
    start(0); alarm_at(T(100000)); alarm_at(T(105003));
    tx_event_t event = current_event(TX_SEEKER); submit_event(&event); forced_busy[0] = true;
    fake_now += SYNC_TX_TIMEOUT_US + 1; service_tx();
    assert(!status.running && status.seeker.tx_errors == 1 && !status.mid360.tx_errors);
}
static void test_queue_and_stale(void)
{
    start(0); alarm_at(T(100000)); first_fall_and_send();
    tx_event_t old = queue_items[0];
    alarm_at(T(1100000)); alarm_at(T(1105003)); alarm_at(T(1120003)); alarm_at(T(1200000));
    assert(status.queue_drops == 2 && status.dropped_count == 2);
    assert(status.seeker.queue_drops == 1 && status.mid360.queue_drops == 1);
    assert(lanes[0].settled && lanes[1].settled);
    drain_tx();
    assert(!writes[0] && !writes[1] && status.dropped_count == 4);
    /* An old entry cannot settle the next cycle or satisfy its time barrier. */
    alarm_at(T(2100000));
    submit_event(&old);
    assert(!lanes[0].settled && !lanes[1].settled);
    tx_event_t wrong_generation = current_event(TX_MID360);
    ++wrong_generation.frame.generation; fake_now = core.frame.edge_us + 20000;
    submit_event(&wrong_generation); assert(!lanes[1].settled);
}
static void test_calibration_barrier(void)
{
    for (unsigned last_port = 0; last_port < 2; ++last_port) {
        start(300); alarm_at(T(100000));
        alarm_at(T(105003)); drain_tx(); forced_busy[0] = true;
        fake_now = T(110000);
        assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000 + 123, TIME_MANUAL) == ESP_OK);
        assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_ERR_INVALID_STATE);
        uint64_t led_end = led.off_deadline_us;
        alarm_at(T(120003)); drain_tx(); forced_busy[1] = true;
        fake_now = T(195000); service_tx(); assert(pending_time.pending && status.pps_high);
        alarm_at(T(200000)); drain_tx();
        assert(pending_time.pending && !status.calibration_count);
        fake_now = T(204000);
        forced_busy[1 - last_port] = false; service_tx();
        assert(pending_time.pending && !status.calibration_count);
        forced_busy[last_port] = false; service_tx();
        assert(pending_time.pending && pending_time.waiting && core.generation == 1 && !status.calibration_count);
        uint64_t pause_start = fake_now, resume = core.deadline_us;
        assert(resume >= pause_start + SYNC_CALIBRATION_WAIT_US && resume < pause_start + SYNC_CALIBRATION_WAIT_US + SYNC_PERIOD_US);
        assert(sync_core_now_ms(&core, pause_start) == SYNC_BOOT_UTC_SEC * 1000 + 217);
        assert(led.on && led.off_deadline_us == led_end && armed_deadline == led_end);
        alarm_at(led_end); assert(!led.on && status.running);
        unsigned sent[2] = {writes[0], writes[1]};
        sync_frame_t old = core.frame;
        for (uint64_t t = pause_start + SYNC_PERIOD_US; t < resume; t += SYNC_PERIOD_US) {
            alarm_at(t); service_tx();
            sync_status_t s; sync_output_status(&s);
            assert(s.wait_reason == SYNC_WAIT_TIME && s.time_pending && !s.pps_high);
            assert(s.pps_sequence == 1 && !s.calibration_count && s.resume_in_ms);
            assert(writes[0] == sent[0] && writes[1] == sent[1] && !led.on);
        }
        fake_now = resume - 1;
        assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_ERR_INVALID_STATE);
        submit_event(&(tx_event_t){.channel = TX_SEEKER, .frame = old});
        submit_event(&(tx_event_t){.channel = TX_MID360, .frame = old});
        assert(writes[0] == sent[0] && writes[1] == sent[1]);
        alarm_at(core.deadline_us);
        assert(!pending_time.pending && status.calibration_count == 1);
        int64_t calibrated_sec = core.frame.utc_sec;
        alarm_at(core.deadline_us); drain_tx();
        assert(status.seeker.generation == 1 && status.seeker.utc_sec == calibrated_sec);
        assert(!strncmp(status.last_zda, "$GPZDA,000011.00,", 17));
        alarm_at(core.deadline_us); drain_tx();
        assert(status.mid360.generation == 1 && status.mid360.utc_sec == calibrated_sec);
    }
    /* Both dropped is also terminal, but PPS must finish before calibration. */
    start(300); alarm_at(T(100000)); queue_fail = true;
    alarm_at(T(105003)); fake_now = T(110000); assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_OK);
    alarm_at(T(120003)); service_tx(); assert(pending_time.pending && status.pps_high);
    alarm_at(T(200000)); service_tx();
    assert(pending_time.pending && pending_time.waiting && !status.calibration_count && status.queue_drops == 2);
    assert(core.deadline_us >= fake_now + SYNC_CALIBRATION_WAIT_US);
    alarm_at(core.deadline_us);
    assert(!pending_time.pending && status.calibration_count == 1);
}
static void test_idle_calibration_and_drain_guard(void)
{
    for (unsigned during_boot = 0; during_boot < 2; ++during_boot) {
        start(300);
        if (!during_boot) {
            alarm_at(T(100000)); first_fall_and_send(); drain_tx();
            fake_now = T(203000); service_tx();
            alarm_at(T(500000) - 1); /* Idle between Gemini pulses. */
        }
        fake_now = during_boot ? 0 : T(500000);
        uint64_t accepted = fake_now, sequence = core.sequence;
        assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000 + 123, TIME_BROWSER) == ESP_OK);
        assert(pending_time.waiting && core.deadline_us >= accepted + SYNC_CALIBRATION_WAIT_US);
        assert(!status.calibration_count);
        sync_status_t s; sync_output_status(&s);
        assert(s.wait_reason == SYNC_WAIT_TIME && s.time_pending && s.resume_in_ms >= 10000);
        alarm_at(core.deadline_us - 1);
        assert(core.sequence == sequence && !status.pps_high);
        alarm_at(core.deadline_us);
        assert(core.sequence == sequence + 1 && core.frame.generation == 1);
        assert(status.calibration_count == 1 && status.source == TIME_BROWSER && !pending_time.pending);
        assert(core.frame.utc_sec == SYNC_BOOT_UTC_SEC + 11);
    }
    /* A worker delayed beyond the next rise cannot produce any old-time PPS. */
    start(300); alarm_at(T(100000));
    fake_now = T(100500);
    assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_MANUAL) == ESP_OK);
    first_fall_and_send();
    alarm_at(led.off_deadline_us);
    alarm_at(T(1100000));
    assert(core.sequence == 1 && !status.pps_high && !led.on);
    assert(!pending_time.waiting && armed_deadline == T(1101000));
    drain_tx(); /* Both queued frames are now stale; that satisfies the barrier. */
    assert(pending_time.waiting && core.deadline_us >= fake_now + SYNC_CALIBRATION_WAIT_US);
    /* An out-of-range future second fails atomically, retaining the old schedule. */
    start(0); fake_now = 0;
    uint64_t old_deadline = core.deadline_us;
    assert(sync_output_set_time(SYNC_MAX_UTC_MS, TIME_MANUAL) == ESP_OK);
    assert(!pending_time.pending && status.time_error == ESP_ERR_INVALID_ARG);
    assert(core.deadline_us == old_deadline && !core.generation && status.running);
}
static void assert_stopped(void)
{
    assert(core.phase == SYNC_FAULT && !status.running && !status.pps_high);
    assert(!led.on && !led.off_deadline_us && gpio_levels == (LED_IDLE | TX_MASK));
    assert(!alarm_enabled && status.timer_faults == 1);
    assert(sync_output_set_led_duration_ms(999) == ESP_OK);
    unsigned previous_arms = arm_calls;
    alarm_at(T(5000000));
    assert(!alarm_enabled && arm_calls == previous_arms && status.timer_faults == 1);
    assert(!led.on && led.duration_ms == 999);
}
static void test_faults(void)
{
    start(300); alarm_at(T(100000)); alarm_at(T(125004)); assert_stopped();
    start(300); fail_alarm = true; alarm_at(T(100000)); assert_stopped();
    start(300); alarm_at(T(100000)); fail_count = true; alarm_at(T(120003)); assert_stopped();
    reset_state(); fail_start = true; assert(sync_output_start(300) == ESP_FAIL); assert_stopped();
    start(300); alarm_at(T(100000)); first_fall_and_send(); drain_tx();
    fake_now = T(203000); service_tx();
    assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_OK);
    fail_alarm = true; alarm_at(led.off_deadline_us); assert_stopped();
    assert(!pending_time.pending && status.time_error == ESP_ERR_INVALID_STATE);
    assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_ERR_INVALID_STATE);
    start(300); fake_now = 0;
    assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_OK);
    alarm_at(core.deadline_us + SYNC_MAX_ISR_LATE_US + 1); assert_stopped();
}
static void advance_and_drain(uint64_t target)
{
    assert(target >= fake_now);
    while (alarm_enabled && armed_deadline <= target) {
        alarm_at(armed_deadline);
        drain_tx();
    }
    fake_now = target;
    drain_tx();
}
static void test_pps_only(void)
{
    start(300);
    /* A disabled UART cannot hold up PPS, MID360, or the time barrier. */
    forced_busy[0] = true;
    fifo_space[0] = 0;
    for (unsigned cycle = 1; cycle <= 32; ++cycle) {
        advance_and_drain(SYNC_BOOT_ALARM_US + (cycle - 1) * SYNC_PERIOD_US + 500000);
        sync_status_t s; sync_output_status(&s);
        assert(s.running && s.pps_sequence == cycle && s.mid360.count == cycle);
        assert(!s.seeker_tx_enabled && !writes[0] && !s.seeker.sequence && !s.seeker.count);
        assert(!s.last_zda[0] && !s.seeker.dropped && !s.seeker.queue_drops && !s.seeker.tx_errors);
        assert(!s.pps_high && !s.led_on && !s.dropped_count && !s.tx_errors);
        assert(s.mid360.tx_delay_us == SYNC_SEND_US);
    }
    /* Requests before MID360, during TX, after TX but before FALL, and while
     * idle must all release the barrier without a Seeker packet. */
    const uint64_t offsets[] = {10000, 30000, 95000, 101000, 500000};
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(*offsets); ++i) {
        start(300);
        forced_busy[0] = true;
        advance_and_drain(SYNC_BOOT_ALARM_US + offsets[i]);
        assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000 + 123, TIME_MANUAL) == ESP_OK);
        assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_ERR_INVALID_STATE);
        advance_and_drain(SYNC_BOOT_ALARM_US + 510000);
        assert(pending_time.waiting && !status.pps_high && !status.calibration_count);
        uint64_t resume = core.deadline_us;
        assert(resume >= SYNC_BOOT_ALARM_US + SYNC_MID360_HIGH_US + SYNC_CALIBRATION_WAIT_US);
        advance_and_drain(resume - 1);
        assert(core.sequence == 1 && !writes[0] && !status.calibration_count);
        advance_and_drain(resume + 500000);
        assert(core.sequence == 2 && !pending_time.pending && status.calibration_count == 1);
        assert(status.mid360.count == 2 && status.mid360.generation == 1 && !writes[0]);
        assert(!status.seeker.count && !status.seeker.dropped && !status.seeker.tx_errors);
    }
    /* Full/stale queues only count actual MID360 packet loss. */
    start(0); alarm_at(T(100000)); first_fall_and_send();
    alarm_at(T(1100000)); alarm_at(T(1105003)); alarm_at(T(1120003)); alarm_at(T(1200000));
    drain_tx();
    assert(status.mid360.dropped == 2 && status.mid360.queue_drops == 1);
    assert(status.dropped_count == 2 && status.queue_drops == 1);
    assert(!status.seeker.dropped && !status.seeker.queue_drops && !writes[0]);
    puts("PPS-only Seeker: no UART0 bytes/counters, MID360 progress, full queues and calibration before/during/after TX passed.");
}
static void test_tx_initialization(void)
{
    reset_state();
    assert(!(gpio_levels & TX_MASK) && !(gpio_outputs & TX_MASK));
    gpio_levels |= PPS_RISE_MASK; /* Simulate stale high output latches. */
    assert(sync_output_start(300) == ESP_OK);
    assert((gpio_outputs & GEMINI_MASK) && !(gpio_levels & PPS_RISE_MASK));
    assert(tx_preloads == 1 && (gpio_levels & TX_MASK) == TX_MASK);
    assert(routed[5] == U0TXD_OUT_IDX && routed[7] == U1TXD_OUT_IDX);
    /* Every failure before UART routing leaves both enabled GPIOs idle high.
     * Exercise install, parameter setup and RX-disable on both UARTs. */
    for (int port = 0; port < 2; ++port) for (unsigned stage = 1; stage <= 3; ++stage) {
        reset_state(); fail_uart_port = port; fail_uart_stage = stage;
        assert(sync_output_start(300) == ESP_FAIL);
        assert_tx_idle_gpio();
        assert(tx_preloads == 1 && !timer_started && !status.running);
        assert(!(gpio_levels & PPS_MASK) && ((gpio_levels & LED_MASK) == LED_IDLE));
        assert(!routed[5] && !routed[7] && !writes[0] && !writes[1]);
    }
    puts("TX initialization: PPS/Gemini low preloads, UART idle high before enable/install/routing, and six UART failure paths passed.");
}
static void test_gemini_cycles(void)
{
    start(300);
    gemini_rise_cost_us = 2;
    for (uint64_t cycle = 1; cycle <= 10000; ++cycle) {
        uint64_t base = SYNC_BOOT_ALARM_US + (cycle - 1) * SYNC_PERIOD_US;
        gpio_write_count = 0;
        advance_and_drain(base + SYNC_PERIOD_US - 1);
        unsigned rises = 0, falls = 0, pps_falls = 0;
        for (unsigned i = 0; i < gpio_write_count; ++i) {
            const gpio_write_t *w = &gpio_writes[i];
            if (w->address == GPIO_OUT_W1TS_REG && (w->value & GEMINI_MASK)) {
                assert(!(w->before & GEMINI_MASK));
                assert(w->at == base + rises * SYNC_GEMINI_PERIOD_US);
                assert(w->value == (rises ? GEMINI_MASK : PPS_RISE_MASK));
                if (!rises) assert(!(w->before & PPS_MASK));
                ++rises;
            }
            if (w->address == GPIO_OUT_W1TC_REG && (w->value & GEMINI_MASK) &&
                (w->before & GEMINI_MASK)) {
                uint64_t cost = falls ? gemini_rise_cost_us : rise_cost_us;
                assert(w->at == base + falls * SYNC_GEMINI_PERIOD_US + cost + SYNC_GEMINI_HIGH_US);
                assert(w->value == GEMINI_MASK);
                ++falls;
            }
            if (w->address == GPIO_OUT_W1TC_REG && (w->value & PPS_MASK)) {
                if (!pps_falls) assert(w->value == BIT(4) && w->at == base + rise_cost_us + 5000);
                else assert(w->value == BIT(6) && w->at == base + SYNC_MID360_HIGH_US);
                ++pps_falls;
            }
        }
        assert(rises == 10 && falls == 10 && pps_falls == 2);
        sync_status_t s; sync_output_status(&s);
        assert(s.running && s.pps_sequence == cycle && !s.pps_high);
        assert(s.gemini_trigger.count == cycle * 10 && !s.gemini_trigger.high);
        assert(s.gemini_trigger.pps_sequence == cycle && s.gemini_trigger.pulse_index == 9);
        assert(!s.gemini_trigger.generation && !gemini_deadline_us);
        assert(s.mid360.count == cycle && s.seeker.count == cycle * CONFIG_SYNC_SEEKER_TIME_PACKET);
        assert(!s.dropped_count && !s.tx_errors && !s.timer_faults && !s.max_alarm_late_us);
    }
    /* Initial ISR latency shortens only the first interval; later slots stay
     * on the original PPS plan instead of drifting with the delayed edge. */
    start(0); raw_alarm_at(SYNC_BOOT_ALARM_US + 4000);
    assert(gemini_deadline_us == core.frame.edge_us + SYNC_GEMINI_HIGH_US);
    advance_and_drain(SYNC_BOOT_ALARM_US + SYNC_PERIOD_US - 1);
    assert(status.gemini_trigger.count == 10 && status.max_alarm_late_us == 4000);
    advance_and_drain(SYNC_BOOT_ALARM_US + SYNC_PERIOD_US);
    assert(status.gemini_trigger.count == 11 && !status.gemini_trigger.pulse_index);
    /* With zero modeled GPIO latency, primary FALL, trigger RISE and LED OFF
     * can have the exact same deadline; each lane still advances once. */
    const uint32_t durations[] = {1, 5, 20, 100, 200, 300, 999};
    for (unsigned i = 0; i < sizeof(durations) / sizeof(*durations); ++i) {
        start(durations[i]); rise_cost_us = 0;
        advance_and_drain(SYNC_BOOT_ALARM_US + SYNC_PERIOD_US - 1);
        assert(status.running && !led.on && !status.pps_high && !status.gemini_trigger.high);
        assert(core.sequence == 1 && status.gemini_trigger.count == 10);
        assert(status.mid360.count == 1 && status.seeker.count == CONFIG_SYNC_SEEKER_TIME_PACKET);
    }
    puts("Gemini: 10000 PPS cycles / 100000 pulses, atomic first edges, absolute slots, measured-edge widths and coincident events passed.");
}
static void run_idle_worker(void)
{
    run_worker = true;
    if (!setjmp(worker_exit)) tx_worker(NULL);
    run_worker = false;
}
static void test_gemini_calibration(void)
{
    const uint64_t offsets[] = {500, 1000, 1003, 100500, 101000, 101001, 200500, 900500, 950000};
    for (unsigned i = 0; i < sizeof(offsets) / sizeof(*offsets); ++i) {
        start(300);
        advance_and_drain(SYNC_BOOT_ALARM_US + offsets[i]);
        uint64_t count = status.gemini_trigger.count, accepted = fake_now;
        uint64_t fall = gemini_deadline_us;
        bool high = status.gemini_trigger.high;
        assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000 + 123, TIME_MANUAL) == ESP_OK);
        assert(status.gemini_trigger.high == high);
        if (high) {
            assert(gemini_deadline_us == fall && !pending_time.waiting);
            advance_and_drain(fall - 1); assert(status.gemini_trigger.high);
            advance_and_drain(fall); assert(!status.gemini_trigger.high);
        }
        advance_and_drain(SYNC_BOOT_ALARM_US + 960000);
        assert(pending_time.waiting && !status.pps_high && !gemini_deadline_us);
        assert(status.gemini_trigger.count == count && !status.gemini_trigger.high);
        uint64_t resume = core.deadline_us;
        assert(resume >= accepted + SYNC_CALIBRATION_WAIT_US);
        if (high) assert(resume >= fall + SYNC_CALIBRATION_WAIT_US);
        advance_and_drain(resume - 1);
        assert(status.gemini_trigger.count == count && !status.gemini_trigger.high);
        advance_and_drain(resume + SYNC_PERIOD_US - 1);
        assert(status.gemini_trigger.count == count + 10 && status.calibration_count == 1);
        assert(status.gemini_trigger.pps_sequence == 2 && status.gemini_trigger.pulse_index == 9);
        assert(status.gemini_trigger.generation == 1 && !pending_time.pending);
        assert(!status.dropped_count && !status.queue_drops && !status.tx_errors);
    }
    /* By 95 ms both UARTs have drained. Only the GPIO6 fall can wake TX. */
    start(0); advance_and_drain(SYNC_BOOT_ALARM_US + 95000);
    assert(!queue_used && lanes[0].settled && lanes[1].settled && status.pps_high);
    assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_OK);
    assert(!pending_time.waiting && !status.seeker_pps_high);
    raw_alarm_at(armed_deadline);
    assert(queue_used == 1 && control_events == 1 && !status.pps_high);
    run_idle_worker();
    assert(pending_time.waiting && !queue_used);
    /* The last camera fall must wake an otherwise idle TX worker, even if
     * control events have already filled its queue. No UART metrics change. */
    for (unsigned full = 0; full < 2; ++full) {
        start(0); advance_and_drain(SYNC_BOOT_ALARM_US + 200500);
        assert(status.gemini_trigger.high && lanes[0].settled && lanes[1].settled);
        assert(!queue_used && !lanes[0].busy && !lanes[1].busy);
        run_idle_worker();
        if (full) {
            BaseType_t wake = pdFALSE;
            portENTER_CRITICAL(&lock);
            wake_tx_locked(&wake); wake_tx_locked(&wake);
            portEXIT_CRITICAL(&lock);
        }
        assert(sync_output_set_time(SYNC_BOOT_UTC_SEC * 1000, TIME_BROWSER) == ESP_OK);
        assert(!pending_time.waiting);
        uint64_t count = status.gemini_trigger.count, fall = gemini_deadline_us;
        raw_alarm_at(fall);
        assert(!status.gemini_trigger.high && !pending_time.waiting);
        assert(queue_used == (full ? TX_QUEUE_LENGTH : 1));
        assert(control_events == (full ? 2u : 1u));
        assert(!status.queue_drops && !status.dropped_count);
        run_idle_worker();
        assert(pending_time.waiting && !queue_used && !gemini_deadline_us);
        assert(core.deadline_us >= fall + SYNC_CALIBRATION_WAIT_US);
        assert(status.gemini_trigger.count == count && writes[1] == 1);
        assert(writes[0] == CONFIG_SYNC_SEEKER_TIME_PACKET);
        assert(!status.dropped_count && !status.queue_drops && !status.tx_errors);
    }
    /* A time beyond the supported calendar fails after the high pulse drains.
     * Resume with slot zero of the original next PPS; never catch up slots. */
    start(0); advance_and_drain(SYNC_BOOT_ALARM_US + 200500);
    uint64_t count = status.gemini_trigger.count;
    assert(sync_output_set_time(SYNC_MAX_UTC_MS, TIME_MANUAL) == ESP_OK);
    raw_alarm_at(gemini_deadline_us); run_idle_worker();
    assert(!pending_time.pending && status.time_error == ESP_ERR_INVALID_ARG && !core.generation);
    assert(!gemini_deadline_us && core.deadline_us == SYNC_BOOT_ALARM_US + SYNC_PERIOD_US);
    advance_and_drain(core.deadline_us - 1);
    assert(status.gemini_trigger.count == count);
    advance_and_drain(core.deadline_us);
    assert(status.gemini_trigger.count == count + 1 && !status.gemini_trigger.pulse_index);
    assert(status.gemini_trigger.pps_sequence == 2 && !status.gemini_trigger.generation);
    puts("Gemini: calibration during high/low slots, complete final pulse, idle/full-queue wake, silence, rephase and rejected-time recovery passed.");
}
static void test_gemini_faults(void)
{
    start(0); raw_alarm_at(SYNC_BOOT_ALARM_US);
    raw_alarm_at(gemini_deadline_us + SYNC_MAX_ISR_LATE_US);
    assert(status.running && !status.gemini_trigger.high);
    assert(status.max_alarm_late_us == SYNC_MAX_ISR_LATE_US);
    start(0); raw_alarm_at(SYNC_BOOT_ALARM_US);
    raw_alarm_at(gemini_deadline_us + SYNC_MAX_ISR_LATE_US + 1);
    assert_stopped(); assert(!status.gemini_trigger.high && !gemini_deadline_us);
    start(0); advance_and_drain(SYNC_BOOT_ALARM_US + 199999);
    uint64_t count = status.gemini_trigger.count;
    raw_alarm_at(gemini_deadline_us + SYNC_MAX_ISR_LATE_US + 1);
    assert_stopped(); assert(status.gemini_trigger.count == count);
    /* An overdue fall from the previous cycle must fault before a new PPS. */
    start(0); advance_and_drain(SYNC_BOOT_ALARM_US + 900000);
    raw_alarm_at(core.deadline_us);
    assert_stopped(); assert(core.sequence == 1 && status.gemini_trigger.count == 10);
    /* Fail the post-write edge measurement, both on a shared and solo rise. */
    for (unsigned solo = 0; solo < 2; ++solo) {
        start(0);
        if (solo) advance_and_drain(SYNC_BOOT_ALARM_US + 199999);
        fail_count_call = count_calls + 2;
        raw_alarm_at(armed_deadline);
        assert_stopped(); assert(!status.gemini_trigger.high && !gemini_deadline_us);
    }
    start(0); advance_and_drain(SYNC_BOOT_ALARM_US + 199999);
    fail_alarm = true; raw_alarm_at(armed_deadline);
    assert_stopped(); assert(!status.gemini_trigger.high && !gemini_deadline_us);
    puts("Gemini: lateness boundary, stale previous-cycle fall, edge read and rearm failures stop all outputs without catch-up passed.");
}
int main(void)
{
    test_tx_initialization();
    test_immediate_boot();
    test_normal_and_worker();
    if (CONFIG_SYNC_SEEKER_TIME_PACKET) {
        test_windows_and_fifo();
        test_independent_and_timeout(); test_queue_and_stale(); test_calibration_barrier();
    } else test_pps_only();
    test_led_and_configuration();
    test_idle_calibration_and_drain_guard(); test_faults();
    test_gemini_cycles(); test_gemini_calibration(); test_gemini_faults();
    puts("Output: immediate boot, TX dispatch, calibration barriers, LED and faults passed.");
}
