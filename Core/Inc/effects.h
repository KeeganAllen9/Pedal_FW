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

/// @brief 1 = the tracking compressor into the fuzz
#define TRACKING_COMPRESSOR_ENABLE 1
/// @brief 1 = the drive follower after the clippers: the drive/fuzz output level follows the compressed input
#define DRIVE_FOLLOW_ENABLE 1
/// @brief 1 = fuzz grit at the top of the drive pot (configFuzzGrit): second stage gate, offset,
/// extra gain, upper-mid rasp. off: its dead zone gave the fuzz a bitcrushed edge
#define FUZZ_GRIT_ENABLE 0
/// @brief 1 = grit on the delay and reverb (configSpaceGrit): overdriven sends and wet rasp
#define SPACE_GRIT_ENABLE 1
/// @brief 1 = the space grit also dirties the delay (its send and repeats). 0 = reverb only
#define SPACE_GRIT_ON_DELAY 0
/// @brief 1 = the 2 kHz feedback guard on the output (configFeedbackGuard): fixed and dynamic cut,
/// and the compressor lift pulled down on a feedback tone
#define FEEDBACK_GUARD_ENABLE 1

/// @brief feedback passes at which repeats reach full darkening
#define RECENCY_FULL 12.0f
/// @brief cutoff reduction at full darkening. 0 = off: every repeat has the same tone (was 0.6)
#define RECENCY_MAXDARK 0.0f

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
/// @brief grit at the top of the drive pot (configFuzzGrit = 1): a dead zone at the second stage's
/// input, of the interstage swing (about +/-1), like a starved transistor cutting off near zero: gaps
/// and a ripping edge. more = rougher, sputters sooner as notes decay
#define FUZZ_GRIT_GATE 0.2f
/// @brief grit: offset into the second stage, of the interstage swing, so its halves clip differently
#define FUZZ_GRIT_SECOND_BIAS 0.1f
/// @brief grit: extra fuzz gain, 1.6 = 4 dB
#define FUZZ_GRIT_GAIN 1.6f
/// @brief grit: more of the fuzz gain, in dB, to the second stage, so it squares harder
#define FUZZ_GRIT_SECOND_SHARE 0.08f
/// @brief grit: upper-mid boost after the clipping, where the rasp is, under the fizz the low pass
/// takes off. 1.4 = 3 dB over FUZZ_GRIT_PRESENCE_LOW_HZ to _HIGH_HZ
#define FUZZ_GRIT_PRESENCE 1.4f
#define FUZZ_GRIT_PRESENCE_LOW_HZ 1200.0f
#define FUZZ_GRIT_PRESENCE_HIGH_HZ 3500.0f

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
/// fall move to these, for more sustain. 0.001 = 60 dB under the peak
#define TRACKING_COMPRESSOR_RATIO_TOP 20.0f
#define TRACKING_COMPRESSOR_THRESHOLD_TOP 0.001f
#define TRACKING_COMPRESSOR_REFERENCE_FALL_TOP_DB 0.3f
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
/// @brief most gain at the top of the fuzz (with the other _TOP values). more = longer sustain, more noise
#define TRACKING_COMPRESSOR_GAIN_MAX_TOP 100.0f
#define TRACKING_COMPRESSOR_GAIN_MIN 0.03f
/// @brief dry input level under which the compressor's lift fades out, so the noise between notes
/// isn't raised. -48 dBFS; set it about 6 dB over the idle input noise (inPeak / 8388607 in Live Watch
/// with nothing played). higher = less noise, notes let go sooner
#define TRACKING_COMPRESSOR_LIFT_FLOOR 0.0035f
/// @brief dB of lift taken away per dB the input is under the floor: 2 = the 40 dB top lift is gone
/// 20 dB under it
#define TRACKING_COMPRESSOR_LIFT_FADE 2.0f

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

