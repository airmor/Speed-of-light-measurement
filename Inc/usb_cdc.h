#ifndef LIGHT_USB_CDC_H
#define LIGHT_USB_CDC_H
#include <stdint.h>
void CDC_Init(void);
void CDC_SendByte(uint8_t byte);
uint16_t CDC_GetLine(char *buf, uint16_t capacity);
#endif
