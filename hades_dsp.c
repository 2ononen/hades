/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Axo */
/* HADES — a dark techno performance groovebox for the M-VAVE FM-1
 * The sound engine and the sequencer. Single precision only (the FM-1's FPU has no double), no libm (fastmath.h).
 *
 *   sequencer (16 steps a track, polymeters, swing, ratchets, chance) + arrangement (intro, build, peak, break; fills;
 *   the peaks evolve; a mix into the next song) + two LFOs
 *     --> KICK (+ its RUMBLE) HATS CLAP ------------------------------\
 *     --> BASS PERC ACID STAB FX --(the kick's sidechain pump)-------+--> DJ filter --> drive / crush --> roll / tape stop
 *            sends --> ping-pong delay, reverb --(pumped too)--------/                                    --> limiter
 * Control rate: every CB samples (32: 1378 Hz) the sequencer steps, envelopes' and filters' coefficients are worked
 * out; the inner loops only multiply and add. */
#include <stdint.h>
#include "plat.h"
#include "fastmath.h"
#include "hades_dsp.h"

#define SR 44100.0f
#define ISR (1.0f / 44100.0f)
#define CB 32u
#define CBF 32.0f

/* ====================================================================== names === */
const char *const TRACK_NAME[NTRK] = {"KICK", "BASS", "HATS", "CLAP", "PERC", "ACID", "STAB", "FX"};
const char *const SND_NAME[NTRK][NSND] = {
    {"TUNE", "PUNCH", "DECAY", "CLICK", "DRIVE", "RUMBLE", "R.TAIL", "R.TONE"},
    {"CUTOFF", "RESO", "ENV", "DECAY", "DRIVE", "WAVE", "SUB", "GATE"},
    {"TONE", "CLOSED", "OPEN", "METAL", "BRIGHT", "HUMAN", "SPREAD", "GRIT"},
    {"TONE", "DECAY", "SNAP", "SPREAD", "BODY", "BURSTS", "DRIVE", "HP"},
    {"PITCH", "FM", "DECAY", "SWEEP", "RATIO", "NOISE", "FM DEC", "SPREAD"},
    {"CUTOFF", "RESO", "ENVMOD", "DECAY", "ACCENT", "DRIVE", "WAVE", "SLIDE"},
    {"CUTOFF", "DETUNE", "DECAY", "CHORD", "BAND", "ATTACK", "RESO", "ENV"},
    {"TYPE", "LENGTH", "PITCH", "SWEEP", "RESO", "NOISE", "FM", "TYPE 2"},
};
const char *const LT_NAME[NLT] = {"OFF", "ACID CUT", "ACID RES", "ACID ENV", "BASS CUT", "STAB CUT", "STAB DET",
                                  "PERC PIT", "PERC FM", "HAT DEC", "FX PITCH", "DLY FB", "DLY SEND", "DJ FILT",
                                  "PAN", "REVERB"};
const char *const LR_NAME[NLRATE] = {"1/16", "1/8", "1/4", "1/2", "1 BAR", "2 BARS", "4 BARS", "8 BARS", "16 BARS"};
const char *const LS_NAME[NLSHAPE] = {"SINE", "TRI", "SAW", "RAMP", "SQUARE", "S&H"};
const char *const DT_NAME[NDTIME] = {"1/16", "1/8T", "1/8", "3/16", "1/4T", "1/4", "3/8"};
const char *const PF_NAME[NPF] = {"ROLL 1/4", "ROLL 1/8", "ROLL 1/16", "ROLL 1/32", "TAPE STOP", "SWEEP", "RISER",
                                  "THROW"};
const char *const SEC_NAME[NSEC] = {"INTRO", "BUILD", "PEAK", "BREAK"};
static const float LR_BARS[NLRATE] = {0.0625f, 0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f};
static const float DT_16[NDTIME] = {1.0f, 4.0f / 3.0f, 2.0f, 3.0f, 8.0f / 3.0f, 4.0f, 6.0f};

song_t dn_song, dn_next;
dsp_ctl_t dsp_ctl;
dsp_viz_t dsp_viz;

/* ==================================================================== helpers === */
static uint32_t rng = 0x9E3779B9u, nz = 0x2545F491u;
static inline uint32_t rnd(void)
{
    uint32_t x = rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng = x;
    return x;
}
static inline float frand(void) { return (float)(rnd() >> 8) * (1.0f / 16777216.0f); }
static inline float noise(void)                    /* white, -1..1 */
{
    nz = nz * 1664525u + 1013904223u;
    return (float)(int32_t)nz * (1.0f / 2147483648.0f);
}
static float sin_tab[1025];
static inline float sin_t(float ph)                /* sine of a phase in turns, any sign */
{
    float x = ph * 1024.0f, f;
    int32_t i = (int32_t)x;
    if (x < (float)i)
        i--;
    f = x - (float)i;
    i &= 1023;
    return sin_tab[i] + (sin_tab[i + 1] - sin_tab[i]) * f;
}
static inline float mtof(float n) { return 440.0f * fm_exp2f((n - 69.0f) * (1.0f / 12.0f)); }
static inline float polyblep(float t, float dt, float idt)
{
    if (t < dt) {
        t *= idt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) * idt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}
static inline float saw(float *ph, float dt, float idt)
{
    float p = *ph + dt;
    if (p >= 1.0f)
        p -= 1.0f;
    *ph = p;
    return 2.0f * p - 1.0f - polyblep(p, dt, idt);
}
static inline float sqr(float p, float dt, float idt)   /* a band-limited square from a phase (a saw's, read twice) */
{
    float q = p + 0.5f;
    if (q >= 1.0f)
        q -= 1.0f;
    return (p < 0.5f ? 1.0f : -1.0f) + polyblep(p, dt, idt) - polyblep(q, dt, idt);
}
static inline float tdec(float sec) { return fm_expf(-1.0f / (fm_maxf(sec, 0.0005f) * SR)); }    /* per sample */
static inline float tdec_cb(float sec) { return fm_expf(-CBF / (fm_maxf(sec, 0.0005f) * SR)); } /* per block */
static inline float clip3(float x)               /* a soft clip: smooth to +-1 */
{
    x = fm_clampf(x, -1.5f, 1.5f);
    return fm_fabsf(x) > 1e-5f ? x - x * x * x * (1.0f / 6.75f) : x;
}
static inline float sat(float x) { return x / (1.0f + fm_fabsf(x)); }   /* a gentler one, never flat */

typedef struct {
    float a1, a2, a3, k;
} svfc_t;
static inline void svf_set(svfc_t *c, float fc, float q)
{
    float g;
    fc = fm_clampf(fc, 20.0f, 17500.0f);
    g = fm_tanf(FM_PI * fc * ISR);
    c->k = 1.0f / q;
    c->a1 = 1.0f / (1.0f + g * (g + c->k));
    c->a2 = g * c->a1;
    c->a3 = g * c->a2;
}
static inline float svf_run(const svfc_t *c, float *ic1, float *ic2, float v0, float *bp)   /* low-pass; *bp band */
{
    float v3 = v0 - *ic2, v1 = c->a1 * *ic1 + c->a2 * v3, v2 = *ic2 + c->a2 * *ic1 + c->a3 * v3;
    *ic1 = 2.0f * v1 - *ic1;
    *ic2 = 2.0f * v2 - *ic2;
    *bp = v1;
    return v2;
}

static inline float sv(uint32_t t, uint32_t i) { return (float)dn_song.snd[t][i] * (1.0f / 127.0f); }
static float modv[NLT];                            /* the LFOs' sums a target, this block (-1..1 a full depth) */
static inline float svm(uint32_t t, uint32_t i, uint32_t tgt) { return fm_clampf(sv(t, i) + modv[tgt] * 0.5f, 0.0f, 1.0f); }

int32_t dsp_track_base(uint32_t trk)
{
    /* each track's register, centred on the key: the key's offset -5 .. +6 semitones from C, so a song in B sits
     * a semitone under C, not eleven over; the kick tuned from E1 up (41 .. 78 Hz) */
    static const int8_t BASE[NTRK] = {28, 36, 60, 60, 48, 48, 48, 48};   /* E1 the kick, C2 the bass, C3 the acid and the stab */
    int32_t r = (int32_t)(dn_song.root % 12u);
    if (trk == T_KICK)
        return 28 + (r - 4 + 12) % 12;
    return (int32_t)BASE[trk % NTRK] + (r > 6 ? r - 12 : r);
}

/* ===================================================================== voices === */
/* KICK: a sine falling from PUNCH x its pitch, a click (CLICK: its level and the brightness over it), DECAY, DRIVE;
 * and its RUMBLE: the kick into a small dark room (four combs and two diffusers, at an eighth of the rate: only the
 * lows are wanted), that room driven, low-passed at R.TONE, its tail R.TAIL long, ducked by the kick itself, so the
 * kick stays clean and the rumble swells up between the hits */
static struct {
    int on;
    float ph, fe, fd, pe, pdec, e1, d1, e2, d2, ck, ckdec, drive, dnorm, lp, lpc, vel;
} kk;
static void kick_trig(int32_t note, float vel)
{
    float punch = sv(T_KICK, 1), dec = sv(T_KICK, 2);
    kk.on = 1;
    kk.ph = 0.0f;
    kk.fe = mtof((float)dsp_track_base(T_KICK) + (sv(T_KICK, 0) - 0.5f) * 14.0f + (float)note);
    kk.fd = kk.fe * (1.5f + 11.0f * punch);
    kk.pe = 1.0f;
    kk.pdec = tdec(0.01f + 0.03f * punch);
    kk.e1 = kk.e2 = 1.0f;
    kk.d1 = tdec(0.045f + 0.26f * dec);
    kk.d2 = tdec(0.14f + 0.5f * dec);
    kk.ck = 0.9f * sv(T_KICK, 3);
    kk.ckdec = tdec(0.0015f);
    kk.drive = 1.0f + 6.0f * sv(T_KICK, 4);
    kk.dnorm = 0.62f * (1.0f + kk.drive) / kk.drive;
    kk.lpc = 1.0f - fm_expf(-FM_TWO_PI * (1800.0f * fm_exp2f(2.4f * sv(T_KICK, 3))) * ISR);
    kk.vel = vel;
}
static void kick_render(float *o)
{
    uint32_t i;
    if (!kk.on)
        return;
    for (i = 0; i < CB; i++) {
        float f = kk.fe + kk.fd * kk.pe, x, a;
        kk.pe *= kk.pdec;
        kk.ph += f * ISR;
        if (kk.ph >= 1.0f)
            kk.ph -= 1.0f;
        a = kk.e1 * 0.88f + kk.e2 * 0.12f;
        kk.e1 *= kk.d1;
        kk.e2 *= kk.d2;
        x = sin_t(kk.ph) * a + kk.ck * noise();
        kk.ck *= kk.ckdec;
        x = sat(x * kk.drive) * kk.dnorm;     /* (driven: its shape changes, its peak stays) */
        kk.lp += (x - kk.lp) * kk.lpc;
        o[i] = kk.lp * kk.vel;
    }
    if (kk.e1 < 1e-4f && kk.e2 * 0.12f < 1e-4f)
        kk.on = 0;
    kk.lp = fm_flush(kk.lp);
    if (kk.ck < 1e-6f)                           /* (the click, the sweep: done, and zero, not on into denormals) */
        kk.ck = 0.0f;
    if (kk.pe < 1e-6f)
        kk.pe = 0.0f;
}

