#include "repo_encoder_feedback.h"
#include "encoder.h"
#include "hall_capture_stm32.h"
#include "stm32f4xx.h"

volatile int32_t g_encoder_count, g_encoder_index_position, g_encoder_index_delta;
volatile uint32_t g_encoder_index_events, g_encoder_index_overruns;
volatile uint32_t g_encoder_samples, g_encoder_sample_us, g_encoder_max_gap_us;
volatile uint32_t g_encoder_acquisition_max_cycles;

static uint32_t last_ms;
static uint32_t previous_index;
static bool have_index;

void repo_encoder_feedback_init(void)
{
    encoder_counter_init(true);
    last_ms = UINT32_MAX;
}

void repo_encoder_feedback_poll(uint32_t now_ms)
{
    if (now_ms == last_ms) return;
    last_ms = now_ms;
    const uint32_t began = DWT->CYCCNT;
    const PositionSource hall_clock = hall_capture_stm32_source();
    g_encoder_count = encoder_get_position();
    const uint32_t captured_us = hall_clock.now_us(hall_clock.context);
    const uint32_t gap_us = captured_us - g_encoder_sample_us;
    if (g_encoder_samples && gap_us > g_encoder_max_gap_us)
        g_encoder_max_gap_us = gap_us;
    g_encoder_sample_us = captured_us;
    ++g_encoder_samples;

    uint32_t index;
    bool overrun;
    if (encoder_take_index(&index, &overrun)) {
        g_encoder_index_position = (int32_t)index;
        g_encoder_index_delta = have_index && !overrun ? (int32_t)(index - previous_index) : 0;
        previous_index = index;
        have_index = true;
        ++g_encoder_index_events;
    }
    if (overrun) ++g_encoder_index_overruns;

    const uint32_t cycles = DWT->CYCCNT - began;
    if (cycles > g_encoder_acquisition_max_cycles)
        g_encoder_acquisition_max_cycles = cycles;
}
