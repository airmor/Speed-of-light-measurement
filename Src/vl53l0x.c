/**
 * @file    vl53l0x.c
 * @brief   VL53L0X Time-of-Flight laser ranging sensor driver
 * @note    Ported from proven reference implementation:
 *          github.com/Squieler/VL53L0X---STM32-HAL (Pololu-based)
 *
 *          Initialization sequence:
 *          1. DataInit: 2V8 mode, stop variable, MSRC, signal rate
 *          2. StaticInit: SPAD management + tuning settings + GPIO config
 *          3. RefCalibration: VHV + phase calibration (real measurements)
 *          4. Single-shot ranging
 */
#include "vl53l0x.h"
#include "i2c.h"
#include "delay.h"
#include "uart.h"
#include "lcd.h"
#include <string.h>

/* ============================================================ */
/*  寄存器地址 (verified against reference driver)              */
/* ============================================================ */

#define REG_SYSRANGE_START               0x00
#define REG_SYSTEM_SEQUENCE_CONFIG       0x01
#define REG_SYSTEM_INTERRUPT_CONFIG_GPIO 0x0A
#define REG_SYSTEM_INTERRUPT_CLEAR       0x0B
#define REG_RESULT_INTERRUPT_STATUS      0x13
#define REG_RESULT_RANGE_STATUS          0x14   /* +10 = distance 16-bit */
#define REG_MSRC_CONFIG_CONTROL          0x60
#define REG_FINAL_RANGE_MIN_COUNT_RATE   0x44
#define REG_GLOBAL_CONFIG_SPAD_REF_0     0xB0   /* reference SPAD map, 6 bytes */
#define REG_GLOBAL_CONFIG_REF_EN_START   0xB6
#define REG_DYNAMIC_SPAD_NUM_REQUESTED   0x4E
#define REG_DYNAMIC_SPAD_REF_START_OFF   0x4F
#define REG_VHV_CONFIG_PAD_EXTSUP        0x89
#define REG_GPIO_HV_MUX_ACTIVE_HIGH      0x84

/* ---- I2C wrappers ---- */

static uint8_t readReg(VL53L0X_Dev_t *dev, uint8_t reg, uint8_t *val)
{
    return I2C_ReadReg(dev->i2cAddr, reg, val);
}

static uint8_t writeReg(VL53L0X_Dev_t *dev, uint8_t reg, uint8_t val)
{
    return I2C_WriteReg(dev->i2cAddr, reg, val);
}

static uint8_t readReg16(VL53L0X_Dev_t *dev, uint8_t reg, uint16_t *val)
{
    return I2C_ReadReg16(dev->i2cAddr, reg, val);
}

static uint8_t writeReg16(VL53L0X_Dev_t *dev, uint8_t reg, uint16_t val)
{
    uint8_t buf[2];
    buf[0] = (val >> 8) & 0xFF;
    buf[1] = val & 0xFF;
    return I2C_WriteMulti(dev->i2cAddr, reg, buf, 2);
}

static uint8_t readMulti(VL53L0X_Dev_t *dev, uint8_t reg, uint8_t *buf, uint16_t len)
{
    return I2C_ReadMulti(dev->i2cAddr, reg, buf, len);
}

static uint8_t writeMulti(VL53L0X_Dev_t *dev, uint8_t reg, uint8_t *buf, uint16_t len)
{
    return I2C_WriteMulti(dev->i2cAddr, reg, buf, len);
}

/* ============================================================ */
/*  getSpadInfo — 获取 SPAD 数量和类型                           */
/*  (faithful port of reference implementation)                 */
/* ============================================================ */

