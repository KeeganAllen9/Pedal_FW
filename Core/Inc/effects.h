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

/// @brief 1 = the tracking compressor before the drive
#define TRACKING_COMPRESSOR_ENABLE 1
/// @brief 1 = the drive follower after the clippers: the drive output level follows the compressed input
#define DRIVE_FOLLOW_ENABLE 1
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
/// @brief share of the overdrive's input from the tracking compressor, the rest the plain guitar: more
/// sustain and a more even clip, keeping some of the pick's dynamics
#define OVERDRIVE_COMPRESSED_SHARE 0.5f
/// @brief offset into the overdrive's clipping, of its clip level: the halves of the wave clip
/// differently, adding even harmonics. 0 = symmetric
#define OVERDRIVE_BIAS 0.3f

/// @brief tracking compressor threshold, as a fraction of the recent peak input.
/// 0.02 = 34 dB under it. lower = more sustain: a decaying note is lifted by up to
/// (1 - 1/ratio) times this depth, 23 dB at ratio 3
#define TRACKING_COMPRESSOR_THRESHOLD 0.02f
/// @brief compression ratio above the threshold
#define TRACKING_COMPRESSOR_RATIO 3.0f
/// @brief the reference follows each input peak, then falls this fast, dB per second. lower = more
/// sustain, but quieter playing after a loud passage is lifted for longer
#define TRACKING_COMPRESSOR_REFERENCE_FALL_DB 3.0f
/// @brief with the heaviest compression (configTrackingCompressorTop = 1) the ratio, threshold depth and reference
/// fall move to these, for more sustain. 0.001 = 60 dB under the peak
#define TRACKING_COMPRESSOR_RATIO_TOP 20.0f
#define TRACKING_COMPRESSOR_THRESHOLD_TOP 0.001f
#define TRACKING_COMPRESSOR_REFERENCE_FALL_TOP_DB 0.3f
/// @brief level detectors (compressor attack and release)
#define TRACKING_COMPRESSOR_ATTACK_MS 15.0f
/// @brief detector attack with the heaviest compression (configTrackingCompressorTop = 1): faster, so a
/// new pick into a lifted tail is caught before it bursts through
#define TRACKING_COMPRESSOR_ATTACK_TOP_MS 1.0f
#define TRACKING_COMPRESSOR_RELEASE_MS 80.0f
/// @brief smoothing of the gain, keeps the detector ripple out of the tone
#define TRACKING_COMPRESSOR_SMOOTH_MS 3.0f
/// @brief compressor gain limits, +24 dB and -30 dB
#define TRACKING_COMPRESSOR_GAIN_MAX 16.0f
/// @brief most gain with the heaviest compression (with the other _TOP values). more = longer sustain, more noise
#define TRACKING_COMPRESSOR_GAIN_MAX_TOP 100.0f
#define TRACKING_COMPRESSOR_GAIN_MIN 0.03f
/// @brief dry input level under which the compressor's lift fades out, so the noise between notes
/// isn't raised. -48 dBFS; set it about 6 dB over the idle input noise (inPeak / 8388607 in Live Watch
/// with nothing played). higher = less noise, notes let go sooner
#define TRACKING_COMPRESSOR_LIFT_FLOOR 0.0035f
/// @brief dB of lift taken away per dB the input is under the floor: 2 = the 40 dB top lift is gone
/// 20 dB under it
#define TRACKING_COMPRESSOR_LIFT_FADE 2.0f

/// @brief drive follower: drive output peak against the compressed input peak. 1.74 = +4.8 dB
#define DRIVE_FOLLOW_LEVEL 1.33f
/// @brief drive follower level detectors (both). the gain's rise slows to DRIVE_FOLLOW_ATTACK_SLOW_MS
/// with configDriveFollowAttack (the Comp pot), taking the pick out of the attack
#define DRIVE_FOLLOW_ATTACK_MS 1.0f
#define DRIVE_FOLLOW_ATTACK_SLOW_MS 25.0f
/// @brief follower gain rise once the follower is fully in, at configDriveFollowAttack 0. slower = softer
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

