/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "oled_sh1107.h"
#include "dashboard_bitmap.h"
#include "ds18b20.h"
#include "protocol.h"
#include <stdio.h>

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
SPI_HandleTypeDef hspi1;

TIM_HandleTypeDef htim2;
UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_SPI1_Init(void);
static void MX_TIM2_Init(void);
static void MX_USART1_UART_Init(void);
static void DrawMenu(uint8_t menu);
static uint16_t demo_in10=0, demo_out10=0, demo_cop10=0, demo_power=0;
static uint32_t demo_flow=0;
static int16_t temp10[5] = {0};
static volatile uint32_t flow_last_capture = 0;
static volatile uint32_t flow_period_us = 0;
static volatile uint32_t flow_last_pulse_ms = 0;
static volatile uint8_t temp_sensor_online = 0;
static volatile uint8_t temp_sensor_count = 0;
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_SPI1_Init();
  MX_TIM2_Init();
  MX_USART1_UART_Init();
  DS18B20_Init();
  (void)DS18B20_Scan();
  /* USER CODE BEGIN 2 */
  OLED_Init();
  DrawMenu(0);
  OLED_Update();
  HAL_TIM_IC_Start_IT(&htim2, TIM_CHANNEL_1);
  Protocol_Init(&huart1);

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    static uint8_t menu = 0;
    static uint32_t anim_tick = 0;
    static uint32_t demo_tick = 0;
    static uint32_t temp_conversion_tick = 0;
    static uint8_t temp_conversion_active = 0;
    static GPIO_PinState old_button = GPIO_PIN_RESET;
    GPIO_PinState button = HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_13);
    if (button == GPIO_PIN_SET && old_button == GPIO_PIN_RESET) {
      HAL_Delay(30);
      if (HAL_GPIO_ReadPin(GPIOC, GPIO_PIN_13) == GPIO_PIN_SET) {
        menu = (uint8_t)((menu + 1u) % 4u);
        DrawMenu(menu);
        OLED_Update();
      }
    }
    old_button = button;
    HAL_GPIO_TogglePin(GPIOB, GPIO_PIN_2);
    if (HAL_GetTick() - anim_tick >= 100u) {
      anim_tick = HAL_GetTick();
      DrawMenu(menu);
      OLED_Update();
    }
    ProtocolMeasurements pm = {0};
    pm.timestamp_ms = HAL_GetTick();
    for (uint8_t i=0u;i<5u;i++) { pm.temperature[i]=temp10[i]/10.0f; if (temp_sensor_online & (1u<<i)) pm.valid_mask|=(uint16_t)(1u<<i); }
    pm.valid_mask |= (uint16_t)(1u << 10);
    pm.flow_m3h=demo_flow/1000000.0f; pm.cop=demo_cop10/100.0f; pm.power_kw=demo_power/10000.0f; pm.sample_seq=HAL_GetTick()/1000u;
    Protocol_SetMeasurements(&pm);
    Protocol_Task();
    if (!temp_conversion_active && HAL_GetTick() - demo_tick >= 1000u) {
      demo_tick = HAL_GetTick();
      (void)DS18B20_StartConversion(0u);
      temp_conversion_tick = HAL_GetTick();
      temp_conversion_active = 1u;
      demo_cop10 = 0u;
      demo_power = 0u;
      if ((HAL_GetTick() - flow_last_pulse_ms) > 1500u || flow_period_us == 0u) {
        demo_flow = 0u;
      } else {
        uint32_t hz = 1000000u / flow_period_us;
        /* YF-B5-S: 900 000 pulses/m3; protocol unit is 1e-6 m3/h. */
        demo_flow = hz * 4000u;
      }
    }
    if (temp_conversion_active && HAL_GetTick() - temp_conversion_tick >= 800u) {
      uint8_t online = 0u;
      if (DS18B20_ReadScratchpadTemperature(0u, &temp10[0])) online |= 1u;
      temp_sensor_online = online;
      temp_sensor_count = (online & 1u) ? 1u : 0u;
      demo_in10 = (uint16_t)temp10[0];
      demo_out10 = (uint16_t)temp10[1];
      temp_conversion_active = 0u;
    }
    HAL_Delay(1);
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 8;
  RCC_OscInitStruct.PLL.PLLN = 336;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 7;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  /* SH1107 SPI mode 3. Higher clock reduces visible full-frame blanking. */
  hspi1.Init.CLKPolarity = SPI_POLARITY_HIGH;
  hspi1.Init.CLKPhase = SPI_PHASE_2EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  /* APB2 is 84 MHz at 168 MHz SYSCLK; /16 gives about 5.25 MHz SPI. */
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief TIM2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM2_Init(void)
{

  /* USER CODE BEGIN TIM2_Init 0 */

  /* USER CODE END TIM2_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_IC_InitTypeDef sConfigIC = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 83;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 4294967295;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_IC_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigIC.ICPolarity = TIM_INPUTCHANNELPOLARITY_RISING;
  sConfigIC.ICSelection = TIM_ICSELECTION_DIRECTTI;
  sConfigIC.ICPrescaler = TIM_ICPSC_DIV1;
  sConfigIC.ICFilter = 0;
  if (HAL_TIM_IC_ConfigChannel(&htim2, &sConfigIC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */

  /* USER CODE END TIM2_Init 2 */

}