static uint8_t getSpadInfo(VL53L0X_Dev_t *dev, uint8_t *count, uint8_t *type_is_aperture)
{
    uint8_t tmp;
    uint8_t val = 0;
    uint32_t start;

    writeReg(dev, 0x80, 0x01);
    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x00, 0x00);

    writeReg(dev, 0xFF, 0x06);
    readReg(dev, 0x83, &tmp);
    writeReg(dev, 0x83, tmp | 0x04);
    writeReg(dev, 0xFF, 0x07);
    writeReg(dev, 0x81, 0x01);

    writeReg(dev, 0x80, 0x01);

    writeReg(dev, 0x94, 0x6b);
    writeReg(dev, 0x83, 0x00);

    /* Wait for SPAD info ready (register becomes non-zero) */
    start = millis();
    do {
        if (readReg(dev, 0x83, &val) != I2C_OK) return 1;
        if (millis() - start > 100) return 2;   /* timeout */
    } while (val == 0x00);

    /* CRITICAL: write 0x01 to 0x83 before reading result */
    writeReg(dev, 0x83, 0x01);
    readReg(dev, 0x92, &tmp);

    *count = tmp & 0x7f;
    *type_is_aperture = (tmp >> 7) & 0x01;

    writeReg(dev, 0x81, 0x00);
    writeReg(dev, 0xFF, 0x06);
    readReg(dev, 0x83, &tmp);
    writeReg(dev, 0x83, tmp & ~0x04);
    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x00, 0x01);

    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x80, 0x00);

    return 0;
}

/* ============================================================ */
/*  performSingleRefCalibration — 单次参考校准                   */
/*  (VHV calibration: vhv_init_byte=0x40, phase: 0x00)          */
/* ============================================================ */

static uint8_t performSingleRefCalibration(VL53L0X_Dev_t *dev, uint8_t vhv_init_byte)
{
    uint8_t val = 0;
    uint32_t start;

    writeReg(dev, REG_SYSRANGE_START, 0x01 | vhv_init_byte);

    /* Calibration measurement takes time; poll with generous timeout */
    start = millis();
    Delay_ms(2);
    while (1) {
        if (readReg(dev, REG_RESULT_INTERRUPT_STATUS, &val) != I2C_OK) return 1;
        if (val & 0x07) break;                      /* data ready */
        if (millis() - start > 500) return 2;       /* timeout */
        Delay_ms(2);
    }

    writeReg(dev, REG_SYSTEM_INTERRUPT_CLEAR, 0x01);
    writeReg(dev, REG_SYSRANGE_START, 0x00);

    return 0;
}

/* ============================================================ */
/*  Public API                                                  */
/* ============================================================ */

