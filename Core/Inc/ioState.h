#ifndef STATE_H
#define STATE_H

#include <stdint.h>
#include <stdbool.h>

#define LINPOT_COUNT 7

/// @brief which jacks are connected
typedef enum io_state_t {
    IO_STATE_DISABLED = 0x00,
    IO_STATE_ENABLED_NO_OUTPUT = 0x01,
    IO_STATE_ENABLED_MONO = 0x02,
    IO_STATE_ENABLED_STEREO = 0x03
} io_state_t;

/// @brief stereo output: mono, plain stereo, or how the delay repeats are placed across the outputs
typedef enum stereo_state_t {
    /// @brief both outputs carry the same mono signal
    STEREO_DISABLED = 0x00,
    /// @brief repeats alternate left, right, left, ...
    STEREO_PINGPONG = 0x01,
    /// @brief the first repeat leans left (right side -6 dB), the second is fully left; the reverb tail drifts left as it ages
    STEREO_PANLEFT = 0x02,
    /// @brief the first repeat leans right (left side -6 dB), the second is fully right; the reverb tail drifts right as it ages
    STEREO_PANRIGHT = 0x03,
    /// @brief stereo outputs: the chorus, flanger and reverb are spread, the repeats stay centred
    STEREO_ENABLED = 0x04
} stereo_state_t;

/// @brief incremented every 20 ms by main
extern volatile uint32_t globalTick;
/// @brief current jack connections
extern volatile io_state_t ioState;
/// @brief selected stereo mode
extern volatile stereo_state_t stereoState;
/// @brief footswitch state
extern volatile bool effectEnabled;

/// @brief position of each linpot, 0 to 1. updated at 100 Hz
extern volatile float pots[LINPOT_COUNT];

/// @brief battery divider as a fraction of ADC full scale
extern volatile float battLevel;

/// @brief delay time set by the tap tempo button, ms. 0 = no delay set
extern volatile float tapDelayMs;

/// @brief reads the tap tempo button (Nucleo B1, PC13) and updates tapDelayMs. call often from the
/// main loop: presses are timed to the 1 ms HAL tick
void Tap_Poll(void);

/// @brief calibrates the ADC, starts the pot scan and waits for the first result.
/// call after the MX_ inits and before audio starts
void Init_State(void);

#endif
