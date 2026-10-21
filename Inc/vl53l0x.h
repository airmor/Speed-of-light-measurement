/**
 * @file    vl53l0x.h
 * @brief   VL53L0X Time-of-Flight laser ranging sensor driver
 * @note    Sensor: 940nm VCSEL laser + SPAD receiver
 *          Interface: I2C (default address 0x29)
 *          Range: up to 2m, resolution ~1mm
 *
 *          This driver is designed for measuring the speed of light
 *          in different media by comparing time-of-flight readings.
 */
#ifndef __VL53L0X_H
#define __VL53L0X_H

#include "stm32f10x.h"
#include "vl53l0x_def.h"

/* ---- Return codes ---- */
#define VL53L0X_OK              0
#define VL53L0X_ERR_I2C        1
#define VL53L0X_ERR_TIMEOUT    2
#define VL53L0X_ERR_NOT_READY  3
#define VL53L0X_ERR_INVALID    4

/* ---- Measurement status ---- */
typedef enum {
    VL53L0X_RANGE_VALID          = 0,
    VL53L0X_RANGE_SIGMA_FAIL     = 1,
    VL53L0X_RANGE_SIGNAL_FAIL    = 2,
    VL53L0X_RANGE_MIN_RANGE_FAIL = 3,
    VL53L0X_RANGE_PHASE_FAIL     = 4,
    VL53L0X_RANGE_HW_FAIL        = 5,
    VL53L0X_RANGE_NO_TARGET      = 6,
} VL53L0X_RangeStatus_t;

/* ---- Device handle ---- */
typedef struct {
    uint8_t  i2cAddr;          /* 7-bit I2C address */
    uint8_t  stopVariable;     /* stored during init, needed for start */
    uint16_t spadCount;        /* number of enabled SPADs */
    uint8_t  spadIsAperture;   /* whether first SPAD is aperture */
    uint8_t  initialized;      /* init complete flag */
    uint8_t  lastStatus;       /* last measurement range status (0=valid) */
} VL53L0X_Dev_t;

/* ---- API functions ---- */

/**
 * @brief  Initialize the VL53L0X sensor
 * @param  dev: device handle
 * @retval VL53L0X_OK on success
 */
uint8_t VL53L0X_Init(VL53L0X_Dev_t *dev);

/**
 * @brief  Convenience: start single-shot measurement, wait, read distance
 * @param  dev: device handle
 * @param  distance_mm: measured distance in millimeters
 * @retval VL53L0X_OK on success, error code otherwise
 */
uint8_t VL53L0X_GetDistance(VL53L0X_Dev_t *dev, uint16_t *distance_mm);

/**
 * @brief  Perform multiple measurements and return the average
 * @param  dev: device handle
 * @param  count: number of measurements to average
 * @param  distance_mm: averaged distance in millimeters
 */
uint8_t VL53L0X_GetDistanceAvg(VL53L0X_Dev_t *dev, uint8_t count, uint16_t *distance_mm);

/* ---- GPIO1 / XSHUT 控制 ---- */

/* GPIO1 引脚: PA1 (中断输出, 数据就绪时拉低) */
/* XSHUT 引脚: PB0 (关断控制, 低=关断 高=工作) */

/**
 * @brief  初始化 GPIO1 和 XSHUT 引脚
 */
void VL53L0X_InitGPIO(void);

/**
 * @brief  通过 GPIO1 检查数据是否就绪 (比 I2C 轮询快)
 * @retval 1=就绪, 0=未就绪
 */
uint8_t VL53L0X_IsDataReadyGPIO(void);

/**
 * @brief  关闭传感器 (XSHUT 拉低)
 */
void VL53L0X_Shutdown(void);

/**
 * @brief  唤醒传感器 (XSHUT 拉高)
 */
void VL53L0X_Wakeup(void);

#endif /* __VL53L0X_H */
