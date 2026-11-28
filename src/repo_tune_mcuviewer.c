// MCUViewer is an observer and command mailbox; the repository PI remains the controller.
#include "repo_tune_link.h"
#include "repo_tune_mcuviewer.h"
#include "tune_gain_store.h"
#include "config.h"
#include "stm32f4xx.h"
#include "recorder.h"
#ifdef REPO_ENCODER_24V
#include "repo_encoder_feedback.h"
#endif
#include <math.h>
#ifdef REPO_MOTION_24V
#include "hall_inputs.h"
#include "hall_qualifier.h"
#endif
#ifdef REPO_FEEDBACK_24V
#include "hall_capture_stm32.h"
#include "position_feedback.h"
#endif
#ifdef REPO_VELOCITY_24V
#include "velocity_bench.h"
#include "repo_velocity_limits.h"
#include "hall_tracking.h"
#include "bench_console.h"
extern volatile uint32_t g_repo_timer_events;
static VelocityBench velocity;
static volatile float rotor_theta,rotor_id,rotor_iq;
static volatile uint32_t rotor_tick;
volatile float g_velocity_target_rpm=30,g_velocity_kp=0,g_velocity_ki=0;
volatile float g_motion_rpm=60,g_motion_turns=10,g_motion_ramp_s=2,g_motion_dwell_s=.5f;
static TuneMotionProfile motion_request(void)
{return (TuneMotionProfile){g_motion_rpm,g_motion_turns,g_motion_ramp_s,g_motion_dwell_s};}
volatile float g_velocity_step_rpm=20;
volatile float g_velocity_step_seconds=3;
volatile uint32_t g_velocity_step_enable=1,g_velocity_live_status=4;
volatile float g_velocity_applied_kp,g_velocity_applied_ki,g_velocity_applied_target_rpm;
volatile uint32_t g_velocity_fault,g_velocity_closed;
volatile float g_velocity_fault_rpm;
volatile uint32_t g_velocity_fault_flags;
static VelocityBenchConfig velocity_request(void)
{return (VelocityBenchConfig){g_velocity_target_rpm,g_velocity_kp,g_velocity_ki,
    (g_tune_mode==TUNE_HALL_VELOCITY || g_tune_mode==TUNE_VELOCITY_WAVEFORM)?g_tune_amplitude:2.5f};}
#endif

#ifdef REPO_VELOCITY_24V
volatile float g_tune_mode=TUNE_VELOCITY_WAVEFORM,g_tune_axis=1,g_tune_amplitude=2.5f;
#else
volatile float g_tune_mode=TUNE_CURRENT_STEP,g_tune_axis,g_tune_amplitude=0.5f;
#endif
volatile float g_tune_kp=0.2f,g_tune_ki=50,g_tune_f_start=5,g_tune_f_end=200;
#ifdef REPO_VELOCITY_24V
volatile float g_tune_duration=0,g_tune_voltage_limit=1.9f;
#else
volatile float g_tune_duration=1,g_tune_voltage_limit=0.75f;
#endif
// RAM interface version also keeps editable scalars away from the SRAM boundary
// that MCUViewer 1.4 currently excludes during automatic address resolution.
#ifdef REPO_ENCODER_24V
#define TUNE_INTERFACE_VERSION 0x00010019u
#elif defined(REPO_VELOCITY_24V)
#define TUNE_INTERFACE_VERSION 0x00010018u
#elif defined(REPO_FEEDBACK_24V)
#define TUNE_INTERFACE_VERSION 0x00010010u
#elif defined(REPO_MOTION_24V)
#define TUNE_INTERFACE_VERSION 0x0001000Eu
#elif defined(REPO_TUNING_24V)
#define TUNE_INTERFACE_VERSION 0x00010005u
#else
#define TUNE_INTERFACE_VERSION 0x00010004u
#endif
volatile uint32_t g_tune_interface_version=TUNE_INTERFACE_VERSION;
volatile uint32_t g_tune_apply_seq,g_tune_start_seq,g_tune_stop_seq;
volatile uint32_t g_tune_nv_save_seq,g_tune_nv_status;
volatile float g_tune_command_mech_rev;
volatile uint32_t g_tune_half_moves;
volatile float g_tune_reference,g_tune_measured,g_tune_cross_current,g_tune_voltage;
volatile uint32_t g_tune_saturated,g_tune_state,g_tune_reason,g_tune_result;
volatile uint32_t g_tune_recorder_max_cycles,g_tune_recorder_fault;
static CurrentTuning tune;
static uint32_t applied,started,stopped,saved;
static bool start_requested,stop_requested,config_ok;
static bool loaded_nv;
static float loaded_kp,loaded_ki;

