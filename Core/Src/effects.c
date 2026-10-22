#include "effects.h"
#include "ioState.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

const float FLOAT_0_0 = 0.0f;
const float FLOAT_0_25 = 0.25f;
const float FLOAT_0_5 = 0.5f;
const float FLOAT_0_75 = 0.75f;
const float FLOAT_1_0 = 1.0f;

// effect parameters -------------------------------------------------------------
// every config points at a value from 0 to 1 (a pot or a FLOAT_ constant)

/// @brief scale applied onto the dry -> wet conversion into delay
const volatile float* configDelayStrength = &FLOAT_1_0;

/// @brief length between delay replaying
const volatile float* configDelayLength = &FLOAT_0_0;

const volatile float* configDelaySustain = &FLOAT_0_0;

/// @brief brightness of the repeats, 0 = dark, 1 = bright
const volatile float* configDelayTone = &FLOAT_0_5;

/// @brief level of the repeats added on top of the chorus output
const volatile float* configDelayMix = &FLOAT_0_5;

const volatile float* configChorusModulationScale = &FLOAT_0_0;

const volatile float* configChorusModulationSpeed = &FLOAT_0_0;

const volatile float* configChorusFeedbackStrength = &FLOAT_0_0;

const volatile float* configChorusFeedbackLength = &FLOAT_0_0;

/// @brief dry -> chorus crossfade, 0.5 = classic chorus
const volatile float* configChorusMix = &FLOAT_0_5;

/// @brief STEREO_PANLEFT / STEREO_PANRIGHT: how far each repeat steps towards the side
const volatile float* configPanSpeed = &FLOAT_0_5;

// code for effects module -------------------------------------------------------------

__attribute__((section(".delay_ram"), aligned(32))) static float   dly[DE_LEN];
__attribute__((section(".delay_ram"), aligned(32))) static uint8_t dly_age[DE_LEN];

static float chL[CH_LEN];
static float chR[CH_LEN];

volatile uint32_t pedal_cycles_last;
volatile uint32_t pedal_cycles_max;

/* ------------------------------------------------------------------------ */
/* DSP state                                                                */
/* ------------------------------------------------------------------------ */
typedef struct { float v, dv; } ramp_t;

static inline void ramp_set(ramp_t *r, float target)
{
    r->dv = (target - r->v) * (1.0f / (float)FRAMES);
}

static inline float ramp_next(ramp_t *r)
{
    r->v += r->dv;
    return r->v;
}

/* Control values in DSP units, converted from the 0..1 configs. */
typedef struct {
    float dly;        /* delay time, samples                               */
    float fb;         /* delay feedback, 0 .. DE_MAX_SUSTAIN               */
    float send;       /* level into the delay line, 0 .. 1                 */
    float tone;       /* repeat brightness, 0 .. 1                         */
    float dmix;       /* repeat level, 0 .. 1                              */
    float dep;        /* chorus depth, 0 .. 1                              */
    float rate;       /* chorus LFO, Hz                                    */
    float xf;         /* chorus crossfeed, 0 .. CH_XF_MAX                  */
    float chc;        /* chorus centre delay, samples                      */
    float cmix;       /* chorus dry/wet, 0 .. 1                            */
    float pan;        /* pan step per repeat, 0 .. PAN_STEP_MAX            */
} ctrl_t;

static struct {
    uint32_t cw;                         /* chorus write index                  */
    uint32_t dw;                         /* delay write index                   */
    float    lfo;                        /* chorus LFO phase, 0 .. 1            */
    float    fb_lp;                      /* feedback low-pass state             */
    float    dc_x1, dc_y1;               /* input DC blocker state              */

    /* smoothed control values (updated once per block) */
    ctrl_t   s;

    /* per-sample linear ramps toward those values */
    ramp_t r_dly, r_fb, r_send, r_dmix, r_cmix, r_xf, r_cl, r_cr;
} st;

#define SM_FAST   0.15f     /* block-rate smoothing for level-type controls     */
#define SM_SLOW   0.01f     /* delay time glide, about 65 ms: tape-like pitch bend */
#define DC_R      0.9987f   /* input DC blocker, about 10 Hz corner at 48 kHz    */

