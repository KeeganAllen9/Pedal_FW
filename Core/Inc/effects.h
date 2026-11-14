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

/// @brief 1 = the fuzz sustainer (fuzz_sustain) feeds the fuzz. off: replaced by the tracking compressor
#define FUZZ_SUSTAIN_ENABLE 0
/// @brief 1 = the tracking compressor into the fuzz
#define TRACKING_COMPRESSOR_ENABLE 1
/// @brief 1 = the drive follower after the clippers: the drive/fuzz output level follows the compressed input
#define DRIVE_FOLLOW_ENABLE 1

/// @brief feedback passes at which repeats reach full darkening
#define RECENCY_FULL 12.0f
/// @brief cutoff reduction at full darkening
#define RECENCY_MAXDARK 0.6f

/// @brief high pass before the clipping
#define OVERDRIVE_HIGHPASS_HZ 120.0f
/// @brief centre of the mid boost before the clipping
#define OVERDRIVE_MID_HZ 800.0f
#define OVERDRIVE_MID_Q 0.7f
/// @brief gain at the centre of the mid boost, 3 dB. more makes high strings jump out
#define OVERDRIVE_MID_BOOST 1.4f
/// @brief gain into the clipping at drive = 0
#define OVERDRIVE_GAIN_MIN 1.0f
/// @brief gain into the clipping at drive = 1
#define OVERDRIVE_GAIN_MAX 50.0f
/// @brief high pass after the clipping, takes off the thump of a pick's push clipping unevenly
#define OVERDRIVE_THUMP_HZ 100.0f
/// @brief low-pass cutoff after the clipping at tone = 0
#define OVERDRIVE_TONE_MIN_HZ 1000.0f
/// @brief low-pass cutoff at tone = 1, as a multiple of the minimum
#define OVERDRIVE_TONE_RATIO 8.0f
/// @brief low shelf after the clipping, restores the body lost to the high pass
#define OVERDRIVE_BASS_HZ 350.0f
/// @brief low shelf gain, 6 dB
#define OVERDRIVE_BASS_BOOST 1.6f
/// @brief output gain at level = 1
#define OVERDRIVE_LEVEL_MAX 0.6f

/// @brief high pass before the fuzz at fuzz gain = 0, deep lows only
#define FUZZ_HIGHPASS_MIN_HZ 50.0f
/// @brief high pass before the fuzz at fuzz gain = 1, keeps the pick's push from thumping
#define FUZZ_HIGHPASS_MAX_HZ 160.0f
/// @brief gain into the fuzz at gain = 0
#define FUZZ_GAIN_MIN 4.0f
/// @brief gain into the fuzz at gain = 1
#define FUZZ_GAIN_MAX 200.0f
/// @brief offset added before the first clip, so one half of the wave clips first: more = more even
/// harmonics. warm and harsh ends of configFuzzCharacter, the middle is between them
#define FUZZ_BIAS_WARM 0.75f
#define FUZZ_BIAS_HARSH 0.25f
/// @brief share of the fuzz gain, in dB, given to the second stage. more = squarer, buzzier
#define FUZZ_SECOND_SHARE_WARM 0.20f
#define FUZZ_SECOND_SHARE_HARSH 0.50f
/// @brief low pass before the clipping, so pick scrape and string noise aren't squared into sizzle.
/// the middle of the character is 3 kHz (each Hz pair is spread evenly in octaves)
#define FUZZ_PRE_LOWPASS_WARM_HZ 2000.0f
#define FUZZ_PRE_LOWPASS_HARSH_HZ 4500.0f
/// @brief high pass between the stages, like a coupling capacitor, at fuzz gain = 0
#define FUZZ_COUPLING_MIN_HZ 100.0f
/// @brief high pass between the stages at fuzz gain = 1
#define FUZZ_COUPLING_MAX_HZ 100.0f
/// @brief low pass between the stages, rounds the first stage's edges. middle 2.5 kHz
#define FUZZ_INTERSTAGE_WARM_HZ 1500.0f
#define FUZZ_INTERSTAGE_HARSH_HZ 4200.0f
/// @brief high pass after the clipping that removes any offset left
#define FUZZ_DC_HZ 20.0f
/// @brief low shelf cut after the clipping, the clipping rebuilds lows the high passes take out
#define FUZZ_SHELF_HZ 200.0f
/// @brief share of the lows removed at fuzz gain = 1. 0.4 = 4.4 dB
#define FUZZ_SHELF_CUT_MAX 0.4f
/// @brief tone low-pass cutoff at tone = 0
#define FUZZ_TONE_MIN_HZ 3000.0f
/// @brief tone low-pass cutoff at tone = 1, as a multiple of the minimum
#define FUZZ_TONE_RATIO 3.0f
/// @brief 4-pole low pass after the tone, like a speaker's roll-off: takes the fizz off. middle 4.5 kHz
#define FUZZ_LOWPASS_WARM_HZ 3200.0f
#define FUZZ_LOWPASS_HARSH_HZ 6300.0f
/// @brief output gain at level = 1
#define FUZZ_LEVEL_MAX 0.3f

