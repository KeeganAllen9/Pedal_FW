#include "effects.h"
#include "ioState.h"
#include <string.h>
#include <math.h>

/// @brief inlined even at -Og, where plain inline is only a hint
#define ALWAYS_INLINE static inline __attribute__((always_inline))

// pots -------------------------------------------------------------

/// @brief pot 1, "Drive"
ALWAYS_INLINE float potDrive(void) { return pots[0]; }

/// @brief pot 2, "Reverb/Chorus": reverb below 0.5, chorus above
ALWAYS_INLINE float potReverbChorus(void) { return pots[1]; }

/// @brief pot 3, "Delay"
ALWAYS_INLINE float potDelay(void) { return pots[2]; }

/// @brief pot 4, "Mix". on PA7, which the Nucleo Ethernet chip pulls down until the pot is moved
ALWAYS_INLINE float potMix(void) { return 1.0f; } //return pots[3]; }

/// @brief pot 5, "Tone". not wired yet: return pots[4] once it is added in CubeMX and LINPOT_COUNT
ALWAYS_INLINE float potTone(void) { return 0.5f; }

/// @brief 0 up to start, rising linearly to 1 at end
ALWAYS_INLINE float rise(float x, float start, float end)
{
    return fmaxf(0.0f, fminf(1.0f, (x - start) / (end - start)));
}

/// @brief 0 up to start, rising to 1 at peak, then falling linearly to endLevel at x = 1
ALWAYS_INLINE float hump(float x, float start, float peak, float endLevel)
{
    if (x <= peak) return rise(x, start, peak);
    return 1.0f - (1.0f - endLevel) * (x - peak) / (1.0f - peak);
}

// effect parameters -------------------------------------------------------------
// each config returns 0 to 1, from the pots or a constant

/// @brief level where compression starts
ALWAYS_INLINE float configCompressorThreshold(void) { return 0.20f; }

/// @brief how hard levels above the threshold are reduced
ALWAYS_INLINE float configCompressorRatio(void) { return 0.33f; }

/// @brief how fast compression starts
ALWAYS_INLINE float configCompressorAttack(void) { return 0.50f; }

/// @brief how fast compression lets go
ALWAYS_INLINE float configCompressorRelease(void) { return 0.50f; }

/// @brief output gain after compression
ALWAYS_INLINE float configCompressorMakeup(void) { return 0.30f; }

/// @brief dry to compressed crossfade: drive adds compression above 0.65
ALWAYS_INLINE float configCompressorMix(void) { return rise(potDrive(), 0.65f, 1.0f); }

/// @brief gain into the clipping: light below drive 0.8, then rising to full distortion
ALWAYS_INLINE float configOverdriveDrive(void) { return 0.4f + 0.6f * rise(potDrive(), 0.8f, 1.0f); }

/// @brief brightness after the clipping, 0 = dark, 1 = bright
ALWAYS_INLINE float configOverdriveTone(void) { return potTone(); }

/// @brief overdrive output level
ALWAYS_INLINE float configOverdriveLevel(void) { return potDrive(); }

/// @brief dry to overdrive crossfade
ALWAYS_INLINE float configOverdriveMix(void) { return potDrive(); }

/// @brief chorus LFO depth: peaks at reverb/chorus 0.75, then eases off as the speed rises
ALWAYS_INLINE float configChorusModulationScale(void) { return 0.6f * hump(potReverbChorus(), 0.5f, 0.75f, 0.3f); }

/// @brief chorus LFO rate
ALWAYS_INLINE float configChorusModulationSpeed(void) { return rise(potReverbChorus(), 0.5f, 1.0f); }

/// @brief crossfeed between the chorus lines
ALWAYS_INLINE float configChorusFeedbackStrength(void) { return 0.20f; }

/// @brief centre delay of the chorus lines, also the time between feedback passes
ALWAYS_INLINE float configChorusDelay(void) { return 0.50f; }

