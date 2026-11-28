#include "repo_tune_link.h"
#include "repo_tune_mcuviewer.h"
#include "hall_capture_stm32.h"
#include "hall_feedback.h"
#include "tune_gain_store.h"
#include "stm32f4xx.h"
#include "bench_console.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
TestDwt test_dwt;TestGpio test_gpiob,test_gpioc;TestTim test_tim1;
volatile uint32_t g_repo_timer_events,g_hall_capture_errors,g_hall_capture_edges;
static uint32_t stored[TUNE_GAIN_FLASH_WORDS],now;
static HallFeedback hall;
static uint32_t read_nv(uint32_t i) {return stored[i];}
static bool write_nv(uint32_t i,uint32_t v) {stored[i]&=v;return true;}
const TuneGainFlash *tune_gain_stm32_flash(void)
{static const TuneGainFlash f={read_nv,write_nv};return &f;}
static uint32_t clock_us(void *ctx) {(void)ctx;return now;}
PositionSource hall_capture_stm32_source(void) {return (PositionSource){&hall,hall_feedback_read,clock_us};}
bool hall_capture_stm32_pop(PositionSample *p) {return hall_feedback_pop(&hall,p);}
void hall_capture_stm32_rearm(void) {hall_feedback_init(&hall,6,now);g_hall_capture_edges=g_hall_capture_errors=0;}
void hall_capture_stm32_qualified(uint32_t state)
{
    if(state==hall.state && !hall.transitions) return;
    hall_feedback_capture(&hall,state,now,false);g_hall_capture_edges=hall.transitions;g_hall_capture_errors=hall.errors;
}
void pwm_apply_dq(float d,float q,float theta) {(void)d;(void)q;(void)theta;}
static void poll(bool armed) {repo_tune_poll(now/1000,armed,0,0);}
static void serial(const char *s,bool armed)
{
    while(*s)bench_console_rx((uint8_t)*s++,false);
    for(unsigned i=0;i<8;++i) {poll(armed);uint8_t byte;while(bench_console_tx(&byte)){};}
}
int main(void)
{
    memset(stored,0xff,sizeof(stored));hall_feedback_init(&hall,6,0);g_tune_hall_state=6;
    g_tune_mode=TUNE_HALL_Q_STEP;g_tune_amplitude=.25f;g_tune_duration=.5f;
    repo_tune_init();assert(g_tune_interface_version==0x10018);g_velocity_step_enable=0;
    g_tune_kp=1;g_tune_ki=2500;++g_tune_apply_seq;poll(false);
    ++g_tune_start_seq;poll(true);assert(g_tune_result==3 && !repo_tune_take_start()); // NV cannot be bypassed.
    g_tune_mode=TUNE_D_SPEED_HOLD;g_tune_axis=0;g_tune_amplitude=2.5f;g_tune_duration=27;
    ++g_tune_apply_seq;poll(false);assert(g_tune_result==0);
    ++g_tune_start_seq;poll(true);assert(g_tune_result==3 && !repo_tune_take_start());
    g_tune_mode=TUNE_HALL_Q_STEP;g_tune_axis=1;g_tune_amplitude=.25f;g_tune_duration=.5f;
    assert(tune_gain_save(tune_gain_stm32_flash(),1,2500)==TUNE_GAIN_SAVED);repo_tune_init();
    ++g_tune_apply_seq;poll(false);assert(g_tune_result==0);
    ++g_tune_start_seq;poll(false);assert(!repo_tune_take_start());poll(true);assert(!repo_tune_take_start());
    g_velocity_kp=.03f; // Live gain requests are sampled at fresh START; no apply/re-arm for each gain.
    ++g_tune_start_seq;poll(true);assert(repo_tune_take_start());
    assert(repo_tune_feedback_ok(g_repo_timer_events));
    assert(repo_tune_motion_amplitude()==2.5f); // Fixed phase protection, even at small torque command.
    const float phases[3]={0};float vd,vq;
    for(unsigned n=0;n<10001;++n) {
        ++g_repo_timer_events;now=g_repo_timer_events*50;
        if(n%20==0) poll(true);
        assert(repo_tune_feedback_ok(g_repo_timer_events));
        repo_tune_control_tick(n,0,g_tune_reference,phases,&vd,&vq);
    }
    poll(true);assert(repo_tune_take_stop());repo_tune_disarm();poll(false);
    g_tune_mode=TUNE_HALL_VELOCITY;g_tune_amplitude=2.5f;g_tune_duration=6;
    ++g_tune_apply_seq;poll(false);assert(g_tune_result==0);
    ++g_tune_start_seq;poll(true);assert(repo_tune_take_start());
    assert(!repo_tune_feedback_ok(g_repo_timer_events+61)); // Current IRQ must reject stale cache.
    now+=1000;g_repo_timer_events+=20;g_velocity_kp=.4f;g_velocity_ki=1;poll(true);
    assert(g_velocity_live_status==0 && g_velocity_applied_kp==.4f && g_velocity_applied_ki==1);
    now+=1000;g_repo_timer_events+=20;g_velocity_ki=6;poll(true);
    assert(g_velocity_live_status==1 && g_velocity_applied_ki==1); // Bad edits leave running gains alone.
    g_velocity_ki=1;g_velocity_target_rpm=-30;now+=1000;g_repo_timer_events+=20;poll(true);
    assert(g_velocity_live_status==2 && g_velocity_applied_target_rpm==30);
    g_velocity_target_rpm=30;
    g_hall_capture_errors=1;assert(!repo_tune_feedback_ok(g_repo_timer_events));g_hall_capture_errors=0;
    ++g_tune_apply_seq;poll(true);assert(g_tune_result==2);
    ++g_tune_stop_seq;++g_tune_start_seq;poll(true);assert(repo_tune_take_stop() && !repo_tune_take_start());
    repo_tune_disarm();poll(false);
    g_velocity_ki=6;++g_tune_apply_seq;poll(false);assert(g_tune_result==1);
    // A new run after a long idle must acquire a fresh time origin, not trip
    // on the age of an old pre-motion sample (the overnight bench failure).
    g_velocity_kp=.15f;g_velocity_ki=.2f;++g_tune_apply_seq;poll(false);
    now+=0x80000000u;g_repo_timer_events+=0x80000000u/50u;poll(false);
    assert(g_feedback_flags==FEEDBACK_TIME_ERROR);
    ++g_tune_start_seq;poll(true);assert(repo_tune_take_start());
    now+=1000;g_repo_timer_events+=20;poll(true);
    assert(g_velocity_fault==0 && repo_tune_feedback_ok(g_repo_timer_events));
    repo_tune_disarm();poll(false);
    g_tune_mode=TUNE_VELOCITY_WAVEFORM;g_tune_duration=0;g_velocity_kp=g_velocity_ki=0;
    g_velocity_step_enable=1;g_velocity_step_seconds=3;g_velocity_target_rpm=30;
    ++g_tune_apply_seq;poll(false);assert(g_tune_result==0);
    ++g_tune_start_seq;poll(true);assert(repo_tune_take_start());const uint32_t began=now/1000;
    for(unsigned ms=1;ms<=10000;++ms) {
        now+=1000;g_repo_timer_events+=20;poll(true);
        assert(repo_tune_feedback_ok(g_repo_timer_events));
        const unsigned phase=((now/1000-began)/3000)%3;
        assert(g_feedback_command_rpm==(phase==0?-30.0f:phase==1?0:30.0f));
        repo_tune_control_tick(g_repo_timer_events,0,0,phases,&vd,&vq);
        assert(g_tune_reference==0 && vd==0 && vq==0 && g_velocity_fault==0);
    }
    assert(g_tune_state==3); // Continuous zero-gain waveform survives the former deadlines.
    g_velocity_kp=.1f;now+=1000;g_repo_timer_events+=20;poll(true);
    repo_tune_control_tick(g_repo_timer_events,0,0,phases,&vd,&vq);
    assert(g_tune_reference<-.31f && g_tune_reference>-.32f);
    g_velocity_kp=0;now+=1000;g_repo_timer_events+=20;poll(true);
    repo_tune_control_tick(g_repo_timer_events,0,0,phases,&vd,&vq);assert(g_tune_reference==0);
    ++g_tune_stop_seq;poll(true);assert(repo_tune_take_stop());repo_tune_disarm();
    // Exercise the actual Hall source -> estimator -> controller path: the old
    // ~191 RPM estimator bound must not defeat the new1000 RPM bench limit.
    poll(false);g_velocity_step_enable=0;g_velocity_target_rpm=0;
    ++g_tune_start_seq;poll(true);assert(repo_tune_take_start());
    for(unsigned ms=1;ms<=10;++ms) {
        now+=1000;g_repo_timer_events+=20;
        if(ms==5 || ms==10) {
            g_tune_hall_state=ms==5?4:5;hall_capture_stm32_qualified(g_tune_hall_state);
        }
        poll(true);assert(g_velocity_fault==0 && repo_tune_feedback_ok(g_repo_timer_events));
    }
    assert(g_feedback_raw_rpm>499 && g_feedback_raw_rpm<501);
    assert(g_feedback_observer_events==2 && !(g_feedback_observer_flags&8u));
    // Observer is shadow-only: disagreement cannot change the legacy feedback
    // signal or suppress the existing controller's source/current/speed guard.
    assert(g_feedback_observer_rpm<g_feedback_raw_rpm);
    now+=1000;g_repo_timer_events+=20;poll(true);
    now+=1000;g_repo_timer_events+=20;g_tune_hall_state=1;hall_capture_stm32_qualified(1);poll(true);
    assert(g_velocity_fault==2 && g_velocity_fault_flags==FEEDBACK_RANGE_ERROR);
    assert(g_velocity_fault_rpm>1249 && g_velocity_fault_rpm<1251);
    assert(!repo_tune_feedback_ok(g_repo_timer_events));repo_tune_disarm();
    g_hall_capture_errors=1;now+=1000;g_repo_timer_events+=20;poll(false);
    assert((g_feedback_observer_flags&8u) && g_feedback_observer_confidence==0);
    g_hall_capture_errors=0;
    serial("DTEST 90 4 1 0.2\n",false);assert(g_tune_result==0 && g_tune_mode==TUNE_D_SPEED_HOLD);
    assert(g_tune_duration>10 && g_tune_duration<11);
    serial("START\n",false);assert(g_tune_result==3 && !repo_tune_take_start());
    poll(true);assert(!repo_tune_take_start()); // rejected START never replays on physical arming
    serial("DTEST 60 10 2 0.5\n",true);assert(g_tune_duration<11); // config left intact while armed
    serial("DTEST 0 10 2 0.5\n",false);assert(g_tune_duration<11); // invalid profile atomic rejection
    serial("START\n",true);assert(repo_tune_take_start());
    serial("DTEST 60 10 2 0.5\n",true);assert(g_tune_duration<11);
    serial("STOP\n",true);assert(repo_tune_take_stop());repo_tune_disarm();poll(false);
    serial("DTEST 60 10 2 0.5\n",false);assert(g_tune_duration==27 && g_tune_result==0);
    extern volatile float g_motion_rpm;
    g_motion_rpm=90;serial("START\n",true);assert(!repo_tune_take_start() && g_tune_result==3);
    serial("DTEST 60 10 2 0.5\n",false);
    bench_console_rx(3,false);poll(true);assert(repo_tune_take_stop() && !repo_tune_take_start());
    repo_tune_disarm();
    puts("PASS: serial runtime targets, invalid/armed edit rejection, physical USER/NV gates, consumed rejected START, STOP and modified-profile consistency");
    puts("PASS: actual velocity adapter physical-arm/NV/disarmed-apply gates, applied request consistency, bounded torque completion, fixed2.5A phase guards, stale-cache/source stop and stop priority");
}
