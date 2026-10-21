/**
 * @file    delay.h
 * @brief   SysTick-based delay and timing driver for STM32F103C8T6
 * @note    SysTick configured for 1ms interrupt (provides millis())
 *          Delay_us uses calibrated busy loop
 *          Delay_ms uses millis() polling (interrupt-safe)
 */
#ifndef __DELAY_H
#define __DELAY_H

#include "stm32f10x.h"

#ifdef __cplusplus
extern "C" {
#endif

void Delay_Init(void);
void Delay_us(uint32_t us);
void Delay_ms(uint32_t ms);
void Delay_s(uint32_t s);

/* Non-blocking time functions */
uint32_t millis(void);    /* milliseconds since startup */
void     SysTick_Handler(void);  /* SysTick ISR (1ms tick) */

#ifdef __cplusplus
}
#endif

#endif /* __DELAY_H */
