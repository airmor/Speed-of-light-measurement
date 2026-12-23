/**
 * @file    stm32f10x_it.c
 * @brief   Interrupt handlers
 * @note    SysTick_Handler is defined in delay.c (provides millis())
 *          USB_LP_CAN_RX0_IRQHandler is defined in usb_cdc.c
 */
#include "stm32f10x_it.h"


void NMI_Handler(void)        { while (1); }
void HardFault_Handler(void)  { while (1); }
void MemManage_Handler(void)  { while (1); }
void BusFault_Handler(void)   { while (1); }
void UsageFault_Handler(void) { while (1); }
void SVC_Handler(void)        {}
void DebugMon_Handler(void)   {}
void PendSV_Handler(void)     {}