static void MX_USART1_UART_Init(void)
{
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK) Error_Handler();
}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  /* OLED control lines: DC=0, CS=1 (inactive), RST=0 during startup. */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_6, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0|GPIO_PIN_2, GPIO_PIN_RESET);

  /* WeAct USER button: PC13, active high. */
  GPIO_InitStruct.Pin = GPIO_PIN_13;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pin : PA1 */
  GPIO_InitStruct.Pin = GPIO_PIN_1;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : PA4 PA6 */
  GPIO_InitStruct.Pin = GPIO_PIN_4|GPIO_PIN_6;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : PB0 OLED reset and PB2 user LED */
  GPIO_InitStruct.Pin = GPIO_PIN_0|GPIO_PIN_2;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

static void DrawMenu(uint8_t menu)
{
  OLED_Clear();
  if (menu == 0) {
    OLED_DrawBitmap(dashboard_bitmap);
    char in_s[8], out_s[8], power_s[8], flow_s[8], cop_s[8];
    (void)snprintf(in_s,sizeof in_s,"%u.%u",demo_in10/10u,demo_in10%10u);
    (void)snprintf(out_s,sizeof out_s,"%u.%u",demo_out10/10u,demo_out10%10u);
    (void)snprintf(power_s,sizeof power_s,"%u.%02u",demo_power/100u,demo_power%100u);
    (void)snprintf(flow_s,sizeof flow_s,"%lu.%06lu",(unsigned long)(demo_flow/1000000u),(unsigned long)(demo_flow%1000000u));
    (void)snprintf(cop_s,sizeof cop_s,"%u.%u",demo_cop10/10u,demo_cop10%10u);
    OLED_DrawFontString(7,1,"IN",Font_6x8); OLED_DrawFontString(96,1,"OUT",Font_6x8);
    OLED_DrawFontStringCompact(0,9,in_s,Font_11x18); OLED_DrawFontStringCompact(79,9,out_s,Font_11x18);
    OLED_DrawFontString(46,16,"C",Font_6x8); OLED_DrawFontString(124,16,"C",Font_6x8);
    OLED_DrawFontString(47,32,"COP",Font_11x18);
    OLED_DrawFontStringCompact(40,54,cop_s,Font_16x26);
    OLED_DrawFontString(7,91,"POWER",Font_6x8); OLED_DrawFontString(82,91,"FLOW",Font_6x8);
    OLED_DrawFontStringCompact(0,103,power_s,Font_11x18); OLED_DrawFontStringCompact(63,103,flow_s,Font_11x18);
    OLED_DrawFontString(46,108,"kW",Font_6x8); OLED_DrawFontString(107,108,"L/M",Font_6x8);
    OLED_InvertCircle(64,60,32);
    return;
  }
  static uint8_t anim = 0;
  anim = (uint8_t)((anim + 1u) % 4u);
  OLED_DrawRoundRect(2, 2, 124, 124);
  OLED_DrawCircle(10,10,3); OLED_DrawText(18,6, menu == 0 ? "HEAT PUMP" : menu == 1 ? "WATER" : menu == 2 ? "FREON" : "SYSTEM");
  OLED_DrawNumber(114, 6, (uint16_t)(menu + 1), 1);

  if (menu == 0) {
    /* Main dashboard: four rounded sensor cards and animated COP ring. */
    OLED_DrawRoundRect(7,20,34,47); OLED_DrawText(11,27,"IN"); OLED_DrawNumberBig(11,39,35,2); OLED_DrawText(16,56,"C");
    OLED_DrawRoundRect(87,20,34,47); OLED_DrawText(91,27,"OUT"); OLED_DrawNumberBig(91,39,42,2); OLED_DrawText(96,56,"C");
    OLED_DrawRoundRect(7,74,49,43); OLED_DrawText(14,80,"POWER"); OLED_DrawNumber(13,94,245,3); OLED_DrawText(23,106,"kW");
    OLED_DrawRoundRect(65,74,56,43); OLED_DrawText(75,80,"FLOW"); OLED_DrawNumber(71,94,124,3); OLED_DrawText(91,106,"L/M");
    OLED_DrawRing(64,48,25,72); OLED_DrawCircle(64,48,19); OLED_DrawText(52,37,"COP"); OLED_DrawNumberBig(52,48,32,2); OLED_DrawText(59,63,"8");
    OLED_DrawPixel((uint8_t)(45+anim*3),72,1); OLED_DrawPixel((uint8_t)(51+anim*3),72,1);
    OLED_DrawText(11,21,"~"); OLED_DrawText(91,21,"~");
  } else if (menu == 1) {
    char t1[12],t2[12],t3[12],t4[12],t5[12];
    (void)snprintf(t1,sizeof t1,"%u.%u C",demo_in10/10u,demo_in10%10u);
    (void)snprintf(t2,sizeof t2,"%u.%u C",demo_out10/10u,demo_out10%10u);
    (void)snprintf(t3,sizeof t3,"%d.%d C",temp10[2]/10,temp10[2]<0 ? -(temp10[2]%10) : temp10[2]%10);
    (void)snprintf(t4,sizeof t4,"%d.%d C",temp10[3]/10,temp10[3]<0 ? -(temp10[3]%10) : temp10[3]%10);
    (void)snprintf(t5,sizeof t5,"%d.%d C",temp10[4]/10,temp10[4]<0 ? -(temp10[4]%10) : temp10[4]%10);
    if (!(temp_sensor_online & 1u))  (void)snprintf(t1,sizeof t1,"NO");
    if (!(temp_sensor_online & 2u))  (void)snprintf(t2,sizeof t2,"NO");
    if (!(temp_sensor_online & 4u))  (void)snprintf(t3,sizeof t3,"NO");
    if (!(temp_sensor_online & 8u))  (void)snprintf(t4,sizeof t4,"NO");
    if (!(temp_sensor_online & 16u)) (void)snprintf(t5,sizeof t5,"NO");
    OLED_Clear(); OLED_DrawFontString(4,2,"TEMPERATURE SENSORS",Font_6x8);
    OLED_DrawFontString(4,17,"WATER IN",Font_6x8); OLED_DrawFontString(78,15,t1,Font_7x10);
    OLED_DrawFontString(4,37,"WATER OUT",Font_6x8); OLED_DrawFontString(78,35,t2,Font_7x10);
    OLED_DrawFontString(4,57,"FREON HIGH",Font_6x8); OLED_DrawFontString(78,55,t3,Font_7x10);
    OLED_DrawFontString(4,77,"FREON LOW",Font_6x8); OLED_DrawFontString(78,75,t4,Font_7x10);
    OLED_DrawFontString(4,97,"OUTDOOR",Font_6x8); OLED_DrawFontString(78,95,t5,Font_7x10);
    char status[24];
    (void)snprintf(status,sizeof status,"DS18B20 %u/5",temp_sensor_count);
    OLED_DrawFontString(4,114,status,Font_6x8);
  } else if (menu == 2) {
    char v[12],a[12],w[12],f[12],c[12];
    (void)snprintf(v,sizeof v,"230.0 V"); (void)snprintf(a,sizeof a,"10.5 A");
    (void)snprintf(w,sizeof w,"%u.%02u",demo_power/100u,demo_power%100u);
  (void)snprintf(f,sizeof f,"%lu.%06lu",(unsigned long)(demo_flow/1000000u),(unsigned long)(demo_flow%1000000u)); (void)snprintf(c,sizeof c,"%u.%u",demo_cop10/10u,demo_cop10%10u);
    OLED_Clear(); OLED_DrawFontString(4,2,"ENERGY AND FLOW",Font_6x8);
    OLED_DrawFontString(4,20,"VOLTAGE",Font_6x8); OLED_DrawFontString(78,18,v,Font_7x10);
    OLED_DrawFontString(4,40,"CURRENT",Font_6x8); OLED_DrawFontString(78,38,a,Font_7x10);
    OLED_DrawFontString(4,60,"POWER",Font_6x8); OLED_DrawFontString(78,58,w,Font_7x10); OLED_DrawFontString(106,60,"kW",Font_6x8);
    OLED_DrawFontString(4,80,"FLOW",Font_6x8); OLED_DrawFontString(78,78,f,Font_7x10); OLED_DrawFontString(106,80,"L/M",Font_6x8);
    OLED_DrawFontString(4,100,"COP",Font_6x8); OLED_DrawFontString(78,98,c,Font_7x10);
    OLED_DrawFontString(4,116,"ALL VALUES TEST",Font_6x8);
  } else if (menu == 3) {
    OLED_Clear(); OLED_DrawFontString(4,2,"SYSTEM STATUS",Font_6x8);
    OLED_DrawFontString(4,22,"5 TEMPERATURE SENSORS",Font_6x8);
    OLED_DrawFontString(4,42,"FLOW SENSOR",Font_6x8); OLED_DrawFontString(88,40,"OK",Font_7x10);
    OLED_DrawFontString(4,62,"VOLTAGE SENSOR",Font_6x8); OLED_DrawFontString(88,60,"OK",Font_7x10);
    OLED_DrawFontString(4,82,"POWER SENSOR",Font_6x8); OLED_DrawFontString(88,80,"OK",Font_7x10);
    OLED_DrawFontString(4,104,"STM32F405 + SH1107",Font_6x8);
  } else {
    OLED_Clear();
    OLED_DrawText(4,1,"FONT COMPARISON");
    OLED_DrawNumber(2,16,1,1); OLED_DrawText(10,16,"6x8"); OLED_DrawFontString(38,16,"AAAAAA",Font_6x8);
    OLED_DrawNumber(2,29,2,1); OLED_DrawText(10,29,"7x10"); OLED_DrawFontString(38,28,"AAAAAA",Font_7x10);
    OLED_DrawNumber(2,45,3,1); OLED_DrawText(10,45,"11x18"); OLED_DrawFontString(38,43,"AAAA",Font_11x18);
    OLED_DrawNumber(2,69,4,1); OLED_DrawText(10,69,"16x26"); OLED_DrawFontString(38,66,"AA",Font_16x26);
    OLED_DrawText(5,113,"PC13 = MAIN");
  }
}

/* USER CODE BEGIN 4 */

void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM2 && htim->Channel == HAL_TIM_ACTIVE_CHANNEL_1) {
    uint32_t capture = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1);
    uint32_t period = capture - flow_last_capture;
    flow_last_capture = capture;
    if (period > 0u && period < 2000000u) flow_period_us = period;
    flow_last_pulse_ms = HAL_GetTick();
  }
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
