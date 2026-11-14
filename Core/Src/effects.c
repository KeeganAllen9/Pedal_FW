#include "effects.h"
#include "ioState.h"
#include <string.h>
#include <math.h>

/// @brief inlined even at -Og, where plain inline is only a hint
#define ALWAYS_INLINE static inline __attribute__((always_inline))

// pots -------------------------------------------------------------

/// @brief pot 1, "Drive"
ALWAYS_INLINE float potDrive(void) { return pots[0]; }

/// @brief pot 2, "Reverb": dry at 0, rising to a big echoey reverb. also brings in the tap delay
ALWAYS_INLINE float potReverb(void) { return 0.55f; }

/// @brief pot 3, "Modulation": dry at 0, chorus, then flanger at the top
ALWAYS_INLINE float potModulation(void) { return pots[1]; }

/// @brief pot 4, "Tone". on PB1 (Arduino A3)
ALWAYS_INLINE float potTone(void) { return pots[3]; }

/// @brief whole-chain dry to processed mix. no pot left for it
ALWAYS_INLINE float potMix(void) { return 1.0f; }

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

/// @brief gain into the clipping: starts at 2.2x, rising with drive to 19x by 0.4
ALWAYS_INLINE float configOverdriveDrive(void) { return 0.2f + 0.55f * rise(potDrive(), 0.0f, 0.4f); }

/// @brief brightness after the clipping, 0 = dark, 1 = bright
ALWAYS_INLINE float configOverdriveTone(void) { return potTone() + 0.25f * rise(potDrive(), 0.5f, 1.0f); }

/// @brief overdrive output level: falls as the gain rises over drive 0 to 0.4, so it stays near clean
ALWAYS_INLINE float configOverdriveLevel(void) { return 0.084f + 1.196f * expf(-1.4f * rise(potDrive(), 0.0f, 0.4f)); }

/// @brief dry to overdrive crossfade: fades in over the bottom of the drive knob
ALWAYS_INLINE float configOverdriveMix(void) { return rise(potDrive(), 0.0f, 0.1f); }

/// @brief gain into the fuzz: scales up from drive 0.55 to 1
ALWAYS_INLINE float configFuzzGain(void) { return rise(potDrive(), 0.55f, 1.0f); }

/// @brief brightness of the fuzz, 0 = dark, 1 = bright
ALWAYS_INLINE float configFuzzTone(void) { return potTone(); }

/// @brief fuzz character, 0 = warm (rounder, darker, more even harmonics) to 1 = harsh (squarer,
/// brighter, buzzier). moves the bias, the second stage's share and the three low passes together
ALWAYS_INLINE float configFuzzCharacter(void) { return 0.5f; }

/// @brief fuzz output level: falls quickly as the fuzz gain rises from drive 0.55, settling as it saturates
ALWAYS_INLINE float configFuzzLevel(void) { return 1.018f + 3.602f * expf(-7.10f * rise(potDrive(), 0.55f, 1.0f)); }

/// @brief overdrive to fuzz crossfade: takes over from drive 0.55
ALWAYS_INLINE float configFuzzMix(void) { return rise(potDrive(), 0.55f, 0.75f); }

/// @brief sustainer into the fuzz, 0 = off: comes in at high fuzz
ALWAYS_INLINE float configFuzzSustain(void) { return rise(potDrive(), 0.7f, 1.0f); }

/// @brief tracking compressor into the fuzz, 0 = off: comes in with the drive, fully in before the fuzz is
ALWAYS_INLINE float configTrackingCompressor(void) { return rise(potDrive(), 0.05f, 0.3f); }

/// @brief heavier compression at the top of the fuzz, 0 = TRACKING_COMPRESSOR_RATIO etc, 1 = the _TOP values
ALWAYS_INLINE float configTrackingCompressorTop(void) { return rise(potDrive(), 0.75f, 1.0f); }

/// @brief drive follower after the clippers, 0 = off: comes in with the drive
ALWAYS_INLINE float configDriveFollow(void) { return rise(potDrive(), 0.05f, 0.3f); }

/// @brief drive follower attack, 0 = DRIVE_FOLLOW_ATTACK_DRIVE_MS, 1 = DRIVE_FOLLOW_ATTACK_FUZZ_MS: slows
/// with the fuzz gain, so at high fuzz there's no pick attack. under that, the attack slows from
/// DRIVE_FOLLOW_ATTACK_MS to DRIVE_FOLLOW_ATTACK_DRIVE_MS as the follower comes in (configDriveFollow),
/// so it doesn't put back the pick spike the clipping took off
ALWAYS_INLINE float configDriveFollowAttack(void) { return rise(potDrive(), 0.55f, 1.0f); }

/// @brief drive stage output volume, holds medium playing at the clean level across the drive pot.
/// 0 = -18 dB, 0.5 = unity, 1 = +18 dB (36.12 dB of travel). takes off what the drive adds: 6.9 dB as
/// the overdrive comes in by 0.1, less 4.3 dB by 0.3 (as the follower and its slower attack come in),
/// 0.6 dB more by 0.4; then 0.6 dB more as the fuzz takes over by 0.75, and 0.9 dB back by 1
ALWAYS_INLINE float configDriveOutputGain(void)
{
    float overdriveIn = rise(potDrive(), 0.0f, 0.1f);
    float followIn    = rise(potDrive(), 0.1f, 0.3f);
    float fuzzIn      = rise(potDrive(), 0.55f, 0.75f);
    float fuzzTop     = rise(potDrive(), 0.75f, 1.0f);
    float added = 6.9f * (1.5f * overdriveIn - 0.5f * overdriveIn * overdriveIn)
                - 4.3f * followIn * followIn
                + 0.6f * rise(potDrive(), 0.3f, 0.4f)
                + 0.6f * fuzzIn * (2.0f - fuzzIn)
                - 0.9f * fuzzTop * fuzzTop
                + 1.55f * powf(rise(potDrive(), 0.55f, 1.0f), 0.75f);
    return 0.50f - added / 36.12f;
}

/// @brief level sent into the delay line
ALWAYS_INLINE float configDelayStrength(void) { return 0.50f; }

/// @brief time between repeats in ms, from the tap tempo button. 0 = no delay set
ALWAYS_INLINE float configDelayTapMs(void) { return tapDelayMs; }

/// @brief how much of each repeat feeds back: a few repeats, more towards the top of the reverb pot
ALWAYS_INLINE float configDelaySustain(void) { return 0.30f + 0.30f * rise(potReverb(), 0.5f, 1.0f); }

/// @brief brightness of the repeats, 0 = dark, 1 = bright
ALWAYS_INLINE float configDelayTone(void) { return 0.50f; }

/// @brief level of the repeats in the output when a tap tempo is set: comes in with the reverb pot
ALWAYS_INLINE float configDelayMix(void) { return 0.45f * rise(potReverb(), 0.0f, 0.5f); }

/// @brief tape-style wobble of the delay time, from the chorus LFO. off
ALWAYS_INLINE float configDelayWow(void) { return 0.0f; }