/// @brief dry to chorus crossfade: peaks at reverb/chorus 0.85
ALWAYS_INLINE float configChorusMix(void) { return 0.5f * hump(potReverbChorus(), 0.5f, 0.85f, 0.7f); }

/// @brief level sent into the delay line
ALWAYS_INLINE float configDelayStrength(void) { return 0.50f; }

/// @brief time between repeats. the delay maps this linearly, so convert for a log taper
ALWAYS_INLINE float configDelayLength(void)
{
    float samples = DELAY_MIN_SAMPLES * powf(DELAY_MAX_SAMPLES / DELAY_MIN_SAMPLES, potDelay());
    return (samples - DELAY_MIN_SAMPLES) / (DELAY_MAX_SAMPLES - DELAY_MIN_SAMPLES);
}

/// @brief how much of each repeat feeds back: peaks at delay 0.7
ALWAYS_INLINE float configDelaySustain(void) { return 0.8f * hump(potDelay(), 0.0f, 0.7f, 0.6f); }

/// @brief brightness of the repeats, 0 = dark, 1 = bright
ALWAYS_INLINE float configDelayTone(void) { return 0.50f; }

/// @brief level of the repeats in the output: peaks at delay 0.3
ALWAYS_INLINE float configDelayMix(void) { return 0.6f * hump(potDelay(), 0.0f, 0.3f, 0.4f); }

/// @brief how long the reverb rings: rises as reverb/chorus goes below 0.5
ALWAYS_INLINE float configReverbDecay(void) { return rise(1.0f - potReverbChorus(), 0.5f, 1.0f); }

/// @brief brightness of the reverb tail, 0 = dark, 1 = bright
ALWAYS_INLINE float configReverbTone(void) { return 1.00f; }

/// @brief level of the reverb added to the output: rises as reverb/chorus goes below 0.5
ALWAYS_INLINE float configReverbMix(void) { return 0.8f * rise(1.0f - potReverbChorus(), 0.5f, 1.0f); }

/// @brief pan modes: how far each repeat steps towards the side
ALWAYS_INLINE float configPanSpeed(void) { return 0.50f; }

/// @brief dry input to processed crossfade for the whole chain
ALWAYS_INLINE float configMasterMix(void) { return potMix(); }

/// @brief output tilt, 0 = dark, 0.5 = flat, 1 = bright
ALWAYS_INLINE float configOutputTone(void) { return potTone(); }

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
/// @brief one-pole filter coefficient for a cutoff in Hz
#define ONEPOLE_COEFF(hz) (1.0f - expf(-2.0f * PI_F * (hz) / SAMPLE_SPEED))
/// @brief one-pole filter coefficient for a time constant in seconds
#define ENVELOPE_COEFF(seconds) (1.0f - expf(-1.0f / ((seconds) * SAMPLE_SPEED)))

/// @brief a control moving linearly from sample to sample within a block
typedef struct {
    float smoothed;  ///< block-rate value. kept apart from value: tiny steps round away at long delays
    float value;     ///< current per-sample value
    float step;      ///< change per sample
} ramp_t;

/// @brief chorus line audio
static float chorusLineLeft[CHORUS_LENGTH];
static float chorusLineRight[CHORUS_LENGTH];

/// @brief reverb line audio
static float reverbLines[REVERB_LINE_COUNT][REVERB_LINE_MAX];
/// @brief lengths of the reverb lines, with no common factors so their echoes rarely line up
static const uint32_t REVERB_LINE_LENGTHS[REVERB_LINE_COUNT] = { 1559u, 1871u, 2251u, REVERB_LINE_MAX };
/// @brief reverb diffuser audio
static float reverbDiffusers[REVERB_DIFFUSER_COUNT][REVERB_DIFFUSER_MAX];
static const uint32_t REVERB_DIFFUSER_LENGTHS[REVERB_DIFFUSER_COUNT] = { 241u, REVERB_DIFFUSER_MAX };