/// @brief envelope filter (configEnvelopeFilter) on the drive/fuzz, following the tracking compressor: a
/// 2-pole low pass, closed (WARM_ATTACK_CLOSED_HZ) while the compressor holds the note down, at the
/// pick, opening (to WARM_ATTACK_OPEN_HZ) as it lifts the decay; and as it opens a high pass
/// (ENVELOPE_HIGHPASS_HZ) fades in to replace it. warm on the pick, brighter and thinner as it rings
/// @brief closed low pass at the pick: WARM_ATTACK_CLOSED_HZ at tone 0.2 and under, rising to
/// WARM_ATTACK_CLOSED_BRIGHT_HZ at tone 0.8 (spread in octaves)
#define WARM_ATTACK_CLOSED_HZ 1400.0f
#define WARM_ATTACK_CLOSED_BRIGHT_HZ 3500.0f
#define WARM_ATTACK_OPEN_HZ 10000.0f
/// @brief compressor lift at which the filter is fully open: about a second into a ringing note
#define WARM_ATTACK_OPEN_LIFT_DB 7.0f
/// @brief 2-pole high pass the envelope filter fades in as the note rings (fully in when the low pass is
/// fully open). higher = thinner ring
#define ENVELOPE_HIGHPASS_HZ 600.0f
/// @brief swell (configSwell): picks fade in. the gain is a slow follower of the input level (rising
/// with time constant SWELL_OPEN_MS, falling at once) over the fast one, so a new pick starts at
/// SWELL_FLOOR (-30 dB) and fades in over about 2x SWELL_OPEN_MS; held and decaying notes untouched
#define SWELL_FLOOR 0.03f
#define SWELL_OPEN_MS 400.0f
/// @brief release of the swell's fast follower (it rises at once). longer = less ripple on low notes
#define SWELL_RELEASE_MS 300.0f
/// @brief envelope filter amount from the drive or the chorus alone; both together give the full amount
#define ENVELOPE_FILTER_SINGLE 0.65f
/// @brief how fast the filter follows: closes in about this on a pick, opens over this as the note decays
#define WARM_ATTACK_CLOSE_MS 2.0f
#define WARM_ATTACK_OPEN_MS 120.0f

/// @brief drive stage output gain at config = 1, 18 dB. 0 gives the inverse
#define DRIVE_OUTPUT_GAIN_MAX 8.0f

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
/// @brief 2-pole low-pass on the chorus output, and at the top of the chorus range (warmer)
#define CHORUS_WET_HZ 4500.0f
#define CHORUS_WET_WARM_HZ 2800.0f
/// @brief gentle high-pass on the chorus output
#define CHORUS_WET_HIGHPASS_HZ 150.0f
/// @brief fastest change of the chorus centre delay, samples per sample. 0.0005 = under 1 cent
#define CHORUS_CENTRE_GLIDE 0.0005f

/// @brief flanger line samples per channel, a power of two, 21 ms
#define FLANGER_LENGTH 1024u
/// @brief shortest flanger delay, 0.5 ms: the top of the sweep
#define FLANGER_DELAY_MIN (0.0005f * SAMPLE_SPEED)
/// @brief longest flanger delay at depth = 1, 8 ms: the bottom of the sweep
#define FLANGER_DELAY_MAX (0.008f * SAMPLE_SPEED)
/// @brief flanger LFO rate at speed = 0 and 1, Hz
#define FLANGER_RATE_MIN 0.1f
#define FLANGER_RATE_MAX 0.6f
/// @brief flanger feedback at feedback = 1, must stay below 1
#define FLANGER_FEEDBACK_MAX 0.85f
/// @brief stereo outputs: how far apart the two sides' sweeps run, of a cycle. 0.5 = opposite, one side
/// sweeping up as the other sweeps down, the widest whoosh. mono keeps the sides in step (flanger) or a
/// quarter apart (chorus), since they're summed
#define CHORUS_STEREO_PHASE 0.5f
#define FLANGER_STEREO_PHASE 0.5f
/// @brief stereo outputs: the chorus wet's left-right difference times this, 2 = 6 dB wider. its sum (what
/// mono hears) is unchanged
#define CHORUS_STEREO_WIDTH 2.0f
/// @brief scales the chorus modulation depth everywhere. 0.85 = a little less swing than the configs give
#define CHORUS_DEPTH_TRIM 0.85f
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
/// @brief delay time wobble at wow = 1, +/- 2 ms, and its rate: about 9 cents of tape wow at wow = 1
#define DELAY_WOW_MAX (0.002f * SAMPLE_SPEED)
#define DELAY_WOW_RATE_HZ 0.4f
/// @brief delay feedback with the space loops fully driven: well past unity, so the repeats build
/// into self-oscillation, held by the loop saturation
#define DELAY_FEEDBACK_DRIVEN 0.99f