/// @brief where the modulation pot sits in the chorus range, 0.5 = chorus off, 1 = deepest chorus.
/// the chorus configs below were tuned on a pot that ran the chorus over 0.5 to 1
ALWAYS_INLINE float chorusPosition(void) { return 0.5f + 0.5f * rise(potModulation(), 0.0f, 0.6f); }

/// @brief chorus LFO depth: subtle at first, deepening over the top half of the chorus range
ALWAYS_INLINE float configChorusModulationScale(void) { return 0.1f * rise(chorusPosition(), 0.5f, 0.7f) + 0.05f * rise(chorusPosition(), 0.7f, 1.0f); }

/// @brief chorus LFO rate: about 1.2 Hz, slowing to about 0.8 Hz towards the top. with the depth this
/// keeps the pitch swing near 9 cents throughout
ALWAYS_INLINE float configChorusModulationSpeed(void) { return 0.567f - 0.1f * rise(chorusPosition(), 0.7f, 1.0f); }

/// @brief crossfeed between the chorus lines: builds over the top half to smear the picking. capped at 0.72:
/// higher, sustained notes ring on the feedback resonances and some jump out
ALWAYS_INLINE float configChorusFeedbackStrength(void) { return 0.2f + 0.6f * rise(chorusPosition(), 0.7f, 1.0f); }

/// @brief centre delay of the chorus lines, also the time between feedback passes: lengthens over the top half
ALWAYS_INLINE float configChorusDelay(void) { return 0.1f + 0.7f * rise(chorusPosition(), 0.7f, 1.0f); }

/// @brief chorus to flanger crossfade: the flanger takes over from modulation 0.6, like fuzz on the drive
ALWAYS_INLINE float configFlangerTakeover(void) { return rise(potModulation(), 0.6f, 0.75f); }

/// @brief dry to chorus crossfade: subtle at first, nearly all wet at the top, fading out as the flanger takes over
ALWAYS_INLINE float configChorusMix(void)
{
    return (0.3f * rise(chorusPosition(), 0.5f, 0.6f) + 0.60f * rise(chorusPosition(), 0.7f, 1.0f)) * (1.0f - configFlangerTakeover());
}

/// @brief flanger sweep depth, 0 to 1: deepens from modulation 0.75
ALWAYS_INLINE float configFlangerDepth(void) { return 0.5f + 0.5f * rise(potModulation(), 0.75f, 1.0f); }

/// @brief flanger LFO rate, 0 = FLANGER_RATE_MIN, 1 = FLANGER_RATE_MAX: slows towards the top
ALWAYS_INLINE float configFlangerSpeed(void) { return 0.6f - 0.4f * rise(potModulation(), 0.75f, 1.0f); }

/// @brief flanger feedback, 0 to 1 of FLANGER_FEEDBACK_MAX: sharper, more resonant sweep towards the top
ALWAYS_INLINE float configFlangerFeedback(void) { return 0.5f + 0.5f * rise(potModulation(), 0.75f, 1.0f); }

/// @brief dry to flanger mix: half and half gives the deepest notches
ALWAYS_INLINE float configFlangerMix(void) { return 0.5f * configFlangerTakeover(); }

/// @brief reverb amount over the reverb pot, full by 0.85, on a gentle curve (power 1.5) so the
/// lighter reverbs get more of the knob travel
ALWAYS_INLINE float reverbAmount(void)
{
    float amount = rise(potReverb(), 0.0f, 0.85f);
    return amount * sqrtf(amount);
}

/// @brief how long the reverb rings
ALWAYS_INLINE float configReverbDecay(void) { return reverbAmount(); }

/// @brief brightness of the reverb tail, 0 = dark, 1 = bright: follows the tone pot over 0.6 to 1
ALWAYS_INLINE float configReverbTone(void) { return 0.60f + 0.40f * potTone(); }

/// @brief level of the reverb added to the output
ALWAYS_INLINE float configReverbMix(void) { return 0.8f * reverbAmount(); }

/// @brief reverb line lengths, 0 = normal, 1 = REVERB_SIZE_MAX_PERCENT of normal: grows over the top
/// of the reverb pot, where it turns echoey
ALWAYS_INLINE float configReverbSize(void) { return rise(potReverb(), 0.85f, 1.0f); }

/// @brief diffusion of the reverb input, 1 = full: thins over the top of the reverb pot so the
/// bigger room's reflections come through as distinct echoes
ALWAYS_INLINE float configReverbDiffusion(void) { return 1.0f - 0.6f * rise(potReverb(), 0.85f, 1.0f); }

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
void Effects_Fade_In(void) {}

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

/// @brief 2x upsampler state: input history in a ring stored twice over, so the newest
/// 2 * HALFBAND_TAPS samples always sit in a row from position, newest first. no shifting per sample
typedef struct {
    float    history[4 * HALFBAND_TAPS];
    uint32_t position;
} upsampler_t;

/// @brief 2x downsampler state: histories of the two oversampled phases, rings stored twice over
typedef struct {
    float    odd[4 * HALFBAND_TAPS];
    float    even[2 * HALFBAND_TAPS];
    uint32_t oddPosition;
    uint32_t evenPosition;
} downsampler_t;

/// @brief chorus line audio
static float chorusLineLeft[CHORUS_LENGTH];
static float chorusLineRight[CHORUS_LENGTH];

