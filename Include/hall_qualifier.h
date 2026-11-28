#pragma once
#include <stdbool.h>
#include <stdint.h>

// Extracted unchanged from the bench's proven 20 kHz Hall observer. Accept
// three consecutive equal samples (100..150 us), including the initial state.
typedef struct { uint32_t candidate, count, state; bool ready; } HallQualifier;
static inline bool hall_qualifier_step(HallQualifier *q,uint32_t raw)
{
    if(raw!=q->candidate) {q->candidate=raw;q->count=1u;}
    else if(q->count<3u) ++q->count;
    if(q->count<3u || (q->ready && raw==q->state)) return false;
    q->state=raw;q->ready=true;return true;
}
