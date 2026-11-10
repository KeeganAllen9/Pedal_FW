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
ALWAYS_INLINE float hump(float x, float start, float peak, float endLevel)
{
    if (x <= peak) return rise(x, start, peak);
    return 1.0f - (1.0f - endLevel) * (x - peak) / (1.0f - peak);
}

// effect parameters -------------------------------------------------------------
// each config returns 0 to 1, from the pots or a constant

/// @brief gain into the clipping: rises with drive up to 0.45
ALWAYS_INLINE float configOverdriveDrive(void) { return 0.1f + 0.5f * rise(potDrive(), 0.0f, 0.45f); }

/// @brief brightness after the clipping, 0 = dark, 1 = bright
ALWAYS_INLINE float configOverdriveTone(void) { return potTone() + 0.25f * rise(potDrive(), 0.5f, 1.0f); }

/// @brief overdrive output level: falls as the gain rises over drive 0 to 0.45, so it stays near clean
ALWAYS_INLINE float configOverdriveLevel(void) { return 0.084f + 1.196f * expf(-1.4f * rise(potDrive(), 0.0f, 0.45f)); }

/// @brief dry to overdrive crossfade: fades in over the bottom of the drive knob
ALWAYS_INLINE float configOverdriveMix(void) { return rise(potDrive(), 0.0f, 0.15f); }

/// @brief gain into the fuzz: scales up from drive 0.45 to 1
ALWAYS_INLINE float configFuzzGain(void) { return rise(potDrive(), 0.45f, 1.0f); }

/// @brief brightness of the fuzz, 0 = dark, 1 = bright
ALWAYS_INLINE float configFuzzTone(void) { return potTone() + 0.35f * rise(potDrive(), 0.5f, 1.0f); }

/// @brief fuzz output level: falls quickly as the fuzz gain rises from drive 0.45, settling as it saturates
ALWAYS_INLINE float configFuzzLevel(void) { return 1.018f + 3.602f * expf(-7.10f * rise(potDrive(), 0.45f, 1.0f)); }

/// @brief overdrive to fuzz crossfade: takes over from drive 0.45
ALWAYS_INLINE float configFuzzMix(void) { return rise(potDrive(), 0.45f, 0.65f); }

/// @brief sustainer into the fuzz, 0 = off: comes in at high fuzz
ALWAYS_INLINE float configFuzzSustain(void) { return rise(potDrive(), 0.7f, 1.0f); }

