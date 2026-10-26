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

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <string.h>
#include "ioState.h"
#include "effects.h"

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef struct {
    int32_t rx[2 * HALF];
    int32_t tx[2 * HALF];
} dma_bufs_t;

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
extern I2C_HandleTypeDef hi2c1;
extern SAI_HandleTypeDef hsai_BlockA1;   /* TX, master      */
extern SAI_HandleTypeDef hsai_BlockB1;   /* RX, sync slave  */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
#define WM8904_ADDR      (0x1A << 1)

#define WM_R0_ID_RESET   0x00u  /* write any value = reset; reads 0x8904            */
#define WM_R12_PWR0      0x0Cu  /* bit1 INL_ENA, bit0 INR_ENA                       */
#define WM_R18_PWR6      0x12u  /* bit1 ADCL_ENA, bit0 ADCR_ENA                     */
#define WM_R20_CLK0      0x14u  /* bit0 MCLK_DIV (1: SYSCLK = MCLK / 2)             */
#define WM_R22_CLK2      0x16u  /* bit2 CLK_SYS_ENA, bit1 CLK_DSP_ENA               */
#define WM_R33_DAC1      0x21u  /* DAC mute and filter controls (0 = unmuted)       */
#define WM_R44_LIN       0x2Cu  /* bit7 LINMUTE, bits4:0 LIN_VOL                    */
#define WM_R46_LIN_IP    0x2Eu  /* [5:4] L_IP_SEL_N, [3:2] L_IP_SEL_P, [1:0] L_MODE */
#define WM_R59_LINEOUTL  0x3Bu  /* bit8 MUTE, bit7 VU, bit6 ZC, bits5:0 VOL         */
#define WM_R60_LINEOUTR  0x3Cu  /* same layout, right channel                       */
#define WM_R90_HP0       0x5Au  /* headphone enable / short-removal bits            */
#define WM_R108_WSEQ0    0x6Cu  /* bit8 WSEQ_ENA                                    */
#define WM_R111_WSEQ3    0x6Fu  /* bit8 WSEQ_START, bits5:0 start index             */
#define WM_R112_WSEQ4    0x70u  /* bit0 WSEQ_BUSY (readable while sequencer runs)   */
/* VERIFY bit positions below against the WM8904 datasheet. */
#define WM_R4_BIAS0      0x04u  /* bit0 BIAS_ENA                                    */
#define WM_R5_VMID0      0x05u  /* bit6 VMID_BUF_ENA, bits2:1 VMID_RES (01 normal,
                                   11 fast start), bit0 VMID_ENA                   */
#define WM_R15_PWR3      0x0Fu  /* bit1 LINEOUTL_PGA_ENA, bit0 LINEOUTR_PGA_ENA     */
#define WM_R94_LINEOUT0  0x5Eu  /* L: bit7 RMV_SHORT, bit6 ENA_OUTP, bit5 ENA_DLY,
                                   bit4 ENA; R: same in bits 3..0 (layout as R90)  */
#define WM_R98_CP0       0x62u  /* bit0 CP_ENA                                      */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;
DMA_HandleTypeDef hdma_adc1;

I2C_HandleTypeDef hi2c1;

SAI_HandleTypeDef hsai_BlockA1;
SAI_HandleTypeDef hsai_BlockB1;
DMA_HandleTypeDef hdma_sai1_a;
DMA_HandleTypeDef hdma_sai1_b;

TIM_HandleTypeDef htim6;
TIM_HandleTypeDef htim7;

/* USER CODE BEGIN PV */

/* ------------------------------------------------------------------------ */
/* DMA buffers: one 1 KB block so a single MPU region covers both            */
/* ------------------------------------------------------------------------ */
_Static_assert(sizeof(dma_bufs_t) == 1024, "MPU region below assumes exactly 1 KB");

/* Must live in DMA-reachable RAM (AXI SRAM here; DMA1/2 cannot reach DTCM). */
__attribute__((section(".dma_buffer"), aligned(1024))) static dma_bufs_t dma;

#define CODEC_RETRY_MS     500u  /* gap between codec_init attempts at start-up            */
#define CODEC_WRITE_TRIES  3     /* attempts per codec register write before giving up     */
#define WSEQ_SETTLE_MS     100u  /* extra wait after the start-up sequence reports idle     */

/* I2C digital noise filter: ignore pulses shorter than 15 kernel clocks
 * (15 x 250 ns = 3.75 us at the 4 MHz CSI clock). Rejects spikes coupled from
 * the SAI clocks; keep it well under half an SCL period if I2C is sped up. */
