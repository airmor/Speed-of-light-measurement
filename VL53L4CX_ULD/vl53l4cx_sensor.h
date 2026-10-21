/**
 * @file    vl53l4cx_sensor.h
 * @brief   C-compatible wrapper for VL53L4CX ULD (used from main.c)
 *          Multi-target selection for the speed-of-light experiment.
 *
 * Target selection rationale (multi-echo physics):
 *   Target[0] = first-surface reflection (air path only, nearest, weak)
 *   Target[N] = transmitted beam through medium (most delayed = farthest)
 *   -> the transmitted beam we want is the farthest valid target,
 *      because the reflector terminates the optical path.
 *
 * Selection filters (applied in L4_Poll):
 *   1. RangeStatus == 0 (valid)
 *   2. Distance window: rejects targets much nearer than the reflector
 *   3. Farthest surviving target wins (reflector = last object in path)
 *
 * Signal rate of each target is exposed for diagnostics: the
 * retro-reflector's return is typically several× stronger than the
 * first-surface echo. Unit: Mcps ×10 fixed point (0.1 Mcps resolution,
 * e.g. 45 = 4.5 Mcps). Source: FixPoint1616 → (value*10)>>16.
 */
#ifndef __VL53L4CX_SENSOR_H
#define __VL53L4CX_SENSOR_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Return codes ---- */
#define L4_OK            0
#define L4_ERR_INIT     -1
#define L4_ERR_TIMEOUT  -2
#define L4_ERR_DATA     -3
#define L4_ERR_NOTARGET -4

/* Max targets VL53L4CX reports */
#define L4_MAX_TARGETS   4

/* Per-target diagnostic data from the last L4_Poll */
typedef struct {
    uint16_t dist_mm;       /* target distance (mm) */
    uint8_t  status;        /* range status (0 = valid) */
    uint16_t signal_mcps_x10;  /* return signal rate, Mcps×10 (45 = 4.5 Mcps) */
    uint16_t ambient_mcps_x10; /* ambient light rate, Mcps×10 */
} L4_Target_t;

/**
 * @brief  Initialize sensor: XSHUT reset, boot wait, DataInit,
 *         LONG distance mode, 200ms timing budget, StartMeasurement
 * @retval L4_OK or negative error
 */
int32_t L4_Init(void);

/**
 * @brief  Poll one measurement (blocking with timeout)
 *         Selects the farthest valid target automatically.
 * @param  timeout_ms: max wait for data ready
 * @param  dist_mm: selected (farthest valid) distance in mm
 * @retval L4_OK, or negative error
 */
int32_t L4_Poll(uint16_t *dist_mm, uint32_t timeout_ms);

/**
 * @brief  Get all targets from the last L4_Poll measurement
 * @param  dists: output array of distances (L4_MAX_TARGETS)
 * @param  statuses: output array of range statuses (0=valid)
 * @retval number of targets found (0..4)
 */
int32_t L4_GetTargets(int16_t *dists, uint8_t *statuses);

/**
 * @brief  Get full per-target diagnostics from last L4_Poll
 * @param  out: output array of L4_Target_t (L4_MAX_TARGETS entries)
 * @retval number of targets found (0..4)
 */
int32_t L4_GetTargetsFull(L4_Target_t *out);

/**
 * @brief  Number of targets in last measurement
 */
int32_t L4_TargetCount(void);

/**
 * @brief  Signal rate of the target selected by the last L4_Poll
 * @retval Mcps×10 (45 = 4.5 Mcps), or 0xFFFF if failed / no target
 */
uint16_t L4_SelectedSignal(void);

#ifdef __cplusplus
}
#endif

#endif /* __VL53L4CX_SENSOR_H */
