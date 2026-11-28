#include "velocity_bench.h"
#include "loops.h"
#include "repo_velocity_limits.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#define PI 3.14159265358979323846f
void pwm_apply_dq(float vd,float vq,float theta) {(void)vd;(void)vq;(void)theta;}
static VelocityBenchConfig config={30,0.025f,0.05f,2.5f};
static void speed_limit_test(void)
{
    const float rpm[]={205.846f,476.372f,999.0f,1000.0f,1001.0f};
    for(unsigned n=0;n<sizeof(rpm)/sizeof(rpm[0]);++n) for(int sign=-1;sign<=1;sign+=2) {
        VelocityBench s;const VelocityBenchConfig c={30,.2f,0,2.5f};
        assert(velocity_bench_start(&s,&c,TUNE_VELOCITY_WAVEFORM,6,0,0));
        PositionEstimate m={.flags=3,.raw_velocity_rad_s=sign*rpm[n]*(PI/30),
            .velocity_rad_s=sign*rpm[n]*(PI/30)};
        velocity_bench_step(&s,&m,6,0,1,0,1,20);
        if(rpm[n]>1000) assert(s.fault==2 && s.iq==0 && s.id==0);
        else assert(!s.fault && s.id==0 && fabsf(s.iq)<=2.5f);
    }
    // Accepted high speed must not retain the old60 RPM angle-prediction cap.
    HallAngle a={0};float first,second;
    PositionEstimate m={.flags=3,.raw_velocity_rad_s=500*(PI/30)};
    assert(hall_angle_update(&a,&m,20,&first));m.age_us=1000;
    assert(hall_angle_update(&a,&m,40,&second));
    float delta=second-first;if(delta>PI) delta-=2*PI;if(delta<-PI) delta+=2*PI;
    assert(delta>.15f && delta<=4*REPO_VELOCITY_SPEED_LIMIT_RAD_S*.001f);
}
static void handoff_test(int direction)
{
    VelocityBench s;config.target_rpm=direction*30.0f;
    assert(velocity_bench_start(&s,&config,TUNE_HALL_VELOCITY,6,0,0));
    bool transferred=false;float rotor=0;
    const unsigned sequence[]={6,4,5,1,3,2};
    for(unsigned ms=1;ms<=3000;++ms) {
        const bool was_closed=s.closed;
        const float field=direction*4*PI*(1-cosf(PI*((float)ms-1000)/2500));
        if(ms>1500 && !was_closed) rotor=field-direction*.2f;
        else if(was_closed) rotor+=direction*4*PI*.001f;
        const int count=(int)floorf((rotor+PI/6)/(PI/3));
        const float center=count*(PI/3),entry=center-direction*(PI/6);
        const float travel=direction*(rotor-entry);
        PositionEstimate m={.flags=ms>1500?3:FEEDBACK_SOURCE_ERROR,
            .raw_velocity_rad_s=direction*PI,.velocity_rad_s=direction*PI,
            .raw_count=(uint32_t)count,.age_us=(uint32_t)fmaxf(0,travel/(4*PI)*1000000)};
        int index=count%6;if(index<0) index+=6;
        velocity_bench_step(&s,&m,sequence[index],0,0,0,ms,ms*20);
        assert(!s.fault);
        assert(s.id*s.id+s.iq*s.iq<=6.2501f);
        if(ms==500) assert(s.id==2.5f && s.iq==0); // Known holding-current path, not failed Q-only bootstrap.
        if(s.frame_changed) {
            assert(!was_closed && s.closed && s.id>2.4f && s.iq*direction>0);
            // Rotate the same current vector into the Hall frame without a step.
            const float x=s.id*cosf(s.theta)-s.iq*sinf(s.theta);
            const float y=s.id*sinf(s.theta)+s.iq*cosf(s.theta);
            assert(fabsf(x-2.5f*cosf(field))<.01f && fabsf(y-2.5f*sinf(field))<.01f);
            transferred=true;
        }
    }
    assert(transferred && s.closed && s.id==0 && fabsf(s.command_rpm-direction*30)<.001f);
    assert(fabsf(s.iq)<.6f); // Exact-speed PI adds no AKM feedforward.
    PositionEstimate live={.flags=3,.velocity_rad_s=direction*2.8f};
    const float error=s.command_rpm*PI/30-live.velocity_rad_s;
    const float previous=velocity_loop.kp*error+velocity_loop.integrator;
    assert(velocity_bench_live_update(&s,&live,direction*30,.4f,1)==0);
    assert(fabsf(velocity_loop.kp*error+velocity_loop.integrator-previous)<.0001f);
    assert(velocity_bench_live_update(&s,&live,direction*20,.4f,1)==0 && s.config.target_rpm==direction*20);
    assert(velocity_bench_live_update(&s,&live,-direction*20,.4f,1)==2);
    assert(velocity_bench_live_update(&s,&live,direction*20,NAN,1)==1 && velocity_loop.kp==.4f);
    PositionEstimate stale={.flags=FEEDBACK_STALE};
    velocity_bench_step(&s,&stale,6,0,0,0,3001,60020);assert(s.fault==4 && s.iq==0 && s.id==0);
}
int main(void)
{
    VelocityBench s;PositionEstimate m={.flags=FEEDBACK_SOURCE_ERROR};float angle;
    // Real failure seam: angle extrapolation must not inherit the slow speed
    // filter's lag and jump tens of degrees at the next sector boundary.
    assert(velocity_bench_start(&s,&config,TUNE_HALL_Q_STEP,6,0,0));
    PositionEstimate edge={.flags=3,.raw_count=0,.age_us=82000,
        .raw_velocity_rad_s=PI,.velocity_rad_s=PI*2/3};
    velocity_bench_step(&s,&edge,6,0,0,.25f,82,1640);const float old_angle=s.theta;
    edge.raw_count=1;edge.age_us=0;velocity_bench_step(&s,&edge,4,0,1,.25f,83,1660);
    float change=s.theta-old_angle;if(change>PI) change-=2*PI;if(change<-PI) change+=2*PI;
    assert(fabsf(change)<=8*PI*.001f+.0001f); // This30 RPM input remains smooth at a Hall boundary.
    assert(!hall_sector_angle(0,&angle) && !hall_sector_angle(7,&angle));
    assert(hall_sector_angle(6,&angle) && angle==0);
    VelocityBenchConfig bad=config;bad.current_limit=2.6f;assert(!velocity_bench_config_valid(&bad));
    assert(!velocity_bench_start(&s,&config,TUNE_HALL_VELOCITY,7,0,0));
    assert(velocity_bench_start(&s,&config,TUNE_HALL_Q_STEP,6,0,0));
    velocity_bench_step(&s,&m,6,0,0,.25f,100,2000);assert(fabsf(s.iq-.25f)<1e-6f && !s.fault);
    velocity_bench_step(&s,&m,6,0,8,.25f,101,2020);assert(s.done && s.iq==0);
    assert(velocity_bench_start(&s,&config,TUNE_HALL_VELOCITY,6,0,0));
    for(unsigned ms=1;ms<=3000;++ms) velocity_bench_step(&s,&m,6,0,0,0,ms,ms*20);
    assert(s.fault==4 && s.iq==0 && s.id==0); // Missing Hall cannot rotate indefinitely.
    assert(velocity_bench_start(&s,&config,TUNE_HALL_VELOCITY,6,0,0));
    m=(PositionEstimate){.flags=3,.raw_velocity_rad_s=REPO_VELOCITY_SPEED_LIMIT_RAD_S+1,.velocity_rad_s=7};
    velocity_bench_step(&s,&m,6,0,0,0,1,20);assert(s.fault==2);
    assert(velocity_bench_start(&s,&config,TUNE_HALL_VELOCITY,6,0,0));
    m.raw_velocity_rad_s=3;velocity_bench_step(&s,&m,6,1,2,0,1,20);assert(s.fault==1);
    assert(velocity_bench_start(&s,&config,TUNE_HALL_VELOCITY,6,0,0));
    velocity_bench_step(&s,&m,6,0,2,0,10,200);assert(s.fault==5);
    handoff_test(1);handoff_test(-1);speed_limit_test();
    VelocityBenchConfig zero={30,0,0,2.5f};
    assert(velocity_bench_start(&s,&zero,TUNE_VELOCITY_WAVEFORM,6,0,0));
    PositionEstimate idle={.flags=FEEDBACK_SOURCE_ERROR};
    for(unsigned ms=1;ms<=12000;++ms) {
        const unsigned phase=((ms-1)/3000)%3;
        const float target=phase==0?-30.0f:phase==1?0:30.0f;
        assert(velocity_bench_live_update(&s,&idle,target,0,0)==0);
        velocity_bench_step(&s,&idle,6,0,0,0,ms,ms*20);
        assert(!s.fault && s.id==0 && s.iq==0 && s.command_rpm==target);
    }
    assert(velocity_bench_live_update(&s,&idle,30,.1f,0)==0);
    velocity_bench_step(&s,&idle,6,0,0,0,12001,240020);assert(s.iq>.31f && s.iq<.32f && s.id==0);
    assert(velocity_bench_live_update(&s,&idle,0,.1f,0)==0);
    velocity_bench_step(&s,&idle,6,0,0,0,12002,240040);assert(s.iq==0);
    assert(velocity_bench_live_update(&s,&idle,-30,.1f,0)==0);
    velocity_bench_step(&s,&idle,6,0,0,0,12003,240060);assert(s.iq<-.31f && s.iq>-.32f);
    assert(velocity_bench_live_update(&s,&idle,-30,.1f,1)==0);
    for(unsigned ms=12004;ms<13004;++ms) {
        velocity_bench_step(&s,&idle,6,0,0,0,ms,ms*20);assert(!s.fault && fabsf(s.iq)<=2.5f);
    }
    assert(velocity_bench_live_update(&s,&idle,-30,0,0)==0);
    velocity_bench_step(&s,&idle,6,0,0,0,13004,260080);assert(s.iq==0 && velocity_loop.integrator==0);
    CurrentTuneConfig c={TUNE_HALL_Q_STEP,1,.25f,1,2500,5,200,.5f,1.9f};
    assert(current_tuning_valid(&c));CurrentTuning t;current_tuning_init(&t,&c);current_tuning_start(&t);
    t.rotor_iq=.25f;t.rotor_theta=1;
    for(unsigned i=0;i<10001;++i) current_tuning_step(&t,0,.25f);
    assert(t.completed && !t.active && t.vd==0 && t.vq==0);
    c.mode=TUNE_HALL_VELOCITY;c.amplitude=2.5f;c.duration=6;assert(current_tuning_valid(&c));
    c.duration=60;assert(current_tuning_valid(&c));
    current_tuning_init(&t,&c);current_tuning_start(&t);t.rotor_iq=.1f;
    for(unsigned n=0;n<120000;++n) current_tuning_step(&t,0,.1f);
    assert(t.active && !t.completed); // Live session must not inherit the old six-second stop.
    for(unsigned n=120000;n<1200001;++n) current_tuning_step(&t,0,.1f);
    assert(t.completed && !t.active && t.vd==0 && t.vq==0);
    c.amplitude=2.6f;assert(!current_tuning_valid(&c));c.amplitude=2.5f;c.duration=0;assert(!current_tuning_valid(&c));
    c.mode=TUNE_VELOCITY_WAVEFORM;assert(current_tuning_valid(&c));
    current_tuning_init(&t,&c);current_tuning_start(&t);
    for(unsigned n=0;n<1200001;++n) current_tuning_step(&t,0,0);
    assert(t.active && !t.completed);current_tuning_stop(&t);assert(!t.active);
    c=(CurrentTuneConfig){TUNE_D_SPEED_HOLD,0,2.5f,1,2500,5,200,27,1.9f};
    assert(current_tuning_valid(&c));
    CurrentTuneConfig invalid=c;invalid.duration=0;assert(!current_tuning_valid(&invalid));
    invalid=c;invalid.amplitude=3;assert(!current_tuning_valid(&invalid));
    invalid=c;invalid.kp=.8f;assert(!current_tuning_valid(&invalid));
    current_tuning_init(&t,&c);current_tuning_start(&t);
    unsigned forward_cruise=0,reverse_cruise=0;float previous_angle=0,max_position=0;
    for(unsigned n=0;n<=540001;++n) {
        const float theta=current_tuning_field_angle(&t),speed=current_tuning_command_speed(&t);
        float delta=theta-previous_angle;if(delta>PI)delta-=2*PI;if(delta<-PI)delta+=2*PI;
        assert(fabsf(delta)<.0072f);previous_angle=theta;
        assert(fabsf(speed)<=2*PI+.001f);
        if(speed>2*PI-.001f)++forward_cruise;
        if(speed< -2*PI+.001f)++reverse_cruise;
        if(t.mechanical_position>max_position)max_position=t.mechanical_position;
        current_tuning_step(&t,t.id_ref,t.iq_ref);
        assert(t.id_ref>=0 && t.id_ref<=2.5f && t.iq_ref==0);
        assert(hypotf(t.vd,t.vq)<=1.9001f);
    }
    assert(t.completed && !t.active && t.half_moves==2 && t.vd==0 && t.vq==0);
    assert(forward_cruise>7*20000 && reverse_cruise>7*20000);
    assert(fabsf(max_position-20*PI)<.01f && fabsf(t.mechanical_position)<.001f);
    // Runtime profiles exercise both trapezoidal and triangular moves, with no new trajectory implementation.
    const TuneMotionProfile profiles[]={{90,4,1,.2f},{120,.25f,10,0},{30,2,1,1},{60,10,2,.5f}};
    for(unsigned i=0;i<sizeof(profiles)/sizeof(profiles[0]);++i) {
        assert(tune_motion_profile_valid(&profiles[i]));
        c.duration=tune_motion_profile_duration(&profiles[i]);current_tuning_init(&t,&c);t.motion=profiles[i];
        current_tuning_start(&t);assert(t.active);
        const unsigned ticks=t.samples;
        for(unsigned n=0;n<=ticks;++n) {
            current_tuning_field_angle(&t);
            assert(fabsf(current_tuning_command_speed(&t))<=profiles[i].rpm*(2*PI/60)+.001f);
            current_tuning_step(&t,t.id_ref,0);
        }
        assert(t.completed && t.half_moves==2 && !t.active && fabsf(t.mechanical_position)<.001f);
    }
    TuneMotionProfile bad_motion={0,10,2,.5f};assert(!tune_motion_profile_valid(&bad_motion));
    bad_motion=(TuneMotionProfile){1,20,2,0};assert(!tune_motion_profile_valid(&bad_motion));
    bad_motion=(TuneMotionProfile){NAN,2,2,0};assert(!tune_motion_profile_valid(&bad_motion));
    c.duration=26;current_tuning_init(&t,&c);current_tuning_start(&t);assert(!t.active);
    puts("PASS: shared trapezoidal27s open-loop D-axis, +/-60RPM cruise, bounded acceleration/phase steps, ten turns each way, fixed2.5A/1.9V and completion");
    puts("PASS: shared D-axis startup, both-sign continuous current-vector handoff, bounded Id removal, existing velocity PI/no AKM FF, current/speed/age/source/timing/finite-startup guards");
}