uint8_t VL53L0X_Init(VL53L0X_Dev_t *dev)
{
    uint8_t tmp;
    uint8_t model_id = 0;

    if (dev->i2cAddr == 0)
        dev->i2cAddr = VL53L0X_DEFAULT_ADDR;

    /* Reset sensor via XSHUT (if connected to PB0) */
    VL53L0X_Shutdown();
    Delay_ms(10);
    VL53L0X_Wakeup();
    Delay_ms(1500);   /* datasheet: allow 1.2s for sensor boot */

    LCD_Print(9, 10, "Step 1: I2C", LCD_WHITE, LCD_BLACK);

    /* Read model ID (informational only) */
    readReg(dev, VL53L0X_REG_IDENTIFICATION_MODEL_ID, &model_id);
    UART_Printf("[DBG] Model ID=0x%02X\r\n", model_id);
    LCD_Print(0, 14, "ID=0x", LCD_WHITE, LCD_BLACK);
    LCD_PrintInt(5, 14, model_id, LCD_YELLOW, LCD_BLACK);

    /* ---- DataInit ---- */

    /* 2V8 IO mode (sensor defaults to 1V8) */
    readReg(dev, REG_VHV_CONFIG_PAD_EXTSUP, &tmp);
    writeReg(dev, REG_VHV_CONFIG_PAD_EXTSUP, tmp | 0x01);

    /* "Set I2C standard mode" */
    writeReg(dev, 0x88, 0x00);

    /* Read and store stop variable */
    writeReg(dev, 0x80, 0x01);
    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x00, 0x00);
    readReg(dev, 0x91, &dev->stopVariable);
    writeReg(dev, 0x00, 0x01);
    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x80, 0x00);

    /* Disable SIGNAL_RATE_MSRC (bit 1) and PRE_RANGE (bit 4) limit checks */
    readReg(dev, REG_MSRC_CONFIG_CONTROL, &tmp);
    writeReg(dev, REG_MSRC_CONFIG_CONTROL, tmp | 0x12);

    /* Final range signal rate limit: 0.25 MCPS (9.7 fixed point = 32) */
    writeReg16(dev, REG_FINAL_RANGE_MIN_COUNT_RATE, 0x0020);

    writeReg(dev, REG_SYSTEM_SEQUENCE_CONFIG, 0xFF);

    /* ---- StaticInit: SPAD management ---- */

    LCD_Print(9, 10, "Step 2: SPAD", LCD_WHITE, LCD_BLACK);

    uint8_t spad_count, spad_type;
    if (getSpadInfo(dev, &spad_count, &spad_type) != 0) {
        UART_Printf("[DBG] SPAD info failed\r\n");
        LCD_Print(3, 16, "SPAD info fail!", LCD_RED, LCD_BLACK);
        return VL53L0X_ERR_TIMEOUT;
    }
    dev->spadCount = spad_count;
    dev->spadIsAperture = spad_type;
    UART_Printf("[DBG] SPAD count=%d type=%d\r\n", spad_count, spad_type);

    /* Read reference SPAD map */
    uint8_t ref_spad_map[6];
    readMulti(dev, REG_GLOBAL_CONFIG_SPAD_REF_0, ref_spad_map, 6);

    /* set_reference_spads */
    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, REG_DYNAMIC_SPAD_REF_START_OFF, 0x00);
    writeReg(dev, REG_DYNAMIC_SPAD_NUM_REQUESTED, 0x2C);
    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, REG_GLOBAL_CONFIG_REF_EN_START, 0xB4);

    uint8_t first_spad = spad_type ? 12 : 0;
    uint8_t spads_enabled = 0;

    for (uint8_t i = 0; i < 48; i++) {
        if (i < first_spad || spads_enabled == spad_count) {
            /* Clear this bit */
            ref_spad_map[i / 8] &= ~(1 << (i % 8));
        } else if ((ref_spad_map[i / 8] >> (i % 8)) & 0x1) {
            spads_enabled++;
        }
    }

    writeMulti(dev, REG_GLOBAL_CONFIG_SPAD_REF_0, ref_spad_map, 6);

    /* ---- Tuning settings (DefaultTuningSettings) ---- */

    LCD_Print(9, 10, "Step 3: Tune", LCD_WHITE, LCD_BLACK);

    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x00, 0x00);

    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x09, 0x00);
    writeReg(dev, 0x10, 0x00);
    writeReg(dev, 0x11, 0x00);

    writeReg(dev, 0x24, 0x01);
    writeReg(dev, 0x25, 0xFF);
    writeReg(dev, 0x75, 0x00);

    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x4E, 0x2C);
    writeReg(dev, 0x48, 0x00);
    writeReg(dev, 0x30, 0x20);

    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x30, 0x09);
    writeReg(dev, 0x54, 0x00);
    writeReg(dev, 0x31, 0x04);
    writeReg(dev, 0x32, 0x03);
    writeReg(dev, 0x40, 0x83);
    writeReg(dev, 0x46, 0x25);
    writeReg(dev, 0x60, 0x00);
    writeReg(dev, 0x27, 0x00);
    writeReg(dev, 0x50, 0x06);
    writeReg(dev, 0x51, 0x00);
    writeReg(dev, 0x52, 0x96);
    writeReg(dev, 0x56, 0x08);
    writeReg(dev, 0x57, 0x30);
    writeReg(dev, 0x61, 0x00);
    writeReg(dev, 0x62, 0x00);
    writeReg(dev, 0x64, 0x00);
    writeReg(dev, 0x65, 0x00);
    writeReg(dev, 0x66, 0xA0);

    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x22, 0x32);
    writeReg(dev, 0x47, 0x14);
    writeReg(dev, 0x49, 0xFF);
    writeReg(dev, 0x4A, 0x00);

    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x7A, 0x0A);
    writeReg(dev, 0x7B, 0x00);
    writeReg(dev, 0x78, 0x21);

    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x23, 0x34);
    writeReg(dev, 0x42, 0x00);
    writeReg(dev, 0x44, 0xFF);
    writeReg(dev, 0x45, 0x26);
    writeReg(dev, 0x46, 0x05);
    writeReg(dev, 0x40, 0x40);
    writeReg(dev, 0x0E, 0x06);
    writeReg(dev, 0x20, 0x1A);
    writeReg(dev, 0x43, 0x40);

    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x34, 0x03);
    writeReg(dev, 0x35, 0x44);

    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x31, 0x04);
    writeReg(dev, 0x4B, 0x09);
    writeReg(dev, 0x4C, 0x05);
    writeReg(dev, 0x4D, 0x04);

    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x44, 0x00);
    writeReg(dev, 0x45, 0x20);
    writeReg(dev, 0x47, 0x08);
    writeReg(dev, 0x48, 0x28);
    writeReg(dev, 0x67, 0x00);
    writeReg(dev, 0x70, 0x04);
    writeReg(dev, 0x71, 0x01);
    writeReg(dev, 0x72, 0xFE);
    writeReg(dev, 0x76, 0x00);
    writeReg(dev, 0x77, 0x00);

    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x0D, 0x01);

    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x80, 0x01);
    writeReg(dev, 0x01, 0xF8);

    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x8E, 0x01);
    writeReg(dev, 0x00, 0x01);
    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x80, 0x00);

    /* ---- GPIO config: active low interrupt on new sample ready ---- */

    writeReg(dev, REG_SYSTEM_INTERRUPT_CONFIG_GPIO, 0x04);
    readReg(dev, REG_GPIO_HV_MUX_ACTIVE_HIGH, &tmp);
    writeReg(dev, REG_GPIO_HV_MUX_ACTIVE_HIGH, tmp & ~0x10);
    writeReg(dev, REG_SYSTEM_INTERRUPT_CLEAR, 0x01);

    /* Disable MSRC and TCC by default */
    writeReg(dev, REG_SYSTEM_SEQUENCE_CONFIG, 0xE8);

    /* ---- Reference calibration (real measurements) ---- */

    LCD_Print(9, 10, "Step 4: Cal ", LCD_WHITE, LCD_BLACK);

    /* VHV calibration */
    writeReg(dev, REG_SYSTEM_SEQUENCE_CONFIG, 0x01);
    if (performSingleRefCalibration(dev, 0x40) != 0) {
        UART_Printf("[DBG] VHV cal failed\r\n");
        LCD_Print(3, 16, "VHV cal fail!", LCD_RED, LCD_BLACK);
        return VL53L0X_ERR_TIMEOUT;
    }

    /* Phase calibration */
    writeReg(dev, REG_SYSTEM_SEQUENCE_CONFIG, 0x02);
    if (performSingleRefCalibration(dev, 0x00) != 0) {
        UART_Printf("[DBG] Phase cal failed\r\n");
        LCD_Print(3, 16, "Phase cal fail", LCD_RED, LCD_BLACK);
        return VL53L0X_ERR_TIMEOUT;
    }

    /* Restore sequence config */
    writeReg(dev, REG_SYSTEM_SEQUENCE_CONFIG, 0xE8);

    dev->initialized = 1;
    UART_Printf("[DBG] Init OK! SPAD=%d\r\n", spad_count);
    LCD_Print(9, 10, "Step 5: Done ", LCD_GREEN, LCD_BLACK);
    return VL53L0X_OK;
}

