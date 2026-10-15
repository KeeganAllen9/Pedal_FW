#ifndef STATE_H
#define STATE_H

#include <stdint.h>
#include <stdbool.h>

#define LINPOT_COUNT 6

typedef enum io_state_t {
    IO_STATE_DISABLED = 0x00,
    IO_STATE_ENABLED_NO_OUTPUT = 0x01,
    IO_STATE_ENABLED_MONO = 0x02,
    IO_STATE_ENABLED_STEREO = 0x03
} io_state_t;

/// @brief how the delay repeats are placed across the stereo outputs
typedef enum stereo_state_t {
    /// @brief both outputs carry the same mono signal
    STEREO_DISABLED = 0x00,
    /// @brief repeats alternate left, right, left, ...
    STEREO_PINGPONG = 0x01,
    /// @brief first repeat is centred, each later repeat steps further left (step size = pan speed)
    STEREO_PANLEFT = 0x02,
    /// @brief first repeat is centred, each later repeat steps further right (step size = pan speed)
    STEREO_PANRIGHT = 0x03
} stereo_state_t;

/// @brief incremented every 10ms by main
extern volatile uint32_t globalTick;
extern volatile io_state_t ioState;
extern volatile stereo_state_t stereoState;
extern volatile bool effectEnabled;

/// @brief state of each linpot, from 0 to 1
extern volatile float pots[LINPOT_COUNT];

/// @brief inits everything in the state module. required before effects are init'ed
/// @param
void Init_State(void);

#endif
