#include "hall_capture_stm32.h"
#include "hall_feedback.h"
#include "hall_inputs.h"

static HallFeedback hall;
static volatile uint32_t epoch_us;
volatile uint32_t g_hall_capture_edges,g_hall_capture_errors;
volatile uint32_t g_hall_capture_irq_max_cycles,g_hall_clock_irq_max_cycles;

static uint32_t now_us(void *context)
{
    (void)context;
    for(unsigned attempt=0;attempt<2;++attempt) {
        const uint32_t epoch=epoch_us;
        const uint32_t before=TIM4->SR;
        const uint16_t count=(uint16_t)TIM4->CNT;
        const uint32_t after=TIM4->SR;
        if(epoch==epoch_us && ((before^after)&TIM_SR_UIF)==0u)
            return epoch+count+((after&TIM_SR_UIF)?0x10000u:0u);
    }
    return epoch_us+(uint16_t)TIM4->CNT;
}
void hall_capture_stm32_init(void)
{
    RCC->APB1ENR|=RCC_APB1ENR_TIM4EN;
    TIM4->CR1=0;TIM4->DIER=0;
    hall_inputs_init();
    // Preserve GPIO input mode/pulls from the validated bench. Hardware input
    // capture admitted PWM-related pulses; use its proven three-sample Hall
    // qualifier instead. TIM4 is only the shared free-running timestamp clock.
    TIM4->PSC=99u;TIM4->ARR=0xffffu;TIM4->CNT=0;
    TIM4->CR2=0;TIM4->SMCR=0;TIM4->CCMR1=0;TIM4->CCMR2=0;TIM4->CCER=0;
    TIM4->EGR=TIM_EGR_UG;TIM4->SR=0;epoch_us=0;
    hall_feedback_init(&hall,hall_inputs_read(),0);
    NVIC_SetPriority(TIM4_IRQn,1u);NVIC_ClearPendingIRQ(TIM4_IRQn);
    TIM4->DIER=TIM_DIER_UIE;
    NVIC_EnableIRQ(TIM4_IRQn);TIM4->CR1=TIM_CR1_CEN;
}
void TIM4_IRQHandler(void)
{
    const uint32_t began=DWT->CYCCNT;
    const uint32_t status=TIM4->SR;
    if(status&TIM_SR_UIF) epoch_us+=0x10000u;
    TIM4->SR=~(status&TIM_SR_UIF);
    const uint32_t cycles=DWT->CYCCNT-began;
    if(cycles>g_hall_clock_irq_max_cycles) g_hall_clock_irq_max_cycles=cycles;
}
void hall_capture_stm32_qualified(uint32_t state)
{
    const uint32_t began=DWT->CYCCNT;
    // Qualifier also reports its initial level. That is not a second edge.
    if(hall.initialized && !hall.transitions && !hall.errors && state==hall.state) return;
    hall_feedback_capture(&hall,state,now_us(0),false);
    g_hall_capture_edges=hall.transitions;g_hall_capture_errors=hall.errors;
    const uint32_t cycles=DWT->CYCCNT-began;
    if(cycles>g_hall_capture_irq_max_cycles) g_hall_capture_irq_max_cycles=cycles;
}
bool hall_capture_stm32_config_ok(void)
{
    return (GPIOB->MODER&HALL_GPIO_MASK)==0u &&
        (GPIOB->PUPDR&HALL_GPIO_MASK)==HALL_GPIO_PULLUPS &&
        TIM4->PSC==99u && TIM4->ARR==0xffffu && TIM4->CR2==0u &&
        TIM4->CCMR1==0u && TIM4->CCER==0u &&
        TIM4->DIER==TIM_DIER_UIE && TIM4->CR1==TIM_CR1_CEN;
}
PositionSource hall_capture_stm32_source(void)
{return (PositionSource){&hall,hall_feedback_read,now_us};}
bool hall_capture_stm32_pop(PositionSample *sample)
{return hall_feedback_pop(&hall,sample);}
void hall_capture_stm32_rearm(void)
{
    // Producer is the current IRQ. Foreground resets it only at zero drive,
    // under a short integer-only critical section, never around estimation.
    const uint32_t mask=__get_PRIMASK();__disable_irq();
    hall_feedback_init(&hall,hall_inputs_read(),now_us(0));
    g_hall_capture_edges=g_hall_capture_errors=0;
    __set_PRIMASK(mask);
}
