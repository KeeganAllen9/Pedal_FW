#include "effects.h"
#include "ioState.h"
#include <string.h>
#include <math.h>

/// @brief inlined even at -Og, where plain inline is only a hint
#define ALWAYS_INLINE static inline __attribute__((always_inline))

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

// pots -------------------------------------------------------------

/// @brief pot 1 (PA3), "Comp": how hard the tracking compressor clamps, 0 = none, 1 = extreme, huge sustain
ALWAYS_INLINE float potComp(void) { return pots[0]; }

/// @brief pot 2 (PA4), "Tone": the drive's tone (0.5 = its neutral voicing) and the chorus's brightness;
/// over the very top (0.85 to 1) a treble boost on the output too
ALWAYS_INLINE float potTone(void) { return pots[1]; }

/// @brief pot 3 (PA5), "Mod / Delay", split in two around a neutral middle (nothing on over 0.48 to
/// 0.52, so pot noise there can't switch either on). either the modulation or the delay, not both
#define POT_SPLIT_DEADBAND 0.02f

/// @brief the modulation half: pot 3 over 0.52 to 1 reads as 0 to 1 here. a gentle chorus, deepening,
/// into a deep flanger at the top
ALWAYS_INLINE float potMod(void) { return rise(pots[2], 0.5f + POT_SPLIT_DEADBAND, 1.0f); }

/// @brief pot 4 (PB1), "Rate": speed of the Mod effect
ALWAYS_INLINE float potRate(void) { return pots[3]; }

/// @brief pot 5 (PA0), "Space": dry at 0, rising to a big echoey reverb
ALWAYS_INLINE float potSpace(void) { return pots[4]; }

/// @brief the delay half: pot 3 from 0.48 down to 0 reads as 0 to 1 here. how strong the delay is, at
/// the tap tempo or a slapback without one
ALWAYS_INLINE float potDelay(void) { return 1.0f - rise(pots[2], 0.0f, 0.5f - POT_SPLIT_DEADBAND); }

// pot 6 (PA6, pots[5]) and pot 7 (PB0, pots[6]) are free

// effect parameters -------------------------------------------------------------
// each config returns 0 to 1 (unless noted). the drive is fixed, always on; the pots set the rest

/// @brief overdrive gain into the clipping, 0 to 1 of OVERDRIVE_GAIN_MIN to _MAX (exponential): fixed
/// at 0.75, about 19x, a solid drive (what the old drive pot gave at 0.4)
ALWAYS_INLINE float configOverdriveDrive(void) { return 0.75f; }

/// @brief brightness after the clipping, 0 = dark, 1 = bright: the Tone pot, 0.5 = neutral voicing
ALWAYS_INLINE float configOverdriveTone(void) { return potTone(); }

/// @brief overdrive output level: falls as its gain rises, so it stays near the clean level
ALWAYS_INLINE float configOverdriveLevel(void) { return 0.084f + 1.196f * expf(-1.4f * rise(configOverdriveDrive(), 0.2f, 0.75f)); }

/// @brief dry to overdrive crossfade: always fully in
ALWAYS_INLINE float configOverdriveMix(void) { return 1.0f; }

/// @brief tracking compressor amount: the bottom of the Comp pot brings it in, 0 to 0.3
ALWAYS_INLINE float configTrackingCompressor(void) { return rise(potComp(), 0.0f, 0.3f); }

/// @brief heavier compression, 0 = TRACKING_COMPRESSOR_RATIO etc, 1 = the _TOP values (the extreme
/// clamp, huge sustain): over the rest of the Comp pot, 0.3 to 1
ALWAYS_INLINE float configTrackingCompressorTop(void) { return rise(potComp(), 0.3f, 1.0f); }

/// @brief compressor detector attack, 0 = TRACKING_COMPRESSOR_ATTACK_MS to 1 = _TOP_MS: faster over the
/// whole Comp pot, so the pick's burst shrinks as the compression grows
ALWAYS_INLINE float configTrackingCompressorAttack(void) { return potComp(); }

/// @brief drive follower after the clipper: always in, so the drive's loudness follows the
/// compressed input (the Comp pot sets how flat that is)
ALWAYS_INLINE float configDriveFollow(void) { return 1.0f; }

/// @brief drive follower attack, 0 = DRIVE_FOLLOW_ATTACK_DRIVE_MS, 1 = DRIVE_FOLLOW_ATTACK_SLOW_MS:
/// slower over the Comp pot, so it doesn't lift the pick's burst back up
ALWAYS_INLINE float configDriveFollowAttack(void) { return potComp(); }

/// @brief drive stage output volume, 0 = -18 dB, 0.5 = unity, 1 = +18 dB: takes off the 3.2 dB the
/// fixed drive adds, so it sits at the clean level
ALWAYS_INLINE float configDriveOutputGain(void) { return 0.5f - 3.2f / 36.12f; }

/// @brief how far the delay and reverb feedback loops are pushed into self-oscillation and
/// distortion, 0 to 1: off
ALWAYS_INLINE float configSpaceFeedbackDrive(void) { return 0.0f; }

/// @brief level sent into the delay line: unity, so a repeat at mix 1 is as loud as the dry
ALWAYS_INLINE float configDelayStrength(void) { return 1.0f; }

/// @brief the tap tempo in ms, 0 = none tapped. the reverb's bounce and the pan modes' jump follow it
ALWAYS_INLINE float configDelayTapMs(void) { return tapDelayMs; }

/// @brief time between repeats in ms: the tap tempo, or DELAY_DEFAULT_MS (a slapback) without one
ALWAYS_INLINE float configDelayTimeMs(void) { return (tapDelayMs > 0.0f) ? tapDelayMs : DELAY_DEFAULT_MS; }

/// @brief how much of each repeat feeds back, of DELAY_MAX_FEEDBACK: about one repeat (a slapback)
/// low on the Delay pot, more repeats over its top half
ALWAYS_INLINE float configDelaySustain(void)
{
    float sustain = 0.15f + 0.50f * rise(potDelay(), 0.4f, 1.0f);
    return sustain + (DELAY_FEEDBACK_DRIVEN / DELAY_MAX_FEEDBACK - sustain) * configSpaceFeedbackDrive();
}

/// @brief brightness of the repeats, 0 = dark, 1 = bright
ALWAYS_INLINE float configDelayTone(void) { return 0.50f; }

/// @brief level of the repeats, with the unity send: the first repeat 0.6 of the dry (-4 dB) by the middle
/// of the Delay pot, and as loud as the dry at the top
ALWAYS_INLINE float configDelayMix(void) { return 0.6f * rise(potDelay(), 0.0f, 0.5f) + 0.4f * rise(potDelay(), 0.5f, 1.0f); }

/// @brief tape-style wobble of the delay time: off, so each repeat is a clean copy (it blurred them)
ALWAYS_INLINE float configDelayWow(void) { return 0.0f; }

/// @brief delay ducking, 0 to 1 of DELAY_DUCK_DB: the repeats pushed down while you play, so the dry
/// stays clear, swelling back as the note dies. in over Delay 0.3 to 1
ALWAYS_INLINE float configDelayDuck(void) { return rise(potDelay(), 0.3f, 1.0f); }

/// @brief where the Mod pot sits in the chorus range, 0.5 = chorus off, 1 = deepest chorus. the
/// chorus configs below were tuned on a pot that ran the chorus over 0.5 to 1
ALWAYS_INLINE float configChorusPosition(void) { return 0.5f + 0.5f * rise(potMod(), 0.0f, 0.75f); }

/// @brief how washy the chorus is, 0 to 1: slower and deeper. off (the Rate pot sets the speed)
ALWAYS_INLINE float configChorusWash(void) { return 0.0f; }

/// @brief chorus LFO depth: subtle at first, deepening over the top half of the chorus range, to
/// about +/-1.5 ms of sweep (15% over the original 1.3)
ALWAYS_INLINE float configChorusModulationScale(void)
{
    return CHORUS_DEPTH_TRIM * (0.1f * rise(configChorusPosition(), 0.5f, 0.7f) + 0.153f * rise(configChorusPosition(), 0.7f, 1.0f)) * (1.0f + 0.8f * configChorusWash());
}

/// @brief chorus LFO rate, of CHORUS_RATE_MIN to _MAX (exponential): the Rate pot, about 0.31 Hz to
/// 4.5 Hz (1.2 Hz in the middle; the original range 15% wider), a little slower towards the deep end
/// so it stays smooth
ALWAYS_INLINE float configChorusModulationSpeed(void) { return 0.567f + 0.61f * (potRate() - 0.5f) - 0.2f * rise(configChorusPosition(), 0.7f, 1.0f) - 0.24f * configChorusWash(); }

/// @brief crossfeed between the chorus lines: light, and fading out towards the top, so nothing rings
/// on the feedback resonances: smooth rather than swirly
ALWAYS_INLINE float configChorusFeedbackStrength(void) { return 0.15f - 0.1f * rise(configChorusPosition(), 0.7f, 1.0f); }

/// @brief centre delay of the chorus lines: 7 ms, to 12 ms at the top. short, like a classic chorus
ALWAYS_INLINE float configChorusDelay(void) { return 0.036f + 0.09f * rise(configChorusPosition(), 0.6f, 1.0f); }

/// @brief chorus wet brightness, 0 = CHORUS_WET_DARK_HZ to 1 = CHORUS_WET_BRIGHT_HZ: the Tone pot (about
/// 4.2 kHz in the middle, where it was)
ALWAYS_INLINE float configChorusBrightness(void) { return potTone(); }

/// @brief treble boost on the output, 0 to 1 of OUTPUT_TREBLE_MAX: only at the very top of the Tone pot,
/// in over 0.85 to 1
ALWAYS_INLINE float configTreble(void) { return rise(potTone(), 0.85f, 1.0f); }

/// @brief chorus to flanger crossfade over Mod 0.75 to 0.9
ALWAYS_INLINE float configFlangerTakeover(void) { return rise(potMod(), 0.75f, 0.9f); }

/// @brief dry to chorus crossfade: light at first, easing up (power 1.5) to 0.4 by Mod 0.4, then mostly
/// wet over Mod 0.4 to 0.55, fading out as the flanger takes over
ALWAYS_INLINE float configChorusMix(void)
{
    float low = rise(potMod(), 0.0f, 0.4f);
    return (0.4f * low * sqrtf(low) + 0.20f * rise(configChorusPosition(), 0.7f, 1.0f)
            + 0.35f * rise(potMod(), 0.4f, 0.55f)) * (1.0f - configFlangerTakeover());
}

/// @brief envelope filter, 0 to 1: off. (it was on the Comp pot, in over 0.1 to 0.4: return
/// rise(potComp(), 0.1f, 0.4f) to bring it back)
ALWAYS_INLINE float configEnvelopeFilter(void) { return 0.0f; }