#ifdef REPO_FEEDBACK_24V
volatile float g_feedback_command_rpm,g_feedback_raw_rpm,g_feedback_rpm;
volatile float g_feedback_position_rad;
volatile uint32_t g_feedback_flags,g_feedback_age_us,g_feedback_service_max_cycles;
static PositionFeedback feedback;
static VelocityLowpass feedback_filter={.time_constant_s=0.05f};
static uint32_t feedback_ms;
#ifdef REPO_VELOCITY_24V
static HallTracking hall_tracking;
volatile float g_feedback_observer_rpm,g_feedback_observer_position_rad,g_feedback_observer_confidence;
volatile float g_feedback_observer_innovation_rad;
volatile uint32_t g_feedback_observer_flags,g_feedback_observer_events,g_feedback_observer_age_us;
#endif
static void feedback_reset(void)
{
    const PositionFeedbackConfig config={.counts_per_turn=24,.maximum_age_us=250000,
        .window_samples=1,.direction=1,
#ifdef REPO_VELOCITY_24V
        .maximum_speed_rad_s=REPO_VELOCITY_SPEED_LIMIT_RAD_S,
#else
        .maximum_speed_rad_s=20.0f,
#endif
        .filter={&feedback_filter,velocity_lowpass_reset,velocity_lowpass_step}};
    (void)position_feedback_init(&feedback,&config);
    g_feedback_command_rpm=g_feedback_raw_rpm=g_feedback_rpm=0;
    g_feedback_flags=0;g_feedback_age_us=0;
#ifdef REPO_VELOCITY_24V
    const PositionSource source=hall_capture_stm32_source();PositionSample initial={0};
    (void)source.read_latest(source.context,&initial);
    HallGeometry geometry;hall_geometry_nominal(&geometry,24);
    const TrackingObserverConfig observer_config={.bandwidth_hz=4,
        .maximum_speed_rad_s=REPO_VELOCITY_SPEED_LIMIT_RAD_S,
        .maximum_acceleration_rad_s2=150,.coast_time_s=.15f,
        .maximum_age_us=500000,.maximum_event_lag_us=10000};
    if(!hall_tracking_init(&hall_tracking,&geometry,&observer_config,initial.count,source.now_us(source.context)))
        hall_tracking.observer.flags=TRACKING_ERROR;
    g_feedback_observer_rpm=g_feedback_observer_confidence=g_feedback_observer_innovation_rad=0;
    g_feedback_observer_flags=g_feedback_observer_events=g_feedback_observer_age_us=0;
#endif
}
static void feedback_service(uint32_t now)
{
    const uint32_t elapsed=now-feedback_ms;
    if(!elapsed) return;
    feedback_ms=now;
    const uint32_t began=DWT->CYCCNT;
    const PositionSource source=hall_capture_stm32_source();
    // Drain at most the fixed queue capacity: foreground work stays bounded.
    // Measurement-only profiles drain too, preserving the normal overrun guard.
    PositionSample event;
    for(unsigned n=0;n<POSITION_EVENT_CAPACITY && hall_capture_stm32_pop(&event);++n) {
#ifdef REPO_VELOCITY_24V
        (void)hall_tracking_event(&hall_tracking,&event);
#endif
    }
    position_feedback_poll(&feedback,&source);
#ifdef REPO_VELOCITY_24V
    if(g_hall_capture_errors) {
        hall_tracking.observer.flags=TRACKING_ERROR;
        hall_tracking.observer.confidence=0;
    }
    (void)tracking_observer_predict(&hall_tracking.observer,source.now_us(source.context));
    const TrackingObserver *observer=&hall_tracking.observer;
    g_feedback_observer_rpm=observer->velocity_rad_s*(60.0f/FOC_TWO_PI);
    g_feedback_observer_position_rad=observer->position_rad;
    g_feedback_observer_confidence=observer->confidence;
    g_feedback_observer_innovation_rad=observer->innovation_rad;
    g_feedback_observer_flags=observer->flags|(hall_tracking.geometry.calibrated?0u:256u);
    g_feedback_observer_events=observer->corrections;
    g_feedback_observer_age_us=observer->now_us-observer->event_us;
#endif
    g_feedback_raw_rpm=feedback.estimate.raw_velocity_rad_s*(60.0f/FOC_TWO_PI);
    g_feedback_rpm=feedback.estimate.velocity_rad_s*(60.0f/FOC_TWO_PI);
    g_feedback_position_rad=feedback.estimate.position_rad;
    g_feedback_flags=feedback.estimate.flags;g_feedback_age_us=feedback.estimate.age_us;
    g_feedback_command_rpm=current_tuning_command_speed(&tune)*(60.0f/FOC_TWO_PI);
#ifdef REPO_VELOCITY_24V
    if(tune.active && tune_rotor_mode(tune.config.mode)) {
        if(tune.config.mode==TUNE_HALL_VELOCITY || tune.config.mode==TUNE_VELOCITY_WAVEFORM) {
            float target=g_velocity_target_rpm;
            const uint32_t step=g_velocity_step_enable;
            const float other=g_velocity_step_rpm;
            const bool waveform=tune.config.mode==TUNE_VELOCITY_WAVEFORM;
            const float dwell=g_velocity_step_seconds;
            const bool step_ok=step<=1u && (!step || (waveform ?
                (isfinite(dwell) && dwell>=.25f && dwell<=10 && isfinite(target) && fabsf(target)<=30) :
                (isfinite(other) && fabsf(other)>=15 && fabsf(other)<=30 && other*target>0)));
            if(step_ok) {
                if(step && waveform) {
                    const uint32_t phase=((now-velocity.started_ms)/(uint32_t)(dwell*1000))%3u;
                    target=phase==0u?-fabsf(target):phase==1u?0:fabsf(target);
                } else if(step && velocity.closed && (uint32_t)(now-velocity.handoff_ms)>=1500u &&
                   (((now-velocity.handoff_ms-1500u)/3000u)&1u)) target=other;
                g_velocity_live_status=velocity_bench_live_update(&velocity,&feedback.estimate,target,g_velocity_kp,g_velocity_ki);
            } else g_velocity_live_status=1;
            g_velocity_applied_kp=velocity.config.kp;g_velocity_applied_ki=velocity.config.ki;
            g_velocity_applied_target_rpm=velocity.config.target_rpm;
        }
        velocity_bench_step(&velocity,&feedback.estimate,g_tune_hall_state,g_hall_capture_errors,
            g_hall_capture_edges,copysignf(tune.config.amplitude,velocity.config.target_rpm),now,g_repo_timer_events);
        const float cosine=velocity.frame_changed?cosf(velocity.frame_delta):1;
        const float sine=velocity.frame_changed?sinf(velocity.frame_delta):0;
        // Publish only the finished command, with no estimation inside the mask.
        const uint32_t mask=__get_PRIMASK();__disable_irq();
        if(tune.active) {
            if(velocity.frame_changed) {
                const float d=tune.d.integrator,q=tune.q.integrator;
                tune.d.integrator=d*cosine-q*sine;tune.q.integrator=d*sine+q*cosine;
                if(tune.d.integrator>tune.d.out_max) tune.d.integrator=tune.d.out_max;
                if(tune.d.integrator<tune.d.out_min) tune.d.integrator=tune.d.out_min;
                if(tune.q.integrator>tune.q.out_max) tune.q.integrator=tune.q.out_max;
                if(tune.q.integrator<tune.q.out_min) tune.q.integrator=tune.q.out_min;
            }
            rotor_theta=velocity.theta;rotor_id=velocity.id;rotor_iq=velocity.iq;rotor_tick=velocity.published_tick;
            g_velocity_fault=velocity.fault;g_velocity_closed=velocity.closed;
            g_velocity_fault_rpm=velocity.fault_speed*(60.0f/FOC_TWO_PI);g_velocity_fault_flags=velocity.fault_flags;
            if(velocity.done) tune.completed=true;
        }
        __set_PRIMASK(mask);
        g_feedback_command_rpm=velocity.command_rpm;
    }
#endif
    const uint32_t cycles=DWT->CYCCNT-began;
    if(cycles>g_feedback_service_max_cycles) g_feedback_service_max_cycles=cycles;
}
#endif

