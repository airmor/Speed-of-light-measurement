/**
 * @file    vl53l4cx_platform_stm32.cpp
 * @brief   VL53L4CX ULD platform layer for STM32F103 (light project)
 *          Replaces the Arduino class.cpp: I2C via software bit-bang driver,
 *          timing via SysTick delay, XSHUT on PB0.
 *
 *          I2C protocol: 16-bit register address, big-endian (regH, regL).
 *          Dev->I2cDevAddr is 8-bit format (0x52); 7-bit used on the wire.
 */
#include "vl53l4cx_class.h"
#include "i2c.h"
#include "delay.h"

extern "C" {

/* ---- delay helpers used by class header inline methods ---- */

void Delay_ms_uld(int32_t ms)
{
    Delay_ms((uint32_t)ms);
}

void Delay_us_uld(int32_t us)
{
    Delay_us((uint32_t)us);
}

} /* extern "C" */

/* ============================================================ */
/*  I2C platform implementation                                 */
/* ============================================================ */

/* Convert 8-bit device address to 7-bit for our I2C driver */
static inline uint8_t to7bit(uint8_t addr8)
{
    return (addr8 >> 1) & 0x7F;
}

VL53L4CX_Error VL53L4CX::VL53L4CX_I2CWrite(uint8_t DeviceAddr, uint16_t RegisterAddr,
                                           uint8_t *pBuffer, uint16_t NumByteToWrite)
{
    /* Address + 16-bit register + data */
    uint8_t ret = I2C_WriteMulti16(to7bit(DeviceAddr), RegisterAddr, pBuffer, NumByteToWrite);
    return (ret == I2C_OK) ? VL53L4CX_ERROR_NONE : VL53L4CX_ERROR_CONTROL_INTERFACE;
}

VL53L4CX_Error VL53L4CX::VL53L4CX_I2CRead(uint8_t DeviceAddr, uint16_t RegisterAddr,
                                          uint8_t *pBuffer, uint16_t NumByteToRead)
{
    uint8_t ret = I2C_ReadMulti16(to7bit(DeviceAddr), RegisterAddr, pBuffer, NumByteToRead);
    return (ret == I2C_OK) ? VL53L4CX_ERROR_NONE : VL53L4CX_ERROR_CONTROL_INTERFACE;
}

/* ---- Multi-byte register access (ULD core calls these) ---- */

VL53L4CX_Error VL53L4CX::VL53L4CX_WriteMulti(VL53L4CX_DEV Dev, uint16_t index,
                                            uint8_t *pdata, uint32_t count)
{
    return VL53L4CX_I2CWrite(Dev->I2cDevAddr, index, pdata, (uint16_t)count);
}

VL53L4CX_Error VL53L4CX::VL53L4CX_ReadMulti(VL53L4CX_DEV Dev, uint16_t index,
                                           uint8_t *pdata, uint32_t count)
{
    return VL53L4CX_I2CRead(Dev->I2cDevAddr, index, pdata, (uint16_t)count);
}

VL53L4CX_Error VL53L4CX::VL53L4CX_WrByte(VL53L4CX_DEV Dev, uint16_t index, uint8_t data)
{
    return VL53L4CX_I2CWrite(Dev->I2cDevAddr, index, &data, 1);
}

VL53L4CX_Error VL53L4CX::VL53L4CX_WrWord(VL53L4CX_DEV Dev, uint16_t index, uint16_t data)
{
    uint8_t buffer[2];
    buffer[0] = data >> 8;
    buffer[1] = data & 0x00FF;
    return VL53L4CX_I2CWrite(Dev->I2cDevAddr, index, buffer, 2);
}

VL53L4CX_Error VL53L4CX::VL53L4CX_WrDWord(VL53L4CX_DEV Dev, uint16_t index, uint32_t data)
{
    uint8_t buffer[4];
    buffer[0] = (data >> 24) & 0xFF;
    buffer[1] = (data >> 16) & 0xFF;
    buffer[2] = (data >>  8) & 0xFF;
    buffer[3] = (data >>  0) & 0xFF;
    return VL53L4CX_I2CWrite(Dev->I2cDevAddr, index, buffer, 4);
}

