#include "repo_tune_link.h"
#include "repo_tune_mcuviewer.h"
#include "hall_capture_stm32.h"
#include "hall_feedback.h"
#include "tune_gain_store.h"
#include "stm32f4xx.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

TestDwt test_dwt;TestGpio test_gpiob,test_gpioc;TestTim test_tim1;
static uint32_t stored[TUNE_GAIN_FLASH_WORDS],now,rearms;
static HallFeedback hall;
extern volatile float g_feedback_rpm;
extern volatile uint32_t g_feedback_flags;
static uint32_t nv_read(uint32_t i) {return stored[i];}
static bool nv_write(uint32_t i,uint32_t v) {stored[i]&=v;return true;}
const TuneGainFlash *tune_gain_stm32_flash(void)
{static const TuneGainFlash f={nv_read,nv_write};return &f;}
static uint32_t clock_us(void *ctx) {(void)ctx;return now;}
PositionSource hall_capture_stm32_source(void)
{return (PositionSource){&hall,hall_feedback_read,clock_us};}
bool hall_capture_stm32_pop(PositionSample *p) {return hall_feedback_pop(&hall,p);}
void hall_capture_stm32_rearm(void) {++rearms;hall_feedback_init(&hall,6,now);}
void hall_capture_stm32_qualified(uint32_t state) {hall_feedback_capture(&hall,state,now,false);}
static void poll(bool armed) {repo_tune_poll(now/1000,armed,0,0);}
int main(void)
{
    memset(stored,0xff,sizeof(stored));hall_feedback_init(&hall,6,0);
    assert(tune_gain_save(tune_gain_stm32_flash(),1,2500)==TUNE_GAIN_SAVED);
    repo_tune_init();assert(g_tune_interface_version==0x10010 && g_tune_nv_status==TUNE_GAIN_LOADED);
    g_tune_mode=TUNE_D_RECIPROCAL;g_tune_axis=0;g_tune_duration=6;
    g_tune_amplitude=2.5f;g_tune_voltage_limit=1.9f;
    ++g_tune_apply_seq;poll(false);assert(g_tune_result==0 && rearms==1);
    ++g_tune_start_seq;poll(false);assert(!repo_tune_take_start());
    poll(true);assert(!repo_tune_take_start());
    ++g_tune_start_seq;poll(true);assert(repo_tune_take_start());
    ++g_tune_apply_seq;poll(true);assert(g_tune_result==2 && rearms==1);
    const float phase[3]={0};float vd,vq;
    for(unsigned i=0;i<120001;++i) repo_tune_control_tick(i,2.5f,0,phase,&vd,&vq);
    poll(true);assert(repo_tune_take_stop());repo_tune_disarm();poll(false);
    g_tune_duration=0;++g_tune_apply_seq;poll(false);assert(g_tune_result==1 && rearms==1);
    g_tune_duration=6;g_tune_amplitude=6;++g_tune_apply_seq;poll(false);assert(g_tune_result==1);
    g_tune_amplitude=2.5f;++g_tune_apply_seq;poll(false);assert(g_tune_result==0 && rearms==2);
    ++g_tune_nv_save_seq;poll(false);assert(g_tune_nv_status==TUNE_GAIN_REJECTED);
    float kp,ki;assert(tune_gain_load(tune_gain_stm32_flash(),&kp,&ki)==TUNE_GAIN_LOADED && kp==1 && ki==2500);
    now=83333;hall_feedback_capture(&hall,4,now,false);poll(false);
    assert(!(g_feedback_flags&FEEDBACK_VELOCITY_VALID));
    now=166666;hall_feedback_capture(&hall,5,now,false);poll(false);
    assert(g_feedback_flags&FEEDBACK_VELOCITY_VALID);assert(fabsf(g_feedback_rpm-30)<0.001f);
    now=500000;poll(false);assert(g_feedback_flags==FEEDBACK_STALE && g_feedback_rpm==0);
    puts("PASS: commissioning USER/NV/stop gates, bounded-only profile, disarmed capture reset, immutable saved gains, live Hall speed and stale telemetry");
}