/// @brief DSP state carried between blocks
static struct {
    uint32_t chorusWriteIndex;
    uint32_t delayWriteIndex;
    float    lfoPhase;          ///< 0 to 1
    float    feedbackLowpass;   ///< repeat low-pass state
    float    dcInputPrevious;   ///< DC blocker state
    float    dcOutputPrevious;  ///< DC blocker state
    bool     started;           ///< false until the first block has run
    float    compressorEnvelope;  ///< tracked input level

    // overdrive filter states
    float    overdriveHighpass;
    float    overdriveMidBand;
    float    overdriveMidLow;
    float    overdriveToneFirst;
    float    overdriveToneSecond;
    float    overdriveBass;

    uint32_t reverbLineIndex[REVERB_LINE_COUNT];
    uint32_t reverbDiffuserIndex[REVERB_DIFFUSER_COUNT];
    float    reverbDamping[REVERB_LINE_COUNT];  ///< feedback low-pass states

    // smoothed once per block -----
    
    /// samples
    float    chorusCentre;      
    float    delayTone;         ///< 0 to 1
    float    chorusDepth;       ///< 0 to 1
    float    chorusRate;        ///< Hz
    float    panStep;           ///< position change per repeat
    float    overdriveTone;     ///< 0 to 1
    float    reverbTone;        ///< 0 to 1
    float    compressorThreshold;
    float    compressorRatio;
    float    outputTone;        ///< 0 to 1

    // ramped per sample -----

    /// samples
    ramp_t   delayTime;         
    ramp_t   delayFeedback;
    ramp_t   delaySend;
    ramp_t   delayMix;
    ramp_t   chorusMix;
    ramp_t   chorusCrossfeed;
    ramp_t   chorusDelayLeft;   ///< samples
    ramp_t   chorusDelayRight;  ///< samples
    ramp_t   overdriveGain;
    ramp_t   overdriveLevel;
    ramp_t   overdriveMix;
    ramp_t   reverbFeedback;
    ramp_t   reverbMix;
    ramp_t   compressorGain;
    ramp_t   compressorMakeup;
    ramp_t   compressorMix;
    ramp_t   masterMix;