#ifdef REPO_MOTION_24V
volatile uint32_t g_tune_hall_raw,g_tune_hall_state,g_tune_hall_changes;
volatile uint32_t g_tune_hall_seen,g_tune_hall_invalid,g_tune_hall_multibit;
volatile uint32_t g_tune_hall_period_ticks;
static uint32_t hall_ticks,hall_edge;
static HallQualifier hall_qualifier;

// Observation in the legacy/measurement profiles; the separate velocity
// profile consumes these qualified events for rotor angle and speed.
// Three consecutive 20 kHz samples qualify a state (100..150 us delay).
void repo_tune_hall_tick(void)
{
    ++hall_ticks;
    const uint32_t raw=hall_inputs_read();
    g_tune_hall_raw=raw;
    const bool was_ready=hall_qualifier.ready;
    if(!hall_qualifier_step(&hall_qualifier,raw)) return;
    if(was_ready) {
        const uint32_t changed=raw^g_tune_hall_state;
        if((changed & (changed-1u))!=0u) ++g_tune_hall_multibit;
        g_tune_hall_period_ticks=g_tune_hall_changes ? hall_ticks-hall_edge : 0u;
        ++g_tune_hall_changes;
    }
    hall_edge=hall_ticks;
    g_tune_hall_state=raw;
    g_tune_hall_seen|=1u<<raw;
    // Diagnostic only; 000/111 are invalid under the 120-electrical-degree assumption.
    if(raw==0u || raw==7u) ++g_tune_hall_invalid;
#ifdef REPO_FEEDBACK_24V
    hall_capture_stm32_qualified(raw);
#endif
}
#endif

