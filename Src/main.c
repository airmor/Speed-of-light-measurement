/**
 * @file    main.c
 * @brief   光速测量实验 — 输出光的往返飞行时间
 *          STM32F103C8T6 + VL53L0X Time-of-Flight 传感器
 *
 * @par 实验原理
 *   VL53L0X 测量 940nm 激光脉冲的往返飞行时间 t，内部按
 *   d = c₀ × t / 2  (c₀ = 真空光速) 转换为距离 (mm)。
 *
 *   本程序从距离反算往返时间:
 *     t = 2 × d / c₀  (单位: 皮秒 ps)
 *
 *   - 空气中光速:
 *     在已知距离 d 处放置反射板，测得往返时间 t。
 *     绘制 d vs t，斜率 = 2/c → c = 2 / 斜率
 *
 *   - 介质折射率:
 *     先测空气路径往返时间 t_ref，再放入介质测 t_med。
 *     n = t_med / t_ref
 *
 * @par 串口命令 (115200 8N1)
 *   HELP          - 显示帮助
 *   INFO          - 显示传感器信息
 *   CONT          - 连续测量 (每 500ms 输出 往返时间)
 *   STOP          - 停止连续模式
 *   AIR           - 空气光速测量模式
 *     MEAS <mm>   -   在已知距离 <mm> 处采集数据点
 *     CALC        -   线性回归计算光速
 *     CLEAR       -   清空数据
 *   MEDIUM        - 介质折射率测量模式
 *     REF         -   采集空气参考 (往返时间)
 *     MAT <mm>    -   放入厚度 <mm> 的介质, 计算折射率
 *   AVG <n>       - 设置平均次数 (默认 10)
 */
#include "stm32f10x.h"
#include "delay.h"
#include "i2c.h"
#include "uart.h"
#include "vl53l0x.h"
#include "lcd.h"
#include <string.h>
#include <stdlib.h>

/* millis() provided by delay.c */
extern uint32_t millis(void);

/* ---- 硬件引脚 ---- */
/* LED: PC13 (低电平点亮) */
/* Button: PA0 (按下接地, 内部上拉) */
/* I2C: PB6=SCL, PB7=SDA */
/* UART: PA9=TX, PA10=RX */

/* ---- 传感器设备 ---- */
static VL53L0X_Dev_t tof_dev;

/* ---- 测量参数 ---- */
static uint8_t  avg_count = 10;       /* 每次测量的平均次数 */
static uint8_t  continuous_mode = 1;  /* 连续测量模式标志 (上电默认开启) */

/* ---- 空气光速测量数据 ---- */
#define MAX_DATA_POINTS  64
static uint16_t air_known[MAX_DATA_POINTS];   /* 已知距离 (mm) */
static uint32_t air_time[MAX_DATA_POINTS];     /* 往返时间 (ps) */
static uint8_t  air_count = 0;                /* 数据点数 */

/* ---- 介质折射率测量数据 ---- */
static uint32_t medium_ref_time = 0;  /* 空气参考往返时间 (ps) */
static uint8_t  medium_ref_valid = 0;

/* ---- 光速常量 ---- */
#define C_MM_PS    0.299792458       /* 真空光速 (mm/ps) */
#define C_VACUUM   299792458.0       /* 真空光速 (m/s) */

/* ============================================================ */
/*  时间换算                                                     */
/* ============================================================ */

/**
 * @brief  距离 (mm) → 往返飞行时间 (ps)
 *         t = 2 × d / c
 * @param  distance_mm: 传感器示值距离 (mm)
 * @retval 往返飞行时间 (ps)
 */
static uint32_t dist_to_time_ps(uint16_t distance_mm)
{
    /* t = 2 * d / c, c = 0.299792458 mm/ps */
    double t_ps = (2.0 * (double)distance_mm) / C_MM_PS;
    return (uint32_t)(t_ps + 0.5);  /* 四舍五入 */
}

/* ============================================================ */
/*  辅助函数                                                     */
/* ============================================================ */

/**
 * @brief  读取传感器距离 (带平均), 同时计算往返时间
 * @param  dist: 传感器距离 (mm)
 * @param  time_ps: 往返飞行时间 (ps)
 */