#define RM_D 8u                                  /* the rumble runs at SR / 8: 5512 Hz */
#define RM_SR (44100.0f / 8.0f)
static const uint32_t RM_LEN[4] = {149, 173, 197, 227};   /* 27 .. 41 ms */
static const uint32_t RA_LEN[2] = {37, 61};
static float rm_mem[149 + 173 + 197 + 227 + 37 + 61];
static float *rm_line[6];
static uint32_t rm_w[6];
static struct {
    float lp[4], ic1, ic2, lp2, hp, duck, y0, y1, peak;
    svfc_t c;
} rm;
static void rumble_render(float *o)              /* adds the rumble to the kick's block, o */
{
    float amt = sv(T_KICK, 5), g[4], t60, rdrive, duck_t, idle_in = 0.0f;
    uint32_t j, k;
    for (j = 0; j < CB; j++)
        idle_in = fm_maxf(idle_in, fm_fabsf(o[j]));
    if (amt < 0.01f || (idle_in < 1e-5f && rm.peak < 1e-5f)) {
        rm.peak = 0.0f;
        rm.y0 = rm.y1 = 0.0f;
        dsp_viz.rumble = dsp_viz.rumble > 1e-6f ? dsp_viz.rumble * 0.9f : 0.0f;
        return;
    }
    t60 = 0.3f + 3.2f * sv(T_KICK, 6) * sv(T_KICK, 6);
    for (k = 0; k < 4u; k++)
        g[k] = fm_exp2f(-9.9658f * (float)RM_LEN[k] / (t60 * RM_SR));
    {                                            /* R.TONE: its low-pass, 45 .. 320 Hz (worked out at its own rate) */
        float fc = 45.0f * fm_exp2f(2.8f * sv(T_KICK, 7)), gg = fm_tanf(FM_PI * fc / RM_SR);
        rm.c.k = 1.0f / (0.9f + 1.6f * amt);
        rm.c.a1 = 1.0f / (1.0f + gg * (gg + rm.c.k));
        rm.c.a2 = gg * rm.c.a1;
        rm.c.a3 = gg * rm.c.a2;
    }
    rdrive = 2.0f + 9.0f * sv(T_KICK, 4) + 4.0f * amt;
    duck_t = 1.0f - 0.95f * fm_minf((kk.on ? kk.e1 : 0.0f) * 1.8f, 1.0f);   /* the kick ducks its own rumble */
    rm.peak *= 0.98f;
    for (j = 0; j < CB / RM_D; j++) {
        float x = 0.0f, sum = 0.0f, bp, y;
        uint32_t q;
        for (q = 0; q < RM_D; q++)
            x += o[j * RM_D + q];
        x *= (1.0f / (float)RM_D) * (0.6f + 1.4f * amt);
        for (k = 0; k < 2u; k++) {               /* the diffusers */
            float *ln = rm_line[4 + k], v = ln[rm_w[4 + k]], w = x + v * 0.6f;
            ln[rm_w[4 + k]] = fm_fabsf(w) < 1e-12f ? 0.0f : w;
            if (++rm_w[4 + k] >= RA_LEN[k])
                rm_w[4 + k] = 0;
            x = v - w * 0.6f;
        }
        for (k = 0; k < 4u; k++) {               /* the combs, darker as they go round */
            float *ln = rm_line[k], v = ln[rm_w[k]], w;
            rm.lp[k] += (v - rm.lp[k]) * 0.38f;
            w = fm_clampf(x + rm.lp[k] * g[k], -4.0f, 4.0f);
            ln[rm_w[k]] = fm_fabsf(w) < 1e-12f ? 0.0f : w;
            if (++rm_w[k] >= RM_LEN[k])
                rm_w[k] = 0;
            sum += v;
        }
        sum = sat(sum * 0.35f * rdrive) * (0.7f + 0.06f * rdrive);
        y = svf_run(&rm.c, &rm.ic1, &rm.ic2, sum, &bp);
        rm.lp2 += (y - rm.lp2) * 0.35f;
        rm.hp += (rm.lp2 - rm.hp) * 0.03f;       /* (under 27 Hz out) */
        rm.duck += (duck_t - rm.duck) * 0.25f;
        rm.y0 = rm.y1;
        rm.y1 = (rm.lp2 - rm.hp) * rm.duck * amt * 0.65f;
        rm.peak = fm_maxf(rm.peak, fm_fabsf(rm.y1));
        for (q = 0; q < RM_D; q++)               /* back up to the full rate: a line between its samples */
            o[j * RM_D + q] += rm.y0 + (rm.y1 - rm.y0) * ((float)(q + 1u) * (1.0f / (float)RM_D));
    }
    dsp_viz.rumble = fm_maxf(dsp_viz.rumble * 0.97f, rm.peak);
    for (k = 0; k < 4u; k++)
        rm.lp[k] = fm_flush(rm.lp[k]);
    rm.ic1 = fm_flush(rm.ic1);
    rm.ic2 = fm_flush(rm.ic2);
    rm.lp2 = fm_flush(rm.lp2);
    rm.hp = fm_flush(rm.hp);
}

/* BASS: saw .. square and a sine under it, two low-passes (24 dB), an envelope on the cutoff and the level, glide */
static struct {
    int on, gate;
    float ph, phs, f, ftgt, fenv, fdec, amp, atgt, adec, ic[4], vel, gate_n;
    svfc_t c1, c2;
} bs;
static void bass_trig(int32_t note, float vel, int glide, float gate_n)
{
    bs.ftgt = mtof((float)(dsp_track_base(T_BASS) + note));
    if (!glide || !bs.on) {
        bs.f = bs.ftgt;
        bs.fenv = 1.0f;
        bs.amp = bs.on ? bs.amp : 0.0f;
    }
    bs.on = 1;
    bs.gate = 1;
    bs.gate_n = gate_n;
    bs.vel = vel;
    bs.atgt = 1.0f;
}
static void bass_render(float *o)
{
    uint32_t i;
    float dt, idt, wave, sub, drive, fc, q;
    if (!bs.on)
        return;
    bs.f += (bs.ftgt - bs.f) * 0.25f;
    dt = bs.f * ISR;
    idt = 1.0f / dt;
    wave = sv(T_BASS, 5);
    sub = 0.8f * sv(T_BASS, 6);
    drive = 1.0f + 5.0f * sv(T_BASS, 4);
    fc = (60.0f * fm_exp2f(5.6f * svm(T_BASS, 0, LT_BASSCUT))) * fm_exp2f(5.0f * sv(T_BASS, 2) * bs.fenv);
    q = 0.7f + 6.0f * sv(T_BASS, 1) * sv(T_BASS, 1);
    svf_set(&bs.c1, fc, 0.6f);
    svf_set(&bs.c2, fc, q);
    bs.fenv *= tdec_cb(0.02f + 0.3f * sv(T_BASS, 3));
    bs.adec = tdec(0.04f + 0.5f * sv(T_BASS, 3));
    if (bs.gate) {
        bs.gate_n -= CBF;
        if (bs.gate_n <= 0.0f)
            bs.gate = 0;
    }
    for (i = 0; i < CB; i++) {
        float x, bp, y;
        if (bs.gate)                             /* a 1 ms attack, then the decay; closed: 6 ms out */
            bs.amp += (bs.atgt - bs.amp) * 0.023f, bs.atgt *= bs.adec;
        else
            bs.amp *= 0.9962f;
        x = (1.0f - wave) * saw(&bs.ph, dt, idt) + wave * 0.7f * sqr(bs.ph, dt, idt);
        y = svf_run(&bs.c1, &bs.ic[0], &bs.ic[1], x, &bp);
        y = svf_run(&bs.c2, &bs.ic[2], &bs.ic[3], y, &bp);
        y = sat(y * drive) * (0.8f + 0.2f * drive);
        bs.phs += bs.f * ISR;
        if (bs.phs >= 1.0f)
            bs.phs -= 1.0f;
        o[i] = (y * 0.95f + sin_t(bs.phs) * sub * 1.2f) * bs.amp * bs.vel;
    }
    for (i = 0; i < 4u; i++)
        bs.ic[i] = fm_flush(bs.ic[i]);
    bs.fenv = bs.fenv < 1e-6f ? 0.0f : bs.fenv;  /* (a note held long: its envelopes down to zero, not denormals) */
    bs.atgt = bs.atgt < 1e-6f ? 0.0f : bs.atgt;
    bs.amp = bs.amp < 1e-7f ? 0.0f : bs.amp;
    if (!bs.gate && bs.amp < 1e-4f)
        bs.on = 0;
}

/* HATS: six squares at the 808's ratios and noise, METAL between them, band- and high-passed; closed chokes open */
static const float HAT_R[6] = {1.0f, 1.4471f, 1.6170f, 1.9265f, 2.5028f, 2.6637f};
static float hat_ph[6];
static struct {
    int on;
    float env, dec, vel, pan, ic1, ic2, hz, hp;
} hv[2];
static svfc_t hat_c;
static void hat_trig(int open, float vel)
{
    float human = sv(T_HATS, 5);
    int k = open ? 1 : 0;
    if (!open)
        hv[1].dec = tdec(0.004f);               /* the closed chokes the open */
    hv[k].on = 1;
    hv[k].env = 1.0f;
    hv[k].dec = tdec(open ? 0.06f + 0.7f * sv(T_HATS, 2) : 0.008f + 0.12f * svm(T_HATS, 1, LT_HATDEC));
    hv[k].vel = vel * (1.0f - human * 0.45f * frand());
}
static void hats_render(float *o)
{
    uint32_t i, k;
    float base, metal, grit, d[6];
    if (!hv[0].on && !hv[1].on)
        return;
    base = 260.0f + 360.0f * sv(T_HATS, 0);
    metal = sv(T_HATS, 3);
    grit = sv(T_HATS, 7);
    for (k = 0; k < 6u; k++)
        d[k] = base * HAT_R[k] * ISR;
    svf_set(&hat_c, 5500.0f + 7000.0f * sv(T_HATS, 4), 1.4f);
    for (i = 0; i < CB; i++) {
        float m = 0.0f, src, n = noise();
        for (k = 0; k < 6u; k++) {
            hat_ph[k] += d[k];
            if (hat_ph[k] >= 1.0f)
                hat_ph[k] -= 1.0f;
            m += hat_ph[k] < 0.5f ? 1.0f : -1.0f;
        }
        if (grit > 0.01f)                        /* (GRIT: the noise, crushed) */
            n = (float)(int32_t)(n * (2.0f + 14.0f * (1.0f - grit))) / (2.0f + 14.0f * (1.0f - grit));
        src = m * (1.0f / 6.0f) * metal + n * (1.0f - metal);
        o[i] = 0.0f;
        for (k = 0; k < 2u; k++) {
            float bp, hp;
            if (!hv[k].on)
                continue;
            hp = src - hv[k].hp;                 /* a one-pole high-pass at ~6 kHz, then the band */
            hv[k].hp += hp * 0.55f;
            svf_run(&hat_c, &hv[k].ic1, &hv[k].ic2, hp, &bp);
            o[i] += (bp * hat_c.k * 0.95f + hp * 0.6f) * hv[k].env * hv[k].vel * (k ? 0.7f : 0.85f);
            hv[k].env *= hv[k].dec;
        }
    }
    for (k = 0; k < 2u; k++) {
        hv[k].ic1 = fm_flush(hv[k].ic1);
        hv[k].ic2 = fm_flush(hv[k].ic2);
        hv[k].hp = fm_flush(hv[k].hp);
        if (hv[k].env < 1e-4f)
            hv[k].on = 0;
    }
}

