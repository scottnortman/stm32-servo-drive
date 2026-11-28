#pragma once
#include "position_feedback.h"
#include "current_tuning.h"
#include "hall_angle.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct { float target_rpm,kp,ki,current_limit; } VelocityBenchConfig;
typedef struct {
    VelocityBenchConfig config;
    float theta,id,iq,command_rpm;
    float startup_offset,blend_id,frame_delta,fault_speed;
    uint32_t started_ms,started_tick,published_tick,mode,fault,handoff_ms,fault_flags;
    uint32_t last_transition_count,last_edge_ms,stall_started_ms;
    bool active,closed,done,cruise,frame_changed,stall_active;
    CurrentTuning startup_trajectory;
    HallAngle angle;
} VelocityBench;
bool velocity_bench_config_valid(const VelocityBenchConfig *config);
// Live edits preserve effort on gain changes; same-direction speed edits are
// real input steps. Returns0 accepted,1 bounds,2 reversal,3 startup defer,4 inactive.
uint32_t velocity_bench_live_update(VelocityBench *bench,const PositionEstimate *measurement,
                                    float target_rpm,float kp,float ki);
bool velocity_bench_start(VelocityBench *bench,const VelocityBenchConfig *config,
                         uint32_t mode,uint32_t hall_state,uint32_t now_ms,uint32_t tick);
void velocity_bench_step(VelocityBench *bench,const PositionEstimate *measurement,
                        uint32_t hall_state,uint32_t hall_errors,uint32_t transitions,
                        float torque_current,uint32_t now_ms,uint32_t tick);
