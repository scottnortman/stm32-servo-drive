#include "position_feedback.h"
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>

#define TWO_PI 6.2831853071795864769f
static PositionFeedbackConfig config(uint32_t resolution,uint32_t modulus)
{
    return (PositionFeedbackConfig){.counts_per_turn=resolution,.counter_modulus=modulus,
        .maximum_age_us=250000,.window_samples=4,.direction=1,.maximum_speed_rad_s=100};
}
static void sample(PositionFeedback *s,uint32_t count,uint32_t time,uint32_t now)
{PositionSample p={count,time,POSITION_SAMPLE_VALID,time};position_feedback_update(s,&p,now);}
static bool valid(PositionFeedback *s)
{return (s->estimate.flags&FEEDBACK_VELOCITY_VALID)!=0;}
static void near(float a,float b,float tolerance) {assert(fabsf(a-b)<tolerance);}
static PositionMailbox mailbox;
static atomic_bool done;
static PositionEventQueue event_queue;
static void *event_producer(void *unused)
{
    (void)unused;
    for(uint32_t n=1;n<=50000;++n) {
        const PositionSample p={n,n*7,POSITION_SAMPLE_VALID,n};
        while(!position_event_queue_push(&event_queue,&p)) {}
    }
    return 0;
}
static void event_queue_checks(void)
{
    position_event_queue_init(&event_queue);PositionSample p;
    atomic_store(&event_queue.head,UINT32_MAX-7u);atomic_store(&event_queue.tail,UINT32_MAX-7u);
    for(unsigned n=0;n<16;++n) {p=(PositionSample){n,n,1,n};assert(position_event_queue_push(&event_queue,&p));}
    assert(!position_event_queue_push(&event_queue,&p));
    for(unsigned n=0;n<16;++n)assert(position_event_queue_pop(&event_queue,&p) && p.count==n);
    assert(!position_event_queue_pop(&event_queue,&p));
    position_event_queue_init(&event_queue);pthread_t thread;assert(!pthread_create(&thread,0,event_producer,0));
    for(uint32_t n=1;n<=50000;++n) {
        while(!position_event_queue_pop(&event_queue,&p)) {}
        assert(p.count==n && p.captured_us==n*7 && p.sequence==n);
    }
    assert(!pthread_join(thread,0));
}
static void *producer(void *unused)
{
    (void)unused;
    for(uint32_t n=1;n<100000;++n) {
        PositionSample p={n,n*3,POSITION_SAMPLE_VALID,0};position_mailbox_publish(&mailbox,&p);
    }
    atomic_store(&done,true);return 0;
}
static void mailbox_checks(void)
{
    position_mailbox_init(&mailbox);PositionSample p;
    assert(!position_mailbox_read(&mailbox,&p));
    PositionSample a={12,34,POSITION_SAMPLE_VALID,0};position_mailbox_publish(&mailbox,&a);
    assert(position_mailbox_read(&mailbox,&p) && p.count==12 && p.captured_us==34);
    atomic_store(&mailbox.sequence,3);assert(!position_mailbox_read(&mailbox,&p));
    atomic_store(&mailbox.sequence,UINT32_MAX-1);position_mailbox_publish(&mailbox,&a);
    assert(position_mailbox_read(&mailbox,&p) && p.sequence==0 && p.count==12);
    position_mailbox_init(&mailbox);atomic_init(&done,false);pthread_t thread;
    assert(!pthread_create(&thread,0,producer,0));
    while(!atomic_load(&done)) if(position_mailbox_read(&mailbox,&p)) assert(p.captured_us==p.count*3);
    assert(!pthread_join(thread,0));assert(position_mailbox_read(&mailbox,&p) && p.count==99999);
}
static bool bad_filter(void *ctx,const PositionEstimate *raw,float dt,float *out)
{(void)ctx;(void)raw;(void)dt;*out=NAN;return true;}
static bool read_order(void *ctx,PositionSample *p)
{*(unsigned*)ctx=1;*p=(PositionSample){0,100,POSITION_SAMPLE_VALID,1};return true;}
static uint32_t clock_order(void *ctx) {assert(*(unsigned*)ctx==1);return 101;}
int main(void)
{
    CountWindow w;assert(!count_window_init(&w,0));assert(!count_window_init(&w,33));
    assert(count_window_init(&w,20));
    for(int n=1;n<=40;++n) assert(count_window_push(&w,1)*20000/20==(n<20?n:20)*1000);
    for(int n=1;n<=20;++n) assert(count_window_push(&w,-1)*20000/20==(20-2*n)*1000);

    PositionFeedback s;PositionFeedbackConfig c=config(24,0);
    VelocityLowpass low={.time_constant_s=.05f};
    c.filter=(VelocityFilter){&low,velocity_lowpass_reset,velocity_lowpass_step};
    assert(position_feedback_init(&s,&c));sample(&s,0,1000,1010);assert(!valid(&s));
    for(uint32_t n=1;n<10;++n)sample(&s,n,1000+n*83333,1010+n*83333);
    assert(valid(&s));near(s.estimate.velocity_rad_s,3.1416052f,.0001f); // 30 RPM, irregular Hall-edge source.
    sample(&s,8,834330,834340);assert(valid(&s) && (s.estimate.flags&FEEDBACK_REVERSING));
    assert(s.estimate.velocity_rad_s<0);

    c=config(8192,0);assert(position_feedback_init(&s,&c));
    sample(&s,UINT32_MAX-1,UINT32_MAX-500,UINT32_MAX-490);
    sample(&s,1,499,509);assert(valid(&s));near(s.estimate.raw_velocity_rad_s,3*TWO_PI/8192/.001f,.0001f);
    near(s.estimate.position_rad,TWO_PI/8192,.00001f);

    c=config(4096,4096);c.direction=-1;assert(position_feedback_init(&s,&c));
    sample(&s,4090,0,0);sample(&s,6,10000,10010);assert(valid(&s));
    near(s.estimate.velocity_rad_s,-12*TWO_PI/4096/.01f,.0001f);
    near(s.estimate.position_rad,-4102*TWO_PI/4096,.0001f);
    sample(&s,6,10000,260001);assert(s.estimate.flags==FEEDBACK_STALE && !valid(&s));
    sample(&s,7,300000,300001);assert(!valid(&s));sample(&s,8,310000,310001);assert(valid(&s));
    sample(&s,9,309999,310001);assert(s.estimate.flags==FEEDBACK_TIME_ERROR);
    sample(&s,9,320000,319999);assert(s.estimate.flags==FEEDBACK_TIME_ERROR);
    sample(&s,4096,320000,320001);assert(s.estimate.flags==FEEDBACK_RANGE_ERROR);
    sample(&s,0,400000,400001);sample(&s,1,400000,400002);assert(s.estimate.flags==FEEDBACK_TIME_ERROR);
    sample(&s,0,500000,500001);sample(&s,2048,510000,510001);assert(s.estimate.flags==FEEDBACK_RANGE_ERROR);
    sample(&s,0,600000,600001);sample(&s,1,700000,700001);assert(s.estimate.flags==FEEDBACK_RANGE_ERROR); // Modulo sample could have missed whole turns.
    PositionSample bad={0,710000,POSITION_SAMPLE_OVERRUN,1};position_feedback_update(&s,&bad,710001);assert(s.estimate.flags==FEEDBACK_SOURCE_ERROR);

    c=config(24,0);c.maximum_age_us=100000;assert(position_feedback_init(&s,&c));
    sample(&s,0,0,0);sample(&s,1,80000,80000);assert(valid(&s));
    position_feedback_update(&s,0,180001);assert(s.estimate.flags==FEEDBACK_STALE && s.estimate.velocity_rad_s==0);
    sample(&s,2,300000,300000);assert(!valid(&s));sample(&s,3,380000,380000);assert(valid(&s));
    c.filter.step=bad_filter;assert(position_feedback_init(&s,&c));sample(&s,0,0,0);sample(&s,1,80000,80001);assert(s.estimate.flags==FEEDBACK_FILTER_ERROR);
    c=config(24,0);assert(position_feedback_init(&s,&c));unsigned order=0;
    PositionSource source={&order,read_order,clock_order};position_feedback_poll(&s,&source);assert(s.estimate.age_us==1);
    PositionFeedback reversal;PositionFeedbackConfig rc=config(24,0);assert(position_feedback_init(&reversal,&rc));
    sample(&reversal,0,0,0);sample(&reversal,1,83333,83333);
    PositionSample turn={.count=0,.captured_us=83433,.flags=POSITION_SAMPLE_VALID|POSITION_SAMPLE_REPRIME};
    position_feedback_update(&reversal,&turn,83433);assert(reversal.estimate.flags==FEEDBACK_POSITION_VALID);
    VelocityLowpass kept={.time_constant_s=.05f,.value=1.25f,.primed=true};
    reversal.config.filter=(VelocityFilter){&kept,velocity_lowpass_reset,velocity_lowpass_step};
    for(unsigned n=1;n<=50;++n)position_feedback_update(&reversal,&turn,83433+n*1000);
    assert(kept.primed && kept.value==1.25f); // Cached REPRIME is not50 new resets.
    sample(&reversal,UINT32_MAX,166766,166766);assert(valid(&reversal) && reversal.estimate.raw_velocity_rad_s<0);
    mailbox_checks();event_queue_checks();
    puts("PASS: shared encoder window, Hall period velocity, quadrature/serial wrap, asynchronous timing, stale/error handling, filtering, bounded coherent mailbox");
}
