/**
 * @file    main.c
 * @brief   光速测量实验 — VL53L4CX 多目标版
 *          STM32F103C8T6 + VL53L4CX Time-of-Flight 传感器
 *
 * @par 实验原理
 *   VL53L4CX 输出最多 4 个目标的回波。透过介质时:
 *     Target(近) = 介质前表面反射 (只走空气, 干扰)
 *     Target(远) = 穿过介质打到反射板的透射光 (要测的)
 *   本程序自动选取 "有效状态中最远的目标" 作为测量值。
 *
 *   时间换算: t = 2 × d / c₀ (ps), c₀ = 0.299792458 mm/ps
 *
 *   空气光速: 已知距离 d vs 时间 t 回归, 斜率 = 2/c → c = 2/斜率
 *   介质折射率: n = 1 + (d_med - d_ref) / L
 *
 * @par 串口命令 (115200 8N1)
 *   CONT / STOP / MEAS <mm> / CALC / CLEAR / REF / MAT <mm> / AVG <n>
 *   上电自动开始连续测量。
 */
#include "stm32f10x.h"
#include "delay.h"
#include "i2c.h"
#include "uart.h"
#include "usb_cdc.h"
#include "lcd.h"
#include "vl53l4cx_sensor.h"
#include <string.h>
#include <stdlib.h>

/* millis() provided by delay.c */
extern uint32_t millis(void);

/* ---- 硬件引脚 ---- */
/* LED: PC13 | I2C: PB6/PB7 | USB CDC: PA11/PA12 | LCD: SPI1+PA3/PA4/PA8/PB1 */
/* XSHUT: PB0 (由 L4 驱动) | GPIO1: PA1 (未用, I2C 轮询) */

/* ---- 测量参数 ---- */
static uint8_t  avg_count = 32;       /* 每次测量的过采样次数 (AVG 命令可调) */
static uint8_t  continuous_mode = 1;  /* 上电自动连续测量 */

/* ---- 空气光速测量数据 ---- */
#define MAX_DATA_POINTS  64
static uint16_t air_known[MAX_DATA_POINTS];   /* 已知距离 (mm) */
static uint32_t air_time[MAX_DATA_POINTS];    /* 往返时间 (ps) */
static uint8_t  air_count = 0;

/* ---- 介质折射率测量数据 ---- */
static uint32_t medium_ref_time = 0;  /* 空气参考往返时间 (ps) */
static uint8_t  medium_ref_valid = 0;

/* ---- 光速常量 ---- */
#define C_MM_PS    0.299792458       /* 真空光速 (mm/ps) */
#define C_VACUUM   299792458.0       /* 真空光速 (m/s) */

/* ============================================================ */
/*  时间换算                                                     */
/* ============================================================ */

static uint32_t dist_to_time_ps(uint16_t distance_mm)
{
    double t_ps = (2.0 * (double)distance_mm) / C_MM_PS;
    return (uint32_t)(t_ps + 0.5);
}

/**
 * @brief  浮点定点格式化 (避免 printf 浮点库, 省 ~9KB flash)
 *         打印 value 带 decimals 位小数, 例: 1.5023
 */
static void fmt_float(char *buf, double value, uint8_t decimals)
{
    uint32_t scale = 1;
    for (uint8_t i = 0; i < decimals; i++) scale *= 10;

    int64_t scaled = (int64_t)(value * scale + (value >= 0 ? 0.5 : -0.5));
    int32_t  ipart = (int32_t)(scaled / (int64_t)scale);
    uint32_t fpart = (uint32_t)(scaled < 0 ? -scaled : scaled) % scale;

    char *p = buf;
    if (value < 0 && ipart == 0) *p++ = '-';
    else if (ipart < 0)          *p++ = '-';

    /* 整数部分 */
    char itmp[12];
    int  n = 0;
    uint32_t u = (uint32_t)(ipart < 0 ? -ipart : ipart);
    if (u == 0) itmp[n++] = '0';
    while (u) { itmp[n++] = '0' + u % 10; u /= 10; }
    while (n) *p++ = itmp[--n];

    /* 小数部分 */
    if (decimals) {
        *p++ = '.';
        char ftmp[8];
        for (int i = decimals - 1; i >= 0; i--) {
            ftmp[i] = '0' + fpart % 10;
            fpart /= 10;
        }
        for (int i = 0; i < decimals; i++) *p++ = ftmp[i];
    }
    *p = '\0';
}

/* ============================================================ */
/*  传感器测量 (最远有效目标 + 平均)                              */
/* ============================================================ */

/**
 * @brief  读取一次测量 (avg_count 次平均)
 * @param  dist: 选定目标的平均距离 (mm)
 * @param  n_targets: 本次目标数 (信息)
 * @retval 0 成功
 */
/**
 * @brief  读取一次测量: N 次采样 × 多目标 → 全体读数排序聚类 →
 *         一致性筛选 + 最远簇 = 反射板 → 簇内截尾均值
 *
 *         跨样本对比选择目标 (比逐次选最远更可靠):
 *         - 真实目标 (反射板/介质前表面) 每次采样都稳定出现
 *           → 形成高出现率簇 (读数数 ≥ 采样数/2)
 *         - 噪声毛刺/偶发错误目标 只在少数采样中出现 → 被剔除
 *         - 反射板是光路终点 → 合格簇中最远的即透射回波
 *         - 若无一簇合格 (目标晃动), 退回出现率最高的簇
 *
 *         簇内再做截尾均值 (去两端各25%) 压残余噪声。
 * @param  dist: 滤波后的稳定距离 (mm)
 * @param  spread: 选中簇的极差 (mm), 稳定性指标
 * @param  sig_out: 选中簇的平均信号强度 (Mcps×10, 45=4.5Mcps)
 * @retval 0 成功
 */
