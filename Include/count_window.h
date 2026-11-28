#pragma once
#include <stdbool.h>
#include <stdint.h>

// Extracted from encoder.c's rolling count-difference filter. O(1) per sample.
#define COUNT_WINDOW_CAPACITY 32u
typedef struct {
    int32_t values[COUNT_WINDOW_CAPACITY];
    int64_t sum;
    uint32_t index, length, filled;
} CountWindow;
bool count_window_init(CountWindow *window, uint32_t length);
int64_t count_window_push(CountWindow *window, int32_t value);