VL53L4CX_Error VL53L4CX::VL53L4CX_RdByte(VL53L4CX_DEV Dev, uint16_t index, uint8_t *data)
{
    return VL53L4CX_I2CRead(Dev->I2cDevAddr, index, data, 1);
}

VL53L4CX_Error VL53L4CX::VL53L4CX_RdWord(VL53L4CX_DEV Dev, uint16_t index, uint16_t *data)
{
    VL53L4CX_Error status;
    uint8_t buffer[2] = {0, 0};

    status = VL53L4CX_I2CRead(Dev->I2cDevAddr, index, buffer, 2);
    if (status == VL53L4CX_ERROR_NONE) {
        *data = (uint16_t)((buffer[0] << 8) + buffer[1]);
    }
    return status;
}

VL53L4CX_Error VL53L4CX::VL53L4CX_RdDWord(VL53L4CX_DEV Dev, uint16_t index, uint32_t *data)
{
    VL53L4CX_Error status;
    uint8_t buffer[4] = {0, 0, 0, 0};

    status = VL53L4CX_I2CRead(Dev->I2cDevAddr, index, buffer, 4);
    if (status == VL53L4CX_ERROR_NONE) {
        *data = ((uint32_t)buffer[0] << 24) + ((uint32_t)buffer[1] << 16)
              + ((uint32_t)buffer[2] << 8) + (uint32_t)buffer[3];
    }
    return status;
}

VL53L4CX_Error VL53L4CX::VL53L4CX_UpdateByte(VL53L4CX_DEV Dev, uint16_t index,
                                             uint8_t AndData, uint8_t OrData)
{
    VL53L4CX_Error status;
    uint8_t buffer = 0;

    status = VL53L4CX_I2CRead(Dev->I2cDevAddr, index, &buffer, 1);
    if (status == VL53L4CX_ERROR_NONE) {
        buffer = (buffer & AndData) | OrData;
        status = VL53L4CX_I2CWrite(Dev->I2cDevAddr, index, &buffer, 1);
    }
    return status;
}

/* ---- Timing platform functions ---- */

VL53L4CX_Error VL53L4CX::VL53L4CX_GetTickCount(uint32_t *ptick_count_ms)
{
    *ptick_count_ms = millis();
    return VL53L4CX_ERROR_NONE;
}

VL53L4CX_Error VL53L4CX::VL53L4CX_WaitUs(VL53L4CX_Dev_t *pdev, int32_t wait_us)
{
    (void)pdev;
    Delay_us((uint32_t)wait_us);
    return VL53L4CX_ERROR_NONE;
}

VL53L4CX_Error VL53L4CX::VL53L4CX_WaitMs(VL53L4CX_Dev_t *pdev, int32_t wait_ms)
{
    (void)pdev;
    Delay_ms((uint32_t)wait_ms);
    return VL53L4CX_ERROR_NONE;
}

VL53L4CX_Error VL53L4CX::VL53L4CX_WaitValueMaskEx(
    VL53L4CX_Dev_t *pdev,
    uint32_t      timeout_ms,
    uint16_t      index,
    uint8_t       value,
    uint8_t       mask,
    uint32_t      poll_delay_ms)
{
    VL53L4CX_Error status         = VL53L4CX_ERROR_NONE;
    uint32_t     start_time_ms = 0;
    uint32_t     current_time_ms = 0;
    uint32_t     polling_time_ms = 0;
    uint8_t      byte_value      = 0;
    uint8_t      found           = 0;

    VL53L4CX_GetTickCount(&start_time_ms);

    while ((status == VL53L4CX_ERROR_NONE) &&
           (polling_time_ms < timeout_ms) &&
           (found == 0)) {

        if (status == VL53L4CX_ERROR_NONE)
            status = VL53L4CX_RdByte(pdev, index, &byte_value);

        if ((byte_value & mask) == value) {
            found = 1;
        }

        if (status == VL53L4CX_ERROR_NONE &&
            found == 0 &&
            poll_delay_ms > 0)
            status = VL53L4CX_WaitMs(pdev, (int32_t)poll_delay_ms);

        VL53L4CX_GetTickCount(&current_time_ms);
        polling_time_ms = current_time_ms - start_time_ms;
    }

    if (found == 0 && status == VL53L4CX_ERROR_NONE) {
        status = VL53L4CX_ERROR_TIME_OUT;
    }

    return status;
}