/* CLAP: noise in BURSTS SPREAD apart, a band at TONE, its tail DECAY; SNAP towards a snare (a falling body, noise high) */
static struct {
    int on, bursts;
    float t, spread, eb, tail, tdec, ic1, ic2, bph, bf, benv, hp, snap, vel, drive;
} cp;
static svfc_t cp_c;
static void clap_trig(int alt, float vel)
{
    cp.on = 1;
    cp.t = 0.0f;
    cp.spread = (0.004f + 0.018f * sv(T_CLAP, 3)) * SR;
    cp.bursts = 1 + (int)(sv(T_CLAP, 5) * 3.99f);
    cp.eb = 1.0f;
    cp.tail = 0.0f;
    cp.tdec = tdec(0.05f + 0.6f * sv(T_CLAP, 1));
    cp.bph = 0.0f;
    cp.bf = 140.0f + 180.0f * sv(T_CLAP, 4);
    cp.benv = 1.0f;
    cp.snap = sv(T_CLAP, 2);
    if (alt)
        cp.snap = 1.0f - cp.snap;
    cp.vel = vel;
    cp.drive = 1.0f + 4.0f * sv(T_CLAP, 6);
}
static void clap_render(float *o)
{
    uint32_t i;
    float bd = tdec(0.004f), dd = tdec(0.06f), hpc;
    if (!cp.on)
        return;
    svf_set(&cp_c, 700.0f + 2200.0f * sv(T_CLAP, 0), 1.6f);
    hpc = 0.05f + 0.6f * sv(T_CLAP, 7);
    for (i = 0; i < CB; i++) {
        float n = noise(), bp, hp, clap, snare;
        int32_t k = (int32_t)(cp.t / cp.spread);
        if (k < cp.bursts && cp.t - (float)k * cp.spread < 1.0f)
            cp.eb = 1.0f;                        /* a new burst */
        if (k >= cp.bursts - 1 && cp.tail == 0.0f && cp.t >= (float)(cp.bursts - 1) * cp.spread)
            cp.tail = 1.0f;
        svf_run(&cp_c, &cp.ic1, &cp.ic2, n, &bp);
        clap = bp * cp_c.k * (cp.eb + 0.6f * cp.tail);
        hp = n - cp.hp;
        cp.hp += hp * hpc;
        cp.bph += cp.bf * (1.0f + cp.benv) * ISR;
        if (cp.bph >= 1.0f)
            cp.bph -= 1.0f;
        snare = hp * cp.tail * 0.7f + sin_t(cp.bph) * cp.benv * 0.9f;
        o[i] = sat(((1.0f - cp.snap) * clap * 1.3f + cp.snap * snare) * cp.drive) * cp.vel * 0.9f;
        cp.eb *= bd;
        cp.tail *= cp.tdec;
        cp.benv *= dd;
        cp.t += 1.0f;
    }
    cp.ic1 = fm_flush(cp.ic1);
    cp.ic2 = fm_flush(cp.ic2);
    cp.hp = fm_flush(cp.hp);
    cp.eb = cp.eb < 1e-6f ? 0.0f : cp.eb;
    cp.benv = cp.benv < 1e-6f ? 0.0f : cp.benv;
    if (cp.t > (float)cp.bursts * cp.spread + 100.0f && cp.tail < 1e-4f)
        cp.on = 0;
}

/* PERC: two-operator FM: PITCH, a SWEEP down into it, FM's index falling in FM DEC, RATIO, NOISE; two voices */
static const float PERC_RATIO[8] = {0.5f, 1.0f, 1.414f, 2.0f, 2.76f, 3.5f, 5.0f, 7.0f};
static struct {
    int on;
    float cph, mph, f, sw, swd, idx, idec, amp, adec, nz, pan, vel;
} pc[2];
static uint32_t pc_next;
static void perc_trig(int32_t note, float vel)
{
    uint32_t k = pc_next++ & 1u;
    pc[k].on = 1;
    pc[k].f = mtof((float)dsp_track_base(T_PERC) - 10.0f + 26.0f * svm(T_PERC, 0, LT_PERCPIT) + (float)note);
    pc[k].sw = 1.8f * sv(T_PERC, 3);              /* octaves above, falling */
    pc[k].swd = tdec(0.012f);
    pc[k].idx = 4.5f * svm(T_PERC, 1, LT_PERCFM);
    pc[k].idec = tdec(0.005f + 0.3f * sv(T_PERC, 6));
    pc[k].amp = 1.0f;
    pc[k].adec = tdec(0.02f + 0.6f * sv(T_PERC, 2));
    pc[k].nz = 0.6f * sv(T_PERC, 5);
    pc[k].pan = (frand() * 2.0f - 1.0f) * sv(T_PERC, 7);
    pc[k].vel = vel;
    pc[k].cph = pc[k].mph = 0.0f;
}
static void perc_render(float *ol, float *orr)
{
    uint32_t i, k;
    float ratio = PERC_RATIO[(uint32_t)(sv(T_PERC, 4) * 7.99f)];
    for (k = 0; k < 2u; k++) {
        float pl, pr;
        if (!pc[k].on)
            continue;
        pl = 0.5f - 0.5f * pc[k].pan;
        pr = 0.5f + 0.5f * pc[k].pan;
        for (i = 0; i < CB; i++) {
            float f = pc[k].f * fm_exp2f(pc[k].sw), x;
            pc[k].sw *= pc[k].swd;
            pc[k].mph += f * ratio * ISR;
            if (pc[k].mph >= 1.0f)
                pc[k].mph -= 1.0f;
            pc[k].cph += f * ISR;
            if (pc[k].cph >= 1.0f)
                pc[k].cph -= 1.0f;
            x = sin_t(pc[k].cph + pc[k].idx * 0.159f * sin_t(pc[k].mph)) + noise() * pc[k].nz;
            x *= pc[k].amp * pc[k].vel * 0.7f;
            pc[k].idx *= pc[k].idec;
            pc[k].amp *= pc[k].adec;
            ol[i] += x * pl * 1.414f;
            orr[i] += x * pr * 1.414f;
        }
        if (pc[k].amp < 1e-4f)
            pc[k].on = 0;
        if (pc[k].sw < 1e-6f)                   /* (the sweep and the index done: zero) */
            pc[k].sw = 0.0f;
        if (pc[k].idx < 1e-6f)
            pc[k].idx = 0.0f;
    }
}

/* ACID: one oscillator (saw .. square), a four-pole resonant low-pass that sings and screams, the 303's accent and
 * slide: an accented note opens wider and decays quicker; a slide glides into the next and keeps the gate open */
static struct {
    int on, gate;
    float ph, f, ftgt, glide, env, acc, amp, s[4], vel, gate_n;
    float G, k;
} ac;
static void acid_trig(int32_t note, float vel, int accent, int glide, float gate_n)
{
    ac.ftgt = mtof((float)(dsp_track_base(T_ACID) + note));
    if (glide && ac.on && ac.gate) {
        ac.glide = tdec_cb(0.015f + 0.15f * sv(T_ACID, 7));
    } else {
        ac.f = ac.ftgt;
        ac.env = 1.0f;
        ac.glide = 0.0f;
        ac.acc = accent ? 1.0f : 0.0f;
    }
    if (accent)
        ac.acc = 1.0f;
    ac.on = 1;
    ac.gate = 1;
    ac.gate_n = gate_n;
    ac.vel = vel * (accent ? 1.0f : 0.72f);
}
static void acid_render(float *o)
{
    uint32_t i;
    float dt, idt, fc, g, wave, drive, comp;
    if (!ac.on)
        return;
    ac.f = ac.ftgt + (ac.f - ac.ftgt) * ac.glide;
    dt = ac.f * ISR;
    idt = 1.0f / dt;
    fc = 70.0f * fm_exp2f(5.6f * svm(T_ACID, 0, LT_ACIDCUT)) *
         fm_exp2f(4.2f * svm(T_ACID, 2, LT_ACIDENV) * ac.env + 1.5f * sv(T_ACID, 4) * ac.acc);
    fc = fm_minf(fc, 5500.0f);                   /* (above this a 303 only squeals) */
    g = fm_tanf(FM_PI * fc * ISR);
    ac.G = g / (1.0f + g);
    ac.k = 3.5f * svm(T_ACID, 1, LT_ACIDRES);      /* (it sings; it doesn't whistle on its own) */
    ac.env *= tdec_cb(ac.acc > 0.5f ? 0.2f : 0.08f + 1.4f * sv(T_ACID, 3));
    ac.acc *= tdec_cb(0.25f);
    wave = sv(T_ACID, 6);
    drive = 1.0f + 7.0f * sv(T_ACID, 5);
    comp = 1.0f + 0.6f * ac.k;                   /* (the resonance takes the passband: some of it back) */
    if (ac.gate) {
        ac.gate_n -= CBF;
        if (ac.gate_n <= 0.0f)
            ac.gate = 0;
    }
    for (i = 0; i < CB; i++) {
        float x, v, y;
        uint32_t k;
        ac.amp += ((ac.gate ? 1.0f : 0.0f) - ac.amp) * (ac.gate ? 0.015f : 0.004f);
        x = (1.0f - wave) * saw(&ac.ph, dt, idt) + wave * sqr(ac.ph, dt, idt);
        x = clip3((x * 0.7f - ac.k * ac.s[3]) * 0.9f);
        for (k = 0; k < 4u; k++) {               /* four one-poles, zero-delay */
            v = (x - ac.s[k]) * ac.G;
            y = v + ac.s[k];
            ac.s[k] = y + v;
            x = y;
        }
        y = sat(x * comp * drive) * (0.9f + 0.1f * drive) * 0.5f;
        o[i] = y * ac.amp * ac.vel;
    }
    for (i = 0; i < 4u; i++)
        ac.s[i] = fm_flush(ac.s[i]);
    ac.env = ac.env < 1e-6f ? 0.0f : ac.env;
    ac.acc = ac.acc < 1e-6f ? 0.0f : ac.acc;
    ac.amp = ac.amp < 1e-7f ? 0.0f : ac.amp;
    if (!ac.gate && ac.amp < 1e-4f)
        ac.on = 0;
}

/* STAB: four voices (two when the CPU is short); each three saws DETUNEd (the outer two to either side); a resonant
 * low-pass with its envelope (the dub stab's), BAND a resonant band over it; ATTACK then DECAY; CHORD: one, a fifth,
 * minor, minor 7, minor 9, sus: the shapes held as they move (the dub chord's parallel minor) */
