#pragma once
#include "position_feedback.h"

// Portable six-state decoder. UVW bits match hall_inputs_read(). The sequence
// is measured from the GEMS forward D-axis capture, not assumed phase labels.
// One writer owns all state; initialize/reset only while capture is disabled.
typedef struct {
    PositionMailbox mailbox;
    PositionEventQueue events;
    uint32_t count, state, transitions, errors;
    bool initialized;
    int direction;
} HallFeedback;
void hall_feedback_init(HallFeedback *hall, uint32_t state, uint32_t now_us);
void hall_feedback_capture(HallFeedback *hall, uint32_t state, uint32_t captured_us, bool overrun);
bool hall_feedback_read(void *context, PositionSample *sample);
bool hall_feedback_pop(void *context, PositionSample *sample);

// Extend a 16-bit timer capture across a pending overflow. Requires servicing
// overflow at least every 65.536 ms, and capture latency below half that period.
uint32_t hall_capture_extend(uint32_t epoch_us, uint16_t captured, bool overflow_pending);