static CurrentTuneConfig requested(void)
{
    return (CurrentTuneConfig){g_tune_mode,g_tune_axis,g_tune_amplitude,
        g_tune_kp,g_tune_ki,g_tune_f_start,g_tune_f_end,g_tune_duration,g_tune_voltage_limit};
}
void repo_tune_init(void)
{
    float kp,ki;
    g_tune_nv_status=tune_gain_load(tune_gain_stm32_flash(),&kp,&ki);
    loaded_nv=g_tune_nv_status==TUNE_GAIN_LOADED;
    if(loaded_nv) { g_tune_kp=loaded_kp=kp; g_tune_ki=loaded_ki=ki; }
    const CurrentTuneConfig p=requested();
    current_tuning_init(&tune,&p);
    config_ok=current_tuning_valid(&p) && g_tune_interface_version==TUNE_INTERFACE_VERSION;
#ifdef REPO_VELOCITY_24V
    velocity.config=velocity_request();config_ok=config_ok && velocity_bench_config_valid(&velocity.config);
#endif
#ifdef REPO_FEEDBACK_24V
    feedback_reset();
#endif
}
static bool same_experiment(const CurrentTuneConfig *a,const CurrentTuneConfig *b)
{
    return a->mode==b->mode && a->axis==b->axis && a->amplitude==b->amplitude &&
        a->f_start==b->f_start && a->f_end==b->f_end &&
        a->duration==b->duration && a->voltage_limit==b->voltage_limit;
}
#ifdef REPO_VELOCITY_24V
static bool console_reply;
static void console_command(const BenchConsoleCommand *c,void *context)
{
    const bool armed=*(const bool *)context;
    if(c->op==CONSOLE_HELP) {
        bench_console_text("DTEST rpm turns ramp_s dwell_s (disarmed); START (USER armed); STOP/Ctrl-C; STATUS\r\n");
        return;
    }
    if(c->op==CONSOLE_STATUS) {
        bench_console_text("state=");bench_console_uint((armed?1u:0u)|(tune.active?2u:0u));
        bench_console_text(" reason=");bench_console_uint(g_tune_reason);
        bench_console_text(" result=");bench_console_uint(g_tune_result);
        bench_console_text(" mode=");bench_console_uint((uint32_t)tune.config.mode);
        bench_console_text(" duration_ms=");bench_console_uint((uint32_t)(tune.config.duration*1000+.5f));
        if(tune.config.mode==TUNE_D_SPEED_HOLD) {
            bench_console_text(" rpm_milli=");bench_console_uint((uint32_t)(tune.motion.rpm*1000+.5f));
            bench_console_text(" turns_milli=");bench_console_uint((uint32_t)(tune.motion.turns*1000+.5f));
            bench_console_text(" ramp_ms=");bench_console_uint((uint32_t)(tune.motion.ramp_s*1000+.5f));
            bench_console_text(" dwell_ms=");bench_console_uint((uint32_t)(tune.motion.dwell_s*1000+.5f));
        }
        bench_console_text(" rx_errors=");bench_console_uint(g_console_rx_errors);
        bench_console_text(" tx_drops=");bench_console_uint(g_console_tx_drops);
        bench_console_text("\r\n");return;
    }
    if(c->op==CONSOLE_STOP) {++g_tune_stop_seq;g_tune_result=0;console_reply=true;return;}
    if(c->op==CONSOLE_START) {++g_tune_start_seq;console_reply=true;return;}
    if(armed || tune.active || start_requested) {
        bench_console_text("ERR disarm before DTEST\r\n");return;
    }
    const TuneMotionProfile m={c->args[0],c->args[1],c->args[2],c->args[3]};
    if(!tune_motion_profile_valid(&m)) {
        bench_console_text("ERR range: rpm1..120 turns0.25..20 ramp0.5..10 dwell0..5 total<=60s\r\n");return;
    }
    g_motion_rpm=m.rpm;g_motion_turns=m.turns;g_motion_ramp_s=m.ramp_s;g_motion_dwell_s=m.dwell_s;
    g_tune_mode=TUNE_D_SPEED_HOLD;g_tune_axis=0;g_tune_amplitude=2.5f;
    g_tune_kp=loaded_kp;g_tune_ki=loaded_ki;
    g_tune_duration=tune_motion_profile_duration(&m);g_tune_voltage_limit=1.9f;
    ++g_tune_apply_seq;console_reply=true;
}
static bool same_motion(const TuneMotionProfile *a,const TuneMotionProfile *b)
{return a->rpm==b->rpm && a->turns==b->turns && a->ramp_s==b->ramp_s && a->dwell_s==b->dwell_s;}
#endif
void repo_tune_poll(uint32_t now,bool armed,uint32_t reason,uint32_t irq_cycles)
{
    (void)now;(void)irq_cycles;
#ifdef REPO_ENCODER_24V
    repo_encoder_feedback_poll(now);
#endif
#ifdef REPO_FEEDBACK_24V
    feedback_service(now); // Foreground only; IRQs remain enabled for all estimation/filtering.
#endif
#ifdef REPO_VELOCITY_24V
    g_tune_reason=reason;
    bench_console_poll(console_command,&armed);
#endif
    // Stop has priority over simultaneous apply/start. Sequences are consumed,
    // including rejected commands: a stale write cannot start after re-arming.
    if(g_tune_stop_seq!=stopped) {
        stopped=g_tune_stop_seq;started=g_tune_start_seq;
        stop_requested=true;start_requested=false;
    }
    if(g_tune_apply_seq!=applied) {
        const uint32_t seq=g_tune_apply_seq;
        __DMB();const CurrentTuneConfig p=requested();__DMB();
        applied=seq;
        if(seq!=g_tune_apply_seq || !current_tuning_valid(&p)
#ifdef REPO_VELOCITY_24V
           || !velocity_bench_config_valid(&(VelocityBenchConfig){g_velocity_target_rpm,g_velocity_kp,g_velocity_ki,2.5f})
           || (p.mode==TUNE_D_SPEED_HOLD && (!tune_motion_profile_valid(&(TuneMotionProfile){g_motion_rpm,g_motion_turns,g_motion_ramp_s,g_motion_dwell_s}) ||
               p.duration!=tune_motion_profile_duration(&(TuneMotionProfile){g_motion_rpm,g_motion_turns,g_motion_ramp_s,g_motion_dwell_s})))
#endif
        ) {
            config_ok=false;g_tune_result=1;
        } else {
            const uint32_t mask=__get_PRIMASK();__disable_irq();
            if(armed && (tune_d_motion_mode(p.mode) || tune_d_motion_mode(tune.config.mode) ||
                         tune_rotor_mode(p.mode) || tune_rotor_mode(tune.config.mode))) {
                config_ok=false;g_tune_result=2;
            } else if(tune.active && !same_experiment(&p,&tune.config)) g_tune_result=2;
            else {
                if(tune.active) {
                    tune.config=p;tune.d.kp=tune.q.kp=p.kp;tune.d.ki=tune.q.ki=p.ki;
                } else current_tuning_init(&tune,&p);
                config_ok=true;g_tune_result=0;
#ifdef REPO_VELOCITY_24V
                velocity.config=velocity_request();
                if(p.mode==TUNE_D_SPEED_HOLD)tune.motion=motion_request();
#endif
            }
            __set_PRIMASK(mask);
#ifdef REPO_FEEDBACK_24V
            if(!armed && config_ok && !g_tune_result) {
                hall_capture_stm32_rearm();feedback_reset();
            }
#endif
        }
    }
    if(g_tune_nv_save_seq!=saved) {
        saved=g_tune_nv_save_seq;
        const bool safe=
#ifdef REPO_FEEDBACK_24V
            false && // Measurement image consumes saved gains; never stalls capture with flash writes.
#endif
            !armed && !tune.active && !start_requested &&
            (reason==0u || reason==1u || reason==9u) &&
            (GPIOB->ODR & 1u)==0u &&
            (GPIOC->ODR & ((1u<<6)|(1u<<7)|(1u<<9)))==0u &&
            (TIM1->BDTR & TIM_BDTR_MOE)==0u &&
            config_ok && g_tune_kp==tune.config.kp && g_tune_ki==tune.config.ki;
        g_tune_nv_status=safe ? tune_gain_save(tune_gain_stm32_flash(),
            tune.config.kp,tune.config.ki) : TUNE_GAIN_REJECTED;
    }
    if(g_tune_start_seq!=started) {
        started=g_tune_start_seq;
        const CurrentTuneConfig r=requested();
        const bool motion_ok=(!tune_d_motion_mode(tune.config.mode) && !tune_rotor_mode(tune.config.mode)) ||
            (loaded_nv && loaded_kp==TUNE_MOTION_KP && loaded_ki==TUNE_MOTION_KI &&
             tune.config.kp==loaded_kp && tune.config.ki==loaded_ki &&
             same_experiment(&r,&tune.config) &&
             r.kp==tune.config.kp && r.ki==tune.config.ki);
#ifdef REPO_VELOCITY_24V
        const VelocityBenchConfig live_request=velocity_request();
        const TuneMotionProfile live_motion=motion_request();
        const bool velocity_ok=(!tune_rotor_mode(tune.config.mode) || velocity_bench_config_valid(&live_request)) &&
            (tune.config.mode!=TUNE_D_SPEED_HOLD || same_motion(&live_motion,&tune.motion));
#else
        const bool velocity_ok=true;
#endif
        if(!armed || reason || stop_requested || !config_ok ||
           g_tune_recorder_fault || !motion_ok || !velocity_ok) g_tune_result=3;
        else if(tune.active) g_tune_result=2;
        else {start_requested=true;g_tune_result=0;}
    }
    if(tune.completed) stop_requested=true;
    g_tune_reason=reason;
    g_tune_state=(armed?1u:0u)|(tune.active?2u:0u);
#ifdef REPO_VELOCITY_24V
    if(console_reply) {
        console_reply=false;
        bench_console_text(g_tune_result?"ERR result=":"OK result=");bench_console_uint(g_tune_result);
        bench_console_text(" duration_ms=");bench_console_uint((uint32_t)(tune.config.duration*1000+.5f));
        bench_console_text("\r\n");
    }
#endif
}
bool repo_tune_take_start(void)
{
    if(!start_requested) return false;
    start_requested=false;
#ifdef REPO_VELOCITY_24V
    if(tune_rotor_mode(tune.config.mode)) {
        // A fresh sensor epoch at zero drive avoids inheriting an overnight
        // stale timestamp. Never clear an actual latched Hall fault implicitly.
        if(g_hall_capture_errors || (GPIOC->ODR&((1u<<6)|(1u<<7)|(1u<<9))) ||
           (TIM1->BDTR&TIM_BDTR_MOE)) {g_tune_result=3;return false;}
        hall_capture_stm32_rearm();feedback_reset();
        velocity.config=velocity_request();
        if(g_hall_capture_errors || !velocity_bench_start(&velocity,&velocity.config,(uint32_t)tune.config.mode,
            g_tune_hall_state,feedback_ms,g_repo_timer_events)) {g_tune_result=3;return false;}
        rotor_theta=velocity.theta;rotor_id=rotor_iq=0;rotor_tick=g_repo_timer_events;
        g_velocity_fault=g_velocity_closed=0;
        g_velocity_live_status=0;
    }
#endif
    const uint32_t mask=__get_PRIMASK();__disable_irq();
    current_tuning_start(&tune);__set_PRIMASK(mask);
    return true;
}
bool repo_tune_take_stop(void)
{const bool value=stop_requested;stop_requested=false;return value;}
bool repo_tune_link_alive(uint32_t now)
{
    (void)now;
    // SWD has no application heartbeat. The 6 A continuous motion profile relies
    // on physical USER and fault/current/ADC/timing guards until stopped.
    return g_tune_recorder_fault==0;
}
void repo_tune_disarm(void)
{
#ifdef REPO_VELOCITY_24V
    velocity.active=false;rotor_id=rotor_iq=0;g_velocity_live_status=4;
#endif
    current_tuning_stop(&tune);tune.completed=false;start_requested=false;g_tune_state=0;
    g_tune_reference=g_tune_voltage=0;g_tune_saturated=0;
}
bool repo_tune_d_reciprocal_selected(void)
{ return tune_d_motion_mode(tune.config.mode) || tune_rotor_mode(tune.config.mode); }
float repo_tune_motion_amplitude(void)
{ return tune_rotor_mode(tune.config.mode) ? 2.5f : tune.config.amplitude; }
float repo_tune_field_angle(void)
{
#ifdef REPO_VELOCITY_24V
    if(tune_rotor_mode(tune.config.mode)) return rotor_theta;
#endif
    return current_tuning_field_angle(&tune);
}
#ifdef REPO_VELOCITY_24V
bool repo_tune_feedback_ok(uint32_t tick)
{
    return !tune.active || !tune_rotor_mode(tune.config.mode) ||
        (!g_velocity_fault && (uint32_t)(tick-rotor_tick)<=60u &&
         g_tune_hall_state>0u && g_tune_hall_state<7u && !g_hall_capture_errors);
}
#endif
bool repo_tune_control_tick(uint32_t tick,float id,float iq,const float logical[3],float *vd,float *vq)
{
    (void)tick;(void)logical;
#ifdef REPO_VELOCITY_24V
    if(tune_rotor_mode(tune.config.mode)) {tune.rotor_theta=rotor_theta;tune.rotor_id=rotor_id;tune.rotor_iq=rotor_iq;}
#endif
    current_tuning_step(&tune,id,iq);*vd=tune.vd;*vq=tune.vq;
    const bool d=tune.config.axis==0;
    const bool voltage=tune.config.mode==TUNE_VOLTAGE_STEP || tune.config.mode==TUNE_VOLTAGE_CHIRP;
    g_tune_reference=voltage ? (d?*vd:*vq) : (d?tune.id_ref:tune.iq_ref);
    g_tune_measured=d?id:iq;g_tune_cross_current=d?iq:id;
    g_tune_voltage=d?*vd:*vq;g_tune_saturated=tune.saturated;
    g_tune_command_mech_rev=tune.mechanical_position/FOC_TWO_PI;
    g_tune_half_moves=tune.half_moves;
    return tune.active;
}

