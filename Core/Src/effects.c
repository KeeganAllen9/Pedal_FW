#include "effects.h"
#include "ioState.h"
#include <string.h>
#include <math.h>

// effect parameters -------------------------------------------------------------

/// @brief points a config at a constant. every config is 0 to 1: a pot or FIXED()
#define FIXED(x) (&(const float){ x })

/// @brief level sent into the delay line
const volatile float* configDelayStrength = FIXED(0.50f);

/// @brief time between repeats
const volatile float* configDelayLength = &pots[0];

/// @brief how much of each repeat feeds back
const volatile float* configDelaySustain = FIXED(0.50f);

/// @brief brightness of the repeats, 0 = dark, 1 = bright
const volatile float* configDelayTone = FIXED(0.50f);

/// @brief level of the repeats in the output
const volatile float* configDelayMix = &pots[1];

/// @brief chorus LFO depth
const volatile float* configChorusModulationScale = FIXED(0.20f);

/// @brief chorus LFO rate
const volatile float* configChorusModulationSpeed = FIXED(0.50f);

/// @brief crossfeed between the chorus lines
const volatile float* configChorusFeedbackStrength = FIXED(0.20f);

/// @brief centre delay of the chorus lines, also the time between feedback passes
const volatile float* configChorusDelay = FIXED(0.50f);

/// @brief dry to chorus crossfade, 0.5 = classic chorus
const volatile float* configChorusMix = &pots[2];

/// @brief pan modes: how far each repeat steps towards the side
const volatile float* configPanSpeed = FIXED(0.50f);

// effects module -------------------------------------------------------------

/// @brief delay line audio
__attribute__((section(".delay_ram"), aligned(32))) static float delayLine[DELAY_LENGTH];
/// @brief feedback passes each delay sample has been through
__attribute__((section(".delay_ram"), aligned(32))) static uint8_t delayAge[DELAY_LENGTH];

void Init_Effects(void)
{
    // .delay_ram is NOLOAD, so start-up code does not clear it
    memset(delayLine, 0, sizeof delayLine);
    memset(delayAge, 0, sizeof delayAge);
}

#if DSP_PASSTHROUGH
void dsp_block(const int32_t *in, int32_t *out)
{
    for (int i = 0; i < FRAMES; i++) {
        out[i * SLOTS + 0] = in[i * SLOTS];
        out[i * SLOTS + 1] = in[i * SLOTS];
    }
}
#else

/// @brief block-rate smoothing for levels
#define SMOOTH_FAST 0.15f
/// @brief block-rate smoothing for delay times, about 65 ms glide
#define SMOOTH_SLOW 0.01f
/// @brief input DC blocker pole, about 10 Hz at 48 kHz
#define DC_BLOCK_POLE 0.9987f

/// @brief a control moving linearly from sample to sample within a block
typedef struct {
    float smoothed;  ///< block-rate value. kept apart from value: tiny steps round away at long delays
    float value;     ///< current per-sample value
    float step;      ///< change per sample
} ramp_t;

/// @brief chorus line audio
static float chorusLineLeft[CHORUS_LENGTH];
static float chorusLineRight[CHORUS_LENGTH];

/// @brief DSP state carried between blocks
static struct {
    uint32_t chorusWriteIndex;
    uint32_t delayWriteIndex;
    float    lfoPhase;          ///< 0 to 1
    float    feedbackLowpass;   ///< repeat low-pass state
    float    dcInputPrevious;   ///< DC blocker state
    float    dcOutputPrevious;  ///< DC blocker state
    bool     started;           ///< false until the first block has run

    // smoothed once per block
    float    chorusCentre;      ///< samples
    float    delayTone;         ///< 0 to 1
    float    chorusDepth;       ///< 0 to 1
    float    chorusRate;        ///< Hz
    float    panStep;           ///< position change per repeat

    // ramped per sample
    ramp_t   delayTime;         ///< samples
    ramp_t   delayFeedback;
    ramp_t   delaySend;
    ramp_t   delayMix;
    ramp_t   chorusMix;
    ramp_t   chorusCrossfeed;
    ramp_t   chorusDelayLeft;   ///< samples
    ramp_t   chorusDelayRight;  ///< samples
} dsp;

/// @brief smooths the ramp towards target by fraction k and sets its step for this block
static inline void ramp_to(ramp_t *ramp, float target, float k)
{
    ramp->smoothed += k * (target - ramp->smoothed);
    ramp->step = (ramp->smoothed - ramp->value) * (1.0f / (float)FRAMES);
}

/// @brief advances the ramp one sample and returns its value
static inline float ramp_next(ramp_t *ramp)
{
    ramp->value += ramp->step;
    return ramp->value;
}

/// @brief limits x to the range lo to hi
static inline float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