#define NLV 4
static struct {
    int on, gate;
    float ph[3], fph, mph, f, ftgt, glide, env, att, fenv, gate_n, ic[8], vel, rel;
    uint32_t age;
} lv[NLV];
static uint32_t lv_age;
static void stab_voice(int32_t note, float vel, float gate_n)
{
    uint32_t k, best = 0, n = dsp_ctl.eco ? 2u : NLV;
    for (k = 0; k < n; k++) {                    /* a free voice, or the oldest */
        if (!lv[k].on) {
            best = k;
            break;
        }
        if (lv[k].age < lv[best].age)
            best = k;
    }
    k = best;
    lv[k].on = 1;
    lv[k].gate = 1;
    lv[k].f = lv[k].ftgt = mtof((float)(dsp_track_base(T_STAB) + note));
    lv[k].glide = 0.0f;
    lv[k].env = lv[k].on && lv[k].env > 0.0f ? lv[k].env : 0.0f;
    lv[k].att = 1.0f;                            /* rising */
    lv[k].fenv = 1.0f;
    lv[k].gate_n = gate_n;
    lv[k].vel = vel;
    lv[k].age = ++lv_age;
}
static void stab_trig(int32_t note, float vel, float gate_n, int glide)
{
    static const int8_t CH[6][4] = {{0, 99, 99, 99}, {0, 7, 99, 99}, {0, 3, 7, 99}, {0, 3, 7, 10}, {0, 3, 10, 14},
                                    {0, 5, 7, 12}};
    uint32_t ch = (uint32_t)(sv(T_STAB, 3) * 5.99f), k, last = 0, nv = 0;
    float vv;
    if (glide) {                                 /* slid into: the newest voice bends to it, its envelope goes on */
        for (k = 1; k < NLV; k++)
            if (lv[k].age > lv[last].age)
                last = k;
        if (lv[last].on && lv[last].gate) {
            lv[last].ftgt = mtof((float)(dsp_track_base(T_STAB) + note));
            lv[last].glide = tdec_cb(0.06f);
            lv[last].gate_n = gate_n;
            return;
        }
    }
    for (k = 0; k < 4u; k++)
        nv += CH[ch][k] != 99 ? 1u : 0u;
    vv = vel * (nv > 2u ? 0.62f : nv > 1u ? 0.8f : 1.0f);   /* (a chord: about as loud as one note) */
    for (k = 0; k < 4u; k++)
        if (CH[ch][k] != 99)
            stab_voice(note + CH[ch][k], vv, gate_n);
}
static void stab_render(float *ol, float *orr)
{
    uint32_t i, k;
    float det = 0.35f * svm(T_STAB, 1, LT_STABDET), shape = sv(T_STAB, 4), q = 0.7f + 5.0f * sv(T_STAB, 6) * sv(T_STAB, 6);
    float att = 1.0f - tdec(0.001f + 0.3f * sv(T_STAB, 5)), dec = tdec(0.05f + 2.0f * sv(T_STAB, 2) * sv(T_STAB, 2));
    float cut = 150.0f * fm_exp2f(6.0f * svm(T_STAB, 0, LT_STABCUT)), envamt = 4.5f * sv(T_STAB, 7);
    float fdec = tdec_cb(0.04f + 0.8f * sv(T_STAB, 2)), rel = tdec(0.05f);
    for (k = 0; k < NLV; k++) {
        svfc_t c, cv = {0.0f, 0.0f, 0.0f, 1.0f};
        float r0 = fm_exp2f(det * (1.0f / 12.0f)), r1 = 1.0f / r0, d0, d1, d2, i0, i1, i2;
        if (!lv[k].on)
            continue;
        svf_set(&c, cut * fm_exp2f(envamt * lv[k].fenv), q);
        if (shape > 0.02f)                       /* BAND: a resonant band, opening with the envelope */
            svf_set(&cv, 380.0f + 900.0f * lv[k].fenv * shape + 260.0f * shape, 4.5f);
        lv[k].fenv *= fdec;
        lv[k].f = lv[k].ftgt + (lv[k].f - lv[k].ftgt) * lv[k].glide;
        d0 = lv[k].f * ISR;
        d1 = d0 * r0;
        d2 = d0 * r1;
        i0 = 1.0f / d0;
        i1 = 1.0f / d1;
        i2 = 1.0f / d2;
        if (lv[k].gate) {
            lv[k].gate_n -= CBF;
            if (lv[k].gate_n <= 0.0f)
                lv[k].gate = 0;
        }
        for (i = 0; i < CB; i++) {
            float c0, a, b, l, r, bp;
            if (lv[k].att > 0.0f) {              /* the attack, then the decay; closed: 50 ms out */
                lv[k].env += (1.05f - lv[k].env) * att;
                if (lv[k].env >= 1.0f)
                    lv[k].env = 1.0f, lv[k].att = 0.0f;
            } else
                lv[k].env *= lv[k].gate ? dec : rel;
            c0 = saw(&lv[k].ph[0], d0, i0);
            a = saw(&lv[k].ph[1], d1, i1);
            b = saw(&lv[k].ph[2], d2, i2);
            l = c0 * 0.5f + a * 0.5f;
            r = c0 * 0.5f + b * 0.5f;
            l = svf_run(&c, &lv[k].ic[0], &lv[k].ic[1], l, &bp);
            r = svf_run(&c, &lv[k].ic[2], &lv[k].ic[3], r, &bp);
            if (shape > 0.02f) {                 /* the band, mixed over the low-pass */
                float vl, vr;
                svf_run(&cv, &lv[k].ic[4], &lv[k].ic[5], l, &vl);
                svf_run(&cv, &lv[k].ic[6], &lv[k].ic[7], r, &vr);
                l = l * (1.0f - 0.6f * shape) + vl * cv.k * 2.8f * shape;   /* (the band takes level: some back) */
                r = r * (1.0f - 0.6f * shape) + vr * cv.k * 2.8f * shape;
            }
            ol[i] += l * lv[k].env * lv[k].vel * 0.6f;
            orr[i] += r * lv[k].env * lv[k].vel * 0.6f;
        }
        for (i = 0; i < 8u; i++)
            lv[k].ic[i] = fm_flush(lv[k].ic[i]);
        lv[k].fenv = lv[k].fenv < 1e-6f ? 0.0f : lv[k].fenv;
        lv[k].env = lv[k].env < 1e-7f ? 0.0f : lv[k].env;
        if (!lv[k].gate && lv[k].att <= 0.0f && lv[k].env < 1e-4f)
            lv[k].on = 0;
    }
}

/* FX: one voice, eight sounds: ZAP LASER RISE DOWN SQUELCH BUBBLE IMPACT GLITCH; TYPE 2 for the steps marked ALT */
static struct {
    int on, type;
    float t, len, ph, mph, f, sweep, env, ic1, ic2, shv, sht, crush, nz, fm, reso;
} fv;
static svfc_t fv_c;
static void fx_trig(int alt, int32_t note, float vel)
{
    fv.on = 1;
    fv.type = (int)(sv(T_FX, alt ? 7 : 0) * 7.99f);
    fv.t = 0.0f;
    fv.len = (0.05f + 3.5f * sv(T_FX, 1) * sv(T_FX, 1)) * SR;
    fv.f = mtof((float)dsp_track_base(T_FX) - 6.0f + 30.0f * (svm(T_FX, 2, LT_FXPIT) - 0.5f) + (float)note);
    fv.sweep = (sv(T_FX, 3) - 0.5f) * 2.0f;
    fv.env = vel;
    fv.nz = sv(T_FX, 5);
    fv.fm = sv(T_FX, 6);
    fv.reso = 1.0f + 5.0f * sv(T_FX, 4);
    fv.ph = fv.mph = 0.0f;
    fv.sht = 0.0f;
}
static void fx_render(float *o)
{
    uint32_t i;
    float p, fc, amp;
    if (!fv.on)
        return;
    p = fv.t / fv.len;                           /* 0..1 through it */
    switch (fv.type) {
    case 0: fc = fv.f * fm_exp2f(3.0f * (1.0f - p) * (1.0f - p) * (0.5f + fv.sweep)); amp = (1.0f - p) * (1.0f - p); break;  /* ZAP */
    case 1: fc = fv.f * fm_exp2f(2.0f * fm_expf(-6.0f * p) * (1.0f + fv.sweep)); amp = 1.0f - p; break;                     /* LASER */
    case 2: fc = fv.f * fm_exp2f(3.0f * p * (1.0f + fv.sweep)); amp = p * p; break;                                        /* RISE */
    case 3: fc = fv.f * fm_exp2f(3.0f * (1.0f - p) * (1.0f + fv.sweep)); amp = (1.0f - p); break;                         /* DOWN */
    case 4: fc = fv.f * fm_exp2f(1.0f + 4.0f * sin_t(p * 0.5f) * (1.0f + fv.sweep)); amp = 1.0f - p; break;               /* SQUELCH */
    case 5: fc = fv.f; amp = (1.0f - p); break;                                                                           /* BUBBLE */
    case 6: fc = fv.f * 0.25f * fm_exp2f(-2.0f * p); amp = fm_expf(-4.0f * p); break;                                     /* IMPACT */
    default: fc = fv.f; amp = 1.0f - p; break;                                                                            /* GLITCH */
    }
    svf_set(&fv_c, fm_clampf(fc * (fv.type == 4 ? 1.0f : 2.0f), 40.0f, 7000.0f), fv.reso);
    for (i = 0; i < CB; i++) {
        float x, bp, f = fc;
        if (fv.type == 5 || fv.type == 7) {      /* stepped pitches: a bubbling, a glitching */
            fv.sht -= 1.0f;
            if (fv.sht <= 0.0f) {
                fv.shv = fm_exp2f((frand() - 0.5f) * (fv.type == 5 ? 2.0f : 4.0f));
                fv.sht = (fv.type == 5 ? 0.03f : 0.012f) * SR;
            }
            f *= fv.shv;
        }
        fv.mph += f * 1.5f * ISR;
        if (fv.mph >= 1.0f)
            fv.mph -= 1.0f;
        fv.ph += f * ISR;
        if (fv.ph >= 1.0f)
            fv.ph -= 1.0f;
        switch (fv.type) {
        case 1:
        case 4:
            x = 2.0f * fv.ph - 1.0f;
            break;
        case 7:
            x = fv.ph < 0.5f ? 0.7f : -0.7f;
            break;
        default:
            x = sin_t(fv.ph + fv.fm * 0.4f * sin_t(fv.mph));
            break;
        }
        x = x * (1.0f - fv.nz) + noise() * fv.nz;
        x = svf_run(&fv_c, &fv.ic1, &fv.ic2, x, &bp) * (fv.type == 4 ? 1.0f : 0.5f) + bp * fv_c.k * 0.6f;
        o[i] = sat(x * 1.5f) * amp * fv.env * 1.0f;
    }
    fv.ic1 = fm_flush(fv.ic1);
    fv.ic2 = fm_flush(fv.ic2);
    fv.t += CBF;
    if (fv.t >= fv.len)
        fv.on = 0;
}

/* the riser (a build's, or held) and its impact on the peak: noise through a rising band, a low boom */
static struct {
    float lvl, tgt, ic1, ic2, imp, iph, if0;
} rz;
static svfc_t rz_c;
static void impact(void)
{
    rz.imp = 1.0f;
    rz.iph = 0.0f;
    rz.if0 = 1.0f;
}

/* ===================================================================== effects === */
#define DL_N 28672u                    /* the delay: 0.65 s a side */
static int16_t dl_buf[2][DL_N] PLAT_POOL;
static uint32_t dl_w;
static float dl_time, dl_lp[2], dl_hp[2];
#define RB_N 26624u                    /* the roll and the tape stop: the last 0.6 s */
static int16_t rb_buf[2][RB_N] PLAT_POOL;
static uint32_t rb_w;
static struct {
    int on;
    float len, start, pos, x;          /* the loop: its length, start (in the buffer), where; the crossfade to it */
    uint32_t div;
} roll;
static struct {
    int on;
    float rp, rate, x, dur;
} tstop;
/* the reverb: 8 lines, Hadamard mixed, two modulated */
static const uint32_t FDN_LEN[8] = {1093, 1259, 1447, 1637, 1831, 2027, 2243, 2467};
#define FDN_PAD 24u
#define FDN_TOTAL (1093 + 1259 + 1447 + 1637 + 1831 + 2027 + 2243 + 2467 + 8 * 24)
static float fdn_mem[FDN_TOTAL] PLAT_POOL;
static float *fdn_line[8];
static uint32_t fdn_size[8], fdn_w[8];
static float fdn_g[8], fdn_st[8], fdn_dc, fdn_mod[2];
static const uint32_t AP_LEN[4] = {142, 379, 151, 367};
static float ap_mem[142 + 379 + 151 + 367] PLAT_POOL;
static float *ap_line[4];
static uint32_t ap_w[4];
static inline float ap_run(uint32_t k, float x, float g)
{
    float *b = ap_line[k], d = b[ap_w[k]], y = d - g * x, w = x + g * y;
    b[ap_w[k]] = fm_fabsf(w) < 1e-12f ? 0.0f : w;
    if (++ap_w[k] >= AP_LEN[k])
        ap_w[k] = 0;
    return y;
}
static svfc_t dj_c;
static float dj_ic[2][2], dj_mode, crush_h[2], crush_n;
static float dc_x[2], dc_y[2], lim_env, lim_g = 1.0f, out_gain, pump = 1.0f, sc_env;
static float trk_g[NTRK];                /* the mutes' fades */
static float thr[NTRK];                  /* a THROW step's send, falling over about a step */

/* ================================================================== sequencer === */
static float tempo_now = 145.0f, step_len, pos;
static uint32_t g16, ext_base;
static int fired, was_play;
static struct {
    int left;
    float at, iv, vel;
    int32_t note;
    uint8_t fl;
} rat[NTRK];
static uint8_t sec, sec_bar, sec_len, arr_forced, fill_bar, mixing, prev_slide[NTRK], sec_fresh;
static uint32_t drops;
static float riser_build, sweep, lfo_t, lfo_v[2], lfo_sh[2];
static uint32_t lfo_cyc[2];
static song_t mix_song;
static volatile uint32_t ext_ticks;
static uint32_t ext_seen, ext_cnt, ext_win, smp, last_ext_at;
static float ext_tempo;
static const uint8_t SEC_BASE[NSEC] = {16, 8, 32, 16};
static const uint8_t SEC_ON[NSEC] = {        /* the tracks on in each section: their second halves add some */
    (1u << T_KICK) | (1u << T_HATS) | (1u << T_FX),
    (1u << T_KICK) | (1u << T_BASS) | (1u << T_HATS) | (1u << T_CLAP) | (1u << T_PERC) | (1u << T_FX),
    0xFFu,
    (1u << T_STAB) | (1u << T_FX) | (1u << T_PERC) | (1u << T_ACID),
};
static const uint8_t SEC_ON2[NSEC] = {
    (1u << T_PERC) | (1u << T_CLAP), (1u << T_ACID), 0u, (1u << T_HATS)};

