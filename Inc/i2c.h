/**
 * @file    i2c.h
 * @brief   Software (bit-bang) I2C driver for STM32F103C8T6
 * @note    Software I2C is used instead of hardware I2C because the
 *          STM32F1 I2C peripheral has known errata issues.
 *          SCL = PB6, SDA = PB7 (open-drain, external pull-up required)
 */
#ifndef __I2C_H
#define __I2C_H

#include "stm32f10x.h"

#ifdef __cplusplus
extern "C" {
#endif

/* I2C pin definitions */
#define I2C_SCL_PORT     GPIOB
#define I2C_SCL_PIN      GPIO_Pin_6
#define I2C_SCL_RCC      RCC_APB2Periph_GPIOB

#define I2C_SDA_PORT     GPIOB
#define I2C_SDA_PIN      GPIO_Pin_7
#define I2C_SDA_RCC      RCC_APB2Periph_GPIOB

/* I2C return codes */
#define I2C_OK           0
#define I2C_ERR_NACK    1
#define I2C_ERR_TIMEOUT 2

void I2C_Init(void);
uint8_t I2C_Start(void);
void I2C_Stop(void);
uint8_t I2C_WaitAck(void);
void I2C_SendAck(void);
void I2C_SendNack(void);
void I2C_SendByte(uint8_t byte);
uint8_t I2C_ReadByte(uint8_t ack);

/* High-level read/write functions */
uint8_t I2C_WriteReg(uint8_t devAddr, uint8_t reg, uint8_t data);
uint8_t I2C_WriteMulti(uint8_t devAddr, uint8_t reg, uint8_t *data, uint16_t len);
uint8_t I2C_ReadReg(uint8_t devAddr, uint8_t reg, uint8_t *data);
uint8_t I2C_ReadMulti(uint8_t devAddr, uint8_t reg, uint8_t *data, uint16_t len);
uint8_t I2C_ReadReg16(uint8_t devAddr, uint8_t reg, uint16_t *data);
uint8_t I2C_ReadReg32(uint8_t devAddr, uint8_t reg, uint32_t *data);

/* ---- 16-bit register address versions (VL53L4CX) ---- */
/* Protocol: START, addr+W, regH, regL, [data...] / repeated-start read */
uint8_t I2C_WriteMulti16(uint8_t devAddr, uint16_t reg, uint8_t *data, uint16_t len);
uint8_t I2C_ReadMulti16(uint8_t devAddr, uint16_t reg, uint8_t *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* __I2C_H */
