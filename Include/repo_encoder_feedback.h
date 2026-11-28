#pragma once

#include <stdint.h>

// Diagnostic acquisition only. Hall remains the bench control source.
void repo_encoder_feedback_init(void);
void repo_encoder_feedback_poll(uint32_t now_ms);
