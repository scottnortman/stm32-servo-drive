#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef enum { CONSOLE_HELP,CONSOLE_STATUS,CONSOLE_DTEST,CONSOLE_START,CONSOLE_STOP } BenchConsoleOp;
typedef struct { BenchConsoleOp op; float args[4]; } BenchConsoleCommand;
typedef void (*BenchConsoleHandler)(const BenchConsoleCommand *command,void *context);
// RX is ISR producer/foreground consumer; all parsing and replies are foreground.
void bench_console_rx(uint8_t byte,bool error);
void bench_console_poll(BenchConsoleHandler handler,void *context);
bool bench_console_tx(uint8_t *byte);
void bench_console_text(const char *text);
void bench_console_uint(uint32_t value);
extern volatile uint32_t g_console_rx_errors,g_console_tx_drops;
extern void (*bench_console_service)(void); // Optional nonblocking hardware TX pump.
