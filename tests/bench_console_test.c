#include "bench_console.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned calls;
static BenchConsoleCommand last;
static void command(const BenchConsoleCommand *c,void *ctx) {(void)ctx;last=*c;++calls;}
static void poll(void) {bench_console_poll(command,0);uint8_t b;while(bench_console_tx(&b)){};}
static void send(const char *s) {while(*s)bench_console_rx((uint8_t)*s++,false);for(unsigned i=0;i<8;++i)poll();}
int main(void)
{
    send("dtest 60 10 2 0.5\r\n");assert(calls==1 && last.op==CONSOLE_DTEST && last.args[3]==.5f);
    send("STA");assert(calls==1);send("RT\n");assert(calls==2 && last.op==CONSOLE_START);
    send("DTEST nan 1 2 0\nDTEST 60 1 2 0 junk\nARM\nSTART junk\nDTEST 1e2 1 1 0\n");assert(calls==2);
    send("DTEST 60 -1 2 0\nDTEST 60 1 2\nDTEST 60 1 2 0 1\n");assert(calls==2);
    for(unsigned i=0;i<100;++i)bench_console_rx('X',false);
    send("START\n");assert(calls==2);send("STOP\n");assert(calls==3 && last.op==CONSOLE_STOP);
    bench_console_rx('S',false);bench_console_rx('T',true);poll();
    send("ART\n");assert(calls==3);send("START\n");assert(calls==4);
    for(unsigned i=0;i<600;++i)bench_console_rx('X',false);
    poll();send("START\n");assert(calls==4);send("STATUS\n");assert(calls==5 && last.op==CONSOLE_STATUS);
    for(unsigned i=0;i<600;++i)bench_console_rx('X',false);
    bench_console_rx(3,false);poll();assert(calls==6 && last.op==CONSOLE_STOP);
    send("\nHELP\n");assert(calls==7 && last.op==CONSOLE_HELP);
    assert(g_console_rx_errors>0);
    puts("PASS: partial/CRLF commands, malformed values, bounded frames, UART/overflow recovery, urgent Ctrl-C");
}
