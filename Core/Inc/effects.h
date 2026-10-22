#ifndef EFFECTS_H
#define EFFECTS_H

#include <stdint.h>
#include "main.h"   /* DWT / CoreDebug for the profiler macros */

#define SAMPLE_SPEED    48000.0f
#define FRAMES   32                 /* sample frames per half-buffer            */
#define SLOTS    2                  /* I2S carries two slots; slot 0 = left     */
#define HALF     (FRAMES * SLOTS)   /* 32-bit words per half-buffer             */

#define PI_F     3.14159265358979f

/* Each option can also be set from the compiler command line (-DNAME=value). */
#ifndef INPUT_INVERT
#define INPUT_INVERT     1   /* IN1L single-ended mode inverts the signal          */
#endif
#ifndef RECENCY_DARKEN
#define RECENCY_DARKEN   1   /* 1 = older repeats get darker than the tone setting */
#endif
#ifndef DSP_PASSTHROUGH
#define DSP_PASSTHROUGH  1   /* 1 = skip all DSP, copy raw input words to both outputs */
#endif
#ifndef DSP_TEST_TONE
#define DSP_TEST_TONE    1   /* 1 = ignore the input, play a 1 kHz -12 dBFS sine on both outputs.
                                takes priority over DSP_PASSTHROUGH */
#endif

/* Recency is counted in feedback passes, so real repeats only use a small part
 * of the uint8 range. Darkening reaches its maximum at RECENCY_FULL passes. */
#define RECENCY_FULL     12.0f
#define RECENCY_MAXDARK  0.6f      /* cutoff scale at full age: 1 - 0.6 = 0.4  */

/* Delay: float32 audio plus a uint8 recency byte per sample = 5 bytes/sample.
 * 80000 samples = 1.67 s at 48 kHz = 400 KB, which fits the 512 KB AXI SRAM
 * with room for the stack and the other buffers. Raise it if you move other
 * data out of AXI SRAM. */
#define DE_LEN 80000u
#define DE_MAX_SUSTAIN   0.9f                        /* feedback at sustain = 1    */
#define DE_MIN_SAMPLES   960.0f                      /* 20 ms                      */
#define DE_MAX_SAMPLES   ((float)(DE_LEN - 8u))      /* margin for interpolation   */
#define DE_TONE_MIN_HZ   800.0f                      /* repeat low-pass at tone 0  */
#define DE_TONE_RATIO    10.0f                       /* tone 1 = 10 x min = 8 kHz  */

#define CH_LEN           4096u // must be a power of 2 for memory bs
#define CH_MASK          (CH_LEN - 1u)
#define CH_DELAY_MIN     (0.005f * SAMPLE_SPEED)     /* 5 ms centre delay at length 0  */
#define CH_DELAY_MAX     (0.040f * SAMPLE_SPEED)     /* 40 ms centre delay at length 1 */
#define CH_DEPTH_MAX     (0.007f * SAMPLE_SPEED)     /* +/- 7 ms at depth = 1      */
#define CH_RATE_MIN      0.1f                        /* Hz at speed 0              */
#define CH_RATE_MAX      8.0f                        /* Hz at speed 1              */
#define CH_XF_MAX        0.5f                        /* loop gain is crossfeed squared */

#define PAN_STEP_MAX     0.5f                        /* pan modes: position change per repeat at pan speed 1 */

// used for effects configs
extern const float FLOAT_0_0;
extern const float FLOAT_0_25;
extern const float FLOAT_0_5;
extern const float FLOAT_0_75;
extern const float FLOAT_1_0;

/// @brief clears the delay lines and loads the DSP state from the configs. call after Init_State
void Init_Effects(void);

/// @brief processes one block: FRAMES samples. mono in (left slot), stereo out
void dsp_block(const int32_t *in, int32_t *out);

/* ------------------------------------------------------------------------ */
/* Cycle counter (block time = pedal_cycles_last, worst case = ..._max)      */
/* Budget per block = FRAMES x (CPU_Hz / 48000), e.g. 32 x 6250 = 200000 at  */
/* 300 MHz. Divide the measured cycles by FRAMES for the per-sample cost.    */
/* ------------------------------------------------------------------------ */
extern volatile uint32_t pedal_cycles_last;
extern volatile uint32_t pedal_cycles_max;

#define PROF_BEGIN()  uint32_t prof_t0 = DWT->CYCCNT
#define PROF_END()    do { uint32_t c_ = DWT->CYCCNT - prof_t0;            \
                           pedal_cycles_last = c_;                          \
                           if (c_ > pedal_cycles_max) pedal_cycles_max = c_; } while (0)

#endif
