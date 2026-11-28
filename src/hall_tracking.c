#include "hall_tracking.h"
#include <math.h>
#define TWO_PI 6.2831853071795864769f
void hall_geometry_nominal(HallGeometry *g,uint32_t counts)
{
    *g=(HallGeometry){0};if(!counts) return;
    const float step=TWO_PI/(float)counts;g->cycle_rad=6*step;
    for(unsigned i=0;i<6;++i) {g->forward[i]=((float)i-.5f)*step;g->reverse[i]=((float)i+.5f)*step;}
}
bool hall_geometry_valid(const HallGeometry *g)
{
    if(!g || !isfinite(g->cycle_rad) || g->cycle_rad<=0 || g->cycle_rad>TWO_PI+.001f) return false;
    for(unsigned i=0;i<6;++i) {
        const unsigned next=(i+1)%6;const float wrap=i==5?g->cycle_rad:0;
        const float f=g->forward[i],r=g->reverse[i];
        const float df=g->forward[next]+wrap-f,dr=g->reverse[next]+wrap-r;
        if(!isfinite(f) || !isfinite(r) || df<g->cycle_rad/60 || dr<g->cycle_rad/60 ||
           df>g->cycle_rad/3 || dr>g->cycle_rad/3 || r-f<=0 || r-f>g->cycle_rad/2) return false;
    }
    return true;
}
static void observation(const HallTracking *s,int direction,uint32_t time,uint32_t sequence,TrackingObservation *m)
{
    int64_t cycle=s->unwrapped_count/6;int sector=(int)(s->unwrapped_count%6);
    if(sector<0) {sector+=6;--cycle;}
    const HallGeometry *g=&s->geometry;const float offset=(float)cycle*g->cycle_rad;
    const float before=g->reverse[(sector+5)%6]-(sector==0?g->cycle_rad:0);
    const float after=g->forward[(sector+1)%6]+(sector==5?g->cycle_rad:0);
    *m=(TrackingObservation){.lower_rad=offset+fminf(g->forward[sector],before),
        .upper_rad=offset+fmaxf(g->reverse[sector],after),
        .boundary_rad=offset+(direction>0?g->forward[sector]:g->reverse[sector]),
        .captured_us=time,.sequence=sequence};
}
bool hall_tracking_init(HallTracking *s,const HallGeometry *g,const TrackingObserverConfig *c,uint32_t count,uint32_t time)
{
    if(!s || !hall_geometry_valid(g))return false;
    *s=(HallTracking){.geometry=*g,.previous_count=count,.unwrapped_count=(int32_t)count};
    TrackingObservation m;observation(s,1,time,0,&m);
    s->initialized=tracking_observer_init(&s->observer,c,m.lower_rad,m.upper_rad,time);return s->initialized;
}
bool hall_tracking_event(HallTracking *s,const PositionSample *p)
{
    if(!s || !s->initialized || !p) return false;
    if(!(p->flags&POSITION_SAMPLE_VALID) || (p->flags&(POSITION_SAMPLE_DISCONTINUITY|POSITION_SAMPLE_OVERRUN))) {
        s->observer.flags=TRACKING_ERROR;s->observer.confidence=0;return false;
    }
    if(s->observer.have_event && p->sequence==s->observer.sequence) {
        if(p->count==s->previous_count && p->captured_us==s->observer.event_us) return true;
        s->observer.flags=TRACKING_ERROR;s->observer.confidence=0;return false;
    }
    int direction;
    if(p->count==s->previous_count+1u) direction=1;
    else if(p->count==s->previous_count-1u) direction=-1;
    else {s->observer.flags=TRACKING_ERROR;s->observer.confidence=0;return false;}
    s->unwrapped_count+=direction;s->previous_count=p->count;
    TrackingObservation m;observation(s,direction,p->captured_us,p->sequence,&m);
    return tracking_observer_correct(&s->observer,&m);
}
