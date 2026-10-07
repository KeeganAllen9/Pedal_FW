#include "ioState.h"

volatile float linpots[LINPOT_COUNT] = {};

enum io_state_t ioState = IO_STATE_DISABLED;
bool effectEnabled = false;

static void Init_State(void) {
    for (int i = 0; i < LINPOT_COUNT; i++) {
        linpots[i] = 0.0;
    }
}