    float    outputLowLeft;     ///< output tilt low-pass states
    float    outputLowRight;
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

/// @brief reads the delay line and its age with linear interpolation, delay samples
/// behind the write index
static inline float delay_read(float delay, float *ageOut)
{
    float position = (float)dsp.delayWriteIndex - delay;
    if (position < 0.0f)                   position += (float)DELAY_LENGTH;
    if (position >= (float)DELAY_LENGTH)   position -= (float)DELAY_LENGTH;
    uint32_t indexBelow = (uint32_t)position;
    uint32_t indexAbove = (indexBelow + 1u == DELAY_LENGTH) ? 0u : indexBelow + 1u;
    float fraction = position - (float)indexBelow;
    float ageBelow = (float)delayAge[indexBelow];
    float ageAbove = (float)delayAge[indexAbove];
    *ageOut = ageBelow + fraction * (ageAbove - ageBelow);
    return delayLine[indexBelow] + fraction * (delayLine[indexAbove] - delayLine[indexBelow]);
}

/// @brief reads a chorus line with 4-point cubic interpolation, delay samples behind the
/// write index. cleaner than linear while the delay is moving
static inline float chorus_read(const float *line, float delay)
{
    float position = (float)dsp.chorusWriteIndex - delay;
    if (position < 0.0f)                    position += (float)CHORUS_LENGTH;
    if (position >= (float)CHORUS_LENGTH)   position -= (float)CHORUS_LENGTH;
    uint32_t indexBelow  = (uint32_t)position;
    uint32_t indexAbove  = (indexBelow + 1u == CHORUS_LENGTH) ? 0u : indexBelow + 1u;
    uint32_t indexBefore = (indexBelow == 0u) ? CHORUS_LENGTH - 1u : indexBelow - 1u;
    uint32_t indexAfter  = (indexAbove + 1u == CHORUS_LENGTH) ? 0u : indexAbove + 1u;
    float fraction = position - (float)indexBelow;
    float before = line[indexBefore];
    float below  = line[indexBelow];
    float above  = line[indexAbove];
    float after  = line[indexAfter];
    float linear = 0.5f * (above - before);
    float square = before - 2.5f * below + 2.0f * above - 0.5f * after;
    float cubic  = 0.5f * (after - before) + 1.5f * (below - above);
    return ((cubic * fraction + square) * fraction + linear) * fraction + below;
}

/// @brief tanh curve from a rational approximation, far cheaper per sample than tanhf.
/// within about 3% of tanh and meets +/-1 smoothly at x = +/-3
static inline float soft_clip(float x)
{
    if (x >= 3.0f)  return 1.0f;
    if (x <= -3.0f) return -1.0f;
    float squared = x * x;
    return x * (27.0f + squared) / (27.0f + 9.0f * squared);
}

/// @brief one sample of overdrive: high pass and mid boost, clipping, then tone and bass EQ
static inline float overdrive_process(float input, float gain, float level, float toneCoeff)
{
    float highpassed = input - dsp.overdriveHighpass;
    dsp.overdriveHighpass += ONEPOLE_COEFF(OVERDRIVE_HIGHPASS_HZ) * highpassed;

    // state variable filter, band output at unity gain peaks at the mid frequency
    const float midTan  = tanf(PI_F * OVERDRIVE_MID_HZ / SAMPLE_SPEED);
    const float midDamp = 1.0f / OVERDRIVE_MID_Q;
    const float midA1   = 1.0f / (1.0f + midTan * (midTan + midDamp));
    const float midA2   = midTan * midA1;
    const float midA3   = midTan * midA2;
    float fromLow = highpassed - dsp.overdriveMidLow;
    float band    = midA1 * dsp.overdriveMidBand + midA2 * fromLow;
    float low     = dsp.overdriveMidLow + midA2 * dsp.overdriveMidBand + midA3 * fromLow;
    dsp.overdriveMidBand = 2.0f * band - dsp.overdriveMidBand;
    dsp.overdriveMidLow  = 2.0f * low - dsp.overdriveMidLow;
    float boosted = highpassed + (OVERDRIVE_MID_BOOST - 1.0f) * midDamp * band;

    float clipped = soft_clip(gain * boosted);

    dsp.overdriveToneFirst  += toneCoeff * (clipped - dsp.overdriveToneFirst);
    dsp.overdriveToneSecond += toneCoeff * (dsp.overdriveToneFirst - dsp.overdriveToneSecond);
    dsp.overdriveBass += ONEPOLE_COEFF(OVERDRIVE_BASS_HZ) * (dsp.overdriveToneSecond - dsp.overdriveBass);
    return level * (dsp.overdriveToneSecond + (OVERDRIVE_BASS_BOOST - 1.0f) * dsp.overdriveBass);
}

/// @brief tilt EQ: splits at OUTPUT_TILT_HZ and scales the lows and highs in opposite directions
static inline float output_tilt(float x, float *lowState, float lowGain, float highGain)
{
    *lowState += ONEPOLE_COEFF(OUTPUT_TILT_HZ) * (x - *lowState);
    return lowGain * *lowState + highGain * (x - *lowState);
}

/// @brief one sample of reverb: two allpass diffusers into four feedback lines mixed
/// into each other (feedback delay network). returns a separate tail for each side
static inline void reverb_process(float input, float feedback, float dampCoeff, float *left, float *right)
{
    float diffused = REVERB_INPUT_GAIN * input;
    for (int k = 0; k < REVERB_DIFFUSER_COUNT; k++) {
        uint32_t index = dsp.reverbDiffuserIndex[k];
        float delayed = reverbDiffusers[k][index];
        float written = diffused + REVERB_DIFFUSER_GAIN * delayed;
        diffused = delayed - REVERB_DIFFUSER_GAIN * written;
        reverbDiffusers[k][index] = written;
        dsp.reverbDiffuserIndex[k] = (index + 1u == REVERB_DIFFUSER_LENGTHS[k]) ? 0u : index + 1u;
    }

    float tap[REVERB_LINE_COUNT];
    for (int k = 0; k < REVERB_LINE_COUNT; k++) {
        tap[k] = reverbLines[k][dsp.reverbLineIndex[k]];
    }

    // Hadamard mix: loses no energy, so feedback alone sets the decay
    float sumFirst  = tap[0] + tap[1];
    float diffFirst = tap[0] - tap[1];
    float sumLast   = tap[2] + tap[3];
    float diffLast  = tap[2] - tap[3];
    float mixed[REVERB_LINE_COUNT] = {
        0.5f * (sumFirst + sumLast),
        0.5f * (diffFirst + diffLast),
        0.5f * (sumFirst - sumLast),
        0.5f * (diffFirst - diffLast),
    };

    for (int k = 0; k < REVERB_LINE_COUNT; k++) {
        uint32_t index = dsp.reverbLineIndex[k];
        dsp.reverbDamping[k] += dampCoeff * (mixed[k] - dsp.reverbDamping[k]);
        reverbLines[k][index] = ((k < 2) ? diffused : -diffused) + feedback * dsp.reverbDamping[k];
        dsp.reverbLineIndex[k] = (index + 1u == REVERB_LINE_LENGTHS[k]) ? 0u : index + 1u;
    }

    *left  = tap[0] + tap[2];
    *right = tap[1] + tap[3];
}

void dsp_block(const int32_t *in, int32_t *out)
{
    // a mono output connection forces mono
    stereo_state_t mode = (ioState == IO_STATE_ENABLED_MONO) ? STEREO_DISABLED : stereoState;

    // the first block jumps to the knob positions
    float smoothSlow = dsp.started ? SMOOTH_SLOW : 1.0f;
    float smoothFast = dsp.started ? SMOOTH_FAST : 1.0f;
    dsp.started = true;

    float delayTarget = DELAY_MIN_SAMPLES + (DELAY_MAX_SAMPLES - DELAY_MIN_SAMPLES) * configDelayLength();
    // ping-pong reads at twice the delay time
    if (mode == STEREO_PINGPONG) delayTarget = fminf(delayTarget, 0.5f * DELAY_MAX_SAMPLES);

    ramp_to(&dsp.delayTime,       delayTarget, smoothSlow);
    ramp_to(&dsp.delayFeedback,   DELAY_MAX_FEEDBACK * configDelaySustain(), smoothFast);
    ramp_to(&dsp.delaySend,       configDelayStrength(), smoothFast);
    ramp_to(&dsp.delayMix,        configDelayMix(), smoothFast);
    ramp_to(&dsp.chorusMix,       configChorusMix(), smoothFast);
    ramp_to(&dsp.chorusCrossfeed, CHORUS_CROSSFEED_MAX * configChorusFeedbackStrength(), smoothFast);
    ramp_to(&dsp.overdriveGain,   OVERDRIVE_GAIN_MIN * powf(OVERDRIVE_GAIN_MAX / OVERDRIVE_GAIN_MIN, configOverdriveDrive()), smoothFast);
    ramp_to(&dsp.overdriveLevel,  OVERDRIVE_LEVEL_MAX * configOverdriveLevel(), smoothFast);
    ramp_to(&dsp.overdriveMix,    configOverdriveMix(), smoothFast);
    ramp_to(&dsp.reverbFeedback,  REVERB_FEEDBACK_MIN + (REVERB_FEEDBACK_MAX - REVERB_FEEDBACK_MIN) * configReverbDecay(), smoothFast);
    ramp_to(&dsp.reverbMix,       configReverbMix(), smoothFast);
    ramp_to(&dsp.compressorMakeup, powf(COMPRESSOR_MAKEUP_MAX, configCompressorMakeup()), smoothFast);
    ramp_to(&dsp.compressorMix,    configCompressorMix(), smoothFast);
    ramp_to(&dsp.masterMix,        configMasterMix(), smoothFast);

    dsp.chorusCentre += smoothSlow * (CHORUS_DELAY_MIN + (CHORUS_DELAY_MAX - CHORUS_DELAY_MIN) * configChorusDelay() - dsp.chorusCentre);
    dsp.delayTone    += smoothFast * (configDelayTone() - dsp.delayTone);
    dsp.chorusDepth  += smoothFast * (configChorusModulationScale() - dsp.chorusDepth);
    dsp.chorusRate   += smoothFast * (CHORUS_RATE_MIN * powf(CHORUS_RATE_MAX / CHORUS_RATE_MIN, configChorusModulationSpeed()) - dsp.chorusRate);
    dsp.panStep      += smoothFast * (PAN_STEP_MAX * configPanSpeed() - dsp.panStep);
    dsp.overdriveTone += smoothFast * (configOverdriveTone() - dsp.overdriveTone);
    dsp.reverbTone    += smoothFast * (configReverbTone() - dsp.reverbTone);
    dsp.compressorThreshold += smoothFast * (COMPRESSOR_THRESHOLD_MIN * powf(COMPRESSOR_THRESHOLD_MAX / COMPRESSOR_THRESHOLD_MIN, configCompressorThreshold()) - dsp.compressorThreshold);
    dsp.compressorRatio     += smoothFast * (COMPRESSOR_RATIO_MIN * powf(COMPRESSOR_RATIO_MAX / COMPRESSOR_RATIO_MIN, configCompressorRatio()) - dsp.compressorRatio);
    dsp.outputTone          += smoothFast * (configOutputTone() - dsp.outputTone);

    float tiltHighGain = powf(OUTPUT_TILT_MAX, 2.0f * dsp.outputTone - 1.0f);
    float tiltLowGain  = 1.0f / tiltHighGain;

    // compressor gain: from the level tracked up to the end of the last block
    float overThreshold  = dsp.compressorEnvelope / dsp.compressorThreshold;
    float compressorGain = (overThreshold > 1.0f) ? powf(overThreshold, 1.0f / dsp.compressorRatio - 1.0f) : 1.0f;
    ramp_to(&dsp.compressorGain, compressorGain, 1.0f);
    float attackCoeff  = ENVELOPE_COEFF(COMPRESSOR_ATTACK_MIN * powf(COMPRESSOR_ATTACK_MAX / COMPRESSOR_ATTACK_MIN, configCompressorAttack()));
    float releaseCoeff = ENVELOPE_COEFF(COMPRESSOR_RELEASE_MIN * powf(COMPRESSOR_RELEASE_MAX / COMPRESSOR_RELEASE_MIN, configCompressorRelease()));

    // chorus LFO: updated per block, channels 90 degrees apart for stereo spread
    dsp.lfoPhase += dsp.chorusRate * ((float)FRAMES / SAMPLE_SPEED);
    if (dsp.lfoPhase >= 1.0f) dsp.lfoPhase -= 1.0f;
    float depthSamples = dsp.chorusDepth * CHORUS_DEPTH_MAX;
    float lfoAngle     = 2.0f * PI_F * dsp.lfoPhase;
    ramp_to(&dsp.chorusDelayLeft,  dsp.chorusCentre + depthSamples * sinf(lfoAngle), 1.0f);
    ramp_to(&dsp.chorusDelayRight, dsp.chorusCentre + depthSamples * sinf(lfoAngle + 0.5f * PI_F), 1.0f);

    float toneCutoffHz = DELAY_TONE_MIN_HZ * powf(DELAY_TONE_RATIO, dsp.delayTone);
    float toneCoeff    = ONEPOLE_COEFF(toneCutoffHz);
    float overdriveToneCoeff = ONEPOLE_COEFF(OVERDRIVE_TONE_MIN_HZ * powf(OVERDRIVE_TONE_RATIO, dsp.overdriveTone));
    float reverbDampCoeff    = ONEPOLE_COEFF(REVERB_TONE_MIN_HZ * powf(REVERB_TONE_RATIO, dsp.reverbTone));

    for (int i = 0; i < FRAMES; i++) {
        float delayTime        = ramp_next(&dsp.delayTime);
        float delayFeedback    = ramp_next(&dsp.delayFeedback);
        float delaySend        = ramp_next(&dsp.delaySend);
        float delayMix         = ramp_next(&dsp.delayMix);
        float chorusMix        = ramp_next(&dsp.chorusMix);
        float chorusCrossfeed  = ramp_next(&dsp.chorusCrossfeed);
        float chorusDelayLeft  = ramp_next(&dsp.chorusDelayLeft);
        float chorusDelayRight = ramp_next(&dsp.chorusDelayRight);
        float overdriveGain    = ramp_next(&dsp.overdriveGain);
        float overdriveLevel   = ramp_next(&dsp.overdriveLevel);
        float overdriveMix     = ramp_next(&dsp.overdriveMix);
        float reverbFeedback   = ramp_next(&dsp.reverbFeedback);
        float reverbMix        = ramp_next(&dsp.reverbMix);
        float compressorGainNow   = ramp_next(&dsp.compressorGain);
        float compressorMakeup    = ramp_next(&dsp.compressorMakeup);
        float compressorMix       = ramp_next(&dsp.compressorMix);
        float masterMix           = ramp_next(&dsp.masterMix);

        // IN1L single-ended inverts the signal. DC must not build up in the feedback
        float raw = -s24_to_float(in[i * SLOTS]);
        float input = raw - dsp.dcInputPrevious + DC_BLOCK_POLE * dsp.dcOutputPrevious;
        dsp.dcInputPrevious = raw;
        dsp.dcOutputPrevious = input;
        float dry = input;

        float inputLevel = fabsf(input);
        dsp.compressorEnvelope += ((inputLevel > dsp.compressorEnvelope) ? attackCoeff : releaseCoeff) * (inputLevel - dsp.compressorEnvelope);
        input += compressorMix * (compressorGainNow * compressorMakeup * input - input);

        input += overdriveMix * (overdrive_process(input, overdriveGain, overdriveLevel, overdriveToneCoeff) - input);

        // chorus: two lines, each feeding the other
        float chorusLeft  = chorus_read(chorusLineLeft, chorusDelayLeft);
        float chorusRight = chorus_read(chorusLineRight, chorusDelayRight);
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
        float tapShort    = delay_read(delayTime, &ageShort);
        float tapLong     = 0.0f;
        float feedbackTap = tapShort;
        float feedbackAge = ageShort;
        if (mode == STEREO_PINGPONG) {
            tapLong     = delay_read(2.0f * delayTime, &feedbackAge);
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

        float outLeft  = mixedLeft + delayMix * repeatLeft;
        float outRight = mixedRight + delayMix * repeatRight;

        float reverbLeft, reverbRight;
        reverb_process(0.5f * (outLeft + outRight), reverbFeedback, reverbDampCoeff, &reverbLeft, &reverbRight);
        if (mode == STEREO_DISABLED) {
            reverbLeft = reverbRight = 0.5f * (reverbLeft + reverbRight);
        }

        float finalLeft  = dry + masterMix * (outLeft + reverbMix * reverbLeft - dry);
        float finalRight = dry + masterMix * (outRight + reverbMix * reverbRight - dry);
        finalLeft  = output_tilt(finalLeft, &dsp.outputLowLeft, tiltLowGain, tiltHighGain);
        finalRight = output_tilt(finalRight, &dsp.outputLowRight, tiltLowGain, tiltHighGain);

        out[i * SLOTS + 0] = float_to_s24(finalLeft);
        out[i * SLOTS + 1] = float_to_s24(finalRight);
    }
}
#endif // DSP_PASSTHROUGH
