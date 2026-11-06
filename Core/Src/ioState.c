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
/// @brief scan rank of the battery divider, 0-based
#define ADC_BATT_RANK 6
/// @brief 12-bit full scale
#define ADC_FULL_SCALE 4095.0f
/// @brief raw readings outside MIN to MAX read as 0 or 1, so the pot ends are reachable
#define POT_RAW_MIN 40.0f
#define POT_RAW_MAX 4055.0f
/// @brief one-pole smoothing per scan, settles in about 100 ms
#define POT_SMOOTH 0.3f
/// @brief how far the smoothed reading must move before pots[] follows, about 16 ADC counts
#define POT_HYSTERESIS 0.004f
/// @brief how long Init_State waits for the first scan
#define ADC_FIRST_SCAN_TIMEOUT_MS 50u

/// @brief pots[] entry fed by each scan rank, -1 = not a pot
static const int8_t ADC_RANK_TO_POT[ADC_CHANNEL_COUNT] = {
    0,  // ch3  PA6 linpot_1
    2,  // ch4  PC4 linpot_3
    5,  // ch5  PB1 linpot_6
    1,  // ch7  PA7 linpot_2
    3,  // ch8  PC5 linpot_4
    4,  // ch9  PB0 linpot_5
    -1, // ch10 PC0 batt_status_adc
};

/// @brief DMA target, in AXI SRAM because DMA1 cannot reach DTCM. padded to a cache line
__attribute__((section(".dma_buffer"), aligned(32))) static volatile uint16_t adcRaw[16];

/// @brief set once the first scan has loaded pots[]
static volatile bool adcFirstScanDone = false;

/// @brief smoothed readings before hysteresis, -POT_HYSTERESIS to 1 + POT_HYSTERESIS
static float potFiltered[LINPOT_COUNT];

/// @brief limits x to the range lo to hi
static inline float clampf(float x, float lo, float hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

/// @brief updates pots[] and battLevel at the end of every scan (TIM6, 100 Hz)
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc) {
    if (hadc->Instance != ADC1) return;

    // only needed if the D-cache ever gets enabled
    if (SCB->CCR & SCB_CCR_DC_Msk) {
        SCB_InvalidateDCache_by_Addr((void *)adcRaw, sizeof adcRaw);
    }

    for (int rank = 0; rank < ADC_CHANNEL_COUNT; rank++) {
        int pot = ADC_RANK_TO_POT[rank];
        if (pot < 0) continue;

        float reading = clampf(((float)adcRaw[rank] - POT_RAW_MIN) * (1.0f / (POT_RAW_MAX - POT_RAW_MIN)), 0.0f, 1.0f);
        // widened so pots[] can still reach 0 and 1 through the hysteresis
        reading = reading * (1.0f + 2.0f * POT_HYSTERESIS) - POT_HYSTERESIS;
        if (adcFirstScanDone) {
            potFiltered[pot] += POT_SMOOTH * (reading - potFiltered[pot]);
            if (potFiltered[pot] > pots[pot] + POT_HYSTERESIS) {
                pots[pot] = potFiltered[pot] - POT_HYSTERESIS;
            } else if (potFiltered[pot] < pots[pot] - POT_HYSTERESIS) {
                pots[pot] = potFiltered[pot] + POT_HYSTERESIS;
            }
        } else {
            potFiltered[pot] = reading;
            pots[pot] = clampf(reading, 0.0f, 1.0f);
        }
    }

    battLevel = (float)adcRaw[ADC_BATT_RANK] * (1.0f / ADC_FULL_SCALE);
    adcFirstScanDone = true;
}

void Init_State(void) {
    if (HAL_ADCEx_Calibration_Start(&hadc1, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED) != HAL_OK) {
        Error_Handler();
    }
    if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)adcRaw, ADC_CHANNEL_COUNT) != HAL_OK) {
        Error_Handler();
    }
    if (HAL_TIM_Base_Start(&htim6) != HAL_OK) {
        Error_Handler();
    }

    // so the first audio block starts from the real knob positions
    uint32_t startTick = HAL_GetTick();
    while (!adcFirstScanDone && (HAL_GetTick() - startTick) < ADC_FIRST_SCAN_TIMEOUT_MS) {}
}
