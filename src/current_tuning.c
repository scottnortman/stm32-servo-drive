#include "current_tuning.h"
#include "config.h"
#include <math.h>

#ifdef REPO_VELOCITY_24V
float tune_motion_profile_duration(const TuneMotionProfile *p)
{
    const float speed=p->rpm/60.0f, accel=speed/p->ramp_s;
    const float leg=p->turns>=speed*p->ramp_s ? p->turns/speed+p->ramp_s :
        2.0f*sqrtf(p->turns/accel);
    return ceilf((2.5f+2.0f*leg+p->dwell_s)*100.0f)/100.0f;
}
bool tune_motion_profile_valid(const TuneMotionProfile *p)
{
    return isfinite(p->rpm) && isfinite(p->turns) && isfinite(p->ramp_s) && isfinite(p->dwell_s) &&
        p->rpm>=1 && p->rpm<=120 && p->turns>=.25f && p->turns<=20 &&
        p->ramp_s>=.5f && p->ramp_s<=10 && p->dwell_s>=0 && p->dwell_s<=5 &&
        tune_motion_profile_duration(p)<=60;
}
#endif

bool current_tuning_valid(const CurrentTuneConfig *p)
{
    const float values[]={p->mode,p->axis,p->amplitude,p->kp,p->ki,p->f_start,
                          p->f_end,p->duration,p->voltage_limit};
    for (unsigned i=0;i<9;++i) if (!isfinite(values[i])) return false;
    const bool voltage=p->mode==TUNE_VOLTAGE_STEP || p->mode==TUNE_VOLTAGE_CHIRP;
    const bool motion=p->mode==TUNE_D_RECIPROCAL;
#ifdef REPO_VELOCITY_24V
    if(p->mode==TUNE_D_SPEED_HOLD) {
        return p->axis==0 && p->amplitude==2.5f && p->kp==TUNE_MOTION_KP && p->ki==TUNE_MOTION_KI &&
            p->duration>=3 && p->duration<=60 && p->voltage_limit>0 && p->voltage_limit<=1.9f;
    }
    if(tune_rotor_mode(p->mode)) {
        return p->axis==1 && p->kp==TUNE_MOTION_KP && p->ki==TUNE_MOTION_KI &&
            p->amplitude>0 && p->amplitude<=2.5f && p->voltage_limit>0 && p->voltage_limit<=1.9f &&
            (p->mode==TUNE_VELOCITY_WAVEFORM ? p->duration==0.0f :
             p->mode==TUNE_HALL_Q_STEP ? (p->amplitude<=0.5f && p->duration==0.5f) :
             (p->duration==6.0f || p->duration==60.0f));
    }
#endif
#ifdef REPO_FEEDBACK_24V
    // Measurement commissioning reuses the known bounded trajectory. No
    // continuous drive or Hall steering is enabled by this image.
    if(!motion || p->duration!=6.0f || p->amplitude>2.5f) return false;
#endif
#ifdef REPO_MOTION_24V
    const bool motion_3a=false;
    const bool motion_5a=p->amplitude>=1.0f && p->amplitude<=5.0f &&
        (p->amplitude==(int)p->amplitude
#ifdef REPO_FEEDBACK_24V
         || p->amplitude==2.5f
#endif
        ) &&
        (p->duration==6.0f || (p->amplitude==5.0f && p->duration==0.0f)) &&
        p->voltage_limit<=tune_motion_voltage_ceiling(p->amplitude);
#else
    const bool motion_3a=p->amplitude==3.0f && p->duration==41.0f &&
        p->voltage_limit<=2.5f;
    const bool motion_5a=p->amplitude==5.0f && p->duration==21.0f &&
        p->voltage_limit<=3.2f;
#endif
    const bool motion_6a=p->amplitude==6.0f && (p->duration==0.0f
#ifdef REPO_MOTION_24V
        || p->duration==6.0f // one bounded cycle before continuous bench use
#endif
        ) &&
        p->voltage_limit<=4.0f;
#ifdef REPO_TUNING_24V
    if(motion) {
#ifdef REPO_MOTION_24V
        if(!motion_5a && !motion_6a) return false;
#else
        return false; // stationary identification image stays isolated
#endif
    } else if(p->amplitude>(voltage ? 0.1f : 0.5f) ||
              p->voltage_limit>2.0f) return false;
#endif
    return p->mode>=0 && p->mode<=TUNE_D_RECIPROCAL && p->mode==(int)p->mode &&
        (p->axis==0 || p->axis==1) && p->amplitude>=0 &&
        p->amplitude<=(voltage ? p->voltage_limit : motion ? 6.0f : 6.25f) &&
        p->kp>=0 && p->kp<=10 && p->ki>=0 && p->ki<=10000 &&
        p->f_start>=1 && p->f_end>=p->f_start &&
        p->f_end<=TUNE_MAX_FREQUENCY_HZ &&
        (motion ? (p->axis==0 && (motion_3a || motion_5a || motion_6a)) :
                  (p->duration>=0.1f && p->duration<=10)) &&
        p->voltage_limit>0 && p->voltage_limit<=4;
}