/// @brief tracking compressor (into the fuzz) threshold, as a fraction of the recent peak input.
/// 0.02 = 34 dB under it. lower = more sustain: a decaying note is lifted by up to
/// (1 - 1/ratio) times this depth, 23 dB at ratio 3
#define TRACKING_COMPRESSOR_THRESHOLD 0.02f
/// @brief compression ratio above the threshold
#define TRACKING_COMPRESSOR_RATIO 3.0f
/// @brief the reference follows each input peak, then falls this fast, dB per second. lower = more
/// sustain, but quieter playing after a loud passage is lifted for longer
#define TRACKING_COMPRESSOR_REFERENCE_FALL_DB 3.0f
/// @brief at the top of the fuzz (configTrackingCompressorTop) the ratio, threshold depth and reference
/// fall move to these, for more sustain. 0.006 = 44 dB under the peak
#define TRACKING_COMPRESSOR_RATIO_TOP 6.0f
#define TRACKING_COMPRESSOR_THRESHOLD_TOP 0.006f
#define TRACKING_COMPRESSOR_REFERENCE_FALL_TOP_DB 1.0f
/// @brief fuzz input peak, whatever the guitar volume, so the fuzz clips the same
#define FUZZ_INPUT_LEVEL 0.2f
/// @brief limits of the fuzz input gain, +20 dB and -20 dB. the most sets how far the guitar can be turned
/// down before the fuzz cleans up (peaks of about -30 dBFS), and how much noise is lifted into the fuzz
/// after a long silence. higher = cleans up later, noisier
#define FUZZ_INPUT_GAIN_MAX 10.0f
#define FUZZ_INPUT_GAIN_MIN 0.1f
/// @brief level detectors (compressor attack and release)
#define TRACKING_COMPRESSOR_ATTACK_MS 15.0f
#define TRACKING_COMPRESSOR_RELEASE_MS 80.0f
/// @brief smoothing of the gain, keeps the detector ripple out of the tone
#define TRACKING_COMPRESSOR_SMOOTH_MS 3.0f
/// @brief gain limits on the fuzz input, +24 dB and -30 dB
#define TRACKING_COMPRESSOR_GAIN_MAX 16.0f
#define TRACKING_COMPRESSOR_GAIN_MIN 0.03f

