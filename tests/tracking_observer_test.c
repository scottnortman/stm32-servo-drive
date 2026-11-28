#include "hall_tracking.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define PI 3.14159265358979323846f
#define STEP (PI/12)
static TrackingObserverConfig config(void)
{return (TrackingObserverConfig){4,1000*PI/30,150,.15f,500000,10000};}
static float rpm(float x) {return x*30/PI;}
typedef struct { float rms,peak,step,transient_rms;unsigned n; } Metrics;
static FILE *trace;
static Metrics run(int kind,bool calibrated)
{
    HallTracking s;HallGeometry g;hall_geometry_nominal(&g,24);
    if(kind==2) {
        const float width[6]={.6f,1.2f,.8f,1.4f,1.1f,.9f};float boundary=-STEP/2;
        for(unsigned i=0;i<6;++i) {g.forward[i]=boundary;boundary+=width[i]*STEP;g.reverse[i]=boundary;}
        g.calibrated=true;
    }
    HallGeometry actual=g;
    if(!calibrated) hall_geometry_nominal(&g,24);
    const TrackingObserverConfig c=config();assert(hall_tracking_init(&s,&g,&c,0,1000));
    double position=kind==3?STEP/2:0,old_position=position;
    int32_t count=0;uint32_t seq=0;float previous=0;Metrics m={0};
    unsigned transient_samples=0,t90=0,reverse_zero=0;
    if(kind==3) s.observer.position_rad=(float)position;
    for(unsigned ms=1;ms<=8000;++ms) {
        const uint32_t now=1000+ms*1000;float truth;
        if(kind==1) truth=ms<2500?PI:ms<3000?PI*(1-2*(ms-2500)/500.0f):-PI;
        else if(kind==3) truth=.005f*40*PI*cosf(40*PI*ms*.001f);
        else truth=PI;
        old_position=position;
        if(kind==3)position=STEP/2+.005f*sinf(40*PI*ms*.001f);
        else position+=truth*.001;
        int sector=count%6;int cycle=count/6;if(sector<0){sector+=6;--cycle;}
        float low=cycle*actual.cycle_rad+actual.forward[sector];
        float high=cycle*actual.cycle_rad+actual.reverse[sector];
        const int direction=position>=high?1:position<low?-1:0;
        if(direction) {
            const double boundary=direction>0?high:low;
            const double fraction=(boundary-old_position)/(position-old_position);
            uint32_t time=now-1000+(uint32_t)fmax(0,fmin(1000,1000*fraction));
            if(kind==4)time+=(seq%2?100u:(uint32_t)-100);
            if(time>now)time=now; // A measurement cannot arrive before its acquisition timestamp.
            count+=direction;
            const PositionSample p={(uint32_t)count,time,POSITION_SAMPLE_VALID,++seq};
            assert(hall_tracking_event(&s,&p));
        }
        assert(tracking_observer_predict(&s.observer,now));
        const float value=rpm(s.observer.velocity_rad_s),change=fabsf(value-previous);previous=value;
        if(!t90 && value>=27)t90=ms;
        if(kind==1 && ms>=2750 && !reverse_zero && value<0)reverse_zero=ms;
        if(kind==1 && ms>=2500 && ms<=4000) {const float e=value-rpm(truth);m.transient_rms+=e*e;++transient_samples;}
        if(trace)fprintf(trace,"%d,%d,%u,%.7f,%.7f,%.7f,%u\n",kind,calibrated,ms,rpm(truth),value,s.observer.confidence,s.observer.flags);
        if(change>m.step)m.step=change;
        if(fabsf(value)>m.peak)m.peak=fabsf(value);
        if(ms>1500 && (kind!=1 || ms>4000)) {const float e=value-rpm(truth);m.rms+=e*e;++m.n;}
        assert(!(s.observer.flags&TRACKING_ERROR));
        if(kind==3) assert(!(s.observer.flags&TRACKING_VELOCITY_VALID)); // Dither does not resolve the true6 RPM peak.
    }
    m.rms=sqrtf(m.rms/m.n);
    if(transient_samples)m.transient_rms=sqrtf(m.transient_rms/transient_samples);
    printf("scenario%d calibrated%d rms_RPM=%.5f peak_RPM=%.5f max_step_RPM=%.5f startup_t90_ms=%u reversal_RMS=%.5f reversal_zero_delay_ms=%u\n",kind,calibrated,m.rms,m.peak,m.step,t90,m.transient_rms,reverse_zero?reverse_zero-2750:0);
    assert(m.step<1.44f); // Acceleration bound applies to every published velocity update.
    assert(m.peak<(kind==3?20:65));
    if(kind==0 || kind==1 || kind==4 || (kind==2&&calibrated))assert(m.rms<3);
    if(kind==1)assert(reverse_zero>2750 && reverse_zero<3100 && m.transient_rms<15);
    return m;
}
int main(void)
{
    setvbuf(stdout,0,_IONBF,0);
    const char *trace_path=getenv("TRACKING_TRACE_PATH");
    if(trace_path) {trace=fopen(trace_path,"w");assert(trace);fprintf(trace,"scenario,calibrated,time_ms,true_rpm,observer_rpm,confidence,flags\n");}
    run(0,true);run(1,true);run(4,true);run(3,true);
    const Metrics calibrated=run(2,true),nominal=run(2,false);assert(calibrated.rms<nominal.rms);
    HallTracking s;HallGeometry g;hall_geometry_nominal(&g,24);TrackingObserverConfig c=config();
    assert(hall_geometry_valid(&g));g.forward[2]=NAN;assert(!hall_geometry_valid(&g));hall_geometry_nominal(&g,24);
    assert(hall_tracking_init(&s,&g,&c,0,UINT32_MAX-5000));
    PositionSample p={1,UINT32_MAX-4000,POSITION_SAMPLE_VALID,1};assert(hall_tracking_event(&s,&p));
    p=(PositionSample){2,79332,POSITION_SAMPLE_VALID,2};assert(hall_tracking_event(&s,&p));
    const unsigned corrections=s.observer.corrections;
    for(unsigned n=0;n<50;++n)assert(hall_tracking_event(&s,&p));
    assert(s.observer.corrections==corrections);
    assert(tracking_observer_predict(&s.observer,80332));
    // A late but ordered queued event is corrected at acquisition time, not
    // falsely rejected because a foreground prediction has advanced1ms.
    p=(PositionSample){3,80000,POSITION_SAMPLE_VALID,3};assert(hall_tracking_event(&s,&p));
    float previous=rpm(s.observer.velocity_rad_s);bool aging=false;
    for(unsigned n=1;n<=1500;++n) {
        assert(tracking_observer_predict(&s.observer,80332+n*1000));
        const float value=rpm(s.observer.velocity_rad_s);assert(fabsf(value-previous)<1.44f);previous=value;
        if(s.observer.flags&TRACKING_AGING) aging=true;
    }
    assert(aging && fabsf(previous)<1 && s.observer.confidence<.01f);
    p=(PositionSample){4,1000,POSITION_SAMPLE_VALID,4};assert(!hall_tracking_event(&s,&p));
    assert(s.observer.flags==TRACKING_ERROR);
    // Reverse recrossing is the same physical boundary, not15 degrees moved.
    assert(hall_tracking_init(&s,&g,&c,0,0));
    p=(PositionSample){1,10000,POSITION_SAMPLE_VALID,1};assert(hall_tracking_event(&s,&p));
    const float boundary=s.observer.boundary_rad;
    p=(PositionSample){0,11000,POSITION_SAMPLE_VALID|POSITION_SAMPLE_REPRIME,2};assert(hall_tracking_event(&s,&p));
    assert(fabsf(s.observer.boundary_rad-boundary)<1e-6f && fabsf(s.observer.velocity_rad_s)<.01f);
    p.count=1;assert(!hall_tracking_event(&s,&p) && s.observer.flags==TRACKING_ERROR);
    // Count rollover is independent from microsecond timestamp rollover.
    assert(hall_tracking_init(&s,&g,&c,UINT32_MAX,0));
    p=(PositionSample){0,83333,POSITION_SAMPLE_VALID,UINT32_MAX};assert(hall_tracking_event(&s,&p));
    p=(PositionSample){1,166666,POSITION_SAMPLE_VALID,0};assert(hall_tracking_event(&s,&p));
    assert(s.unwrapped_count==1 && s.observer.corrections==2);
    p=(PositionSample){2,170000,POSITION_SAMPLE_OVERRUN,1};assert(!hall_tracking_event(&s,&p));
    assert(s.observer.flags==TRACKING_ERROR);
    c.bandwidth_hz=NAN;assert(!hall_tracking_init(&s,&g,&c,0,0));
    if(trace)fclose(trace);
    puts("PASS: known-motion tracking, calibrated sectors, timing jitter, dither/reversal, fresh event identity, smooth aging, wrap and ordered late captures");
}