#define AVG_MAX_SAMPLES  50
#define CLUSTER_GAP_MM   12     /* 读数间隔超过此值分簇 (mm) */
#define READINGS_MAX     (AVG_MAX_SAMPLES * L4_MAX_TARGETS)

static uint16_t readings[READINGS_MAX];
static uint16_t reading_sigs[READINGS_MAX];

/* 聚类诊断信息 (供串口/LCD) */
static struct {
    uint8_t n_samples;    /* 完成的采样次数 */
    uint8_t n_clusters;   /* 发现的簇数 */
    uint8_t sel_count;    /* 选中簇的读数个数 */
} meas_diag;

static uint8_t read_measurement(uint16_t *dist, int32_t *last_err,
                                uint16_t *spread, uint16_t *sig_out)
{
    uint16_t n_readings = 0;
    uint16_t n_samples = 0;
    int32_t  err = L4_OK;
    uint8_t consecutive_timeouts = 0;
    uint8_t retried = 0;

    /* ---- 采样: 收集每次测量的全部有效目标 ---- */
    for (uint8_t attempts = 0; attempts < avg_count; ) {
        attempts++;
        uint16_t d;
        int32_t r = L4_Poll(&d, 1000);
        consecutive_timeouts = r == L4_ERR_TIMEOUT ? consecutive_timeouts + 1 : 0;
        if (consecutive_timeouts == 2) {
            /* Restart once, collecting a fresh batch after XSHUT reset. */
            err = L4_ERR_TIMEOUT;
            if (retried) break;
            retried = 1;
            consecutive_timeouts = attempts = 0;
            n_samples = n_readings = 0;
            err = L4_Init();
            if (err != L4_OK) break;
            continue;
        }
        if (r != L4_OK) { err = r; continue; }
        n_samples++;

        L4_Target_t tg[L4_MAX_TARGETS];
        int32_t n = L4_GetTargetsFull(tg);
        for (int32_t j = 0; j < n && n_readings < READINGS_MAX; j++) {
            /* 过滤: 有效状态 + 距离 20~8000mm (真实测量不会 <20mm,
               近处读数是盖玻片/镜头串扰的假目标) */
            if (tg[j].status == 0 && tg[j].dist_mm >= 20 && tg[j].dist_mm < 8000) {
                readings[n_readings]     = tg[j].dist_mm;
                reading_sigs[n_readings] = tg[j].signal_mcps_x10;
                n_readings++;
            }
        }
    }
    meas_diag.n_samples = (uint8_t)n_samples;

    if (last_err) *last_err = err;
    if (n_samples < 4 || n_readings == 0) return 1;

    /* ---- 插入排序 (按距离, 信号同步移动) ---- */
    for (uint16_t i = 1; i < n_readings; i++) {
        uint16_t key = readings[i], keys = reading_sigs[i];
        int32_t j = (int32_t)i - 1;
        while (j >= 0 && readings[j] > key) {
            readings[j + 1]     = readings[j];
            reading_sigs[j + 1] = reading_sigs[j];
            j--;
        }
        readings[j + 1]     = key;
        reading_sigs[j + 1] = keys;
    }

    /* ---- 聚类 + 选簇 ----
       合格: 出现率 ≥ 50% (簇内读数数 ≥ 采样数/2)
       候选: 全部合格簇 (按距离升序)
       多次内反射淘汰: 介质内 3 次以上弹射的回波比透射主回波更远,
         但强度只有主回波的 ~0.16% (0.04² 衰减)。规则:
         最远合格簇的信号 < 次远合格簇信号的 1/8 → 判为多次反射, 丢弃,
         改选次远簇。
       选簇: 从最远的合格簇开始, 依次应用上述信号检验 */
    uint16_t majority = n_samples / 2;
    if (majority < 1) majority = 1;

    /* 合格簇列表 (最多 4 个: 前表面/透射/3弹/5弹) */
    struct { int32_t lo, hi; uint32_t sig_sum; } qual[4];
    uint8_t n_qual = 0;
    uint16_t best_cnt = 0;               /* 最大簇 (fallback) */
    int32_t  best_lo = 0, best_hi = 0;
    uint8_t  n_clusters = 0;

    uint16_t cur_lo = 0;
    for (uint16_t i = 1; i <= n_readings; i++) {
        if (i == n_readings ||
            (readings[i] - readings[i - 1]) > CLUSTER_GAP_MM) {
            uint16_t cnt = i - cur_lo;
            n_clusters++;
            if (cnt >= majority && n_qual < 4) {   /* 合格簇, 按距离升序追加 */
                qual[n_qual].lo = cur_lo;
                qual[n_qual].hi = i;
                qual[n_qual].sig_sum = 0;
                for (uint16_t j = cur_lo; j < i; j++)
                    qual[n_qual].sig_sum += reading_sigs[j];
                n_qual++;
            }
            if (cnt > best_cnt) {
                best_cnt = cnt;
                best_lo = cur_lo;
                best_hi = i;
            }
            cur_lo = i;
        }
    }
    meas_diag.n_clusters = n_clusters;

    /* ---- 从最远合格簇回退选择 (多次内反射淘汰) ----
       物理边界 (距离平方衰减 + 界面反射率):
       - 前表面簇可能比透射簇强最多 ~75x (近介质50mm + 远反射板2m)
       - 多次内反射簇 (3次弹) 固定衰减 ~600x vs 透射主回波
       阈值 128x: 两个分布之间, 双侧留 >2x 余量
       规则: 簇 i (更远) 的平均信号 < 簇 i-1 的 1/128 → 多次反射 */
    int32_t sel_lo = -1, sel_hi = -1;
    if (n_qual > 0) {
        int8_t pick = n_qual - 1;               /* 从最远开始 */
        while (pick > 0) {
            uint32_t far_cnt  = qual[pick].hi - qual[pick].lo;
            uint32_t near_cnt = qual[pick - 1].hi - qual[pick - 1].lo;
            uint32_t far_sig  = qual[pick].sig_sum / far_cnt;
            uint32_t near_sig = qual[pick - 1].sig_sum / near_cnt;
            /* 信号弱 128 倍以上 → 多次内反射, 回退 */
            if (near_sig > 0 && far_sig * 128 < near_sig) {
                pick--;
            } else break;
        }
        sel_lo = qual[pick].lo;
        sel_hi = qual[pick].hi;
    }

    if (sel_lo < 0) { sel_lo = best_lo; sel_hi = best_hi; }
    meas_diag.sel_count = (uint8_t)(sel_hi - sel_lo);

    /* ---- 簇内截尾均值 (去两端各 25%) ---- */
    uint16_t cn = (uint16_t)(sel_hi - sel_lo);
    uint16_t k = cn / 4;
    uint32_t sum = 0;
    for (uint16_t i = sel_lo + k; i < sel_hi - k; i++) sum += readings[i];
    uint16_t used = cn - 2 * k;
    *dist = used ? (uint16_t)(sum / used) : readings[sel_lo + cn / 2];

    /* 簇内极差 (稳定性指标) */
    if (spread) *spread = readings[sel_hi - 1] - readings[sel_lo];

    /* 簇内平均信号强度 */
    if (sig_out) {
        uint32_t ssig = 0;
        for (uint16_t i = sel_lo; i < sel_hi; i++) ssig += reading_sigs[i];
        *sig_out = (uint16_t)(ssig / cn);
    }

    return 0;
}

