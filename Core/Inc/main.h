/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32h7xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */
/// @brief DEBUG: blink one LED forever with interrupts off. Works even before MX_GPIO_Init
void Debug_Fault_Blink(GPIO_TypeDef *port, uint16_t pin);

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define batt_status_adc_Pin GPIO_PIN_0
#define batt_status_adc_GPIO_Port GPIOC
#define linpot_1_Pin GPIO_PIN_6
#define linpot_1_GPIO_Port GPIOA
#define linpot_2_Pin GPIO_PIN_7
#define linpot_2_GPIO_Port GPIOA
#define linpot_3_Pin GPIO_PIN_4
#define linpot_3_GPIO_Port GPIOC
#define linpot_4_Pin GPIO_PIN_5
#define linpot_4_GPIO_Port GPIOC
#define linpot_5_Pin GPIO_PIN_0
#define linpot_5_GPIO_Port GPIOB
#define linpot_6_Pin GPIO_PIN_1
#define linpot_6_GPIO_Port GPIOB
#define stereo_status_led_Pin GPIO_PIN_11
#define stereo_status_led_GPIO_Port GPIOE
#define effect_status_led_Pin GPIO_PIN_12
#define effect_status_led_GPIO_Port GPIOE
#define pedal_status_led_Pin GPIO_PIN_13
#define pedal_status_led_GPIO_Port GPIOE
#define batt_complete_led_green_Pin GPIO_PIN_14
#define batt_complete_led_green_GPIO_Port GPIOE
#define batt_led_green_Pin GPIO_PIN_15
#define batt_led_green_GPIO_Port GPIOE
#define batt_led_yellow_Pin GPIO_PIN_10
#define batt_led_yellow_GPIO_Port GPIOB
#define batt_led_red_Pin GPIO_PIN_11
#define batt_led_red_GPIO_Port GPIOB
#define charge_complete_Pin GPIO_PIN_12
#define charge_complete_GPIO_Port GPIOB
#define is_charging_Pin GPIO_PIN_13
#define is_charging_GPIO_Port GPIOB
#define jack_input_connect_Pin GPIO_PIN_12
#define jack_input_connect_GPIO_Port GPIOC
#define footswitch_Pin GPIO_PIN_1
#define footswitch_GPIO_Port GPIOD
#define jack_outputL_connect_Pin GPIO_PIN_3
#define jack_outputL_connect_GPIO_Port GPIOD
#define jack_outputR_connect_Pin GPIO_PIN_4
#define jack_outputR_connect_GPIO_Port GPIOD

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
