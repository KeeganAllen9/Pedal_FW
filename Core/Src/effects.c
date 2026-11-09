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

/// @brief pot 4, "Mix". on PA7, which the Nucleo Ethernet chip pulls down until the pot is moved
ALWAYS_INLINE float potMix(void) { return 1.0f; } //return pots[3]; }

/// @brief pot 5, "Tone". not wired yet: return pots[4] once it is added in CubeMX and LINPOT_COUNT
ALWAYS_INLINE float potTone(void) { return pots[2]; }

/// @brief 0 up to start, rising linearly to 1 at end
ALWAYS_INLINE float rise(float x, float start, float end)
{
    return fmaxf(0.0f, fminf(1.0f, (x - start) / (end - start)));
}

/// @brief 0 up to start, rising to 1 at peak, then falling linearly to endLevel at x = 1
/// @brief straight lines between evenly spaced points, the first at x = start and the last at end
ALWAYS_INLINE float curve(float x, float start, float end, const float *points, int count)
{
    float position = rise(x, start, end) * (float)(count - 1);
    int index = (int)position;
    if (index >= count - 1) return points[count - 1];
    return points[index] + (position - (float)index) * (points[index + 1] - points[index]);
}

ALWAYS_INLINE float hump(float x, float start, float peak, float endLevel)
{
    if (x <= peak) return rise(x, start, peak);
    return 1.0f - (1.0f - endLevel) * (x - peak) / (1.0f - peak);
}

// effect parameters -------------------------------------------------------------
// each config returns 0 to 1, from the pots or a constant

/// @brief level where compression starts: raised a little with the fuzz, so the body of
/// the note is not squashed far below the pick attack
ALWAYS_INLINE float configDriveCompressorThreshold(void) { return 0.50f - 0.45f * rise(potDrive(), 0.50f, 0.75f); }

/// @brief how hard levels above the threshold are reduced: harder as the fuzz gain rises,
/// close to limiting (about 17:1) at the top
ALWAYS_INLINE float configDriveCompressorRatio(void) { return 0.20f + 0.5f * rise(potDrive(), 0.45f, 1.0f) + 0.25f * rise(potDrive(), 0.75f, 1.0f); }

/// @brief how fast compression starts
ALWAYS_INLINE float configDriveCompressorAttack(void) { return 0.0f; }

/// @brief how fast compression lets go: slower with the fuzz, so tails are held up longer
ALWAYS_INLINE float configDriveCompressorRelease(void) { return 0.50f + 0.3f * rise(potDrive(), 0.45f, 1.0f); }

/// @brief output gain after compression: lifts decaying notes back into the fuzz
ALWAYS_INLINE float configDriveCompressorMakeup(void) { return 0.10f + 0.3f * rise(potDrive(), 0.45f, 1.0f) + 0.15f * rise(potDrive(), 0.75f, 1.0f); }

/// @brief dry to compressed crossfade: comes in over the fuzz, slower than the fuzz
/// crossfade so pick attacks don't jump out while the fuzz gain is still low
ALWAYS_INLINE float configDriveCompressorMix(void) { return rise(potDrive(), 0.45f, 0.8f); }

/// @brief gain into the clipping: rises with drive up to 0.45
ALWAYS_INLINE float configOverdriveDrive(void) { return 0.1f + 0.5f * rise(potDrive(), 0.0f, 0.45f); }

/// @brief brightness after the clipping, 0 = dark, 1 = bright
ALWAYS_INLINE float configOverdriveTone(void) { return potTone() + 0.25f * rise(potDrive(), 0.5f, 1.0f); }

/// @brief overdrive output level: points every 0.05 of drive up to 0.45, measured to match clean
ALWAYS_INLINE float configOverdriveLevel(void)
{
    static const float LEVELS[] = { 1.079f, 1.079f, 1.006f, 0.837f, 0.718f, 0.622f, 0.544f, 0.481f, 0.430f, 0.390f };
    return curve(potDrive(), 0.0f, 0.45f, LEVELS, 10);
}

/// @brief dry to overdrive crossfade: fades in over the bottom of the drive knob
ALWAYS_INLINE float configOverdriveMix(void) { return rise(potDrive(), 0.0f, 0.15f); }

/// @brief gain into the fuzz: scales up from drive 0.45 to 1
ALWAYS_INLINE float configFuzzGain(void) { return rise(potDrive(), 0.45f, 1.0f); }

/// @brief brightness of the fuzz, 0 = dark, 1 = bright
ALWAYS_INLINE float configFuzzTone(void) { return potTone() + 0.35f * rise(potDrive(), 0.5f, 1.0f); }

/// @brief fuzz output level: points every 0.05 of drive from 0.45, measured to match clean
ALWAYS_INLINE float configFuzzLevel(void)
{
    static const float LEVELS[] = { 0.683f, 0.683f, 0.536f, 0.461f, 0.404f, 0.364f, 0.335f, 0.319f, 0.306f, 0.300f, 0.296f, 0.294f };
    return curve(potDrive(), 0.45f, 1.0f, LEVELS, 12);
}

