/**
 * @file    uart.h
 * @brief   UART driver for STM32F103C8T6 (USART1)
 * @note    TX = PA9, RX = PA10
 *          Default: 115200 baud, 8N1
 *          Used for data output to PC and command input
 */
#ifndef __UART_H
#define __UART_H

#include "stm32f10x.h"

/* UART buffer sizes */
#define UART_RX_BUF_SIZE  128

void UART_Init(uint32_t baudrate);
void UART_SendByte(uint8_t byte);
void UART_SendString(const char *str);
uint8_t UART_ReadByte(uint8_t *byte);

/* printf-like formatted output */
void UART_Printf(const char *fmt, ...);

/* Line-based RX: returns 1 if a complete line is available */
uint8_t UART_HasLine(void);

/* Get the received line (copies to buf, returns length) */
uint16_t UART_GetLine(char *buf, uint16_t maxlen);

/* RX interrupt handler (called from stm32f10x_it.c) */
void UART_RxHandler(void);

#endif /* __UART_H */