#define I2C_DIGITAL_FILTER 15u

/* Live status, for the debugger's Live Watch */
volatile uint32_t codecReady    = 0;  /* 1 = codec_init succeeded, audio path configured         */
volatile int32_t  codecError    = 0;  /* last codec_init result: 0 ok, negative = failed step     */
volatile uint32_t codecAttempts = 0;  /* codec_init calls so far (1 = worked first time)          */
volatile uint32_t i2cError      = 0;  /* hi2c1.ErrorCode after the last failed attempt (4 = NACK) */
volatile uint32_t i2cLastStatus = 0;  /* HAL status of the last failed dump read: 1 error, 2 busy, 3 timeout */
volatile uint32_t audioBlocks   = 0;  /* counts up 1500 per second while SAI DMA is running       */
volatile uint32_t saiRestarts   = 0;  /* times audio_watchdog had to restart the SAI              */
volatile uint32_t saiErrorA     = 0;  /* hsai_BlockA1.ErrorCode at the last restart (TX)          */
volatile uint32_t saiErrorB     = 0;  /* hsai_BlockB1.ErrorCode at the last restart (RX)          */
volatile int32_t  inPeak        = 0;  /* peak |input| over the last second, 8388607 = full scale  */
volatile int32_t  outPeak       = 0;  /* peak |output| sent to the DAC over the last second       */
volatile uint32_t outputActive  = 0;  /* 1 = outPeak above -60 dBFS (firmware is sending signal)  */

/* Codec register dump, indexed by register number (codecRegs[94] = R94).
 * Filled once after codec_init succeeds; set codecDumpRequest = 1 in the
 * debugger to read them again. Registers that fail to read stay 0xDEAD. */
volatile uint16_t codecRegs[256];
volatile uint32_t codecRegsFailed  = 0;  /* reads that failed in the last dump  */
volatile uint32_t codecDumpRequest = 0;  /* set to 1 to refresh codecRegs       */
volatile uint32_t codecDumps       = 0;  /* completed dumps                     */

/* Register write from the debugger: set codecWriteReg and codecWriteVal,
 * then codecWriteRequest = 1. The write is followed by a fresh dump.
 * codecWriteResult: 0 = ok, 1 = write failed. */
volatile uint32_t codecWriteReg     = 0;
volatile uint32_t codecWriteVal     = 0;
volatile uint32_t codecWriteRequest = 0;
volatile uint32_t codecWriteResult  = 0;

#define METER_BLOCKS       1500u                  /* 1 s of blocks per peak window */
#define OUTPUT_ACTIVE_MIN  (8388607 / 1000)       /* -60 dBFS                      */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
void PeriphCommonClock_Config(void);
static void MPU_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_ADC1_Init(void);
static void MX_I2C1_Init(void);
static void MX_SAI1_Init(void);
static void MX_TIM6_Init(void);
static void MX_TIM7_Init(void);
/* USER CODE BEGIN PFP */

static int  codec_init(void);
static void codec_dump_regs(void);
static HAL_StatusTypeDef codec_write(uint8_t reg, uint16_t val);
static void mpu_dma_noncacheable(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

static void i2c_apply_filters(void)
{
    HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE);
    HAL_I2CEx_ConfigDigitalFilter(&hi2c1, I2C_DIGITAL_FILTER);
}

/* Bus recovery. If the codec lost track of the clock it may be holding SDA
 * low mid-byte. Take the pins back as plain GPIO, clock SCL until SDA is
 * released (at most 9 pulses), send a STOP, then re-initialise I2C1. */
static void i2c_bus_recover(void)
{
    HAL_I2C_DeInit(&hi2c1);

    GPIO_InitTypeDef g = {0};
    g.Pin   = GPIO_PIN_6 | GPIO_PIN_7;           /* PB6 SCL, PB7 SDA */
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6 | GPIO_PIN_7, GPIO_PIN_SET);
    HAL_GPIO_Init(GPIOB, &g);
    HAL_Delay(1);

    for (int i = 0; i < 9 && HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_7) == GPIO_PIN_RESET; i++) {
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_RESET);
        HAL_Delay(1);
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_SET);
        HAL_Delay(1);
    }

    /* STOP: SDA low -> high while SCL is high */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_RESET);
    HAL_Delay(1);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_SET);
    HAL_Delay(1);

    HAL_I2C_Init(&hi2c1);        /* MspInit puts the pins back on I2C1 */
    i2c_apply_filters();
}