static bool signal_address(uint32_t address)
{
    return address==(uint32_t)&g_tune_reference || address==(uint32_t)&g_tune_measured ||
        address==(uint32_t)&g_tune_cross_current || address==(uint32_t)&g_tune_voltage ||
        address==(uint32_t)&g_tune_saturated;
}
void repo_tune_recorder_tick(void)
{
    extern ____Recorder ____recorder;
    if(g_tune_recorder_fault) return;
    // Vendor requires recorderStep not to be preempted. Restrict all reads to
    // these five RAM scalars and all copies to <=20 bytes before masking IRQs.
    // Internal DRV protections remain active; software nFAULT EXTI can be
    // deferred by this measured section. Do not change the IRQ priorities.
    const uint32_t mask=__get_PRIMASK();__disable_irq();
    const uint32_t cycle=DWT->CYCCNT;
    if(____recorder.state==____STATE_RUNNING) {
        const uint32_t count=____recorder.variableCount;
        bool ok=count>0 && count<=5 && ____recorder.samplesPackSize==count*4u &&
            ____recorder.maxActualBufferSize<=____RECORDER_BUFFERSIZE &&
            ____recorder.maxActualBufferSize>=count*4u &&
            ____recorder.recorderbuf.head<=____recorder.maxActualBufferSize-count*4u;
        for(uint32_t i=0;ok && i<count;++i)
            ok=____recorder.sampleList[i].size==4 && signal_address(____recorder.sampleList[i].address);
        if(____recorder.trigger.state!=____STATE_SETUP)
            ok=ok && signal_address(____recorder.trigger.sourceAddress) &&
                (____recorder.trigger.type==____F32 || ____recorder.trigger.type==____U32) &&
                ____recorder.trigger.preTriggerSamples<____recorder.maxActualBufferSize/(count?count*4u:4u);
        if(!ok) {____recorder.state=____STATE_INIT;g_tune_recorder_fault=1;}
        else recorderStep();
    } else recorderStep();
    const uint32_t cycles=DWT->CYCCNT-cycle;
    __set_PRIMASK(mask);
    if(cycles>g_tune_recorder_max_cycles) g_tune_recorder_max_cycles=cycles;
    // 8us at 100MHz. A timing/configuration fault disarms through the normal
    // foreground/SysTick guard and inhibits further captures until reset.
    if(cycles>800u) g_tune_recorder_fault=2;
}