static uint8_t read_measurement(uint16_t *dist, uint32_t *time_ps)
{
    uint8_t ret = VL53L0X_GetDistanceAvg(&tof_dev, avg_count, dist);
    if (ret == VL53L0X_OK) {
        *time_ps = dist_to_time_ps(*dist);
    }
    return ret;
}

/**
 * @brief  LED 控制
 */
static void led_on(void)  { GPIO_ResetBits(GPIOC, GPIO_Pin_13); }
static void led_off(void) { GPIO_SetBits(GPIOC, GPIO_Pin_13);   }
static void led_toggle(void)
{
    if (GPIO_ReadOutputDataBit(GPIOC, GPIO_Pin_13))
        led_on();
    else
        led_off();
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
/*  LCD 显示函数                                                 */
/* ============================================================ */

/* ============================================================ */
/*  LCD 显示函数                                                 */
/*  静态布局只画一次, 数值区域就地覆盖更新 (无闪烁)              */
/* ============================================================ */

static uint8_t meas_layout_drawn = 0;

/** 绘制测量页静态布局 (标题/标签/单位) — 只在进入时调用一次 */
static void lcd_meas_layout(void)
{
    LCD_Clear(LCD_BLACK);
    LCD_Print(6, 0, "Light Speed", LCD_CYAN, LCD_BLACK);
    LCD_Print(0, 2, "Mode:", LCD_WHITE, LCD_BLACK);
    LCD_Print(0, 4, "Distance:", LCD_WHITE, LCD_BLACK);
    LCD_Print(16, 4, "mm", LCD_GRAY, LCD_BLACK);
    LCD_Print(0, 6, "Round Trip:", LCD_WHITE, LCD_BLACK);
    LCD_Print(20, 6, "ps", LCD_GRAY, LCD_BLACK);
    LCD_Print(0, 8, "One Way:", LCD_WHITE, LCD_BLACK);
    LCD_Print(20, 8, "ps", LCD_GRAY, LCD_BLACK);
    LCD_Print(0, 18, "HELP for commands", LCD_DARKGRAY, LCD_BLACK);
    meas_layout_drawn = 1;
}

static void lcd_show_meas(const char *mode, uint16_t dist, uint32_t time_ps)
{
    if (!meas_layout_drawn) lcd_meas_layout();

    /* 只覆盖数值区域: 每次先清数值区背景再写新值 */
    LCD_FillRect(6 * 8, 2 * 16, 10 * 8, 16, LCD_BLACK);      /* Mode 值 */
    LCD_Print(6, 2, mode, LCD_YELLOW, LCD_BLACK);

    LCD_FillRect(10 * 8, 4 * 16, 6 * 8, 16, LCD_BLACK);      /* Distance 值 */
    LCD_PrintInt(10, 4, dist, LCD_GREEN, LCD_BLACK);

    LCD_FillRect(12 * 8, 6 * 16, 8 * 8, 16, LCD_BLACK);      /* RoundTrip 值 */
    LCD_PrintInt(12, 6, time_ps, LCD_GREEN, LCD_BLACK);

    LCD_FillRect(10 * 8, 8 * 16, 10 * 8, 16, LCD_BLACK);     /* OneWay 值 */
    LCD_PrintInt(10, 8, time_ps / 2, LCD_GREEN, LCD_BLACK);
}

static void lcd_show_air_result(double c_measured, double error_pct, uint8_t npts)
{
    meas_layout_drawn = 0;   /* 结果页是一次性页面, 下次测量需重绘布局 */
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
    meas_layout_drawn = 0;   /* 结果页是一次性页面, 下次测量需重绘布局 */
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
    UART_Printf("=== 光速测量实验 ===\r\n");
    UART_Printf("输出: 往返飞行时间 (ps)\r\n");
    UART_Printf("命令:\r\n");
    UART_Printf("  HELP            - 显示帮助\r\n");
    UART_Printf("  INFO            - 传感器信息\r\n");
    UART_Printf("  CONT            - 连续测量 (输出往返时间)\r\n");
    UART_Printf("  STOP            - 停止连续模式\r\n");
    UART_Printf("  AIR             - 空气光速测量模式\r\n");
    UART_Printf("    MEAS <mm>     -   采集数据点 (已知距离)\r\n");
    UART_Printf("    CALC          -   线性回归计算光速\r\n");
    UART_Printf("    CLEAR         -   清空数据\r\n");
    UART_Printf("  MEDIUM          - 介质折射率测量模式\r\n");
    UART_Printf("    REF           -   采集空气参考 (往返时间)\r\n");
    UART_Printf("    MAT <mm>      -   测量介质并计算折射率\r\n");
    UART_Printf("  AVG <n>         - 设置平均次数 (当前: %d)\r\n", avg_count);
    UART_Printf("\r\n");
}

static void cmd_info(void)
{
    uint8_t model_id = 0, rev_id = 0;

    I2C_ReadReg(tof_dev.i2cAddr, VL53L0X_REG_IDENTIFICATION_MODEL_ID, &model_id);
    I2C_ReadReg(tof_dev.i2cAddr, VL53L0X_REG_IDENTIFICATION_REVISION_ID, &rev_id);

    UART_Printf("\r\n=== 传感器信息 ===\r\n");
    UART_Printf("型号: VL53L0X\r\n");
    UART_Printf("Model ID: 0x%02X\r\n", model_id);
    UART_Printf("Revision ID: 0x%02X\r\n", rev_id);
    UART_Printf("I2C 地址: 0x%02X (7-bit)\r\n", tof_dev.i2cAddr);
    UART_Printf("SPAD 数量: %d\r\n", tof_dev.spadCount);
    UART_Printf("SPAD 类型: %s\r\n", tof_dev.spadIsAperture ? "Aperture" : "Non-aperture");
    UART_Printf("初始化: %s\r\n", tof_dev.initialized ? "成功" : "未初始化");
    UART_Printf("平均次数: %d\r\n", avg_count);
    UART_Printf("数据点数: %d / %d\r\n", air_count, MAX_DATA_POINTS);
    UART_Printf("真空光速 c0 = %.0f m/s = %.6f mm/ps\r\n", C_VACUUM, C_MM_PS);
    UART_Printf("\r\n");
}

/* ---- 空气光速测量 ---- */

static void cmd_air_meas(uint16_t known_mm)
{
    uint16_t sensor_mm;
    uint32_t time_ps;
    uint8_t  ret;

    if (air_count >= MAX_DATA_POINTS) {
        UART_Printf("ERROR,数据已满,请先 CLEAR\r\n");
        return;
    }

    UART_Printf("MEASURING...\r\n");
    led_on();
    ret = read_measurement(&sensor_mm, &time_ps);
    led_off();

    if (ret != VL53L0X_OK) {
        UART_Printf("ERROR,测量失败,%d\r\n", ret);
        return;
    }

    air_known[air_count] = known_mm;
    air_time[air_count]  = time_ps;
    air_count++;

    /* 输出: 已知距离, 传感器距离, 往返时间, 单程时间 */
    UART_Printf("DATA,%d,%d,%lu,%lu\r\n",
                known_mm, sensor_mm, time_ps, time_ps / 2);
    UART_Printf("  距离: %d mm (传感器: %d mm)\r\n", known_mm, sensor_mm);
    UART_Printf("  往返时间: %lu ps, 单程时间: %lu ps\r\n",
                time_ps, time_ps / 2);

    /* LCD 显示 */
    lcd_show_meas("Air Meas", known_mm, time_ps);
    LCD_Print(0, 8, "Pts:", LCD_WHITE, LCD_BLACK);
    LCD_PrintInt(5, 8, air_count, LCD_CYAN, LCD_BLACK);
}

/**
 * @brief  线性回归: t = slope × d + intercept
 *         t = (2/c) × d → slope = 2/c → c = 2/slope
 *         slope 单位: ps/mm, c 单位: mm/ps
 */
static void cmd_air_calc(void)
{
    if (air_count < 2) {
        UART_Printf("ERROR,至少需要 2 个数据点 (当前: %d)\r\n", air_count);
        return;
    }

    /* 最小二乘法: y = t (ps), x = d (mm) */
    double sum_x = 0, sum_y = 0, sum_xy = 0, sum_x2 = 0;
    double mean_x, mean_y;
    double slope, intercept;
    double c_measured;       /* m/s */
    double error_percent;

    for (uint8_t i = 0; i < air_count; i++) {
        double x = air_known[i];     /* 距离 (mm) */
        double y = air_time[i];      /* 往返时间 (ps) */
        sum_x  += x;
        sum_y  += y;
        sum_xy += x * y;
        sum_x2 += x * x;
    }

    double n = (double)air_count;
    mean_x = sum_x / n;
    mean_y = sum_y / n;

    slope     = (sum_xy - n * mean_x * mean_y) / (sum_x2 - n * mean_x * mean_x);
    intercept = mean_y - slope * mean_x;

    /* c = 2 / slope (mm/ps), 转 m/s: × 1e9 */
    if (slope > 0.000001) {
        double c_mm_ps = 2.0 / slope;          /* mm/ps */
        c_measured = c_mm_ps * 1e9;             /* m/s */
    } else {
        UART_Printf("ERROR,斜率异常: %.6f\r\n", slope);
        return;
    }

    error_percent = (c_measured - C_VACUUM) / C_VACUUM * 100.0;

    UART_Printf("\r\n=== 空气中光速测量结果 ===\r\n");
    UART_Printf("数据点数: %d\r\n", air_count);
    UART_Printf("回归: t = %.6f × d + %.4f\r\n", slope, intercept);
    UART_Printf("  (斜率单位: ps/mm, 即 2/c)\r\n");
    UART_Printf("测量光速 c = %.4f m/s\r\n", c_measured);
    UART_Printf("真空光速 c0 = %.4f m/s\r\n", C_VACUUM);
    UART_Printf("相对误差: %.4f %%\r\n", error_percent);
    UART_Printf("\r\n");

    /* CSV 格式输出 (供 PC 分析) */
    UART_Printf("RESULT_AIR,%.6f,%.4f,%.4f,%.4f\r\n",
                slope, intercept, c_measured, error_percent);

    /* LCD 显示结果 */
    lcd_show_air_result(c_measured, error_percent, air_count);
}

static void cmd_air_clear(void)
{
    air_count = 0;
    UART_Printf("OK,数据已清空\r\n");
}

/* ---- 介质折射率测量 ---- */

static void cmd_medium_ref(void)
{
    uint16_t dist;
    uint32_t time_ps;
    uint8_t  ret;

    UART_Printf("MEASURING_REF...\r\n");
    led_on();
    ret = read_measurement(&dist, &time_ps);
    led_off();

    if (ret != VL53L0X_OK) {
        UART_Printf("ERROR,参考测量失败,%d\r\n", ret);
        return;
    }

    medium_ref_time = time_ps;
    medium_ref_valid = 1;

    UART_Printf("REF,%d,%lu,%lu\r\n", dist, time_ps, time_ps / 2);
    UART_Printf("  空气参考: 距离 %d mm, 往返时间 %lu ps\r\n", dist, time_ps);

    /* LCD 显示参考值 */
    lcd_show_meas("Air Ref", dist, time_ps);
}

static void cmd_medium_mat(uint16_t thickness_mm)
{
    uint16_t dist;
    uint32_t time_ps;
    uint8_t  ret;

    if (!medium_ref_valid) {
        UART_Printf("ERROR,请先采集空气参考值 (REF)\r\n");
        return;
    }

    UART_Printf("MEASURING_MAT...\r\n");
    led_on();
    ret = read_measurement(&dist, &time_ps);
    led_off();

    if (ret != VL53L0X_OK) {
        UART_Printf("ERROR,介质测量失败,%d\r\n", ret);
        return;
    }

    /* 折射率 = t_medium / t_ref (往返时间之比) */
    if (medium_ref_time == 0) {
        UART_Printf("ERROR,参考时间为0,请重新 REF\r\n");
        return;
    }
    double n = (double)time_ps / (double)medium_ref_time;
    double c_medium = C_VACUUM / n;   /* m/s */

    UART_Printf("\r\n=== 介质折射率测量结果 ===\r\n");
    UART_Printf("介质厚度: %d mm\r\n", thickness_mm);
    UART_Printf("空气参考: 往返时间 %lu ps\r\n", medium_ref_time);
    UART_Printf("介质测量: 往返时间 %lu ps\r\n", time_ps);
    UART_Printf("折射率 n = t_medium / t_air = %.4f\r\n", n);
    UART_Printf("介质中光速 v = c0 / n = %.4f m/s\r\n", c_medium);
    UART_Printf("\r\n");

    /* CSV 格式输出 */
    UART_Printf("RESULT_MED,%d,%lu,%lu,%.4f,%.4f\r\n",
                thickness_mm, medium_ref_time, time_ps, n, c_medium);

    /* LCD 显示介质结果 */
    lcd_show_medium(n, c_medium);
}

/* ---- 连续测量模式 ---- */

static void cmd_continuous(void)
{
    continuous_mode = 1;
    UART_Printf("CONT_MODE_ON\r\n");
    UART_Printf("  连续输出: 距离(mm), 往返时间(ps), 单程时间(ps)\r\n");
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

    /* 转大写 */
    for (uint16_t i = 0; cmd[i]; i++) {
        if (cmd[i] >= 'a' && cmd[i] <= 'z')
            cmd[i] -= 32;
    }

    token = strtok(cmd, " ,\r\n");
    if (!token) return;

    if (strcmp(token, "HELP") == 0) {
        cmd_help();
    }
    else if (strcmp(token, "INFO") == 0) {
        cmd_info();
    }
    else if (strcmp(token, "CONT") == 0) {
        cmd_continuous();
    }
    else if (strcmp(token, "STOP") == 0) {
        cmd_stop();
    }
    else if (strcmp(token, "AVG") == 0) {
        arg = strtok(NULL, " ,\r\n");
        if (arg) {
            int n = atoi(arg);
            if (n >= 1 && n <= 100) {
                avg_count = (uint8_t)n;
                UART_Printf("OK,平均次数设为 %d\r\n", avg_count);
            } else {
                UART_Printf("ERROR,范围: 1-100\r\n");
            }
        }
    }
    else if (strcmp(token, "AIR") == 0) {
        UART_Printf("AIR_MODE\r\n");
        UART_Printf("  使用 MEAS <mm> 采集数据, CALC 计算光速\r\n");
    }
    else if (strcmp(token, "MEAS") == 0) {
        arg = strtok(NULL, " ,\r\n");
        if (arg) {
            cmd_air_meas((uint16_t)atoi(arg));
        } else {
            UART_Printf("ERROR,用法: MEAS <距离mm>\r\n");
        }
    }
    else if (strcmp(token, "CALC") == 0) {
        cmd_air_calc();
    }
    else if (strcmp(token, "CLEAR") == 0) {
        cmd_air_clear();
    }
    else if (strcmp(token, "MEDIUM") == 0) {
        UART_Printf("MEDIUM_MODE\r\n");
        UART_Printf("  使用 REF 采集参考, MAT <厚度mm> 测量介质\r\n");
    }
    else if (strcmp(token, "REF") == 0) {
        cmd_medium_ref();
    }
    else if (strcmp(token, "MAT") == 0) {
        arg = strtok(NULL, " ,\r\n");
        if (arg) {
            cmd_medium_mat((uint16_t)atoi(arg));
        } else {
            UART_Printf("ERROR,用法: MAT <厚度mm>\r\n");
        }
    }
    else {
        UART_Printf("ERROR,未知命令: %s (发送 HELP 查看帮助)\r\n", token);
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
    UART_Init(115200);
    I2C_Init();
    LCD_Init();
    VL53L0X_InitGPIO();

    /* LCD 欢迎界面 */
    LCD_Clear(LCD_BLACK);
    LCD_Print(6, 1, "Light Speed", LCD_CYAN, LCD_BLACK);
    LCD_Print(11, 2, "v1.0", LCD_GRAY, LCD_BLACK);
    LCD_Print(3, 5, "STM32F103+VL53L0X", LCD_YELLOW, LCD_BLACK);
    LCD_Print(9, 8, "Init...", LCD_WHITE, LCD_BLACK);

    /* 启动提示 */
    led_on();
    UART_Printf("\r\n");
    UART_Printf("================================\r\n");
    UART_Printf("  光速测量实验 v1.0\r\n");
    UART_Printf("  输出: 往返飞行时间 (ps)\r\n");
    UART_Printf("  STM32F103C8T6 + VL53L0X\r\n");
    UART_Printf("================================\r\n");

    /* ---- 初始化 VL53L0X ---- */
    UART_Printf("初始化 VL53L0X...\r\n");
    memset(&tof_dev, 0, sizeof(tof_dev));
    tof_dev.i2cAddr = VL53L0X_DEFAULT_ADDR;

    uint8_t ret = VL53L0X_Init(&tof_dev);
    if (ret != VL53L0X_OK) {
        UART_Printf("ERROR,VL53L0X init failed: %d\r\n", ret);
        /* LCD 显示错误码，不清屏（保留调试步骤） */
        LCD_Print(0, 15, "ERR code:", LCD_RED, LCD_BLACK);
        LCD_PrintInt(10, 15, ret, LCD_RED, LCD_BLACK);
        LCD_Print(0, 17, "1=I2C 2=Timeout", LCD_DARKGRAY, LCD_BLACK);
        LCD_Print(0, 18, "4=Wrong ID", LCD_DARKGRAY, LCD_BLACK);
        while (1) {
            led_toggle();
            Delay_ms(200);
        }
    }

    UART_Printf("VL53L0X 初始化成功!\r\n");
    UART_Printf("SPAD: %d, I2C: 0x%02X\r\n", tof_dev.spadCount, tof_dev.i2cAddr);
    led_off();
    Delay_ms(100);

    /* LCD 显示就绪 (连续测量已自动开始) */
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
        /* 处理 UART 命令 */
        if (UART_HasLine()) {
            uint16_t len = UART_GetLine(cmd_buf, sizeof(cmd_buf));
            if (len > 0) {
                process_command(cmd_buf);
            }
        }

        /* 连续测量模式: 输出 距离, 往返时间, 单程时间 */
        if (continuous_mode) {
            if (cont_timer == 0 || (millis() - cont_timer) >= 500) {
                cont_timer = millis();

                uint16_t dist;
                uint32_t time_ps;
                uint8_t  r = read_measurement(&dist, &time_ps);
                if (r == VL53L0X_OK) {
                    /* CONT,距离mm,往返时间ps,单程时间ps */
                    UART_Printf("CONT,%d,%lu,%lu\r\n",
                                dist, time_ps, time_ps / 2);
                    /* LCD 实时显示 */
                    lcd_show_meas("Cont", dist, time_ps);
                    /* 状态行: 先清区域再写, 状态为0时显示 OK */
                    LCD_FillRect(0, 10 * 16, 18 * 8, 16, LCD_BLACK);
                    if (tof_dev.lastStatus != 0) {
                        LCD_Print(0, 10, "St:", LCD_ORANGE, LCD_BLACK);
                        LCD_PrintInt(4, 10, tof_dev.lastStatus, LCD_ORANGE, LCD_BLACK);
                        if (tof_dev.lastStatus == 2)
                            LCD_Print(8, 10, "sig weak", LCD_ORANGE, LCD_BLACK);
                        if (tof_dev.lastStatus == 4)
                            LCD_Print(8, 10, "phase err", LCD_ORANGE, LCD_BLACK);
                    } else {
                        LCD_Print(0, 10, "Status: OK", LCD_DARKGRAY, LCD_BLACK);
                    }
                } else {
                    UART_Printf("CONT,ERR,%d\r\n", r);
                    /* LCD 显示测量错误 */
                    meas_layout_drawn = 0;   /* 下次成功时重绘测量布局 */
                    LCD_Clear(LCD_BLACK);
                    LCD_Print(6, 0, "Measure Fail", LCD_RED, LCD_BLACK);
                    LCD_Print(0, 4, "Error code:", LCD_WHITE, LCD_BLACK);
                    LCD_PrintInt(12, 4, r, LCD_RED, LCD_BLACK);
                    LCD_Print(0, 6, "1=I2C 2=Timeout", LCD_DARKGRAY, LCD_BLACK);
                }
                led_toggle();
            }
        }

        Delay_ms(1);
    }
}
