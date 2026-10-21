/**
 * @file    delay.c
 * @brief   SysTick-based delay and timing driver for STM32F103C8T6
 * @note    SysTick: HCLK/8 = 9MHz, reload = 9000-1 → 1ms interrupt
 *          Provides millis() for non-blocking timing
 */
#include "delay.h"

static volatile uint32_t systick_ms = 0;
static uint8_t  fac_us = 0;   /* ticks per us for busy loop */

void Delay_Init(void)
{
    /* fac_us for busy-loop us delay: ~9 cycles/us at 72MHz */
    fac_us = SystemCoreClock / 8000000;  /* 9 */

    /* SysTick: 1ms interrupt, clk source = HCLK/8 = 9MHz */
    SysTick_Config(SystemCoreClock / 8000);  /* 9000 ticks → 1ms */
}

uint32_t millis(void)
{
    return systick_ms;
}

void SysTick_Handler(void)
{
    systick_ms++;
}

void Delay_us(uint32_t us)
{
    /* Busy loop: each iteration ≈ 1/9 us */
    uint32_t count = us * fac_us;
    while (count--) {
        __NOP();
    }
}

void Delay_ms(uint32_t ms)
{
    /* Use millis() for interrupt-safe delay */
    uint32_t start = millis();
    while ((millis() - start) < ms);
}

void Delay_s(uint32_t s)
{
    while (s--) {
        Delay_ms(1000);
    }
}
