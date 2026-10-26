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
/* Each option can also be set from the compiler command line (-DNAME=value). */
#ifndef HP_ZOBEL_FITTED
#define HP_ZOBEL_FITTED  0   /* 1 = HP Zobels fitted, leave HP outputs on          */
#endif
#ifndef CONFIG_MPU_DMA
#define CONFIG_MPU_DMA   1   /* 1 = this file makes the DMA buffer non-cacheable;  */
#endif                       /* set 0 if you configure the MPU in CubeMX instead   */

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
/* Line output path. VERIFY bit positions against the WM8904 datasheet. */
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

#define CODEC_RETRY_MS   500u   /* gap between codec_init attempts at start-up */

/* TEMP switches while bringing the codec back up:
 * CODEC_ID_ONLY  1 = codec_init only does the reset + ID check over I2C, no power-up
 * CODEC_REG_DUMP 1 = read the codec registers into codecDump[] after init and every second */
#define CODEC_ID_ONLY    0
#define CODEC_REG_DUMP   0
/* TEMP: 1 = codec_init turns on bias + VMID itself (analog_bias_enable) */
#define CODEC_VMID_ENABLE 1
/* TEMP: 1 = before codec_init, read the codec ID I2C_STRESS_READS times with
 * the SAI clocks off, then again with them running, and count failures */
#define I2C_STRESS_TEST  1
#define I2C_STRESS_READS 200u

/* Codec status, for the debugger watch window. */
volatile bool     codecReady        = false; /* true once codec_init has succeeded       */
volatile uint32_t codecInitAttempts = 0;     /* codec_init calls so far                  */
volatile int      codecInitLast     = 1;     /* last codec_init result, 0 = ok, 1 = not run;
                                                -1 = no ACK, -2 = wrong ID, see codec_init */
/* DEBUG: results of the first few codec_init attempts, in order. [0] is the
 * one that matters: later attempts fail at -1 if the codec dropped off the bus. */
#define CODEC_HISTORY_LEN 8
volatile int8_t   codecInitHistory[CODEC_HISTORY_LEN];
/* DEBUG: last line_outputs_enable() result. 0 ok, 1 not run; failing step:
 * -1 clocks (R22), -2 charge pump on (R98), -3 DACs on (R18), -4 line out PGAs (R15),
 * -5 output ENA, -6 ENA_DLY, -7 ENA_OUTP, -8 RMV_SHORT (all R94) */
volatile int      lineOutEnableResult = 1;

#define CODEC_WRITE_TRIES 3      /* attempts per codec register write before giving up */
#define WSEQ_SETTLE_MS    100u   /* extra wait after the start-up sequence reports idle  */
volatile uint32_t codecWriteRetries = 0;      /* NACKed writes that were retried         */
volatile uint32_t wseqWaitMs        = 0;      /* ms until WSEQ_BUSY cleared; ~300 expected */
volatile uint16_t wseqFirstRead     = 0xFFFF; /* first R112 read after starting the sequence:
                                                 bit 0 should be 1 (busy) if the wait is valid */
volatile uint32_t lineOutI2cError     = 0;   /* HAL_I2C_ERROR_* of the failing transfer */

/* DEBUG: codec registers read back once after codec_init succeeds.
 * Each entry is {register number (decimal, as in the datasheet), value}. */
