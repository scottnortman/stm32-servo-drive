#include "tracking_observer.h"
#include <limits.h>
#include <math.h>

#define TWO_PI 6.2831853071795864769f
static float clamp(float x,float low,float high) {return fmaxf(low,fminf(high,x));}
static bool bounds(float low,float high)
{return isfinite(low) && isfinite(high) && low<high && high-low<TWO_PI;}
static bool fail(TrackingObserver *s) {s->flags=TRACKING_ERROR;s->confidence=0;return false;}
bool tracking_observer_init(TrackingObserver *s,const TrackingObserverConfig *c,float low,float high,uint32_t now)
{
    if(!s || !c || !bounds(low,high) || !isfinite(c->bandwidth_hz) || c->bandwidth_hz<=0 || c->bandwidth_hz>20 ||
       !isfinite(c->maximum_speed_rad_s) || c->maximum_speed_rad_s<=0 ||
       !isfinite(c->maximum_acceleration_rad_s2) || c->maximum_acceleration_rad_s2<=0 ||
       !isfinite(c->coast_time_s) || c->coast_time_s<=0 || !c->maximum_age_us || c->maximum_age_us>INT32_MAX ||
       !c->maximum_event_lag_us || c->maximum_event_lag_us>c->maximum_age_us) return false;
    *s=(TrackingObserver){.config=*c,.position_rad=.5f*(low+high),.lower_rad=low,.upper_rad=high,
        .now_us=now,.event_us=now,.flags=TRACKING_POSITION_VALID,.initialized=true};return true;
}
bool tracking_observer_predict(TrackingObserver *s,uint32_t now)
{
    if(!s || !s->initialized || (s->flags&TRACKING_ERROR)) return false;
    const uint32_t elapsed=now-s->now_us;if(!elapsed) return true;
    if(elapsed>INT32_MAX) return fail(s);
    const uint32_t age=now-s->event_us;
    if(elapsed>20000u) {
        // A suspended foreground task is not an integration interval. Fixed
        // work at re-entry; normal control has its independent3ms stop guard.
        s->position_rad=clamp(s->position_rad,s->lower_rad,s->upper_rad);
        s->velocity_rad_s=s->target_velocity_rad_s=s->confidence=s->event_confidence=0;
        s->have_interval=false;s->flags=TRACKING_POSITION_VALID|TRACKING_AGING;s->now_us=now;return true;
    }
    const float dt=elapsed*.000001f,lambda=TWO_PI*s->config.bandwidth_hz;
    // A short sector followed by a wide one must not look like a stall.
    // Predict the NEXT traversal from its calibrated width, not merely the
    // preceding period. This is a confidence/coasting policy, not measured0.
    const float expected_us=(s->upper_rad-s->lower_rad)/fmaxf(fabsf(s->velocity_rad_s),.01f)*1000000.0f;
    const float minimum_hold=fminf(50000.0f,.25f*s->config.maximum_age_us);
    const uint32_t hold=(uint32_t)clamp(1.5f*expected_us,minimum_hold,.75f*s->config.maximum_age_us);
    if(age>hold) s->target_velocity_rad_s/=1+dt/s->config.coast_time_s;
    // Same position/velocity prediction structure as the upstream mechanical
    // observer, without importing its AKM torque model or encoder gains.
    const float limit=s->config.maximum_acceleration_rad_s2*dt;
    const float blend=lambda*dt/(1+lambda*dt);
    const float dv=clamp(blend*(s->target_velocity_rad_s-s->velocity_rad_s),-limit,limit);
    s->position_rad+=(s->velocity_rad_s+.5f*dv)*dt;s->velocity_rad_s+=dv;
    const float error=clamp(s->position_rad,s->lower_rad,s->upper_rad)-s->position_rad;
    // The Hall state is an interval, not a repeated exact center measurement.
    s->position_rad+=clamp(2*lambda*dt,0,1)*error;
    s->target_velocity_rad_s=clamp(s->target_velocity_rad_s+lambda*lambda*error*dt,
        -s->config.maximum_speed_rad_s,s->config.maximum_speed_rad_s);
    const float ratio=(float)age/(s->period_us ? (float)s->period_us : 50000.0f);
    s->confidence=s->event_confidence/(1+ratio*ratio);
    s->flags=TRACKING_POSITION_VALID|(s->flags&TRACKING_REVERSING);
    if(age>hold) s->flags|=TRACKING_AGING;
    if(s->have_interval && age<s->config.maximum_age_us && s->confidence>.05f) s->flags|=TRACKING_VELOCITY_VALID;
    s->now_us=now;
    if(!isfinite(s->position_rad) || !isfinite(s->velocity_rad_s) || !isfinite(s->target_velocity_rad_s)) return fail(s);
    return true;
}
bool tracking_observer_correct(TrackingObserver *s,const TrackingObservation *m)
{
    if(!s || !s->initialized || (s->flags&TRACKING_ERROR)) return false;
    if(!m || !bounds(m->lower_rad,m->upper_rad) || !isfinite(m->boundary_rad) ||
       m->boundary_rad<m->lower_rad-1e-5f || m->boundary_rad>m->upper_rad+1e-5f) return fail(s);
    if(s->have_event && m->sequence==s->sequence) {
        // Idempotence also prevents an old REPRIME flag resetting the observer.
        return m->captured_us==s->event_us && fabsf(m->boundary_rad-s->boundary_rad)<1e-5f ? true : fail(s);
    }
    const uint32_t ahead=m->captured_us-s->now_us;
    if(ahead<=INT32_MAX) {if(!tracking_observer_predict(s,m->captured_us))return false;}
    else if(s->now_us-m->captured_us>s->config.maximum_event_lag_us) return fail(s);
    const uint32_t lag=s->now_us-m->captured_us;
    const float error=m->boundary_rad-(s->position_rad-s->velocity_rad_s*lag*.000001f);
    s->innovation_rad=error;
    if(!s->have_event) {
        s->position_rad=m->boundary_rad+s->velocity_rad_s*lag*.000001f;
    } else {
        const uint32_t elapsed=m->captured_us-s->event_us;
        if(!elapsed || elapsed>INT32_MAX) return fail(s);
        const float dt=elapsed*.000001f,lambda=TWO_PI*s->config.bandwidth_hz;
        // Variable-interval alpha-beta correction: stable repeated discrete
        // pole r, alpha=1-r^2, beta=(1-r)^2. Never divide a recrossing by one
        // whole nominal sector to manufacture a high reversal velocity.
        const float r=1/(1+lambda*dt),alpha=1-r*r,beta=(1-r)*(1-r);
        s->position_rad+=alpha*error;
        s->target_velocity_rad_s=clamp(s->target_velocity_rad_s+beta*error/dt,
            -s->config.maximum_speed_rad_s,s->config.maximum_speed_rad_s);
        const float travel=m->boundary_rad-s->boundary_rad;
        const int direction=(travel>1e-5f)-(travel< -1e-5f);
        if(direction) {
            if(s->direction && direction!=s->direction) {++s->reversals;s->event_confidence*=.5f;s->flags|=TRACKING_REVERSING;}
            else s->flags&=~TRACKING_REVERSING;
            s->direction=direction;s->period_us=elapsed;s->have_interval=true;
            s->event_confidence+=.25f*(1-s->event_confidence);
        } else {s->event_confidence*=.9f;s->flags|=TRACKING_REVERSING;}
    }
    s->lower_rad=m->lower_rad;s->upper_rad=m->upper_rad;s->boundary_rad=m->boundary_rad;
    s->event_us=m->captured_us;s->sequence=m->sequence;s->have_event=true;++s->corrections;
    return true;
}