/* the note queue: the keys, from the main loop, into the render */
typedef struct {
    uint8_t type, trk;
    int16_t note;
    uint8_t v;
} kev_t;
#define NQ 32u
static kev_t kq[NQ];
static volatile uint32_t kq_w, kq_r;
static void kq_push(uint8_t type, uint32_t trk, int32_t note, uint32_t v)
{
    uint32_t w = kq_w;
    if (w - kq_r >= NQ)
        return;
    kq[w % NQ].type = type;
    kq[w % NQ].trk = (uint8_t)trk;
    kq[w % NQ].note = (int16_t)note;
    kq[w % NQ].v = (uint8_t)v;
    kq_w = w + 1u;
}
void dsp_key_on(uint32_t trk, int32_t note, uint32_t vel) { kq_push(1, trk, note, vel); }
void dsp_key_off(uint32_t trk, int32_t note) { kq_push(2, trk, note, 0); }
void dsp_midi_rt(uint32_t s)
{
    if (s == 0xF8u)
        ext_ticks++;
    else if (s == 0xFAu || s == 0xFBu)
        kq_push(3, 0, (int32_t)s, 0);
    else if (s == 0xFCu)
        kq_push(4, 0, 0, 0);
}

static int track_on(uint32_t t)          /* this track plays now (mutes, solo, the arrangement, a build's gap) */
{
    uint8_t bit = (uint8_t)(1u << t);
    if (dsp_ctl.solo)
        return (dsp_ctl.solo & bit) != 0;
    if ((dsp_ctl.manual & bit) || !(dn_song.autoarr || arr_forced))
        return !(dn_song.mute & bit);
    return (dsp_viz.auto_mute & bit) == 0;
}

static void trigger(uint32_t t, int32_t note, uint8_t fl, float vel, float gate_n)
{
    int acc = (fl & ST_ACC) != 0, alt = (fl & ST_ALT) != 0;
    float v = vel * (acc ? 1.0f : 0.82f);
    dsp_viz.trig[t]++;
    if (alt && (t == T_BASS || t == T_PERC || t == T_ACID || t == T_STAB))
        thr[t] = 1.0f;                           /* a throw: this note into the delay and the reverb */
    switch (t) {
    case T_KICK:
        kick_trig(note, v);
        sc_env = 1.0f;
        break;
    case T_BASS:
        bass_trig(note, v, prev_slide[t], gate_n * (0.2f + 0.85f * sv(T_BASS, 7)) * ((fl & ST_SLIDE) ? 1.6f : 1.0f));
        dsp_viz.bass_note = (int8_t)note;
        break;
    case T_HATS:
        hat_trig(alt, v);
        break;
    case T_CLAP:
        clap_trig(alt, v);
        break;
    case T_PERC:
        perc_trig(note, v);
        break;
    case T_ACID:
        acid_trig(note, vel, acc, prev_slide[t], gate_n * ((fl & ST_SLIDE) ? 1.15f : 0.55f));
        dsp_viz.acid_note = (int8_t)note;
        break;
    case T_STAB:
        stab_trig(note, v, gate_n * ((fl & ST_SLIDE) ? 1.15f : 0.8f), prev_slide[t]);
        break;
    default:
        fx_trig(alt, note, v);
        break;
    }
    prev_slide[t] = (fl & ST_SLIDE) ? 1u : 0u;
}

/* the arrangement: a new section */
static void sec_go(uint8_t s, uint8_t len)
{
    sec = s;
    sec_bar = 0;
    sec_len = len;
    sec_fresh = 1;                               /* (its first bar is bar 0: the next bar_start doesn't count it) */
    if (s == SEC_DROP) {
        drops++;
        impact();
        rz.tgt = 0.0f;
        if (mixing) {                            /* the mix is done: the new song stands on its own */
            mixing = 0;
            arr_forced = 0;
        }
        if (arr_forced == 2u)                    /* a jump's round is done */
            arr_forced = 0;
        if (drops > 1u && frand() < (float)dn_song.evolve * (1.0f / 127.0f) * 0.6f)   /* a drop's new line */
            gen_track(&dn_song, frand() < 0.5f ? T_ACID : T_STAB, rnd());
    }
}
static uint8_t sec_length(uint8_t s)
{
    uint8_t sl = dn_song.seclen;
    uint32_t b = SEC_BASE[s];
    return (uint8_t)(sl < 43u ? b / 2u : sl < 86u ? b : b * 2u);
}

static void song_in(const song_t *s)
{
    dn_song = *s;
    drops = 0;
    dsp_viz.loads++;
    dsp_ctl.manual = 0;
}

static void bar_start(void)              /* the first 16th of a bar: songs come in, the arrangement moves, the drops evolve */
{
    uint8_t ld = dsp_ctl.load;
    if (dsp_ctl.fill) {                          /* a fill asked for: this bar's last beat */
        dsp_ctl.fill = 0;
        fill_bar = 1;
    } else
        fill_bar = 0;
    if (ld == LD_BAR) {
        dsp_ctl.load = LD_NONE;
        song_in(&dn_next);
        if (dn_song.autoarr) {
            sec_go(SEC_INTRO, sec_length(SEC_INTRO));
            sec_fresh = 0;
            return;
        }
    } else if (ld == LD_MIX && !mixing) {        /* a mix: this song breaks down (8 bars), the next builds in */
        dsp_ctl.load = LD_NONE;
        mix_song = dn_next;
        mixing = 1;
        arr_forced = 1;
        sec_go(SEC_BREAK, 8);
        sec_fresh = 0;
        return;
    }
    if (dsp_ctl.jump) {                          /* a jump: into a build (its peak follows), or a break */
        uint8_t j = (uint8_t)(dsp_ctl.jump - 1u);
        dsp_ctl.jump = 0;
        if (j < NSEC) {
            arr_forced = (uint8_t)(arr_forced | (dn_song.autoarr ? 0u : 2u));   /* (2: for this one round) */
            sec_go(j, j == SEC_BUILD ? 4u : sec_length(j));
            sec_fresh = 0;
            return;
        }
    }
        if (dsp_ctl.arr_reset) {
        dsp_ctl.arr_reset = 0;
        sec_go(SEC_INTRO, sec_length(SEC_INTRO));
        sec_fresh = 0;
        return;
    }
    if (!(dn_song.autoarr || arr_forced))
        return;
    if (sec_fresh)
        sec_fresh = 0;
    else if (++sec_bar >= sec_len) {                  /* the next section */
        if (mixing == 1 && sec == SEC_BREAK) {   /* the break ends: the next song comes in, building */
            song_in(&mix_song);
            mixing = 2;
            sec_go(SEC_BUILD, 8);
        } else
            sec_go(sec == SEC_INTRO ? SEC_BUILD : sec == SEC_BUILD ? SEC_DROP : sec == SEC_DROP ? SEC_BREAK : SEC_BUILD,
                   sec_length(sec == SEC_INTRO ? SEC_BUILD : sec == SEC_BUILD ? SEC_DROP : sec == SEC_DROP ? SEC_BREAK
                                                                                                           : SEC_BUILD));
        if (sec == SEC_BUILD && sec_len < 4u)
            sec_len = 4;
        sec_fresh = 0;
    }
    if (sec == SEC_DROP && (sec_bar & 7u) == 7u)
        fill_bar = 1;
    if (sec == SEC_DROP && sec_bar > 0u && (sec_bar & 7u) == 0u && frand() < (float)dn_song.evolve * (1.0f / 127.0f)) {
        static const uint8_t PICK[6] = {T_ACID, T_ACID, T_STAB, T_PERC, T_PERC, T_BASS};
        gen_mutate(&dn_song, PICK[rnd() % 6u], rnd());
    }
}

static void arr_mask(uint32_t s16)       /* the arrangement's mutes for this 16th */
{
    uint8_t on;
    if (!(dn_song.autoarr || arr_forced)) {
        dsp_viz.auto_mute = 0;
        return;
    }
    on = SEC_ON[sec];
    if (sec_bar * 2u >= sec_len)
        on |= SEC_ON2[sec];
    if (sec == SEC_BUILD && sec_bar + 1u == sec_len && s16 >= 12u)   /* the gap before the peak */
        on = (1u << T_CLAP) | (1u << T_FX);
    if (fill_bar && s16 >= 12u)
        on &= (uint8_t)~(1u << T_KICK);
    dsp_viz.auto_mute = (uint8_t)~on;
}

static void fire16(void)                 /* the 16th's steps */
{
    uint32_t t, s16 = g16 & 15u;
    int sroll = 0;
    arr_mask(s16);
    /* the snare roll: industrial's and acid's builds, and the riser held; rumble and hypnotic build on the riser alone */
    if (((dn_song.autoarr || arr_forced) && sec == SEC_BUILD && sec_bar + 2u >= sec_len &&
         (dn_song.style == ST_INDUS || dn_song.style == ST_ACID)) || (dsp_ctl.perf >> PF_RISER & 1u))
        sroll = sec_bar + 1u == sec_len || (dsp_ctl.perf >> PF_RISER & 1u) ? 2 : 1;   /* the snare roll */
    for (t = 0; t < NTRK; t++) {
        uint32_t len = dn_song.len[t] ? dn_song.len[t] : 16u, si = g16 % len;
        const step_t *st = &dn_song.st[t][si];
        uint8_t fl = st->fl;
        int on;
        dsp_viz.step[t] = (uint8_t)si;
        rat[t].left = 0;
        if (t == T_CLAP && sroll && track_on(T_CLAP)) {   /* the roll: 8ths, then 16ths, the last beat 32nds */
            if (sroll == 2 || (s16 & 1u) == 0u) {
                float v = 0.45f + 0.5f * (riser_build > 0.0f ? riser_build : (float)s16 / 16.0f);
                trigger(T_CLAP, 0, 0, v, step_len);
                if (sroll == 2 && s16 >= 12u) {
                    rat[t].left = 1;
                    rat[t].iv = step_len * 0.5f;
                    rat[t].at = pos + rat[t].iv;
                    rat[t].vel = v;
                    rat[t].note = 0;
                    rat[t].fl = 0;
                }
            }
            continue;
        }
        if (fill_bar && s16 >= 12u && (t == T_CLAP || t == T_PERC) && track_on(t) && ((s16 & 1u) == 0u || t == T_PERC)) {
            trigger(t, t == T_PERC ? (int32_t)(s16 - 12u) * 2 : 0, ST_ON, 0.6f + 0.1f * (float)(s16 - 12u), step_len);
            continue;
        }
        on = (fl & ST_ON) && track_on(t);
        if (on) {
            uint32_t pr = (fl & ST_PROB_M) >> ST_PROB_SH;
            if (pr && frand() * 4.0f >= (float)(4u - pr))
                on = 0;
        }
        if (!on) {
            if (!(fl & ST_ON))
                prev_slide[t] = 0;
            continue;
        }
        trigger(t, st->note, fl, 1.0f, step_len);
        {
            uint32_t r = ((fl & ST_RAT_M) >> ST_RAT_SH) + 1u;
            if (r > 1u) {
                rat[t].left = (int)r - 1;
                rat[t].iv = step_len / (float)r;
                rat[t].at = pos + rat[t].iv;
                rat[t].vel = 0.85f;
                rat[t].note = st->note;
                rat[t].fl = fl & (uint8_t)~ST_SLIDE;
            }
        }
    }
}

