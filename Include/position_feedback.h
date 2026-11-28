#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include "count_window.h"

// Sensor adapters publish counts at ACQUISITION time, not bus completion time.
// All timestamps and source.now_us use the same wrap-safe microsecond clock.
enum { POSITION_SAMPLE_VALID=1u, POSITION_SAMPLE_DISCONTINUITY=2u,
       POSITION_SAMPLE_OVERRUN=4u,POSITION_SAMPLE_REPRIME=8u };
typedef struct {
    uint32_t count, captured_us, flags, sequence;
} PositionSample;

// Single producer (one ISR/DMA completion owner), bounded readers. Publishing
// does no floating-point math, allocation, peripheral access or waiting.
typedef struct {
    atomic_uint_least32_t sequence, count, captured_us, flags;
} PositionMailbox;
void position_mailbox_init(PositionMailbox *mailbox);
void position_mailbox_publish(PositionMailbox *mailbox, const PositionSample *sample);
bool position_mailbox_read(const PositionMailbox *mailbox, PositionSample *sample);

#define POSITION_EVENT_CAPACITY 16u
// Single ISR producer / foreground consumer. Full queues never overwrite an
// unread event; the adapter must latch an overrun and retain its normal guard.
typedef struct {
    PositionSample samples[POSITION_EVENT_CAPACITY];
    atomic_uint_least32_t head, tail;
} PositionEventQueue;
void position_event_queue_init(PositionEventQueue *queue);
bool position_event_queue_push(PositionEventQueue *queue, const PositionSample *sample);
bool position_event_queue_pop(PositionEventQueue *queue, PositionSample *sample);

typedef struct {
    void *context;
    // Bounded RAM/MMIO reads ONLY; initiate serial I/O in the adapter elsewhere.
    bool (*read_latest)(void *context, PositionSample *sample);
    uint32_t (*now_us)(void *context);
} PositionSource;

enum { FEEDBACK_POSITION_VALID=1u, FEEDBACK_VELOCITY_VALID=2u,
       FEEDBACK_STALE=4u, FEEDBACK_SOURCE_ERROR=8u,
       FEEDBACK_TIME_ERROR=16u, FEEDBACK_RANGE_ERROR=32u,
       FEEDBACK_FILTER_ERROR=64u, FEEDBACK_REVERSING=128u };
typedef struct {
    float position_rad, raw_velocity_rad_s, velocity_rad_s;
    float observed_velocity_rad_s; // Last interval diagnostic, may be invalid; never control from this.
    uint32_t captured_us, age_us, flags, raw_count;
} PositionEstimate;
typedef struct {
    void *context;
    void (*reset)(void *context);
    // Runs at estimator/sample rate, NEVER from the capture interrupt. Position
    // and timestamp are supplied so an observer can replace a velocity filter.
    bool (*step)(void *context, const PositionEstimate *raw, float dt, float *velocity);
} VelocityFilter;
typedef struct {
    uint32_t counts_per_turn, counter_modulus, maximum_age_us, window_samples;
    int direction;
    float maximum_speed_rad_s;
    VelocityFilter filter;
} PositionFeedbackConfig;
typedef struct {
    PositionFeedbackConfig config;
    PositionEstimate estimate;
    PositionSample previous;
    CountWindow counts, time_us;
    int64_t unwrapped;
    int last_direction;
    bool primed, velocity_ready;
} PositionFeedback;
bool position_feedback_init(PositionFeedback *feedback, const PositionFeedbackConfig *config);
void position_feedback_update(PositionFeedback *feedback, const PositionSample *sample, uint32_t now_us);
void position_feedback_poll(PositionFeedback *feedback, const PositionSource *source);

// Optional first-order filter, independent of Hall/quadrature/serial hardware.
typedef struct { float time_constant_s, value; bool primed; } VelocityLowpass;
void velocity_lowpass_reset(void *context);
bool velocity_lowpass_step(void *context, const PositionEstimate *raw, float dt, float *velocity);
