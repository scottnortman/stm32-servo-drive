#include "hall_angle.h"
#include "repo_velocity_limits.h"
#include <math.h>
#define TWO_PI 6.2831853071795864769f
static float wrap(float x)
{
    if(x<0) x+=TWO_PI;
    if(x>=TWO_PI) x-=TWO_PI;
    return x;
}
bool hall_sector_angle(uint32_t state,float *theta)
{
    static const int8_t sector[8]={-1,3,5,4,1,2,0,-1};
    if(state>7 || sector[state]<0) return false;
    *theta=(float)sector[state]*(TWO_PI/6.0f);return true;
}
bool hall_angle_update(HallAngle *s,const PositionEstimate *m,uint32_t tick,float *theta)
{
    if((m->flags&3u)!=3u || !isfinite(m->raw_velocity_rad_s) || fabsf(m->raw_velocity_rad_s)<.01f) return false;
    int sector=(int32_t)m->raw_count%6;if(sector<0) sector+=6;
    const float omega=4.0f*m->raw_velocity_rad_s;
    const float speed=fabsf(omega),sign=omega>0?1.0f:-1.0f;
    const float travel=fminf(speed*m->age_us*.000001f,TWO_PI/6.0f);
    const float goal=wrap(sector*(TWO_PI/6.0f)+sign*(travel-TWO_PI/12.0f));
    if(!s->primed) {s->theta=goal;s->tick=tick;s->primed=true;*theta=goal;return true;}
    const float dt=(float)(tick-s->tick)*.00005f;
    if(!(dt>0 && dt<=.003f)) return false;
    float error=goal-s->theta;if(error>TWO_PI*.5f) error-=TWO_PI;if(error<-TWO_PI*.5f) error+=TWO_PI;
    // Distribute phase error over roughly one sector period, as in Hall FOC
    // extrapolation. Bound both correction and total field rate.
    const float correction=fmaxf(-.5f*speed,fminf(.5f*speed,error*speed/(TWO_PI/6.0f)));
    const float limit=4.0f*REPO_VELOCITY_SPEED_LIMIT_RAD_S;
    const float rate=fmaxf(-limit,fminf(limit,omega+correction));
    s->theta=wrap(s->theta+dt*rate);s->tick=tick;*theta=s->theta;return true;
}
bool hall_angle_hold(HallAngle *s,uint32_t state,uint32_t tick,float *theta)
{
    float center;if(!hall_sector_angle(state,&center)) return false;
    if(!s->primed) {s->theta=center;s->tick=tick;s->primed=true;*theta=center;return true;}
    const float dt=(float)(tick-s->tick)*.00005f;if(!(dt>0 && dt<=.003f)) return false;
    float error=center-s->theta;if(error>TWO_PI*.5f) error-=TWO_PI;if(error<-TWO_PI*.5f) error+=TWO_PI;
    const float rate=fmaxf(-4*TWO_PI,fminf(4*TWO_PI,50*error));
    s->theta=wrap(s->theta+dt*rate);s->tick=tick;*theta=s->theta;return true;
}