static const uint8_t CODEC_DUMP_REGS[] = {
    4,  5,                  /* bias, VMID                                   */
    12, 14, 15, 18,         /* power management 0, 2, 3, 6                  */
    20, 21, 22,             /* clock rates 0, 1, 2                          */
    24, 25,                 /* audio interface 0, 1                         */
    30, 31, 33,             /* DAC digital volume L, R, DAC digital 1 (mute)*/
    36, 37,                 /* ADC digital volume L, R                      */
    44, 46,                 /* left input PGA volume, left input select     */
    57, 58, 59, 60,         /* headphone out L/R, line out L/R volume       */
    90, 94,                 /* headphone, line out enable / output short     */
    98,                     /* charge pump 0                                */
};
#define CODEC_DUMP_COUNT (sizeof CODEC_DUMP_REGS / sizeof CODEC_DUMP_REGS[0])
typedef struct { uint8_t reg; uint16_t val; } codec_reg_t;
volatile codec_reg_t codecDump[CODEC_DUMP_COUNT];   /* refreshed every second */
volatile uint32_t codecDumpRuns = 0;
volatile uint32_t codecDumpLastFails = 0;   /* failed reads in the last dump, of CODEC_DUMP_COUNT */
volatile uint32_t codecDumpBadRuns   = 0;   /* dumps with at least one failed read            */
/* DEBUG: everything the LEFT line output needs, checked after every dump.
 * 0 = all good. Otherwise each set bit is one thing that is off:
 *   0x001 SYSCLK/DSP clock off (R22)     0x002 VMID off (R5)
 *   0x004 bias off (R4)                  0x008 charge pump off (R98)
 *   0x010 left DAC off (R18)             0x020 left line out PGA off (R15)
 *   0x040 left output stage not fully on (R94)
 *   0x080 left line out muted (R59)      0x100 DAC muted (R33)
 *   0x200 a register read failed */
volatile uint32_t lineOutLeftFaults = 0xFFFF;
/* values right after codec_init, to compare against the live dump above */
volatile uint16_t codecDumpFirst12 = 0;   /* power mgmt 0, bit 1 = INL_ENA set by codec_init    */
volatile uint16_t codecDumpFirst22 = 0;   /* clock rates 2, bit 2 = CLK_SYS_ENA set by codec_init */
volatile uint16_t codecDumpFirst33 = 0;   /* DAC digital 1, written 0 by codec_init (unmute)    */
volatile uint16_t codecDumpFirst94 = 0;   /* line out enables, set by the start-up sequence     */

/* DEBUG: where start-up got to, and what the audio interface reported.
 * startupStage: 1 Init_State, 2 Init_Effects, 3 effects done, 4 starting SAI,
 * 5 SAI started / codec_init retrying, 6 codec ready, 7 main loop.
 * Watch rxDmaRemaining / txDmaRemaining: if they never change, DMA is not moving. */
volatile uint32_t startupStage       = 0;
volatile HAL_StatusTypeDef saiRxStartStatus = HAL_OK;
volatile HAL_StatusTypeDef saiTxStartStatus = HAL_OK;
volatile uint32_t saiErrorCount      = 0;
volatile uint32_t saiErrorCodeA      = 0;   /* HAL_SAI_ERROR_* bits, block A (TX)  */
volatile uint32_t saiErrorCodeB      = 0;   /* HAL_SAI_ERROR_* bits, block B (RX)  */
volatile uint32_t errorHandlerCaller = 0;   /* nonzero = Error_Handler ran, address of the caller */
volatile uint32_t rxDmaRemaining     = 0;
volatile uint32_t txDmaRemaining     = 0;
volatile uint32_t audioRestarts      = 0;   /* times the watchdog had to restart SAI */
volatile uint32_t i2cRecoveries      = 0;   /* bus recoveries run (one per failed codec_init) */
volatile uint32_t i2cSdaStuckCount   = 0;   /* recoveries that found SDA held low by the codec */

/* DEBUG: I2C stress test results, one set with SAI clocks off, one with them on */
typedef struct {
    uint32_t reads;       /* attempts made                                   */
    uint32_t ok;          /* returned 0x8904                                 */
    uint32_t noAck;       /* HAL error with I2C error 0x04 (NACK)            */
    uint32_t otherErr;    /* any other HAL error / timeout                   */
    uint32_t wrongId;     /* read completed but value was not 0x8904         */
    uint16_t lastWrongId; /* most recent wrong value: bit flips of 0x8904 = noise */
    uint32_t lastI2cErr;  /* most recent HAL_I2C_ERROR_* bits                */
} i2c_stress_t;
volatile i2c_stress_t i2cStressNoSai;
volatile i2c_stress_t i2cStressWithSai;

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

