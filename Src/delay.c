/**
 * @file    delay.c
 * @brief   SysTick-based delay and timing driver for STM32F103C8T6
 * @note    SysTick clock source = HCLK = 72MHz (SysTick_Config default),
 *          reload = 72000-1 → 1ms interrupt.
 *          Provides millis() for non-blocking timing
 */
#include "delay.h"

static volatile uint32_t systick_ms = 0;
static uint8_t  fac_us = 0;   /* loop iterations per us for busy loop */

void Delay_Init(void)
{
    /* fac_us for busy-loop us delay: ~9 loop iterations/us at 72MHz
       (each iteration ~3 cycles: subs + branch + NOP) */
    fac_us = SystemCoreClock / 3000000;  /* 24 iterations per us */

    /* SysTick: 1ms interrupt, clk source = HCLK = 72MHz */
    SysTick_Config(SystemCoreClock / 1000);  /* 72000 ticks → 1ms */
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