/* Start audio: the synchronous slave (RX) before the master (TX), which
 * generates BCLK/LRCLK for both. */
static void audio_start(void)
{
    HAL_SAI_Receive_DMA(&hsai_BlockB1, (uint8_t *)dma.rx, 2 * HALF);

    /* RX takes its frame sync internally from TX. If RX starts part-way into
     * TX's first frame it flags an early/late frame sync, and HAL's IRQ
     * handler reacts by aborting the DMA, which silences audio for good.
     * The hardware re-aligns on the next frame on its own, so these two
     * interrupts are switched off; over/underrun reporting stays on. */
    __HAL_SAI_DISABLE_IT(&hsai_BlockB1, SAI_IT_AFSDET | SAI_IT_LFSDET);

    HAL_SAI_Transmit_DMA(&hsai_BlockA1, (uint8_t *)dma.tx, 2 * HALF);
}

/* If either SAI block has stopped (HAL aborted it after an error), restart
 * both from clean buffers. Call regularly from the main loop. */
static void audio_watchdog(void)
{
    if (hsai_BlockA1.State == HAL_SAI_STATE_BUSY_TX &&
        hsai_BlockB1.State == HAL_SAI_STATE_BUSY_RX) return;

    saiRestarts++;
    saiErrorA = hsai_BlockA1.ErrorCode;
    saiErrorB = hsai_BlockB1.ErrorCode;
    HAL_SAI_DMAStop(&hsai_BlockA1);
    HAL_SAI_DMAStop(&hsai_BlockB1);
    memset(&dma, 0, sizeof dma);
    audio_start();
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MPU Configuration--------------------------------------------------------*/
  MPU_Config();

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* Configure the peripherals common clocks */
  PeriphCommonClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ADC1_Init();
  MX_I2C1_Init();
  MX_SAI1_Init();
  MX_TIM6_Init();
  MX_TIM7_Init();
  /* USER CODE BEGIN 2 */

  Init_State();
  Init_Effects();

  mpu_dma_noncacheable();         /* before touching the buffer */
  memset(&dma, 0, sizeof dma);

  /* Flush-to-zero: decaying feedback tails must not run through slow
   * denormal arithmetic. FPSCR bit 24 = FZ. */
  __set_FPSCR(__get_FPSCR() | (1u << 24));

  /* Start the audio clocks first: the codec needs MCLK to run its start-up
   * sequence. It can take several attempts to come up, so keep retrying. */
  audio_start();
  for (;;) {
    codecAttempts++;
    codecError = codec_init();
    if (codecError == 0) break;
    i2cError = hi2c1.ErrorCode;
    audio_watchdog();
    i2c_bus_recover();
    HAL_Delay(CODEC_RETRY_MS);
  }
  codecReady = 1;
  codec_dump_regs();

  HAL_TIM_Base_Start_IT(&htim7);    /* 20 ms Tick */

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    audio_watchdog();
    if (codecWriteRequest || codecDumpRequest) {
      i2c_bus_recover();     /* clear any bus left stuck by an earlier failure */
    }
    if (codecWriteRequest) {
      codecWriteResult = (codec_write((uint8_t)codecWriteReg, (uint16_t)codecWriteVal) == HAL_OK) ? 0u : 1u;
      codecWriteRequest = 0;
      codecDumpRequest = 1;
    }
    if (codecDumpRequest) {
      codec_dump_regs();
      codecDumpRequest = 0;
    }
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

  /** Supply configuration update enable
  */
  HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY);

  /** Configure the main internal regulator output voltage
  */
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE2);

  while(!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {}

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_CSI|RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS;
  RCC_OscInitStruct.CSIState = RCC_CSI_ON;
  RCC_OscInitStruct.CSICalibrationValue = RCC_CSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 74;
  RCC_OscInitStruct.PLL.PLLP = 2;
  RCC_OscInitStruct.PLL.PLLQ = 10;
  RCC_OscInitStruct.PLL.PLLR = 2;
  RCC_OscInitStruct.PLL.PLLRGE = RCC_PLL1VCIRANGE_3;
  RCC_OscInitStruct.PLL.PLLVCOSEL = RCC_PLL1VCOWIDE;
  RCC_OscInitStruct.PLL.PLLFRACN = 6784;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2
                              |RCC_CLOCKTYPE_D3PCLK1|RCC_CLOCKTYPE_D1PCLK1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.SYSCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB3CLKDivider = RCC_APB3_DIV2;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_APB2_DIV2;
  RCC_ClkInitStruct.APB4CLKDivider = RCC_APB4_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief Peripherals Common Clock Configuration
  * @retval None
  */
void PeriphCommonClock_Config(void)
{
  RCC_PeriphCLKInitTypeDef PeriphClkInitStruct = {0};

  /** Initializes the peripherals clock
  */
  PeriphClkInitStruct.PeriphClockSelection = RCC_PERIPHCLK_SAI1;
  PeriphClkInitStruct.PLL3.PLL3M = 5;
  PeriphClkInitStruct.PLL3.PLL3N = 122;
  PeriphClkInitStruct.PLL3.PLL3P = 8;
  PeriphClkInitStruct.PLL3.PLL3Q = 8;
  PeriphClkInitStruct.PLL3.PLL3R = 128;
  PeriphClkInitStruct.PLL3.PLL3RGE = RCC_PLL3VCIRANGE_0;
  PeriphClkInitStruct.PLL3.PLL3VCOSEL = RCC_PLL3VCOWIDE;
  PeriphClkInitStruct.PLL3.PLL3FRACN = 7209;
  PeriphClkInitStruct.Sai1ClockSelection = RCC_SAI1CLKSOURCE_PLL3;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInitStruct) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_MultiModeTypeDef multimode = {0};
  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV1;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B_OPT;
  hadc1.Init.ScanConvMode = ADC_SCAN_ENABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SEQ_CONV;
  hadc1.Init.LowPowerAutoWait = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.NbrOfConversion = 7;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_EXTERNALTRIG_T6_TRGO;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_RISING;
  hadc1.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DMA_CIRCULAR;
  hadc1.Init.Overrun = ADC_OVR_DATA_PRESERVED;
  hadc1.Init.LeftBitShift = ADC_LEFTBITSHIFT_NONE;
  hadc1.Init.OversamplingMode = DISABLE;
  hadc1.Init.Oversampling.Ratio = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure the ADC multi-mode
  */
  multimode.Mode = ADC_MODE_INDEPENDENT;
  if (HAL_ADCEx_MultiModeConfigChannel(&hadc1, &multimode) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_3;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_64CYCLES_5;
  sConfig.SingleDiff = ADC_SINGLE_ENDED;
  sConfig.OffsetNumber = ADC_OFFSET_NONE;
  sConfig.Offset = 0;
  sConfig.OffsetSignedSaturation = DISABLE;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_4;
  sConfig.Rank = ADC_REGULAR_RANK_2;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_5;
  sConfig.Rank = ADC_REGULAR_RANK_3;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_7;
  sConfig.Rank = ADC_REGULAR_RANK_4;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_8;
  sConfig.Rank = ADC_REGULAR_RANK_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_9;
  sConfig.Rank = ADC_REGULAR_RANK_6;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_10;
  sConfig.Rank = ADC_REGULAR_RANK_7;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.Timing = 0x00008BFF;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */
  i2c_apply_filters();
  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief SAI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SAI1_Init(void)
{

  /* USER CODE BEGIN SAI1_Init 0 */

  /* USER CODE END SAI1_Init 0 */

  /* USER CODE BEGIN SAI1_Init 1 */

  /* USER CODE END SAI1_Init 1 */
  hsai_BlockA1.Instance = SAI1_Block_A;
  hsai_BlockA1.Init.AudioMode = SAI_MODEMASTER_TX;
  hsai_BlockA1.Init.Synchro = SAI_ASYNCHRONOUS;
  hsai_BlockA1.Init.OutputDrive = SAI_OUTPUTDRIVE_DISABLE;
  hsai_BlockA1.Init.NoDivider = SAI_MASTERDIVIDER_ENABLE;
  hsai_BlockA1.Init.MckOverSampling = SAI_MCK_OVERSAMPLING_DISABLE;
  hsai_BlockA1.Init.FIFOThreshold = SAI_FIFOTHRESHOLD_EMPTY;
  hsai_BlockA1.Init.AudioFrequency = SAI_AUDIO_FREQUENCY_48K;
  hsai_BlockA1.Init.SynchroExt = SAI_SYNCEXT_DISABLE;
  hsai_BlockA1.Init.MonoStereoMode = SAI_STEREOMODE;
  hsai_BlockA1.Init.CompandingMode = SAI_NOCOMPANDING;
  hsai_BlockA1.Init.TriState = SAI_OUTPUT_NOTRELEASED;
  if (HAL_SAI_InitProtocol(&hsai_BlockA1, SAI_I2S_STANDARD, SAI_PROTOCOL_DATASIZE_24BIT, 2) != HAL_OK)
  {
    Error_Handler();
  }
  hsai_BlockB1.Instance = SAI1_Block_B;
  hsai_BlockB1.Init.AudioMode = SAI_MODESLAVE_RX;
  hsai_BlockB1.Init.Synchro = SAI_SYNCHRONOUS;
  hsai_BlockB1.Init.OutputDrive = SAI_OUTPUTDRIVE_DISABLE;
  hsai_BlockB1.Init.MckOverSampling = SAI_MCK_OVERSAMPLING_DISABLE;
  hsai_BlockB1.Init.FIFOThreshold = SAI_FIFOTHRESHOLD_EMPTY;
  hsai_BlockB1.Init.SynchroExt = SAI_SYNCEXT_DISABLE;
  hsai_BlockB1.Init.MonoStereoMode = SAI_STEREOMODE;
  hsai_BlockB1.Init.CompandingMode = SAI_NOCOMPANDING;
  hsai_BlockB1.Init.TriState = SAI_OUTPUT_NOTRELEASED;
  if (HAL_SAI_InitProtocol(&hsai_BlockB1, SAI_I2S_STANDARD, SAI_PROTOCOL_DATASIZE_24BIT, 2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SAI1_Init 2 */

  /* USER CODE END SAI1_Init 2 */

}

/**
  * @brief TIM6 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM6_Init(void)
{

  /* USER CODE BEGIN TIM6_Init 0 */

  /* USER CODE END TIM6_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM6_Init 1 */

  /* USER CODE END TIM6_Init 1 */
  htim6.Instance = TIM6;
  htim6.Init.Prescaler = 299;
  htim6.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim6.Init.Period = 4999;
  htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim6) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim6, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM6_Init 2 */

  /* USER CODE END TIM6_Init 2 */

}

/**
  * @brief TIM7 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM7_Init(void)
{

  /* USER CODE BEGIN TIM7_Init 0 */

  /* USER CODE END TIM7_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM7_Init 1 */

  /* USER CODE END TIM7_Init 1 */
  htim7.Instance = TIM7;
  htim7.Init.Prescaler = 299;
  htim7.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim7.Init.Period = 9999;
  htim7.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim7) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim7, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM7_Init 2 */

  /* USER CODE END TIM7_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Stream0_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream0_IRQn);
  /* DMA1_Stream1_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream1_IRQn);
  /* DMA1_Stream2_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream2_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream2_IRQn);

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
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOE, stereo_status_led_Pin|effect_status_led_Pin|pedal_status_led_Pin|batt_complete_led_green_Pin
                          |batt_led_green_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, batt_led_yellow_Pin|batt_led_red_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pins : stereo_status_led_Pin effect_status_led_Pin pedal_status_led_Pin batt_complete_led_green_Pin
                           batt_led_green_Pin */
  GPIO_InitStruct.Pin = stereo_status_led_Pin|effect_status_led_Pin|pedal_status_led_Pin|batt_complete_led_green_Pin
                          |batt_led_green_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /*Configure GPIO pins : batt_led_yellow_Pin batt_led_red_Pin */
  GPIO_InitStruct.Pin = batt_led_yellow_Pin|batt_led_red_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : charge_complete_Pin is_charging_Pin */
  GPIO_InitStruct.Pin = charge_complete_Pin|is_charging_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : jack_input_connect_Pin */
  GPIO_InitStruct.Pin = jack_input_connect_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(jack_input_connect_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : footswitch_Pin jack_outputL_connect_Pin jack_outputR_connect_Pin */
  GPIO_InitStruct.Pin = footswitch_Pin|jack_outputL_connect_Pin|jack_outputR_connect_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/// @brief called every 20ms by TIM7 interrupt
static void Tick(void) {
    globalTick++;
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM7) {
        Tick();
    }
}

/* ------------------------------------------------------------------------ */
/* WM8904 codec over I2C                                                    */
/* ------------------------------------------------------------------------ */

static HAL_StatusTypeDef codec_write(uint8_t reg, uint16_t val)
{
    uint8_t b[2] = { (uint8_t)(val >> 8), (uint8_t)(val & 0xFF) };
    HAL_StatusTypeDef st = HAL_ERROR;
    /* a NACKed write did not take effect, so retrying it is safe */
    for (int attempt = 0; attempt < CODEC_WRITE_TRIES; attempt++) {
        st = HAL_I2C_Mem_Write(&hi2c1, WM8904_ADDR, reg, I2C_MEMADD_SIZE_8BIT, b, 2, 100);
        if (st == HAL_OK) return HAL_OK;
        HAL_Delay(2);
    }
    return st;
}

static HAL_StatusTypeDef codec_read(uint8_t reg, uint16_t *val)
{
    uint8_t b[2];
    HAL_StatusTypeDef st = HAL_I2C_Mem_Read(&hi2c1, WM8904_ADDR, reg, I2C_MEMADD_SIZE_8BIT, b, 2, 100);
    if (st == HAL_OK) *val = (uint16_t)((b[0] << 8) | b[1]);
    return st;
}

/* Read every register address into codecRegs. About 1 s at 10 kHz I2C. */
static void codec_dump_regs(void)
{
    uint32_t failed = 0;
    for (int r = 0; r < 256; r++) {
        uint16_t v;
        HAL_StatusTypeDef st = HAL_ERROR;
        for (int t = 0; t < CODEC_WRITE_TRIES && st != HAL_OK; t++) {
            st = codec_read((uint8_t)r, &v);
            if (st != HAL_OK) {
                i2cLastStatus = st;
                i2cError = hi2c1.ErrorCode;
                i2c_bus_recover();
            }
        }
        if (st == HAL_OK) {
            codecRegs[r] = v;
        } else {
            codecRegs[r] = 0xDEAD;
            failed++;
        }
    }
    codecRegsFailed = failed;
    codecDumps++;
}

static HAL_StatusTypeDef codec_update(uint8_t reg, uint16_t mask, uint16_t val)
{
    uint16_t v;
    HAL_StatusTypeDef st = codec_read(reg, &v);
    if (st != HAL_OK) return st;
    return codec_write(reg, (uint16_t)((v & ~mask) | (val & mask)));
}

/* The control write sequencer blocks normal register access while it runs;
 * only the sequencer registers (R108-R112) and R0 stay accessible. */
static int wseq_wait_idle(uint32_t timeout_ms)
{
    uint32_t t0 = HAL_GetTick();
    uint16_t v;
    do {
        if (codec_read(WM_R112_WSEQ4, &v) == HAL_OK && !(v & 1u)) {
            HAL_Delay(WSEQ_SETTLE_MS);   /* margin in case BUSY was read before it set */
            return 0;
        }
    } while ((HAL_GetTick() - t0) < timeout_ms);
    return -1;
}

/* Line output volume in dB, -57 .. +6 in 1 dB steps (code 57 = 0 dB).
 * Writing VU = 1 updates left and right together. Zero-cross is left off so
 * the change can never wait for a crossing that does not come. */
static int codec_set_line_volume_db(int db)
{
    if (db < -57) db = -57;
    if (db > 6)   db = 6;
    uint16_t w = (uint16_t)((1u << 7) | (uint16_t)(57 + db));
    if (codec_write(WM_R59_LINEOUTL, w) != HAL_OK) return -1;
    if (codec_write(WM_R60_LINEOUTR, w) != HAL_OK) return -2;
    return 0;
}

/* Headphone half of the datasheet shutdown sequence (Table 89, steps 26-27):
 * remove the output shorts' drive first, then disable the stages. The
 * outputs end up shorted to AGND, so the unused pins can float safely. */
static int hp_outputs_disable(void)
{
    if (codec_write(WM_R90_HP0, 0x0077) != HAL_OK) return -1;   /* HPL/R_RMV_SHORT = 0  */
    HAL_Delay(1);
    if (codec_write(WM_R90_HP0, 0x0000) != HAL_OK) return -2;   /* HPL/R ENA/DLY/OUTP=0 */
    return 0;
}

/* Bias and VMID (the analog mid-rail reference, decoupled on VMIDC). The
 * start-up sequence did not bring VMID up on this board, so it is done here:
 * bias first, then VMID with the fast-start divider to charge the VMIDC cap,
 * then the normal divider. */
static int analog_bias_enable(void)
{
    if (codec_update(WM_R4_BIAS0, 0x0001u, 0x0001u) != HAL_OK) return -1;   /* BIAS_ENA                 */
    HAL_Delay(1);
    if (codec_update(WM_R5_VMID0, 0x0047u, 0x0047u) != HAL_OK) return -2;   /* BUF_ENA, RES=11, ENA     */
    HAL_Delay(50);                                                           /* charge VMIDC             */
    if (codec_update(WM_R5_VMID0, 0x0006u, 0x0002u) != HAL_OK) return -3;   /* RES=01 normal            */
    return 0;
}

/* Line outputs, enabled explicitly instead of trusting the start-up
 * sequence. Order follows the datasheet output enable: clocks, charge pump,
 * DACs and output PGAs first, then the output stage in four steps, removing
 * the output short last so there is no pop. Every step only sets bits. */
static int line_outputs_enable(void)
{
    if (codec_update(WM_R22_CLK2, 0x0006u, 0x0006u) != HAL_OK) return -1;   /* CLK_SYS_ENA, CLK_DSP_ENA */
    if (codec_update(WM_R98_CP0,  0x0001u, 0x0001u) != HAL_OK) return -2;   /* CP_ENA                   */
    HAL_Delay(5);                                                            /* charge pump start-up     */
    if (codec_update(WM_R18_PWR6, 0x000Cu, 0x000Cu) != HAL_OK) return -3;   /* DACL_ENA, DACR_ENA       */
    if (codec_update(WM_R15_PWR3, 0x0003u, 0x0003u) != HAL_OK) return -4;   /* LINEOUTL/R_PGA_ENA       */

    if (codec_update(WM_R94_LINEOUT0, 0x0011u, 0x0011u) != HAL_OK) return -5;   /* ENA        */
    HAL_Delay(1);
    if (codec_update(WM_R94_LINEOUT0, 0x0022u, 0x0022u) != HAL_OK) return -6;   /* ENA_DLY    */
    HAL_Delay(1);
    if (codec_update(WM_R94_LINEOUT0, 0x0044u, 0x0044u) != HAL_OK) return -7;   /* ENA_OUTP   */
    HAL_Delay(1);
    if (codec_update(WM_R94_LINEOUT0, 0x0088u, 0x0088u) != HAL_OK) return -8;   /* RMV_SHORT  */
    return 0;
}

/* Returns 0 on success, negative on failure. */
static int codec_init(void)
{
    uint16_t id = 0;

    /* 1. Reset and sanity-check the I2C link. */
    if (codec_write(WM_R0_ID_RESET, 0x0000) != HAL_OK) return -1;
    HAL_Delay(5);
    if (codec_read(WM_R0_ID_RESET, &id) != HAL_OK || id != 0x8904) return -2;

    /* 2. Clocks. R21 (256 x fs) and R25 (I2S, 24-bit, BCLK/LRCLK inputs)
     *    already match this design at their reset defaults. */
    if (codec_write(WM_R20_CLK0, 0x0000) != HAL_OK) return -3;              /* MCLK_DIV = 0 */
    if (codec_update(WM_R22_CLK2, 1u << 2, 1u << 2) != HAL_OK) return -4;   /* CLK_SYS_ENA  */

    /* 3. Datasheet "Quick start-up (default sequence)": VMID, charge pump,
     *    DACs, headphone and line output stages, DC servo. About 300 ms. */
    if (codec_write(WM_R108_WSEQ0, 0x0100) != HAL_OK) return -5;            /* WSEQ_ENA     */
    if (codec_write(WM_R111_WSEQ3, 0x0100) != HAL_OK) return -6;            /* start at 0   */
    if (wseq_wait_idle(1000) != 0) return -7;
    if (codec_write(WM_R33_DAC1, 0x0000) != HAL_OK) return -8;              /* unmute DACs  */

    if (hp_outputs_disable()  != 0) return -9;
    if (analog_bias_enable()  != 0) return -10;
    if (line_outputs_enable() != 0) return -11;

    /* 4. Input path: mono guitar on IN1L, single-ended, left channel only.
     *    In single-ended mode the ADC signal is phase-inverted and carries
     *    +6 dB of conversion gain, so 0 dBFS is 0.50 Vrms at LIN_VOL = 0 dB.
     *    VERIFY: LIN_VOL = 00101 is the 0 dB reset gain. */
    if (codec_write(WM_R46_LIN_IP, 0x0004) != HAL_OK) return -12;
    if (codec_update(WM_R12_PWR0, 1u << 1, 1u << 1) != HAL_OK) return -13;  /* INL_ENA      */
    if (codec_update(WM_R18_PWR6, 1u << 1, 1u << 1) != HAL_OK) return -14;  /* ADCL_ENA     */
    if (codec_update(WM_R44_LIN, 0x009Fu, 0x0005u) != HAL_OK) return -15;   /* unmute, 0 dB */

    /* 5. Line outputs: full scale is 1.0 Vrms (2.83 Vpp) at 0 dB. */
    if (codec_set_line_volume_db(0) != 0) return -16;

    return 0;
}

/* ------------------------------------------------------------------------ */
/* DMA buffer MPU region and SAI callbacks                                  */
/* ------------------------------------------------------------------------ */

/* Make the DMA block normal, NON-cacheable memory so the CPU and the SAI DMA
 * never see stale cache lines. Cortex-M7 MPU regions must be a power of two in
 * size and aligned to their size, which is why the block is exactly 1 KB.
 * VERIFY: region number 7 must not clash with a region CubeMX already set. */
static void mpu_dma_noncacheable(void)
{
    MPU_Region_InitTypeDef r = {0};

    HAL_MPU_Disable();
    r.Enable           = MPU_REGION_ENABLE;
    r.Number           = MPU_REGION_NUMBER7;
    r.BaseAddress      = (uint32_t)(uintptr_t)&dma;
    r.Size             = MPU_REGION_SIZE_1KB;
    r.SubRegionDisable = 0x00;
    r.TypeExtField     = MPU_TEX_LEVEL1;               /* TEX=1, C=0, B=0: normal, non-cacheable */
    r.AccessPermission = MPU_REGION_FULL_ACCESS;
    r.DisableExec      = MPU_INSTRUCTION_ACCESS_DISABLE;
    r.IsShareable      = MPU_ACCESS_SHAREABLE;
    r.IsCacheable      = MPU_ACCESS_NOT_CACHEABLE;
    r.IsBufferable     = MPU_ACCESS_NOT_BUFFERABLE;
    HAL_MPU_ConfigRegion(&r);
    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}

/* Input and output run on the same frame clock, so both RX callbacks drive
 * processing. When RX finishes half N, TX has just finished reading half N, so
 * that half is free to overwrite; it plays one half-buffer later. Total
 * input-to-output delay is about two blocks (2 x 32 / 48000 = 1.33 ms). */
static inline int32_t abs_s24(int32_t w)
{
    int32_t v = ((int32_t)((uint32_t)w << 8)) >> 8;   /* sign-extend from bit 23 */
    return v < 0 ? -v : v;
}

/* Process one half-buffer and update the status counters and peak meters. */
static void audio_block(const int32_t *in, int32_t *out)
{
    static int32_t inMax, outMax;
    static uint32_t count;

    dsp_block(in, out);
    audioBlocks++;

    for (int i = 0; i < FRAMES; i++) {
        int32_t a = abs_s24(in[i * SLOTS]);
        int32_t b = abs_s24(out[i * SLOTS]);
        if (a > inMax)  inMax  = a;
        if (b > outMax) outMax = b;
    }
    if (++count >= METER_BLOCKS) {
        inPeak       = inMax;
        outPeak      = outMax;
        outputActive = (outMax > OUTPUT_ACTIVE_MIN);
        inMax = outMax = 0;
        count = 0;
    }
}

void HAL_SAI_RxHalfCpltCallback(SAI_HandleTypeDef *hsai)
{
    if (hsai == &hsai_BlockB1) audio_block(&dma.rx[0], &dma.tx[0]);
}

void HAL_SAI_RxCpltCallback(SAI_HandleTypeDef *hsai)
{
    if (hsai == &hsai_BlockB1) audio_block(&dma.rx[HALF], &dma.tx[HALF]);
}

/* USER CODE END 4 */

 /* MPU Configuration */

void MPU_Config(void)
{
  MPU_Region_InitTypeDef MPU_InitStruct = {0};

  /* Disables the MPU */
  HAL_MPU_Disable();

  /** Initializes and configures the Region and the memory to be protected
  */
  MPU_InitStruct.Enable = MPU_REGION_ENABLE;
  MPU_InitStruct.Number = MPU_REGION_NUMBER0;
  MPU_InitStruct.BaseAddress = 0x0;
  MPU_InitStruct.Size = MPU_REGION_SIZE_4GB;
  MPU_InitStruct.SubRegionDisable = 0x87;
  MPU_InitStruct.TypeExtField = MPU_TEX_LEVEL0;
  MPU_InitStruct.AccessPermission = MPU_REGION_NO_ACCESS;
  MPU_InitStruct.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;

  HAL_MPU_ConfigRegion(&MPU_InitStruct);
  /* Enables the MPU */
  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);

}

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