/* the LFOs: on the song's bars while it plays (they keep turning stopped) */
static void lfo_step(float bars)
{
    uint32_t k, t;
    for (t = 0; t < NLT; t++)
        modv[t] = 0.0f;
    for (k = 0; k < 2u; k++) {
        const uint8_t *l = dn_song.lfo[k];
        float len = LR_BARS[l[LF_RATE] % NLRATE], x = bars / len, ph, v;
        uint32_t cyc = (uint32_t)x;
        ph = x - (float)cyc;
        switch (l[LF_SHAPE] % NLSHAPE) {
        case 0: v = sin_t(ph); break;
        case 1: v = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph; break;
        case 2: v = 1.0f - 2.0f * ph; break;
        case 3: v = 2.0f * ph - 1.0f; break;
        case 4: v = ph < 0.5f ? 1.0f : -1.0f; break;
        default:
            if (cyc != lfo_cyc[k]) {
                lfo_cyc[k] = cyc;
                lfo_sh[k] = frand() * 2.0f - 1.0f;
            }
            v = lfo_sh[k];
            break;
        }
        lfo_v[k] += (v - lfo_v[k]) * 0.2f;      /* (a step softened: no clicks in what it moves) */
        dsp_viz.lfo[k] = lfo_v[k];
        if ((t = l[LF_TGT] % NLT) != LT_OFF)
            modv[t] += lfo_v[k] * ((float)l[LF_DEPTH] - 64.0f) * (1.0f / 63.0f);
    }
}

/* ======================================================================== init === */
void dsp_init(uint32_t seed)
{
    uint32_t i;
    float *m = fdn_mem;
    rng = seed ? seed : 0x1234567u;
    for (i = 0; i < 1025u; i++)
        sin_tab[i] = fm_sinf((float)i * (FM_TWO_PI / 1024.0f));
    for (i = 0; i < 8u; i++) {
        fdn_line[i] = m;
        fdn_size[i] = FDN_LEN[i] + FDN_PAD;
        m += fdn_size[i];
    }
    m = rm_mem;
    for (i = 0; i < 6u; i++) {
        rm_line[i] = m;
        m += i < 4u ? RM_LEN[i] : RA_LEN[i - 4u];
    }
    rm.duck = 1.0f;
    m = ap_mem;
    for (i = 0; i < 4u; i++) {
        ap_line[i] = m;
        m += AP_LEN[i];
    }
    if (dn_song.magic != SONG_MAGIC)
        gen_preset(&dn_song, 0);
    tempo_now = (float)dn_song.tempo;
    for (i = 0; i < NTRK; i++)
        trk_g[i] = 1.0f;
    sec_go(SEC_INTRO, sec_length(SEC_INTRO));
    drops = 0;
}

void dsp_panic(void)
{
    uint32_t k;
    kk.on = bs.on = cp.on = ac.on = fv.on = 0;
    hv[0].on = hv[1].on = pc[0].on = pc[1].on = 0;
    for (k = 0; k < NLV; k++)
        lv[k].on = 0;
    rz.lvl = rz.tgt = rz.imp = 0.0f;
}

