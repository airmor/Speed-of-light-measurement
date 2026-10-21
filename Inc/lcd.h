/**
 * @file    lcd.h
 * @brief   ST7789 SPI LCD driver (2.8" 240x320, RGB565)
 * @note    Screen: ZJY280S0800TG12-ST7789
 *          SPI1: SCK=PA5, MOSI=PA7
 *          CS=PA4, DC=PA3, RST=PA8, BL=PB1
 */
#ifndef __LCD_H
#define __LCD_H

#include "stm32f10x.h"

/* ---- 屏幕参数 ---- */
#define LCD_WIDTH   240
#define LCD_HEIGHT  320

/* ---- 颜色 (RGB565) ---- */
#define LCD_BLACK       0x0000
#define LCD_WHITE       0xFFFF
#define LCD_RED         0xF800
#define LCD_GREEN       0x07E0
#define LCD_BLUE        0x001F
#define LCD_YELLOW      0xFFE0
#define LCD_CYAN        0x07FF
#define LCD_MAGENTA     0xF81F
#define LCD_GRAY        0x8410
#define LCD_DARKGRAY    0x4208
#define LCD_LIGHTGRAY   0xC618
#define LCD_ORANGE      0xFD20

/* ---- 字体 ---- */
/* 小字体: 标签/提示 (默认) */
#define FONT_W          8       /* 字符宽度 (像素) */
#define FONT_H          16      /* 字符高度 (像素) */
#define LCD_COLS        (LCD_WIDTH  / FONT_W)   /* 30 列 */
#define LCD_ROWS        (LCD_HEIGHT / FONT_H)   /* 20 行 */

/* 大字体: 数值显示 (12x24) */
#define BIGFONT_W       12      /* 大字符宽度 (像素) */
#define BIGFONT_H       24      /* 大字符高度 (像素) */

/* ---- API ---- */
void LCD_Init(void);
void LCD_Backlight(uint8_t on);
void LCD_Clear(uint16_t color);
void LCD_DrawPixel(uint16_t x, uint16_t y, uint16_t color);
void LCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);

/* 文本绘制 (像素坐标) */
void LCD_DrawChar(uint16_t x, uint16_t y, char ch, uint16_t fg, uint16_t bg);
void LCD_DrawString(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg);
void LCD_DrawInt(uint16_t x, uint16_t y, int32_t num, uint16_t fg, uint16_t bg);
void LCD_DrawFloat(uint16_t x, uint16_t y, double num, uint8_t decimals, uint16_t fg, uint16_t bg);

/* 大字体绘制 (像素坐标, 12x24) */
void LCD_DrawCharBig(uint16_t x, uint16_t y, char ch, uint16_t fg, uint16_t bg);
void LCD_DrawStringBig(uint16_t x, uint16_t y, const char *str, uint16_t fg, uint16_t bg);
void LCD_DrawIntBig(uint16_t x, uint16_t y, int32_t num, uint16_t fg, uint16_t bg);

/* 行列便捷函数 (小字体, col=0~29, row=0~19) */
void LCD_Print(uint8_t col, uint8_t row, const char *str, uint16_t fg, uint16_t bg);
void LCD_PrintInt(uint8_t col, uint8_t row, int32_t num, uint16_t fg, uint16_t bg);
void LCD_PrintFloat(uint8_t col, uint8_t row, double num, uint8_t dec, uint16_t fg, uint16_t bg);

/* 清行 */
void LCD_ClearRow(uint8_t row, uint16_t bg);

#endif /* __LCD_H */
