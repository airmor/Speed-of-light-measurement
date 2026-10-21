/**
 * @file    i2c.c
 * @brief   Software (bit-bang) I2C driver for STM32F103C8T6
 * @note    SCL = PB6, SDA = PB7
 *          Open-drain output with external pull-up resistors (4.7k typical)
 *          Standard-mode I2C (100 kHz)
 */
#include "i2c.h"
#include "delay.h"

/* ---- GPIO helpers ---- */

static void SCL_High(void)  { I2C_SCL_PORT->BSRR = I2C_SCL_PIN; }
static void SCL_Low(void)   { I2C_SCL_PORT->BRR  = I2C_SCL_PIN; }
static void SDA_High(void)  { I2C_SDA_PORT->BSRR = I2C_SDA_PIN; }
static void SDA_Low(void)   { I2C_SDA_PORT->BRR  = I2C_SDA_PIN; }

static uint8_t SCL_Read(void)
{
    return (I2C_SCL_PORT->IDR & I2C_SCL_PIN) ? 1 : 0;
}

static uint8_t SDA_Read(void)
{
    return (I2C_SDA_PORT->IDR & I2C_SDA_PIN) ? 1 : 0;
}

/**
 * @brief  Configure SDA pin as input (for reading)
 */
static void SDA_Input(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;
    GPIO_InitStruct.GPIO_Pin   = I2C_SDA_PIN;
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_IPU;   /* input pull-up */
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(I2C_SDA_PORT, &GPIO_InitStruct);
}

/**
 * @brief  Configure SDA pin as output (push-pull, matching init)
 */
static void SDA_Output(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;
    GPIO_InitStruct.GPIO_Pin   = I2C_SDA_PIN;
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_Out_PP; /* push-pull */
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(I2C_SDA_PORT, &GPIO_InitStruct);
    SDA_High();  /* default high after switching to output */
}

void I2C_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;

    RCC_APB2PeriphClockCmd(I2C_SCL_RCC | I2C_SDA_RCC, ENABLE);

    /* SCL: push-pull output (no external pull-up needed) */
    GPIO_InitStruct.GPIO_Pin   = I2C_SCL_PIN;
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(I2C_SCL_PORT, &GPIO_InitStruct);

    /* SDA: push-pull output (switch to input for read) */
    GPIO_InitStruct.GPIO_Pin   = I2C_SDA_PIN;
    GPIO_Init(I2C_SDA_PORT, &GPIO_InitStruct);

    SCL_High();
    SDA_High();
    Delay_us(5);

    /* I2C bus recovery: if SDA is stuck low, clock SCL 9 times */
    SDA_Input();
    if (!SDA_Read()) {
        SDA_Output();
        for (uint8_t i = 0; i < 9; i++) {
            SCL_Low();
            Delay_us(5);
            SCL_High();
            Delay_us(5);
        }
        /* Generate STOP to release bus */
        SDA_High();
        Delay_us(5);
    }
    SDA_Output();
    SDA_High();
    SCL_High();
}

uint8_t I2C_Start(void)
{
    SDA_Output();
    SDA_High();
    SCL_High();
    Delay_us(5);

    /* Check bus idle */
    if (!SDA_Read()) return I2C_ERR_TIMEOUT;
    if (!SCL_Read()) return I2C_ERR_TIMEOUT;

    SDA_Low();       /* SDA goes low while SCL is high = START */
    Delay_us(5);
    SCL_Low();
    Delay_us(5);
    return I2C_OK;
}

void I2C_Stop(void)
{
    SDA_Output();
    SCL_Low();
    SDA_Low();
    Delay_us(5);
    SCL_High();
    Delay_us(5);
    SDA_High();      /* SDA goes high while SCL is high = STOP */
    Delay_us(5);
}

void I2C_SendByte(uint8_t byte)
{
    uint8_t i;
    SDA_Output();
    for (i = 0; i < 8; i++) {
        SCL_Low();
        Delay_us(2);
        if (byte & 0x80) SDA_High();
        else             SDA_Low();
        byte <<= 1;
        Delay_us(3);
        SCL_High();
        Delay_us(5);
    }
    SCL_Low();
    Delay_us(5);
}

