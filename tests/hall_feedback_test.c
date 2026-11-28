#include "hall_feedback.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    HallFeedback h;PositionSample p;
    const uint32_t sequence[]={6,4,5,1,3,2};
    hall_feedback_init(&h,6,0);assert(hall_feedback_read(&h,&p));
    assert(p.flags==POSITION_SAMPLE_DISCONTINUITY);
    for(unsigned i=1;i<=24;++i) {
        hall_feedback_capture(&h,sequence[i%6],i*83333u,false);
        assert(hall_feedback_pop(&h,&p) && p.sequence==i && p.count==i);
    }
    assert(h.transitions==24 && h.count==24 && h.errors==0);
    assert(hall_feedback_read(&h,&p) && p.flags==POSITION_SAMPLE_VALID && p.count==24);
    for(unsigned i=24;i>0;--i) {
        hall_feedback_capture(&h,sequence[(i-1)%6],(49-i)*83333u,false);
        assert(hall_feedback_pop(&h,&p));
        if(i==24) {assert(hall_feedback_read(&h,&p));assert(p.flags&POSITION_SAMPLE_REPRIME);}
    }
    assert(h.transitions==48 && h.count==0 && h.errors==0);
    hall_feedback_capture(&h,4,5000000,true);assert(h.errors==1);
    hall_feedback_capture(&h,5,5100000,false);
    assert(hall_feedback_read(&h,&p) && p.flags==POSITION_SAMPLE_DISCONTINUITY);
    hall_feedback_init(&h,6,0);hall_feedback_capture(&h,1,1000,false);assert(h.errors==1);
    hall_feedback_init(&h,6,0);hall_feedback_capture(&h,6,1000,false);assert(h.errors==1);
    hall_feedback_init(&h,0,0);hall_feedback_capture(&h,6,1000,false);assert(h.errors==1);
    hall_feedback_init(&h,6,0);hall_feedback_capture(&h,7,1000,false);assert(h.errors==1);
    assert(hall_capture_extend(0x120000,0xfff0,true)==0x12fff0);
    assert(hall_capture_extend(0x120000,0x10,true)==0x130010);
    assert(hall_capture_extend(0xffff0000,0x10,true)==0x10);
    assert(hall_capture_extend(0x120000,0x10,false)==0x120010);
    hall_feedback_init(&h,6,0);
    for(unsigned i=1;i<=POSITION_EVENT_CAPACITY;++i) hall_feedback_capture(&h,sequence[i%6],i*1000,false);
    assert(h.errors==0);
    hall_feedback_capture(&h,sequence[(POSITION_EVENT_CAPACITY+1)%6],17000,false);
    assert(h.errors==1 && hall_feedback_read(&h,&p) && p.flags==POSITION_SAMPLE_DISCONTINUITY);
    for(unsigned i=1;i<=POSITION_EVENT_CAPACITY;++i) assert(hall_feedback_pop(&h,&p) && p.sequence==i);
    assert(!hall_feedback_pop(&h,&p)); // Full queue preserved its unread events.
    puts("PASS: measured Hall sequence, 24 counts/turn, reversal, latched invalid/duplicate/overcapture, capture epoch wrap");
}