/// @brief drive follower: drive/fuzz output peak against the compressed input peak. 1.74 = +4.8 dB
#define DRIVE_FOLLOW_LEVEL 1.33f
/// @brief drive follower level detectors (both). the gain's rise slows to DRIVE_FOLLOW_ATTACK_FUZZ_MS
/// at full fuzz, taking the pick out of the attack
#define DRIVE_FOLLOW_ATTACK_MS 1.0f
#define DRIVE_FOLLOW_ATTACK_FUZZ_MS 25.0f
/// @brief follower gain rise once the follower is fully in, below the fuzz. slower = softer
/// pick attack through the overdrive
#define DRIVE_FOLLOW_ATTACK_DRIVE_MS 6.0f
#define DRIVE_FOLLOW_RELEASE_MS 50.0f
/// @brief how fast the follower gain falls. fast, so a hard pick after something quieter isn't
/// let through at the quieter note's higher gain
#define DRIVE_FOLLOW_SMOOTH_MS 1.0f
/// @brief high pass on the follower's reference, matching the overdrive's input high pass so the
/// ratio holds on low notes: takes the pick's push out of it
#define DRIVE_FOLLOW_REFERENCE_HIGHPASS_HZ OVERDRIVE_HIGHPASS_HZ
/// @brief the follower gain holds while the dry input is under this share of its recent peak
/// (0.01 = 40 dB down) or under DRIVE_FOLLOW_HOLD_LEVEL (-60 dBFS), so it keeps the last note's
/// gain through the noise. raise the level if the noise floor is higher than that
#define DRIVE_FOLLOW_HOLD_RATIO 0.01f
#define DRIVE_FOLLOW_HOLD_LEVEL 0.001f
/// @brief follower gain limits, +24 dB and -30 dB
#define DRIVE_FOLLOW_GAIN_MAX 16.0f
#define DRIVE_FOLLOW_GAIN_MIN 0.03f

/// @brief drive stage output gain at config = 1, 18 dB. 0 gives the inverse
#define DRIVE_OUTPUT_GAIN_MAX 8.0f

/// @brief most gain the sustainer adds into the fuzz at sustain = 1, 30 dB
#define FUZZ_SUSTAIN_GAIN_MAX 30.0f
/// @brief the sustainer only boosts and listens below this, 2-pole, so hiss and whine aren't lifted
#define FUZZ_SUSTAIN_BAND_HZ 1500.0f
/// @brief how fast the held pick level falls, dB per second. lower = longer sustain
#define FUZZ_SUSTAIN_DECAY_DB 1.0f
/// @brief once at the most gain, the gain holds for this much more decay, then the note trails off
#define FUZZ_SUSTAIN_HOLD_RATIO 6.0f
/// @brief the note starts trailing off this far over the note floor (FUZZ_SUSTAIN_MARGIN over the noise)
#define FUZZ_SUSTAIN_TRAIL_START 4.0f
/// @brief while trailing off the gain falls this fast, dB per second. lower = longer trail, more noise
#define FUZZ_SUSTAIN_TRAIL_DB 6.0f
/// @brief lowest noise floor estimate, -90 dBFS
#define FUZZ_SUSTAIN_FLOOR 0.00003f
/// @brief highest noise floor estimate, -40 dBFS, so constant playing can't switch the sustain off
#define FUZZ_SUSTAIN_NOISE_MAX 0.01f
/// @brief noise floor estimate: fall time in gaps, and rise while playing in dB per second
#define FUZZ_SUSTAIN_NOISE_FALL_MS 100.0f
#define FUZZ_SUSTAIN_NOISE_RISE_DB 0.5f
/// @brief a note is held only while this far over the noise floor, 3 = 9.5 dB. higher = lets go sooner, less noise
#define FUZZ_SUSTAIN_MARGIN 3.0f
/// @brief level detector attack and release
#define FUZZ_SUSTAIN_ATTACK_MS 0.5f
#define FUZZ_SUSTAIN_RELEASE_MS 40.0f
/// @brief slow detector for spotting a new pick
#define FUZZ_SUSTAIN_ONSET_MS 20.0f
/// @brief a new pick: the fast level jumps this far above the slow one
#define FUZZ_SUSTAIN_ONSET_RATIO 1.5f
/// @brief smoothing of the sustain gain, keeps the detector ripple out of the note
#define FUZZ_SUSTAIN_SMOOTH_MS 10.0f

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
/// @brief low-pass in the chorus feedback, so repeats get darker
#define CHORUS_DAMPING_HZ 3500.0f
/// @brief 2-pole low-pass on the chorus output
#define CHORUS_WET_HZ 4500.0f
/// @brief gentle high-pass on the chorus output
#define CHORUS_WET_HIGHPASS_HZ 150.0f
/// @brief fastest change of the chorus centre delay, samples per sample. 0.0005 = under 1 cent
#define CHORUS_CENTRE_GLIDE 0.0005f

