/**
 * @file    stm32f10x_it.c
 * @brief   Interrupt handlers
 * @note    SysTick_Handler is defined in delay.c (provides millis())
 *          USART1_IRQHandler dispatches to UART driver
 */
#include "stm32f10x_it.h"
#include "uart.h"

void NMI_Handler(void)        { while (1); }
void HardFault_Handler(void)  { while (1); }
void MemManage_Handler(void)  { while (1); }
void BusFault_Handler(void)   { while (1); }
void UsageFault_Handler(void) { while (1); }
void SVC_Handler(void)        {}
void DebugMon_Handler(void)   {}
void PendSV_Handler(void)     {}

/**
 * @brief  USART1 global interrupt handler
 *         Dispatches to UART RX handler
 */
void USART1_IRQHandler(void)
{
    UART_RxHandler();
}
