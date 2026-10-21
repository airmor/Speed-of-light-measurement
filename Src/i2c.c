/**
 * @file    i2c.c
 * @brief   Software (bit-bang) I2C driver for STM32F103C8T6 — Fast Mode
 * @note    SCL = PB6, SDA = PB7
 *          SCL: push-pull output. SDA: push-pull output for drive,
 *          switched to input (pull-up) when reading or during ACK —
 *          direction switching replaces the open-drain + external
 *          pull-up of classic I2C. No external pull-up needed.
 *
 *          Timing targets I2C Fast Mode (~330 kHz): tLOW ~1.5us,
 *          tHIGH ~1.4us, well within VL53L4CX's 400kHz spec.
 *          Software I2C avoids the notorious F103 hardware I2C errata.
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
 * @brief  Configure SDA (PB7) as input with pull-up.
 *         Direct CRL access: PB7 nibble = bits[31:28].
 *         CNF=10 (input pull), MODE=00 → 0x8. ODR=1 selects pull-up.
 *         ~30 cycles vs ~150 for full GPIO_Init call.
 */
static void SDA_Input(void)
{
    uint32_t tmp = I2C_SDA_PORT->CRL & ~(0xFUL << 28);
    I2C_SDA_PORT->CRL = tmp | (0x8UL << 28);
    I2C_SDA_PORT->BSRR = I2C_SDA_PIN;   /* ODR=1 → pull-up */
}

/**
 * @brief  Configure SDA (PB7) as push-pull output @50MHz.
 *         Direct CRL access: CNF=00 (GP PP), MODE=11 (50MHz) → 0x3.
 */
static void SDA_Output(void)
{
    uint32_t tmp = I2C_SDA_PORT->CRL & ~(0xFUL << 28);
    I2C_SDA_PORT->CRL = tmp | (0x3UL << 28);
    I2C_SDA_PORT->BSRR = I2C_SDA_PIN;   /* default high */
}

/**
 * @brief  Sub-microsecond delay for Fast-Mode bit timing.
 *         ~0.7us at 72MHz (volatile loop,不会被优化掉).
 */
static void dly_fast(void)
{
    volatile uint32_t n = 12;
    while (n--) { __NOP(); }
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

    /* I2C bus recovery: if SDA is stuck low, clock SCL 9 times.
       SDA stays INPUT during recovery so we never fight the slave. */
    SDA_Input();
    if (!SDA_Read()) {
        for (uint8_t i = 0; i < 9; i++) {
            SCL_Low();
            Delay_us(5);
            SCL_High();
            Delay_us(5);
            if (SDA_Read()) break;   /* slave released SDA */
        }
        /* Generate real STOP: SDA low→high while SCL high */
        SDA_Output();
        SCL_Low();
        SDA_Low();
        Delay_us(5);
        SCL_High();
        Delay_us(5);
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
    dly_fast(); dly_fast();      /* bus free time ~1.4us */

    /* Check bus idle */
    if (!SDA_Read()) return I2C_ERR_TIMEOUT;
    if (!SCL_Read()) return I2C_ERR_TIMEOUT;

    SDA_Low();       /* SDA goes low while SCL is high = START */
    dly_fast(); dly_fast();      /* START hold ~1.4us */
    SCL_Low();
    dly_fast();
    return I2C_OK;
}

void I2C_Stop(void)
{
    SDA_Output();
    SCL_Low();
    SDA_Low();
    dly_fast();
    SCL_High();
    dly_fast(); dly_fast();
    SDA_High();      /* SDA goes high while SCL is high = STOP */
    dly_fast(); dly_fast();      /* bus free time after STOP */
}

void I2C_SendByte(uint8_t byte)
{
    uint8_t i;
    SDA_Output();
    for (i = 0; i < 8; i++) {
        SCL_Low();
        dly_fast();                    /* tLOW part 1 */
        if (byte & 0x80) SDA_High();
        else             SDA_Low();
        byte <<= 1;
        dly_fast();                    /* data setup before SCL rise */
        SCL_High();
        dly_fast(); dly_fast();        /* tHIGH ~1.4us */
    }
    SCL_Low();
    dly_fast();
}

uint8_t I2C_ReadByte(uint8_t ack)
{
    uint8_t i, byte = 0;
    SDA_Input();
    for (i = 0; i < 8; i++) {
        SCL_Low();
        dly_fast(); dly_fast();        /* tLOW ~1.4us */
        SCL_High();
        dly_fast(); dly_fast();        /* tHIGH + slave drive */
        byte <<= 1;
        if (SDA_Read()) byte |= 0x01;
        dly_fast();
    }
    SCL_Low();

    /* Send ACK or NACK */
    SDA_Output();
    if (ack) SDA_Low();   /* ACK */
    else     SDA_High();  /* NACK */
    dly_fast();
    SCL_High();
    dly_fast(); dly_fast();
    SCL_Low();
    dly_fast();
    return byte;
}

uint8_t I2C_WaitAck(void)
{
    uint8_t timeout = 0;
    SDA_Input();
    SCL_Low();
    dly_fast();
    SCL_High();
    dly_fast(); dly_fast();
    while (SDA_Read()) {
        timeout++;
        if (timeout > 250) {
            I2C_Stop();
            SDA_Output();
            return I2C_ERR_NACK;
        }
    }
    SCL_Low();
    dly_fast();
    SDA_Output();
    return I2C_OK;
}

void I2C_SendAck(void)
{
    SDA_Output();
    SDA_Low();
    dly_fast();
    SCL_High();
    dly_fast(); dly_fast();
    SCL_Low();
    dly_fast();
}

void I2C_SendNack(void)
{
    SDA_Output();
    SDA_High();
    dly_fast();
    SCL_High();
    dly_fast(); dly_fast();
    SCL_Low();
    dly_fast();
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
    Delay_us(2);   // tBUF between write & read phases (fast-mode min 1.3us) /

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
    if (len == 0) return I2C_OK;
    /* Write register address */
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte(devAddr << 1);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte(reg);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_Stop();
    Delay_us(2);   // tBUF between write & read phases (fast-mode min 1.3us) /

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

/* ---- 16-bit register address versions (VL53L4CX) ---- */

uint8_t I2C_WriteMulti16(uint8_t devAddr, uint16_t reg, uint8_t *data, uint16_t len)
{
    uint16_t i;
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte(devAddr << 1);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte((uint8_t)(reg >> 8));      /* register high byte */
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte((uint8_t)(reg & 0xFF));    /* register low byte */
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    for (i = 0; i < len; i++) {
        I2C_SendByte(data[i]);
        if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    }
    I2C_Stop();
    return I2C_OK;
}

uint8_t I2C_ReadMulti16(uint8_t devAddr, uint16_t reg, uint8_t *data, uint16_t len)
{
    uint16_t i;
    if (len == 0) return I2C_OK;
    /* Write 16-bit register address */
    if (I2C_Start()) return I2C_ERR_TIMEOUT;
    I2C_SendByte(devAddr << 1);
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte((uint8_t)(reg >> 8));
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_SendByte((uint8_t)(reg & 0xFF));
    if (I2C_WaitAck()) { I2C_Stop(); return I2C_ERR_NACK; }
    I2C_Stop();
    Delay_us(2);   // tBUF between write & read phases (fast-mode min 1.3us) /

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