/// @brief converts a codec word to float, -1 to 1
/// VERIFY: assumes the sample is in the low 24 bits of the word
static inline float s24_to_float(int32_t word)
{
    // shift through unsigned: left-shifting a negative value is undefined
    return (float)(((int32_t)((uint32_t)word << 8)) >> 8) * (1.0f / 8388608.0f);
}

/// @brief converts a float to a codec word, clipping at full scale
static inline int32_t float_to_s24(float x)
{
    if (x > 0.999999f)  x = 0.999999f;
    if (x < -1.0f)      x = -1.0f;
    return (int32_t)(x * 8388607.0f);
}

/// @brief reads a line with linear interpolation, delay samples behind writeIndex.
/// if age is not null, also returns the interpolated age in ageOut
static inline float line_read(const float *line, uint32_t length, uint32_t writeIndex, float delay,
                              const uint8_t *age, float *ageOut)
{
    float position = (float)writeIndex - delay;
    if (position < 0.0f)            position += (float)length;
    if (position >= (float)length)  position -= (float)length;
    uint32_t indexBelow = (uint32_t)position;
    uint32_t indexAbove = (indexBelow + 1u == length) ? 0u : indexBelow + 1u;
    float fraction = position - (float)indexBelow;
    if (age) {
        float ageBelow = (float)age[indexBelow];
        float ageAbove = (float)age[indexAbove];
        *ageOut = ageBelow + fraction * (ageAbove - ageBelow);
    }
    return line[indexBelow] + fraction * (line[indexAbove] - line[indexBelow]);
}

