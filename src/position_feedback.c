#include "position_feedback.h"
#include <limits.h>
#include <math.h>
#include <stdlib.h>

#define TWO_PI_F 6.2831853071795864769f
#define MAILBOX_PRESENT (1u<<31)
_Static_assert(ATOMIC_INT_LOCK_FREE==2, "Feedback requires lock-free 32-bit atomics");

void position_mailbox_init(PositionMailbox *m)
{
    atomic_init(&m->sequence,0);atomic_init(&m->count,0);
    atomic_init(&m->captured_us,0);atomic_init(&m->flags,0);
}
void position_mailbox_publish(PositionMailbox *m,const PositionSample *s)
{
    const uint32_t seq=atomic_load_explicit(&m->sequence,memory_order_relaxed);
    // The first barrier prevents payload stores preceding the odd version.
    atomic_store_explicit(&m->sequence,seq+1u,memory_order_seq_cst);
    atomic_store_explicit(&m->count,s->count,memory_order_relaxed);
    atomic_store_explicit(&m->captured_us,s->captured_us,memory_order_relaxed);
    atomic_store_explicit(&m->flags,s->flags|MAILBOX_PRESENT,memory_order_relaxed);
    atomic_store_explicit(&m->sequence,seq+2u,memory_order_release);
}
bool position_mailbox_read(const PositionMailbox *m,PositionSample *s)
{
    for (unsigned attempt=0;attempt<2;++attempt) {
        const uint32_t a=atomic_load_explicit(&m->sequence,memory_order_acquire);
        if (a&1u) continue;
        PositionSample copy={atomic_load_explicit(&m->count,memory_order_relaxed),
            atomic_load_explicit(&m->captured_us,memory_order_relaxed),
            atomic_load_explicit(&m->flags,memory_order_relaxed),a};
        atomic_thread_fence(memory_order_acquire);
        if (a==atomic_load_explicit(&m->sequence,memory_order_relaxed) && (copy.flags&MAILBOX_PRESENT)) {
            copy.flags&=~MAILBOX_PRESENT;*s=copy;return true;
        }
    }
    return false;
}
void position_event_queue_init(PositionEventQueue *q)
{atomic_init(&q->head,0);atomic_init(&q->tail,0);}
bool position_event_queue_push(PositionEventQueue *q,const PositionSample *s)
{
    const uint32_t head=atomic_load_explicit(&q->head,memory_order_relaxed);
    const uint32_t tail=atomic_load_explicit(&q->tail,memory_order_acquire);
    if((uint32_t)(head-tail)>=POSITION_EVENT_CAPACITY) return false;
    q->samples[head%POSITION_EVENT_CAPACITY]=*s;
    atomic_store_explicit(&q->head,head+1u,memory_order_release);return true;
}
bool position_event_queue_pop(PositionEventQueue *q,PositionSample *s)
{
    const uint32_t tail=atomic_load_explicit(&q->tail,memory_order_relaxed);
    const uint32_t head=atomic_load_explicit(&q->head,memory_order_acquire);
    if(tail==head) return false;
    *s=q->samples[tail%POSITION_EVENT_CAPACITY];
    atomic_store_explicit(&q->tail,tail+1u,memory_order_release);return true;
}
static void clear_velocity(PositionFeedback *s)
{
    count_window_init(&s->counts,s->config.window_samples);
    count_window_init(&s->time_us,s->config.window_samples);
    s->estimate.raw_velocity_rad_s=s->estimate.velocity_rad_s=0;
    s->velocity_ready=false;s->last_direction=0;
    if (s->config.filter.reset) s->config.filter.reset(s->config.filter.context);
}
bool position_feedback_init(PositionFeedback *s,const PositionFeedbackConfig *c)
{
    if (!s || !c || !c->counts_per_turn || !c->maximum_age_us || c->maximum_age_us>INT32_MAX ||
        !c->window_samples || c->window_samples>COUNT_WINDOW_CAPACITY ||
        (c->direction!=1 && c->direction!=-1) || !isfinite(c->maximum_speed_rad_s) ||
        c->maximum_speed_rad_s<=0 || (c->counter_modulus && c->counter_modulus<2)) return false;
    *s=(PositionFeedback){0};s->config=*c;clear_velocity(s);return true;
}
static int64_t count_delta(uint32_t a,uint32_t b,uint32_t modulus)
{
    int64_t delta=(int64_t)a-(int64_t)b;
    const int64_t span=modulus ? modulus : INT64_C(4294967296);
    if (delta>span/2) delta-=span;
    if (delta< -span/2) delta+=span;
    return delta;
}
static void invalid(PositionFeedback *s,uint32_t flag)
{
    clear_velocity(s);s->estimate.flags=flag;s->primed=false;
}
void position_feedback_update(PositionFeedback *s,const PositionSample *p,uint32_t now)
{
    if (!p) {
        if (s->primed) {
            s->estimate.age_us=now-s->previous.captured_us;
            if (s->estimate.age_us>s->config.maximum_age_us) {
                clear_velocity(s);s->estimate.flags=FEEDBACK_STALE;
            }
        }
        return;
    }
    const uint32_t age=now-p->captured_us;
    s->estimate.age_us=age;s->estimate.captured_us=p->captured_us;s->estimate.raw_count=p->count;
    if (age>INT32_MAX) {invalid(s,FEEDBACK_TIME_ERROR);return;}
    if (!(p->flags&POSITION_SAMPLE_VALID) || (p->flags&(POSITION_SAMPLE_DISCONTINUITY|POSITION_SAMPLE_OVERRUN))) {
        invalid(s,FEEDBACK_SOURCE_ERROR);return;
    }
    if (s->config.counter_modulus && p->count>=s->config.counter_modulus) {
        invalid(s,FEEDBACK_RANGE_ERROR);return;
    }
    if (age>s->config.maximum_age_us) {
        if(!(s->estimate.flags&FEEDBACK_STALE)) invalid(s,FEEDBACK_STALE);
        return;
    }
    // A latest-value mailbox returns the same edge at every foreground poll.
    // REPRIME is an event, not an instruction to reset every tick until an edge.
    if(s->primed && p->captured_us==s->previous.captured_us && p->count==s->previous.count) return;
    if (!s->primed || (p->flags&POSITION_SAMPLE_REPRIME)) {
        if(s->primed) s->unwrapped+=count_delta(p->count,s->previous.count,s->config.counter_modulus);
        else s->unwrapped=s->config.counter_modulus ? p->count : count_delta(p->count,0,0);
        clear_velocity(s);
        s->previous=*p;s->primed=true;
        s->estimate=(PositionEstimate){.position_rad=(float)s->unwrapped*TWO_PI_F/(float)s->config.counts_per_turn*s->config.direction,
            .captured_us=p->captured_us,.age_us=age,.flags=FEEDBACK_POSITION_VALID,.raw_count=p->count};
        return;
    }
    const uint32_t elapsed=p->captured_us-s->previous.captured_us;
    if (!elapsed) {
        if (p->count!=s->previous.count) {invalid(s,FEEDBACK_TIME_ERROR);return;}
        s->estimate.age_us=age;return; // Duplicate frames cannot refresh acquisition time.
    }
    if (elapsed>INT32_MAX) {invalid(s,FEEDBACK_TIME_ERROR);return;}
    const double span=s->config.counter_modulus ? s->config.counter_modulus : 4294967296.0;
    const double maximum_travel=(double)s->config.maximum_speed_rad_s*(double)elapsed*0.000001*
        (double)s->config.counts_per_turn/(double)TWO_PI_F;
    if (maximum_travel>=span*0.5) {invalid(s,FEEDBACK_RANGE_ERROR);return;}
    int64_t delta=count_delta(p->count,s->previous.count,s->config.counter_modulus);
    if (delta>INT32_MAX || delta<INT32_MIN ||
        (s->config.counter_modulus && llabs(delta)*2==s->config.counter_modulus)) {
        invalid(s,FEEDBACK_RANGE_ERROR);return;
    }
    const float dt=(float)elapsed*0.000001f;
    const float instantaneous=(float)delta*TWO_PI_F/(float)s->config.counts_per_turn/dt;
    s->estimate.observed_velocity_rad_s=instantaneous*s->config.direction;
    if (!isfinite(instantaneous) || fabsf(instantaneous)>s->config.maximum_speed_rad_s) {
        invalid(s,FEEDBACK_RANGE_ERROR);return;
    }
    if (elapsed>s->config.maximum_age_us) {
        clear_velocity(s);s->unwrapped+=delta;s->previous=*p;
        s->estimate=(PositionEstimate){.position_rad=(float)s->unwrapped*TWO_PI_F/(float)s->config.counts_per_turn*s->config.direction,
            .captured_us=p->captured_us,.age_us=age,.flags=FEEDBACK_POSITION_VALID,.raw_count=p->count};
        return; // Require another fresh interval after a gap; never average across a stall.
    }
    const int direction=(delta>0)-(delta<0);
    const bool reversing=direction && s->last_direction && direction!=s->last_direction;
    if (reversing) clear_velocity(s);
    const int64_t total_count=count_window_push(&s->counts,(int32_t)delta);
    const int64_t total_us=count_window_push(&s->time_us,(int32_t)elapsed);
    s->unwrapped+=delta;s->previous=*p;
    s->estimate.position_rad=(float)s->unwrapped*TWO_PI_F/(float)s->config.counts_per_turn*s->config.direction;
    s->estimate.raw_count=p->count;s->estimate.captured_us=p->captured_us;s->estimate.age_us=age;
    s->estimate.flags=FEEDBACK_POSITION_VALID|FEEDBACK_VELOCITY_VALID|(reversing?FEEDBACK_REVERSING:0);
    s->estimate.raw_velocity_rad_s=(float)total_count/(float)total_us*1000000.0f*TWO_PI_F/(float)s->config.counts_per_turn*s->config.direction;
    s->estimate.velocity_rad_s=s->estimate.raw_velocity_rad_s;
    if (s->config.filter.step && (!s->config.filter.step(s->config.filter.context,&s->estimate,dt,&s->estimate.velocity_rad_s) ||
        !isfinite(s->estimate.velocity_rad_s) || fabsf(s->estimate.velocity_rad_s)>s->config.maximum_speed_rad_s)) {
        invalid(s,FEEDBACK_FILTER_ERROR);return;
    }
    s->velocity_ready=true;if (direction) s->last_direction=direction;
}
void position_feedback_poll(PositionFeedback *s,const PositionSource *source)
{
    PositionSample sample;
    const bool available=source->read_latest(source->context,&sample);
    // Read the clock AFTER the sample: an intervening capture cannot be future-dated.
    position_feedback_update(s,available?&sample:0,source->now_us(source->context));
}
void velocity_lowpass_reset(void *context)
{VelocityLowpass *s=context;s->value=0;s->primed=false;}
bool velocity_lowpass_step(void *context,const PositionEstimate *raw,float dt,float *velocity)
{
    VelocityLowpass *s=context;
    if (!isfinite(s->time_constant_s) || s->time_constant_s<0 || !isfinite(dt) || dt<=0) return false;
    if (!s->primed) {s->value=raw->raw_velocity_rad_s;s->primed=true;}
    else s->value+=(dt/(s->time_constant_s+dt))*(raw->raw_velocity_rad_s-s->value);
    *velocity=s->value;return isfinite(*velocity);
}