/* ====================================================================== render === */
void dsp_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float tb[NTRK][CB], lb[2][CB], pb[2][CB];
    float gain_tgt = (float)master_q12 * (1.0f / 4096.0f) * 8300000.0f;
    uint32_t done = 0, i, t;
    /* the keys */
    while (kq_r != kq_w) {
        kev_t e = kq[kq_r % NQ];
        kq_r++;
        if (e.type == 1) {
            float v = (float)e.v * (1.0f / 127.0f);
            trigger(e.trk, e.note, (uint8_t)(e.v > 100u ? ST_ON | ST_ACC : ST_ON), v,
                    e.trk == T_ACID || e.trk == T_BASS || e.trk == T_STAB ? 1e9f : step_len);
            if (dsp_ctl.rec && dsp_ctl.play) {    /* live record: on the nearest step */
                uint32_t len = dn_song.len[e.trk] ? dn_song.len[e.trk] : 16u;
                uint32_t si = (g16 + (pos > step_len * 0.5f ? 1u : 0u)) % len;
                dn_song.st[e.trk][si].note = (int8_t)e.note;
                dn_song.st[e.trk][si].fl = (uint8_t)(ST_ON | (e.v > 100u ? ST_ACC : 0u));
            }
        } else if (e.type == 2) {
            if (e.trk == T_ACID)
                ac.gate = 0;
            else if (e.trk == T_BASS)
                bs.gate = 0;
            else if (e.trk == T_STAB) {
                uint32_t k;
                for (k = 0; k < NLV; k++)
                    if (lv[k].on && lv[k].gate_n > 1e8f)
                        lv[k].gate = 0, lv[k].gate_n = 0.0f;
            }
            prev_slide[e.trk] = 0;
        } else if (e.type == 3) {                  /* MIDI Start / Continue */
            if (e.note == 0xFA) {
                g16 = 0;
                pos = 0.0f;
                fired = 0;
                ext_base = ext_ticks;
                was_play = 1;                    /* (from the top, the clock's own) */
            }
            dsp_ctl.play = 1;
        } else if (e.type == 4)
            dsp_ctl.play = 0;
    }
    /* an external clock: its tempo from the ticks over two beats; its 16ths lead the sequencer */
    smp += n;
    if (ext_ticks != ext_seen) {                 /* (the ticks timed at their block's middle, at both ends alike) */
        uint32_t t_mid = smp - n / 2u, tk = ext_ticks;
        if (!ext_cnt) {
            ext_win = t_mid;
            ext_cnt = tk;
        } else if (tk - ext_cnt >= 96u && t_mid > ext_win) {
            float bpm = 60.0f * SR * (float)(tk - ext_cnt) / (24.0f * (float)(t_mid - ext_win));
            ext_tempo = ext_tempo > 0.0f ? ext_tempo + (bpm - ext_tempo) * 0.5f : bpm;
            ext_win = t_mid;
            ext_cnt = tk;
        }
        ext_seen = tk;
        last_ext_at = smp;
    } else if (smp - last_ext_at > 22050u) {     /* no clock for half a second: it is gone */
        ext_cnt = 0;
        ext_tempo = 0.0f;
    }
    dsp_viz.ext_ok = (uint8_t)(ext_tempo > 0.0f);
    if (ext_tempo <= 0.0f && ext_cnt && ext_ticks - ext_cnt >= 12u && smp > ext_win)   /* (a first guess, from half a beat) */
        ext_tempo = 60.0f * SR * (float)(ext_ticks - ext_cnt) / (24.0f * (float)(smp - n / 2u - ext_win));
    if (dsp_ctl.ext && dsp_ctl.play && dsp_viz.ext_ok) {
        uint32_t want = (ext_ticks - ext_base) / 6u;
        if (want != g16) {
            g16 = want;
            pos = 0.0f;
            fired = 0;
        }
    }
    if (dsp_ctl.load == LD_NOW) {
        dsp_ctl.load = LD_NONE;
        song_in(&dn_next);
        sec_go(SEC_INTRO, sec_length(SEC_INTRO));
    }
    while (done < n) {
        uint32_t m = n - done < CB ? n - done : CB;
        float tgt_tempo, dj, djq, hpmod = 0.0f, dfb, dlvl, rlvl, rsz, wid, drive, drive_g, crush, mlevel, scamt, screl, dsamp;
        float bars;
        /* ------------------------------------------------------------ the clock */
        tgt_tempo = dsp_ctl.ext && dsp_viz.ext_ok ? ext_tempo : (float)(mixing == 1 ? mix_song.tempo : dn_song.tempo);
        tempo_now += (fm_clampf(tgt_tempo, 60.0f, 200.0f) - tempo_now) * (mixing ? 0.00012f : 0.02f);
        dsp_viz.tempo = tempo_now;
        step_len = SR * 60.0f / (tempo_now * 4.0f);
        if (dsp_ctl.play) {
            float swing;
            if (!was_play) {                     /* PLAY: from the top (MIDI Start too) */
                was_play = 1;
                g16 = 0;
                pos = 0.0f;
                fired = 0;
                ext_base = ext_ticks;
                if (dn_song.autoarr)
                    sec_go(SEC_INTRO, sec_length(SEC_INTRO));
                if (!dsp_ctl.ext)
                    plat_midi_send(0x0Fu | 0xFAu << 8, TO_USB);
            }
            swing = (float)dn_song.swing * (1.0f / 127.0f) * 0.5f * step_len;
            if (!fired && pos >= ((g16 & 1u) ? swing : 0.0f)) {
                fired = 1;
                if ((g16 & 15u) == 0u)
                    bar_start();
                fire16();
            }
            for (t = 0; t < NTRK; t++)           /* ratchets, and the roll's 32nds */
                while (rat[t].left > 0 && pos >= rat[t].at) {
                    trigger(t, rat[t].note, rat[t].fl, rat[t].vel, rat[t].iv);
                    rat[t].left--;
                    rat[t].at += rat[t].iv;
                }
            {                                    /* MIDI clock out: 6 a 16th */
                uint32_t c0 = (uint32_t)(pos * 6.0f / step_len), c1 = (uint32_t)((pos + CBF) * 6.0f / step_len);
                if (!dsp_ctl.ext)
                    for (; c0 < c1 && c0 < 6u; c0++)
                        plat_midi_send(0x0Fu | 0xF8u << 8, TO_USB);
            }
            pos += CBF;
            if (pos >= step_len) {
                if (dsp_ctl.ext && dsp_viz.ext_ok)
                    pos = step_len - 1.0f;       /* (following a clock: its next tick moves us on, not our own) */
                else {
                    pos -= step_len;
                    g16++;
                    fired = 0;
                }
            }
        } else if (was_play) {
            was_play = 0;
            if (!dsp_ctl.ext)
                plat_midi_send(0x0Fu | 0xFCu << 8, TO_USB);
            for (t = 0; t < NTRK; t++)
                rat[t].left = 0;
            bs.gate = ac.gate = 0;
        }
        dsp_viz.bar = g16 >> 4;
        dsp_viz.beat16 = g16;
        dsp_viz.phase = pos / step_len;
        dsp_viz.section = sec;
        dsp_viz.sec_bar = sec_bar;
        dsp_viz.sec_len = sec_len;
        dsp_viz.mixing = mixing;
        dsp_viz.drops = drops;
        bars = dsp_ctl.play ? ((float)g16 + pos / step_len) * (1.0f / 16.0f) : (lfo_t += CBF / (step_len * 16.0f));
        lfo_step(bars);
        /* ------------------------------------------------------ builds, sweeps, risers */
        {
            int arr = dn_song.autoarr || arr_forced;
            float b = arr && sec == SEC_BUILD && dsp_ctl.play ? ((float)sec_bar + (float)(g16 & 15u) / 16.0f) / (float)sec_len : 0.0f;
            riser_build = b;
            if (dsp_ctl.perf >> PF_RISER & 1u)
                rz.tgt = fm_minf(rz.tgt + CBF / (step_len * 32.0f), 1.0f);   /* held: up in 2 bars */
            else if (rz.tgt > 0.0f && b == 0.0f && rz.lvl > 0.3f && !(arr && sec == SEC_BUILD)) {
                rz.tgt = 0.0f;                   /* let go: the impact */
                impact();
            } else if (b > 0.0f)
                rz.tgt = b;
            else
                rz.tgt = 0.0f;
            if (dsp_ctl.perf >> PF_SWEEP & 1u)
                sweep = fm_minf(sweep + CBF / (step_len * 32.0f), 1.0f);
            else
                sweep *= 0.97f;
            hpmod = fm_maxf(sweep, b * 0.45f);
        }
        /* ---------------------------------------------------------- the effects' settings */
        {
            const uint8_t *fx = dn_song.fx;
            float brk = (dn_song.autoarr || arr_forced) && sec == SEC_BREAK ? 1.0f : 0.0f;
            dsamp = fm_minf(DT_16[fx[FX_DTIME] % NDTIME] * step_len, (float)DL_N - 8.0f);
            dfb = fm_clampf((float)fx[FX_DFB] * (1.0f / 127.0f) * 0.85f + modv[LT_DLYFB] * 0.3f + brk * 0.12f +
                                ((dsp_ctl.perf >> PF_THROW & 1u) ? 0.25f : 0.0f), 0.0f, 0.92f);
            dlvl = (float)fx[FX_DLEVEL] * (1.0f / 127.0f);
            rlvl = fm_clampf((float)fx[FX_RLEVEL] * (1.0f / 127.0f) + modv[LT_REVERB] * 0.4f + brk * 0.15f, 0.0f, 1.2f);
            rsz = (float)fx[FX_RSIZE] * (1.0f / 127.0f);
            wid = (float)fx[FX_RWIDTH] * (1.0f / 127.0f);
            scamt = (float)fx[FX_SC] * (1.0f / 127.0f) * 0.85f;
            screl = tdec(0.04f + 0.4f * (float)fx[FX_SCREL] * (1.0f / 127.0f));
            drive = 1.0f + 4.0f * (float)fx[FX_DRIVE] * (1.0f / 127.0f);
            drive_g = (1.0f + drive) / (2.0f * drive);   /* (quiet: up a little; loud: held down) */
            crush = (float)fx[FX_CRUSH] * (1.0f / 127.0f);
            mlevel = (float)fx[FX_LEVEL] * (1.0f / 100.0f);
            {
                float t60 = 0.4f + 6.0f * rsz * rsz;
                uint32_t k;
                for (k = 0; k < 8u; k++)
                    fdn_g[k] = fm_exp2f(-9.9658f * (float)FDN_LEN[k] / (t60 * SR));
                fdn_dc = 1.0f - fm_expf(-FM_TWO_PI * (12000.0f * fm_exp2f(-3.5f * (float)fx[FX_RDAMP] * (1.0f / 127.0f))) * ISR);
            }
            /* the DJ filter: left of the middle a low-pass closing, right a high-pass opening; sweeps add to it */
            dj = ((float)fx[FX_FILTER] - 64.0f) * (1.0f / 63.0f) + modv[LT_DJ] * 0.5f;
            if (dj > -0.04f)
                dj = fm_maxf(dj, 0.0f) + hpmod * 0.85f;
            dj = fm_clampf(dj, -1.0f, 1.0f);
            dsp_viz.dj = dj;
            /* (it never switches off: near the middle it stands open, its resonance gone, and changes over there) */
            djq = 0.7f + (4.5f * (float)fx[FX_FRES] * (1.0f / 127.0f) + hpmod * 2.0f) * fm_minf(fm_fabsf(dj) * 4.0f, 1.0f);
            if (dj > 0.0f || (dj == 0.0f && dj_mode > 0.0f)) {
                svf_set(&dj_c, 16.0f * fm_exp2f(dj * 8.8f), djq);
                dj_mode = 1.0f;
            } else {
                svf_set(&dj_c, 19000.0f * fm_exp2f(dj * 8.0f), djq);
                dj_mode = -1.0f;
            }
        }
        dsp_viz.acid_cut = 70.0f * fm_exp2f(6.0f * svm(T_ACID, 0, LT_ACIDCUT));
        dsp_viz.stab_cut = 150.0f * fm_exp2f(6.0f * svm(T_STAB, 0, LT_STABCUT));
        /* ---------------------------------------------------------- the tracks */
        for (t = 0; t < NTRK; t++)
            for (i = 0; i < CB; i++)
                tb[t][i] = 0.0f;
        for (i = 0; i < CB; i++)
            lb[0][i] = lb[1][i] = pb[0][i] = pb[1][i] = 0.0f;
        kick_render(tb[T_KICK]);
        rumble_render(tb[T_KICK]);
        bass_render(tb[T_BASS]);
        hats_render(tb[T_HATS]);
        clap_render(tb[T_CLAP]);
        perc_render(pb[0], pb[1]);
        acid_render(tb[T_ACID]);
        stab_render(lb[0], lb[1]);
        fx_render(tb[T_FX]);
        for (t = 0; t < NTRK; t++)               /* the mutes fade (a muted track's tail goes in 10 ms) */
        {
            trk_g[t] += ((track_on(t) || !dsp_ctl.play ? 1.0f : 0.0f) - trk_g[t]) * 0.09f;
            if (trk_g[t] < 1e-5f)
                trk_g[t] = 0.0f;
        }
        /* ---------------------------------------------------------- mix and the effects */
        {
            float pl[NTRK], pr[NTRK], ds[NTRK], rs[NTRK], lvl[NTRK], pk[NTRK];
            float rzf = 300.0f * fm_exp2f(5.0f * rz.lvl);
            svf_set(&rz_c, fm_minf(rzf, 7000.0f), 1.3f);
            for (t = 0; t < NTRK; t++) {
                const uint8_t *mx = dn_song.mix[t];
                float p = ((float)mx[MX_PAN] - 64.0f) * (1.0f / 63.0f);
                if (t == T_PERC || t == T_STAB)
                    p = fm_clampf(p + modv[LT_PAN] * 0.8f, -1.0f, 1.0f);
                lvl[t] = (float)mx[MX_LEVEL] * (1.0f / 100.0f) * trk_g[t];
                pl[t] = lvl[t] * (p > 0.0f ? 1.0f - p : 1.0f);
                pr[t] = lvl[t] * (p < 0.0f ? 1.0f + p : 1.0f);
                ds[t] = (float)mx[MX_DELAY] * (1.0f / 127.0f) * lvl[t];
                if ((dsp_ctl.perf >> PF_THROW & 1u) && t != T_KICK && t != T_BASS)
                    ds[t] = fm_maxf(ds[t], 0.8f * lvl[t]);
                ds[t] = fm_clampf(ds[t] + modv[LT_DLYSEND] * 0.3f * lvl[t], 0.0f, 1.0f);
                rs[t] = (float)mx[MX_REVERB] * (1.0f / 127.0f) * lvl[t];
                if (thr[t] > 0.001f) {           /* a THROW: the send all the way, as long as the note */
                    ds[t] = fm_maxf(ds[t], 0.9f * lvl[t] * thr[t]);
                    rs[t] = fm_maxf(rs[t], 0.6f * lvl[t] * thr[t]);
                    thr[t] *= fm_expf(-CBF / (step_len * 1.5f));
                } else
                    thr[t] = 0.0f;
                pk[t] = 0.0f;
            }
            dl_time = dl_time > 1.0f ? dl_time : dsamp;
            for (i = 0; i < m; i++) {
                float L = 0.0f, R = 0.0f, dl_in = 0.0f, rv_in = 0.0f, dlo[2], rl, rr, x, mono;
                float pmp;
                /* the sidechain: the kick's envelope pumps the rest */
                sc_env *= screl;
                pmp = 1.0f - scamt * fm_minf(sc_env * 1.4f, 1.0f);
                pump += (pmp - pump) * 0.08f;
                for (t = 0; t < NTRK; t++) {
                    float s, sl, sr, g = (t == T_KICK || t == T_HATS || t == T_CLAP) ? 1.0f : pump;
                    if (t == T_STAB) {
                        sl = lb[0][i] * g;
                        sr = lb[1][i] * g;
                        s = (sl + sr) * 0.5f;
                        L += sl * pl[t] * 1.4f;
                        R += sr * pr[t] * 1.4f;
                    } else if (t == T_PERC) {
                        sl = pb[0][i] * g;
                        sr = pb[1][i] * g;
                        s = (sl + sr) * 0.5f;
                        L += sl * pl[t];
                        R += sr * pr[t];
                    } else {
                        s = tb[t][i] * g;
                        L += s * pl[t];
                        R += s * pr[t];
                    }
                    dl_in += s * ds[t];
                    rv_in += s * rs[t];
                    if (fm_fabsf(s) > pk[t])
                        pk[t] = fm_fabsf(s);
                }
                /* the riser and the impact */
                if (rz.lvl > 0.001f || rz.tgt > 0.0f) {
                    float bp;
                    rz.lvl += (rz.tgt - rz.lvl) * 0.0005f;
                    svf_run(&rz_c, &rz.ic1, &rz.ic2, noise(), &bp);
                    x = bp * rz_c.k * rz.lvl * rz.lvl * 1.1f * pump;
                    L += x;
                    R += x;
                    rv_in += x * 0.7f;
                }
                if (rz.imp > 0.0005f) {
                    rz.iph += 45.0f * (1.0f + 2.0f * rz.if0) * ISR;
                    if (rz.iph >= 1.0f)
                        rz.iph -= 1.0f;
                    x = (sin_t(rz.iph) * 0.7f + noise() * 0.25f * rz.if0) * rz.imp;
                    rz.imp *= 0.99993f;
                    rz.if0 *= 0.9993f;
                    L += x * 0.6f;
                    R += x * 0.6f;
                    rv_in += x * 0.5f;
                }
                /* the delay: ping-pong, its tone in the loop */
                dl_time += (dsamp - dl_time) * 0.0004f;
                {
                    float p = (float)dl_w - dl_time, f, a, b, tone = (float)dn_song.fx[FX_DTONE] * (1.0f / 127.0f);
                    uint32_t q0, q1, k;
                    if (p < 0.0f)
                        p += (float)DL_N;
                    q0 = (uint32_t)p;
                    f = p - (float)q0;
                    if (q0 >= DL_N)
                        q0 -= DL_N;
                    q1 = q0 + 1u >= DL_N ? 0u : q0 + 1u;
                    for (k = 0; k < 2u; k++) {
                        a = (float)dl_buf[k][q0] * (1.0f / 16384.0f);
                        b = (float)dl_buf[k][q1] * (1.0f / 16384.0f);
                        dlo[k] = a + (b - a) * f;
                        dl_lp[k] += (dlo[k] - dl_lp[k]) * (0.1f + 0.8f * tone);     /* darker as it repeats */
                        dl_hp[k] += (dl_lp[k] - dl_hp[k]) * (0.02f + 0.1f * (1.0f - tone));
                    }
                    {
                        float wl = fm_clampf(dl_in + (dl_lp[1] - dl_hp[1]) * dfb, -1.9f, 1.9f);   /* ping .. */
                        float wr = fm_clampf((dl_lp[0] - dl_hp[0]) * dfb, -1.9f, 1.9f);           /* .. pong */
                        dl_buf[0][dl_w] = (int16_t)(wl * 16384.0f);
                        dl_buf[1][dl_w] = (int16_t)(wr * 16384.0f);
                    }
                    if (++dl_w >= DL_N)
                        dl_w = 0;
                }
                /* the reverb */
                {
                    float il = ap_run(1, ap_run(0, rv_in, 0.6f), 0.6f), ir = ap_run(3, ap_run(2, rv_in, 0.6f), 0.6f);
                    float xs[8], h[8], mp0, mp1;
                    uint32_t k;
                    fdn_mod[0] += 0.31f * ISR;
                    fdn_mod[1] += 0.43f * ISR;
                    if (fdn_mod[0] >= 1.0f)
                        fdn_mod[0] -= 1.0f;
                    if (fdn_mod[1] >= 1.0f)
                        fdn_mod[1] -= 1.0f;
                    mp0 = 8.0f + 6.0f * sin_t(fdn_mod[0]);
                    mp1 = 8.0f + 6.0f * sin_t(fdn_mod[1]);
                    for (k = 0; k < 8u; k++) {
                        float *bf = fdn_line[k], y;
                        uint32_t sz = fdn_size[k];
                        if (k == 1u || k == 6u) {
                            float p = (float)fdn_w[k] - (float)FDN_LEN[k] + (k == 1u ? mp0 : mp1), f;
                            uint32_t q0, q1;
                            if (p < 0.0f)
                                p += (float)sz;
                            q0 = (uint32_t)p;
                            f = p - (float)q0;
                            if (q0 >= sz)
                                q0 -= sz;
                            q1 = q0 + 1u >= sz ? 0u : q0 + 1u;
                            y = bf[q0] + (bf[q1] - bf[q0]) * f;
                        } else {
                            int32_t p = (int32_t)fdn_w[k] - (int32_t)FDN_LEN[k];
                            if (p < 0)
                                p += (int32_t)sz;
                            y = bf[p];
                        }
                        fdn_st[k] += (y - fdn_st[k]) * fdn_dc;
                        xs[k] = fdn_st[k] * fdn_g[k];
                    }
                    rl = xs[0] + xs[2] + xs[4] + xs[6] - (xs[1] + xs[5]) * 0.5f;
                    rr = xs[1] + xs[3] + xs[5] + xs[7] - (xs[2] + xs[6]) * 0.5f;
                    h[0] = xs[0] + xs[1]; h[1] = xs[0] - xs[1]; h[2] = xs[2] + xs[3]; h[3] = xs[2] - xs[3];
                    h[4] = xs[4] + xs[5]; h[5] = xs[4] - xs[5]; h[6] = xs[6] + xs[7]; h[7] = xs[6] - xs[7];
                    xs[0] = h[0] + h[2]; xs[2] = h[0] - h[2]; xs[1] = h[1] + h[3]; xs[3] = h[1] - h[3];
                    xs[4] = h[4] + h[6]; xs[6] = h[4] - h[6]; xs[5] = h[5] + h[7]; xs[7] = h[5] - h[7];
                    h[0] = xs[0] + xs[4]; h[4] = xs[0] - xs[4]; h[1] = xs[1] + xs[5]; h[5] = xs[1] - xs[5];
                    h[2] = xs[2] + xs[6]; h[6] = xs[2] - xs[6]; h[3] = xs[3] + xs[7]; h[7] = xs[3] - xs[7];
                    {
                        static const float SGN[8] = {1.0f, -1.0f, 1.0f, -1.0f, 1.0f, 1.0f, -1.0f, -1.0f};
                        for (k = 0; k < 8u; k++) {
                            float w = h[k] * 0.35355339f + ((k & 1u) ? ir : il) * SGN[k];
                            fdn_line[k][fdn_w[k]] = fm_fabsf(w) < 1e-12f ? 0.0f : fm_clampf(w, -4.0f, 4.0f);
                            if (++fdn_w[k] >= fdn_size[k])
                                fdn_w[k] = 0;
                        }
                    }
                    rl *= 0.4f;
                    rr *= 0.4f;
                    {
                        float mid = (rl + rr) * 0.5f, side = (rl - rr) * 0.5f * (0.3f + 1.2f * wid);
                        rl = mid + side;
                        rr = mid - side;
                    }
                }
                if (fm_fabsf(dlo[0]) > dsp_viz.dly[0])
                    dsp_viz.dly[0] = fm_fabsf(dlo[0]);
                if (fm_fabsf(dlo[1]) > dsp_viz.dly[1])
                    dsp_viz.dly[1] = fm_fabsf(dlo[1]);
                if (fm_fabsf(rl) > dsp_viz.rev)
                    dsp_viz.rev = fm_fabsf(rl);
                L += (dlo[0] * dlvl + rl * rlvl) * pump;
                R += (dlo[1] * dlvl + rr * rlvl) * pump;
                /* the DJ filter */
                {
                    float bp, lo;
                    lo = svf_run(&dj_c, &dj_ic[0][0], &dj_ic[0][1], L, &bp);
                    L = dj_mode > 0.0f ? L - lo - bp * dj_c.k : lo;
                    lo = svf_run(&dj_c, &dj_ic[1][0], &dj_ic[1][1], R, &bp);
                    R = dj_mode > 0.0f ? R - lo - bp * dj_c.k : lo;
                }
                /* width (the side), drive, crush */
                mono = (L + R) * 0.5f;
                {
                    float side = (L - R) * 0.5f * (float)dn_song.fx[FX_WIDTH] * (1.0f / 64.0f);
                    L = mono + side;
                    R = mono - side;
                }
                if (drive > 1.01f) {             /* (it compresses and saturates) */
                    L = sat(L * drive) * drive_g;
                    R = sat(R * drive) * drive_g;
                }
                if (crush > 0.01f) {                 /* the rate down, the bits down */
                    crush_n += 1.0f;
                    if (crush_n >= 1.0f + 14.0f * crush * crush) {
                        float q = 4.0f + 400.0f * (1.0f - crush) * (1.0f - crush);
                        crush_n = 0.0f;
                        crush_h[0] = (float)(int32_t)(L * q) / q;
                        crush_h[1] = (float)(int32_t)(R * q) / q;
                    }
                    L = crush_h[0];
                    R = crush_h[1];
                }
                /* the roll and the tape stop read back what just played */
                if (!roll.on) {                  /* (a roll repeats what is there: the tape holds still under it) */
                    rb_buf[0][rb_w] = (int16_t)(fm_clampf(L, -1.99f, 1.99f) * 16384.0f);
                    rb_buf[1][rb_w] = (int16_t)(fm_clampf(R, -1.99f, 1.99f) * 16384.0f);
                }
                if (roll.on || roll.x > 0.0f) {
                    float a, ofs, win;
                    uint32_t q;
                    roll.pos += 1.0f;
                    if (roll.pos >= roll.len)
                        roll.pos -= roll.len;
                    ofs = roll.start + roll.pos;
                    while (ofs >= (float)RB_N)
                        ofs -= (float)RB_N;
                    q = (uint32_t)ofs;
                    win = fm_minf(fm_minf(roll.pos, roll.len - roll.pos) * (1.0f / 90.0f), 1.0f);   /* (2 ms seams) */
                    roll.x += ((roll.on ? 1.0f : 0.0f) - roll.x) * 0.01f;
                    if (roll.x < 0.0005f && !roll.on)
                        roll.x = 0.0f;
                    a = roll.x * win;
                    L = L * (1.0f - roll.x) + (float)rb_buf[0][q] * (1.0f / 16384.0f) * a;
                    R = R * (1.0f - roll.x) + (float)rb_buf[1][q] * (1.0f / 16384.0f) * a;
                }
                if (tstop.on || tstop.x > 0.0f) {
                    float a, b, f;
                    uint32_t q0, q1;
                    if (tstop.on) {
                        tstop.rate = fm_maxf(tstop.rate - 1.0f / tstop.dur, 0.0f);
                        tstop.rp += tstop.rate;
                    }
                    while (tstop.rp >= (float)RB_N)
                        tstop.rp -= (float)RB_N;
                    q0 = (uint32_t)tstop.rp;
                    f = tstop.rp - (float)q0;
                    q1 = q0 + 1u >= RB_N ? 0u : q0 + 1u;
                    tstop.x += ((tstop.on ? 1.0f : 0.0f) - tstop.x) * (tstop.on ? 0.05f : 0.004f);
                    if (tstop.x < 0.0005f && !tstop.on)
                        tstop.x = 0.0f;
                    a = ((float)rb_buf[0][q0] + ((float)rb_buf[0][q1] - (float)rb_buf[0][q0]) * f) * (1.0f / 16384.0f);
                    b = ((float)rb_buf[1][q0] + ((float)rb_buf[1][q1] - (float)rb_buf[1][q0]) * f) * (1.0f / 16384.0f);
                    f = tstop.on ? fm_minf(tstop.rate * 3.0f, 1.0f) : 1.0f;   /* (it slows into silence) */
                    L = L * (1.0f - tstop.x) + a * tstop.x * f;
                    R = R * (1.0f - tstop.x) + b * tstop.x * f;
                }
                if (!roll.on && ++rb_w >= RB_N)
                    rb_w = 0;
                /* the master: level, DC out, the limiter, a soft clip */
                L *= mlevel;
                R *= mlevel;
                dc_y[0] = L - dc_x[0] + 0.9995f * dc_y[0];
                dc_x[0] = L;
                dc_y[1] = R - dc_x[1] + 0.9995f * dc_y[1];
                dc_x[1] = R;
                L = dc_y[0];
                R = dc_y[1];
                {
                    float pkv = fm_maxf(fm_fabsf(L), fm_fabsf(R)), g;
                    lim_env += (pkv - lim_env) * (pkv > lim_env ? 0.3f : 0.00012f);
                    g = lim_env > 0.88f ? 0.88f / lim_env : 1.0f;
                    lim_g += (g - lim_g) * (g < lim_g ? 0.2f : 0.0004f);
                    if (pkv > dsp_viz.peak)
                        dsp_viz.peak = pkv;
                    L = clip3(L * lim_g);
                    R = clip3(R * lim_g);
                }
                if (((done + i) & 3u) == 0u) {
                    dsp_viz.scope[dsp_viz.scope_w % VIZ_SCOPE] = (L + R) * 0.5f;
                    dsp_viz.scope_w++;
                }
                out_gain += (gain_tgt - out_gain) * 0.004f;
                lr[2u * (done + i)] = (int32_t)(L * out_gain);
                lr[2u * (done + i) + 1u] = (int32_t)(R * out_gain);
            }
            for (t = 0; t < NTRK; t++)
                dsp_viz.lvl[t] = fm_maxf(dsp_viz.lvl[t] * 0.93f, pk[t]);
        }
        /* --------------------------------------------- the rolls and the tape stop, held */
        {
            uint8_t pf = dsp_ctl.perf;
            uint32_t div = (pf >> PF_ROLL32 & 1u) ? 32u : (pf >> PF_ROLL16 & 1u) ? 16u : (pf >> PF_ROLL8 & 1u) ? 8u
                           : (pf >> PF_ROLL4 & 1u) ? 4u : 0u;
            if (div && (!roll.on || roll.div != div)) {   /* a roll: the slice before the last grid line, on the grid */
                float len = step_len * 16.0f / (float)div, back;
                if (len > (float)RB_N - 64.0f)
                    len = (float)RB_N - 64.0f;
                if (div >= 16u)          /* (back: how long since the last grid line of that division) */
                    back = div == 16u ? pos : pos - (pos >= step_len * 0.5f ? step_len * 0.5f : 0.0f);
                else
                    back = pos + (float)(g16 % (16u / div)) * step_len;
                back = fm_minf(back, len - 1.0f);
                roll.len = len;
                roll.start = (float)rb_w - back - len;
                while (roll.start < 0.0f)
                    roll.start += (float)RB_N;
                roll.pos = back;
                roll.on = 1;
                roll.div = div;
            } else if (!div)
                roll.on = 0;
            dsp_viz.roll = roll.on ? (uint8_t)div : 0u;
            if ((pf >> PF_STOP & 1u) && !tstop.on) {
                tstop.on = 1;
                tstop.rate = 1.0f;
                tstop.rp = (float)rb_w - 2.0f + (rb_w < 2u ? (float)RB_N : 0.0f);   /* (just behind the writing) */
                tstop.dur = fm_minf(step_len * 6.0f, 0.5f * SR);
            } else if (!(pf >> PF_STOP & 1u))
                tstop.on = 0;
            dsp_viz.stop = tstop.on ? tstop.rate : 1.0f;
        }
        dsp_viz.riser = rz.lvl;
        dsp_viz.kick = kk.on ? kk.e1 : 0.0f;
        dsp_viz.pump = pump;
        dsp_viz.gr = lim_g;
        /* states that decay toward zero in silence: flushed before they turn denormal */
        for (t = 0; t < 2u; t++) {
            dl_lp[t] = fm_flush(dl_lp[t]);
            dl_hp[t] = fm_flush(dl_hp[t]);
            dj_ic[t][0] = fm_flush(dj_ic[t][0]);
            dj_ic[t][1] = fm_flush(dj_ic[t][1]);
            dc_x[t] = fm_flush(dc_x[t]);
            dc_y[t] = fm_flush(dc_y[t]);
        }
        for (t = 0; t < 8u; t++)                 /* (its damping falls fast: cleared well before it could underflow) */
            fdn_st[t] = fm_fabsf(fdn_st[t]) < 1e-10f ? 0.0f : fdn_st[t];
        rz.ic1 = fm_flush(rz.ic1);
        rz.ic2 = fm_flush(rz.ic2);
        if (rz.lvl < 1e-6f)
            rz.lvl = 0.0f;
        if (rz.imp < 1e-6f)
            rz.imp = 0.0f;
        sc_env = sc_env < 1e-6f ? 0.0f : sc_env;
        lim_env = fm_flush(lim_env);
        done += m;
    }
    for (t = 0; t < NTRK; t++)
        dsp_viz.lvl[t] = dsp_viz.lvl[t] < 1e-6f ? 0.0f : dsp_viz.lvl[t];
    dsp_viz.dly[0] = dsp_viz.dly[0] > 1e-6f ? dsp_viz.dly[0] * 0.9f : 0.0f;
    dsp_viz.dly[1] = dsp_viz.dly[1] > 1e-6f ? dsp_viz.dly[1] * 0.9f : 0.0f;
    dsp_viz.rev = dsp_viz.rev > 1e-6f ? dsp_viz.rev * 0.95f : 0.0f;
    dsp_viz.peak = dsp_viz.peak > 1e-6f ? dsp_viz.peak * 0.97f : 0.0f;
}