void dsp_block(const int32_t *in, int32_t *out)
{
    // a mono output connection forces mono
    stereo_state_t mode = (ioState == IO_STATE_ENABLED_MONO) ? STEREO_DISABLED : stereoState;

    // the first block jumps to the knob positions
    float smoothSlow = dsp.started ? SMOOTH_SLOW : 1.0f;
    float smoothFast = dsp.started ? SMOOTH_FAST : 1.0f;
    dsp.started = true;

    float delayTarget = DELAY_MIN_SAMPLES + (DELAY_MAX_SAMPLES - DELAY_MIN_SAMPLES) * *configDelayLength;
    // ping-pong reads at twice the delay time
    if (mode == STEREO_PINGPONG) delayTarget = fminf(delayTarget, 0.5f * DELAY_MAX_SAMPLES);

    ramp_to(&dsp.delayTime,       delayTarget, smoothSlow);
    ramp_to(&dsp.delayFeedback,   DELAY_MAX_FEEDBACK * *configDelaySustain, smoothFast);
    ramp_to(&dsp.delaySend,       *configDelayStrength, smoothFast);
    ramp_to(&dsp.delayMix,        *configDelayMix, smoothFast);
    ramp_to(&dsp.chorusMix,       *configChorusMix, smoothFast);
    ramp_to(&dsp.chorusCrossfeed, CHORUS_CROSSFEED_MAX * *configChorusFeedbackStrength, smoothFast);

    dsp.chorusCentre += smoothSlow * (CHORUS_DELAY_MIN + (CHORUS_DELAY_MAX - CHORUS_DELAY_MIN) * *configChorusDelay - dsp.chorusCentre);
    dsp.delayTone    += smoothFast * (*configDelayTone - dsp.delayTone);
    dsp.chorusDepth  += smoothFast * (*configChorusModulationScale - dsp.chorusDepth);
    dsp.chorusRate   += smoothFast * (CHORUS_RATE_MIN * powf(CHORUS_RATE_MAX / CHORUS_RATE_MIN, *configChorusModulationSpeed) - dsp.chorusRate);
    dsp.panStep      += smoothFast * (PAN_STEP_MAX * *configPanSpeed - dsp.panStep);

    // chorus LFO: updated per block, channels 90 degrees apart for stereo spread
    dsp.lfoPhase += dsp.chorusRate * ((float)FRAMES / SAMPLE_SPEED);
    if (dsp.lfoPhase >= 1.0f) dsp.lfoPhase -= 1.0f;
    float depthSamples = dsp.chorusDepth * CHORUS_DEPTH_MAX;
    float lfoAngle     = 2.0f * PI_F * dsp.lfoPhase;
    ramp_to(&dsp.chorusDelayLeft,  dsp.chorusCentre + depthSamples * sinf(lfoAngle), 1.0f);
    ramp_to(&dsp.chorusDelayRight, dsp.chorusCentre + depthSamples * sinf(lfoAngle + 0.5f * PI_F), 1.0f);

    float toneCutoffHz = DELAY_TONE_MIN_HZ * powf(DELAY_TONE_RATIO, dsp.delayTone);
    float toneCoeff    = 1.0f - expf(-2.0f * PI_F * toneCutoffHz / SAMPLE_SPEED);

    for (int i = 0; i < FRAMES; i++) {
        float delayTime        = ramp_next(&dsp.delayTime);
        float delayFeedback    = ramp_next(&dsp.delayFeedback);
        float delaySend        = ramp_next(&dsp.delaySend);
        float delayMix         = ramp_next(&dsp.delayMix);
        float chorusMix        = ramp_next(&dsp.chorusMix);
        float chorusCrossfeed  = ramp_next(&dsp.chorusCrossfeed);
        float chorusDelayLeft  = ramp_next(&dsp.chorusDelayLeft);
        float chorusDelayRight = ramp_next(&dsp.chorusDelayRight);

        // IN1L single-ended inverts the signal. DC must not build up in the feedback
        float raw = -s24_to_float(in[i * SLOTS]);
        float input = raw - dsp.dcInputPrevious + DC_BLOCK_POLE * dsp.dcOutputPrevious;
        dsp.dcInputPrevious = raw;
        dsp.dcOutputPrevious = input;

        // chorus: two lines, each feeding the other
        float chorusLeft  = line_read(chorusLineLeft, CHORUS_LENGTH, dsp.chorusWriteIndex, chorusDelayLeft, NULL, NULL);
        float chorusRight = line_read(chorusLineRight, CHORUS_LENGTH, dsp.chorusWriteIndex, chorusDelayRight, NULL, NULL);
        chorusLineLeft[dsp.chorusWriteIndex]  = input + chorusCrossfeed * chorusRight;
        chorusLineRight[dsp.chorusWriteIndex] = input + chorusCrossfeed * chorusLeft;
        dsp.chorusWriteIndex = (dsp.chorusWriteIndex + 1u == CHORUS_LENGTH) ? 0u : dsp.chorusWriteIndex + 1u;

        if (mode == STEREO_DISABLED) {
            chorusLeft = chorusRight = 0.5f * (chorusLeft + chorusRight);
        }
        float mixedLeft  = input + chorusMix * (chorusLeft - input);
        float mixedRight = input + chorusMix * (chorusRight - input);

        // delay: ping-pong feeds back from the long tap so repeats land L, R, L, R
        float ageShort;
        float tapShort    = line_read(delayLine, DELAY_LENGTH, dsp.delayWriteIndex, delayTime, delayAge, &ageShort);
        float tapLong     = 0.0f;
        float feedbackTap = tapShort;
        float feedbackAge = ageShort;
        if (mode == STEREO_PINGPONG) {
            tapLong     = line_read(delayLine, DELAY_LENGTH, dsp.delayWriteIndex, 2.0f * delayTime, delayAge, &feedbackAge);
            feedbackTap = tapLong;
        }

        // older repeats get darker than the tone setting
        float lowpassCoeff = toneCoeff * (1.0f - RECENCY_MAXDARK * clampf(feedbackAge * (1.0f / RECENCY_FULL), 0.0f, 1.0f));
        dsp.feedbackLowpass += lowpassCoeff * (feedbackTap - dsp.feedbackLowpass);
        float feedbackSample = delayFeedback * dsp.feedbackLowpass;
        float delayInput     = delaySend * 0.5f * (mixedLeft + mixedRight);

        // age of the new sample: magnitude-weighted mean of dry (0) and repeat (its age + 1)
        float magnitudeSum = fabsf(delayInput) + fabsf(feedbackSample);
        float writeAge = (magnitudeSum > 1e-9f) ? fabsf(feedbackSample) * (feedbackAge + 1.0f) / magnitudeSum : 0.0f;
        writeAge += 0.5f;
        delayLine[dsp.delayWriteIndex] = delayInput + feedbackSample;
        delayAge[dsp.delayWriteIndex]  = (uint8_t)(writeAge > 255.0f ? 255.0f : writeAge);
        dsp.delayWriteIndex = (dsp.delayWriteIndex + 1u == DELAY_LENGTH) ? 0u : dsp.delayWriteIndex + 1u;

        // pan modes: near side stays at unity, far side fades as the repeat ages
        float farGain     = 1.0f - clampf(ageShort * dsp.panStep, 0.0f, 1.0f);
        float repeatLeft  = (mode == STEREO_PANRIGHT) ? farGain * tapShort : tapShort;
        float repeatRight = (mode == STEREO_PINGPONG) ? tapLong
                          : (mode == STEREO_PANLEFT)  ? farGain * tapShort : tapShort;

        out[i * SLOTS + 0] = float_to_s24(mixedLeft + delayMix * repeatLeft);
        out[i * SLOTS + 1] = float_to_s24(mixedRight + delayMix * repeatRight);
    }
}
#endif // DSP_PASSTHROUGH