/// @brief flanger line audio
static float flangerLineLeft[FLANGER_LENGTH];
static float flangerLineRight[FLANGER_LENGTH];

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
    uint32_t delayWriteIndex;
    uint32_t chorusWriteIndex;
    uint32_t flangerWriteIndex;
    float    lfoPhase;          ///< chorus LFO, 0 to 1
    float    flangerLfoPhase;   ///< 0 to 1
    float    flangerDampLeft;   ///< flanger feedback low-pass states
    float    flangerDampRight;
    bool     chorusWasOff;      ///< skipped last block, its lines already cleared
    bool     flangerWasOff;
    bool     reverbWasOff;
    float    feedbackLowpass;   ///< repeat low-pass state
    float    dcInputPrevious;   ///< DC blocker state
    float    dcOutputPrevious;  ///< DC blocker state
    bool     started;           ///< false until the first block has run
    uint32_t startSamples;      ///< samples since start-up or Effects_Fade_In, for the fade in
    float    startFade;         ///< output gain of the start-up fade, 0 to 1

    // overdrive filter states
    float    overdriveHighpass;
    float    overdriveMidBand;
    float    overdriveMidLow;
    float    overdriveToneFirst;
    float    overdriveToneSecond;
    float    overdriveBass;
    float    overdriveThumpLow; ///< high-pass state after the clipping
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
    float    fuzzLowThird;
    float    fuzzLowFourth;
    float    fuzzPreLow;        ///< low pass before the clipping
    float    fuzzCharacter;     ///< smoothed configFuzzCharacter
    float    fuzzBias;          ///< first stage offset, set per block from the character
    float    fuzzPreLowCoeff;   ///< per-block filter coefficients from the character
    float    fuzzInterstageCoeff;
    float    fuzzLowCoeff;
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

    // tracking compressor
    float    trackingDryFast;   ///< input level detector
    float    trackingReference; ///< recent peak input level, falling at TRACKING_COMPRESSOR_REFERENCE_FALL_DB
    float    trackingDepth;     ///< threshold as a fraction of the reference, set per block
    float    trackingThreshold; ///< depth times the reference, raised at once by each new peak
    float    trackingMakeup;    ///< gain under the threshold
    float    trackingSlope;     ///< 1 / ratio - 1, set per block
    float    trackingGain;      ///< smoothed compressor gain

    // drive follower
    float    followReference;   ///< compressed input level detector
    float    followWet;         ///< drive/fuzz level detector
    float    followGain;        ///< smoothed gain on the drive/fuzz
    float    followAttackCoeff; ///< gain rise, set per block from the fuzz
    float    followReferenceLow; ///< high-pass state on the reference
    float    followHoldLevel;   ///< under this the gain holds, set per block

    // fuzz sustainer
    float    sustainFast;       ///< level detector
    float    sustainSlow;       ///< slow level, for spotting new picks
    float    sustainHeld;       ///< level of the last pick, falling slowly
    float    sustainGain;       ///< smoothed gain into the fuzz
    float    sustainMax;        ///< most gain, set per block from the config
    bool     sustainOnset;      ///< inside a new pick's attack
    bool     sustainTrailing;   ///< the note is trailing off, until the next pick
    float    sustainTrail;      ///< level into the fuzz while trailing off
    float    sustainNoise;      ///< input noise floor estimate
    float    sustainBandFirst;  ///< low-pass states picking out the note band
    float    sustainBandSecond;

    // dry path delayed to line up with the oversampled clippers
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
    float    chorusWetLeft;     ///< chorus output low-pass states, two poles
    float    chorusWetRight;
    float    chorusWetSecondLeft;
    float    chorusWetSecondRight;
    float    chorusWetLowLeft;  ///< chorus output high-pass states
    float    chorusWetLowRight;
    float    delayTone;         ///< 0 to 1
    float    chorusDepth;       ///< 0 to 1
    float    chorusRate;        ///< Hz
    float    flangerDepth;      ///< 0 to 1
    float    flangerRate;       ///< Hz
    float    reverbDiffusion;   ///< 0 to 1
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
    ramp_t   flangerMix;
    ramp_t   flangerFeedback;
    ramp_t   flangerDelayLeft;  ///< samples
    ramp_t   flangerDelayRight; ///< samples
    ramp_t   overdriveGain;
    ramp_t   overdriveLevel;
    ramp_t   overdriveMix;
    ramp_t   fuzzGain;          ///< first stage gain
    ramp_t   fuzzSecondGain;
    ramp_t   fuzzLevel;
    ramp_t   fuzzMix;
    ramp_t   trackingAmount;    ///< tracking compressor blend, 0 = off
    ramp_t   followAmount;      ///< drive follower blend, 0 = off
    ramp_t   fuzzInputGain;     ///< sets the fuzz input peak to FUZZ_INPUT_LEVEL
    ramp_t   driveOutputGain;   ///< drive stage output volume
    ramp_t   reverbFeedback;
    ramp_t   reverbMix;
    ramp_t   reverbSize;        ///< line length multiple, 1 to REVERB_SIZE_MAX_PERCENT / 100
    float    reverbSizeHeld;    ///< size config after the deadband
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

/// @brief log2 from the float's exponent and a polynomial on the mantissa, within about 1e-4.
/// for per-sample gains, where powf is too dear. x must be above 0
static inline float fast_log2(float x)
{
    union { float f; uint32_t u; } bits = { x };
    float exponent = (float)(int32_t)((bits.u >> 23) & 0xFFu) - 127.0f;
    bits.u = (bits.u & 0x007FFFFFu) | 0x3F800000u;
    float m = bits.f;
    // the polynomial is ln(m) on 1 to 2, turned into log2
    return exponent + 1.4426950f * (-1.7417939f + (2.8212026f + (-1.4699568f + (0.44717955f - 0.056570851f * m) * m) * m) * m);
}

/// @brief 2 to the power y, from the float's exponent and a polynomial on the fraction, within about 1e-4
static inline float fast_exp2(float y)
{
    y = clampf(y, -126.0f, 126.0f);
    float whole = floorf(y);
    float f = y - whole;
    union { float f; uint32_t u; } bits;
    bits.u = (uint32_t)((int32_t)whole + 127) << 23;
    return bits.f * (1.0f + f * (0.6951786f + f * (0.2261203f + f * 0.0781723f)));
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
    up->position = (up->position == 0u) ? 2u * HALFBAND_TAPS - 1u : up->position - 1u;
    up->history[up->position] = x;
    up->history[up->position + 2u * HALFBAND_TAPS] = x;
    const float *history = &up->history[up->position];
    float sum = 0.0f;
    for (int m = 0; m < HALFBAND_TAPS; m++) {
        sum += HALFBAND[m] * (history[HALFBAND_TAPS - 1 - m] + history[HALFBAND_TAPS + m]);
    }
    // zero-stuffing halves the level, so both phases get a gain of 2
    *first  = 2.0f * sum;
    *second = history[HALFBAND_TAPS - 1];
}

