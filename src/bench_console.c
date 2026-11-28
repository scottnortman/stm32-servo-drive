#include "bench_console.h"
#include <stdatomic.h>
#include <string.h>
enum { RX_SIZE=512,TX_SIZE=512,LINE_SIZE=96 };
static uint8_t rx[RX_SIZE],tx[TX_SIZE];
static _Atomic uint32_t head,tail,rx_error,urgent_stop;
static uint32_t tx_head,tx_tail,seen_error,line_size;
static char line[LINE_SIZE];
static bool discard;
volatile uint32_t g_console_rx_errors,g_console_tx_drops;
void (*bench_console_service)(void);
void bench_console_rx(uint8_t byte,bool error)
{
    if(byte==3 && !error)atomic_store_explicit(&urgent_stop,1,memory_order_release);
    const uint32_t h=atomic_load_explicit(&head,memory_order_relaxed);
    const uint32_t t=atomic_load_explicit(&tail,memory_order_acquire);
    if(error || h-t==RX_SIZE) {
        ++g_console_rx_errors;atomic_fetch_add_explicit(&rx_error,1,memory_order_release);return;
    }
    rx[h&(RX_SIZE-1u)]=byte;atomic_store_explicit(&head,h+1,memory_order_release);
}
bool bench_console_tx(uint8_t *byte)
{
    if(tx_tail==tx_head)return false;
    *byte=tx[tx_tail++&(TX_SIZE-1u)];return true;
}
void bench_console_text(const char *text)
{
    const unsigned n=strlen(text);
    if(n>TX_SIZE-(tx_head-tx_tail)) {++g_console_tx_drops;return;}
    for(unsigned i=0;i<n;++i)tx[tx_head++&(TX_SIZE-1u)]=(uint8_t)text[i];
}
void bench_console_uint(uint32_t value)
{
    char digits[11];unsigned n=0;
    do {digits[n++]=(char)('0'+value%10);value/=10;}while(value);
    while(n) {char s[2]={digits[--n],0};bench_console_text(s);}
}
static bool number(char **cursor,float *value)
{
    char *p=*cursor;while(*p==' ' || *p=='\t')++p;
    bool digit=false;float v=0,scale=1;
    while(*p>='0' && *p<='9') {digit=true;v=v*10+(*p++-'0');if(v>100000)return false;}
    if(*p=='.') {++p;while(*p>='0' && *p<='9') {digit=true;scale*=.1f;v+=(*p++-'0')*scale;}}
    if(!digit || (*p && *p!=' ' && *p!='\t'))return false;
    *cursor=p;*value=v;return true;
}
static bool parse(BenchConsoleCommand *c)
{
    char *p=line;while(*p==' ' || *p=='\t')++p;
    char *name=p;while(*p && *p!=' ' && *p!='\t')++p;
    if(*p)*p++=0;
    if(!strcmp(name,"HELP"))c->op=CONSOLE_HELP;
    else if(!strcmp(name,"STATUS"))c->op=CONSOLE_STATUS;
    else if(!strcmp(name,"START"))c->op=CONSOLE_START;
    else if(!strcmp(name,"STOP"))c->op=CONSOLE_STOP;
    else if(!strcmp(name,"DTEST")) {
        c->op=CONSOLE_DTEST;
        for(unsigned i=0;i<4;++i)if(!number(&p,&c->args[i]))return false;
    } else return false;
    while(*p==' ' || *p=='\t')++p;
    return !*p;
}
void bench_console_poll(BenchConsoleHandler handler,void *context)
{
    if(bench_console_service)bench_console_service();
    if(atomic_exchange_explicit(&urgent_stop,0,memory_order_acq_rel)) {
        const BenchConsoleCommand stop={.op=CONSOLE_STOP};handler(&stop,context);
        line_size=0;discard=true;
        atomic_store_explicit(&tail,atomic_load_explicit(&head,memory_order_acquire),memory_order_release);
        seen_error=atomic_load_explicit(&rx_error,memory_order_acquire);
        return;
    }
    const uint32_t errors=atomic_load_explicit(&rx_error,memory_order_acquire);
    if(errors!=seen_error) {
        seen_error=errors;line_size=0;discard=true;
        atomic_store_explicit(&tail,atomic_load_explicit(&head,memory_order_acquire),memory_order_release);
        bench_console_text("ERR RX; resend after newline\r\n");return;
    }
    // Fixed work per call, at most one command. A full terminal cannot monopolize control service.
    if(tx_head-tx_tail>TX_SIZE-256)return;
    for(unsigned work=0;work<32;++work) {
        const uint32_t t=atomic_load_explicit(&tail,memory_order_relaxed);
        if(t==atomic_load_explicit(&head,memory_order_acquire))break;
        uint8_t b=rx[t&(RX_SIZE-1u)];atomic_store_explicit(&tail,t+1,memory_order_release);
        if(b=='\r' || b=='\n') {
            if(discard) {discard=false;line_size=0;continue;}
            if(!line_size)continue;
            line[line_size]=0;BenchConsoleCommand c={0};
            const bool valid=parse(&c);line_size=0;
            if(atomic_load_explicit(&rx_error,memory_order_acquire)!=seen_error) {
                discard=true;break;
            }
            if(valid)handler(&c,context);else bench_console_text("ERR command; HELP\r\n");
            break;
        }
        if(discard)continue;
        if(b<32 || b>126 || line_size==LINE_SIZE-1) {
            discard=true;line_size=0;bench_console_text("ERR line\r\n");continue;
        }
        if(b>='a' && b<='z')b-=32;
        line[line_size++]=(char)b;
    }
}