uint8_t VL53L0X_GetDistance(VL53L0X_Dev_t *dev, uint16_t *distance_mm)
{
    uint8_t val = 0;
    uint32_t start;
    uint16_t dist;

    if (!dev->initialized) return VL53L0X_ERR_INVALID;

    /* Restore stop variable before each measurement */
    writeReg(dev, 0x80, 0x01);
    writeReg(dev, 0xFF, 0x01);
    writeReg(dev, 0x00, 0x00);
    writeReg(dev, 0x91, dev->stopVariable);
    writeReg(dev, 0x00, 0x01);
    writeReg(dev, 0xFF, 0x00);
    writeReg(dev, 0x80, 0x00);

    /* Start single-shot measurement */
    writeReg(dev, REG_SYSRANGE_START, 0x01);

    /* Wait until start bit cleared */
    start = millis();
    do {
        if (readReg(dev, REG_SYSRANGE_START, &val) != I2C_OK) return VL53L0X_ERR_I2C;
        if (millis() - start > 100) return VL53L0X_ERR_TIMEOUT;
    } while (val & 0x01);

    /* Wait for data ready (interrupt status non-zero) */
    do {
        if (readReg(dev, REG_RESULT_INTERRUPT_STATUS, &val) != I2C_OK) return VL53L0X_ERR_I2C;
        if (millis() - start > 200) return VL53L0X_ERR_TIMEOUT;
    } while ((val & 0x07) == 0);

    /* Read distance: 16-bit at RESULT_RANGE_STATUS + 10 */
    if (readReg16(dev, REG_RESULT_RANGE_STATUS + 10, &dist) != I2C_OK) {
        writeReg(dev, REG_SYSTEM_INTERRUPT_CLEAR, 0x01);
        return VL53L0X_ERR_I2C;
    }
    *distance_mm = dist;

    /* Record range status for information (reference: byte >> 3).
       NOT used to reject the reading — reference driver returns
       distance regardless of status, filtering happens in Avg. */
    readReg(dev, REG_RESULT_RANGE_STATUS, &val);
    dev->lastStatus = val >> 3;

    /* Clear interrupt */
    writeReg(dev, REG_SYSTEM_INTERRUPT_CLEAR, 0x01);

    return VL53L0X_OK;
}