/// @brief chorus LFO depth: subtle from 0.5, deepening from 0.7
ALWAYS_INLINE float configChorusModulationScale(void) { return 0.1f * rise(potReverbChorus(), 0.5f, 0.7f) + 0.05f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief chorus LFO rate: about 1.2 Hz, slowing to about 0.8 Hz towards 1. with the depth this
/// keeps the pitch swing near 9 cents throughout
ALWAYS_INLINE float configChorusModulationSpeed(void) { return 0.567f - 0.1f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief crossfeed between the chorus lines: builds from 0.7 to smear the picking at 1. capped at 0.72:
/// higher, sustained notes ring on the feedback resonances and some jump out
ALWAYS_INLINE float configChorusFeedbackStrength(void) { return 0.2f + 0.6f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief centre delay of the chorus lines, also the time between feedback passes: lengthens from 0.7
ALWAYS_INLINE float configChorusDelay(void) { return 0.1f + 0.7f * rise(potReverbChorus(), 0.7f, 1.0f); }

/// @brief dry to chorus crossfade: subtle from 0.5, nearly all wet at 1
ALWAYS_INLINE float configChorusMix(void) { return 0.3f * rise(potReverbChorus(), 0.5f, 0.6f) + 0.60f * rise(potReverbChorus(), 0.7f, 1.0f); }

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
ALWAYS_INLINE float configOutputGain(void) { return 0.50f - 0.65f * rise(potDrive(), 0.45f, 1.0f); }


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
/// @brief one-pole filter coefficient for a cutoff in Hz, at the 2x oversampled rate
/// @brief one-pole coefficient from a time constant in ms
#define TIME_COEFF(ms) (1.0f - expf(-1000.0f / ((ms) * SAMPLE_SPEED)))
#define ONEPOLE_COEFF_2X(hz) (1.0f - expf(-2.0f * PI_F * (hz) / (2.0f * SAMPLE_SPEED)))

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
    float    fuzzClipPrevious;  ///< first stage ADAA state
    float    fuzzSecondPrevious;  ///< second stage ADAA state
    float    fuzzCoupling;      ///< high-pass state between the stages
    float    fuzzInterstage;    ///< low-pass state between the stages
    float    fuzzShelfLow;      ///< low shelf state after the clipping
    float    fuzzHighpassCoeff; ///< set per block from the fuzz gain
    float    fuzzCouplingCoeff; ///< set per block from the fuzz gain
    float    fuzzShelfCut;      ///< set per block from the fuzz gain

    // fuzz sustainer
    float    sustainFast;       ///< level detector
    float    sustainSlow;       ///< slow level, for spotting new picks
    float    sustainHeld;       ///< level of the last pick, falling slowly
    float    sustainGain;       ///< smoothed gain into the fuzz
    float    sustainMax;        ///< most gain, set per block from the config
    bool     sustainOnset;      ///< inside a new pick's attack
    bool     sustainReleased;   ///< the note has died, no sustain until the next pick
    bool     sustainTrailing;   ///< the note is trailing off, until the next pick
    float    sustainTrail;      ///< level into the fuzz while trailing off
    float    sustainNoise;      ///< input noise floor estimate
    float    sustainBandFirst;  ///< low-pass states picking out the note band
    float    sustainBandSecond;

    // dry path delayed to line up with the oversampled clippers
    float    alignedDry[OVERSAMPLE_LATENCY + 1u];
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
    float    chorusWetLeft;     ///< chorus output low-pass states, two poles
    float    chorusWetRight;
    float    chorusWetSecondLeft;
    float    chorusWetSecondRight;
    float    chorusWetLowLeft;  ///< chorus output high-pass states
    float    chorusWetLowRight;
    float    delayTone;         ///< 0 to 1
    float    chorusDepth;       ///< 0 to 1
    float    chorusRate;        ///< Hz
    float    panStep;           ///< position change per repeat
    float    overdriveTone;     ///< 0 to 1
    float    fuzzTone;    ///< 0 to 1
    float    fuzzAmount;        ///< smoothed fuzz gain config, 0 to 1
    float    reverbTone;        ///< 0 to 1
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
    ramp_t   fuzzGain;          ///< first stage gain
    ramp_t   fuzzSecondGain;
    ramp_t   fuzzLevel;
    ramp_t   fuzzMix;
    ramp_t   reverbFeedback;
    ramp_t   reverbMix;
    ramp_t   reverbSize;        ///< line length multiple, 1 to REVERB_SIZE_MAX_PERCENT / 100
    float    reverbSizeHeld;    ///< size config after the deadband
    ramp_t   masterMix;
    ramp_t   outputGain;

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
        // log1p(ratio) / ratio = 2 atanh(s) / ratio with s = ratio / (2 + ratio). ratio stays in
        // -0.75 to 3, so |s| <= 0.6 and the atanh series to s^24 is within 1e-7. much cheaper than
        // log1pf, which made the cost peak at medium levels, where every clip lands on this branch
        float inverse = 1.0f / (2.0f + ratio);
        float s = ratio * inverse;
        float s2 = s * s;
        float series = 1.0f / 25.0f;
        series = series * s2 + (1.0f / 23.0f);
        series = series * s2 + (1.0f / 21.0f);
        series = series * s2 + (1.0f / 19.0f);
        series = series * s2 + (1.0f / 17.0f);
        series = series * s2 + (1.0f / 15.0f);
        series = series * s2 + (1.0f / 13.0f);
        series = series * s2 + (1.0f / 11.0f);
        series = series * s2 + (1.0f / 9.0f);
        series = series * s2 + (1.0f / 7.0f);
        series = series * s2 + (1.0f / 5.0f);
        series = series * s2 + (1.0f / 3.0f);
        series = series * s2 + 1.0f;
        float logOverRatio = 2.0f * inverse * series;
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

/// @brief one oversampled sample through both fuzz stages: a biased clip, a coupling high pass and
/// a low pass between the stages, then a second, symmetric clip
static inline float fuzz_stages(float x, float secondGain)
{
    float first = soft_clip_adaa(&dsp.fuzzClipPrevious, x + FUZZ_BIAS);
    // the high pass removes the bias offset so the second stage clips evenly, and the low pass
    // rounds the first stage's edges, so the second stage doesn't turn every note into a square wave
    float coupled = first - dsp.fuzzCoupling;
    dsp.fuzzCoupling += dsp.fuzzCouplingCoeff * coupled;
    dsp.fuzzInterstage += ONEPOLE_COEFF_2X(FUZZ_INTERSTAGE_HZ) * (coupled - dsp.fuzzInterstage);
    return soft_clip_adaa(&dsp.fuzzSecondPrevious, secondGain * dsp.fuzzInterstage);
}

/// @brief gain into the fuzz that holds each note up near its own pick level as it decays, so
/// soft picks and a turned-down guitar stay quieter. the held level falls at FUZZ_SUSTAIN_DECAY_DB.
/// once a note needs more than the most gain, the gain eases back to 1 so string noise isn't lifted
static inline float fuzz_sustain(float input)
{
    // only the note's band is sustained and listened to: hiss and whine above it keep their gain
    // and can't hold the sustain open. the fuzz rebuilds the note's highs from its harmonics
    dsp.sustainBandFirst  += ONEPOLE_COEFF(FUZZ_SUSTAIN_BAND_HZ) * (input - dsp.sustainBandFirst);
    dsp.sustainBandSecond += ONEPOLE_COEFF(FUZZ_SUSTAIN_BAND_HZ) * (dsp.sustainBandFirst - dsp.sustainBandSecond);
    float band = dsp.sustainBandSecond;
    float magnitude = fabsf(band);
    dsp.sustainFast += ((magnitude > dsp.sustainFast) ? TIME_COEFF(FUZZ_SUSTAIN_ATTACK_MS) : TIME_COEFF(FUZZ_SUSTAIN_RELEASE_MS))
                     * (magnitude - dsp.sustainFast);
    dsp.sustainSlow += TIME_COEFF(FUZZ_SUSTAIN_ONSET_MS) * (dsp.sustainFast - dsp.sustainSlow);

    // noise floor: follows the quietest the input gets, falling quickly in gaps and creeping up
    // slowly while playing, so a long note doesn't raise it much
    if (dsp.sustainSlow < dsp.sustainNoise) {
        dsp.sustainNoise += TIME_COEFF(FUZZ_SUSTAIN_NOISE_FALL_MS) * (dsp.sustainSlow - dsp.sustainNoise);
    } else {
        dsp.sustainNoise *= expf(FUZZ_SUSTAIN_NOISE_RISE_DB * 0.1151293f / SAMPLE_SPEED);
    }
    dsp.sustainNoise = clampf(dsp.sustainNoise, FUZZ_SUSTAIN_FLOOR, FUZZ_SUSTAIN_NOISE_MAX);
    // the note must stay this far over the noise to be held
    float noteFloor = FUZZ_SUSTAIN_MARGIN * dsp.sustainNoise;

    // a new pick restarts the held level, even when softer than the last note. noise never counts
    bool onset = dsp.sustainFast > FUZZ_SUSTAIN_ONSET_RATIO * dsp.sustainSlow && dsp.sustainFast > noteFloor;
    if (onset && !dsp.sustainOnset) {
        dsp.sustainHeld = dsp.sustainFast;
        dsp.sustainReleased = false;
        dsp.sustainTrailing = false;
    }
    dsp.sustainOnset = onset;
    dsp.sustainHeld *= expf(-FUZZ_SUSTAIN_DECAY_DB * 0.1151293f / SAMPLE_SPEED);
    if (dsp.sustainFast > dsp.sustainHeld) dsp.sustainHeld = dsp.sustainFast;

    // gain = held / level, up to the most gain
    float level = fmaxf(dsp.sustainFast, 1e-9f);
    float ratio = dsp.sustainHeld / level;
    float clean = level / noteFloor;
    // once the note nears the noise (FUZZ_SUSTAIN_TRAIL_START over the note floor) or has decayed
    // past the hold, the gain falls at FUZZ_SUSTAIN_TRAIL_DB per second from where it was, so the
    // note trails off instead of stopping, and is mostly down by the time the note reaches the noise
    // only once the attack is over and the note is decaying, so silence before a pick doesn't count
    bool decaying = !dsp.sustainOnset && ratio > 1.0f;
    if (!dsp.sustainTrailing && decaying && (clean < FUZZ_SUSTAIN_TRAIL_START || ratio > FUZZ_SUSTAIN_HOLD_RATIO * dsp.sustainMax)) {
        dsp.sustainTrailing = true;
        dsp.sustainTrail = dsp.sustainGain;
    }
    float target = fmaxf(1.0f, fminf(ratio, dsp.sustainMax));
    if (dsp.sustainTrailing) {
        dsp.sustainTrail *= expf(-FUZZ_SUSTAIN_TRAIL_DB * 0.1151293f / SAMPLE_SPEED);
        target = fmaxf(1.0f, fminf(target, dsp.sustainTrail));
    }
    // a new pick drops the gain at once, through the ratio
    dsp.sustainGain += TIME_COEFF(FUZZ_SUSTAIN_SMOOTH_MS) * (target - dsp.sustainGain);
    return input + (dsp.sustainGain - 1.0f) * band;
}

/// @brief one sample of fuzz: two clipping stages with filtering between them, like an analog
/// fuzz, the first biased so the two halves of the wave clip differently. then the tone low-passes
static inline float fuzz_process(float input, float firstGain, float secondGain, float level, float toneCoeff)
{
    // trims more lows as the gain rises, so a hard pick's push doesn't thump through the clipping
    float highpassed = input - dsp.fuzzHighpass;
    dsp.fuzzHighpass += dsp.fuzzHighpassCoeff * highpassed;

    // both stages at 2x with ADAA, to keep aliasing down
    float up[2];
    upsample_2x(&dsp.fuzzUp, firstGain * highpassed, &up[0], &up[1]);
    up[0] = fuzz_stages(up[0], secondGain);
    up[1] = fuzz_stages(up[1], secondGain);
    float clipped = downsample_2x(&dsp.fuzzDown, up[0], up[1]);

    // the bias leaves an offset that moves with the playing level
    float centred = clipped - dsp.fuzzDcLow;
    dsp.fuzzDcLow += ONEPOLE_COEFF(FUZZ_DC_HZ) * centred;
    // the clipping rebuilds the lows, so they are cut again after it
    dsp.fuzzShelfLow += ONEPOLE_COEFF(FUZZ_SHELF_HZ) * (centred - dsp.fuzzShelfLow);
    centred -= dsp.fuzzShelfCut * dsp.fuzzShelfLow;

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
    // the fuzz gain is split between the stages: FUZZ_SECOND_SHARE of it, in dB, goes to the second
    float fuzzTotalGain  = FUZZ_GAIN_MIN * powf(FUZZ_GAIN_MAX / FUZZ_GAIN_MIN, configFuzzGain());
    float fuzzSecondGain = powf(fuzzTotalGain, FUZZ_SECOND_SHARE);
    ramp_to(&dsp.fuzzGain,       fuzzTotalGain / fuzzSecondGain, smoothFast);
    ramp_to(&dsp.fuzzSecondGain, fuzzSecondGain, smoothFast);
    ramp_to(&dsp.fuzzLevel, FUZZ_LEVEL_MAX * configFuzzLevel(), smoothFast);
    ramp_to(&dsp.fuzzMix,   configFuzzMix(), smoothFast);
    // each clipper is skipped when its share of the output is under 0.1% for the whole block,
    // so full fuzz doesn't also pay for the overdrive, and the overdrive range for the fuzz
    bool overdriveHidden = dsp.fuzzMix.value > 0.999f && dsp.fuzzMix.smoothed > 0.999f;
    bool fuzzSilent      = dsp.fuzzMix.value < 0.001f && dsp.fuzzMix.smoothed < 0.001f;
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
    dsp.fuzzAmount += smoothFast * (configFuzzGain() - dsp.fuzzAmount);
    dsp.fuzzHighpassCoeff = ONEPOLE_COEFF(FUZZ_HIGHPASS_MIN_HZ + (FUZZ_HIGHPASS_MAX_HZ - FUZZ_HIGHPASS_MIN_HZ) * dsp.fuzzAmount);
    dsp.fuzzCouplingCoeff = ONEPOLE_COEFF_2X(FUZZ_COUPLING_MIN_HZ + (FUZZ_COUPLING_MAX_HZ - FUZZ_COUPLING_MIN_HZ) * dsp.fuzzAmount);
    dsp.fuzzShelfCut      = FUZZ_SHELF_CUT_MAX * dsp.fuzzAmount;
    // the noise estimate starts high and falls to the real floor, it only creeps upwards
    if (smoothFast == 1.0f) dsp.sustainNoise = FUZZ_SUSTAIN_NOISE_MAX;
    dsp.sustainMax += smoothFast * (1.0f + (FUZZ_SUSTAIN_GAIN_MAX - 1.0f) * configFuzzSustain() - dsp.sustainMax);
    dsp.reverbTone    += smoothFast * (configReverbTone() - dsp.reverbTone);
    dsp.outputTone          += smoothFast * (configOutputTone() - dsp.outputTone);

    float tiltHighGain = powf(OUTPUT_TILT_MAX, 2.0f * dsp.outputTone - 1.0f);
    float tiltLowGain  = 1.0f / tiltHighGain;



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
        float fuzzSecondGain = ramp_next(&dsp.fuzzSecondGain);
        float fuzzLevel  = ramp_next(&dsp.fuzzLevel);
        float fuzzMix    = ramp_next(&dsp.fuzzMix);
        float reverbFeedback   = ramp_next(&dsp.reverbFeedback);
        float reverbMix        = ramp_next(&dsp.reverbMix);
        float reverbSize       = ramp_next(&dsp.reverbSize);
        float masterMix           = ramp_next(&dsp.masterMix);
        float outputGain          = ramp_next(&dsp.outputGain);

        // IN1L single-ended inverts the signal. DC must not build up in the feedback
        float raw = -s24_to_float(in[i * SLOTS]);
        float input = raw - dsp.dcInputPrevious + DC_BLOCK_POLE * dsp.dcOutputPrevious;
        dsp.dcInputPrevious = raw;
        dsp.dcOutputPrevious = input;
        float clipperInput = input;

        // delay the dry path by the clippers' oversampling latency
        uint32_t alignedRead = (dsp.alignedIndex + 1u == OVERSAMPLE_LATENCY + 1u) ? 0u : dsp.alignedIndex + 1u;
        dsp.alignedDry[dsp.alignedIndex] = input;
        float dry = dsp.alignedDry[alignedRead];
        input = dry;
        dsp.alignedIndex = alignedRead;

        if (!overdriveHidden) {
            input += overdriveMix * (overdrive_process(clipperInput, overdriveGain, overdriveLevel, overdriveToneCoeff) - input);
        }
        // fuzz takes the input signal, not the overdrive output
        if (!fuzzSilent) {
            input += fuzzMix * (fuzz_process(fuzz_sustain(clipperInput), fuzzGain, fuzzSecondGain, fuzzLevel, fuzzToneCoeff) - input);
        }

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
        // like an analog chorus: the wet signal is rolled off steeply on top and thinned in the lows,
        // so it sits behind the dry and chords don't get woolly as the pitch moves
        dsp.chorusWetLeft        += ONEPOLE_COEFF(CHORUS_WET_HZ) * (chorusLeft - dsp.chorusWetLeft);
        dsp.chorusWetRight       += ONEPOLE_COEFF(CHORUS_WET_HZ) * (chorusRight - dsp.chorusWetRight);
        dsp.chorusWetSecondLeft  += ONEPOLE_COEFF(CHORUS_WET_HZ) * (dsp.chorusWetLeft - dsp.chorusWetSecondLeft);
        dsp.chorusWetSecondRight += ONEPOLE_COEFF(CHORUS_WET_HZ) * (dsp.chorusWetRight - dsp.chorusWetSecondRight);
        dsp.chorusWetLowLeft     += ONEPOLE_COEFF(CHORUS_WET_HIGHPASS_HZ) * (dsp.chorusWetSecondLeft - dsp.chorusWetLowLeft);
        dsp.chorusWetLowRight    += ONEPOLE_COEFF(CHORUS_WET_HIGHPASS_HZ) * (dsp.chorusWetSecondRight - dsp.chorusWetLowRight);
        chorusLeft  = dsp.chorusWetSecondLeft - dsp.chorusWetLowLeft;
        chorusRight = dsp.chorusWetSecondRight - dsp.chorusWetLowRight;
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

        finalLeft  = output_tilt(finalLeft, &dsp.outputLowLeft, tiltLowGain, tiltHighGain);
        finalRight = output_tilt(finalRight, &dsp.outputLowRight, tiltLowGain, tiltHighGain);

        out[i * SLOTS + 0] = float_to_s24(output_limit(outputGain * finalLeft));
        out[i * SLOTS + 1] = float_to_s24(output_limit(outputGain * finalRight));
    }
}
#endif // DSP_PASSTHROUGH
