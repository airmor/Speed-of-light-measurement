/**
 * @file    vl53l0x_def.h
 * @brief   VL53L0X register definitions and constants
 * @note    Based on ST VL53L0X datasheet and API (UM2139)
 */
#ifndef __VL53L0X_DEF_H
#define __VL53L0X_DEF_H

/* ---- I2C ---- */
#define VL53L0X_DEFAULT_ADDR      0x29    /* 7-bit I2C address */

/* ---- Model ID / revision ---- */
#define VL53L0X_REG_IDENTIFICATION_MODEL_ID              0x00
#define VL53L0X_REG_IDENTIFICATION_REVISION_ID           0x01

/* ---- System control ---- */
#define VL53L0X_REG_SYSRANGE_START                        0x00
#define VL53L0X_REG_SYSRANGE_MODE_MASK                    0x0F
#define VL53L0X_REG_SYSRANGE_MODE_SINGLESHOT              0x00
#define VL53L0X_REG_SYSRANGE_MODE_BACKTOBACK              0x01
#define VL53L0X_REG_SYSRANGE_MODE_TIMED                   0x02
#define VL53L0X_REG_SYSRANGE_MODE_HISTOGRAM               0x03

#define VL53L0X_REG_SYSTEM_THRESH_HIGH                    0x0C
#define VL53L0X_REG_SYSTEM_THRESH_LOW                     0x0E
#define VL53L0X_REG_SYSTEM_SEQUENCE_CONFIG                0x01
#define VL53L0X_REG_SYSTEM_RANGE_CONFIG                   0x09
#define VL53L0X_REG_SYSTEM_INTERMEASUREMENT_PERIOD        0x04

/* ---- System status ---- */
#define VL53L0X_REG_RESULT_RANGE_STATUS                   0x14
#define VL53L0X_REG_RESULT_RANGE_STATUS_MASK              0x07
#define VL53L0X_REG_RESULT_RANGE_STATUS_VALID_DATA        0x00
#define VL53L0X_REG_RESULT_RANGE_STATUS_SIGMA_FAIL        0x01
#define VL53L0X_REG_RESULT_RANGE_STATUS_SIGNAL_FAIL      0x02
#define VL53L0X_REG_RESULT_RANGE_STATUS_MIN_RANGE_FAIL   0x03
#define VL53L0X_REG_RESULT_RANGE_STATUS_PHASE_FAIL       0x04
#define VL53L0X_REG_RESULT_RANGE_STATUS_HW_FAIL          0x05
#define VL53L0X_REG_RESULT_RANGE_STATUS_NO_TARGET        0x06

#define VL53L0X_REG_RESULT_INTERRUPT_STATUS              0x13
#define VL53L0X_REG_RESULT_RANGE_INTERRUPT_CONFIG         0x0A

/* ---- GPIO ---- */
#define VL53L0X_REG_GPIO_HV_MUX_ACTIVE_HIGH               0x84

/* ---- Interrupt ---- */
#define VL53L0X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO           0x0A
#define VL53L0X_REG_SYSTEM_INTERRUPT_CLEAR                 0x0B

/* ---- I2C device address ---- */
#define VL53L0X_REG_I2C_DEVICE_ADDRESS                     0x82

/* ---- SPAD ---- */
#define VL53L0X_REG_GLOBAL_CONFIG_SPAD_ENABLES_REF_0      0xB0
#define VL53L0X_REG_GLOBAL_CONFIG_REFSPAD_ENABLE          0xB6
#define VL53L0X_REG_GLOBAL_CONFIG_SPAD_ENABLES_NON_0      0xC0

/* ---- Static registers (init sequence) ---- */
#define VL53L0X_REG_MSRC_CONFIG_CONTROL                   0x60
#define VL53L0X_REG_PRE_RANGE_CONFIG_MIN_SNR             0x00
#define VL53L0X_REG_FINAL_RANGE_CONFIG_MIN_SNR           0x00

/* ---- Signal rate limit ---- */
#define VL53L0X_REG_FINAL_RANGE_CONFIG_MIN_SNR_LIMIT      0x00
#define VL53L0X_REG_FINAL_RANGE_CONFIG_VALID_PHASE_LOW    0x00

/* ---- Phase limit registers ---- */
#define VL53L0X_REG_PRE_RANGE_CONFIG_VALID_PHASE_HIGH     0x06
#define VL53L0X_REG_FINAL_RANGE_CONFIG_VALID_PHASE_HIGH   0x06

/* ---- Timing budget ---- */
#define VL53L0X_REG_SYSTEM_SEQUENCE_CONFIG_MASK           0xFF

/* ---- Measurement data ---- */
#define VL53L0X_REG_RESULT_CORE_AMBIENT_WINDOW_EVENTS_RTN 0xBC
#define VL53L0X_REG_RESULT_CORE_RANGING_TOTAL_EVENTS_RTN  0xC0
#define VL53L0X_REG_RESULT_CORE_AMBIENT_WINDOW_EVENTS_REF 0xC4
#define VL53L0X_REG_RESULT_CORE_RANGING_TOTAL_EVENTS_REF  0xC8
#define VL53L0X_REG_RESULT_PEAK_SIGNAL_RATE_RTN           0xB6
#define VL53L0X_REG_RESULT_PEAK_SIGNAL_RATE_REF           0xB8
#define VL53L0X_REG_RESULT_DMM_ACTUAL_EFFECTIVE_PULSE_WIDTH_SD0 0xC6

/* ---- Key registers for init ---- */
#define VL53L0X_REG_VHV_CONFIG_PAD_SCL_SDA_EXTSUP_HV      0x89
#define VL53L0X_REG_ALGO_PHASECAL_LIM                     0x30
#define VL53L0X_REG_ALGO_PHASECAL_CONFIG_TIMEOUT          0x30
#define VL53L0X_REG_ALGO_PART_TO_PART_RANGE_OFFSET        0x28
#define VL53L0X_REG_MM_CONFIG_TIMEOUT_CONTROL             0x04
#define VL53L0X_REG_RANGE_CONFIG_TIMEOUT_MACRO_P_HI       0x05
#define VL53L0X_REG_RANGE_CONFIG_TIMEOUT_MACRO_P_LO       0x04

/* ---- Default timing budget (us) ---- */
#define VL53L0X_DEFAULT_TIMING_BUDGET                     33000

/* ---- Speed of light constant ---- */
#define SPEED_OF_LIGHT_MM_PS   299792458.0   /* mm/s, used for reference */
#define SPEED_OF_LIGHT_MM_S    29979245800.0 /* mm/s */

#endif /* __VL53L0X_DEF_H */
