#pragma once
#include "position_feedback.h"
#include "tracking_observer.h"

// Mechanical radians within one six-state electrical cycle. Entry maps are
// direction-specific; nominal values are usable for shadow comparison only,
// and do not claim that the actual motor has been calibrated.
typedef struct { float forward[6], reverse[6], cycle_rad;bool calibrated; } HallGeometry;
typedef struct {
    TrackingObserver observer;
    HallGeometry geometry;
    int64_t unwrapped_count;
    uint32_t previous_count;
    bool initialized;
} HallTracking;
void hall_geometry_nominal(HallGeometry *geometry, uint32_t counts_per_turn);
bool hall_geometry_valid(const HallGeometry *geometry);
bool hall_tracking_init(HallTracking *tracking, const HallGeometry *geometry,
                        const TrackingObserverConfig *config, uint32_t count, uint32_t now_us);
bool hall_tracking_event(HallTracking *tracking, const PositionSample *event);