uint8_t VL53L0X_GetDistanceAvg(VL53L0X_Dev_t *dev, uint8_t count, uint16_t *distance_mm)
{
    uint32_t sum = 0;
    uint16_t dist;
    uint8_t  ret, valid = 0;

    for (uint8_t i = 0; i < count; i++) {
        ret = VL53L0X_GetDistance(dev, &dist);
        if (ret == VL53L0X_OK && dist > 0 && dist < 8000) {
            sum += dist;
            valid++;
        }
        Delay_ms(5);
    }

    if (valid == 0) {
        *distance_mm = 0;
        return VL53L0X_ERR_INVALID;
    }

    *distance_mm = (uint16_t)(sum / valid);
    return VL53L0X_OK;
}

/* ============================================================ */
/*  GPIO1 / XSHUT 控制                                           */
/*  GPIO1 = PA1 (输入上拉, 数据就绪时拉低)                       */
/*  XSHUT = PB0 (输出, 高=工作 低=关断)                          */
/* ============================================================ */

void VL53L0X_InitGPIO(void)
{
    GPIO_InitTypeDef GPIO_i;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB, ENABLE);

    /* PA1 = GPIO1: 输入上拉 */
    GPIO_i.GPIO_Pin  = GPIO_Pin_1;
    GPIO_i.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &GPIO_i);

    /* PB0 = XSHUT: 推挽输出, 默认高 (工作) */
    GPIO_i.GPIO_Pin   = GPIO_Pin_0;
    GPIO_i.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_i.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &GPIO_i);
    GPIO_SetBits(GPIOB, GPIO_Pin_0);
}

uint8_t VL53L0X_IsDataReadyGPIO(void)
{
    /* GPIO1 低 = 数据就绪 */
    return (GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_1) == 0) ? 1 : 0;
}

void VL53L0X_Shutdown(void)
{
    GPIO_ResetBits(GPIOB, GPIO_Pin_0);
}

void VL53L0X_Wakeup(void)
{
    GPIO_SetBits(GPIOB, GPIO_Pin_0);
}
