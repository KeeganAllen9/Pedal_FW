#ifndef EFFECTS_H
#define EFFECTS_H

#include <stdint.h>

#define SAMPLE_SPEED 48000.0f
#define PI_F 3.14159265358979f

/// @brief sample frames per half-buffer
#define FRAMES 32
/// @brief I2S slots per frame, slot 0 = left
#define SLOTS 2
/// @brief 32-bit words per half-buffer
#define HALF_WORDS (FRAMES * SLOTS)

/// @brief 1 = skip the effects, copy the left input to both outputs
#define DSP_PASSTHROUGH 0

/// @brief feedback passes at which repeats reach full darkening
#define RECENCY_FULL 12.0f
/// @brief cutoff reduction at full darkening
#define RECENCY_MAXDARK 0.6f

/// @brief level where compression starts at threshold = 0, -40 dB
#define COMPRESSOR_THRESHOLD_MIN 0.01f
/// @brief level where compression starts at threshold = 1, 0 dB
#define COMPRESSOR_THRESHOLD_MAX 1.0f
/// @brief ratio at config = 0, no compression
#define COMPRESSOR_RATIO_MIN 1.0f
/// @brief ratio at config = 1
#define COMPRESSOR_RATIO_MAX 20.0f
/// @brief attack time at config = 0, seconds. gain updates per block, so about 1 ms at best
#define COMPRESSOR_ATTACK_MIN 0.0005f
/// @brief attack time at config = 1, seconds
#define COMPRESSOR_ATTACK_MAX 0.05f
/// @brief release time at config = 0, seconds
#define COMPRESSOR_RELEASE_MIN 0.03f
/// @brief release time at config = 1, seconds
#define COMPRESSOR_RELEASE_MAX 1.0f
/// @brief output gain at makeup = 1, 24 dB
#define COMPRESSOR_MAKEUP_MAX 16.0f

/// @brief high pass before the clipping
#define OVERDRIVE_HIGHPASS_HZ 200.0f
/// @brief centre of the mid boost before the clipping
#define OVERDRIVE_MID_HZ 800.0f
#define OVERDRIVE_MID_Q 0.7f
/// @brief gain at the centre of the mid boost, 12 dB
#define OVERDRIVE_MID_BOOST 4.0f
/// @brief gain into the clipping at drive = 0
#define OVERDRIVE_GAIN_MIN 1.0f
/// @brief gain into the clipping at drive = 1
#define OVERDRIVE_GAIN_MAX 30.0f
/// @brief low-pass cutoff after the clipping at tone = 0
#define OVERDRIVE_TONE_MIN_HZ 1000.0f
/// @brief low-pass cutoff at tone = 1, as a multiple of the minimum
#define OVERDRIVE_TONE_RATIO 8.0f
/// @brief low shelf after the clipping, restores the body lost to the high pass
#define OVERDRIVE_BASS_HZ 250.0f
/// @brief low shelf gain, 6 dB
#define OVERDRIVE_BASS_BOOST 1.2f
/// @brief output gain at level = 1
#define OVERDRIVE_LEVEL_MAX 0.5f

/// @brief chorus line samples per channel
#define CHORUS_LENGTH 4096u
/// @brief centre delay at config = 0, 5 ms
#define CHORUS_DELAY_MIN (0.005f * SAMPLE_SPEED)
/// @brief centre delay at config = 1, 60 ms
#define CHORUS_DELAY_MAX (0.060f * SAMPLE_SPEED)
/// @brief LFO swing at depth = 1, +/- 7 ms
#define CHORUS_DEPTH_MAX (0.007f * SAMPLE_SPEED)
/// @brief LFO rate at speed = 0, Hz
#define CHORUS_RATE_MIN 0.1f
/// @brief LFO rate at speed = 1, Hz
#define CHORUS_RATE_MAX 8.0f
/// @brief crossfeed at strength = 1, must stay below 1
#define CHORUS_CROSSFEED_MAX 0.9f

/// @brief delay line samples, 1.67 s. uses 5 bytes per sample in AXI SRAM (512 KB)
#define DELAY_LENGTH 80000u
/// @brief delay feedback at sustain = 1
#define DELAY_MAX_FEEDBACK 0.9f
/// @brief shortest delay, 20 ms
#define DELAY_MIN_SAMPLES 960.0f
/// @brief longest delay, leaves a margin for interpolation
#define DELAY_MAX_SAMPLES ((float)(DELAY_LENGTH - 8u))
/// @brief repeat low-pass cutoff at tone = 0
#define DELAY_TONE_MIN_HZ 800.0f
/// @brief repeat low-pass cutoff at tone = 1, as a multiple of the minimum
#define DELAY_TONE_RATIO 10.0f

/// @brief pan modes: change in position per repeat at pan speed = 1
#define PAN_STEP_MAX 0.5f

/// @brief split point of the output tilt
#define OUTPUT_TILT_HZ 800.0f
/// @brief high gain at output tone = 1 and low gain at 0, 6 dB. the other side gets the inverse
#define OUTPUT_TILT_MAX 2.0f

/// @brief feedback delay lines in the reverb, mixed into each other
#define REVERB_LINE_COUNT 4
/// @brief longest reverb line, 55 ms
#define REVERB_LINE_MAX 2617u
/// @brief series allpass filters that smear the reverb input
#define REVERB_DIFFUSER_COUNT 2
/// @brief longest diffuser, 13 ms
#define REVERB_DIFFUSER_MAX 613u
#define REVERB_DIFFUSER_GAIN 0.6f
/// @brief line feedback at decay = 0
#define REVERB_FEEDBACK_MIN 0.6f
/// @brief line feedback at decay = 1, must stay below 1
#define REVERB_FEEDBACK_MAX 0.97f
/// @brief low-pass cutoff in the feedback at tone = 0
#define REVERB_TONE_MIN_HZ 1500.0f
/// @brief low-pass cutoff at tone = 1, as a multiple of the minimum
#define REVERB_TONE_RATIO 8.0f
/// @brief level into the reverb lines
#define REVERB_INPUT_GAIN 0.25f

/// @brief clears the delay line. call before audio starts
void Init_Effects(void);

/// @brief processes one block of FRAMES samples. mono in (left slot), stereo out
void dsp_block(const int32_t *in, int32_t *out);

#endif