void current_tuning_init(CurrentTuning *s,const CurrentTuneConfig *p)
{
    *s=(CurrentTuning){0}; s->config=*p; s->prepared_sample=UINT32_MAX;
#ifdef REPO_VELOCITY_24V
    s->motion=(TuneMotionProfile){60,10,2,.5f};
#endif
    pi_init(&s->d,p->kp,p->ki,-p->voltage_limit,p->voltage_limit);
    pi_init(&s->q,p->kp,p->ki,-p->voltage_limit,p->voltage_limit);
}
void current_tuning_start(CurrentTuning *s)
{
    const CurrentTuneConfig p=s->config;
#ifdef REPO_VELOCITY_24V
    const TuneMotionProfile motion=s->motion;
#endif
    current_tuning_init(s,&p);
    // Duration zero selects a validated continuous reciprocal profile.
    s->samples=p.mode==TUNE_VELOCITY_WAVEFORM ? UINT32_MAX :
        p.mode==TUNE_D_RECIPROCAL && p.duration==0.0f ?
        (uint32_t)(6.0f/DT_CURRENT) : (uint32_t)(p.duration/DT_CURRENT);
    s->active=true;
#ifdef REPO_VELOCITY_24V
    s->motion=motion;
    if(p.mode==TUNE_D_SPEED_HOLD) {
        if(!tune_motion_profile_valid(&motion) || p.duration!=tune_motion_profile_duration(&motion)) {
            current_tuning_stop(s);return;
        }
        trap_gen_start(&s->speed_trajectory,0,(int32_t)lroundf(motion.turns*4096),
            motion.rpm*(4096.0f/60.0f),motion.rpm*(4096.0f/60.0f)/motion.ramp_s);
    }
#endif
}
void current_tuning_stop(CurrentTuning *s)
{ s->active=false; s->id_ref=s->iq_ref=s->vd=s->vq=0; s->saturated=false; }

float current_tuning_field_angle(CurrentTuning *s)
{
#ifdef REPO_VELOCITY_24V
    if(s->active && tune_rotor_mode(s->config.mode)) return s->rotor_theta;
    if(s->active && s->config.mode==TUNE_D_SPEED_HOLD) {
        if(s->prepared_sample==s->sample)return s->field_theta;
        if(s->prepared_sample!=UINT32_MAX && s->sample%5u)return s->field_theta;
        const uint32_t align=(uint32_t)(1.0f/DT_CURRENT);
        s->trajectory_speed=0;
        if(s->sample>=align) {
            if(s->half_moves==1u && s->sample>=s->trajectory_hold_until && !trap_gen_active(&s->speed_trajectory))
                trap_gen_start(&s->speed_trajectory,(int32_t)lroundf(s->motion.turns*4096),0,
                    s->motion.rpm*(4096.0f/60.0f),s->motion.rpm*(4096.0f/60.0f)/s->motion.ramp_s);
            if(s->half_moves<2u && trap_gen_active(&s->speed_trajectory)) {
                int32_t position;float velocity;
                trap_gen_step(&s->speed_trajectory,5*DT_CURRENT,&position,&velocity);
                s->trajectory_speed=velocity*(FOC_TWO_PI/4096.0f);
                if(!trap_gen_active(&s->speed_trajectory)) {
                    ++s->half_moves;s->trajectory_hold_until=s->sample+(uint32_t)(s->motion.dwell_s/DT_CURRENT);
                }
            }
        }
        s->mechanical_position=s->speed_trajectory.pos*(FOC_TWO_PI/4096.0f);
        s->field_theta=fmodf(4*s->mechanical_position,FOC_TWO_PI);
        s->prepared_sample=s->sample;return s->field_theta;
    }
#endif
    if(!s->active || s->config.mode!=TUNE_D_RECIPROCAL) return 0.0f;
    if(s->prepared_sample==s->sample) return s->field_theta;
    // At the 2.5 s leg speed the field moves under 16 electrical rad/s.
    // Updating every 0.25 ms bounds its step below 0.004 electrical rad.
    const uint32_t stride=s->samples==120000u ? 5u : 10u;
    if(s->prepared_sample!=UINT32_MAX && s->sample<s->samples &&
       s->sample%stride!=0u) return s->field_theta;
    const uint32_t align=(uint32_t)(1.0f/DT_CURRENT);
    const uint32_t leg=(s->samples-align)/2u;
    float position=0.0f;
    if(s->sample>=align && s->sample<align+leg) {
        const float u=(float)(s->sample-align)/(float)leg;
        position=M_PI*(1.0f-cosf(M_PI*u));
    } else if(s->sample>=align+leg && s->sample<s->samples) {
        const float u=(float)(s->sample-align-leg)/(float)(s->samples-align-leg);
        position=M_PI*(1.0f+cosf(M_PI*u));
    }
    if(s->config.duration==0.0f) {
        if(s->sample==align+leg && s->half_moves!=UINT32_MAX) ++s->half_moves;
    } else s->half_moves=s->sample>=s->samples ? 2u : s->sample>=align+leg ? 1u : 0u;
    s->mechanical_position=position;
    s->field_theta=fmodf(4.0f*position,FOC_TWO_PI);
    s->prepared_sample=s->sample;
    return s->field_theta;
}

