#pragma once
#include <stdbool.h>
#include <stdint.h>

// Sensor-independent mechanical SI observations. A switching sensor supplies
// an interval between events and a calibrated boundary only at a real event.
typedef struct {
    float lower_rad, upper_rad, boundary_rad;
    uint32_t captured_us, sequence;
} TrackingObservation;
typedef struct {
    float bandwidth_hz, maximum_speed_rad_s, maximum_acceleration_rad_s2;
    float coast_time_s;
    uint32_t maximum_age_us, maximum_event_lag_us;
} TrackingObserverConfig;
enum { TRACKING_POSITION_VALID=1u, TRACKING_VELOCITY_VALID=2u,
       TRACKING_AGING=4u, TRACKING_ERROR=8u, TRACKING_REVERSING=16u };
typedef struct {
    TrackingObserverConfig config;
    float position_rad, velocity_rad_s, target_velocity_rad_s, innovation_rad;
    float lower_rad, upper_rad, boundary_rad, confidence, event_confidence;
    uint32_t now_us, event_us, sequence, period_us, corrections, reversals, flags;
    int direction;
    bool initialized, have_event, have_interval;
} TrackingObserver;
bool tracking_observer_init(TrackingObserver *observer, const TrackingObserverConfig *config,
                            float lower_rad, float upper_rad, uint32_t now_us);
bool tracking_observer_predict(TrackingObserver *observer, uint32_t now_us);
bool tracking_observer_correct(TrackingObserver *observer, const TrackingObservation *observation);