/// @brief flanger line samples per channel, a power of two, 21 ms
#define FLANGER_LENGTH 1024u
/// @brief shortest flanger delay, 0.5 ms: the top of the sweep
#define FLANGER_DELAY_MIN (0.0005f * SAMPLE_SPEED)
/// @brief longest flanger delay at depth = 1, 6 ms: the bottom of the sweep
#define FLANGER_DELAY_MAX (0.006f * SAMPLE_SPEED)
/// @brief flanger LFO rate at speed = 0 and 1, Hz
#define FLANGER_RATE_MIN 0.1f
#define FLANGER_RATE_MAX 0.6f
/// @brief flanger feedback at feedback = 1, must stay below 1
#define FLANGER_FEEDBACK_MAX 0.75f
/// @brief low-pass in the flanger feedback, keeps the resonance from whistling
#define FLANGER_DAMPING_HZ 6000.0f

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
/// @brief delay time wobble at wow = 1, +/- 2 ms
#define DELAY_WOW_MAX (0.002f * SAMPLE_SPEED)

/// @brief pan modes: change in position per repeat at pan speed = 1
#define PAN_STEP_MAX 0.5f

/// @brief split point of the output tilt
#define OUTPUT_TILT_HZ 600.0f
/// @brief high gain at output tone = 1 and low gain at 0, 6 dB. the other side gets the inverse
#define OUTPUT_TILT_MAX 3.0f
/// @brief output level where the safety limiter starts, 70% of full scale
#define OUTPUT_LIMIT_KNEE 0.7f

/// @brief feedback delay lines in the reverb, mixed into each other
#define REVERB_LINE_COUNT 4
/// @brief longest reverb line at size 1, 55 ms
#define REVERB_LINE_MAX 2617u
/// @brief line length at the largest size, percent of normal. sets the line memory, 40 KB of DTCM at 120
#define REVERB_SIZE_MAX_PERCENT 150u
/// @brief fastest change of the reverb size, per sample. 1.5e-6 = full size change in about 3 s,
/// bending the tail by under 7 cents on the longest line while it moves
#define REVERB_SIZE_GLIDE 0.0000015f
/// @brief smallest size config change that is followed, so pot jitter does not bend the tail
#define REVERB_SIZE_DEADBAND 0.1f
/// @brief series allpass filters that smear the reverb input
#define REVERB_DIFFUSER_COUNT 2
/// @brief longest diffuser, 13 ms
#define REVERB_DIFFUSER_MAX 613u
#define REVERB_DIFFUSER_GAIN 0.6f
/// @brief line feedback at decay = 0
#define REVERB_FEEDBACK_MIN 0.6f
/// @brief line feedback at decay = 1, must stay below 1
#define REVERB_FEEDBACK_MAX 0.950f
/// @brief low-pass cutoff in the feedback at tone = 0
#define REVERB_TONE_MIN_HZ 1650.0f
/// @brief low-pass cutoff at tone = 1, as a multiple of the minimum
#define REVERB_TONE_RATIO 8.0f
/// @brief level into the reverb lines
#define REVERB_INPUT_GAIN 0.30f

/// @brief output held silent at start-up while the filters, compressor and follower settle on
/// the real input, then faded in, so starting the pedal doesn't pop
#define DSP_START_MUTE_MS 100.0f
#define DSP_START_FADE_MS 200.0f

/// @brief clears the delay line. call before audio starts
void Init_Effects(void);

/// @brief processes one block of FRAMES samples. mono in (left slot), stereo out
void dsp_block(const int32_t *in, int32_t *out);

/// @brief mutes the output and fades it back in (DSP_START_MUTE_MS, then DSP_START_FADE_MS), as at
/// start-up. call after restarting audio
void Effects_Fade_In(void);

#endif