void current_tuning_step(CurrentTuning *s,float id,float iq)
{
    if (!s->active) return;
    const bool continuous=(s->config.mode==TUNE_D_RECIPROCAL ||
        s->config.mode==TUNE_VELOCITY_WAVEFORM) && s->config.duration==0.0f;
    if (!continuous && s->sample>=s->samples) {
        if(tune_d_motion_mode(s->config.mode) || tune_rotor_mode(s->config.mode)) s->completed=true;
        current_tuning_stop(s); return;
    }
    const CurrentTuneConfig *p=&s->config;
    const float t=s->sample*DT_CURRENT;
    const bool chirp=p->mode==TUNE_CURRENT_CHIRP || p->mode==TUNE_VOLTAGE_CHIRP;
    float reference;
    if(tune_rotor_mode(p->mode)) {
#ifdef REPO_VELOCITY_24V
        reference=s->rotor_iq;
#else
        reference=0;
#endif
    } else if(tune_d_motion_mode(p->mode)) {
        current_tuning_field_angle(s);
        reference=p->amplitude*fminf(t/0.5f,1.0f);
    } else if (chirp) {
        // The repo sysid chirp frequency law, biased positive so this initial
        // fixed-frame experiment does not reverse the holding field.
        const float frequency=p->f_start*powf(p->f_end/p->f_start,t/p->duration);
        s->phase+=FOC_TWO_PI*frequency*DT_CURRENT;
        if (s->phase>=FOC_TWO_PI) s->phase-=FOC_TWO_PI;
        reference=p->amplitude*0.5f*(1+sinf(s->phase));
    } else {
        const float fraction=(float)s->sample/(float)s->samples;
        reference=fraction>=0.2f && fraction<0.7f ? p->amplitude : 0;
    }
    s->id_ref=s->iq_ref=0;
    if (p->mode==TUNE_VOLTAGE_STEP || p->mode==TUNE_VOLTAGE_CHIRP) {
        s->vd=p->axis==0 ? reference : 0;
        s->vq=p->axis==1 ? reference : 0;
    } else {
#ifdef REPO_VELOCITY_24V
        if(tune_rotor_mode(p->mode)) {s->id_ref=s->rotor_id;s->iq_ref=reference;}
        else
#endif
        {s->id_ref=p->axis==0 ? reference : 0;s->iq_ref=p->axis==1 ? reference : 0;}
        // Same signed d/q PI calls as foc_sysid.c; no replacement controller.
        s->vd=pi_step(&s->d,s->id_ref-id,DT_CURRENT);
        s->vq=pi_step(&s->q,s->iq_ref-iq,DT_CURRENT);
    }
    const float norm=sqrtf(s->vd*s->vd+s->vq*s->vq);
    s->saturated=norm>=p->voltage_limit*0.999f;
    if (norm>p->voltage_limit) {
        s->vd*=p->voltage_limit/norm; s->vq*=p->voltage_limit/norm;
    }
    ++s->sample;
    if(continuous && s->config.mode==TUNE_D_RECIPROCAL && s->sample>=s->samples) {
        s->sample=(uint32_t)(1.0f/DT_CURRENT);
        s->prepared_sample=UINT32_MAX;
        if(s->half_moves!=UINT32_MAX) ++s->half_moves;
    }
}

float current_tuning_command_speed(const CurrentTuning *s)
{
#ifdef REPO_VELOCITY_24V
    if(s->active && s->config.mode==TUNE_D_SPEED_HOLD)return s->trajectory_speed;
#endif
    if(!s->active || s->config.mode!=TUNE_D_RECIPROCAL) return 0;
    const uint32_t align=(uint32_t)(1.0f/DT_CURRENT);
    const uint32_t sample=s->sample,samples=s->samples;
    if(samples<=align+1u || sample<align || sample>=samples) return 0;
    const uint32_t leg=(samples-align)/2u;
    const bool reverse=sample>=align+leg;
    const float u=(float)(sample-align-(reverse?leg:0u))/(float)leg;
    return (reverse?-1.0f:1.0f)*(M_PI*M_PI/((float)leg*DT_CURRENT))*sinf(M_PI*u);
}