/* ============================================================ */
/*  LED                                                          */
/* ============================================================ */

static void led_on(void)  { GPIO_ResetBits(GPIOC, GPIO_Pin_13); }
static void led_off(void) { GPIO_SetBits(GPIOC, GPIO_Pin_13);   }
static void led_toggle(void)
{
    if (GPIO_ReadOutputDataBit(GPIOC, GPIO_Pin_13)) led_on();
    else led_off();
}

static void led_init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    GPIO_InitStruct.GPIO_Pin   = GPIO_Pin_13;
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOC, &GPIO_InitStruct);
    led_off();
}

/* ============================================================ */
/*  LCD 显示函数 (静态布局一次 + 数值局部刷新)                   */
/* ============================================================ */

static uint8_t meas_layout_drawn = 0;

static void lcd_meas_layout(void)
{
    LCD_Clear(LCD_BLACK);
    LCD_Print(6, 0, "Light Speed", LCD_CYAN, LCD_BLACK);
    LCD_Print(0, 2, "Mode:", LCD_WHITE, LCD_BLACK);
    /* 标签、数值和单位共用 8x16 字符网格。 */
    LCD_Print(0, 4,  "Dist", LCD_WHITE, LCD_BLACK);
    LCD_Print(0, 7,  "Trip", LCD_WHITE, LCD_BLACK);
    LCD_Print(0, 10, "1Way", LCD_WHITE, LCD_BLACK);
    LCD_Print(15, 4,  "mm", LCD_GRAY, LCD_BLACK);
    LCD_Print(15, 7,  "ps", LCD_GRAY, LCD_BLACK);
    LCD_Print(15, 10, "ps", LCD_GRAY, LCD_BLACK);
    /* 稳定性 + 光强诊断行 */
    LCD_Print(0, 13, "IQR:", LCD_WHITE, LCD_BLACK);
    LCD_Print(7, 13, "mm", LCD_GRAY, LCD_BLACK);
    LCD_Print(11, 13, "Sig:", LCD_WHITE, LCD_BLACK);
    LCD_Print(16, 13, "Mcps", LCD_GRAY, LCD_BLACK);
    LCD_Print(0, 15, "Targets:", LCD_WHITE, LCD_BLACK);
    LCD_Print(0, 17, "T0:", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(8, 17, "T1:", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(16, 17, "T2:", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(0, 19, "HELP: cmd list", LCD_DARKGRAY, LCD_BLACK);
    meas_layout_drawn = 1;
}

/**
 * @brief  显示测量结果 + IQR + 光强 + 全部目标 (诊断)
 * @param  spread_mm: IQR 类指标 (中间50%样本极差, mm), 0xFFFF=无效
 * @param  sig_x10: 选中目标信号强度, Mcps×10 (45 = 4.5 Mcps), 0xFFFF=无效
 */
static void lcd_show_meas(const char *mode, uint16_t dist, uint32_t time_ps,
                          uint16_t spread_mm, uint16_t sig_x10)
{
    if (!meas_layout_drawn) lcd_meas_layout();

    LCD_FillRect(6 * 8, 2 * 16, 10 * 8, 16, LCD_BLACK);
    LCD_Print(6, 2, mode, LCD_YELLOW, LCD_BLACK);

    /* Clear the previous digits when a reading becomes shorter. */
    LCD_FillRect(6 * 8, 4 * 16, 8 * 8, 16, LCD_BLACK);
    LCD_PrintInt(6, 4, dist, LCD_GREEN, LCD_BLACK);
    LCD_FillRect(6 * 8, 7 * 16, 8 * 8, 16, LCD_BLACK);
    LCD_PrintInt(6, 7, time_ps, LCD_GREEN, LCD_BLACK);
    LCD_FillRect(6 * 8, 10 * 16, 8 * 8, 16, LCD_BLACK);
    LCD_PrintInt(6, 10, time_ps / 2, LCD_GREEN, LCD_BLACK);
    /* IQR 行: 稳定 (≤3mm 绿) / 波动 (≤10mm 黄) / 不稳 (>10mm 红) */
    LCD_FillRect(4 * 8, 13 * 16, 3 * 8, 16, LCD_BLACK);
    if (spread_mm != 0xFFFF) {
        uint16_t iqr_color = (spread_mm <= 3) ? LCD_GREEN :
                             (spread_mm <= 10) ? LCD_YELLOW : LCD_RED;
        LCD_PrintInt(4, 13, spread_mm, iqr_color, LCD_BLACK);
    } else {
        LCD_Print(4, 13, "--", LCD_DARKGRAY, LCD_BLACK);
    }

    /* 光强行: TB=200ms 四级信号等级 (Mcps×10 定点)
       4.0~12.0 Mcps 绿(完美: σ≈0.1-0.4mm) / 1.2~4.0 黄(可信: 远端或衰减介质)
       ≥15.0 红+SAT(饱和: 太近/膜太大) / <1.2 橙(弱: 打偏/衰减)
       显示保留 1 位小数 (0.1 Mcps 分辨率, FixPoint1616 天然精度) */
    LCD_FillRect(15 * 8, 13 * 16, 6 * 8, 16, LCD_BLACK);
    if (sig_x10 != 0xFFFF) {
        uint16_t sig_color;
        if (sig_x10 >= 150)      sig_color = LCD_RED;     /* saturation ≥15.0 */
        else if (sig_x10 >= 40)  sig_color = LCD_GREEN;   /* excellent ≥4.0   */
        else if (sig_x10 >= 12)  sig_color = LCD_YELLOW;  /* good ≥1.2        */
        else                     sig_color = LCD_ORANGE;  /* poor <1.2        */
        LCD_PrintFloat(15, 13, sig_x10 / 10.0, 1, sig_color, LCD_BLACK);
        /* 饱和警示: 值后加 SAT 标记 */
        if (sig_x10 >= 150) {
            LCD_Print(21, 13, "SAT", LCD_RED, LCD_BLACK);
        } else {
            LCD_FillRect(21 * 8, 13 * 16, 3 * 8, 16, LCD_BLACK);
        }
    } else {
        LCD_Print(15, 13, "--", LCD_DARKGRAY, LCD_BLACK);
    }

    /* 目标数 + 各目标距离 (小字体诊断行) */
    LCD_FillRect(9 * 8, 15 * 16, 6 * 8, 16, LCD_BLACK);
    LCD_PrintInt(9, 15, L4_TargetCount(), LCD_CYAN, LCD_BLACK);
    LCD_Print(13, 15, "(max=sel)", LCD_DARKGRAY, LCD_BLACK);

    L4_Target_t tg[L4_MAX_TARGETS];
    int32_t  n = L4_GetTargetsFull(tg);
    LCD_FillRect(0, 17 * 16, 24 * 8, 16, LCD_BLACK);
    LCD_Print(0, 17, "T0:", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(8, 17, "T1:", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(16, 17, "T2:", LCD_DARKGRAY, LCD_BLACK);
    if (n > 0) LCD_PrintInt(3, 17, tg[0].dist_mm, tg[0].status ? LCD_ORANGE : LCD_DARKGRAY, LCD_BLACK);
    if (n > 1) LCD_PrintInt(11, 17, tg[1].dist_mm, tg[1].status ? LCD_ORANGE : LCD_DARKGRAY, LCD_BLACK);
    if (n > 2) LCD_PrintInt(19, 17, tg[2].dist_mm, tg[2].status ? LCD_ORANGE : LCD_DARKGRAY, LCD_BLACK);
}

static void lcd_show_air_result(double c_measured, double error_pct, uint8_t npts)
{
    meas_layout_drawn = 0;
    LCD_Clear(LCD_BLACK);
    LCD_Print(7, 0, "Air Result", LCD_CYAN, LCD_BLACK);
    LCD_Print(0, 3, "Data Points:", LCD_WHITE, LCD_BLACK);
    LCD_PrintInt(13, 3, npts, LCD_GREEN, LCD_BLACK);
    LCD_Print(0, 6, "Speed of Light:", LCD_WHITE, LCD_BLACK);
    LCD_PrintFloat(0, 8, c_measured / 1e6, 2, LCD_GREEN, LCD_BLACK);
    LCD_Print(12, 8, "Mm/s", LCD_GRAY, LCD_BLACK);
    LCD_Print(0, 10, "c0 = 299.79 Mm/s", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(0, 13, "Error:", LCD_WHITE, LCD_BLACK);
    LCD_PrintFloat(7, 13, error_pct, 4, LCD_RED, LCD_BLACK);
    LCD_Print(16, 13, "%", LCD_GRAY, LCD_BLACK);
    LCD_Print(0, 18, "HELP for commands", LCD_DARKGRAY, LCD_BLACK);
}

static void lcd_show_medium(double n, double c_medium)
{
    meas_layout_drawn = 0;
    LCD_Clear(LCD_BLACK);
    LCD_Print(6, 0, "Medium Result", LCD_CYAN, LCD_BLACK);
    LCD_Print(0, 4, "Refractive Index:", LCD_WHITE, LCD_BLACK);
    LCD_PrintFloat(0, 6, n, 4, LCD_GREEN, LCD_BLACK);
    LCD_Print(0, 9, "Speed in Medium:", LCD_WHITE, LCD_BLACK);
    LCD_PrintFloat(0, 11, c_medium / 1e6, 2, LCD_GREEN, LCD_BLACK);
    LCD_Print(12, 11, "Mm/s", LCD_GRAY, LCD_BLACK);
    LCD_Print(0, 14, "c0 = 299.79 Mm/s", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(0, 18, "HELP for commands", LCD_DARKGRAY, LCD_BLACK);
}

/* ============================================================ */
/*  命令处理                                                     */
/* ============================================================ */

static void cmd_help(void)
{
    UART_Printf("\r\n");
    UART_Printf("=== Light Speed Experiment (VL53L4CX) ===\r\n");
    UART_Printf("Output: round-trip time (ps), farthest valid target\r\n");
    UART_Printf("Commands:\r\n");
    UART_Printf("  HELP / CONT / STOP / POINT <id>\r\n");
    UART_Printf("  MEAS <mm>   - air data point at known distance\r\n");
    UART_Printf("  CALC        - linear regression -> speed of light\r\n");
    UART_Printf("  CLEAR       - clear air data\r\n");
    UART_Printf("  REF         - air reference (no medium)\r\n");
    UART_Printf("  MAT <mm>    - medium thickness mm -> refractive index\r\n");
    UART_Printf("  AVG <n>     - oversample count (now %d)\r\n", avg_count);
    UART_Printf("Filter: sort, drop 25%% high+low, mean of middle 50%%\r\n");
    UART_Printf("TB=200ms: 32 samples takes ~7s per reading\r\n");
    UART_Printf("\r\n");
}

/* ---- 空气光速测量 ---- */

static void cmd_air_meas(uint16_t known_mm)
{
    uint16_t sensor_mm;
    uint32_t time_ps;
    uint8_t  ret;
    uint16_t spread = 0xFFFF;
    uint16_t sig = 0xFFFF;
    int32_t  e;

    if (air_count >= MAX_DATA_POINTS) {
        UART_Printf("ERROR,buffer full, CLEAR first\r\n");
        return;
    }

    UART_Printf("MEASURING (%d samples)...\r\n", avg_count);
    led_on();
    ret = read_measurement(&sensor_mm, &e, &spread, &sig);
    led_off();

    if (ret != 0) {
        UART_Printf("  poll err=%d\r\n", (int)e);
        UART_Printf("ERROR,measure failed\r\n");
        return;
    }
    UART_Printf("  clusters=%d sel=%d/%d IQR=%dmm sig=%d.%dMcps\r\n",
                (int)meas_diag.n_clusters, (int)meas_diag.sel_count,
                (int)meas_diag.n_samples, (int)spread,
                (int)(sig / 10), (int)(sig % 10));

    time_ps = dist_to_time_ps(sensor_mm);
    air_known[air_count] = known_mm;
    air_time[air_count]  = time_ps;
    air_count++;

    L4_Target_t tg[L4_MAX_TARGETS];
    int32_t n = L4_GetTargetsFull(tg);

    UART_Printf("DATA,%d,%d,%lu,%lu\r\n",
                known_mm, sensor_mm, time_ps, time_ps / 2);
    UART_Printf("  targets=%d:", (int)n);
    for (int32_t i = 0; i < n; i++)
        UART_Printf(" [%d]=%dmm(st%d,sig%d.%d)",
                    (int)i, (int)tg[i].dist_mm,
                    (int)tg[i].status,
                    (int)(tg[i].signal_mcps_x10 / 10),
                    (int)(tg[i].signal_mcps_x10 % 10));
    UART_Printf("\r\n");

    lcd_show_meas("Air Meas", known_mm, time_ps, spread, sig);
}

static void cmd_air_calc(void)
{
    if (air_count < 2) {
        UART_Printf("ERROR,need >= 2 points (now %d)\r\n", air_count);
        return;
    }

    double sum_x = 0, sum_y = 0, sum_xy = 0, sum_x2 = 0;
    for (uint8_t i = 0; i < air_count; i++) {
        double x = air_known[i];
        double y = air_time[i];
        sum_x  += x;
        sum_y  += y;
        sum_xy += x * y;
        sum_x2 += x * x;
    }

    double n = (double)air_count;
    double mean_x = sum_x / n;
    double mean_y = sum_y / n;
    double slope     = (sum_xy - n * mean_x * mean_y) / (sum_x2 - n * mean_x * mean_x);
    double intercept = mean_y - slope * mean_x;

    /* slope = 2/c in ps/mm, physically ~6.67 (c=3e8 m/s).
       Reject pathological fits (points at same distance etc.):
       slope < 1.0 → c > 2e9 m/s (unphysical); slope > 20 → c < 1e8 */
    if (slope < 1.0 || slope > 20.0) {
        char b[16]; fmt_float(b, slope, 6);
        UART_Printf("ERROR,bad slope: %s (expect ~6.67)\r\n", b);
        return;
    }

    double c_measured = 2.0 / slope * 1e9;   /* m/s */
    double error_percent = (c_measured - C_VACUUM) / C_VACUUM * 100.0;

    char b_slope[20], b_inter[20], b_c[20], b_err[20];
    fmt_float(b_slope, slope, 6);
    fmt_float(b_inter, intercept, 4);
    fmt_float(b_c, c_measured, 4);
    fmt_float(b_err, error_percent, 4);

    UART_Printf("\r\n=== Air Speed of Light ===\r\n");
    UART_Printf("points: %d\r\n", air_count);
    UART_Printf("fit: t = %s d + %s\r\n", b_slope, b_inter);
    UART_Printf("c = %s m/s\r\n", b_c);
    UART_Printf("c0 = 299792458.0000 m/s\r\n");
    UART_Printf("error = %s %%\r\n", b_err);
    UART_Printf("RESULT_AIR,%s,%s,%s,%s\r\n", b_slope, b_inter, b_c, b_err);

    lcd_show_air_result(c_measured, error_percent, air_count);
}

static void cmd_air_clear(void)
{
    air_count = 0;
    UART_Printf("OK,cleared\r\n");
}

/* ---- 介质折射率测量 ---- */

static void cmd_medium_ref(void)
{
    uint16_t dist;
    uint32_t time_ps;
    uint8_t  ret;
    uint16_t spread = 0xFFFF;
    uint16_t sig = 0xFFFF;
    int32_t  e;

    UART_Printf("MEASURING_REF (%d samples)...\r\n", avg_count);
    led_on();
    ret = read_measurement(&dist, &e, &spread, &sig);
    led_off();

    if (ret != 0) {
        UART_Printf("  poll err=%d\r\n", (int)e);
        UART_Printf("ERROR,ref measure failed\r\n");
        return;
    }
    UART_Printf("  clusters=%d sel=%d/%d IQR=%dmm sig=%d.%dMcps\r\n",
                (int)meas_diag.n_clusters, (int)meas_diag.sel_count,
                (int)meas_diag.n_samples, (int)spread,
                (int)(sig / 10), (int)(sig % 10));

    time_ps = dist_to_time_ps(dist);
    medium_ref_time = time_ps;
    medium_ref_valid = 1;

    UART_Printf("REF,%d,%lu,%lu\r\n", dist, time_ps, time_ps / 2);
    lcd_show_meas("Air Ref", dist, time_ps, spread, sig);
}

static void cmd_medium_mat(uint16_t thickness_mm)
{
    uint16_t dist;
    uint32_t time_ps;
    uint8_t  ret;
    uint16_t spread = 0xFFFF;
    uint16_t sig = 0xFFFF;
    int32_t  e;

    if (!medium_ref_valid) {
        UART_Printf("ERROR,run REF first\r\n");
        return;
    }

    UART_Printf("MEASURING_MAT (%d samples)...\r\n", avg_count);
    led_on();
    ret = read_measurement(&dist, &e, &spread, &sig);
    led_off();

    if (ret != 0) {
        UART_Printf("  poll err=%d\r\n", (int)e);
        UART_Printf("ERROR,medium measure failed\r\n");
        return;
    }
    UART_Printf("  clusters=%d sel=%d/%d IQR=%dmm sig=%d.%dMcps\r\n",
                (int)meas_diag.n_clusters, (int)meas_diag.sel_count,
                (int)meas_diag.n_samples, (int)spread,
                (int)(sig / 10), (int)(sig % 10));

    time_ps = dist_to_time_ps(dist);
    /* 参考距离从参考时间反算 (mm) */
    int32_t d_ref_mm = (int32_t)(medium_ref_time * C_MM_PS / 2.0 + 0.5);
    int32_t delta_d = (int32_t)dist - d_ref_mm;

    /* 物理合理性检查: 0 < Δd < 0.7L (n_max≈1.7 玻璃类) */
    if (delta_d <= 0) {
        UART_Printf("ERROR,delta=%d <= 0, check target/medium\r\n", (int)delta_d);
        return;
    }
    if ((uint32_t)delta_d > (uint32_t)(thickness_mm * 7 / 10)) {
        UART_Printf("ERROR,delta=%d too large (>0.7L=%d)\r\n",
                    (int)delta_d, (int)(thickness_mm * 7 / 10));
        return;
    }

    double n = 1.0 + (double)delta_d / (double)thickness_mm;
    double c_medium = C_VACUUM / n;

    UART_Printf("\r\n=== Medium Result ===\r\n");
    UART_Printf("thickness: %d mm\r\n", thickness_mm);
    UART_Printf("d_ref: %d mm, d_med: %d mm, delta: %d mm\r\n",
                (int)d_ref_mm, (int)dist, (int)delta_d);
    UART_Printf("t_ref: %lu ps, t_med: %lu ps\r\n",
                medium_ref_time, time_ps);
    {
        char b_n[16], b_v[16];
        fmt_float(b_n, n, 4);
        fmt_float(b_v, c_medium, 4);
        UART_Printf("n = 1 + delta/L = %s\r\n", b_n);
        UART_Printf("v = c0/n = %s m/s\r\n", b_v);
        UART_Printf("RESULT_MED,%d,%lu,%lu,%s,%s\r\n",
                    thickness_mm, medium_ref_time, time_ps, b_n, b_v);
    }

    lcd_show_medium(n, c_medium);
}

/* ---- 连续测量模式 ---- */

/* A tagged point starts a new acquisition after the request is received. */
static void emit_measurement(const char *request_id)
{
    uint16_t dist;
    uint32_t time_ps;
    int32_t  err = L4_OK;
    uint16_t spread = 0xFFFF;
    uint16_t sig = 0xFFFF;
    uint8_t  r = read_measurement(&dist, &err, &spread, &sig);
    if (r == 0) {
        time_ps = dist_to_time_ps(dist);
        /* 全目标诊断: 距离 + 状态 + 信号强度 (反射膜应明显强) */
        L4_Target_t tg[L4_MAX_TARGETS];
        int32_t  n = L4_GetTargetsFull(tg);
        if (request_id) UART_Printf("POINT,%s", request_id);
        else UART_Printf("CONT");
        UART_Printf(",%d,%lu,%lu", dist, time_ps, time_ps / 2);
        UART_Printf(",tgts=%d", (int)n);
        for (int32_t i = 0; i < n; i++)
            UART_Printf(",t%d=%dmm/s%d/sig%d.%d",
                        (int)i, (int)tg[i].dist_mm,
                        (int)tg[i].status,
                        (int)(tg[i].signal_mcps_x10 / 10),
                        (int)(tg[i].signal_mcps_x10 % 10));
        UART_Printf(",spr=%d", (int)spread);
        UART_Printf(",sig=%d.%d", (int)(sig / 10), (int)(sig % 10));
        UART_Printf(",clu=%d/%d", (int)meas_diag.sel_count,
                    (int)meas_diag.n_samples);
        UART_Printf(",clusters=%d,avg=%d\r\n", (int)meas_diag.n_clusters, (int)avg_count);
        lcd_show_meas("Cont", dist, time_ps, spread, sig);
    } else {
        if (request_id) UART_Printf("POINT,%s,ERR,%d\r\n", request_id, (int)err);
        else UART_Printf("CONT,ERR,%d\r\n", (int)err);
    }
}

/* Each FRAME is one poll attempt. Targets are sent before any host filtering. */
static uint8_t raw_stream = 1;
static uint32_t frame_sequence;
static void stream_frame(void)
{
    static uint8_t timeouts;
    uint16_t preview_mm = 0;
    int32_t status = L4_Poll(&preview_mm, 1000);
    uint32_t tick = millis();
    L4_Target_t targets[L4_MAX_TARGETS];
    int32_t count = L4_GetTargetsFull(targets);
    UART_Printf("FRAME,%lu,%lu,%d,%d", ++frame_sequence, tick, (int)status, (int)count);
    for (int32_t i = 0; i < count; ++i) {
        UART_Printf(",%d/%d/%u/%u", (int)(int16_t)targets[i].dist_mm, (int)targets[i].status,
                    (unsigned)targets[i].signal_mcps_x10, (unsigned)targets[i].ambient_mcps_x10);
    }
    UART_Printf("\r\n");
    if (status == L4_OK) {
        lcd_show_meas("Raw", preview_mm, dist_to_time_ps(preview_mm), 0xffff, L4_SelectedSignal());
    }
    timeouts = status == L4_ERR_TIMEOUT ? timeouts + 1 : 0;
    if (timeouts == 2) {
        timeouts = 0;
        UART_Printf("REINIT,%d\r\n", (int)L4_Init());
    }
}
static void cmd_continuous(void)
{
    raw_stream = 0;
    continuous_mode = 1;
    UART_Printf("CONT_MODE_ON\r\n");
}

static void cmd_stop(void)
{
    continuous_mode = 0;
    UART_Printf("CONT_MODE_OFF\r\n");
}

/* ---- 命令解析 ---- */

static void process_command(char *cmd)
{
    char *token;
    char *arg;

    for (uint16_t i = 0; cmd[i]; i++) {
        if (cmd[i] >= 'a' && cmd[i] <= 'z')
            cmd[i] -= 32;
    }

    token = strtok(cmd, " ,\r\n");
    if (!token) return;

    if (strcmp(token, "HELP") == 0) {
        cmd_help();
    }
    else if (strcmp(token, "RAW") == 0) {
        raw_stream = 1;
        continuous_mode = 1;
        UART_Printf("RAW,1\r\n");
    }
    else if (strcmp(token, "MARK") == 0) {
        arg = strtok(NULL, " ,\r\n");
        if (raw_stream && arg && strlen(arg) <= 16 && strspn(arg, "0123456789") == strlen(arg))
            UART_Printf("MARK,%s,%lu\r\n", arg, frame_sequence);
    }
    else if (strcmp(token, "CONT") == 0) {
        cmd_continuous();
    }
    else if (strcmp(token, "STOP") == 0) {
        cmd_stop();
    }
    else if (strcmp(token, "POINT") == 0) {
        arg = strtok(NULL, " ,\r\n");
        if (arg && strlen(arg) <= 16 && strspn(arg, "0123456789") == strlen(arg))
            emit_measurement(arg);
        else UART_Printf("ERROR,usage: POINT <numeric id>\r\n");
    }
    else if (strcmp(token, "AVG") == 0) {
        arg = strtok(NULL, " ,\r\n");
        if (arg) {
            int n = atoi(arg);
            if (n >= 3 && n <= 50) {
                avg_count = (uint8_t)n;
                UART_Printf("OK,avg=%d (median+trimmed mean over %d samples)\r\n",
                             avg_count, avg_count);
            } else {
                UART_Printf("ERROR,range 3-50 (3 = minimum for median)\r\n");
            }
        }
    }
    else if (strcmp(token, "MEAS") == 0) {
        arg = strtok(NULL, " ,\r\n");
        if (arg) cmd_air_meas((uint16_t)atoi(arg));
        else UART_Printf("ERROR,usage: MEAS <mm>\r\n");
    }
    else if (strcmp(token, "CALC") == 0) {
        cmd_air_calc();
    }
    else if (strcmp(token, "CLEAR") == 0) {
        cmd_air_clear();
    }
    else if (strcmp(token, "REF") == 0) {
        cmd_medium_ref();
    }
    else if (strcmp(token, "MAT") == 0) {
        arg = strtok(NULL, " ,\r\n");
        if (arg) cmd_medium_mat((uint16_t)atoi(arg));
        else UART_Printf("ERROR,usage: MAT <mm>\r\n");
    }
    else {
        UART_Printf("ERROR,unknown: %s (HELP)\r\n", token);
    }
}

/* ============================================================ */
/*  主函数                                                       */
/* ============================================================ */

int main(void)
{
    char cmd_buf[128];

    /* ---- 初始化 ---- */
    Delay_Init();
    led_init();
    CDC_Init();
    I2C_Init();
    LCD_Init();

    /* LCD 欢迎界面 */
    LCD_Clear(LCD_BLACK);
    LCD_Print(6, 1, "Light Speed", LCD_CYAN, LCD_BLACK);
    LCD_Print(8, 2, "VL53L4CX v1.0", LCD_GRAY, LCD_BLACK);
    LCD_Print(3, 5, "STM32F103+ToF", LCD_YELLOW, LCD_BLACK);
    LCD_Print(9, 8, "Init...", LCD_WHITE, LCD_BLACK);

    led_on();
    UART_Printf("\r\n=== Light Speed v1.0 (VL53L4CX) ===\r\n");

    /* ---- 初始化 VL53L4CX (含 1.5s 启动等待) ---- */
    LCD_Print(9, 10, "Step 1: boot", LCD_WHITE, LCD_BLACK);
    int32_t ret = L4_Init();
    if (ret != L4_OK) {
        UART_Printf("ERROR,VL53L4CX init failed: %d\r\n", (int)ret);
        LCD_Print(9, 10, "Step 1: FAIL ", LCD_RED, LCD_BLACK);
        LCD_Print(0, 12, "Init failed! code:", LCD_RED, LCD_BLACK);
        LCD_PrintInt(18, 12, ret, LCD_RED, LCD_BLACK);
        LCD_Print(0, 14, "Check wiring:", LCD_WHITE, LCD_BLACK);
        LCD_Print(0, 15, "VCC=3.3V GND", LCD_YELLOW, LCD_BLACK);
        LCD_Print(0, 16, "SCL=PB6 SDA=PB7", LCD_YELLOW, LCD_BLACK);
        while (1) {
            led_toggle();
            Delay_ms(200);
        }
    }

    UART_Printf("VL53L4CX init OK!\r\n");
    led_off();
    Delay_ms(100);

    /* LCD 就绪 */
    LCD_Clear(LCD_BLACK);
    LCD_Print(9, 5, "Ready!", LCD_GREEN, LCD_BLACK);
    LCD_Print(0, 8, "Auto measuring...", LCD_CYAN, LCD_BLACK);
    LCD_Print(0, 10, "STOP: pause", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(0, 12, "MEAS <mm>: air", LCD_DARKGRAY, LCD_BLACK);
    LCD_Print(0, 14, "REF/MAT: medium", LCD_DARKGRAY, LCD_BLACK);

    cmd_help();

    /* ---- 主循环 ---- */
    uint32_t cont_timer = 0;
    while (1) {
        if (CDC_GetLine(cmd_buf, sizeof(cmd_buf))) process_command(cmd_buf);

        /* 连续测量: 每周期完成 avg_count 次过采样 + 中位数滤波 */
        if (continuous_mode) {
            if (raw_stream) {
                stream_frame();
                led_toggle();
            } else if (cont_timer == 0 || (millis() - cont_timer) >= 1000) {
                cont_timer = millis();

                emit_measurement(NULL);
                led_toggle();
            }
        }

        Delay_ms(1);
    }
}
