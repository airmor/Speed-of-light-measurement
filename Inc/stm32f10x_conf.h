/**
 * @file    stm32f10x_conf.h
 * @brief   Library configuration file for STM32F10x Standard Peripheral Library
 * @note    Enables peripherals used in this project:
 *          GPIO, RCC, USART, I2C (via software), TIM, NVIC (misc)
 */
#ifndef __STM32F10x_CONF_H
#define __STM32F10x_CONF_H

/* Includes ------------------------------------------------------------------*/
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_usart.h"
#include "stm32f10x_spi.h"
/* Note: stm32f10x_i2c.h NOT included - we use software I2C (bit-bang) */
/* Note: stm32f10x_tim.h NOT included - TIM peripheral unused */
#include "misc.h"   /* NVIC and SysTick support */

/* Exported types ------------------------------------------------------------*/
/* Exported constants --------------------------------------------------------*/

/* Uncomment the line below to expanse the "assert_param" macro in the
   Standard Peripheral Library drivers code */
/* #define USE_FULL_ASSERT    1 */

/* Exported macro ------------------------------------------------------------*/
#ifdef  USE_FULL_ASSERT

  #define assert_param(expr) ((expr) ? (void)0 : assert_failed((uint8_t *)__FILE__, __LINE__))
  void assert_failed(uint8_t* file, uint32_t line);
#else
  #define assert_param(expr) ((void)0)
#endif /* USE_FULL_ASSERT */

#endif /* __STM32F10x_CONF_H */