static void Tick(void);
static HAL_StatusTypeDef codec_read(uint8_t reg, uint16_t *val);
int codec_init(void);
int codec_set_line_volume_db(int db);
#if CONFIG_MPU_DMA
static void mpu_dma_noncacheable(void);
#endif
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* I2C noise filters. The digital filter ignores any pulse shorter than
 * 15 I2C kernel clocks (15 x 250 ns = 3.75 us with the 4 MHz CSI clock), which
 * removes coupled spikes from the SAI clocks while leaving the 50 us SCL
 * half-periods at 10 kHz untouched. Lower it if the I2C clock is raised
 * (keep it well under half an SCL period). */
#define I2C_DIGITAL_FILTER  15u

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
    i2cRecoveries++;
    HAL_I2C_DeInit(&hi2c1);

    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Pin   = GPIO_PIN_6 | GPIO_PIN_7;           /* PB6 SCL, PB7 SDA */
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6 | GPIO_PIN_7, GPIO_PIN_SET);
    HAL_GPIO_Init(GPIOB, &g);
    HAL_Delay(1);

    if (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_7) == GPIO_PIN_RESET) i2cSdaStuckCount++;

    for (int i = 0; i < 9 && HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_7) == GPIO_PIN_RESET; i++) {
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_RESET);
        HAL_Delay(1);
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_SET);
        HAL_Delay(1);
    }

    /* STOP: SDA low -> high while SCL is high */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_RESET);
    HAL_Delay(1);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_SET);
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
    saiRxStartStatus = HAL_SAI_Receive_DMA(&hsai_BlockB1, (uint8_t *)dma.rx, 2 * HALF);

    /* RX takes its frame sync internally from TX. If RX starts part-way into
     * TX's first frame it flags an early/late frame sync, and HAL's IRQ
     * handler reacts by aborting the DMA, which silences audio for good.
     * The hardware re-aligns on the next frame on its own, so these two
     * interrupts are switched off; over/underrun reporting stays on. */
    __HAL_SAI_DISABLE_IT(&hsai_BlockB1, SAI_IT_AFSDET | SAI_IT_LFSDET);

    saiTxStartStatus = HAL_SAI_Transmit_DMA(&hsai_BlockA1, (uint8_t *)dma.tx, 2 * HALF);
}

/* If either SAI block has stopped (HAL aborted it after an error), restart
 * both from clean buffers. Call regularly from the main loop. */
static void audio_watchdog(void);

/* DEBUG: read the codec ID repeatedly and sort the outcomes. Recovers the
 * bus after every failure so one bad transfer does not spoil the rest. */
static void i2c_stress(volatile i2c_stress_t *s)
{
    for (uint32_t n = 0; n < I2C_STRESS_READS; n++) {
        uint16_t id = 0;
        HAL_StatusTypeDef st = codec_read(WM_R0_ID_RESET, &id);
        s->reads++;
        if (st == HAL_OK) {
            if (id == 0x8904u) s->ok++;
            else { s->wrongId++; s->lastWrongId = id; }
        } else {
            uint32_t e = HAL_I2C_GetError(&hi2c1);
            s->lastI2cErr = e;
            if (e & HAL_I2C_ERROR_AF) s->noAck++;
            else                      s->otherErr++;
            i2c_bus_recover();
        }
    }
}

static void audio_watchdog(void)
{
    if (hsai_BlockA1.State == HAL_SAI_STATE_BUSY_TX &&
        hsai_BlockB1.State == HAL_SAI_STATE_BUSY_RX) return;

    HAL_SAI_DMAStop(&hsai_BlockA1);
    HAL_SAI_DMAStop(&hsai_BlockB1);
    memset(&dma, 0, sizeof dma);
    audio_start();
    audioRestarts++;
}