bool repo_tune_recorder_self_test(void)
{
    // Boot only, before TIM1 starts and with ENABLE/INLs already LOW. Exercise
    // the full five-variable/float-trigger path and enforce its measured budget.
    extern ____Recorder ____recorder;
    volatile void *signals[]={&g_tune_reference,&g_tune_measured,&g_tune_cross_current,
                              &g_tune_voltage,&g_tune_saturated};
    ____recorder.variableCount=5;____recorder.samplesPackSize=20;
    ____recorder.maxActualBufferSize=32760;____recorder.state=____STATE_RUNNING;
    ____recorder.trigger.state=____STATE_READY;____recorder.trigger.type=____F32;
    ____recorder.trigger.sourceAddress=(uint32_t)&g_tune_reference;
    ____recorder.trigger.preTriggerSamples=10;____recorder.trigger.triggerValueFloat=0.5f;
    for(unsigned i=0;i<5;++i) {
        ____recorder.sampleList[i].address=(uint32_t)signals[i];
        ____recorder.sampleList[i].size=4;
    }
    for(unsigned i=0;i<16;++i) {g_tune_reference=(float)(i&1u);repo_tune_recorder_tick();}
    const bool ok=!g_tune_recorder_fault && ____recorder.samplesSinceStart==16 &&
        ____recorder.recorderbuf.head==320 && ____recorder.trigger.state==____STATE_TRIGGERED;
    g_tune_reference=0;____recorder.state=____STATE_INIT;
    ____recorder.trigger.state=____STATE_SETUP;
    ____recorder.recorderbuf.head=____recorder.recorderbuf.start=0;
    ____recorder.samplesSinceStart=____recorder.skippedSamples=0;
    return ok;
}
