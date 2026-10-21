/**
 * @file    uart.c
 * @brief   UART driver for STM32F103C8T6 (USART1)
 * @note    TX = PA9, RX = PA10
 *          Uses interrupt-based RX with ring buffer for line parsing
 *          Uses blocking TX (sufficient for data output)
 */
#include "uart.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

/* ---- Ring buffer for RX ---- */
static volatile char    rx_buf[UART_RX_BUF_SIZE];
static volatile uint16_t rx_head = 0;
static volatile uint16_t rx_tail = 0;
static volatile uint8_t  rx_line_ready = 0;

void UART_Init(uint32_t baudrate)
{
    GPIO_InitTypeDef  GPIO_InitStruct;
    USART_InitTypeDef USART_InitStruct;
    NVIC_InitTypeDef  NVIC_InitStruct;

    /* Enable clocks */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

    /* PA9 = TX (alternate function push-pull) */
    GPIO_InitStruct.GPIO_Pin   = GPIO_Pin_9;
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* PA10 = RX (input floating) */
    GPIO_InitStruct.GPIO_Pin   = GPIO_Pin_10;
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* USART configuration */
    USART_InitStruct.USART_BaudRate            = baudrate;
    USART_InitStruct.USART_WordLength           = USART_WordLength_8b;
    USART_InitStruct.USART_StopBits             = USART_StopBits_1;
    USART_InitStruct.USART_Parity               = USART_Parity_No;
    USART_InitStruct.USART_Mode                 = USART_Mode_Rx | USART_Mode_Tx;
    USART_InitStruct.USART_HardwareFlowControl  = USART_HardwareFlowControl_None;
    USART_Init(USART1, &USART_InitStruct);

    /* Enable USART */
    USART_Cmd(USART1, ENABLE);

    /* Enable RX interrupt */
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);

    /* NVIC configuration for USART1 */
    NVIC_InitStruct.NVIC_IRQChannel                   = USART1_IRQn;
    NVIC_InitStruct.NVIC_IRQChannelPreemptionPriority  = 1;
    NVIC_InitStruct.NVIC_IRQChannelSubPriority         = 1;
    NVIC_InitStruct.NVIC_IRQChannelCmd                 = ENABLE;
    NVIC_Init(&NVIC_InitStruct);

    rx_head = 0;
    rx_tail = 0;
    rx_line_ready = 0;
}

void UART_SendByte(uint8_t byte)
{
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET);
    USART_SendData(USART1, byte);
}

void UART_SendString(const char *str)
{
    while (*str) {
        UART_SendByte((uint8_t)*str++);
    }
}

/**
 * @brief  Formatted output (like printf)
 * @note   Uses a local buffer (max 256 chars)
 *         Supports: %d, %u, %x, %s, %c, %f (limited)
 */
void UART_Printf(const char *fmt, ...)
{
    char    buf[256];
    int     len;
    va_list args;

    va_start(args, fmt);
    len = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    if (len > 0) {
        UART_SendString(buf);
    }
}

uint8_t UART_ReadByte(uint8_t *byte)
{
    if (rx_head == rx_tail) return 0;  /* empty */
    *byte = rx_buf[rx_tail];
    rx_tail = (rx_tail + 1) % UART_RX_BUF_SIZE;
    return 1;
}

uint8_t UART_HasLine(void)
{
    return rx_line_ready;
}

uint16_t UART_GetLine(char *buf, uint16_t maxlen)
{
    uint16_t len = 0;

    if (!rx_line_ready) return 0;
    rx_line_ready = 0;

    while (rx_head != rx_tail && len < maxlen - 1) {
        char c = rx_buf[rx_tail];
        rx_tail = (rx_tail + 1) % UART_RX_BUF_SIZE;
        if (c == '\n' || c == '\r') break;
        buf[len++] = c;
    }
    buf[len] = '\0';
    return len;
}

void UART_RxHandler(void)
{
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET) {
        char c = (char)USART_ReceiveData(USART1);

        /* Store in ring buffer */
        uint16_t next = (rx_head + 1) % UART_RX_BUF_SIZE;
        if (next != rx_tail) {  /* buffer not full */
            rx_buf[rx_head] = c;
            rx_head = next;
        }

        /* Check for end of line */
        if (c == '\n' || c == '\r') {
            rx_line_ready = 1;
        }

        USART_ClearITPendingBit(USART1, USART_IT_RXNE);
    }
}