/* DEBUG: DMA items left before the buffer wraps. Changing = DMA is moving. */
static void update_dma_debug(void)
{
    rxDmaRemaining = ((DMA_Stream_TypeDef *)hdma_sai1_b.Instance)->NDTR;
    txDmaRemaining = ((DMA_Stream_TypeDef *)hdma_sai1_a.Instance)->NDTR;
}

/* DEBUG: record the start-up stage and show it in binary on the
 * stereo (bit 0), effect (bit 1) and pedal (bit 2) status LEDs */
static void set_stage(uint32_t n)
{
    startupStage = n;
    HAL_GPIO_WritePin(stereo_status_led_GPIO_Port, stereo_status_led_Pin, (n & 1u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(effect_status_led_GPIO_Port, effect_status_led_Pin, (n & 2u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(pedal_status_led_GPIO_Port,  pedal_status_led_Pin,  (n & 4u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void Debug_Fault_Blink(GPIO_TypeDef *port, uint16_t pin)
{
    __disable_irq();
    /* the LED pins may not be set up yet if this runs during the MX_ inits */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Pin   = pin;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(port, &g);
    while (1) {
        HAL_GPIO_TogglePin(port, pin);
        for (volatile uint32_t i = 0; i < 2000000u; i++) {}   /* busy wait, interrupts are off */
    }
}

static uint16_t codec_dump_value(uint8_t reg);

/* DEBUG: fill lineOutLeftFaults from the latest dump */
static void check_left_output(void)
{
    uint16_t r4 = codec_dump_value(4),   r5 = codec_dump_value(5);
    uint16_t r15 = codec_dump_value(15), r18 = codec_dump_value(18);
    uint16_t r22 = codec_dump_value(22), r33 = codec_dump_value(33);
    uint16_t r59 = codec_dump_value(59), r94 = codec_dump_value(94);
    uint16_t r98 = codec_dump_value(98);
    uint32_t f = 0;

    if (r4 == 0xFFFF || r5 == 0xFFFF || r15 == 0xFFFF || r18 == 0xFFFF || r22 == 0xFFFF ||
        r33 == 0xFFFF || r59 == 0xFFFF || r94 == 0xFFFF || r98 == 0xFFFF) {
        lineOutLeftFaults = 0x200;   /* can't judge the rest from failed reads */
        return;
    }
    if ((r22 & 0x0006u) != 0x0006u) f |= 0x001;
    if (!(r5  & 0x0001u))           f |= 0x002;
    if (!(r4  & 0x0001u))           f |= 0x004;
    if (!(r98 & 0x0001u))           f |= 0x008;
    if (!(r18 & 0x0008u))           f |= 0x010;
    if (!(r15 & 0x0002u))           f |= 0x020;
    if ((r94 & 0x00F0u) != 0x00F0u) f |= 0x040;
    if (r59 & 0x0100u)              f |= 0x080;
    if (r33 & 0x0008u)              f |= 0x100;
    lineOutLeftFaults = f;
}

/* DEBUG: read every register in CODEC_DUMP_REGS into codecDump[] */
__attribute__((unused)) static void codec_dump(void)
{
    uint32_t fails = 0;
    for (uint32_t i = 0; i < CODEC_DUMP_COUNT; i++) {
        uint16_t v = 0xFFFF;                          /* 0xFFFF = read failed */
        if (codec_read(CODEC_DUMP_REGS[i], &v) != HAL_OK) {
            v = 0xFFFF;
            fails++;
        }
        codecDump[i].reg = CODEC_DUMP_REGS[i];
        codecDump[i].val = v;
    }
    codecDumpRuns++;
    codecDumpLastFails = fails;
    if (fails) {
        codecDumpBadRuns++;
        i2c_bus_recover();   /* if the next dump reads fine, the bus was just stuck */
    }
    check_left_output();
}

/* DEBUG: value of one register from the last dump, 0xFFFF if not in the list */
static uint16_t codec_dump_value(uint8_t reg)
{
    for (uint32_t i = 0; i < CODEC_DUMP_COUNT; i++) {
        if (codecDump[i].reg == reg) return codecDump[i].val;
    }
    return 0xFFFF;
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

  set_stage(1);
  Init_State();
  set_stage(2);
  Init_Effects();
  set_stage(3);

  /* Start the audio clocks first, then configure the codec. Start the
  * synchronous slave (RX) before the master (TX), which generates BCLK/LRCLK. */
#if CONFIG_MPU_DMA
  mpu_dma_noncacheable();         /* before touching the buffer */
#endif
  memset(&dma, 0, sizeof dma);

  /* Flush-to-zero: decaying feedback tails must not run through slow
    * denormal arithmetic. FPSCR bit 24 = FZ. */
  __set_FPSCR(__get_FPSCR() | (1u << 24));

#if I2C_STRESS_TEST
  i2c_stress(&i2cStressNoSai);       /* SAI clocks off */
#endif
  set_stage(4);
  audio_start();
  set_stage(5);
#if I2C_STRESS_TEST
  HAL_Delay(10);
  i2c_stress(&i2cStressWithSai);     /* SAI clocks running */
#endif

  /* The codec can take 10-20 s after power-up before it answers on I2C, so
   * keep retrying instead of giving up. Audio stays silent until this passes. */
  while (1) {
    codecInitAttempts++;
    audio_watchdog();
    update_dma_debug();
    if (codecInitAttempts > 1) i2c_bus_recover();   /* free the bus after a failed attempt */
    codecInitLast = codec_init();
    if (codecInitAttempts <= CODEC_HISTORY_LEN) {               /* DEBUG */
      codecInitHistory[codecInitAttempts - 1] = (int8_t)codecInitLast;
    }
    if (codecInitLast == 0) break;
#if CODEC_REG_DUMP
    codec_dump();        /* DEBUG: register state right after the failed attempt */
#endif
    HAL_Delay(CODEC_RETRY_MS);
  }
  codecReady = true;
  set_stage(6);

#if CODEC_REG_DUMP
  /* DEBUG: snapshot the codec registers right after init */
  codec_dump();
  codecDumpFirst12 = codec_dump_value(12);
  codecDumpFirst22 = codec_dump_value(22);
  codecDumpFirst33 = codec_dump_value(33);
  codecDumpFirst94 = codec_dump_value(94);
  uint32_t dumpT0 = HAL_GetTick();
#endif

  HAL_TIM_Base_Start_IT(&htim7);    /* 20 ms Tick */
  set_stage(7);

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    audio_watchdog();
    update_dma_debug();

#if CODEC_REG_DUMP
    /* DEBUG: re-read the codec registers every second; if they fall back to
     * reset values after start-up, the codec is being reset (power/brownout) */
    if ((HAL_GetTick() - dumpT0) >= 1000u) {
      dumpT0 += 1000u;
      codec_dump();
    }
#endif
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
/// @param
static void Tick(void) {
    globalTick++;
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM7) {
        Tick();
    }
}

static HAL_StatusTypeDef codec_write(uint8_t reg, uint16_t val)
{
    uint8_t b[2] = { (uint8_t)(val >> 8), (uint8_t)(val & 0xFF) };
    HAL_StatusTypeDef st = HAL_ERROR;
    /* a NACKed write did not take effect, so retrying it is safe */
    for (int attempt = 0; attempt < CODEC_WRITE_TRIES; attempt++) {
        st = HAL_I2C_Mem_Write(&hi2c1, WM8904_ADDR, reg, I2C_MEMADD_SIZE_8BIT, b, 2, 100);
        if (st == HAL_OK) return HAL_OK;
        codecWriteRetries++;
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
    bool first = true;
    do {
        if (codec_read(WM_R112_WSEQ4, &v) == HAL_OK) {
            if (first) { wseqFirstRead = v; first = false; }   /* DEBUG */
            if (!(v & 1u)) {
                wseqWaitMs = HAL_GetTick() - t0;               /* DEBUG */
                HAL_Delay(WSEQ_SETTLE_MS);   /* margin in case BUSY was read before it set */
                return 0;
            }
        }
    } while ((HAL_GetTick() - t0) < timeout_ms);
    wseqWaitMs = HAL_GetTick() - t0;
    return -1;
}

/* Line output volume in dB, -57 .. +6 in 1 dB steps (code 57 = 0 dB).
 * Writing VU = 1 updates left and right together. Zero-cross is left off so
 * the change can never wait for a crossing that does not come. */
int codec_set_line_volume_db(int db)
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
/* Line outputs, enabled explicitly instead of trusting the start-up
 * sequence. Order follows the datasheet output enable: clocks, charge pump,
 * DACs and output PGAs first, then the output stage in four steps, removing
 * the output short last so there is no pop. Every step only sets bits, so
 * running it after the sequence already did the work is harmless. */
/* Bias and VMID (the analog mid-rail reference, decoupled on VMIDC). The
 * start-up sequence was meant to do this but VMIDC stayed at ~0 V. Bias
 * first, then VMID with the fast-start divider to charge the VMIDC cap,
 * then drop to the normal divider. VERIFY bits against the datasheet. */
__attribute__((unused)) static int analog_bias_enable(void)
{
    if (codec_update(WM_R4_BIAS0, 0x0001u, 0x0001u) != HAL_OK) return -1;   /* BIAS_ENA                 */
    HAL_Delay(1);
    if (codec_update(WM_R5_VMID0, 0x0047u, 0x0047u) != HAL_OK) return -2;   /* BUF_ENA, RES=11, ENA     */
    HAL_Delay(50);                                                           /* charge VMIDC             */
    if (codec_update(WM_R5_VMID0, 0x0006u, 0x0002u) != HAL_OK) return -3;   /* RES=01 normal            */
    return 0;
}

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

static int hp_outputs_disable(void)
{
    if (codec_write(WM_R90_HP0, 0x0077) != HAL_OK) return -1;   /* HPL/R_RMV_SHORT = 0  */
    HAL_Delay(1);
    if (codec_write(WM_R90_HP0, 0x0000) != HAL_OK) return -2;   /* HPL/R ENA/DLY/OUTP=0 */
    return 0;
}

/* Returns 0 on success, negative on failure. */
int codec_init(void)
{
    uint16_t id = 0;

    /* 1. Reset and sanity-check the I2C link. */
    if (codec_write(WM_R0_ID_RESET, 0x0000) != HAL_OK) return -1;
    HAL_Delay(5);
    if (codec_read(WM_R0_ID_RESET, &id) != HAL_OK || id != 0x8904) return -2;
#if CODEC_ID_ONLY
    return 0;   /* TEMP: I2C link check only, skip the power-up */
#endif

    /* 2. Clocks. R21 (256 x fs) and R25 (I2S, 24-bit, BCLK/LRCLK inputs)
     *    already match this design at their reset defaults. */
    if (codec_write(WM_R20_CLK0, 0x0000) != HAL_OK) return -3;              /* MCLK_DIV = 0 */
    if (codec_update(WM_R22_CLK2, 1u << 2, 1u << 2) != HAL_OK) return -4;   /* CLK_SYS_ENA  */

    /* 3. Datasheet "Quick start-up (default sequence)". It enables VMID (and
     *    VMID_BUF_ENA, which holds unused analog inputs at VMID), the charge
     *    pump, the DACs, the headphone AND line output stages, and runs the DC
     *    servo. About 300 ms at the 12.288 MHz SYSCLK that MCLK_DIV = 0 gives. */
    if (codec_write(WM_R108_WSEQ0, 0x0100) != HAL_OK) return -5;            /* WSEQ_ENA     */
    if (codec_write(WM_R111_WSEQ3, 0x0100) != HAL_OK) return -6;            /* start at 0   */
    if (wseq_wait_idle(1000) != 0) return -7;
    if (codec_write(WM_R33_DAC1, 0x0000) != HAL_OK) return -8;              /* unmute DACs  */

    if (hp_outputs_disable() != 0) return -9;
#if CODEC_VMID_ENABLE
    if (analog_bias_enable() != 0) return -16;
#endif
    lineOutEnableResult = line_outputs_enable();
    if (lineOutEnableResult != 0) { lineOutI2cError = HAL_I2C_GetError(&hi2c1); return -15; }

    /* 4. Input path: mono guitar on IN1L, single-ended, left channel only.
     *    R46 reset value is already 0x0004 (select IN1L, single-ended); it is
     *    written explicitly so the intent is visible. In single-ended mode the
     *    ADC signal is phase-inverted and carries +6 dB of conversion gain, so
     *    0 dBFS is 0.50 Vrms at LIN_VOL = 0 dB.
     *    VERIFY: LIN_VOL = 00101 is the 0 dB reset gain; adjust once you know
     *    your buffer's output level. */
    if (codec_write(WM_R46_LIN_IP, 0x0004) != HAL_OK) return -10;
    if (codec_update(WM_R12_PWR0, 1u << 1, 1u << 1) != HAL_OK) return -11;  /* INL_ENA      */
    if (codec_update(WM_R18_PWR6, 1u << 1, 1u << 1) != HAL_OK) return -12;  /* ADCL_ENA     */
    if (codec_update(WM_R44_LIN, 0x009Fu, 0x0005u) != HAL_OK) return -13;   /* unmute, 0 dB */

    /* 5. Line outputs: full scale is 1.0 Vrms (2.83 Vpp) at 0 dB. That is hot
     *    for many guitar amp inputs; trim it here or from a knob later. */
    if (codec_set_line_volume_db(0) != 0) return -14;

    return 0;
}

#if CONFIG_MPU_DMA
/* Make the DMA block normal, NON-cacheable memory so the CPU and the SAI DMA
 * never see stale cache lines. Cortex-M7 MPU regions must be a power of two in
 * size and aligned to their size, which is why the block is exactly 1 KB.
 * VERIFY: region number 7 must not clash with a region CubeMX already set. */
static void mpu_dma_noncacheable(void)
{
    MPU_Region_InitTypeDef r;
    memset(&r, 0, sizeof r);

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
#endif

/* ------------------------------------------------------------------------ */
/* SAI + DMA, double-buffered (half / complete callbacks)                   */
/* ------------------------------------------------------------------------ */

/* Input and output run on the same frame clock, so both RX callbacks drive
 * processing. When RX finishes half N, TX has just finished reading half N, so
 * that half is free to overwrite; it plays one half-buffer later. Total
 * input-to-output delay is about two blocks (2 x 32 / 48000 = 1.33 ms). */
void HAL_SAI_RxHalfCpltCallback(SAI_HandleTypeDef *hsai)
{
    if (hsai == &hsai_BlockB1) {
        PROF_BEGIN();
        dsp_block(&dma.rx[0], &dma.tx[0]);
        PROF_END();
    }
}

/* DEBUG: HAL calls this on SAI errors (frame sync, clock config, over/underrun).
 * For frame and clock errors HAL also aborts the DMA, which stops all audio. */
void HAL_SAI_ErrorCallback(SAI_HandleTypeDef *hsai)
{
    saiErrorCount++;
    if (hsai == &hsai_BlockA1) saiErrorCodeA |= hsai->ErrorCode;
    if (hsai == &hsai_BlockB1) saiErrorCodeB |= hsai->ErrorCode;
}

void HAL_SAI_RxCpltCallback(SAI_HandleTypeDef *hsai)
{
    if (hsai == &hsai_BlockB1) {
        PROF_BEGIN();
        dsp_block(&dma.rx[HALF], &dma.tx[HALF]);
        PROF_END();
    }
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
  errorHandlerCaller = (uint32_t)__builtin_return_address(0);   /* DEBUG: look up in the .map / disassembly */
  Debug_Fault_Blink(batt_led_red_GPIO_Port, batt_led_red_Pin);   /* DEBUG: never returns */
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