/// @brief overdrive to fuzz crossfade: takes over from drive 0.45
ALWAYS_INLINE float configFuzzMix(void) { return rise(potDrive(), 0.45f, 0.65f); }

/// @brief chorus LFO depth: subtle from 0.5, deepening from 0.7
ALWAYS_INLINE float configChorusModulationScale(void) { return 0.2f * rise(potReverbChorus(), 0.5f, 0.6f) + 0.1f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief chorus LFO rate: medium (about 1.2 Hz), slowing to about 0.5 Hz towards 1
ALWAYS_INLINE float configChorusModulationSpeed(void) { return 0.67f - 0.2f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief crossfeed between the chorus lines: builds from 0.7 to smear the picking at 1. capped at 0.72:
/// higher, sustained notes ring on the feedback resonances and some jump out
ALWAYS_INLINE float configChorusFeedbackStrength(void) { return 0.2f + 0.6f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief centre delay of the chorus lines, also the time between feedback passes: lengthens from 0.7
ALWAYS_INLINE float configChorusDelay(void) { return 0.3f + 0.7f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief dry to chorus crossfade: subtle from 0.5, nearly all wet at 1
ALWAYS_INLINE float configChorusMix(void) { return 0.3f * rise(potReverbChorus(), 0.5f, 0.6f) + 0.65f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief level sent into the delay line
ALWAYS_INLINE float configDelayStrength(void) { return 0.50f; }

/// @brief time between repeats: about 380 ms, stretching to 515 ms at the top of reverb/chorus
ALWAYS_INLINE float configDelayLength(void) { return 0.22f + 0.08f * rise(potReverbChorus(), 0.68f, 1.0f); }

/// @brief how much of each repeat feeds back: builds from reverb/chorus 0.75
ALWAYS_INLINE float configDelaySustain(void) { return 0.30f + 0.35f * rise(potReverbChorus(), 0.68f, 1.0f); }

/// @brief brightness of the repeats, 0 = dark, 1 = bright
ALWAYS_INLINE float configDelayTone(void) { return 0.50f; }

/// @brief level of the repeats in the output: comes in from reverb/chorus 0.75
ALWAYS_INLINE float configDelayMix(void) { return 0.5f * rise(potReverbChorus(), 0.68f, 1.0f); }

/// @brief tape-style wobble of the delay time, from the chorus LFO
ALWAYS_INLINE float configDelayWow(void) { return rise(potReverbChorus(), 0.68f, 1.0f); }

/// @brief reverb amount from reverb/chorus 0.5 down to 0, on a gentle curve (power 1.5) so the
/// lighter half of the reverb gets more of the knob travel
ALWAYS_INLINE float reverbAmount(void)
{
    float amount = rise(1.0f - potReverbChorus(), 0.5f, 1.0f);
    return amount * sqrtf(amount);
}

/// @brief a little reverb on the chorus side: fades in just above 0.5, then stays put
ALWAYS_INLINE float chorusSideReverb(void) { return rise(potReverbChorus(), 0.55f, 0.6f); }

/// @brief how long the reverb rings: rises as reverb/chorus goes below 0.5, short on the chorus side
ALWAYS_INLINE float configReverbDecay(void) { return reverbAmount() + 0.2f * chorusSideReverb(); }

/// @brief brightness of the reverb tail, 0 = dark, 1 = bright: follows the tone pot over 0.6 to 1
ALWAYS_INLINE float configReverbTone(void) { return 0.60f + 0.40f * potTone(); }

/// @brief level of the reverb added to the output: rises as reverb/chorus goes below 0.5, low on the chorus side
ALWAYS_INLINE float configReverbMix(void) { return 0.8f * reverbAmount() + 0.12f * chorusSideReverb(); }

/// @brief reverb line lengths, 0 = normal, 1 = REVERB_SIZE_MAX_PERCENT of normal: grows from reverb/chorus 0.15 to 0
ALWAYS_INLINE float configReverbSize(void) { return rise(1.0f - potReverbChorus(), 0.85f, 1.0f); }

/// @brief pan modes: how far each repeat steps towards the side
ALWAYS_INLINE float configPanSpeed(void) { return 0.50f; }

/// @brief dry input to processed crossfade for the whole chain
ALWAYS_INLINE float configMasterMix(void) { return potMix(); }

/// @brief output tilt, 0 = dark, 0.5 = flat, 1 = bright
ALWAYS_INLINE float configOutputTone(void) { return potTone(); }

/// @brief output volume before the limiter, 0 = -12 dB, 0.5 = unity, 1 = +12 dB
ALWAYS_INLINE float configOutputGain(void) { return 0.50f - 0.70f * rise(potDrive(), 0.45f, 1.0f); }

/// @brief high compressor, a mid/high boost and compressor: in over tone 0.25 to 0.35, full to 0.45, out by 0.55
ALWAYS_INLINE float configHighCompressorAmount(void) { return rise(potTone(), 0.15f, 0.30f) - rise(potTone(), 0.45f, 0.55f); }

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

/// @brief half-band filter taps per side for 2x oversampling, at odd offsets 1, 3 .. 15 from
/// a centre tap of 0.5. Kaiser windowed: flat to 18 kHz, 58 dB down above 30 kHz
#define HALFBAND_TAPS 8
static const float HALFBAND[HALFBAND_TAPS] = {
    0.315323958f, -0.096955280f, 0.049322913f, -0.027237599f,
    0.014716544f, -0.007315020f, 0.003111206f, -0.000966722f,
};
/// @brief delay through upsampling, clipping and downsampling, in samples. the dry paths
/// crossfaded against the clippers are delayed to match, so the blend does not comb filter
#define OVERSAMPLE_LATENCY 15u

/// @brief 2x upsampler state: input history, newest first
typedef struct { float history[2 * HALFBAND_TAPS]; } upsampler_t;

/// @brief 2x downsampler state: histories of the two oversampled phases, newest first
typedef struct {
    float odd[2 * HALFBAND_TAPS];
    float even[HALFBAND_TAPS];
} downsampler_t;

/// @brief chorus line audio
static float chorusLineLeft[CHORUS_LENGTH];
static float chorusLineRight[CHORUS_LENGTH];

/// @brief lengths of the reverb lines at size 1, with no common factors so their echoes rarely line up
#define REVERB_LENGTH_0 1559u
#define REVERB_LENGTH_1 1871u
#define REVERB_LENGTH_2 2251u
#define REVERB_LENGTH_3 REVERB_LINE_MAX
static const float REVERB_LINE_LENGTHS[REVERB_LINE_COUNT] = { REVERB_LENGTH_0, REVERB_LENGTH_1, REVERB_LENGTH_2, REVERB_LENGTH_3 };
/// @brief samples kept for a line, enough for it at the largest size plus the interpolation
#define REVERB_ROOM(length) ((length) * REVERB_SIZE_MAX_PERCENT / 100u + 2u)
static const uint32_t REVERB_LINE_ROOMS[REVERB_LINE_COUNT] = {
    REVERB_ROOM(REVERB_LENGTH_0), REVERB_ROOM(REVERB_LENGTH_1), REVERB_ROOM(REVERB_LENGTH_2), REVERB_ROOM(REVERB_LENGTH_3) };
/// @brief where each line starts in reverbLines
static const uint32_t REVERB_LINE_STARTS[REVERB_LINE_COUNT] = {
    0u,
    REVERB_ROOM(REVERB_LENGTH_0),
    REVERB_ROOM(REVERB_LENGTH_0) + REVERB_ROOM(REVERB_LENGTH_1),
    REVERB_ROOM(REVERB_LENGTH_0) + REVERB_ROOM(REVERB_LENGTH_1) + REVERB_ROOM(REVERB_LENGTH_2) };
/// @brief reverb line audio, all four lines back to back
static float reverbLines[REVERB_ROOM(REVERB_LENGTH_0) + REVERB_ROOM(REVERB_LENGTH_1) + REVERB_ROOM(REVERB_LENGTH_2) + REVERB_ROOM(REVERB_LENGTH_3)];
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
    float    driveCompressorEnvelope;  ///< tracked input level

    // overdrive filter states
    float    overdriveHighpass;
    float    overdriveMidBand;
    float    overdriveMidLow;
    float    overdriveToneFirst;
    float    overdriveToneSecond;
    float    overdriveBass;
    upsampler_t   overdriveUp;
    downsampler_t overdriveDown;
    float    overdriveClipPrevious;   ///< ADAA state

    // fuzz filter states
    float    fuzzHighpass;
    float    fuzzDcLow;         ///< DC blocker state after the asymmetric clip
    float    fuzzToneFirst;
    float    fuzzToneSecond;
    float    fuzzLowFirst;
    float    fuzzLowSecond;
    upsampler_t   fuzzUp;
    downsampler_t fuzzDown;
    float    fuzzClipPrevious;  ///< ADAA state

    // dry paths delayed to line up with the oversampled clippers
    float    alignedDry[OVERSAMPLE_LATENCY + 1u];
    float    alignedCompressed[OVERSAMPLE_LATENCY + 1u];
    uint32_t alignedIndex;

    uint32_t reverbLineIndex[REVERB_LINE_COUNT];
    uint32_t reverbDiffuserIndex[REVERB_DIFFUSER_COUNT];
    float    reverbDamping[REVERB_LINE_COUNT];  ///< feedback low-pass states
    float    reverbAllpass[REVERB_LINE_COUNT];  ///< read interpolation states

    // smoothed once per block -----
    
    /// samples
    float    chorusCentre;
    float    chorusDampLeft;    ///< chorus feedback low-pass states
    float    chorusDampRight;
    float    chorusWetLeft;     ///< chorus output low-pass states
    float    chorusWetRight;
    float    delayTone;         ///< 0 to 1
    float    chorusDepth;       ///< 0 to 1
    float    chorusRate;        ///< Hz
    float    panStep;           ///< position change per repeat
    float    overdriveTone;     ///< 0 to 1
    float    fuzzTone;    ///< 0 to 1
    float    reverbTone;        ///< 0 to 1
    float    driveCompressorThreshold;
    float    driveCompressorRatio;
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
    ramp_t   fuzzGain;
    ramp_t   fuzzLevel;
    ramp_t   fuzzMix;
    ramp_t   reverbFeedback;
    ramp_t   reverbMix;
    ramp_t   reverbSize;        ///< line length multiple, 1 to REVERB_SIZE_MAX_PERCENT / 100
    float    reverbSizeHeld;    ///< size config after the deadband
    ramp_t   driveCompressorGain;
    ramp_t   driveCompressorMakeup;
    ramp_t   driveCompressorMix;
    ramp_t   masterMix;
    ramp_t   outputGain;

    float    outputLowLeft;     ///< output tilt low-pass states
    float    outputLowRight;

    // high compressor: mid/high boost and compressor
    float    highCompressorAmount;    ///< 0 to 1
    float    highCompressorLowLeft;   ///< band split low-pass states
    float    highCompressorLowRight;
    float    highCompressorEnvelope;  ///< tracked mid/high level
    ramp_t   highCompressorGain;      ///< gain on the mid/high band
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

/// @brief antiderivative of soft_clip
static inline float soft_clip_integral(float x)
{
    float magnitude = fabsf(x);
    if (magnitude >= 3.0f) return magnitude - 3.0f + 0.5f + (4.0f / 3.0f) * logf(12.0f);
    return x * x * (1.0f / 18.0f) + (4.0f / 3.0f) * logf(x * x + 3.0f);
}

/// @brief soft_clip with first-order antiderivative anti-aliasing (ADAA): the average of the
/// curve between this input and the last, which cancels much of the aliasing
static inline float soft_clip_adaa(float *previous, float x)
{
    float last = *previous;
    *previous = x;
    if (fabsf(x) < 3.0f && fabsf(last) < 3.0f) {
        // the antiderivative difference rearranged so it has no division by the step
        float sum   = x + last;
        float base  = last * last + 3.0f;
        float ratio = (x - last) * sum / base;
        float logOverRatio = (fabsf(ratio) > 1e-4f) ? log1pf(ratio) / ratio : 1.0f - 0.5f * ratio;
        return sum * ((1.0f / 18.0f) + (4.0f / 3.0f) * logOverRatio / base);
    }
    if (x >= 3.0f && last >= 3.0f)   return 1.0f;
    if (x <= -3.0f && last <= -3.0f) return -1.0f;
    float step = x - last;
    if (fabsf(step) < 1e-3f) return soft_clip(0.5f * (x + last));
    return (soft_clip_integral(x) - soft_clip_integral(last)) / step;
}

/// @brief turns one sample into two at twice the rate, first then second
static inline void upsample_2x(upsampler_t *up, float x, float *first, float *second)
{
    memmove(&up->history[1], &up->history[0], (2 * HALFBAND_TAPS - 1) * sizeof(float));
    up->history[0] = x;
    float sum = 0.0f;
    for (int m = 0; m < HALFBAND_TAPS; m++) {
        sum += HALFBAND[m] * (up->history[HALFBAND_TAPS - 1 - m] + up->history[HALFBAND_TAPS + m]);
    }
    // zero-stuffing halves the level, so both phases get a gain of 2
    *first  = 2.0f * sum;
    *second = up->history[HALFBAND_TAPS - 1];
}

/// @brief filters two samples at twice the rate back down to one
static inline float downsample_2x(downsampler_t *down, float first, float second)
{
    memmove(&down->odd[1], &down->odd[0], (2 * HALFBAND_TAPS - 1) * sizeof(float));
    memmove(&down->even[1], &down->even[0], (HALFBAND_TAPS - 1) * sizeof(float));
    down->odd[0]  = second;
    down->even[0] = first;
    float sum = 0.5f * down->even[HALFBAND_TAPS - 1];
    for (int m = 0; m < HALFBAND_TAPS; m++) {
        sum += HALFBAND[m] * (down->odd[HALFBAND_TAPS - 1 - m] + down->odd[HALFBAND_TAPS + m]);
    }
    return sum;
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

    // clipping at 2x with ADAA, to keep aliasing down
    float up[2];
    upsample_2x(&dsp.overdriveUp, gain * boosted, &up[0], &up[1]);
    up[0] = soft_clip_adaa(&dsp.overdriveClipPrevious, up[0]);
    up[1] = soft_clip_adaa(&dsp.overdriveClipPrevious, up[1]);
    float clipped = downsample_2x(&dsp.overdriveDown, up[0], up[1]);

    dsp.overdriveToneFirst  += toneCoeff * (clipped - dsp.overdriveToneFirst);
    dsp.overdriveToneSecond += toneCoeff * (dsp.overdriveToneFirst - dsp.overdriveToneSecond);
    dsp.overdriveBass += ONEPOLE_COEFF(OVERDRIVE_BASS_HZ) * (dsp.overdriveToneSecond - dsp.overdriveBass);
    return level * (dsp.overdriveToneSecond + (OVERDRIVE_BASS_BOOST - 1.0f) * dsp.overdriveBass);
}

/// @brief one sample of fuzz: a single biased clipping stage, so the two halves of the wave
/// clip differently, then a gentle tone low-pass
static inline float fuzz_process(float input, float gain, float level, float toneCoeff)
{
    // only the deep lows are trimmed, so the fuzz stays full
    float highpassed = input - dsp.fuzzHighpass;
    dsp.fuzzHighpass += ONEPOLE_COEFF(FUZZ_HIGHPASS_HZ) * highpassed;

    // clipping at 2x with ADAA. the bias makes one half of the wave clip before the other,
    // which gives the even harmonics of a fuzz
    float up[2];
    upsample_2x(&dsp.fuzzUp, gain * highpassed, &up[0], &up[1]);
    up[0] = soft_clip_adaa(&dsp.fuzzClipPrevious, up[0] + FUZZ_BIAS);
    up[1] = soft_clip_adaa(&dsp.fuzzClipPrevious, up[1] + FUZZ_BIAS);
    float clipped = downsample_2x(&dsp.fuzzDown, up[0], up[1]);

    // the bias leaves an offset that moves with the playing level
    float centred = clipped - dsp.fuzzDcLow;
    dsp.fuzzDcLow += ONEPOLE_COEFF(FUZZ_DC_HZ) * centred;

    dsp.fuzzToneFirst  += toneCoeff * (centred - dsp.fuzzToneFirst);
    dsp.fuzzToneSecond += toneCoeff * (dsp.fuzzToneFirst - dsp.fuzzToneSecond);
    // fixed low pass that takes the fizz off the top
    dsp.fuzzLowFirst  += ONEPOLE_COEFF(FUZZ_LOWPASS_HZ) * (dsp.fuzzToneSecond - dsp.fuzzLowFirst);
    dsp.fuzzLowSecond += ONEPOLE_COEFF(FUZZ_LOWPASS_HZ) * (dsp.fuzzLowFirst - dsp.fuzzLowSecond);
    return level * dsp.fuzzLowSecond;
}

/// @brief untouched below OUTPUT_LIMIT_KNEE, then curves smoothly towards full scale
/// instead of hard clipping
static inline float output_limit(float x)
{
    float magnitude = fabsf(x);
    if (magnitude <= OUTPUT_LIMIT_KNEE) return x;
    float limited = OUTPUT_LIMIT_KNEE + (1.0f - OUTPUT_LIMIT_KNEE) * soft_clip((magnitude - OUTPUT_LIMIT_KNEE) / (1.0f - OUTPUT_LIMIT_KNEE));
    return (x < 0.0f) ? -limited : limited;
}

/// @brief tilt EQ: splits at OUTPUT_TILT_HZ and scales the lows and highs in opposite directions
static inline float output_tilt(float x, float *lowState, float lowGain, float highGain)
{
    *lowState += ONEPOLE_COEFF(OUTPUT_TILT_HZ) * (x - *lowState);
    return lowGain * *lowState + highGain * (x - *lowState);
}

/// @brief one sample of reverb: two allpass diffusers into four feedback lines mixed
/// into each other (feedback delay network). returns a separate tail for each side
static inline void reverb_process(float input, float feedback, float dampCoeff, float size, float *left, float *right)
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
    // each line is read its length times size back from the write. between samples it uses allpass
    // interpolation: linear interpolation would dull the tail on every pass and shorten it. the
    // fraction is kept in 0.1 to 1.1, where the allpass is well behaved; at size 1 it is exactly 1
    for (int k = 0; k < REVERB_LINE_COUNT; k++) {
        const float *line = &reverbLines[REVERB_LINE_STARTS[k]];
        float delay = REVERB_LINE_LENGTHS[k] * size;
        uint32_t whole = (uint32_t)(delay - 0.1f);
        float fraction = delay - (float)whole;
        float allpassCoeff = (1.0f - fraction) / (1.0f + fraction);
        uint32_t room = REVERB_LINE_ROOMS[k];
        uint32_t newer = dsp.reverbLineIndex[k] + room - whole;
        if (newer >= room) newer -= room;
        uint32_t older = (newer == 0u) ? room - 1u : newer - 1u;
        tap[k] = allpassCoeff * (line[newer] - dsp.reverbAllpass[k]) + line[older];
        dsp.reverbAllpass[k] = tap[k];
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
        reverbLines[REVERB_LINE_STARTS[k] + index] = ((k < 2) ? diffused : -diffused) + feedback * dsp.reverbDamping[k];
        dsp.reverbLineIndex[k] = (index + 1u == REVERB_LINE_ROOMS[k]) ? 0u : index + 1u;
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
    // wow: the delay time wobbles with the chorus LFO, like a worn tape machine
    delayTarget += DELAY_WOW_MAX * configDelayWow() * sinf(2.0f * PI_F * dsp.lfoPhase);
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
    ramp_to(&dsp.fuzzGain,  FUZZ_GAIN_MIN * powf(FUZZ_GAIN_MAX / FUZZ_GAIN_MIN, configFuzzGain()), smoothFast);
    ramp_to(&dsp.fuzzLevel, FUZZ_LEVEL_MAX * configFuzzLevel(), smoothFast);
    ramp_to(&dsp.fuzzMix,   configFuzzMix(), smoothFast);
    ramp_to(&dsp.reverbFeedback,  REVERB_FEEDBACK_MIN + (REVERB_FEEDBACK_MAX - REVERB_FEEDBACK_MIN) * configReverbDecay(), smoothFast);
    ramp_to(&dsp.reverbMix,       configReverbMix(), smoothFast);
    // a changing line length bends the pitch of the tail, and every pass bends it again. so the size
    // ignores pot jitter (deadband, except at the ends) and glides slowly. the first block jumps to the knob
    float sizeConfig = configReverbSize();
    if (smoothSlow == 1.0f || fabsf(sizeConfig - dsp.reverbSizeHeld) > REVERB_SIZE_DEADBAND || sizeConfig == 0.0f || sizeConfig == 1.0f) {
        dsp.reverbSizeHeld = sizeConfig;
    }
    float sizeTarget = 1.0f + ((float)REVERB_SIZE_MAX_PERCENT / 100.0f - 1.0f) * dsp.reverbSizeHeld;
    if (smoothSlow < 1.0f) {
        float sizeStep = REVERB_SIZE_GLIDE * (float)FRAMES;
        ramp_to(&dsp.reverbSize, dsp.reverbSize.smoothed + clampf(sizeTarget - dsp.reverbSize.smoothed, -sizeStep, sizeStep), 1.0f);
    } else {
        dsp.reverbSize.smoothed = dsp.reverbSize.value = sizeTarget;
        dsp.reverbSize.step = 0.0f;
    }
    ramp_to(&dsp.driveCompressorMakeup, powf(DRIVE_COMPRESSOR_MAKEUP_MAX, configDriveCompressorMakeup()), smoothFast);
    ramp_to(&dsp.driveCompressorMix,    configDriveCompressorMix(), smoothFast);
    ramp_to(&dsp.masterMix,        configMasterMix(), smoothFast);
    ramp_to(&dsp.outputGain,       powf(OUTPUT_GAIN_MAX, 2.0f * configOutputGain() - 1.0f), smoothFast);

    // the centre delay moves at a capped rate: a gliding delay bends the pitch, so this keeps
    // knob moves and pot noise from being heard as pitch changes
    float centreTarget = CHORUS_DELAY_MIN + (CHORUS_DELAY_MAX - CHORUS_DELAY_MIN) * configChorusDelay();
    float centreStep   = CHORUS_CENTRE_GLIDE * (float)FRAMES;
    // smoothSlow is 1 only on the first block, which jumps straight to the knob
    dsp.chorusCentre = (smoothSlow < 1.0f) ? dsp.chorusCentre + clampf(centreTarget - dsp.chorusCentre, -centreStep, centreStep) : centreTarget;
    dsp.delayTone    += smoothFast * (configDelayTone() - dsp.delayTone);
    // slow, like the centre delay: a quickly changing depth bends the pitch
    dsp.chorusDepth  += smoothSlow * (configChorusModulationScale() - dsp.chorusDepth);
    dsp.chorusRate   += smoothFast * (CHORUS_RATE_MIN * powf(CHORUS_RATE_MAX / CHORUS_RATE_MIN, configChorusModulationSpeed()) - dsp.chorusRate);
    dsp.panStep      += smoothFast * (PAN_STEP_MAX * configPanSpeed() - dsp.panStep);
    dsp.overdriveTone += smoothFast * (configOverdriveTone() - dsp.overdriveTone);
    dsp.fuzzTone += smoothFast * (configFuzzTone() - dsp.fuzzTone);
    dsp.reverbTone    += smoothFast * (configReverbTone() - dsp.reverbTone);
    dsp.driveCompressorThreshold += smoothFast * (DRIVE_COMPRESSOR_THRESHOLD_MIN * powf(DRIVE_COMPRESSOR_THRESHOLD_MAX / DRIVE_COMPRESSOR_THRESHOLD_MIN, configDriveCompressorThreshold()) - dsp.driveCompressorThreshold);
    dsp.driveCompressorRatio     += smoothFast * (DRIVE_COMPRESSOR_RATIO_MIN * powf(DRIVE_COMPRESSOR_RATIO_MAX / DRIVE_COMPRESSOR_RATIO_MIN, configDriveCompressorRatio()) - dsp.driveCompressorRatio);
    dsp.outputTone          += smoothFast * (configOutputTone() - dsp.outputTone);

    float tiltHighGain = powf(OUTPUT_TILT_MAX, 2.0f * dsp.outputTone - 1.0f);
    float tiltLowGain  = 1.0f / tiltHighGain;

    // mid/high band gain: the boost, less the compression, faded in by the amount
    dsp.highCompressorAmount += smoothFast * (configHighCompressorAmount() - dsp.highCompressorAmount);
    float highCompressorOver = dsp.highCompressorEnvelope / HIGH_COMPRESSOR_THRESHOLD;
    float highCompressorReduction = (highCompressorOver > 1.0f) ? powf(highCompressorOver, 1.0f / HIGH_COMPRESSOR_RATIO - 1.0f) : 1.0f;
    ramp_to(&dsp.highCompressorGain, 1.0f + dsp.highCompressorAmount * (HIGH_COMPRESSOR_BOOST * highCompressorReduction - 1.0f), 1.0f);

    // drive compressor gain: from the level tracked up to the end of the last block
    float driveCompressorOver  = dsp.driveCompressorEnvelope / dsp.driveCompressorThreshold;
    float driveCompressorGain = (driveCompressorOver > 1.0f) ? powf(driveCompressorOver, 1.0f / dsp.driveCompressorRatio - 1.0f) : 1.0f;
    ramp_to(&dsp.driveCompressorGain, driveCompressorGain, 1.0f);
    float driveCompressorAttackCoeff  = ENVELOPE_COEFF(DRIVE_COMPRESSOR_ATTACK_MIN * powf(DRIVE_COMPRESSOR_ATTACK_MAX / DRIVE_COMPRESSOR_ATTACK_MIN, configDriveCompressorAttack()));
    float driveCompressorReleaseCoeff = ENVELOPE_COEFF(DRIVE_COMPRESSOR_RELEASE_MIN * powf(DRIVE_COMPRESSOR_RELEASE_MAX / DRIVE_COMPRESSOR_RELEASE_MIN, configDriveCompressorRelease()));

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
    float fuzzToneCoeff = ONEPOLE_COEFF(FUZZ_TONE_MIN_HZ * powf(FUZZ_TONE_RATIO, dsp.fuzzTone));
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
        float fuzzGain   = ramp_next(&dsp.fuzzGain);
        float fuzzLevel  = ramp_next(&dsp.fuzzLevel);
        float fuzzMix    = ramp_next(&dsp.fuzzMix);
        float reverbFeedback   = ramp_next(&dsp.reverbFeedback);
        float reverbMix        = ramp_next(&dsp.reverbMix);
        float reverbSize       = ramp_next(&dsp.reverbSize);
        float driveCompressorGainNow   = ramp_next(&dsp.driveCompressorGain);
        float driveCompressorMakeup    = ramp_next(&dsp.driveCompressorMakeup);
        float driveCompressorMix       = ramp_next(&dsp.driveCompressorMix);
        float masterMix           = ramp_next(&dsp.masterMix);
        float outputGain          = ramp_next(&dsp.outputGain);

        // IN1L single-ended inverts the signal. DC must not build up in the feedback
        float raw = -s24_to_float(in[i * SLOTS]);
        float input = raw - dsp.dcInputPrevious + DC_BLOCK_POLE * dsp.dcOutputPrevious;
        dsp.dcInputPrevious = raw;
        dsp.dcOutputPrevious = input;
        float dry = input;

        float inputLevel = fabsf(input);
        dsp.driveCompressorEnvelope += ((inputLevel > dsp.driveCompressorEnvelope) ? driveCompressorAttackCoeff : driveCompressorReleaseCoeff) * (inputLevel - dsp.driveCompressorEnvelope);
        input += driveCompressorMix * (driveCompressorGainNow * driveCompressorMakeup * input - input);

        float compressed = input;

        // delay the dry paths by the clippers' oversampling latency
        uint32_t alignedRead = (dsp.alignedIndex + 1u == OVERSAMPLE_LATENCY + 1u) ? 0u : dsp.alignedIndex + 1u;
        dsp.alignedDry[dsp.alignedIndex]        = dry;
        dsp.alignedCompressed[dsp.alignedIndex] = compressed;
        dry   = dsp.alignedDry[alignedRead];
        input = dsp.alignedCompressed[alignedRead];
        dsp.alignedIndex = alignedRead;

        input += overdriveMix * (overdrive_process(compressed, overdriveGain, overdriveLevel, overdriveToneCoeff) - input);
        // fuzz takes the compressed signal, not the overdrive output
        input += fuzzMix * (fuzz_process(compressed, fuzzGain, fuzzLevel, fuzzToneCoeff) - input);

        // chorus: two lines, each feeding the other
        float chorusLeft  = chorus_read(chorusLineLeft, chorusDelayLeft);
        float chorusRight = chorus_read(chorusLineRight, chorusDelayRight);
        // feedback comes from the unmodulated centre, so each pass is not pitch shifted again,
        // and is low-passed, so highs die away instead of ringing
        dsp.chorusDampLeft  += ONEPOLE_COEFF(CHORUS_DAMPING_HZ) * (chorus_read(chorusLineLeft, dsp.chorusCentre) - dsp.chorusDampLeft);
        dsp.chorusDampRight += ONEPOLE_COEFF(CHORUS_DAMPING_HZ) * (chorus_read(chorusLineRight, dsp.chorusCentre) - dsp.chorusDampRight);
        // input scaled so the average level stays the same as the crossfeed rises
        float chorusInput = sqrtf(1.0f - chorusCrossfeed * chorusCrossfeed) * input;
        chorusLineLeft[dsp.chorusWriteIndex]  = chorusInput + chorusCrossfeed * dsp.chorusDampRight;
        chorusLineRight[dsp.chorusWriteIndex] = chorusInput + chorusCrossfeed * dsp.chorusDampLeft;
        dsp.chorusWriteIndex = (dsp.chorusWriteIndex + 1u == CHORUS_LENGTH) ? 0u : dsp.chorusWriteIndex + 1u;

        if (mode == STEREO_DISABLED) {
            chorusLeft = chorusRight = 0.5f * (chorusLeft + chorusRight);
        }
        // soften the top of the wet signal, like an analog chorus
        dsp.chorusWetLeft  += ONEPOLE_COEFF(CHORUS_WET_HZ) * (chorusLeft - dsp.chorusWetLeft);
        dsp.chorusWetRight += ONEPOLE_COEFF(CHORUS_WET_HZ) * (chorusRight - dsp.chorusWetRight);
        chorusLeft  = dsp.chorusWetLeft;
        chorusRight = dsp.chorusWetRight;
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
        reverb_process(0.5f * (outLeft + outRight), reverbFeedback, reverbDampCoeff, reverbSize, &reverbLeft, &reverbRight);
        if (mode == STEREO_DISABLED) {
            reverbLeft = reverbRight = 0.5f * (reverbLeft + reverbRight);
        }

        float finalLeft  = dry + masterMix * (outLeft + reverbMix * reverbLeft - dry);
        float finalRight = dry + masterMix * (outRight + reverbMix * reverbRight - dry);
        // mid/high band: split off with a low pass, tracked, then boosted and compressed
        float highCompressorGain = ramp_next(&dsp.highCompressorGain);
        dsp.highCompressorLowLeft  += ONEPOLE_COEFF(HIGH_COMPRESSOR_SPLIT_HZ) * (finalLeft - dsp.highCompressorLowLeft);
        dsp.highCompressorLowRight += ONEPOLE_COEFF(HIGH_COMPRESSOR_SPLIT_HZ) * (finalRight - dsp.highCompressorLowRight);
        float highLeft  = finalLeft - dsp.highCompressorLowLeft;
        float highRight = finalRight - dsp.highCompressorLowRight;
        float highLevel = fmaxf(fabsf(highLeft), fabsf(highRight));
        dsp.highCompressorEnvelope += ((highLevel > dsp.highCompressorEnvelope) ? ENVELOPE_COEFF(HIGH_COMPRESSOR_ATTACK) : ENVELOPE_COEFF(HIGH_COMPRESSOR_RELEASE)) * (highLevel - dsp.highCompressorEnvelope);
        finalLeft  = dsp.highCompressorLowLeft + highCompressorGain * highLeft;
        finalRight = dsp.highCompressorLowRight + highCompressorGain * highRight;

        finalLeft  = output_tilt(finalLeft, &dsp.outputLowLeft, tiltLowGain, tiltHighGain);
        finalRight = output_tilt(finalRight, &dsp.outputLowRight, tiltLowGain, tiltHighGain);

        out[i * SLOTS + 0] = float_to_s24(output_limit(outputGain * finalLeft));
        out[i * SLOTS + 1] = float_to_s24(output_limit(outputGain * finalRight));
    }
}
#endif // DSP_PASSTHROUGH
