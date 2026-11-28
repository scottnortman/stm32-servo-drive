#include "hall_feedback.h"

static int sector(uint32_t state)
{
    static const int8_t index[8]={-1,3,5,4,1,2,0,-1};
    return state<8u ? index[state] : -1;
}
static void publish(HallFeedback *h, uint32_t time, uint32_t flags)
{
    const PositionSample p={.count=h->count,.captured_us=time,.flags=flags};
    position_mailbox_publish(&h->mailbox,&p);
}
void hall_feedback_init(HallFeedback *h,uint32_t state,uint32_t time)
{
    *h=(HallFeedback){0};position_mailbox_init(&h->mailbox);position_event_queue_init(&h->events);
    const int initial=sector(state);
    h->state=state;h->initialized=initial>=0;
    h->count=initial>=0 ? (uint32_t)initial : 0;
    // The initial level is useful for position, but dwell since boot is not an
    // edge period. Require two actual captures before producing velocity.
    publish(h,time,POSITION_SAMPLE_DISCONTINUITY);
}
void hall_feedback_capture(HallFeedback *h,uint32_t state,uint32_t time,bool overrun)
{
    const int before=sector(h->state),after=sector(state);
    if(overrun || after<0 || !h->initialized || state==h->state ||
       ((state^h->state)&((state^h->state)-1u))!=0u) {
        ++h->errors;h->state=state;
        publish(h,time,overrun ? POSITION_SAMPLE_OVERRUN : POSITION_SAMPLE_DISCONTINUITY);
        return;
    }
    const int delta=(after-before+6)%6;
    const int direction=delta==1?1:delta==5?-1:0;
    const bool reversed=h->direction && direction!=h->direction;
    if(delta==1) ++h->count;
    else if(delta==5) --h->count;
    else {++h->errors;publish(h,time,POSITION_SAMPLE_DISCONTINUITY);return;}
    h->state=state;h->direction=direction;++h->transitions;
    const PositionSample event={.count=h->count,.captured_us=time,
        .flags=POSITION_SAMPLE_VALID|(reversed?POSITION_SAMPLE_REPRIME:0u),.sequence=h->transitions};
    if(!position_event_queue_push(&h->events,&event)) ++h->errors;
    // Errors remain latched until a disarmed adapter reset; missing an edge
    // invalidates position and must never silently resume closed-loop drive.
    publish(h,time,h->errors ? POSITION_SAMPLE_DISCONTINUITY :
        POSITION_SAMPLE_VALID|(reversed?POSITION_SAMPLE_REPRIME:0u));
}
bool hall_feedback_read(void *context,PositionSample *sample)
{return position_mailbox_read(&((HallFeedback *)context)->mailbox,sample);}
bool hall_feedback_pop(void *context,PositionSample *sample)
{return position_event_queue_pop(&((HallFeedback *)context)->events,sample);}
uint32_t hall_capture_extend(uint32_t epoch,uint16_t captured,bool overflow)
{return epoch+(uint32_t)captured+((overflow && captured<0x8000u)?0x10000u:0u);}
