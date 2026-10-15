#include "ioState.h"

volatile uint32_t globalTick = 0;
volatile float pots[LINPOT_COUNT] = {};

volatile io_state_t ioState = IO_STATE_DISABLED;
volatile stereo_state_t stereoState = STEREO_PINGPONG;
volatile bool effectEnabled = false;

void Init_State(void) {
    globalTick = 0;
    for (int i = 0; i < LINPOT_COUNT; i++) {
        pots[i] = 0.0;
    }
}