/// @brief envelope filter (configEnvelopeFilter) on the drive, following the tracking compressor: a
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
/// @brief how far the high pass replaces the low pass when fully open. 1 takes the fundamental away
/// entirely, and the ringing note, left with only harmonics that die fast, drops away like a gate;
/// 0.8 leaves the lows 14 dB down, for the makeup to bring back
#define ENVELOPE_HIGHPASS_DEPTH 0.8f
/// @brief how slowly the envelope filter closes once the note sinks under the compressor's noise floor
/// (TRACKING_COMPRESSOR_LIFT_FLOOR), instead of snapping shut on the tail
#define WARM_ATTACK_TAIL_CLOSE_MS 800.0f
/// @brief high shelf the envelope filter brings up with the high pass as the note rings: ENVELOPE_SHELF_GAIN
/// above ENVELOPE_SHELF_HZ when fully open. 1.4 = +3 dB
#define ENVELOPE_SHELF_HZ 2500.0f
#define ENVELOPE_SHELF_GAIN 1.4f
/// @brief low shelf on the pick, while the envelope filter is closed: ENVELOPE_PICK_LOW_GAIN below
/// ENVELOPE_PICK_LOW_HZ, going away as it opens. 1.6 = +4 dB
#define ENVELOPE_PICK_LOW_HZ 250.0f
#define ENVELOPE_PICK_LOW_GAIN 1.6f
/// @brief envelope filter makeup: the high pass takes the note's fundamental away, which was most of
/// its sustain, so its level is matched back to the unfiltered note's (followers at
/// ENVELOPE_MAKEUP_MS), lifting by up to ENVELOPE_MAKEUP_MAX (5 = +14 dB), never cutting
#define ENVELOPE_MAKEUP_MS 40.0f
#define ENVELOPE_MAKEUP_MAX 5.0f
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
/// @brief 2-pole low-pass on the chorus output: from DARK at Tone 0 to BRIGHT at Tone 1 (exponential)
#define CHORUS_WET_DARK_HZ 1500.0f
#define CHORUS_WET_BRIGHT_HZ 12000.0f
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
/// @brief delay ducking (configDelayDuck = 1): the repeats down by DELAY_DUCK_DB on a fresh pick, coming
/// back as the dry falls under its recent peak, fully by DELAY_DUCK_RANGE_DB under it. no ducking under
/// DELAY_DUCK_FLOOR (the noise between notes)
#define DELAY_DUCK_DB 9.0f
#define DELAY_DUCK_RANGE_DB 18.0f
#define DELAY_DUCK_FLOOR 0.002f
/// @brief delay time with no tap tempo set: a slapback
#define DELAY_DEFAULT_MS 140.0f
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
#define FEEDBACK_CUT_STATIC_DB 1.0f
#define FEEDBACK_CUT_MAX_DB 9.0f
/// @brief the extra cut follows the share of the output power in a narrow band there (Q
/// FEEDBACK_DETECT_Q), measured before the cut: none under FEEDBACK_SHARE_START_DB, rising to the
/// full FEEDBACK_CUT_MAX_DB at FEEDBACK_SHARE_FULL_DB. normal playing sits around -15 to -29 dB, so it
/// already cuts a little; a ringing tail or feedback tone takes over the output and gets it all
#define FEEDBACK_DETECT_Q 3.0f
#define FEEDBACK_SHARE_START_DB -17.0f
#define FEEDBACK_SHARE_FULL_DB -8.0f
/// @brief averaging of the band and output power for the detector
#define FEEDBACK_DETECT_MS 150.0f
/// @brief how fast the extra cut deepens, and eases back, dB per second. fast attack: feedback builds quickly
#define FEEDBACK_ATTACK_DB 20.0f
#define FEEDBACK_RELEASE_DB 4.0f
/// @brief once the band clearly takes over the output (a feedback tone, not playing), the
/// compressor's lift is also pulled down, by up to FEEDBACK_LIFT_CUT_DB from FEEDBACK_LIFT_START_DB to
/// FEEDBACK_LIFT_FULL_DB of share: the lift is most of the loop gain that keeps a howl going, which
/// an EQ cut alone can't beat at high drive. normal playing peaks around -16 dB and never reaches it
#define FEEDBACK_LIFT_CUT_DB 20.0f
#define FEEDBACK_LIFT_START_DB -12.0f
#define FEEDBACK_LIFT_FULL_DB -4.0f
/// @brief howl guard (any frequency): with no pick for HOWL_NO_PICK_MS and the plain guitar's level
/// holding (at least HOWL_DECAY_RATIO of its HOWL_SLOW_MS follower, where a ringing note has fallen
/// under it), the compressor's lift comes down at HOWL_ATTACK_DB per second, up to HOWL_CUT_MAX_DB. the
/// next pick resets it; in the noise it eases back at HOWL_RELEASE_DB. a pick: the instant follower
/// over HOWL_PICK_LEVEL and HOWL_PICK_RATIO times its level a block before
#define HOWL_NO_PICK_MS 400.0f
/// @brief and the level must hold for this long without a break before it acts; once it has, it
/// keeps going until a pick or the noise
#define HOWL_HOLD_MS 300.0f
#define HOWL_SLOW_MS 300.0f
#define HOWL_DECAY_RATIO 0.98f
#define HOWL_ATTACK_DB 20.0f
#define HOWL_RELEASE_DB 6.0f
#define HOWL_CUT_MAX_DB 40.0f
/// @brief howl guard floor: under this the input is noise, not a howl, and the cut eases back (-70 dBFS)
#define HOWL_FLOOR 0.0003f
#define HOWL_PICK_LEVEL 0.003f
#define HOWL_PICK_RATIO 1.5f
/// @brief output power under which the detector doesn't act (silence), -70 dBFS
#define FEEDBACK_DETECT_FLOOR 1e-7f