uint8_t I2C_ReadByte(uint8_t ack)
{
    uint8_t i, byte = 0;
    SDA_Input();
    for (i = 0; i < 8; i++) {
        SCL_Low();
        Delay_us(5);
        SCL_High();
        Delay_us(3);
        byte <<= 1;
        if (SDA_Read()) byte |= 0x01;
        Delay_us(2);
    }
    SCL_Low();

    /* Send ACK or NACK */
    SDA_Output();
    if (ack) SDA_Low();   /* ACK */
    else     SDA_High();  /* NACK */
    Delay_us(3);
    SCL_High();
    Delay_us(5);
    SCL_Low();
    Delay_us(5);
    return byte;
}

uint8_t I2C_WaitAck(void)
{
    uint8_t timeout = 0;
    SDA_Input();
    SCL_Low();
    Delay_us(5);
    SCL_High();
    Delay_us(5);
    while (SDA_Read()) {
        timeout++;
        if (timeout > 250) {
            I2C_Stop();
            SDA_Output();
            return I2C_ERR_NACK;
        }
    }
    SCL_Low();
    Delay_us(5);
    SDA_Output();
    return I2C_OK;
}

void I2C_SendAck(void)
{
    SDA_Output();
    SDA_Low();
    Delay_us(3);
    SCL_High();
    Delay_us(5);
    SCL_Low();
    Delay_us(5);
}

void I2C_SendNack(void)
{
    SDA_Output();
    SDA_High();
    Delay_us(3);
    SCL_High();
    Delay_us(5);
    SCL_Low();
    Delay_us(5);
}

/* ---- High-level functions ---- */

uint8_t I2C_WriteReg(uint8_t devAddr, uint8_t reg, uint8_t data)
{
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte(devAddr << 1);          /* write */
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte(reg);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte(data);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_Stop();
    return I2C_OK;
}

uint8_t I2C_WriteMulti(uint8_t devAddr, uint8_t reg, uint8_t *data, uint16_t len)
{
    uint16_t i;
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte(devAddr << 1);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte(reg);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    for (i = 0; i < len; i++) {
        I2C_SendByte(data[i]);
        if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    }
    I2C_Stop();
    return I2C_OK;
}

uint8_t I2C_ReadReg(uint8_t devAddr, uint8_t reg, uint8_t *data)
{
    /* Write register address */
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte(devAddr << 1);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte(reg);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_Stop();
    Delay_us(10);

    /* Read data (stop+start instead of repeated start) */
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte((devAddr << 1) | 1);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    *data = I2C_ReadByte(0);
    I2C_Stop();
    return I2C_OK;
}

uint8_t I2C_ReadMulti(uint8_t devAddr, uint8_t reg, uint8_t *data, uint16_t len)
{
    uint16_t i;
    /* Write register address */
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte(devAddr << 1);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte(reg);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_Stop();
    Delay_us(10);

    /* Read data */
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte((devAddr << 1) | 1);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    for (i = 0; i < len - 1; i++) {
        data[i] = I2C_ReadByte(1);            /* ACK */
    }
    data[len - 1] = I2C_ReadByte(0);           /* NACK for last byte */
    I2C_Stop();
    return I2C_OK;
}

uint8_t I2C_ReadReg16(uint8_t devAddr, uint8_t reg, uint16_t *data)
{
    uint8_t buf[2];
    uint8_t ret = I2C_ReadMulti(devAddr, reg, buf, 2);
    if (ret == I2C_OK) {
        *data = ((uint16_t)buf[0] << 8) | buf[1];  /* big-endian */
    }
    return ret;
}

uint8_t I2C_ReadReg32(uint8_t devAddr, uint8_t reg, uint32_t *data)
{
    uint8_t buf[4];
    uint8_t ret = I2C_ReadMulti(devAddr, reg, buf, 4);
    if (ret == I2C_OK) {
        *data = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
                ((uint32_t)buf[2] << 8)  | buf[3];   /* big-endian */
    }
    return ret;
}