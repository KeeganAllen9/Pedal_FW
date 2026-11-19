#include "ioState.h"
#include "main.h"
#include "effects.h"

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
#define ADC_CHANNEL_COUNT 8
/// @brief scan rank of the battery divider, 0-based
#define ADC_BATT_RANK 7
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
    3,  // ch5  PB1 pot_4
    1,  // ch18 PA4 pot_2
    0,  // ch15 PA3 pot_1
    2,  // ch19 PA5 pot_3
    4,  // ch16 PA0 pot_5
    5,  // ch3  PA6 pot_6
    6,  // ch9  PB0 pot_7 (Nucleo LD1's pin)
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

// tap tempo -------------------------------------------------------------

/// @brief tap tempo button: Nucleo B1 on PC13, high when pressed, pulled down on the board
#define TAP_BUTTON_PORT GPIOC
#define TAP_BUTTON_PIN  GPIO_PIN_13
#define TAP_BUTTON_PRESSED GPIO_PIN_SET
/// @brief a change must hold this long to count, ms
#define TAP_DEBOUNCE_MS 20u
/// @brief taps further apart than this start a new tempo, ms. a little over the longest delay
#define TAP_MAX_INTERVAL_MS 2000u
/// @brief shortest delay a tap can set, ms
#define TAP_MIN_INTERVAL_MS 60u
/// @brief holding the button this long clears the delay, ms
#define TAP_HOLD_MS 1000u
/// @brief tap intervals averaged for the delay time
#define TAP_AVERAGE_COUNT 4u
/// @brief tempo LED: Nucleo LD2 (yellow) on PE1, high = on. PB0 (LD1) is pot 7's input now
#define TAP_LED_PORT GPIOE
#define TAP_LED_PIN  GPIO_PIN_1
/// @brief how long the tempo LED stays on each beat, ms
#define TAP_LED_ON_MS 60u

volatile float tapDelayMs = 0.0f;

/// @brief debounced button state and the time of its last change
static bool tapPressed = false;
static uint32_t tapChangedAt = 0u;
/// @brief raw state waiting out the debounce, and when it first appeared
static bool tapCandidate = false;
static uint32_t tapCandidateAt = 0u;
/// @brief time of the last tap, valid while tapHaveLast
static uint32_t tapLastAt = 0u;
static bool tapHaveLast = false;
/// @brief this press has cleared the delay, it doesn't count as a tap
static bool tapHoldUsed = false;
/// @brief the last few tap intervals, ms
static uint32_t tapIntervals[TAP_AVERAGE_COUNT];
static uint32_t tapIntervalCount = 0u;
static uint32_t tapIntervalNext = 0u;

/// @brief a debounced press at time now: times it against the last tap and averages the intervals
static void tap_pressed(uint32_t now) {
    if (tapHaveLast && now - tapLastAt <= TAP_MAX_INTERVAL_MS && now - tapLastAt >= TAP_MIN_INTERVAL_MS) {
        tapIntervals[tapIntervalNext] = now - tapLastAt;
        tapIntervalNext = (tapIntervalNext + 1u) % TAP_AVERAGE_COUNT;
        if (tapIntervalCount < TAP_AVERAGE_COUNT) tapIntervalCount++;
        uint32_t sum = 0u;
        for (uint32_t k = 0u; k < tapIntervalCount; k++) sum += tapIntervals[k];
        tapDelayMs = (float)sum / (float)tapIntervalCount;
    } else {
        // too long since the last tap: this one starts a new tempo
        tapIntervalCount = 0u;
        tapIntervalNext = 0u;
    }
    tapLastAt = now;
    tapHaveLast = true;
}

/// @brief tempo LED: lit for the hold while the button is down, otherwise flashes once per repeat,
/// in step with the last tap, at the time the delay actually uses. off with no tempo set
static void tap_led(uint32_t now) {
    bool on = false;
    if (tapPressed && !tapHoldUsed) {
        on = true;
    } else if (tapDelayMs > 0.0f && tapHaveLast) {
        float periodMs = tapDelayMs;
        const float minMs = DELAY_MIN_SAMPLES * (1000.0f / SAMPLE_SPEED);
        const float maxMs = DELAY_MAX_SAMPLES * (1000.0f / SAMPLE_SPEED);
        if (stereoState == STEREO_PINGPONG && periodMs > 0.5f * maxMs) periodMs = 0.5f * maxMs;
        if (periodMs < minMs) periodMs = minMs;
        if (periodMs > maxMs) periodMs = maxMs;
        uint32_t period = (uint32_t)(periodMs + 0.5f);
        on = (now - tapLastAt) % period < TAP_LED_ON_MS;
    }
    HAL_GPIO_WritePin(TAP_LED_PORT, TAP_LED_PIN, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

void Tap_Poll(void) {
    uint32_t now = HAL_GetTick();
    bool raw = HAL_GPIO_ReadPin(TAP_BUTTON_PORT, TAP_BUTTON_PIN) == TAP_BUTTON_PRESSED;

    // a change counts once it has held for the debounce time, timed from when it first appeared
    if (raw != tapPressed) {
        if (raw != tapCandidate) {
            tapCandidate = raw;
            tapCandidateAt = now;
        } else if (now - tapCandidateAt >= TAP_DEBOUNCE_MS) {
            tapPressed = raw;
            tapChangedAt = tapCandidateAt;
            if (tapPressed) {
                tapHoldUsed = false;
                tap_pressed(tapChangedAt);
            }
        }
    } else {
        tapCandidate = raw;
    }

    // held: clear the delay. the press that cleared it can't start a new tempo
    if (tapPressed && !tapHoldUsed && now - tapChangedAt >= TAP_HOLD_MS) {
        tapHoldUsed = true;
        tapDelayMs = 0.0f;
        tapHaveLast = false;
        tapIntervalCount = 0u;
        tapIntervalNext = 0u;
    }

    tap_led(now);
}

void Init_State(void) {
    // tempo LED, off until a tempo is set. MX_GPIO_Init has already clocked GPIOB
    HAL_GPIO_WritePin(TAP_LED_PORT, TAP_LED_PIN, GPIO_PIN_RESET);
    GPIO_InitTypeDef ledConfig = {0};
    ledConfig.Pin   = TAP_LED_PIN;
    ledConfig.Mode  = GPIO_MODE_OUTPUT_PP;
    ledConfig.Pull  = GPIO_NOPULL;
    ledConfig.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(TAP_LED_PORT, &ledConfig);

    // tap tempo button. MX_GPIO_Init has already clocked GPIOC
    GPIO_InitTypeDef tapConfig = {0};
    tapConfig.Pin  = TAP_BUTTON_PIN;
    tapConfig.Mode = GPIO_MODE_INPUT;
    tapConfig.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(TAP_BUTTON_PORT, &tapConfig);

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
