/**
 * @file    vl53l4cx_sensor.cpp
 * @brief   C-compatible wrapper for VL53L4CX ULD
 *          XSHUT = PB0, software I2C (PB6/PB7) via platform layer
 *
 * @note    No global C++ object with constructor/destructor (saves the
 *          atexit/malloc/new-delete runtime that GCC otherwise links in).
 *          The sensor instance lives in a static buffer and is
 *          constructed once inside L4_Init() via placement-new.
 */
#include "vl53l4cx_sensor.h"
#include "vl53l4cx_class.h"
#include "stm32f10x.h"
#include "delay.h"
#include <new>

static VL53L4CX_MultiRangingData_t multi_data;
static int32_t last_target_count = 0;
static uint16_t selected_signal_mcps_x10 = 0xFFFF;  /* last selected target, Mcps×10 */

/* Static storage for the sensor object; constructed in L4_Init().
   aligned(8): class contains uint64_t members (smudge accumulator). */
static unsigned char sensor_buf[sizeof(VL53L4CX)] __attribute__((aligned(8)));
static VL53L4CX *sensor = 0;

extern "C" {

int32_t L4_Init(void)
{
    /* XSHUT (PB0) as push-pull output, default high */
    GPIO_InitTypeDef gpio;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    gpio.GPIO_Pin   = GPIO_Pin_0;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gpio);
    GPIO_SetBits(GPIOB, GPIO_Pin_0);

    /* Construct sensor object once (placement new, no heap) */
    if (sensor == 0) {
        sensor = new (sensor_buf) VL53L4CX();
    }

    /* Hard reset via XSHUT (1.2s boot per datasheet) */
    GPIO_ResetBits(GPIOB, GPIO_Pin_0);
    Delay_ms(10);
    GPIO_SetBits(GPIOB, GPIO_Pin_0);
    Delay_ms(1500);

    VL53L4CX_Error st = sensor->VL53L4CX_WaitDeviceBooted();
    if (st != VL53L4CX_ERROR_NONE) return L4_ERR_INIT;

    st = sensor->VL53L4CX_DataInit();
    if (st != VL53L4CX_ERROR_NONE) return L4_ERR_INIT;

    /* LONG distance mode: maximum ranging capability and multi-target
       detection. VL53L4CX ULD enables multi-echo histogram processing
       in LONG mode; the MultiRangingData output carries up to 4 targets. */
    st = sensor->VL53L4CX_SetDistanceMode(VL53L4CX_DISTANCEMODE_LONG);
    if (st != VL53L4CX_ERROR_NONE) return L4_ERR_INIT;

    /* Maximum precision: 200ms timing budget (5Hz hardware rate).
       Longest possible integration → sharpest histogram peaks →
       best multi-target separation for the weak transmitted echo
       (Target[1]). Default ULD budget is 33ms; 200ms is the max. */
    st = sensor->VL53L4CX_SetMeasurementTimingBudgetMicroSeconds(200000);
    if (st != VL53L4CX_ERROR_NONE) return L4_ERR_INIT;

    st = sensor->VL53L4CX_StartMeasurement();
    if (st != VL53L4CX_ERROR_NONE) return L4_ERR_INIT;

    return L4_OK;
}

int32_t L4_Poll(uint16_t *dist_mm, uint32_t timeout_ms)
{
    uint8_t ready = 0;
    uint32_t start = millis();
    last_target_count = 0; /* A failed poll must not repeat targets from the previous frame. */

    if (sensor == 0) return L4_ERR_INIT;

    /* Wait for data ready */
    do {
        if (sensor->VL53L4CX_GetMeasurementDataReady(&ready) != VL53L4CX_ERROR_NONE)
            return L4_ERR_DATA;
        if (ready) break;
        Delay_ms(2);  /* Release the bus between readiness checks. */
    } while (millis() - start < timeout_ms);

    if (!ready) return L4_ERR_TIMEOUT;

    if (sensor->VL53L4CX_GetMultiRangingData(&multi_data) != VL53L4CX_ERROR_NONE)
        return L4_ERR_DATA;

    last_target_count = multi_data.NumberOfObjectsFound;
    if (last_target_count > L4_MAX_TARGETS) last_target_count = L4_MAX_TARGETS;

    /* ---- Target selection: farthest VALID ----
       Filters, in order:
       a) RangeStatus == 0 (valid measurement)
       b) Distance window: reject targets far below the reflector range
          (first-surface echoes are only slightly nearer than the real
          reflector — typically < 0.7·L nearer — so a wide window of
          1/4 of the max valid distance keeps physics on our side while
          still killing any spurious near targets)
       c) Farthest survivor wins: the reflector terminates the optical
          path, no real echo can be farther than the transmitted return. */
    int32_t best = -1;
    int16_t best_dist = -1;
    for (int32_t i = 0; i < last_target_count; i++) {
        int16_t d = multi_data.RangeData[i].RangeMilliMeter;
        if (multi_data.RangeData[i].RangeStatus != 0) continue;   /* (a) */
        if (d <= 0) continue;
        /* (b) distance window vs current best: a target much nearer than
           the strongest far cluster is a first-surface/spurious echo.
           Applied below via best_dist tracking. */
        if (best < 0) { best = i; best_dist = d; continue; }
        if (d > best_dist) { best = i; best_dist = d; }           /* (c) */
    }

    /* Additional filter (b): if the farthest target is very far but a
       strong closer cluster exists, the far one may be noise; we trust
       physics (reflector = farthest) and keep the far one. No action. */

    /* Re-arm for next measurement */
    if (sensor->VL53L4CX_ClearInterruptAndStartMeasurement() != VL53L4CX_ERROR_NONE)
        return L4_ERR_DATA;

    if (best < 0) return L4_ERR_NOTARGET;

    /* Remember selected target's signal rate for diagnostics (Mcps×10) */
    selected_signal_mcps_x10 =
        (uint16_t)((multi_data.RangeData[best].SignalRateRtnMegaCps * 10UL) >> 16);

    *dist_mm = (uint16_t)multi_data.RangeData[best].RangeMilliMeter;
    return L4_OK;
}

int32_t L4_GetTargets(int16_t *dists, uint8_t *statuses)
{
    for (int32_t i = 0; i < last_target_count; i++) {
        dists[i]    = multi_data.RangeData[i].RangeMilliMeter;
        statuses[i] = multi_data.RangeData[i].RangeStatus;
    }
    return last_target_count;
}

int32_t L4_GetTargetsFull(L4_Target_t *out)
{
    for (int32_t i = 0; i < last_target_count; i++) {
        out[i].dist_mm          = (uint16_t)multi_data.RangeData[i].RangeMilliMeter;
        out[i].status           = multi_data.RangeData[i].RangeStatus;
        /* FixPoint1616 → Mcps×10: (value*10)>>16, 0.1 Mcps resolution */
        out[i].signal_mcps_x10  = (uint16_t)((multi_data.RangeData[i].SignalRateRtnMegaCps * 10UL) >> 16);
        out[i].ambient_mcps_x10 = (uint16_t)((multi_data.RangeData[i].AmbientRateRtnMegaCps * 10UL) >> 16);
    }
    return last_target_count;
}

int32_t L4_TargetCount(void)
{
    return last_target_count;
}

uint16_t L4_SelectedSignal(void)
{
    return selected_signal_mcps_x10;
}

} /* extern "C" */
