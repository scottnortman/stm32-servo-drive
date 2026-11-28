#include "count_window.h"

bool count_window_init(CountWindow *window, uint32_t length)
{
    if (!window || !length || length>COUNT_WINDOW_CAPACITY) return false;
    *window=(CountWindow){0};window->length=length;
    return true;
}
int64_t count_window_push(CountWindow *window, int32_t value)
{
    window->sum-=window->values[window->index];
    window->values[window->index]=value;window->sum+=value;
    if (++window->index==window->length) window->index=0;
    if (window->filled<window->length) ++window->filled;
    return window->sum;
}