/// @brief filters two samples at twice the rate back down to one
static inline float downsample_2x(downsampler_t *down, float first, float second)
{
    down->oddPosition  = (down->oddPosition == 0u) ? 2u * HALFBAND_TAPS - 1u : down->oddPosition - 1u;
    down->evenPosition = (down->evenPosition == 0u) ? HALFBAND_TAPS - 1u : down->evenPosition - 1u;
    down->odd[down->oddPosition] = second;
    down->odd[down->oddPosition + 2u * HALFBAND_TAPS] = second;
    down->even[down->evenPosition] = first;
    down->even[down->evenPosition + HALFBAND_TAPS] = first;
    const float *odd  = &down->odd[down->oddPosition];
    const float *even = &down->even[down->evenPosition];
    float sum = 0.5f * even[HALFBAND_TAPS - 1];
    for (int m = 0; m < HALFBAND_TAPS; m++) {
        sum += HALFBAND[m] * (odd[HALFBAND_TAPS - 1 - m] + odd[HALFBAND_TAPS + m]);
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

    // a pick's push offsets the note into the clipping, so it clips unevenly for a few ms and the
    // output's average shifts: a thump. a high pass after the clipping takes it off; the bass shelf
    // below brings the body back
    float centred = clipped - dsp.overdriveThumpLow;
    dsp.overdriveThumpLow += ONEPOLE_COEFF(OVERDRIVE_THUMP_HZ) * centred;

    dsp.overdriveToneFirst  += toneCoeff * (centred - dsp.overdriveToneFirst);
    dsp.overdriveToneSecond += toneCoeff * (dsp.overdriveToneFirst - dsp.overdriveToneSecond);
    dsp.overdriveBass += ONEPOLE_COEFF(OVERDRIVE_BASS_HZ) * (dsp.overdriveToneSecond - dsp.overdriveBass);
    return level * (dsp.overdriveToneSecond + (OVERDRIVE_BASS_BOOST - 1.0f) * dsp.overdriveBass);
}

/// @brief compressor into the fuzz. a plain compressor, except the threshold: it is
/// TRACKING_COMPRESSOR_THRESHOLD times the recent peak input (following each peak, then falling at a
/// steady TRACKING_COMPRESSOR_REFERENCE_FALL_DB), so loud and soft playing are
/// compressed by the same dB. makeup puts the loudest input at unity, so quieter playing and the
/// decay of each note are pushed harder into the fuzz, for sustain
static inline float tracking_compressor(float input, float amount)
{
    float magnitude = fabsf(input);
    dsp.trackingDryFast += ((magnitude > dsp.trackingDryFast) ? TIME_COEFF(TRACKING_COMPRESSOR_ATTACK_MS) : TIME_COEFF(TRACKING_COMPRESSOR_RELEASE_MS))
                         * (magnitude - dsp.trackingDryFast);
    // a new peak raises the reference and threshold on this sample, not at the next block: out of
    // silence the old threshold sits at the noise, and the first block's gain would collapse (a pop)
    if (dsp.trackingDryFast > dsp.trackingReference) {
        dsp.trackingReference = dsp.trackingDryFast;
        dsp.trackingThreshold = dsp.trackingDepth * dsp.trackingReference;
    }

    // the gain follows the detector every sample. it drops at once and only rises smoothly
    float over = fmaxf(dsp.trackingDryFast, 1e-9f) / dsp.trackingThreshold;
    float gain = (over >= 1.0f) ? dsp.trackingMakeup * fast_exp2(dsp.trackingSlope * fast_log2(over)) : dsp.trackingMakeup;
    gain = clampf(gain, TRACKING_COMPRESSOR_GAIN_MIN, TRACKING_COMPRESSOR_GAIN_MAX);
    if (gain < dsp.trackingGain) dsp.trackingGain = gain;
    else dsp.trackingGain += TIME_COEFF(TRACKING_COMPRESSOR_SMOOTH_MS) * (gain - dsp.trackingGain);
    return input + amount * (dsp.trackingGain - 1.0f) * input;
}

/// @brief one oversampled sample through both fuzz stages: a biased clip, a coupling high pass and
/// a low pass between the stages, then a second, symmetric clip
static inline float fuzz_stages(float x, float secondGain)
{
    float first = soft_clip_adaa(&dsp.fuzzClipPrevious, x + dsp.fuzzBias);
    // the high pass removes the bias offset so the second stage clips evenly, and the low pass
    // rounds the first stage's edges, so the second stage doesn't turn every note into a square wave
    float coupled = first - dsp.fuzzCoupling;
    dsp.fuzzCoupling += dsp.fuzzCouplingCoeff * coupled;
    dsp.fuzzInterstage += dsp.fuzzInterstageCoeff * (coupled - dsp.fuzzInterstage);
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
    // the highs are trimmed first, so pick scrape and string noise aren't squared into sizzle
    dsp.fuzzPreLow += dsp.fuzzPreLowCoeff * (input - dsp.fuzzPreLow);
    input = dsp.fuzzPreLow;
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
    // 4-pole low pass that takes the fizz off the top, like a speaker's roll-off
    dsp.fuzzLowFirst  += dsp.fuzzLowCoeff * (dsp.fuzzToneSecond - dsp.fuzzLowFirst);
    dsp.fuzzLowSecond += dsp.fuzzLowCoeff * (dsp.fuzzLowFirst - dsp.fuzzLowSecond);
    dsp.fuzzLowThird  += dsp.fuzzLowCoeff * (dsp.fuzzLowSecond - dsp.fuzzLowThird);
    dsp.fuzzLowFourth += dsp.fuzzLowCoeff * (dsp.fuzzLowThird - dsp.fuzzLowFourth);
    return level * dsp.fuzzLowFourth;
}

/// @brief drive follower: rescales the drive/fuzz so its level follows the compressed input
/// (times DRIVE_FOLLOW_LEVEL). the clippers give the tone, the compressor the loudness, so harder
/// playing comes out louder even through a saturated fuzz, with the compressor's sustain kept.
/// its gain rises slowly (slower with the fuzz), so notes come in without the pick's burst
static inline float drive_follow(float reference, float wet, float amount)
{
    // the reference is high passed like the overdrive's input, so the pick's push (which the clippers'
    // filters take out of the wet) doesn't hold the gain up through a note's start
    float referenceHigh = reference - dsp.followReferenceLow;
    dsp.followReferenceLow += ONEPOLE_COEFF(DRIVE_FOLLOW_REFERENCE_HIGHPASS_HZ) * referenceHigh;
    float referenceMagnitude = fabsf(referenceHigh);
    float wetMagnitude = fabsf(wet);
    // both detectors at the same attack, so their ratio holds steady through a note's start
    dsp.followReference += ((referenceMagnitude > dsp.followReference) ? TIME_COEFF(DRIVE_FOLLOW_ATTACK_MS) : TIME_COEFF(DRIVE_FOLLOW_RELEASE_MS))
                         * (referenceMagnitude - dsp.followReference);
    dsp.followWet += ((wetMagnitude > dsp.followWet) ? TIME_COEFF(DRIVE_FOLLOW_ATTACK_MS) : TIME_COEFF(DRIVE_FOLLOW_RELEASE_MS))
                   * (wetMagnitude - dsp.followWet);
    // in the noise between notes (judged on the dry input: the compressor lifts the noise) the gain
    // holds where the last note left it. otherwise it drifts to
    // the clippers' small-signal ratio, far too low for a clipped note, and the next note comes in
    // ducked and swells up
#if TRACKING_COMPRESSOR_ENABLE
    float dryLevel = dsp.trackingDryFast;
#else
    float dryLevel = dsp.followReference;
#endif
    if (dryLevel > dsp.followHoldLevel) {
        float gain = clampf(DRIVE_FOLLOW_LEVEL * dsp.followReference / fmaxf(dsp.followWet, 1e-6f), DRIVE_FOLLOW_GAIN_MIN, DRIVE_FOLLOW_GAIN_MAX);
        // falls quickly, rises at the attack set per block: a pick's burst out of the clippers
        // is not lifted back up
        dsp.followGain += ((gain > dsp.followGain) ? dsp.followAttackCoeff : TIME_COEFF(DRIVE_FOLLOW_SMOOTH_MS)) * (gain - dsp.followGain);
    }
    return wet + amount * (dsp.followGain - 1.0f) * wet;
}

/// @brief one sample of delay: mono in, stereo out with the repeats added. ping-pong feeds back from
/// the long tap so repeats land L, R, L, R; the pan modes fade the far side as repeats age
static inline void delay_process(float input, stereo_state_t mode, float delayTime, float feedback, float send,
                                 float mix, float toneCoeff, float *left, float *right)
{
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
    float feedbackSample = feedback * dsp.feedbackLowpass;
    float delayInput     = send * input;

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

    *left  = input + mix * repeatLeft;
    *right = input + mix * repeatRight;
}

/// @brief one stereo sample of chorus: two lines, each feeding the other, each fed by its own side
static inline void chorus_process(float *left, float *right, stereo_state_t mode, float mix, float crossfeed,
                                  float delayLeft, float delayRight)
{
    float chorusLeft  = chorus_read(chorusLineLeft, delayLeft);
    float chorusRight = chorus_read(chorusLineRight, delayRight);
    // feedback comes from the unmodulated centre, so each pass is not pitch shifted again,
    // and is low-passed, so highs die away instead of ringing
    dsp.chorusDampLeft  += ONEPOLE_COEFF(CHORUS_DAMPING_HZ) * (chorus_read(chorusLineLeft, dsp.chorusCentre) - dsp.chorusDampLeft);
    dsp.chorusDampRight += ONEPOLE_COEFF(CHORUS_DAMPING_HZ) * (chorus_read(chorusLineRight, dsp.chorusCentre) - dsp.chorusDampRight);
    // input scaled so the average level stays the same as the crossfeed rises
    float inputScale = sqrtf(1.0f - crossfeed * crossfeed);
    chorusLineLeft[dsp.chorusWriteIndex]  = inputScale * *left + crossfeed * dsp.chorusDampRight;
    chorusLineRight[dsp.chorusWriteIndex] = inputScale * *right + crossfeed * dsp.chorusDampLeft;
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
    *left  += mix * (chorusLeft - *left);
    *right += mix * (chorusRight - *right);
}

/// @brief reads a flanger line with 4-point cubic interpolation, delay samples behind the write index
static inline float flanger_read(const float *line, float delay)
{
    float position = (float)dsp.flangerWriteIndex - delay;
    if (position < 0.0f) position += (float)FLANGER_LENGTH;
    uint32_t indexBelow  = (uint32_t)position;
    float fraction = position - (float)indexBelow;
    indexBelow &= FLANGER_LENGTH - 1u;
    float before = line[(indexBelow - 1u) & (FLANGER_LENGTH - 1u)];
    float below  = line[indexBelow];
    float above  = line[(indexBelow + 1u) & (FLANGER_LENGTH - 1u)];
    float after  = line[(indexBelow + 2u) & (FLANGER_LENGTH - 1u)];
    float linear = 0.5f * (above - before);
    float square = before - 2.5f * below + 2.0f * above - 0.5f * after;
    float cubic  = 0.5f * (after - before) + 1.5f * (below - above);
    return ((cubic * fraction + square) * fraction + linear) * fraction + below;
}

/// @brief one stereo sample of flanger: a short swept delay with feedback, mixed with the dry so the
/// notches sweep. the feedback is low-passed so the resonance doesn't whistle
static inline void flanger_process(float *left, float *right, float mix, float feedback, float delayLeft, float delayRight)
{
    float wetLeft  = flanger_read(flangerLineLeft, delayLeft);
    float wetRight = flanger_read(flangerLineRight, delayRight);
    dsp.flangerDampLeft  += ONEPOLE_COEFF(FLANGER_DAMPING_HZ) * (wetLeft - dsp.flangerDampLeft);
    dsp.flangerDampRight += ONEPOLE_COEFF(FLANGER_DAMPING_HZ) * (wetRight - dsp.flangerDampRight);
    flangerLineLeft[dsp.flangerWriteIndex]  = *left + feedback * dsp.flangerDampLeft;
    flangerLineRight[dsp.flangerWriteIndex] = *right + feedback * dsp.flangerDampRight;
    dsp.flangerWriteIndex = (dsp.flangerWriteIndex + 1u) & (FLANGER_LENGTH - 1u);
    *left  += mix * (wetLeft - *left);
    *right += mix * (wetRight - *right);
}

/// @brief one sample of reverb: two allpass diffusers into four feedback lines mixed
/// into each other (feedback delay network). returns a separate tail for each side
static inline void reverb_process(float input, float feedback, float dampCoeff, float diffuserGain, float size, float *left, float *right)
{
    float diffused = REVERB_INPUT_GAIN * input;
    for (int k = 0; k < REVERB_DIFFUSER_COUNT; k++) {
        uint32_t index = dsp.reverbDiffuserIndex[k];
        float delayed = reverbDiffusers[k][index];
        float written = diffused + diffuserGain * delayed;
        diffused = delayed - diffuserGain * written;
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

void dsp_block(const int32_t *in, int32_t *out)
{
    // a mono output connection forces mono
    stereo_state_t mode = (ioState == IO_STATE_ENABLED_MONO) ? STEREO_DISABLED : stereoState;

    // the first block jumps to the knob positions
    float smoothSlow = dsp.started ? SMOOTH_SLOW : 1.0f;
    float smoothFast = dsp.started ? SMOOTH_FAST : 1.0f;
    // the input DC blocker starts on the first sample, so the ADC's offset isn't a step into the
    // clippers
    if (!dsp.started) {
        dsp.dcInputPrevious = -s24_to_float(in[0]);
        dsp.dcOutputPrevious = 0.0f;
    }
    dsp.started = true;

    // start-up mute then fade in, as a ramp across the block. squared, so it comes in gently
    float fadeFrom = dsp.startFade;
    float fadeTo = clampf(((float)(dsp.startSamples + FRAMES) * (1000.0f / SAMPLE_SPEED) - DSP_START_MUTE_MS) / DSP_START_FADE_MS, 0.0f, 1.0f);
    fadeTo *= fadeTo;
    dsp.startFade = fadeTo;
    if (dsp.startSamples < 0x7FFFFFFFu) dsp.startSamples += FRAMES;
    float fadeStep = (fadeTo - fadeFrom) * (1.0f / (float)FRAMES);
    float fade = fadeFrom;

    // drive ------
    ramp_to(&dsp.overdriveGain,   OVERDRIVE_GAIN_MIN * powf(OVERDRIVE_GAIN_MAX / OVERDRIVE_GAIN_MIN, configOverdriveDrive()), smoothFast);
    ramp_to(&dsp.overdriveLevel,  OVERDRIVE_LEVEL_MAX * configOverdriveLevel(), smoothFast);
    ramp_to(&dsp.overdriveMix,    configOverdriveMix(), smoothFast);
    dsp.overdriveTone += smoothFast * (configOverdriveTone() - dsp.overdriveTone);
    float overdriveToneCoeff = ONEPOLE_COEFF(OVERDRIVE_TONE_MIN_HZ * powf(OVERDRIVE_TONE_RATIO, dsp.overdriveTone));

    // fuzz ------
    // character, warm to harsh: bias and the second stage's share move linearly, the low passes
    // evenly in octaves
    if (smoothFast == 1.0f) dsp.fuzzCharacter = configFuzzCharacter();
    dsp.fuzzCharacter += smoothFast * (configFuzzCharacter() - dsp.fuzzCharacter);
    float character   = dsp.fuzzCharacter;
    float secondShare = FUZZ_SECOND_SHARE_WARM + (FUZZ_SECOND_SHARE_HARSH - FUZZ_SECOND_SHARE_WARM) * character;
    dsp.fuzzBias            = FUZZ_BIAS_WARM + (FUZZ_BIAS_HARSH - FUZZ_BIAS_WARM) * character;
    dsp.fuzzPreLowCoeff     = ONEPOLE_COEFF(FUZZ_PRE_LOWPASS_WARM_HZ * powf(FUZZ_PRE_LOWPASS_HARSH_HZ / FUZZ_PRE_LOWPASS_WARM_HZ, character));
    dsp.fuzzInterstageCoeff = ONEPOLE_COEFF_2X(FUZZ_INTERSTAGE_WARM_HZ * powf(FUZZ_INTERSTAGE_HARSH_HZ / FUZZ_INTERSTAGE_WARM_HZ, character));
    dsp.fuzzLowCoeff        = ONEPOLE_COEFF(FUZZ_LOWPASS_WARM_HZ * powf(FUZZ_LOWPASS_HARSH_HZ / FUZZ_LOWPASS_WARM_HZ, character));
    // the fuzz gain is split between the stages: secondShare of it, in dB, goes to the second
    float fuzzTotalGain  = FUZZ_GAIN_MIN * powf(FUZZ_GAIN_MAX / FUZZ_GAIN_MIN, configFuzzGain());
    float fuzzSecondGain = powf(fuzzTotalGain, secondShare);
    ramp_to(&dsp.fuzzGain,       fuzzTotalGain / fuzzSecondGain, smoothFast);
    ramp_to(&dsp.fuzzSecondGain, fuzzSecondGain, smoothFast);
    ramp_to(&dsp.fuzzLevel, FUZZ_LEVEL_MAX * configFuzzLevel(), smoothFast);
    ramp_to(&dsp.fuzzMix,   configFuzzMix(), smoothFast);
    dsp.fuzzTone += smoothFast * (configFuzzTone() - dsp.fuzzTone);
    dsp.fuzzAmount += smoothFast * (configFuzzGain() - dsp.fuzzAmount);
    dsp.fuzzHighpassCoeff = ONEPOLE_COEFF(FUZZ_HIGHPASS_MIN_HZ + (FUZZ_HIGHPASS_MAX_HZ - FUZZ_HIGHPASS_MIN_HZ) * dsp.fuzzAmount);
    dsp.fuzzCouplingCoeff = ONEPOLE_COEFF_2X(FUZZ_COUPLING_MIN_HZ + (FUZZ_COUPLING_MAX_HZ - FUZZ_COUPLING_MIN_HZ) * dsp.fuzzAmount);
    dsp.fuzzShelfCut      = FUZZ_SHELF_CUT_MAX * dsp.fuzzAmount;
    float fuzzToneCoeff = ONEPOLE_COEFF(FUZZ_TONE_MIN_HZ * powf(FUZZ_TONE_RATIO, dsp.fuzzTone));
    // the noise estimate starts high and falls to the real floor, it only creeps upwards
    if (smoothFast == 1.0f) dsp.sustainNoise = FUZZ_SUSTAIN_NOISE_MAX;
    dsp.sustainMax += smoothFast * (1.0f + (FUZZ_SUSTAIN_GAIN_MAX - 1.0f) * configFuzzSustain() - dsp.sustainMax);
    // each clipper is skipped when its share of the output is under 0.1% for the whole block,
    // so full fuzz doesn't also pay for the overdrive, and the overdrive range for the fuzz
    bool overdriveHidden = dsp.fuzzMix.value > 0.999f && dsp.fuzzMix.smoothed > 0.999f;
    bool fuzzSilent      = dsp.fuzzMix.value < 0.001f && dsp.fuzzMix.smoothed < 0.001f;

    // tracking compressor ------
    ramp_to(&dsp.trackingAmount, configTrackingCompressor(), smoothFast);
    ramp_to(&dsp.followAmount,   configDriveFollow(), smoothFast);
    // the follower gain holds under DRIVE_FOLLOW_HOLD_RATIO of the recent peak, or DRIVE_FOLLOW_HOLD_LEVEL
    dsp.followHoldLevel = fmaxf(DRIVE_FOLLOW_HOLD_LEVEL, DRIVE_FOLLOW_HOLD_RATIO * dsp.trackingReference);
    if (smoothFast == 1.0f) dsp.followGain = 1.0f;
    dsp.followAttackCoeff = TIME_COEFF(DRIVE_FOLLOW_ATTACK_MS + (DRIVE_FOLLOW_ATTACK_DRIVE_MS - DRIVE_FOLLOW_ATTACK_MS) * configDriveFollow()
                                     + (DRIVE_FOLLOW_ATTACK_FUZZ_MS - DRIVE_FOLLOW_ATTACK_DRIVE_MS) * configDriveFollowAttack());
    ramp_to(&dsp.driveOutputGain, powf(DRIVE_OUTPUT_GAIN_MAX, 2.0f * configDriveOutputGain() - 1.0f), smoothFast);
    // the reference follows each peak and then falls at a steady TRACKING_COMPRESSOR_REFERENCE_FALL_DB,
    // with no hold to run out, so a note's sustain doesn't drop away part way through. the threshold
    // is a fixed fraction of it, so the gain reduction is the same at any playing level; makeup
    // brings the peak back to unity, so everything quieter is lifted
    {
        // towards the top of the fuzz the compression gets heavier for more sustain: higher ratio,
        // deeper threshold, slower falling reference
        float top = configTrackingCompressorTop();
        float ratio = TRACKING_COMPRESSOR_RATIO + (TRACKING_COMPRESSOR_RATIO_TOP - TRACKING_COMPRESSOR_RATIO) * top;
        float depth = TRACKING_COMPRESSOR_THRESHOLD * powf(TRACKING_COMPRESSOR_THRESHOLD_TOP / TRACKING_COMPRESSOR_THRESHOLD, top);
        float fallDb = TRACKING_COMPRESSOR_REFERENCE_FALL_DB + (TRACKING_COMPRESSOR_REFERENCE_FALL_TOP_DB - TRACKING_COMPRESSOR_REFERENCE_FALL_DB) * top;
        dsp.trackingSlope = 1.0f / ratio - 1.0f;
        // peaks raise it per sample in tracking_compressor; here it only falls
        dsp.trackingReference = fmaxf(dsp.trackingReference * powf(10.0f, -fallDb * (float)FRAMES / (20.0f * SAMPLE_SPEED)), 1e-6f);
        // into the fuzz, the peak is set to FUZZ_INPUT_LEVEL whatever the guitar volume, so the
        // fuzz clips the same. the follower after the fuzz still follows the level before this
        ramp_to(&dsp.fuzzInputGain, clampf(FUZZ_INPUT_LEVEL / fmaxf(dsp.trackingReference, 1e-6f), FUZZ_INPUT_GAIN_MIN, FUZZ_INPUT_GAIN_MAX), smoothFast);
        dsp.trackingDepth     = depth;
        dsp.trackingThreshold = depth * dsp.trackingReference;
        dsp.trackingMakeup    = powf(depth, dsp.trackingSlope);
    }

    // delay ------
    // the time comes from the tap tempo button. with no tempo set the repeats fade out and nothing
    // more goes in; the time stays where it was so the last repeats don't bend
    float tapMs = configDelayTapMs();
    bool delaySet = tapMs > 0.0f;
    if (delaySet || smoothSlow == 1.0f) {
        float delayTarget = clampf(tapMs * (SAMPLE_SPEED / 1000.0f), DELAY_MIN_SAMPLES, DELAY_MAX_SAMPLES);
        // wow: the delay time wobbles with the chorus LFO, like a worn tape machine
        delayTarget += DELAY_WOW_MAX * configDelayWow() * sinf(2.0f * PI_F * dsp.lfoPhase);
        // ping-pong reads at twice the delay time
        if (mode == STEREO_PINGPONG) delayTarget = fminf(delayTarget, 0.5f * DELAY_MAX_SAMPLES);
        ramp_to(&dsp.delayTime, delayTarget, smoothSlow);
    } else {
        ramp_to(&dsp.delayTime, dsp.delayTime.smoothed, 1.0f);
    }
    ramp_to(&dsp.delayFeedback,   DELAY_MAX_FEEDBACK * configDelaySustain(), smoothFast);
    ramp_to(&dsp.delaySend,       delaySet ? configDelayStrength() : 0.0f, smoothFast);
    ramp_to(&dsp.delayMix,        delaySet ? configDelayMix() : 0.0f, smoothFast);
    dsp.delayTone += smoothFast * (configDelayTone() - dsp.delayTone);
    dsp.panStep   += smoothFast * (PAN_STEP_MAX * configPanSpeed() - dsp.panStep);
    float delayToneCoeff = ONEPOLE_COEFF(DELAY_TONE_MIN_HZ * powf(DELAY_TONE_RATIO, dsp.delayTone));

    // chorus ------
    ramp_to(&dsp.chorusMix,       configChorusMix(), smoothFast);
    ramp_to(&dsp.chorusCrossfeed, CHORUS_CROSSFEED_MAX * configChorusFeedbackStrength(), smoothFast);
    // the centre delay moves at a capped rate: a gliding delay bends the pitch, so this keeps
    // knob moves and pot noise from being heard as pitch changes
    float centreTarget = CHORUS_DELAY_MIN + (CHORUS_DELAY_MAX - CHORUS_DELAY_MIN) * configChorusDelay();
    float centreStep   = CHORUS_CENTRE_GLIDE * (float)FRAMES;
    // smoothSlow is 1 only on the first block, which jumps straight to the knob
    dsp.chorusCentre = (smoothSlow < 1.0f) ? dsp.chorusCentre + clampf(centreTarget - dsp.chorusCentre, -centreStep, centreStep) : centreTarget;
    // slow, like the centre delay: a quickly changing depth bends the pitch
    dsp.chorusDepth  += smoothSlow * (configChorusModulationScale() - dsp.chorusDepth);
    dsp.chorusRate   += smoothFast * (CHORUS_RATE_MIN * powf(CHORUS_RATE_MAX / CHORUS_RATE_MIN, configChorusModulationSpeed()) - dsp.chorusRate);
    // chorus LFO: updated per block, channels 90 degrees apart for stereo spread
    dsp.lfoPhase += dsp.chorusRate * ((float)FRAMES / SAMPLE_SPEED);
    if (dsp.lfoPhase >= 1.0f) dsp.lfoPhase -= 1.0f;
    float depthSamples = dsp.chorusDepth * CHORUS_DEPTH_MAX;
    float lfoAngle     = 2.0f * PI_F * dsp.lfoPhase;
    ramp_to(&dsp.chorusDelayLeft,  dsp.chorusCentre + depthSamples * sinf(lfoAngle), 1.0f);
    ramp_to(&dsp.chorusDelayRight, dsp.chorusCentre + depthSamples * sinf(lfoAngle + 0.5f * PI_F), 1.0f);

    // flanger ------
    ramp_to(&dsp.flangerMix,      configFlangerMix(), smoothFast);
    ramp_to(&dsp.flangerFeedback, FLANGER_FEEDBACK_MAX * configFlangerFeedback(), smoothFast);
    // slow, like the chorus depth: a quickly changing sweep bends the pitch
    dsp.flangerDepth += smoothSlow * (configFlangerDepth() - dsp.flangerDepth);
    dsp.flangerRate  += smoothFast * (FLANGER_RATE_MIN * powf(FLANGER_RATE_MAX / FLANGER_RATE_MIN, configFlangerSpeed()) - dsp.flangerRate);
    dsp.flangerLfoPhase += dsp.flangerRate * ((float)FRAMES / SAMPLE_SPEED);
    if (dsp.flangerLfoPhase >= 1.0f) dsp.flangerLfoPhase -= 1.0f;
    // the sweep rises and falls between the shortest delay and the depth. the right side runs a
    // quarter cycle behind for width, in step with the left in mono so the notches don't smear
    float flangerAngle = 2.0f * PI_F * dsp.flangerLfoPhase;
    float flangerSweep = dsp.flangerDepth * (FLANGER_DELAY_MAX - FLANGER_DELAY_MIN);
    float flangerRightAngle = (mode == STEREO_DISABLED) ? flangerAngle : flangerAngle + 0.5f * PI_F;
    ramp_to(&dsp.flangerDelayLeft,  FLANGER_DELAY_MIN + flangerSweep * (0.5f - 0.5f * cosf(flangerAngle)), 1.0f);
    ramp_to(&dsp.flangerDelayRight, FLANGER_DELAY_MIN + flangerSweep * (0.5f - 0.5f * cosf(flangerRightAngle)), 1.0f);
    bool flangerOff = dsp.flangerMix.value < 0.0005f && dsp.flangerMix.smoothed < 0.0005f;
    // like the flanger, the delay, chorus and reverb are skipped while they add nothing, which keeps
    // the time left for the clippers, at their dearest over the overdrive to fuzz crossfade
    bool delayOff  = dsp.delayMix.value < 0.0005f && dsp.delayMix.smoothed < 0.0005f && dsp.delaySend.smoothed < 0.0005f;
    bool chorusOff = dsp.chorusMix.value < 0.0005f && dsp.chorusMix.smoothed < 0.0005f;

    // reverb ------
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
    dsp.reverbTone      += smoothFast * (configReverbTone() - dsp.reverbTone);
    dsp.reverbDiffusion += smoothFast * (configReverbDiffusion() - dsp.reverbDiffusion);
    float reverbDampCoeff = ONEPOLE_COEFF(REVERB_TONE_MIN_HZ * powf(REVERB_TONE_RATIO, dsp.reverbTone));
    float reverbDiffuserGain = REVERB_DIFFUSER_GAIN * dsp.reverbDiffusion;
    bool reverbOff = dsp.reverbMix.value < 0.0005f && dsp.reverbMix.smoothed < 0.0005f;
    // a skipped stage's lines are cleared once as it goes off, so it starts clean when it comes back
    // instead of replaying what was frozen in them
    if (reverbOff && !dsp.reverbWasOff) {
        memset(reverbLines, 0, sizeof reverbLines);
        memset(reverbDiffusers, 0, sizeof reverbDiffusers);
        memset(dsp.reverbDamping, 0, sizeof dsp.reverbDamping);
        memset(dsp.reverbAllpass, 0, sizeof dsp.reverbAllpass);
    }
    if (chorusOff && !dsp.chorusWasOff) {
        memset(chorusLineLeft, 0, sizeof chorusLineLeft);
        memset(chorusLineRight, 0, sizeof chorusLineRight);
    }
    if (flangerOff && !dsp.flangerWasOff) {
        memset(flangerLineLeft, 0, sizeof flangerLineLeft);
        memset(flangerLineRight, 0, sizeof flangerLineRight);
        dsp.flangerDampLeft = dsp.flangerDampRight = 0.0f;
    }
    dsp.reverbWasOff  = reverbOff;
    dsp.chorusWasOff  = chorusOff;
    dsp.flangerWasOff = flangerOff;

    // output ------
    ramp_to(&dsp.masterMix,  configMasterMix(), smoothFast);
    dsp.outputTone += smoothFast * (configOutputTone() - dsp.outputTone);
    float tiltHighGain = powf(OUTPUT_TILT_MAX, 2.0f * dsp.outputTone - 1.0f);
    float tiltLowGain  = 1.0f / tiltHighGain;

    for (int i = 0; i < FRAMES; i++) {
        float overdriveGain    = ramp_next(&dsp.overdriveGain);
        float overdriveLevel   = ramp_next(&dsp.overdriveLevel);
        float overdriveMix     = ramp_next(&dsp.overdriveMix);
        float fuzzGain         = ramp_next(&dsp.fuzzGain);
        float fuzzSecondGain   = ramp_next(&dsp.fuzzSecondGain);
        float fuzzLevel        = ramp_next(&dsp.fuzzLevel);
        float fuzzMix          = ramp_next(&dsp.fuzzMix);
        float trackingAmount   = ramp_next(&dsp.trackingAmount);
        float followAmount     = ramp_next(&dsp.followAmount);
        float fuzzInputGain    = ramp_next(&dsp.fuzzInputGain);
        float driveOutputGain  = ramp_next(&dsp.driveOutputGain);
        float delayTime        = ramp_next(&dsp.delayTime);
        float delayFeedback    = ramp_next(&dsp.delayFeedback);
        float delaySend        = ramp_next(&dsp.delaySend);
        float delayMix         = ramp_next(&dsp.delayMix);
        float chorusMix        = ramp_next(&dsp.chorusMix);
        float chorusCrossfeed  = ramp_next(&dsp.chorusCrossfeed);
        float chorusDelayLeft  = ramp_next(&dsp.chorusDelayLeft);
        float chorusDelayRight = ramp_next(&dsp.chorusDelayRight);
        float flangerMix       = ramp_next(&dsp.flangerMix);
        float flangerFeedback  = ramp_next(&dsp.flangerFeedback);
        float flangerDelayLeft = ramp_next(&dsp.flangerDelayLeft);
        float flangerDelayRight = ramp_next(&dsp.flangerDelayRight);
        float reverbFeedback   = ramp_next(&dsp.reverbFeedback);
        float reverbMix        = ramp_next(&dsp.reverbMix);
        float reverbSize       = ramp_next(&dsp.reverbSize);
        float masterMix        = ramp_next(&dsp.masterMix);

        // IN1L single-ended inverts the signal. DC must not build up in the feedback
        float raw = -s24_to_float(in[i * SLOTS]);
        float input = raw - dsp.dcInputPrevious + DC_BLOCK_POLE * dsp.dcOutputPrevious;
        dsp.dcInputPrevious = raw;
        dsp.dcOutputPrevious = input;
        float clipperInput = input;

        // tracking compressor, into the fuzz. it runs even while the fuzz is skipped, so its
        // threshold stays current, and it is the level the drive follower holds the output to
#if TRACKING_COMPRESSOR_ENABLE
        float fuzzInput = tracking_compressor(clipperInput, trackingAmount);
#else
        float fuzzInput = clipperInput;
#endif

        // delay the dry and compressed paths by the clippers' oversampling latency
        uint32_t alignedRead = (dsp.alignedIndex + 1u == OVERSAMPLE_LATENCY + 1u) ? 0u : dsp.alignedIndex + 1u;
        dsp.alignedDry[dsp.alignedIndex] = input;
        dsp.alignedCompressed[dsp.alignedIndex] = fuzzInput;
        float dry = dsp.alignedDry[alignedRead];
        float compressed = dsp.alignedCompressed[alignedRead];
        input = dry;
        dsp.alignedIndex = alignedRead;

        // drive
        if (!overdriveHidden) {
            input += overdriveMix * (overdrive_process(clipperInput, overdriveGain, overdriveLevel, overdriveToneCoeff) - input);
        }
        // fuzz: takes the compressed input, not the overdrive output
        if (!fuzzSilent) {
#if FUZZ_SUSTAIN_ENABLE
            fuzzInput = fuzz_sustain(fuzzInput);
#endif
            input += fuzzMix * (fuzz_process(fuzzInputGain * fuzzInput, fuzzGain, fuzzSecondGain, fuzzLevel, fuzzToneCoeff) - input);
        }
#if DRIVE_FOLLOW_ENABLE
        // the clippers give the tone, the compressed input the loudness
        input = drive_follow(compressed, input, followAmount);
#else
        (void)compressed;
#endif
        // drive stage volume, so the drive pot doesn't change the level
        input *= driveOutputGain;

        // delay: mono in, stereo from here on
        float left = input, right = input;
        if (!delayOff) {
            delay_process(input, mode, delayTime, delayFeedback, delaySend, delayMix, delayToneCoeff, &left, &right);
        }

        // chorus
        if (!chorusOff) {
            chorus_process(&left, &right, mode, chorusMix, chorusCrossfeed, chorusDelayLeft, chorusDelayRight);
        }

        // flanger
        if (!flangerOff) {
            flanger_process(&left, &right, flangerMix, flangerFeedback, flangerDelayLeft, flangerDelayRight);
        }

        // reverb
        float reverbLeft = 0.0f, reverbRight = 0.0f;
        if (!reverbOff) {
            reverb_process(0.5f * (left + right), reverbFeedback, reverbDampCoeff, reverbDiffuserGain, reverbSize, &reverbLeft, &reverbRight);
        }
        if (mode == STEREO_DISABLED) {
            reverbLeft = reverbRight = 0.5f * (reverbLeft + reverbRight);
        }

        // output
        float finalLeft  = dry + masterMix * (left + reverbMix * reverbLeft - dry);
        float finalRight = dry + masterMix * (right + reverbMix * reverbRight - dry);
        finalLeft  = output_tilt(finalLeft, &dsp.outputLowLeft, tiltLowGain, tiltHighGain);
        finalRight = output_tilt(finalRight, &dsp.outputLowRight, tiltLowGain, tiltHighGain);
        fade += fadeStep;
        out[i * SLOTS + 0] = float_to_s24(fade * output_limit(finalLeft));
        out[i * SLOTS + 1] = float_to_s24(fade * output_limit(finalRight));
    }
}

void Effects_Fade_In(void)
{
    dsp.startSamples = 0u;
    dsp.startFade = 0.0f;
}
#endif // DSP_PASSTHROUGH