/// @brief pan modes: change in position per repeat at pan speed = 1
#define PAN_STEP_MAX 0.5f

/// @brief feedback guard on the output: a peaking cut around FEEDBACK_CUT_HZ, the region that rings
/// with high gain and long feedback. FEEDBACK_CUT_STATIC_DB with the guard fully in, deepening by
/// up to FEEDBACK_CUT_MAX_DB in all while that region rings
#define FEEDBACK_CUT_HZ 2000.0f
#define FEEDBACK_CUT_Q 1.4f
#define FEEDBACK_CUT_STATIC_DB 2.0f
#define FEEDBACK_CUT_MAX_DB 12.0f
/// @brief the extra cut follows the share of the output power in a narrow band there (Q
/// FEEDBACK_DETECT_Q), measured before the cut: none under FEEDBACK_SHARE_START_DB, rising to the
/// full FEEDBACK_CUT_MAX_DB at FEEDBACK_SHARE_FULL_DB. normal playing sits around -15 to -29 dB, so it
/// already cuts a little; a ringing tail or feedback tone takes over the output and gets it all
#define FEEDBACK_DETECT_Q 3.0f
#define FEEDBACK_SHARE_START_DB -22.0f
#define FEEDBACK_SHARE_FULL_DB -8.0f
/// @brief averaging of the band and output power for the detector
#define FEEDBACK_DETECT_MS 150.0f
/// @brief how fast the extra cut deepens, and eases back, dB per second. fast attack: feedback builds quickly
#define FEEDBACK_ATTACK_DB 20.0f
#define FEEDBACK_RELEASE_DB 3.0f
/// @brief once the band clearly takes over the output (a feedback tone, not playing), the
/// compressor's lift is also pulled down, by up to FEEDBACK_LIFT_CUT_DB from FEEDBACK_LIFT_START_DB to
/// FEEDBACK_LIFT_FULL_DB of share: the lift is most of the loop gain that keeps a howl going, which
/// an EQ cut alone can't beat at high drive. normal playing peaks around -16 dB and never reaches it
#define FEEDBACK_LIFT_CUT_DB 30.0f
#define FEEDBACK_LIFT_START_DB -12.0f
#define FEEDBACK_LIFT_FULL_DB -4.0f
/// @brief output power under which the detector doesn't act (silence), -70 dBFS
#define FEEDBACK_DETECT_FLOOR 1e-7f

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
#define REVERB_FEEDBACK_MAX 0.935f
/// @brief line feedback with the space loops fully driven, past unity: the tail builds into a wall,
/// held by the loop saturation
#define REVERB_FEEDBACK_DRIVEN 0.99f
/// @brief slow drift of each reverb line's length at modulation = 1, +/- samples, so the tail
/// shimmers a little instead of ringing static. also sets the extra line memory
#define REVERB_MODULATION_MAX_SAMPLES 8u
/// @brief drift rate of the first line; the others run faster by REVERB_MODULATION_SPREAD each
#define REVERB_MODULATION_RATE_HZ 0.3f
#define REVERB_MODULATION_SPREAD 1.31f
/// @brief saturation level in the delay and reverb feedback loops, from barely driven (LIGHT) to
/// fully driven (DRIVEN). lower = harder distortion
#define SPACE_CLIP_LEVEL_LIGHT 1.0f
/// @brief grit on the delay and reverb (configSpaceGrit = 1). the sends are overdriven, unevenly, into
/// SPACE_GRIT_SEND_LEVEL: SPACE_GRIT_SEND_DRIVE more gain, SPACE_GRIT_SEND_BIAS offset (in units of the
/// level) so the halves clip differently. high passed after, so the offset doesn't build in the loops
#define SPACE_GRIT_SEND_LEVEL 0.25f
#define SPACE_GRIT_SEND_DRIVE 8.0f
#define SPACE_GRIT_SEND_BIAS 0.6f
#define SPACE_GRIT_SEND_HIGHPASS_HZ 40.0f
/// @brief low passes around the send overdrive: before it, and 4-pole after it, so the grit stays
/// out of the fizz band
#define SPACE_GRIT_SEND_PRE_LOWPASS_HZ 3000.0f
#define SPACE_GRIT_SEND_LOWPASS_HZ 4000.0f
/// @brief grit: upper-mid lift on the repeats and the reverb output, 2 = 6 dB over
/// FUZZ_GRIT_PRESENCE_LOW_HZ to _HIGH_HZ
#define SPACE_GRIT_PRESENCE 2.0f
#define SPACE_CLIP_LEVEL_DRIVEN 0.03f
/// @brief low-pass cutoff in the feedback at tone = 0
#define REVERB_TONE_MIN_HZ 1650.0f
/// @brief low-pass cutoff at tone = 1, as a multiple of the minimum
#define REVERB_TONE_RATIO 8.0f
/// @brief level into the reverb lines
#define REVERB_INPUT_GAIN 0.30f
/// @brief stereo: how much of the input's left-right difference goes straight into the reverb lines,
/// so reflections come back on the side the sound came from (the ping-pong and wide chorus carry on
/// into the tail). 0 = mono in, as before
#define REVERB_STEREO_INPUT 1.0f
/// @brief stereo: the reverb's left-right difference times this, 2 = 6 dB wider. its sum is unchanged
#define REVERB_STEREO_WIDTH 1.5f
/// @brief stereo: the reverb return bounces between the speakers, ping-pong style: at the top of the
/// reverb pot it swings to REVERB_BOUNCE_DEPTH of the way to each side (0.8 = +5 / -14 dB), a full
/// left-right cycle every two tap repeats, or at REVERB_BOUNCE_FREE_HZ with no tempo set. left gains
/// what right loses, so mono barely changes
#define REVERB_BOUNCE_DEPTH 0.3f
#define REVERB_BOUNCE_FREE_HZ 0.4f
/// @brief how square the bounce is: the sine is scaled by this and clipped, so it dwells on each side
/// and swings across quickly. 1 = plain sine
#define REVERB_BOUNCE_SQUARENESS 1.8f

/// @brief output held silent at start-up while the filters, compressor and follower settle on
/// the real input, then faded in, so starting the pedal doesn't pop
#define DSP_START_MUTE_MS 100.0f
#define DSP_START_FADE_MS 200.0f

/// @brief puts a function in ITCM, zero wait states. main() copies the section from flash at boot
#define DSP_FAST_CODE __attribute__((section(".itcm_text")))
/// @brief puts a table read every sample in DTCM (.data, copied at startup) rather than flash
#define DSP_FAST_DATA __attribute__((section(".data.dsp_tables")))

/// @brief clears the delay line. call before audio starts
void Init_Effects(void);

/// @brief processes one block of FRAMES samples. mono in (left slot), stereo out
void dsp_block(const int32_t *in, int32_t *out);

/// @brief mutes the output and fades it back in (DSP_START_MUTE_MS, then DSP_START_FADE_MS), as at
/// start-up. call after restarting audio
void Effects_Fade_In(void);

#endif