/// @brief split point of the output tilt
#define OUTPUT_TILT_HZ 600.0f
/// @brief high gain at output tone = 1 and low gain at 0, 6 dB. the other side gets the inverse
#define OUTPUT_TILT_MAX 3.0f
/// @brief treble boost (configTreble = 1): a high shelf over OUTPUT_TREBLE_HZ, 2 = +6 dB
#define OUTPUT_TREBLE_HZ 4000.0f
#define OUTPUT_TREBLE_MAX 2.0f
/// @brief output level where the safety limiter starts, 70% of full scale
#define OUTPUT_LIMIT_KNEE 0.7f

/// @brief feedback delay lines in the reverb, mixed into each other
#define REVERB_LINE_COUNT 4
/// @brief micro pitch shifter: line length (power of 2), the crossfade window (40 ms: longer = smoother,
/// less flutter) and the shortest delay read, so the taps never reach the write
#define PITCH_LENGTH 4096u
#define PITCH_WINDOW 1920u
#define PITCH_MIN_DELAY 64u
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
#define SPACE_CLIP_LEVEL_DRIVEN 0.03f
/// @brief low-pass cutoff in the feedback at tone = 0
#define REVERB_TONE_MIN_HZ 1650.0f
/// @brief low-pass cutoff at tone = 1, as a multiple of the minimum
#define REVERB_TONE_RATIO 8.0f
/// @brief 80s plate (configReverbPlate = 1): decay at least this (about 2 s), size config this (lines
/// at 75%: denser), diffusion this much more (0.6 -> 0.72 allpass gain), and the input low-cut (2-pole)
#define REVERB_PLATE_DECAY 0.88f
#define REVERB_PLATE_SIZE -0.5f
#define REVERB_PLATE_DIFFUSION 0.2f
#define REVERB_PLATE_LOWCUT_HZ 300.0f
/// @brief level into the reverb lines
#define REVERB_INPUT_GAIN 0.30f
/// @brief stereo: how much of the input's left-right difference goes straight into the reverb lines,
/// so reflections come back on the side the sound came from (the ping-pong and wide chorus carry on
/// into the tail). 0 = mono in, as before
#define REVERB_STEREO_INPUT 1.0f
/// @brief stereo: the reverb's left-right difference times this, 2 = 6 dB wider. its sum is unchanged
#define REVERB_STEREO_WIDTH 1.5f
/// @brief stereo: the reverb return bounces between the speakers, ping-pong style: at full bounce
/// (configReverbBounce) it swings to REVERB_BOUNCE_DEPTH of the way to each side (0.8 = +5 / -14 dB), a full
/// left-right cycle every two tap repeats, or at REVERB_BOUNCE_FREE_HZ with no tempo set. left gains
/// what right loses, so mono barely changes
#define REVERB_BOUNCE_DEPTH 0.3f
#define REVERB_BOUNCE_FREE_HZ 0.4f
/// @brief how square the bounce is: the sine is scaled by this and clipped, so it dwells on each side
/// and swings across quickly. 1 = plain sine
#define REVERB_BOUNCE_SQUARENESS 1.8f
/// @brief pan modes, reverb jump (in place of the bounce): each pick puts the tail on the origin side
/// (away from the pan direction); it holds there REVERB_JUMP_HOLD_REPEATS tap repeats
/// (REVERB_JUMP_HOLD_FREE_MS without a tempo), then moves over: the near side fades in with time
/// constant REVERB_JUMP_MS, while the origin side stays up REVERB_JUMP_LINGER_MS longer before fading
/// out the same way. a pick brings it back to the origin with time constant REVERB_JUMP_RETURN_MS.
/// a pick: the dry input over REVERB_JUMP_PICK_LEVEL and REVERB_JUMP_PICK_RATIO times its level a
/// block before, at least REVERB_JUMP_RETRIGGER_MS after the last
#define REVERB_JUMP_HOLD_REPEATS 1.5f
#define REVERB_JUMP_HOLD_FREE_MS 450.0f
#define REVERB_JUMP_MS 250.0f
#define REVERB_JUMP_LINGER_MS 250.0f
#define REVERB_JUMP_RETURN_MS 85.0f
#define REVERB_JUMP_PICK_LEVEL 0.003f
#define REVERB_JUMP_PICK_RATIO 1.5f
#define REVERB_JUMP_RETRIGGER_MS 80.0f
/// @brief pan modes: each pick goes to the other of two reverb tanks, so the last tail keeps its place.
/// a tank not being fed is skipped once its output peak (left plus right) is under this
#define REVERB_TANK_SILENT 1e-6f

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
