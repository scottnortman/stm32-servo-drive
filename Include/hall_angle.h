#pragma once
#include "position_feedback.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct { float theta;uint32_t tick;bool primed; } HallAngle;
bool hall_sector_angle(uint32_t state,float *theta);
// Fast period-based angle prediction, independent of the velocity-loop filter.
// Sector error is corrected through angular rate, never an edge angle step.
bool hall_angle_update(HallAngle *angle,const PositionEstimate *measurement,uint32_t tick,float *theta);
bool hall_angle_hold(HallAngle *angle,uint32_t hall_state,uint32_t tick,float *theta);