/// @brief how far the envelope filter closes on the pick, 0 = WARM_ATTACK_CLOSED_HZ, 1 = _BRIGHT_HZ:
/// follows the Tone pot, less muffled when brighter
ALWAYS_INLINE float configEnvelopeBrightness(void) { return potTone(); }

/// @brief swell, 0 to 1: with the reverb, in over Space 0.5 to 1. the picks fade in, and the
/// reverb after it follows
ALWAYS_INLINE float configSwell(void) { return rise(potSpace(), 0.5f, 1.0f); }

/// @brief flanger sweep depth, 0 to 1: deepens over the top of the Mod pot (0.9 to 1)
ALWAYS_INLINE float configFlangerDepth(void) { return 0.5f + 0.5f * rise(potMod(), 0.9f, 1.0f); }

/// @brief flanger LFO rate, 0 = FLANGER_RATE_MIN, 1 = FLANGER_RATE_MAX: the Rate pot
ALWAYS_INLINE float configFlangerSpeed(void) { return potRate(); }

/// @brief flanger feedback, 0 to 1 of FLANGER_FEEDBACK_MAX: sharper, more resonant over Mod 0.9 to 1
ALWAYS_INLINE float configFlangerFeedback(void) { return 0.5f + 0.5f * rise(potMod(), 0.9f, 1.0f); }

/// @brief dry to flanger mix: half and half gives the deepest notches
ALWAYS_INLINE float configFlangerMix(void) { return 0.5f * configFlangerTakeover(); }

/// @brief reverb amount over the Space pot, full by 0.8, on a curve (power 0.75) that comes in
/// quickly at the bottom, so the start of the pot isn't dead travel
ALWAYS_INLINE float reverbAmount(void)
{
    float amount = rise(potSpace(), 0.0f, 0.8f);
    return powf(amount, 0.75f);
}

/// @brief 80s plate, 0 to 1: low-ish on the Space pot, in over 0.08 to 0.18, full to 0.45, back to the
/// hall by 0.6. brighter, denser (shorter lines, more diffusion), longer than its level suggests, and
/// thin in the lows
ALWAYS_INLINE float configReverbPlate(void) { return rise(potSpace(), 0.08f, 0.18f) * (1.0f - rise(potSpace(), 0.45f, 0.6f)); }

/// @brief how long the reverb rings: with the plate, at least REVERB_PLATE_DECAY (about 2 s)
ALWAYS_INLINE float configReverbDecay(void) { return reverbAmount() + configReverbPlate() * fmaxf(0.0f, REVERB_PLATE_DECAY - reverbAmount()); }

/// @brief drift of the reverb line lengths, 0 to 1: comes in over the upper half of the Space pot
ALWAYS_INLINE float configReverbModulation(void) { return rise(potSpace(), 0.4f, 1.0f); }

/// @brief brightness of the reverb tail, 0 = dark, 1 = bright: brightest with the plate
ALWAYS_INLINE float configReverbTone(void) { return 0.8f + 0.2f * configReverbPlate(); }

/// @brief level of the reverb added to the output
ALWAYS_INLINE float configReverbMix(void) { return 0.8f * reverbAmount(); }

/// @brief reverb line lengths, 0 = normal, 1 = REVERB_SIZE_MAX_PERCENT of normal: grows over the top
/// of the Space pot, where it turns echoey
ALWAYS_INLINE float configReverbSize(void) { return rise(potSpace(), 0.85f, 1.0f) + REVERB_PLATE_SIZE * configReverbPlate(); }

/// @brief stereo bounce of the reverb return, 0 to 1 of REVERB_BOUNCE_DEPTH: in over Space 0.3 to 0.8
ALWAYS_INLINE float configReverbBounce(void) { return rise(potSpace(), 0.3f, 0.8f); }

/// @brief diffusion of the reverb input, 1 = full: thins as the size grows, so the bigger room's
/// reflections come through as distinct echoes
ALWAYS_INLINE float configReverbDiffusion(void)
{
    // driven, the diffusion drops further, so the wall rings on the lines' own metallic resonances
    // and the plate is denser still
    return (1.0f - 0.6f * fmaxf(0.0f, configReverbSize())) * (1.0f - 0.8f * configSpaceFeedbackDrive()) * (1.0f + REVERB_PLATE_DIFFUSION * configReverbPlate());
}

/// @brief pan modes: how far each repeat steps towards the side
ALWAYS_INLINE float configPanSpeed(void) { return 1.0f; }

/// @brief micro pitch shifter, dry to doubled: 0 = off (skipped), 1 = half dry, half shifted. not bound
/// to a pot yet
ALWAYS_INLINE float configPitchMix(void) { return 0.0f; }

/// @brief micro pitch shift in cents: the left side up by this, the right side down (mono: both
/// averaged). subtle doubling at 10 to 15
ALWAYS_INLINE float configPitchCents(void) { return 12.0f; }

/// @brief dry input to processed crossfade for the whole chain
ALWAYS_INLINE float configMasterMix(void) { return 1.0f; }

/// @brief feedback guard, 0 to 1: with a big reverb (Space from 0.6) or heavy compression (Comp from
/// 0.6, the compressor's lift is most of the loop gain), whichever is higher
ALWAYS_INLINE float configFeedbackGuard(void)
{
#if FEEDBACK_GUARD_ENABLE
    return fmaxf(rise(potSpace(), 0.6f, 1.0f), rise(potComp(), 0.6f, 1.0f));
#else
    return 0.0f;
#endif
}

/// @brief output tilt, 0 = dark, 0.5 = flat, 1 = bright
ALWAYS_INLINE float configOutputTone(void) { return 0.5f; }


// effects module -------------------------------------------------------------

/// @brief delay line audio
__attribute__((section(".delay_ram"), aligned(32))) static float delayLine[DELAY_LENGTH];
/// @brief feedback passes each delay sample has been through
__attribute__((section(".delay_ram"), aligned(32))) static uint8_t delayAge[DELAY_LENGTH];

static void reverb_clear_second(void);
static void pitch_clear(void);

void Init_Effects(void)
{
    // .delay_ram is NOLOAD, so start-up code does not clear it
    memset(delayLine, 0, sizeof delayLine);
    memset(delayAge, 0, sizeof delayAge);
    reverb_clear_second();
    pitch_clear();
}

#if DSP_PASSTHROUGH
void Effects_Fade_In(void) {}

