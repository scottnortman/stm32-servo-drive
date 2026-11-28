#include "velocity_bench.h"
#include "current_tuning.h"
#include "loops.h"
#include "repo_velocity_limits.h"
#include <math.h>

#define TWO_PI 6.2831853071795864769f
#define CURRENT_MAX 2.5f

bool velocity_bench_config_valid(const VelocityBenchConfig *c)
{
    return isfinite(c->target_rpm) && fabsf(c->target_rpm)<=30 &&
        isfinite(c->kp) && c->kp>=0 && c->kp<=1.0f &&
        isfinite(c->ki) && c->ki>=0 && c->ki<=5.0f &&
        isfinite(c->current_limit) && c->current_limit>0 && c->current_limit<=CURRENT_MAX;
}
uint32_t velocity_bench_live_update(VelocityBench *s,const PositionEstimate *m,float target,float kp,float ki)
{
    const VelocityBenchConfig next={target,kp,ki,s->config.current_limit};
    if(!velocity_bench_config_valid(&next)) return 1;
    if(s->mode!=TUNE_VELOCITY_WAVEFORM && (fabsf(target)<15 || target*s->config.target_rpm<=0)) return 2;
    if(!s->active || s->fault) return 4;
    if(s->mode!=TUNE_VELOCITY_WAVEFORM && kp!=s->config.kp && s->closed && (m->flags&3u)==3u && isfinite(m->velocity_rad_s)) {
        const float error=s->command_rpm*TWO_PI/60.0f-m->velocity_rad_s;
        const float old_output=fmaxf(velocity_loop.out_min,fminf(velocity_loop.out_max,
            velocity_loop.kp*error+velocity_loop.integrator));
        velocity_loop.integrator=fmaxf(velocity_loop.out_min,fminf(velocity_loop.out_max,old_output-kp*error));
    }
    s->config.kp=velocity_loop.kp=kp;s->config.ki=velocity_loop.ki=ki;
    if(s->mode==TUNE_VELOCITY_WAVEFORM && ki==0) velocity_loop.integrator=0;
    if(!s->closed && target!=s->config.target_rpm) return 3;
    s->config.target_rpm=target;
    return 0;
}
bool velocity_bench_start(VelocityBench *s,const VelocityBenchConfig *c,uint32_t mode,
                         uint32_t hall,uint32_t now,uint32_t tick)
{
    float theta;
    if(!velocity_bench_config_valid(c) || !hall_sector_angle(hall,&theta) ||
       (mode!=TUNE_HALL_Q_STEP && mode!=TUNE_HALL_VELOCITY && mode!=TUNE_VELOCITY_WAVEFORM) ||
       (mode==TUNE_HALL_VELOCITY && fabsf(c->target_rpm)<15)) return false;
    *s=(VelocityBench){.config=*c,.theta=theta,.startup_offset=theta,.started_ms=now,
        .started_tick=tick,.published_tick=tick,.last_edge_ms=now,.mode=mode,.active=true,
        .closed=mode==TUNE_VELOCITY_WAVEFORM};
    pi_init(&velocity_loop,c->kp,c->ki,-c->current_limit,c->current_limit);
    if(mode==TUNE_HALL_VELOCITY) {
        const CurrentTuneConfig p={TUNE_D_RECIPROCAL,0,c->current_limit,1,2500,5,200,6,1.9f};
        current_tuning_init(&s->startup_trajectory,&p);current_tuning_start(&s->startup_trajectory);
    }
    return true;
}
static void fault(VelocityBench *s,uint32_t why)
{s->fault=why;s->id=s->iq=0;}
void velocity_bench_step(VelocityBench *s,const PositionEstimate *m,uint32_t hall,
                        uint32_t errors,uint32_t transitions,float torque_current,uint32_t now,uint32_t tick)
{
    if(!s->active || s->fault) return;
    s->frame_changed=false;s->fault_speed=(m->flags&FEEDBACK_RANGE_ERROR)?m->observed_velocity_rad_s:m->raw_velocity_rad_s;
    s->fault_flags=m->flags;
    float center;
    if(!hall_sector_angle(hall,&center) || errors) {fault(s,1);return;}
    const uint32_t elapsed=now-s->started_ms;
    const bool valid=(m->flags&(FEEDBACK_POSITION_VALID|FEEDBACK_VELOCITY_VALID))==3u;
    if(transitions!=s->last_transition_count) {s->last_transition_count=transitions;s->last_edge_ms=now;s->stall_active=false;}
    const bool manual=s->mode==TUNE_VELOCITY_WAVEFORM;
    const bool time_error=(m->flags&FEEDBACK_TIME_ERROR) && (!manual || (uint32_t)(now-s->last_edge_ms)<250u);
    if(time_error || (m->flags&(FEEDBACK_RANGE_ERROR|FEEDBACK_FILTER_ERROR)) ||
       (valid && (m->age_us>250000u || !isfinite(m->raw_velocity_rad_s) || fabsf(m->raw_velocity_rad_s)>REPO_VELOCITY_SPEED_LIMIT_RAD_S))) {
        fault(s,2);return;
    }
    float rotor_angle=center;
    if(valid && !hall_angle_update(&s->angle,m,tick,&rotor_angle)) {fault(s,5);return;}
    if(manual) {
        if(!valid && !hall_angle_hold(&s->angle,hall,tick,&rotor_angle)) {fault(s,5);return;}
        const float dt=(float)(tick-s->published_tick)*.00005f;
        if(!(dt>0 && dt<=.003f)) {fault(s,5);return;}
        s->theta=rotor_angle;s->id=0;s->command_rpm=s->config.target_rpm;
        if(s->config.ki==0 || (!valid && s->command_rpm==0)) velocity_loop.integrator=0;
        velocity_loop.out_min=-s->config.current_limit;velocity_loop.out_max=s->config.current_limit;
        s->iq=velocity_loop_step(s->command_rpm*TWO_PI/60.0f,valid?m->velocity_rad_s:0,dt);
        if(fabsf(s->iq)>.75f && s->command_rpm!=0) {
            if(!s->stall_active) {s->stall_active=true;s->stall_started_ms=now;}
            if((uint32_t)(now-s->stall_started_ms)>2000u && (uint32_t)(now-s->last_edge_ms)>2000u) {fault(s,8);return;}
        } else s->stall_active=false;
    } else if(s->mode==TUNE_HALL_Q_STEP) {
        s->theta=rotor_angle;s->id=0;
        if(!isfinite(torque_current) || fabsf(torque_current)>0.5f) {fault(s,3);return;}
        s->iq=torque_current*fminf((float)elapsed/100.0f,1.0f);
        if(transitions>=8) {s->iq=0;s->done=true;}
    } else {
        const float dt=(float)(tick-s->published_tick)*0.00005f;
        if(!(dt>0 && dt<=0.003f)) {fault(s,5);return;}
        if(!s->closed) {
            if(elapsed>=3000u) {fault(s,4);return;}
            const float sign=copysignf(1.0f,s->config.target_rpm);
            if(!s->cruise) {
                s->startup_trajectory.sample=tick-s->started_tick;
                s->startup_trajectory.prepared_sample=UINT32_MAX;
                const float field=current_tuning_field_angle(&s->startup_trajectory);
                s->theta=s->startup_offset+sign*field;
                s->command_rpm=sign*current_tuning_command_speed(&s->startup_trajectory)*60.0f/TWO_PI;
                if(fabsf(s->command_rpm)>=fabsf(s->config.target_rpm)) s->cruise=true;
            } else {
                s->theta+=s->config.target_rpm*(TWO_PI/60.0f)*4.0f*dt;
                s->command_rpm=s->config.target_rpm;
            }
            s->theta=fmodf(s->theta+TWO_PI,TWO_PI);
            s->id=s->config.current_limit*fminf((float)elapsed/500.0f,1.0f);s->iq=0;
            if(s->cruise && valid && m->velocity_rad_s*sign>0 &&
               fabsf(m->velocity_rad_s*60.0f/TWO_PI-s->config.target_rpm)<=15.0f) {
                float delta=s->theta-rotor_angle;
                if(delta> TWO_PI*.5f) delta-=TWO_PI;
                if(delta<-TWO_PI*.5f) delta+=TWO_PI;
                if(fabsf(delta)>TWO_PI/8.0f) {fault(s,7);return;}
                s->frame_delta=delta;s->frame_changed=true;
                s->blend_id=s->id*cosf(delta);s->iq=s->id*sinf(delta);s->id=s->blend_id;
                s->theta=rotor_angle;s->handoff_ms=now;s->closed=true;
                velocity_loop.integrator=s->iq-s->config.kp*(s->config.target_rpm*TWO_PI/60.0f-m->velocity_rad_s);
            }
        } else {
            if(!valid) {fault(s,4);return;}
            s->command_rpm=s->config.target_rpm;s->theta=rotor_angle;
            s->id=s->blend_id*fmaxf(0,1.0f-(float)(now-s->handoff_ms)/1000.0f);
            const float available=sqrtf(fmaxf(0,s->config.current_limit*s->config.current_limit-s->id*s->id));
            velocity_loop.out_min=-available;velocity_loop.out_max=available;
            s->iq=velocity_loop_step(s->command_rpm*TWO_PI/60.0f,m->velocity_rad_s,dt);
        }
    }
    if(!isfinite(s->id) || !isfinite(s->iq) || !isfinite(s->theta) ||
       s->id*s->id+s->iq*s->iq>s->config.current_limit*s->config.current_limit+0.0001f) {fault(s,6);return;}
    s->published_tick=tick;
}
