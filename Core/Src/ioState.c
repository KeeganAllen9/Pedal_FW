#include "ioState.h"
#include "main.h"

extern ADC_HandleTypeDef hadc1;
extern TIM_HandleTypeDef htim6;

volatile uint32_t globalTick = 0;
volatile float pots[LINPOT_COUNT] = {};
volatile float battLevel = 0.0f;

volatile io_state_t ioState = IO_STATE_DISABLED;
volatile stereo_state_t stereoState = STEREO_DISABLED;
volatile bool effectEnabled = false;

// ADC -------------------------------------------------------------

/// @brief conversions per scan, must match NbrOfConversion in CubeMX
#define ADC_CHANNEL_COUNT 7
/// @brief rank of the battery divider in the scan (0-based)
#define ADC_BATT_RANK 6

/// @brief 12 bit full scale
#define ADC_FULL_SCALE 4095.0f
/// @brief raw readings below MIN read as 0 and above MAX read as 1, so the
/// pot ends are always reachable despite wiper resistance and noise
#define POT_RAW_MIN 40.0f
#define POT_RAW_MAX 4055.0f
/// @brief one-pole smoothing per scan (100 Hz). 0.3 settles in about 100 ms
#define POT_SMOOTH 0.3f
/// @brief pots[] only moves once the filtered reading is this far away (fraction
/// of travel), so ADC noise cannot wobble a still knob. 0.004 is about 16 ADC counts
#define POT_HYSTERESIS 0.004f
/// @brief how long Init_State waits for the first scan before giving up
#define ADC_FIRST_SCAN_TIMEOUT_MS 50u

/// @brief which pots[] entry each scan rank feeds, -1 = not a pot.
/// ranks follow the CubeMX order: ch3 ch4 ch5 ch7 ch8 ch9 ch10
static const int8_t ADC_RANK_TO_POT[ADC_CHANNEL_COUNT] = {
    0,  // ch3  PA6 linpot_1
    2,  // ch4  PC4 linpot_3
    5,  // ch5  PB1 linpot_6
    1,  // ch7  PA7 linpot_2
    3,  // ch8  PC5 linpot_4
    4,  // ch9  PB0 linpot_5
    -1, // ch10 PC0 batt_status_adc
};

/// @brief DMA target. DMA1 cannot reach DTCM (where normal variables live), so
/// this sits in AXI SRAM. Padded to a full 32 byte cache line for invalidation.
__attribute__((section(".dma_buffer"), aligned(32))) static volatile uint16_t adcRaw[16];

static volatile bool adcFirstScanDone = false;

/// @brief smoothed readings before hysteresis, from -POT_HYSTERESIS to 1 + POT_HYSTERESIS
static float potFiltered[LINPOT_COUNT];

static inline float clampf(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

/// @brief called by HAL at the end of every scan (TIM6, 100 Hz)
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc) {
    if (hadc->Instance != ADC1) return;

    // only needed if the D-cache ever gets enabled
    if (SCB->CCR & SCB_CCR_DC_Msk) {
        SCB_InvalidateDCache_by_Addr((void *)adcRaw, sizeof adcRaw);
    }

    for (int r = 0; r < ADC_CHANNEL_COUNT; r++) {
        int p = ADC_RANK_TO_POT[r];
        if (p < 0) continue;

        float v = clampf(((float)adcRaw[r] - POT_RAW_MIN) * (1.0f / (POT_RAW_MAX - POT_RAW_MIN)), 0.0f, 1.0f);
        // widened by the hysteresis on both sides so pots[] can still reach 0 and 1
        v = v * (1.0f + 2.0f * POT_HYSTERESIS) - POT_HYSTERESIS;
        if (adcFirstScanDone) {
            potFiltered[p] += POT_SMOOTH * (v - potFiltered[p]);
            if (potFiltered[p] > pots[p] + POT_HYSTERESIS) {
                pots[p] = potFiltered[p] - POT_HYSTERESIS;
            } else if (potFiltered[p] < pots[p] - POT_HYSTERESIS) {
                pots[p] = potFiltered[p] + POT_HYSTERESIS;
            }
        } else {
            potFiltered[p] = v;
            pots[p] = clampf(v, 0.0f, 1.0f);
        }
    }

    battLevel = (float)adcRaw[ADC_BATT_RANK] * (1.0f / ADC_FULL_SCALE);
    adcFirstScanDone = true;
}

/// @brief calibrates the ADC, starts the TIM6-triggered scan and waits for the first result
static void Start_ADC(void) {
    if (HAL_ADCEx_Calibration_Start(&hadc1, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED) != HAL_OK) {
        Error_Handler();
    }
    if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)adcRaw, ADC_CHANNEL_COUNT) != HAL_OK) {
        Error_Handler();
    }
    if (HAL_TIM_Base_Start(&htim6) != HAL_OK) {
        Error_Handler();
    }

    // so Init_Effects starts from the real knob positions instead of 0
    uint32_t t0 = HAL_GetTick();
    while (!adcFirstScanDone && (HAL_GetTick() - t0) < ADC_FIRST_SCAN_TIMEOUT_MS) {}
}

void Init_State(void) {
    globalTick = 0;
    for (int i = 0; i < LINPOT_COUNT; i++) {
        pots[i] = 0.0;
    }
    Start_ADC();
}
