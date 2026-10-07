#ifndef STATE_H
#define STATE_H

#include <stdint.h>
#include <stdbool.h>

#define LINPOT_COUNT 7

enum io_state_t {
    IO_STATE_DISABLED = 0x00,
    IO_STATE_ENABLED_NO_OUTPUT = 0x01,
    IO_STATE_ENABLED_MONO = 0x02,
    IO_STATE_ENABLED_STEREO = 0x03
} io_state_t;

/// @brief incremented every 10ms by main
extern volatile uint32_t globalTick;
extern enum io_state_t ioState;
extern bool effectEnabled;

/// @brief state of each linpot, from 0 to 1
extern volatile float linpots[LINPOT_COUNT];

/// @brief inits everything in the state module. required before effects are init'ed
/// @param  
static void Init_State(void);

#endif