static inline float clampf(float x, float lo, float hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

static inline float read_config(const volatile float *cfg)
{
    return clampf(*cfg, 0.0f, 1.0f);
}

/* Stereo mode actually in use: a mono output connection forces mono. */
static inline stereo_state_t active_stereo_mode(void)
{
    return (ioState == IO_STATE_ENABLED_MONO) ? STEREO_DISABLED : stereoState;
}

/* Snapshot every config and map it to DSP units. Called once per block. */
static void read_configs(ctrl_t *c, stereo_state_t mode)
{
    c->dly  = DE_MIN_SAMPLES * powf(DE_MAX_SAMPLES / DE_MIN_SAMPLES, read_config(configDelayLength));
    c->fb   = DE_MAX_SUSTAIN * read_config(configDelaySustain);
    c->send = read_config(configDelayStrength);
    c->tone = read_config(configDelayTone);
    c->dmix = read_config(configDelayMix);
    c->dep  = read_config(configChorusModulationScale);
    c->rate = CH_RATE_MIN * powf(CH_RATE_MAX / CH_RATE_MIN, read_config(configChorusModulationSpeed));
    c->xf   = CH_XF_MAX * read_config(configChorusFeedbackStrength);
    c->chc  = CH_DELAY_MIN + (CH_DELAY_MAX - CH_DELAY_MIN) * read_config(configChorusFeedbackLength);
    c->cmix = read_config(configChorusMix);
    c->pan  = PAN_STEP_MAX * read_config(configPanSpeed);

    /* ping-pong loops through the line at twice the delay time */
    if (mode == STEREO_PINGPONG) c->dly = fminf(c->dly, 0.5f * DE_MAX_SAMPLES);
}

/* VERIFY: this assumes the 24-bit sample sits in the LOW 24 bits of each
 * 32-bit word. Check with a loopback test. If the level is wrong by a factor
 * of 256, the data is left-aligned: remove the shifts here. */
static inline float s24_to_f(int32_t w)
{
    /* sign-extend from bit 23; the shift goes through unsigned because
     * left-shifting a negative signed value is undefined in C */
    return (float)(((int32_t)((uint32_t)w << 8)) >> 8) * (1.0f / 8388608.0f);
}

static inline int32_t f_to_s24(float x)
{
    if (x > 0.999999f)  x = 0.999999f;
    if (x < -1.0f)      x = -1.0f;
    return (int32_t)(x * 8388607.0f);
}

/* Linear-interpolated read, d samples behind write index w (d >= 1). */
static inline float ch_read(const float *b, uint32_t w, float d)
{
    float rp = (float)w - d;
    if (rp < 0.0f)              rp += (float)CH_LEN;
    if (rp >= (float)CH_LEN)    rp -= (float)CH_LEN;
    uint32_t i0 = (uint32_t)rp;
    uint32_t i1 = (i0 + 1u) & CH_MASK;
    float fr = rp - (float)i0;
    return b[i0] + fr * (b[i1] - b[i0]);
}

/* Delay-line read. Returns the interpolated sample and, if age_out is not
 * null, the interpolated recency byte of the two neighbouring samples. */
static inline float dl_read(uint32_t w, float d, float *age_out)
{
    float rp = (float)w - d;
    if (rp < 0.0f)                  rp += (float)DE_LEN;
    if (rp >= (float)DE_LEN)        rp -= (float)DE_LEN;
    uint32_t i0 = (uint32_t)rp;
    uint32_t i1 = (i0 + 1u == DE_LEN) ? 0u : i0 + 1u;
    float fr = rp - (float)i0;
    if (age_out) {
        float a0 = (float)dly_age[i0];
        float a1 = (float)dly_age[i1];
        *age_out = a0 + fr * (a1 - a0);
    }
    return dly[i0] + fr * (dly[i1] - dly[i0]);
}

static void prof_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->LAR = 0xC5ACCE55u;                 /* Cortex-M7 needs the DWT unlocked */
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void Init_Effects(void)
{
    memset(chL, 0, sizeof chL);
    memset(chR, 0, sizeof chR);
    memset(dly, 0, sizeof dly);
    memset(dly_age, 0, sizeof dly_age);
    memset(&st, 0, sizeof st);

    read_configs(&st.s, active_stereo_mode());

    /* Start the ramps at their targets so the first block does not glide. */
    st.r_dly.v  = st.s.dly;
    st.r_fb.v   = st.s.fb;
    st.r_send.v = st.s.send;
    st.r_dmix.v = st.s.dmix;
    st.r_cmix.v = st.s.cmix;
    st.r_xf.v   = st.s.xf;
    st.r_cl.v   = st.s.chc;
    st.r_cr.v   = st.s.chc;

    pedal_cycles_last = 0;
    pedal_cycles_max  = 0;
    prof_init();
}

/* The effects chain: FRAMES samples. Mono in (left slot), stereo out. */
__attribute__((unused)) static void dsp_effects(const int32_t *in, int32_t *out)
{
    /* ---- block-rate control: snapshot configs, smooth, set up ramps ---- */
    stereo_state_t mode = active_stereo_mode();
    ctrl_t t;
    read_configs(&t, mode);

    st.s.dly  += SM_SLOW * (t.dly  - st.s.dly);
    st.s.chc  += SM_SLOW * (t.chc  - st.s.chc);
    st.s.fb   += SM_FAST * (t.fb   - st.s.fb);
    st.s.send += SM_FAST * (t.send - st.s.send);
    st.s.tone += SM_FAST * (t.tone - st.s.tone);
    st.s.dmix += SM_FAST * (t.dmix - st.s.dmix);
    st.s.dep  += SM_FAST * (t.dep  - st.s.dep);
    st.s.rate += SM_FAST * (t.rate - st.s.rate);
    st.s.xf   += SM_FAST * (t.xf   - st.s.xf);
    st.s.cmix += SM_FAST * (t.cmix - st.s.cmix);
    st.s.pan  += SM_FAST * (t.pan  - st.s.pan);

    ramp_set(&st.r_dly,  st.s.dly);
    ramp_set(&st.r_fb,   st.s.fb);
    ramp_set(&st.r_send, st.s.send);
    ramp_set(&st.r_dmix, st.s.dmix);
    ramp_set(&st.r_cmix, st.s.cmix);
    ramp_set(&st.r_xf,   st.s.xf);

    /* Chorus LFO: one sine per channel per block, ramped linearly inside the
     * block. 90 degrees apart gives the stereo spread. */
    st.lfo += st.s.rate * ((float)FRAMES / SAMPLE_SPEED);
    if (st.lfo >= 1.0f) st.lfo -= 1.0f;
    float depth = st.s.dep * CH_DEPTH_MAX;
    float ph    = 2.0f * PI_F * st.lfo;
    ramp_set(&st.r_cl, st.s.chc + depth * sinf(ph));
    ramp_set(&st.r_cr, st.s.chc + depth * sinf(ph + 0.5f * PI_F));

    /* Feedback low-pass: tone 0..1 -> 800 Hz .. 8 kHz one-pole. */
    float fc      = DE_TONE_MIN_HZ * powf(DE_TONE_RATIO, st.s.tone);
    float alpha_b = 1.0f - expf(-2.0f * PI_F * fc / SAMPLE_SPEED);
    float pan     = st.s.pan;

    uint32_t cw = st.cw;
    uint32_t dw = st.dw;

    for (int i = 0; i < FRAMES; i++) {
        float dly_t = ramp_next(&st.r_dly);
        float fb    = ramp_next(&st.r_fb);
        float send  = ramp_next(&st.r_send);
        float dmix  = ramp_next(&st.r_dmix);
        float cmix  = ramp_next(&st.r_cmix);
        float xf    = ramp_next(&st.r_xf);
        float dcl   = ramp_next(&st.r_cl);
        float dcr   = ramp_next(&st.r_cr);

        /* input: 24-bit -> float, undo the inversion, block DC so it cannot
         * build up inside the feedback loop */
        float raw = s24_to_f(in[i * SLOTS]);
#if INPUT_INVERT
        raw = -raw;
#endif
        float x = raw - st.dc_x1 + DC_R * st.dc_y1;
        st.dc_x1 = raw;
        st.dc_y1 = x;

        /* ---- chorus: two lines with crossfeed. Reads happen before the
         * writes, so the crossfeed uses this sample's outputs with no loop. */
        float cl = ch_read(chL, cw, dcl);
        float cr = ch_read(chR, cw, dcr);
        chL[cw] = x + xf * cr;
        chR[cw] = x + xf * cl;
        cw = (cw + 1u) & CH_MASK;

        if (mode == STEREO_DISABLED) {
            cl = cr = 0.5f * (cl + cr);
        }
        float sl = x + cmix * (cl - x);      /* (1-mix)*dry + mix*chorus */
        float sr = x + cmix * (cr - x);

        /* ---- delay: one line. Every mode reads tap_a at the delay time;
         * ping-pong also reads tap_b at twice that, and feeds back from
         * tap_b so repeats land L (d), R (2d), L (3d), R (4d), ... */
        float age_a, age_b;
        float tap_a = dl_read(dw, dly_t, &age_a);
        float tap_b = 0.0f;
        float fb_tap, fb_age;
        if (mode == STEREO_PINGPONG) {
            tap_b  = dl_read(dw, 2.0f * dly_t, &age_b);
            fb_tap = tap_b;
            fb_age = age_b;
        } else {
            fb_tap = tap_a;
            fb_age = age_a;
        }

        float alpha = alpha_b;
#if RECENCY_DARKEN
        alpha *= 1.0f - RECENCY_MAXDARK * clampf(fb_age * (1.0f / RECENCY_FULL), 0.0f, 1.0f);
#endif
        st.fb_lp += alpha * (fb_tap - st.fb_lp);
        float fbs   = fb * st.fb_lp;
        float dmono = send * 0.5f * (sl + sr);

        /* recency of the sample about to be written: magnitude-weighted mean
         * of the dry part (age 0) and the repeat (its age + 1) */
        float den = fabsf(dmono) + fabsf(fbs);
        float age = (den > 1e-9f) ? fabsf(fbs) * (fb_age + 1.0f) / den : 0.0f;
        age += 0.5f;
        dly[dw]     = dmono + fbs;
        dly_age[dw] = (uint8_t)(age > 255.0f ? 255.0f : age);
        dw = (dw + 1u == DE_LEN) ? 0u : dw + 1u;

        /* ---- place the repeats in the stereo field ---- */
        float wl, wr;
        switch (mode) {
        case STEREO_PINGPONG:
            wl = tap_a;
            wr = tap_b;
            break;
        case STEREO_PANLEFT:
        case STEREO_PANRIGHT: {
            /* balance law: near side stays at unity, far side fades out
             * as the repeat ages */
            float far = 1.0f - clampf(age_a * pan, 0.0f, 1.0f);
            wl = (mode == STEREO_PANLEFT) ? tap_a : far * tap_a;
            wr = (mode == STEREO_PANLEFT) ? far * tap_a : tap_a;
            break;
        }
        case STEREO_DISABLED:
        default:
            wl = wr = tap_a;
            break;
        }

        out[i * SLOTS + 0] = f_to_s24(sl + dmix * wl);
        out[i * SLOTS + 1] = f_to_s24(sr + dmix * wr);
    }

    st.cw = cw;
    st.dw = dw;
}

/* ------------------------------------------------------------------------ */
/* Debug: test tone and level meters                                        */
/* ------------------------------------------------------------------------ */

/* All levels are raw 24-bit sample values, full scale = 8388607.
 * Peaks are held for METER_BLOCKS blocks (about 0.5 s), then refreshed. */
#define METER_BLOCKS     750u
#define TONE_HZ          1000.0f
#define TONE_LEVEL       0.25f        /* -12 dBFS */

volatile uint32_t audioBlocks  = 0;   /* blocks processed, counts up 1500 per second  */
volatile int32_t  inPeakLeft   = 0;   /* input slot 0 (guitar, IN1L)                   */
volatile int32_t  inPeakRight  = 0;   /* input slot 1 (unused, should stay near 0)     */
volatile int32_t  outPeakLeft  = 0;   /* what is being sent to the DAC                 */
volatile uint32_t inRawWord    = 0;   /* last raw input word, to check bit alignment   */

static int32_t meterInL, meterInR, meterOutL;
static uint32_t meterCount;
static float tonePhase;

static inline int32_t abs_s24(int32_t w)
{
    int32_t v = ((int32_t)((uint32_t)w << 8)) >> 8;   /* sign-extend from bit 23 */
    return v < 0 ? -v : v;
}

static void update_meters(const int32_t *in, const int32_t *out)
{
    for (int i = 0; i < FRAMES; i++) {
        int32_t a = abs_s24(in[i * SLOTS + 0]);
        int32_t b = abs_s24(in[i * SLOTS + 1]);
        int32_t c = abs_s24(out[i * SLOTS + 0]);
        if (a > meterInL)  meterInL  = a;
        if (b > meterInR)  meterInR  = b;
        if (c > meterOutL) meterOutL = c;
    }
    inRawWord = (uint32_t)in[0];

    if (++meterCount >= METER_BLOCKS) {
        inPeakLeft  = meterInL;
        inPeakRight = meterInR;
        outPeakLeft = meterOutL;
        meterInL = meterInR = meterOutL = 0;
        meterCount = 0;
    }
}

/* One block: FRAMES samples. Mono in (left slot), stereo out. */
void dsp_block(const int32_t *in, int32_t *out)
{
    audioBlocks++;

#if DSP_TEST_TONE
    /* sine on both outputs, ignores the input */
    for (int i = 0; i < FRAMES; i++) {
        int32_t s = f_to_s24(TONE_LEVEL * sinf(2.0f * PI_F * tonePhase));
        tonePhase += TONE_HZ / SAMPLE_SPEED;
        if (tonePhase >= 1.0f) tonePhase -= 1.0f;
        out[i * SLOTS + 0] = s;
        out[i * SLOTS + 1] = s;
    }
#elif DSP_PASSTHROUGH
    /* raw SAI words straight through: no conversion, inversion or filtering.
     * Left input slot goes to both outputs. */
    for (int i = 0; i < FRAMES; i++) {
        out[i * SLOTS + 0] = in[i * SLOTS];
        out[i * SLOTS + 1] = in[i * SLOTS];
    }
#else
    dsp_effects(in, out);
#endif

    update_meters(in, out);
}