DSP_FAST_CODE void dsp_block(const int32_t *in, int32_t *out)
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
// read every sample, so it sits in DTCM rather than flash
DSP_FAST_DATA static const float HALFBAND[HALFBAND_TAPS] = {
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
// the reverb tables are read every sample, so they sit in DTCM rather than flash
DSP_FAST_DATA static const float REVERB_LINE_LENGTHS[REVERB_LINE_COUNT] = { REVERB_LENGTH_0, REVERB_LENGTH_1, REVERB_LENGTH_2, REVERB_LENGTH_3 };
/// @brief samples kept for a line, enough for it at the largest size plus the interpolation
#define REVERB_ROOM(length) ((length) * REVERB_SIZE_MAX_PERCENT / 100u + 2u + REVERB_MODULATION_MAX_SAMPLES + 1u)
DSP_FAST_DATA static const uint32_t REVERB_LINE_ROOMS[REVERB_LINE_COUNT] = {
    REVERB_ROOM(REVERB_LENGTH_0), REVERB_ROOM(REVERB_LENGTH_1), REVERB_ROOM(REVERB_LENGTH_2), REVERB_ROOM(REVERB_LENGTH_3) };
/// @brief where each line starts in reverbLines
DSP_FAST_DATA static const uint32_t REVERB_LINE_STARTS[REVERB_LINE_COUNT] = {
    0u,
    REVERB_ROOM(REVERB_LENGTH_0),
    REVERB_ROOM(REVERB_LENGTH_0) + REVERB_ROOM(REVERB_LENGTH_1),
    REVERB_ROOM(REVERB_LENGTH_0) + REVERB_ROOM(REVERB_LENGTH_1) + REVERB_ROOM(REVERB_LENGTH_2) };
/// @brief reverb line audio, all four lines back to back
static float reverbLines[REVERB_ROOM(REVERB_LENGTH_0) + REVERB_ROOM(REVERB_LENGTH_1) + REVERB_ROOM(REVERB_LENGTH_2) + REVERB_ROOM(REVERB_LENGTH_3)];
/// @brief the second tank's lines, pan modes only: each pick goes to a fresh tank, so the last note's
/// tail keeps its place. in AXI SRAM next to the delay: DTCM has no room for another 50 KB
__attribute__((section(".delay_ram"), aligned(32))) static float reverbLinesSecond[sizeof reverbLines / sizeof reverbLines[0]];
/// .delay_ram is NOLOAD, so start-up code does not clear it
static void reverb_clear_second(void) { memset(reverbLinesSecond, 0, sizeof reverbLinesSecond); }
/// @brief micro pitch shifter line (the middle of the stereo signal), in DTCM (.bss): zero-wait, and kept
/// out of the D-cache the delay and second reverb tank share. cleared again in Init_Effects
static float pitchLine[PITCH_LENGTH];
static void pitch_clear(void) { memset(pitchLine, 0, sizeof pitchLine); }
/// @brief reverb diffuser audio
static float reverbDiffusers[REVERB_DIFFUSER_COUNT][REVERB_DIFFUSER_MAX];
DSP_FAST_DATA static const uint32_t REVERB_DIFFUSER_LENGTHS[REVERB_DIFFUSER_COUNT] = { 241u, REVERB_DIFFUSER_MAX };

/// @brief DSP state carried between blocks
/// @brief a reverb tank's state, apart from its lines
typedef struct {
    uint32_t lineIndex[REVERB_LINE_COUNT];
    float    damping[REVERB_LINE_COUNT];  ///< feedback low-pass states
    float    allpass[REVERB_LINE_COUNT];  ///< read interpolation states
} reverb_tank_t;
#define REVERB_TANK_COUNT 2

static struct {
    uint32_t delayWriteIndex;
    uint32_t chorusWriteIndex;
    uint32_t flangerWriteIndex;
    float    lfoPhase;          ///< chorus LFO, 0 to 1
    float    wowPhase;          ///< delay wow LFO, 0 to 1
    float    spaceDrive;        ///< smoothed configSpaceFeedbackDrive
    float    spaceClipInverse;  ///< 1 / the loop saturation level, set per block
    float    reverbModulationPhase[REVERB_LINE_COUNT];  ///< line drift LFOs, 0 to 1
    float    reverbModulationDepth;  ///< smoothed, samples
    float    chorusBrightness;  ///< smoothed configChorusBrightness
    float    treble;            ///< smoothed configTreble
    float    trebleLowLeft;     ///< output treble shelf low-pass states
    float    trebleLowRight;
    // feedback guard
    float    feedbackGuard;     ///< smoothed configFeedbackGuard
    float    feedbackDynamicDb; ///< extra cut while the region rings, dB
    float    feedbackLiftCutDb; ///< compressor lift taken away while a feedback tone takes over, dB
    float    howlPickPrevious;  ///< howl guard: dry level at the last block, for spotting picks
    float    howlSincePickMs;   ///< howl guard: time since the last pick
    float    howlDrySlow;       ///< howl guard: slow follower of the dry level, to tell decay from a hold
    float    howlCutDb;         ///< howl guard: compressor lift taken away, dB
    float    howlHoldMs;        ///< howl guard: how long the level has held without a break
    float    feedbackBandPower; ///< averaged detector band power, before the cut
    float    feedbackTotalPower;///< averaged output power, before the cut
    float    feedbackBlockBand; ///< sums over this block
    float    feedbackBlockTotal;
    float    feedbackDetect[2]; ///< detector band-pass state
    float    feedbackCut[2][2]; ///< peaking cut state, per channel
    float    feedbackB0, feedbackB1, feedbackB2, feedbackA1, feedbackA2;  ///< peaking cut, set per block
    float    flangerLfoPhase;   ///< 0 to 1
    float    flangerDampLeft;   ///< flanger feedback low-pass states
    float    flangerDampRight;
    bool     chorusWasOff;      ///< skipped last block, its lines already cleared
    bool     pitchWasOff;
    uint32_t pitchWriteIndex;
    float    pitchPhaseUp;      ///< micro pitch shifter: each side's read phase over the window, 0 to 1
    float    pitchPhaseDown;
    float    pitchStepUp;       ///< and its change per sample, set per block from the cents
    float    pitchStepDown;
    ramp_t   pitchMix;
    bool     flangerWasOff;
    bool     reverbWasOff;
    bool     feedbackCutWasOn;  ///< the feedback guard's cut ran last block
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


    // tracking compressor
    float    trackingDryFast;   ///< input level detector
    float    trackingReference; ///< recent peak input level, falling at TRACKING_COMPRESSOR_REFERENCE_FALL_DB
    float    trackingDepth;     ///< threshold as a fraction of the reference, set per block
    float    trackingThreshold; ///< depth times the reference, raised at once by each new peak
    float    trackingMakeup;    ///< gain under the threshold
    float    trackingSlope;     ///< 1 / ratio - 1, set per block
    float    trackingGainMax;   ///< most gain, set per block
    float    trackingGain;      ///< smoothed compressor gain
    float    trackingAttackCoeff; ///< detector attack, set per block: faster with heavier compression
    float    warmOpenness;      ///< warm attack: 0 closed (compressor holding the note down) to 1 open
    float    warmFirst;         ///< warm attack low-pass states
    float    warmSecond;
    float    thinFirst;         ///< envelope filter high-pass states (the low parts taken off)
    float    thinSecond;
    float    envelopeShelfLow;  ///< envelope filter high-shelf state
    float    envelopePickLow;   ///< envelope filter pick low-shelf state
    float    envelopeDryLevel;  ///< envelope filter makeup: level before the filter
    float    envelopeWetLevel;  ///< and after it
    float    swellFast;         ///< swell: instant-rising follower of the input level
    float    swellSlow;         ///< swell: slow-rising follower of the input level

    // drive follower
    float    followReference;   ///< compressed input level detector
    float    followWet;         ///< drive level detector
    float    followGain;        ///< smoothed gain on the drive
    float    followAttackCoeff; ///< gain rise, set per block
    float    followReferenceLow; ///< high-pass state on the reference
    float    followHoldLevel;   ///< under this the gain holds, set per block

    // dry path delayed to line up with the oversampled clippers
    float    alignedDry[OVERSAMPLE_LATENCY + 1u];
    float    alignedCompressed[OVERSAMPLE_LATENCY + 1u];
    uint32_t alignedIndex;

    uint32_t reverbDiffuserIndex[REVERB_DIFFUSER_COUNT];
    reverb_tank_t reverbTank[REVERB_TANK_COUNT];  ///< 0 in reverbLines, 1 (pan modes) in reverbLinesSecond
    uint32_t reverbActive;      ///< pan modes: the tank the input goes to; each pick switches
    float    reverbTankPeak[REVERB_TANK_COUNT]; ///< this block's output peak of each, to skip a silent one
    float    reverbTankLevel[REVERB_TANK_COUNT];///< and last block's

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
    ramp_t   reverbModulation[REVERB_LINE_COUNT];  ///< line drift, samples
    ramp_t   flangerMix;
    ramp_t   flangerFeedback;
    ramp_t   flangerDelayLeft;  ///< samples
    ramp_t   flangerDelayRight; ///< samples
    ramp_t   overdriveGain;
    ramp_t   overdriveLevel;
    ramp_t   overdriveMix;
    ramp_t   trackingAmount;    ///< tracking compressor blend, 0 = off
    ramp_t   followAmount;      ///< drive follower blend, 0 = off
    ramp_t   driveOutputGain;   ///< drive stage output volume
    ramp_t   reverbFeedback;
    ramp_t   reverbMix;
    ramp_t   reverbSize;        ///< line length multiple, 1 to REVERB_SIZE_MAX_PERCENT / 100
    ramp_t   reverbPan;         ///< reverb return pan, -1 left to 1 right, set per block
    float    reverbBouncePhase; ///< bounce LFO, 0 to 1
    float    reverbPickPrevious; ///< pan modes: dry level at the last block, for spotting picks
    float    reverbSincePickMs; ///< pan modes: time since the last pick
    float    reverbTankSinceMs[REVERB_TANK_COUNT]; ///< pan modes: time since each tank was given a pick
    float    reverbNear[REVERB_TANK_COUNT];   ///< pan modes: each tank's near side gain, 0 to 1
    float    reverbOrigin[REVERB_TANK_COUNT]; ///< pan modes: each tank's origin side gain, 0 to 1
    ramp_t   reverbNearGain[REVERB_TANK_COUNT]; ///< and their per-sample ramps
    ramp_t   reverbOriginGain[REVERB_TANK_COUNT];
    float    reverbSizeHeld;    ///< size config after the deadband
    float    reverbPlate;       ///< smoothed configReverbPlate
    float    reverbLowCut;      ///< plate input low-cut states (2-pole)
    float    reverbLowCutSecond;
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
DSP_FAST_CODE static inline float soft_clip_adaa(float *previous, float x)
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

    // clipping at 2x with ADAA, to keep aliasing down. offset by OVERDRIVE_BIAS, so the halves of the
    // wave clip differently (even harmonics, like a single transistor); the high pass after takes the
    // offset back out
    float up[2];
    upsample_2x(&dsp.overdriveUp, gain * boosted, &up[0], &up[1]);
    up[0] = soft_clip_adaa(&dsp.overdriveClipPrevious, up[0] + OVERDRIVE_BIAS);
    up[1] = soft_clip_adaa(&dsp.overdriveClipPrevious, up[1] + OVERDRIVE_BIAS);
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

/// @brief compressor before the drive. a plain compressor, except the threshold: it is
/// TRACKING_COMPRESSOR_THRESHOLD times the recent peak input (following each peak, then falling at a
/// steady TRACKING_COMPRESSOR_REFERENCE_FALL_DB), so loud and soft playing are
/// compressed by the same dB. makeup puts the loudest input at unity, so quieter playing and the
/// decay of each note are pushed harder into the drive, for sustain
static inline float tracking_compressor(float input, float amount)
{
    float magnitude = fabsf(input);
    dsp.trackingDryFast += ((magnitude > dsp.trackingDryFast) ? dsp.trackingAttackCoeff : TIME_COEFF(TRACKING_COMPRESSOR_RELEASE_MS))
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
    // the lift fades out as the dry input sinks towards the noise floor, so notes keep their sustain
    // but the noise between them isn't raised: TRACKING_COMPRESSOR_LIFT_FADE dB less lift per dB under
    // TRACKING_COMPRESSOR_LIFT_FLOOR
    float gainMax = dsp.trackingGainMax;
    if (dsp.trackingDryFast < TRACKING_COMPRESSOR_LIFT_FLOOR) {
        float under = fast_log2(TRACKING_COMPRESSOR_LIFT_FLOOR / fmaxf(dsp.trackingDryFast, 1e-9f));
        gainMax = fmaxf(1.0f, gainMax * fast_exp2(-TRACKING_COMPRESSOR_LIFT_FADE * under));
    }
    gain = clampf(gain, TRACKING_COMPRESSOR_GAIN_MIN, gainMax);
    if (gain < dsp.trackingGain) dsp.trackingGain = gain;
    else dsp.trackingGain += TIME_COEFF(TRACKING_COMPRESSOR_SMOOTH_MS) * (gain - dsp.trackingGain);
    return input + amount * (dsp.trackingGain - 1.0f) * input;
}

/// @brief drive follower: rescales the drive so its level follows the compressed input
/// (times DRIVE_FOLLOW_LEVEL). the clippers give the tone, the compressor the loudness, so harder
/// playing comes out louder even through the saturated drive, with the compressor's sustain kept.
/// its gain rises slowly (slower with heavier compression), so notes come in without the pick's burst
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

/// @brief saturation in the delay and reverb feedback loops: level times soft_clip(x / level).
/// level 0 = off, the loop stays linear. no dead zone: trimmed every pass, it piled up into a
/// bitcrushed stair-step on the later repeats
static inline float loop_saturate(float x, float level)
{
    if (level <= 0.0f) return x;
    return level * soft_clip(x * dsp.spaceClipInverse);
}

/// @brief one read of the micro pitch shifter: two taps over the window at phase and phase + 1/2,
/// triangular crossfade, linear interpolation. the phase moves by step each sample
static inline float pitch_read(float *phase, float step)
{
    float p = *phase + step;
    p -= floorf(p);
    *phase = p;
    float q = p + 0.5f;
    if (q >= 1.0f) q -= 1.0f;
    float out = 0.0f;
    for (int t = 0; t < 2; t++) {
        float ph = (t == 0) ? p : q;
        float delay = (float)PITCH_MIN_DELAY + (float)PITCH_WINDOW * ph;
        float position = (float)dsp.pitchWriteIndex - delay;
        if (position < 0.0f) position += (float)PITCH_LENGTH;
        uint32_t below = (uint32_t)position;
        float fraction = position - (float)below;
        below &= PITCH_LENGTH - 1u;
        uint32_t above = (below + 1u) & (PITCH_LENGTH - 1u);
        float sample = pitchLine[below] + fraction * (pitchLine[above] - pitchLine[below]);
        // 0 at the window's ends, where the tap jumps, 1 in the middle
        float weight = 1.0f - fabsf(2.0f * ph - 1.0f);
        out += weight * sample;
    }
    return out;
}

/// @brief one stereo sample of the micro pitch shifter: the middle of the signal into the line, the left
/// read shifted up, the right down. mono: the two averaged
static inline void pitch_process(float *left, float *right, stereo_state_t mode, float mix)
{
    pitchLine[dsp.pitchWriteIndex] = 0.5f * (*left + *right);
    float up   = pitch_read(&dsp.pitchPhaseUp, dsp.pitchStepUp);
    float down = pitch_read(&dsp.pitchPhaseDown, dsp.pitchStepDown);
    dsp.pitchWriteIndex = (dsp.pitchWriteIndex + 1u) & (PITCH_LENGTH - 1u);
    if (mode == STEREO_DISABLED) up = down = 0.5f * (up + down);
    // half dry, half shifted at mix 1
    *left  += 0.5f * mix * (up - *left);
    *right += 0.5f * mix * (down - *right);
}

/// @brief one stereo sample of chorus: two lines, each feeding the other, each fed by its own side
static inline void chorus_process(float *left, float *right, stereo_state_t mode, float mix, float crossfeed,
                                  float delayLeft, float delayRight, float wetCoeff)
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
    dsp.chorusWetLeft        += wetCoeff * (chorusLeft - dsp.chorusWetLeft);
    dsp.chorusWetRight       += wetCoeff * (chorusRight - dsp.chorusWetRight);
    dsp.chorusWetSecondLeft  += wetCoeff * (dsp.chorusWetLeft - dsp.chorusWetSecondLeft);
    dsp.chorusWetSecondRight += wetCoeff * (dsp.chorusWetRight - dsp.chorusWetSecondRight);
    dsp.chorusWetLowLeft     += ONEPOLE_COEFF(CHORUS_WET_HIGHPASS_HZ) * (dsp.chorusWetSecondLeft - dsp.chorusWetLowLeft);
    dsp.chorusWetLowRight    += ONEPOLE_COEFF(CHORUS_WET_HIGHPASS_HZ) * (dsp.chorusWetSecondRight - dsp.chorusWetLowRight);
    chorusLeft  = dsp.chorusWetSecondLeft - dsp.chorusWetLowLeft;
    chorusRight = dsp.chorusWetSecondRight - dsp.chorusWetLowRight;
    // stereo: the difference between the sides' wet is widened by CHORUS_STEREO_WIDTH, so the sweep
    // moves across the speakers; their sum is untouched, so it folds to mono exactly as before
    if (mode != STEREO_DISABLED) {
        float wetMid  = 0.5f * (chorusLeft + chorusRight);
        float wetSide = 0.5f * CHORUS_STEREO_WIDTH * (chorusLeft - chorusRight);
        chorusLeft  = wetMid + wetSide;
        chorusRight = wetMid - wetSide;
    }
    *left  += mix * (chorusLeft - *left);
    *right += mix * (chorusRight - *right);
}

/// @brief one stereo sample of delay, after the chorus: the line takes the middle of the two sides
/// and the repeats are added to each. ping-pong feeds back from the long tap so repeats land
/// L, R, L, R; the pan modes fade the far side as repeats age
static inline void delay_process(float *left, float *right, stereo_state_t mode, float delayTime, float feedback,
                                 float send, float mix, float toneCoeff, float clipLevel)
{
    float input = 0.5f * (*left + *right);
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
    // driven, the feedback runs past unity and the saturation holds the repeats at its level
    float feedbackSample = loop_saturate(feedback * dsp.feedbackLowpass, clipLevel);
    float delayInput     = send * input;

    // age of the new sample: magnitude-weighted mean of dry (0) and repeat (its age + 1)
    float magnitudeSum = fabsf(delayInput) + fabsf(feedbackSample);
    float writeAge = (magnitudeSum > 1e-9f) ? fabsf(feedbackSample) * (feedbackAge + 1.0f) / magnitudeSum : 0.0f;
    writeAge += 0.5f;
    delayLine[dsp.delayWriteIndex] = delayInput + feedbackSample;
    delayAge[dsp.delayWriteIndex]  = (uint8_t)(writeAge > 255.0f ? 255.0f : writeAge);
    dsp.delayWriteIndex = (dsp.delayWriteIndex + 1u == DELAY_LENGTH) ? 0u : dsp.delayWriteIndex + 1u;

    // pan modes: near side stays at unity, far side fades as the repeat ages, from the first repeat
    // (age 0) on: centred, the loudest repeat gave the ear nothing to place
    float farGain     = 1.0f - clampf((ageShort + 1.0f) * dsp.panStep, 0.0f, 1.0f);
    float repeatLeft  = (mode == STEREO_PANRIGHT) ? farGain * tapShort : tapShort;
    float repeatRight = (mode == STEREO_PINGPONG) ? tapLong
                      : (mode == STEREO_PANLEFT)  ? farGain * tapShort : tapShort;

    *left  += mix * repeatLeft;
    *right += mix * repeatRight;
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

/// @brief one sample of the reverb's input: two allpass diffusers. shared by both tanks
static inline float reverb_diffuse(float input, float diffuserGain)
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
    return diffused;
}

/// @brief one sample of a reverb tank: four feedback lines mixed into each other (feedback delay
/// network). returns a separate tail for each side
static inline void reverb_tank(float *lines, reverb_tank_t *tank, float diffused, float inputSide, float feedback, float dampCoeff,
                               float size, const float *modulation, float clipLevel, float *left, float *right)
{
    float tap[REVERB_LINE_COUNT];
    // each line is read its length times size back from the write. between samples it uses allpass
    // interpolation: linear interpolation would dull the tail on every pass and shorten it. the
    // fraction is kept in 0.1 to 1.1, where the allpass is well behaved; at size 1 it is exactly 1
    for (int k = 0; k < REVERB_LINE_COUNT; k++) {
        const float *line = &lines[REVERB_LINE_STARTS[k]];
        // each line's length drifts slowly at its own rate, so the tail shimmers
        float delay = REVERB_LINE_LENGTHS[k] * size + modulation[k];
        uint32_t whole = (uint32_t)(delay - 0.1f);
        float fraction = delay - (float)whole;
        float allpassCoeff = (1.0f - fraction) / (1.0f + fraction);
        uint32_t room = REVERB_LINE_ROOMS[k];
        uint32_t newer = tank->lineIndex[k] + room - whole;
        if (newer >= room) newer -= room;
        uint32_t older = (newer == 0u) ? room - 1u : newer - 1u;
        tap[k] = allpassCoeff * (line[newer] - tank->allpass[k]) + line[older];
        tank->allpass[k] = tap[k];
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
        uint32_t index = tank->lineIndex[k];
        tank->damping[k] += dampCoeff * (mixed[k] - tank->damping[k]);
        // driven, the feedback runs past unity and the saturation holds the tail at its level
        // the input's left-right difference goes straight into the lines, added on those the left output
        // reads (0, 2) and taken off on the right's (1, 3), so the first reflections come back on the
        // side the sound came from
        float sideIn = (k & 1) ? -inputSide : inputSide;
        lines[REVERB_LINE_STARTS[k] + index] = ((k < 2) ? diffused : -diffused) + sideIn
                                               + loop_saturate(feedback * tank->damping[k], clipLevel);
        tank->lineIndex[k] = (index + 1u == REVERB_LINE_ROOMS[k]) ? 0u : index + 1u;
    }

    *left  = tap[0] + tap[2];
    *right = tap[1] + tap[3];
}

/// @brief feedback guard detector: band-pass at FEEDBACK_CUT_HZ (Q FEEDBACK_DETECT_Q, 0 dB peak), one sample
static inline float feedback_detect(float x)
{
    const float w0 = 2.0f * PI_F * FEEDBACK_CUT_HZ / SAMPLE_SPEED;
    const float alpha = sinf(w0) / (2.0f * FEEDBACK_DETECT_Q);
    const float a0Inverse = 1.0f / (1.0f + alpha);
    const float b0 = alpha * a0Inverse;
    const float a1 = -2.0f * cosf(w0) * a0Inverse;
    const float a2 = (1.0f - alpha) * a0Inverse;
    // transposed direct form II, b1 = 0, b2 = -b0
    float y = b0 * x + dsp.feedbackDetect[0];
    dsp.feedbackDetect[0] = -a1 * y + dsp.feedbackDetect[1];
    dsp.feedbackDetect[1] = -b0 * x - a2 * y;
    return y;
}

/// @brief feedback guard cut: the peaking filter set per block, one channel's sample
static inline float feedback_cut(float x, float *state)
{
    float y = dsp.feedbackB0 * x + state[0];
    state[0] = dsp.feedbackB1 * x - dsp.feedbackA1 * y + state[1];
    state[1] = dsp.feedbackB2 * x - dsp.feedbackA2 * y;
    return y;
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

DSP_FAST_CODE void dsp_block(const int32_t *in, int32_t *out)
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

    // tracking compressor ------
    ramp_to(&dsp.trackingAmount, configTrackingCompressor(), smoothFast);
    ramp_to(&dsp.followAmount,   configDriveFollow(), smoothFast);
    // skipped while their output isn't used: the overdrive at mix 0, the follower at amount 0, and the
    // compressor at amount 0 with the follower and envelope off. the output is the same; they pick up
    // again as their mix ramps back in
    bool overdriveSilent = dsp.overdriveMix.value < 0.001f && dsp.overdriveMix.smoothed < 0.001f;
    bool followIdle      = dsp.followAmount.value < 0.001f && dsp.followAmount.smoothed < 0.001f;
    // the envelope filter follows the compressor's gain, so it keeps it running too
    float envelopeAmount = configEnvelopeFilter();
    bool envelopeOn  = envelopeAmount > 0.001f;
    bool compressorIdle  = followIdle && !envelopeOn && dsp.trackingAmount.value < 0.001f && dsp.trackingAmount.smoothed < 0.001f;
    // the follower gain holds under DRIVE_FOLLOW_HOLD_RATIO of the recent peak, or DRIVE_FOLLOW_HOLD_LEVEL
    dsp.followHoldLevel = fmaxf(DRIVE_FOLLOW_HOLD_LEVEL, DRIVE_FOLLOW_HOLD_RATIO * dsp.trackingReference);
    if (smoothFast == 1.0f) dsp.followGain = 1.0f;
    dsp.followAttackCoeff = TIME_COEFF(DRIVE_FOLLOW_ATTACK_MS + (DRIVE_FOLLOW_ATTACK_DRIVE_MS - DRIVE_FOLLOW_ATTACK_MS) * configDriveFollow()
                                     + (DRIVE_FOLLOW_ATTACK_SLOW_MS - DRIVE_FOLLOW_ATTACK_DRIVE_MS) * configDriveFollowAttack());
    ramp_to(&dsp.driveOutputGain, powf(DRIVE_OUTPUT_GAIN_MAX, 2.0f * configDriveOutputGain() - 1.0f), smoothFast);
    // the reference follows each peak and then falls at a steady TRACKING_COMPRESSOR_REFERENCE_FALL_DB,
    // with no hold to run out, so a note's sustain doesn't drop away part way through. the threshold
    // is a fixed fraction of it, so the gain reduction is the same at any playing level; makeup
    // brings the peak back to unity, so everything quieter is lifted
    {
        // with configTrackingCompressorTop the compression gets heavier for more sustain: higher ratio,
        // deeper threshold, slower falling reference
        float top = configTrackingCompressorTop();
        float ratio = TRACKING_COMPRESSOR_RATIO + (TRACKING_COMPRESSOR_RATIO_TOP - TRACKING_COMPRESSOR_RATIO) * top;
        float depth = TRACKING_COMPRESSOR_THRESHOLD * powf(TRACKING_COMPRESSOR_THRESHOLD_TOP / TRACKING_COMPRESSOR_THRESHOLD, top);
        float fallDb = TRACKING_COMPRESSOR_REFERENCE_FALL_DB + (TRACKING_COMPRESSOR_REFERENCE_FALL_TOP_DB - TRACKING_COMPRESSOR_REFERENCE_FALL_DB) * top;
        dsp.trackingSlope = 1.0f / ratio - 1.0f;
        dsp.trackingGainMax = TRACKING_COMPRESSOR_GAIN_MAX * powf(TRACKING_COMPRESSOR_GAIN_MAX_TOP / TRACKING_COMPRESSOR_GAIN_MAX, top);
        // peaks raise it per sample in tracking_compressor; here it only falls
        dsp.trackingReference = fmaxf(dsp.trackingReference * powf(10.0f, -fallDb * (float)FRAMES / (20.0f * SAMPLE_SPEED)), 1e-6f);
        dsp.trackingDepth     = depth;
        // a new pick lands while the compressor is still lifting the last note's tail: until the
        // detector catches up, that lift goes through on the pick, a burst that grows with the
        // compression. so the detector gets faster as it gets heavier
        dsp.trackingAttackCoeff = TIME_COEFF(TRACKING_COMPRESSOR_ATTACK_MS * powf(TRACKING_COMPRESSOR_ATTACK_TOP_MS / TRACKING_COMPRESSOR_ATTACK_MS, configTrackingCompressorAttack()));
        dsp.trackingThreshold = depth * dsp.trackingReference;
        dsp.trackingMakeup    = powf(depth, dsp.trackingSlope);
    }

    // envelope filter ------
    // how far the compressor is lifting the note, from its gain: about 0 dB at the note's peak (holding
    // it down), rising as the note decays. closed on the pick, fully open by WARM_ATTACK_OPEN_LIFT_DB.
    // the low pass opens with it, and the high pass fades in by the same amount
    float warmCoeff = 1.0f;
    if (envelopeOn) {
        float liftDb = 6.0206f * fast_log2(fmaxf(dsp.trackingGain, 1.0f));
        float lift = clampf(liftDb * (1.0f / WARM_ATTACK_OPEN_LIFT_DB), 0.0f, 1.0f);
        const float blockMs = 1000.0f * (float)FRAMES / SAMPLE_SPEED;
        float follow = (lift < dsp.warmOpenness) ? 1.0f - expf(-blockMs / WARM_ATTACK_CLOSE_MS) : 1.0f - expf(-blockMs / WARM_ATTACK_OPEN_MS);
        // under the compressor's noise floor its lift fades out, which isn't a new pick: closing on
        // that at WARM_ATTACK_CLOSE_MS snapped the tail dark as it got quiet. there it closes over
        // WARM_ATTACK_TAIL_CLOSE_MS instead, so the next pick out of silence still starts warm
        if (dsp.trackingDryFast < TRACKING_COMPRESSOR_LIFT_FLOOR) {
            lift = 0.0f;
            follow = 1.0f - expf(-blockMs / WARM_ATTACK_TAIL_CLOSE_MS);
        }
        dsp.warmOpenness += follow * (lift - dsp.warmOpenness);
        // how far it closes: configEnvelopeBrightness, less at the bright end
        float closedHz = WARM_ATTACK_CLOSED_HZ * powf(WARM_ATTACK_CLOSED_BRIGHT_HZ / WARM_ATTACK_CLOSED_HZ, configEnvelopeBrightness());
        warmCoeff = ONEPOLE_COEFF(closedHz * powf(WARM_ATTACK_OPEN_HZ / closedHz, dsp.warmOpenness));
    } else {
        dsp.warmOpenness = 1.0f;
    }
    // swell: two followers of the input level, a fast one (instant rise) and a slow one (rising over
    // SWELL_OPEN_MS, falling at once). their ratio is the gain: a new pick (the fast one jumping) starts
    // at SWELL_FLOOR and fades in; a held or decaying note (the two equal) is untouched. no pick detector
    float swellAmount = configSwell();
    // its own followers, so it doesn't need the envelope filter on (which stops at tone 0.9)
    bool swellOn = swellAmount > 0.001f;
    if (!swellOn) dsp.swellSlow = dsp.swellFast;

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
    // chorus LFO: updated per block. stereo: the sides CHORUS_STEREO_PHASE of a cycle apart, so the
    // sweep moves between the speakers. mono: a quarter apart, as the two are averaged
    dsp.lfoPhase += dsp.chorusRate * ((float)FRAMES / SAMPLE_SPEED);
    if (dsp.lfoPhase >= 1.0f) dsp.lfoPhase -= 1.0f;
    float depthSamples = dsp.chorusDepth * CHORUS_DEPTH_MAX;
    float lfoAngle     = 2.0f * PI_F * dsp.lfoPhase;
    ramp_to(&dsp.chorusDelayLeft,  dsp.chorusCentre + depthSamples * sinf(lfoAngle), 1.0f);
    float chorusRightOffset = (mode == STEREO_DISABLED) ? 0.5f * PI_F : 2.0f * PI_F * CHORUS_STEREO_PHASE;
    ramp_to(&dsp.chorusDelayRight, dsp.chorusCentre + depthSamples * sinf(lfoAngle + chorusRightOffset), 1.0f);
    dsp.chorusBrightness += smoothFast * (configChorusBrightness() - dsp.chorusBrightness);
    float chorusWetCoeff = ONEPOLE_COEFF(CHORUS_WET_DARK_HZ * powf(CHORUS_WET_BRIGHT_HZ / CHORUS_WET_DARK_HZ, dsp.chorusBrightness));

    // delay ------
    dsp.wowPhase += DELAY_WOW_RATE_HZ * ((float)FRAMES / SAMPLE_SPEED);
    if (dsp.wowPhase >= 1.0f) dsp.wowPhase -= 1.0f;
    // the delay and reverb loops: saturation only while driven, so they stay linear otherwise
    dsp.spaceDrive += smoothFast * (configSpaceFeedbackDrive() - dsp.spaceDrive);
    float spaceClipLevel = (dsp.spaceDrive > 0.001f)
                         ? SPACE_CLIP_LEVEL_LIGHT * powf(SPACE_CLIP_LEVEL_DRIVEN / SPACE_CLIP_LEVEL_LIGHT, dsp.spaceDrive) : 0.0f;
    dsp.spaceClipInverse = (spaceClipLevel > 0.0f) ? 1.0f / spaceClipLevel : 0.0f;
    // the time comes from the tap tempo button, or the DELAY_DEFAULT_MS slapback without one. the
    // Delay pot sets how much of it is heard
    {
        float delayTarget = clampf(configDelayTimeMs() * (SAMPLE_SPEED / 1000.0f), DELAY_MIN_SAMPLES, DELAY_MAX_SAMPLES);
        // wow: the delay time wobbles slowly, like a worn tape machine
        delayTarget += DELAY_WOW_MAX * configDelayWow() * sinf(2.0f * PI_F * dsp.wowPhase);
        // ping-pong reads at twice the delay time
        if (mode == STEREO_PINGPONG) delayTarget = fminf(delayTarget, 0.5f * DELAY_MAX_SAMPLES);
        ramp_to(&dsp.delayTime, delayTarget, smoothSlow);
    }
    ramp_to(&dsp.delayFeedback,   DELAY_MAX_FEEDBACK * configDelaySustain(), smoothFast);
    // nothing goes in with the Delay pot at 0, so the stage can be skipped once the repeats are gone
    ramp_to(&dsp.delaySend,       (configDelayMix() > 0.0f) ? configDelayStrength() : 0.0f, smoothFast);
    // ducking: the dry guitar's level (the swell's instant follower) against its recent peak (the
    // compressor's reference), so it acts the same at any playing level: fully ducked on a fresh pick,
    // none once the note has fallen DELAY_DUCK_RANGE_DB, or into the noise
    float delayDuckGain = 1.0f;
    {
        float duck = configDelayDuck();
        if (duck > 0.001f && dsp.swellFast > DELAY_DUCK_FLOOR) {
            float belowPeakDb = 6.0206f * fast_log2(fmaxf(dsp.trackingReference, dsp.swellFast) / dsp.swellFast);
            float playing = clampf(1.0f - belowPeakDb * (1.0f / DELAY_DUCK_RANGE_DB), 0.0f, 1.0f);
            delayDuckGain = fast_exp2(-DELAY_DUCK_DB * duck * playing * 0.1660964f);   // 10^(-dB / 20)
        }
    }
    ramp_to(&dsp.delayMix,        configDelayMix() * delayDuckGain, smoothFast);
    dsp.delayTone += smoothFast * (configDelayTone() - dsp.delayTone);
    dsp.panStep   += smoothFast * (PAN_STEP_MAX * configPanSpeed() - dsp.panStep);
    float delayToneCoeff = ONEPOLE_COEFF(DELAY_TONE_MIN_HZ * powf(DELAY_TONE_RATIO, dsp.delayTone));

    // flanger ------
    ramp_to(&dsp.flangerMix,      configFlangerMix(), smoothFast);
    ramp_to(&dsp.flangerFeedback, FLANGER_FEEDBACK_MAX * configFlangerFeedback(), smoothFast);
    // slow, like the chorus depth: a quickly changing sweep bends the pitch
    dsp.flangerDepth += smoothSlow * (configFlangerDepth() - dsp.flangerDepth);
    dsp.flangerRate  += smoothFast * (FLANGER_RATE_MIN * powf(FLANGER_RATE_MAX / FLANGER_RATE_MIN, configFlangerSpeed()) - dsp.flangerRate);
    dsp.flangerLfoPhase += dsp.flangerRate * ((float)FRAMES / SAMPLE_SPEED);
    if (dsp.flangerLfoPhase >= 1.0f) dsp.flangerLfoPhase -= 1.0f;
    // the sweep rises and falls between the shortest delay and the depth. stereo: the right side runs
    // FLANGER_STEREO_PHASE of a cycle behind, so the jet sweeps across the speakers. mono: in step, so
    // the notches don't smear
    float flangerAngle = 2.0f * PI_F * dsp.flangerLfoPhase;
    float flangerSweep = dsp.flangerDepth * (FLANGER_DELAY_MAX - FLANGER_DELAY_MIN);
    float flangerRightAngle = (mode == STEREO_DISABLED) ? flangerAngle : flangerAngle + 2.0f * PI_F * FLANGER_STEREO_PHASE;
    ramp_to(&dsp.flangerDelayLeft,  FLANGER_DELAY_MIN + flangerSweep * (0.5f - 0.5f * cosf(flangerAngle)), 1.0f);
    ramp_to(&dsp.flangerDelayRight, FLANGER_DELAY_MIN + flangerSweep * (0.5f - 0.5f * cosf(flangerRightAngle)), 1.0f);
    bool flangerOff = dsp.flangerMix.value < 0.0005f && dsp.flangerMix.smoothed < 0.0005f;
    // like the flanger, the delay, chorus and reverb are skipped while they add nothing
    bool delayOff  = dsp.delayMix.value < 0.0005f && dsp.delayMix.smoothed < 0.0005f && dsp.delaySend.smoothed < 0.0005f;
    bool chorusOff = dsp.chorusMix.value < 0.0005f && dsp.chorusMix.smoothed < 0.0005f;

    // micro pitch shifter ------
    // a delay line read by two taps PITCH_WINDOW apart, each sliding in delay at the rate that shifts the
    // pitch by the ratio (a delay shrinking by (ratio - 1) per sample plays ratio times faster). as one
    // tap reaches the end of the window and jumps back, the other is in the middle: triangular
    // crossfades, summing to 1. at 12 cents a tap takes about 6 s to cross the window
    ramp_to(&dsp.pitchMix, configPitchMix(), smoothFast);
    {
        float ratio = fast_exp2(configPitchCents() * (1.0f / 1200.0f));
        dsp.pitchStepUp   = (1.0f - ratio) * (1.0f / (float)PITCH_WINDOW);
        dsp.pitchStepDown = (1.0f - 1.0f / ratio) * (1.0f / (float)PITCH_WINDOW);
    }
    bool pitchOff = dsp.pitchMix.value < 0.0005f && dsp.pitchMix.smoothed < 0.0005f;

    // reverb ------
    float reverbFeedbackTarget = REVERB_FEEDBACK_MIN + (REVERB_FEEDBACK_MAX - REVERB_FEEDBACK_MIN) * configReverbDecay();
    reverbFeedbackTarget += (REVERB_FEEDBACK_DRIVEN - reverbFeedbackTarget) * dsp.spaceDrive;
    ramp_to(&dsp.reverbFeedback,  reverbFeedbackTarget, smoothFast);
    // line drift: each line on its own LFO, a little faster than the last
    dsp.reverbModulationDepth += smoothSlow * ((float)REVERB_MODULATION_MAX_SAMPLES * configReverbModulation() - dsp.reverbModulationDepth);
    float modulationRate = REVERB_MODULATION_RATE_HZ;
    for (int k = 0; k < REVERB_LINE_COUNT; k++) {
        dsp.reverbModulationPhase[k] += modulationRate * ((float)FRAMES / SAMPLE_SPEED);
        if (dsp.reverbModulationPhase[k] >= 1.0f) dsp.reverbModulationPhase[k] -= 1.0f;
        ramp_to(&dsp.reverbModulation[k], dsp.reverbModulationDepth * sinf(2.0f * PI_F * dsp.reverbModulationPhase[k]), 1.0f);
        modulationRate *= REVERB_MODULATION_SPREAD;
    }
    ramp_to(&dsp.reverbMix,       configReverbMix(), smoothFast);
    // reverb bounce: a full left-right cycle every two tap repeats, so it swings with the ping-pong
    // delay; free running without a tempo. a clipped sine, so it dwells on each side
    {
        float tapMs = configDelayTapMs();
        float bounceHz = (tapMs > 0.0f) ? 500.0f / tapMs : REVERB_BOUNCE_FREE_HZ;
        dsp.reverbBouncePhase += bounceHz * ((float)FRAMES / SAMPLE_SPEED);
        if (dsp.reverbBouncePhase >= 1.0f) dsp.reverbBouncePhase -= floorf(dsp.reverbBouncePhase);
        float swing = clampf(REVERB_BOUNCE_SQUARENESS * sinf(2.0f * PI_F * dsp.reverbBouncePhase), -1.0f, 1.0f);
        float pan = (mode == STEREO_DISABLED) ? 0.0f : REVERB_BOUNCE_DEPTH * configReverbBounce() * swing;
        // pan modes: no bounce. each pick puts the tail on the origin side (away from the pan
        // direction), it holds there REVERB_JUMP_HOLD_REPEATS tap repeats (REVERB_JUMP_HOLD_FREE_MS
        // without a tempo), then moves over: the near side fades in (REVERB_JUMP_MS), the origin side
        // staying up REVERB_JUMP_LINGER_MS longer before it fades the same way. picks are judged on
        // the dry guitar (the swell's instant follower), so the delay's repeats feeding the reverb
        // don't set it off again. each pick switches the input to the other tank, which starts over
        // on the origin side (over REVERB_JUMP_RETURN_MS), while the tank it left keeps ringing where
        // it is: the last note's tail doesn't hop back. only the tail two picks old, in the tank being
        // reused, goes back to the origin
        if (mode == STEREO_PANLEFT || mode == STEREO_PANRIGHT) {
            const float blockMs = 1000.0f * (float)FRAMES / SAMPLE_SPEED;
            float level = dsp.swellFast;
            bool pick = level > REVERB_JUMP_PICK_LEVEL && level > REVERB_JUMP_PICK_RATIO * dsp.reverbPickPrevious
                     && dsp.reverbSincePickMs > REVERB_JUMP_RETRIGGER_MS;
            dsp.reverbPickPrevious = level;
            dsp.reverbSincePickMs = pick ? 0.0f : fminf(dsp.reverbSincePickMs + blockMs, 1e6f);
            if (pick) {
                dsp.reverbActive ^= 1u;
                dsp.reverbTankSinceMs[dsp.reverbActive] = 0.0f;
            }
            float holdMs = (tapMs > 0.0f) ? REVERB_JUMP_HOLD_REPEATS * tapMs : REVERB_JUMP_HOLD_FREE_MS;
            float moveOver = 1.0f - expf(-blockMs / REVERB_JUMP_MS);
            float moveBack = 1.0f - expf(-blockMs / REVERB_JUMP_RETURN_MS);
            if (smoothFast == 1.0f) moveOver = moveBack = 1.0f;
            for (int t = 0; t < REVERB_TANK_COUNT; t++) {
                if (!pick || t != (int)dsp.reverbActive) dsp.reverbTankSinceMs[t] = fminf(dsp.reverbTankSinceMs[t] + blockMs, 1e6f);
                float since = dsp.reverbTankSinceMs[t];
                float nearTarget   = (since < holdMs) ? 0.0f : 1.0f;
                float originTarget = (since < holdMs + REVERB_JUMP_LINGER_MS) ? 1.0f : 0.0f;
                dsp.reverbNear[t]   += ((nearTarget   > dsp.reverbNear[t])   ? moveOver : moveBack) * (nearTarget   - dsp.reverbNear[t]);
                dsp.reverbOrigin[t] += ((originTarget < dsp.reverbOrigin[t]) ? moveOver : moveBack) * (originTarget - dsp.reverbOrigin[t]);
                ramp_to(&dsp.reverbNearGain[t],   dsp.reverbNear[t],   1.0f);
                ramp_to(&dsp.reverbOriginGain[t], dsp.reverbOrigin[t], 1.0f);
            }
            pan = 0.0f;
        } else {
            // one tank outside the pan modes
            dsp.reverbActive = 0u;
        }
        ramp_to(&dsp.reverbPan, pan, (smoothFast == 1.0f) ? 1.0f : 0.5f);
    }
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
    dsp.reverbPlate += smoothFast * (configReverbPlate() - dsp.reverbPlate);
    float reverbPlate = dsp.reverbPlate;
    bool reverbOff = dsp.reverbMix.value < 0.0005f && dsp.reverbMix.smoothed < 0.0005f;
    // each tank runs while it has the input or is still ringing (the pan modes' second tank only
    // there); a silent one not being fed is skipped
    bool reverbPanModes = (mode == STEREO_PANLEFT || mode == STEREO_PANRIGHT);
    bool reverbTankOn[REVERB_TANK_COUNT];
    for (int t = 0; t < REVERB_TANK_COUNT; t++) {
        dsp.reverbTankLevel[t] = dsp.reverbTankPeak[t];
        dsp.reverbTankPeak[t] = 0.0f;
        bool fed = (t == (int)dsp.reverbActive);
        reverbTankOn[t] = !reverbOff && (fed || dsp.reverbTankLevel[t] > REVERB_TANK_SILENT) && (t == 0 || reverbPanModes);
    }
    // a skipped stage's lines are cleared once as it goes off, so it starts clean when it comes back
    // instead of replaying what was frozen in them
    if (reverbOff && !dsp.reverbWasOff) {
        memset(reverbLines, 0, sizeof reverbLines);
        reverb_clear_second();
        memset(reverbDiffusers, 0, sizeof reverbDiffusers);
        for (int t = 0; t < REVERB_TANK_COUNT; t++) {
            memset(dsp.reverbTank[t].damping, 0, sizeof dsp.reverbTank[t].damping);
            memset(dsp.reverbTank[t].allpass, 0, sizeof dsp.reverbTank[t].allpass);
        }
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
    if (pitchOff && !dsp.pitchWasOff) pitch_clear();
    dsp.pitchWasOff   = pitchOff;
    dsp.flangerWasOff = flangerOff;

    // feedback guard ------
    // the detector compares a narrow band at FEEDBACK_CUT_HZ with the whole output, both measured
    // before the cut (so the cut can't hide what it's acting on), averaged over FEEDBACK_DETECT_MS. the
    // more of the power the band holds, the deeper the cut: it heads there at FEEDBACK_ATTACK_DB per
    // second and eases back at FEEDBACK_RELEASE_DB
    dsp.feedbackGuard += smoothFast * (configFeedbackGuard() - dsp.feedbackGuard);
    {
        const float blockSeconds = (float)FRAMES / SAMPLE_SPEED;
        const float average = 1.0f - expf(-blockSeconds * 1000.0f / FEEDBACK_DETECT_MS);
        dsp.feedbackBandPower  += average * (dsp.feedbackBlockBand  * (1.0f / (float)FRAMES) - dsp.feedbackBandPower);
        dsp.feedbackTotalPower += average * (dsp.feedbackBlockTotal * (1.0f / (float)FRAMES) - dsp.feedbackTotalPower);
        dsp.feedbackBlockBand = dsp.feedbackBlockTotal = 0.0f;
        float shareDb = 3.0103f * fast_log2(fmaxf(dsp.feedbackBandPower, 1e-20f) / fmaxf(dsp.feedbackTotalPower, 1e-20f));
        float staticDb = FEEDBACK_CUT_STATIC_DB * dsp.feedbackGuard;
        float targetDb = 0.0f;
        if (dsp.feedbackGuard > 0.01f && dsp.feedbackTotalPower > FEEDBACK_DETECT_FLOOR) {
            targetDb = (FEEDBACK_CUT_MAX_DB - staticDb)
                     * clampf((shareDb - FEEDBACK_SHARE_START_DB) / (FEEDBACK_SHARE_FULL_DB - FEEDBACK_SHARE_START_DB), 0.0f, 1.0f);
        }
        if (targetDb > dsp.feedbackDynamicDb) dsp.feedbackDynamicDb = fminf(targetDb, dsp.feedbackDynamicDb + FEEDBACK_ATTACK_DB * blockSeconds);
        else                                  dsp.feedbackDynamicDb = fmaxf(targetDb, dsp.feedbackDynamicDb - FEEDBACK_RELEASE_DB * blockSeconds);
        // a feedback tone (the band clearly taking over): the compressor's lift is pulled down too, at
        // the same rates. scaled from the attack and release so it eases in and out over the same time
        float liftTargetDb = 0.0f;
        if (dsp.feedbackGuard > 0.01f && dsp.feedbackTotalPower > FEEDBACK_DETECT_FLOOR) {
            liftTargetDb = FEEDBACK_LIFT_CUT_DB
                         * clampf((shareDb - FEEDBACK_LIFT_START_DB) / (FEEDBACK_LIFT_FULL_DB - FEEDBACK_LIFT_START_DB), 0.0f, 1.0f);
        }
        const float liftRate = FEEDBACK_LIFT_CUT_DB / (FEEDBACK_CUT_MAX_DB - FEEDBACK_CUT_STATIC_DB);
        if (liftTargetDb > dsp.feedbackLiftCutDb) dsp.feedbackLiftCutDb = fminf(liftTargetDb, dsp.feedbackLiftCutDb + liftRate * FEEDBACK_ATTACK_DB * blockSeconds);
        else                                      dsp.feedbackLiftCutDb = fmaxf(liftTargetDb, dsp.feedbackLiftCutDb - liftRate * FEEDBACK_RELEASE_DB * blockSeconds);
        if (dsp.feedbackLiftCutDb > 0.0f) {
            dsp.trackingGainMax = fmaxf(1.0f, dsp.trackingGainMax * fast_exp2(-dsp.feedbackLiftCutDb * 0.1660964f));  // 10^(-dB / 20)
        }
        // peaking cut (RBJ), cut = static + dynamic
        float cutDb = staticDb + dsp.feedbackDynamicDb;
        const float w0 = 2.0f * PI_F * FEEDBACK_CUT_HZ / SAMPLE_SPEED;
        const float cosW = cosf(w0);
        const float alpha = sinf(w0) / (2.0f * FEEDBACK_CUT_Q);
        float gainA = fast_exp2(-cutDb * (0.025f * 3.3219281f));   // 10^(-cut / 40)
        float a0Inverse = 1.0f / (1.0f + alpha / gainA);
        dsp.feedbackB0 = (1.0f + alpha * gainA) * a0Inverse;
        dsp.feedbackB1 = -2.0f * cosW * a0Inverse;
        dsp.feedbackB2 = (1.0f - alpha * gainA) * a0Inverse;
        dsp.feedbackA1 = dsp.feedbackB1;
        dsp.feedbackA2 = (1.0f - alpha / gainA) * a0Inverse;
    }
    // howl guard ------
    // a note starts with a pick and then decays as the string loses energy. a feedback loop (the output
    // leaking back to the input, through the wiring or the amp) has no pick, and holds or grows, the
    // compressor's lift keeping it up. so with no pick for HOWL_NO_PICK_MS and the plain guitar's level
    // not falling, the lift is pulled down at HOWL_ATTACK_DB per second, up to all of it. it holds
    // there (releasing would let the howl regrow, pumping) until the next pick, which resets it, or
    // until the input is down in the noise, where it eases back. any frequency
    {
        const float blockMs = 1000.0f * (float)FRAMES / SAMPLE_SPEED;
        float level = dsp.swellFast;
        bool pick = level > HOWL_PICK_LEVEL && level > HOWL_PICK_RATIO * dsp.howlPickPrevious;
        dsp.howlPickPrevious = level;
        dsp.howlSincePickMs = pick ? 0.0f : fminf(dsp.howlSincePickMs + blockMs, 1e6f);
        float dry = dsp.trackingDryFast;
        dsp.howlDrySlow += (1.0f - expf(-blockMs / HOWL_SLOW_MS)) * (dry - dsp.howlDrySlow);
        // down to HOWL_FLOOR, not just the lift floor: a howl settles where the lift's fade under the
        // floor just keeps it going
        bool holding = dry > HOWL_FLOOR && dry >= HOWL_DECAY_RATIO * dsp.howlDrySlow;
        // it must hold for HOWL_HOLD_MS without a break: a ringing note can level off for a moment
        // (beating harmonics, vibrato), a howl holds on
        // counted only once HOWL_NO_PICK_MS has passed: just after a pick the slow follower is still
        // catching up with the new note, so it reads as holding
        dsp.howlHoldMs = (holding && dsp.howlSincePickMs > HOWL_NO_PICK_MS) ? fminf(dsp.howlHoldMs + blockMs, 1e6f) : 0.0f;
        if (pick) {
            dsp.howlCutDb = 0.0f;
        } else if (dsp.howlHoldMs > HOWL_HOLD_MS || (dsp.howlCutDb > 0.0f && dry > HOWL_FLOOR)) {
            // once it has caught a howl it keeps going (a ringing note never holds with no pick), or it
            // stalls as the howl starts to sag and lets it ring on
            dsp.howlCutDb = fminf(HOWL_CUT_MAX_DB, dsp.howlCutDb + HOWL_ATTACK_DB * blockMs * 0.001f);
        } else if (dry < HOWL_FLOOR) {
            dsp.howlCutDb = fmaxf(0.0f, dsp.howlCutDb - HOWL_RELEASE_DB * blockMs * 0.001f);
        }
        if (dsp.howlCutDb > 0.0f) {
            dsp.trackingGainMax = fmaxf(1.0f, dsp.trackingGainMax * fast_exp2(-dsp.howlCutDb * 0.1660964f));  // 10^(-dB / 20)
        }
    }

    bool feedbackCutOn = (dsp.feedbackGuard > 0.001f) || (dsp.feedbackDynamicDb > 0.001f);
    // coming back in, the cut starts from silence: its old state was from audio long gone, a click
    if (feedbackCutOn && !dsp.feedbackCutWasOn) memset(dsp.feedbackCut, 0, sizeof dsp.feedbackCut);
    dsp.feedbackCutWasOn = feedbackCutOn;

    // output ------
    ramp_to(&dsp.masterMix,  configMasterMix(), smoothFast);
    dsp.outputTone += smoothFast * (configOutputTone() - dsp.outputTone);
    float tiltHighGain = powf(OUTPUT_TILT_MAX, 2.0f * dsp.outputTone - 1.0f);
    float tiltLowGain  = 1.0f / tiltHighGain;
    // treble: a high shelf over OUTPUT_TREBLE_HZ, up to OUTPUT_TREBLE_MAX at the top of the Tone pot
    dsp.treble += smoothFast * (configTreble() - dsp.treble);
    float trebleBoost = powf(OUTPUT_TREBLE_MAX, dsp.treble) - 1.0f;
    bool trebleOn = trebleBoost > 0.001f;

    for (int i = 0; i < FRAMES; i++) {
        float overdriveGain    = ramp_next(&dsp.overdriveGain);
        float overdriveLevel   = ramp_next(&dsp.overdriveLevel);
        float overdriveMix     = ramp_next(&dsp.overdriveMix);
        float trackingAmount   = ramp_next(&dsp.trackingAmount);
        float followAmount     = ramp_next(&dsp.followAmount);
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
        float reverbPan        = ramp_next(&dsp.reverbPan);
        float reverbNearGain[REVERB_TANK_COUNT], reverbOriginGain[REVERB_TANK_COUNT];
        for (int t = 0; t < REVERB_TANK_COUNT; t++) {
            reverbNearGain[t]   = ramp_next(&dsp.reverbNearGain[t]);
            reverbOriginGain[t] = ramp_next(&dsp.reverbOriginGain[t]);
        }
        float reverbModulation[REVERB_LINE_COUNT];
        for (int k = 0; k < REVERB_LINE_COUNT; k++) reverbModulation[k] = ramp_next(&dsp.reverbModulation[k]);
        float masterMix        = ramp_next(&dsp.masterMix);

        // IN1L single-ended inverts the signal. DC must not build up in the feedback
        float raw = -s24_to_float(in[i * SLOTS]);
        float input = raw - dsp.dcInputPrevious + DC_BLOCK_POLE * dsp.dcOutputPrevious;
        dsp.dcInputPrevious = raw;
        dsp.dcOutputPrevious = input;
        float clipperInput = input;

        // tracking compressor: the clean path into the drive, part of the overdrive's input, and the
        // level the drive follower holds the output to. skipped only when nothing uses it
#if TRACKING_COMPRESSOR_ENABLE
        float compressorOut = compressorIdle ? clipperInput : tracking_compressor(clipperInput, trackingAmount);
#else
        float compressorOut = clipperInput;
#endif

        // delay the dry and compressed paths by the clippers' oversampling latency
        uint32_t alignedRead = (dsp.alignedIndex + 1u == OVERSAMPLE_LATENCY + 1u) ? 0u : dsp.alignedIndex + 1u;
        dsp.alignedDry[dsp.alignedIndex] = input;
        dsp.alignedCompressed[dsp.alignedIndex] = compressorOut;
        float dry = dsp.alignedDry[alignedRead];
        float compressed = dsp.alignedCompressed[alignedRead];
        // the clean path through the drive stage is the compressed one (the compressor blends itself
        // in by its amount), so the compressor works on its own too. the master mix keeps the plain dry
        input = compressed;
        dsp.alignedIndex = alignedRead;

        // drive
        if (!overdriveSilent) {
            // fed partly by the compressor (OVERDRIVE_COMPRESSED_SHARE), so it sustains and clips more evenly
            float overdriveInput = clipperInput + OVERDRIVE_COMPRESSED_SHARE * (compressorOut - clipperInput);
            input += overdriveMix * (overdrive_process(overdriveInput, overdriveGain, overdriveLevel, overdriveToneCoeff) - input);
        }
        // envelope filter: before the follower, so it holds the level while the tone moves. low pass,
        // then the high pass faded in as the low pass opens, so the ringing note thins out
        if (envelopeOn) {
            dsp.warmFirst  += warmCoeff * (input - dsp.warmFirst);
            dsp.warmSecond += warmCoeff * (dsp.warmFirst - dsp.warmSecond);
            float lowPassed = dsp.warmSecond;
            dsp.thinFirst += ONEPOLE_COEFF(ENVELOPE_HIGHPASS_HZ) * (lowPassed - dsp.thinFirst);
            float highFirst = lowPassed - dsp.thinFirst;
            dsp.thinSecond += ONEPOLE_COEFF(ENVELOPE_HIGHPASS_HZ) * (highFirst - dsp.thinSecond);
            float highPassed = highFirst - dsp.thinSecond;
            // not all the way: ENVELOPE_HIGHPASS_DEPTH of it, so some fundamental is left to sustain
            float filtered = lowPassed + ENVELOPE_HIGHPASS_DEPTH * dsp.warmOpenness * (highPassed - lowPassed);
            // and a high shelf comes up with it, so the ringing note ends up brighter than the plain sound
            dsp.envelopeShelfLow += ONEPOLE_COEFF(ENVELOPE_SHELF_HZ) * (filtered - dsp.envelopeShelfLow);
            filtered += dsp.warmOpenness * (ENVELOPE_SHELF_GAIN - 1.0f) * (filtered - dsp.envelopeShelfLow);
            // the pick gets a low boost too, going away as the filter opens
            dsp.envelopePickLow += ONEPOLE_COEFF(ENVELOPE_PICK_LOW_HZ) * (filtered - dsp.envelopePickLow);
            filtered += (1.0f - dsp.warmOpenness) * (ENVELOPE_PICK_LOW_GAIN - 1.0f) * dsp.envelopePickLow;
            // makeup: the high pass takes the fundamental, most of a ringing note's level, so without
            // this the sustain drops away like a gate once it opens. matched back to the unfiltered
            // level, only ever lifting (so the pick's boost stays)
            dsp.envelopeDryLevel += TIME_COEFF(ENVELOPE_MAKEUP_MS) * (fabsf(input) - dsp.envelopeDryLevel);
            dsp.envelopeWetLevel += TIME_COEFF(ENVELOPE_MAKEUP_MS) * (fabsf(filtered) - dsp.envelopeWetLevel);
            filtered *= clampf(dsp.envelopeDryLevel / fmaxf(dsp.envelopeWetLevel, 1e-9f), 1.0f, ENVELOPE_MAKEUP_MAX);
            // crossfaded in by the amount, so it fades out at the edges of its range without a step
            input += envelopeAmount * (filtered - input);
        }
#if DRIVE_FOLLOW_ENABLE
        // the clippers give the tone, the compressed input the loudness
        if (!followIdle) input = drive_follow(compressed, input, followAmount);
#else
        (void)compressed;
#endif
        // drive stage volume, so the drive pot doesn't change the level
        input *= driveOutputGain;
        // swell: picks fade in, before the chorus, delay and reverb so they follow it
        // the followers read the guitar input before the clippers, which runs OVERSAMPLE_LATENCY samples
        // ahead of this point: a little lookahead, so the gain is down before the pick's transient arrives
        {
            float magnitude = fabsf(clipperInput);
            dsp.swellFast = (magnitude > dsp.swellFast) ? magnitude : dsp.swellFast + TIME_COEFF(SWELL_RELEASE_MS) * (magnitude - dsp.swellFast);
        }
        if (swellOn) {
            float fast = dsp.swellFast;
            dsp.swellSlow += (fast > dsp.swellSlow) ? TIME_COEFF(SWELL_OPEN_MS) * (fast - dsp.swellSlow) : (fast - dsp.swellSlow);
            float swellGain = clampf(dsp.swellSlow / fmaxf(fast, 1e-9f), SWELL_FLOOR, 1.0f);
            // part amounts scale the dip in dB, so half the amount is half as deep, not a sliver of it
            input *= fast_exp2(swellAmount * fast_log2(swellGain));
        }

        // stereo from here on: the chorus lines take their own side
        float left = input, right = input;

        // chorus
        if (!chorusOff) {
            chorus_process(&left, &right, mode, chorusMix, chorusCrossfeed, chorusDelayLeft, chorusDelayRight, chorusWetCoeff);
        }

        // flanger
        if (!flangerOff) {
            flanger_process(&left, &right, flangerMix, flangerFeedback, flangerDelayLeft, flangerDelayRight);
        }

        // micro pitch shifter: the left a few cents up, the right down, each blended half and half
        // with the dry (a doubler)
        if (!pitchOff) {
            float pitchMix = ramp_next(&dsp.pitchMix);
            pitch_process(&left, &right, mode, pitchMix);
        }

        // delay and reverb in parallel, both fed from here: the reverb takes the signal before the
        // repeats are added, so the repeats stay clean of it and it of them
        float spaceInLeft = left, spaceInRight = right;

        // delay: repeats of the chorused, flanged signal, added on
        if (!delayOff) {
            delay_process(&left, &right, mode, delayTime, delayFeedback, delaySend, delayMix, delayToneCoeff, spaceClipLevel);
        } else {
            // skipped, the line is still wiped as it goes: coming back, it would otherwise read out the
            // audio frozen in it, a blip
            delayLine[dsp.delayWriteIndex] = 0.0f;
            delayAge[dsp.delayWriteIndex]  = 0u;
            dsp.delayWriteIndex = (dsp.delayWriteIndex + 1u == DELAY_LENGTH) ? 0u : dsp.delayWriteIndex + 1u;
        }

        // reverb
        float reverbLeft = 0.0f, reverbRight = 0.0f;
        if (!reverbOff) {
            // stereo in: the middle goes through the diffusers, the difference straight into the lines.
            // only the tank being fed gets them
            float reverbSideIn = REVERB_INPUT_GAIN * REVERB_STEREO_INPUT * 0.5f * (spaceInLeft - spaceInRight);
            // the plate's input is thinned under REVERB_PLATE_LOWCUT_HZ, as a plate sounds
            float reverbMidIn = 0.5f * (spaceInLeft + spaceInRight);
            dsp.reverbLowCut += ONEPOLE_COEFF(REVERB_PLATE_LOWCUT_HZ) * (reverbMidIn - dsp.reverbLowCut);
            float lowCutFirst = reverbMidIn - dsp.reverbLowCut;
            dsp.reverbLowCutSecond += ONEPOLE_COEFF(REVERB_PLATE_LOWCUT_HZ) * (lowCutFirst - dsp.reverbLowCutSecond);
            reverbMidIn += reverbPlate * ((lowCutFirst - dsp.reverbLowCutSecond) - reverbMidIn);
            float diffused = reverb_diffuse(reverbMidIn, reverbDiffuserGain);
            for (int t = 0; t < REVERB_TANK_COUNT; t++) {
                if (!reverbTankOn[t]) continue;
                bool fed = (t == (int)dsp.reverbActive);
                float tankLeft, tankRight;
                reverb_tank((t == 0) ? reverbLines : reverbLinesSecond, &dsp.reverbTank[t], fed ? diffused : 0.0f, fed ? reverbSideIn : 0.0f,
                            reverbFeedback, reverbDampCoeff, reverbSize, reverbModulation, spaceClipLevel, &tankLeft, &tankRight);
                dsp.reverbTankPeak[t] = fmaxf(dsp.reverbTankPeak[t], fabsf(tankLeft) + fabsf(tankRight));
                if (mode == STEREO_DISABLED) {
                    reverbLeft += 0.5f * (tankLeft + tankRight);
                    reverbRight = reverbLeft;
                    continue;
                }
                // stereo: the tail's left-right difference widened by REVERB_STEREO_WIDTH, its sum
                // (what mono hears) untouched
                float tankMid  = 0.5f * (tankLeft + tankRight);
                float tankSide = 0.5f * REVERB_STEREO_WIDTH * (tankLeft - tankRight);
                float leftGain, rightGain;
                if (reverbPanModes) {
                    // pan modes: each tank's jump, its own two sides
                    leftGain  = (mode == STEREO_PANLEFT) ? reverbNearGain[t] : reverbOriginGain[t];
                    rightGain = (mode == STEREO_PANLEFT) ? reverbOriginGain[t] : reverbNearGain[t];
                } else {
                    // bounce: the whole return panned, left gaining what right loses. the mono sum moves
                    // only by the pan times the left-right difference, which averages out over a swing
                    leftGain  = 1.0f - reverbPan;
                    rightGain = 1.0f + reverbPan;
                }
                reverbLeft  += leftGain * (tankMid + tankSide);
                reverbRight += rightGain * (tankMid - tankSide);
            }
        }

        // output
        float finalLeft  = dry + masterMix * (left + reverbMix * reverbLeft - dry);
        float finalRight = dry + masterMix * (right + reverbMix * reverbRight - dry);
        // feedback guard, only while it's in: measured before the cut, then cut
        if (feedbackCutOn) {
            float mono = 0.5f * (finalLeft + finalRight);
            float band = feedback_detect(mono);
            dsp.feedbackBlockBand  += band * band;
            dsp.feedbackBlockTotal += mono * mono;
            finalLeft  = feedback_cut(finalLeft, dsp.feedbackCut[0]);
            finalRight = feedback_cut(finalRight, dsp.feedbackCut[1]);
        }
        finalLeft  = output_tilt(finalLeft, &dsp.outputLowLeft, tiltLowGain, tiltHighGain);
        finalRight = output_tilt(finalRight, &dsp.outputLowRight, tiltLowGain, tiltHighGain);
        if (trebleOn) {
            dsp.trebleLowLeft  += ONEPOLE_COEFF(OUTPUT_TREBLE_HZ) * (finalLeft - dsp.trebleLowLeft);
            dsp.trebleLowRight += ONEPOLE_COEFF(OUTPUT_TREBLE_HZ) * (finalRight - dsp.trebleLowRight);
            finalLeft  += trebleBoost * (finalLeft - dsp.trebleLowLeft);
            finalRight += trebleBoost * (finalRight - dsp.trebleLowRight);
        } else {
            dsp.trebleLowLeft = finalLeft;
            dsp.trebleLowRight = finalRight;
        }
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
