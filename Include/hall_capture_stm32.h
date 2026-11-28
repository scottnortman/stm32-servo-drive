#pragma once
#include "position_feedback.h"
#include <stdbool.h>

// Existing qualified PB6/7/8 events own the producer; TIM4 supplies a 1 MHz
// clock only. Leaves PB1/EXTI1 and TIM2 encoder hardware untouched.
void hall_capture_stm32_init(void);
void hall_capture_stm32_rearm(void); // Disarmed foreground only; clears sticky errors.
void hall_capture_stm32_qualified(uint32_t state); // Existing 20 kHz qualifier, integer work only.
PositionSource hall_capture_stm32_source(void);
bool hall_capture_stm32_pop(PositionSample *sample); // Foreground, bounded RAM-only pop.
bool hall_capture_stm32_config_ok(void);
extern volatile uint32_t g_hall_capture_edges,g_hall_capture_errors;
extern volatile uint32_t g_hall_capture_irq_max_cycles;
extern volatile uint32_t g_hall_clock_irq_max_cycles;
