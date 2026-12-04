/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Axo */
/* HADES — the generators and the presets.
 * Each track's pattern is written by its style's rules, from a seed: the same seed, the same pattern. A preset is a
 * style, a tempo, a key and a scale, its sounds nudged, its LFOs routed, and the seeds of its patterns.
 *   RUMBLE      the kick and its rumble are the bass: a warehouse at four in the morning, 128 .. 134
 *   HYPNOTIC    loops that turn against each other, dub chords in the delay, a rolling bass, 125 .. 132
 *   INDUSTRIAL  distorted kicks, metal, snares, a rumble driven to grit, 138 .. 150
 *   ACID        a 303 over the four, the rumble low, 134 .. 145 */
#include <stdint.h>
#include "hades_dsp.h"

const char *const STYLE_NAME[NSTYLE] = {"RUMBLE", "HYPNOTIC", "INDUSTRIAL", "ACID"};
const char *const SCALE_NAME[NSCALE] = {"PHRYGIAN", "AEOLIAN", "DORIAN", "HARM MIN", "LOCRIAN", "PHRYG DOM"};
const int8_t SCALE[NSCALE][7] = {
    {0, 1, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 8, 10}, {0, 2, 3, 5, 7, 9, 10},
    {0, 2, 3, 5, 7, 8, 11}, {0, 1, 3, 5, 6, 8, 10}, {0, 1, 4, 5, 7, 8, 10},
};

/* ===================================================================== the dice === */
static uint32_t gs;
static uint32_t grnd(void)
{
    uint32_t x = gs ? gs : 0x6C8E9CF5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    gs = x;
    return x;
}
static int chance(uint32_t pct) { return grnd() % 100u < pct; }
static int32_t pick(int32_t n) { return (int32_t)(grnd() % (uint32_t)n); }

static int8_t degree(const song_t *s, int32_t d)     /* a scale degree (octaves too) as semitones */
{
    int32_t o = d >= 0 ? d / 7 : -((6 - d) / 7);
    return (int8_t)(SCALE[s->scale % NSCALE][d - o * 7] + 12 * o);
}
static void put(song_t *s, uint32_t t, uint32_t i, int32_t note, uint8_t fl)
{
    s->st[t][i].note = (int8_t)note;
    s->st[t][i].fl = (uint8_t)(fl | ST_ON);
}
#define PROB(n) ((uint8_t)((n) << ST_PROB_SH))  /* 1: 75 %, 2: 50 %, 3: 25 % */
#define RAT(n) ((uint8_t)((n) << ST_RAT_SH))    /* 1: two hits, 2: three, 3: four */

void gen_clear(song_t *s, uint32_t t)
{
    uint32_t i;
    for (i = 0; i < NSTEP; i++) {
        s->st[t][i].note = 0;
        s->st[t][i].fl = 0;
    }
}

/* the dark degrees a line leans on: the root most, the minor second, the third, the fifth, the seventh under */
static int32_t dark_degree(uint32_t st)
{
    static const int8_t D[10] = {0, 0, 0, 0, 1, 2, 4, 4, -1, 3};
    int32_t d = D[pick(10)];
    if (st == ST_HYPNO && d == 1)
        d = 0;                                   /* (hypnotic: no minor second, it stays put) */
    return d;
}

/* ================================================================= the patterns === */
/* the kick: four on the floor; industrial pushes an extra one in, or doubles the last */
static void gen_kick(song_t *s)
{
    uint32_t i;
    gen_clear(s, T_KICK);
    s->len[T_KICK] = 16;
    for (i = 0; i < 16u; i += 4u)
        put(s, T_KICK, i, 0, i == 0u ? ST_ACC : 0u);
    if (s->style == ST_INDUS) {
        if (chance(45))
            put(s, T_KICK, chance(50) ? 14u : 15u, 0, PROB(1));
        else if (chance(40))
            s->st[T_KICK][12].fl |= RAT(1) | PROB(2);
    }
}

/* the bass: RUMBLE a sub between the kicks now and then (the rumble is the bass); HYPNOTIC a rolling one, its notes
 * stepping; INDUSTRIAL off-beat hits, driven; ACID the off-beat, the octave */
static void gen_bass(song_t *s)
{
    uint32_t b, st = s->style;
    gen_clear(s, T_BASS);
    s->len[T_BASS] = 16;
    switch (st) {
    case ST_RUMBLE:
        put(s, T_BASS, 2, 0, PROB(chance(50) ? 1 : 2));
        if (chance(60))
            put(s, T_BASS, 10, chance(70) ? 0 : -2, PROB(2));
        if (chance(30))
            put(s, T_BASS, 7, 0, PROB(3));
        break;
    case ST_HYPNO: {
        int32_t move = degree(s, chance(50) ? 3 : chance(50) ? -2 : 4);
        uint32_t roll = (uint32_t)pick(3);
        for (b = 0; b < 4u; b++) {
            int32_t n = b == 3u && chance(70) ? move : 0;
            if (roll == 0u) {                    /* K-BB */
                put(s, T_BASS, b * 4u + 2u, n, ST_ACC);
                put(s, T_BASS, b * 4u + 3u, n, 0);
            } else if (roll == 1u) {             /* K-B- the off-beat, a ghost before */
                put(s, T_BASS, b * 4u + 2u, n, ST_ACC);
                if (chance(40))
                    put(s, T_BASS, b * 4u + 1u, n, PROB(2));
            } else {                             /* KBBB, soft */
                put(s, T_BASS, b * 4u + 1u, n, PROB(1));
                put(s, T_BASS, b * 4u + 2u, n, ST_ACC);
                put(s, T_BASS, b * 4u + 3u, n, 0);
            }
        }
        break;
    }
    case ST_INDUS:
        for (b = 0; b < 4u; b++) {
            put(s, T_BASS, b * 4u + 2u, b == 3u && chance(40) ? 1 : 0, ST_ACC);
            if (chance(35))
                put(s, T_BASS, b * 4u + 3u, chance(50) ? 0 : 6, PROB(1));
        }
        break;
    default:
        for (b = 0; b < 4u; b++)
            put(s, T_BASS, b * 4u + 2u, b == 3u && chance(50) ? 12 : 0, b & 1u ? ST_ACC : 0u);
        break;
    }
}

/* hats: the open one on the off-beat, closed sixteenths between, as the style likes them */
static void gen_hats(song_t *s)
{
    uint32_t i, st = s->style;
    uint32_t pc = st == ST_INDUS ? 92u : st == ST_ACID ? 75u : st == ST_HYPNO ? 70u : 55u;
    gen_clear(s, T_HATS);
    s->len[T_HATS] = 16;
    for (i = 0; i < 16u; i++) {
        uint32_t k = i & 3u;
        if (k == 2u)
            put(s, T_HATS, i, 0, ST_ALT | (chance(25) ? ST_ACC : 0u));
        else if (k == 0u) {
            if (st == ST_INDUS && chance(70))
                put(s, T_HATS, i, 0, 0);
        } else if (chance(pc)) {
            uint8_t fl = 0;
            if (chance(st == ST_INDUS ? 22u : 8u))
                fl |= RAT(1);
            if (chance(st == ST_HYPNO ? 35u : 20u))
                fl |= PROB(1);
            if (k == 3u && chance(30))
                fl |= ST_ACC;
            put(s, T_HATS, i, 0, fl);
        }
    }
    if (st == ST_HYPNO && chance(40))
        s->len[T_HATS] = 12;                     /* (a shuffle that turns against the four) */
}

/* the clap on two and four; RUMBLE and INDUSTRIAL a snare (ALT); HYPNOTIC a sparse one, ghosts */
static void gen_clap(song_t *s)
{
    uint32_t st = s->style;
    uint8_t alt = (st == ST_INDUS || (st == ST_RUMBLE && chance(50))) ? ST_ALT : 0u;
    gen_clear(s, T_CLAP);
    s->len[T_CLAP] = 16;
    if (st == ST_HYPNO) {
        put(s, T_CLAP, 12, 0, 0);
        if (chance(50))
            put(s, T_CLAP, 4, 0, PROB(1));
        if (chance(40))
            put(s, T_CLAP, chance(50) ? 7u : 15u, 0, PROB(2));
        return;
    }
    put(s, T_CLAP, 4, 0, alt);
    put(s, T_CLAP, 12, 0, ST_ACC | alt);
    if (st == ST_INDUS && chance(60))
        put(s, T_CLAP, chance(50) ? 14u : 11u, 0, alt | PROB(1));
    if (st == ST_INDUS && chance(30))
        s->st[T_CLAP][12].fl |= RAT(1);
}

/* perc: a euclidean rhythm, turned, on a length of its own (polymeters); metal in industrial */
static void gen_perc(song_t *s)
{
    static const int8_t NOTES[6] = {0, 3, 5, 7, 10, 12};
    uint32_t st = s->style;
    uint32_t len = (uint32_t)(chance(40) ? 16 : chance(50) ? 12 : chance(50) ? 10 : 14);
    uint32_t hits = (st == ST_INDUS ? 5u : 3u) + (uint32_t)pick(st == ST_INDUS ? 5 : 3), rot = (uint32_t)pick((int32_t)len), i, acc = 0;
    int32_t home = NOTES[pick(6)];
    gen_clear(s, T_PERC);
    s->len[T_PERC] = (uint8_t)len;
    for (i = 0; i < len; i++) {
        acc += hits;
        if (acc >= len) {                        /* Bresenham's euclid */
            uint8_t fl = 0;
            int32_t n = chance(60) ? home : NOTES[pick(6)];
            acc -= len;
            if (chance(st == ST_INDUS ? 20u : 10u))
                fl |= RAT(pick(3) + 1);
            if (chance(25))
                fl |= ST_ACC;
            if (chance(15))
                fl |= PROB(1);
            if (st == ST_INDUS && chance(30))
                n -= 6;
            put(s, T_PERC, (i + rot) % len, n, fl);
        }
    }
}

/* acid: a low line on the dark degrees, accents and slides; ACID's is busy, the others leave room */
static void gen_acid(song_t *s)
{
    uint32_t st = s->style, len, i, pon = st == ST_ACID ? 70u : st == ST_INDUS ? 50u : 38u;
    gen_clear(s, T_ACID);
    len = chance(60) ? 16u : chance(50) ? 12u : chance(50) ? 14u : 10u;
    s->len[T_ACID] = (uint8_t)len;
    for (i = 0; i < len; i++) {
        int32_t note;
        uint8_t fl = 0;
        if (i && !chance(pon))
            continue;
        note = degree(s, i == 0u ? 0 : dark_degree(st));
        if (chance(st == ST_ACID ? 18u : 10u))
            note += chance(75) ? -12 : 12;
        if (st == ST_INDUS && chance(12))
            note = chance(50) ? 1 : 6;           /* the minor second, the tritone */
        if (chance(32))
            fl |= ST_ACC;
        if (chance(st == ST_ACID ? 26u : 16u))
            fl |= ST_SLIDE;
        put(s, T_ACID, i, note, fl);
    }
}

/* the stab: a chord (its shape on the STAB's CHORD knob) on a dub rhythm; HYPNOTIC's on a length of its own, moving
 * rarely; RUMBLE's two or three dark hits; INDUSTRIAL's short and off; ACID's a sparse answer */
static void gen_stab(song_t *s)
{
    static const uint8_t DUB[8][16] = {
        {0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0}, {0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0}, {0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0},
        {0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0},
        {0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0}, {0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0},
    };
    uint32_t st = s->style, i, r = (uint32_t)pick(8), len = 16;
    int32_t move = degree(s, chance(50) ? -2 : chance(50) ? 3 : 4);
    gen_clear(s, T_STAB);
    switch (st) {
    case ST_HYPNO:
        len = chance(45) ? 16u : chance(50) ? 12u : 6u;
        for (i = 0; i < len; i++)
            if (DUB[r][i])
                put(s, T_STAB, i, i >= 8u && chance(35) ? move : 0, chance(30) ? ST_ACC : 0u);
        if (!(s->st[T_STAB][2].fl & ST_ON) && len < 8u)
            put(s, T_STAB, 2, 0, 0);
        break;
    case ST_RUMBLE:
        put(s, T_STAB, (uint32_t)(chance(50) ? 2 : 3), 0, 0);
        if (chance(60))
            put(s, T_STAB, (uint32_t)(10 + pick(4)), chance(30) ? 1 : 0, PROB(1));
        break;
    case ST_INDUS:
        for (i = 0; i < 16u; i++)
            if ((i & 3u) == 3u && chance(45))
                put(s, T_STAB, i, chance(25) ? 6 : chance(30) ? 1 : 0, chance(40) ? ST_ACC : 0u);
        break;
    default:
        for (i = 0; i < 16u; i++)
            if (DUB[r][i] && chance(70))
                put(s, T_STAB, i, i >= 8u && chance(30) ? move : 0, PROB(chance(50) ? 1 : 0));
        break;
    }
    s->len[T_STAB] = (uint8_t)len;
}

static void gen_fx(song_t *s)
{
    gen_clear(s, T_FX);
    s->len[T_FX] = 16;
    put(s, T_FX, (uint32_t)(chance(60) ? 0 : 8), 0, PROB(2));
    if (chance(60))
        put(s, T_FX, (uint32_t)(chance(50) ? 14 : 6), chance(50) ? 0 : -5, ST_ALT | PROB(1));
    if (s->style == ST_INDUS && chance(60))
        put(s, T_FX, (uint32_t)(9 + pick(3)), 0, PROB(2) | RAT(2));
}

static void throw_last(song_t *s, uint32_t t, uint32_t pct)   /* a phrase's last note sometimes thrown */
{
    int32_t i;
    for (i = (int32_t)(s->len[t] ? s->len[t] : 16u) - 1; i >= 0; i--)
        if (s->st[t][i].fl & ST_ON) {
            if (chance(pct))
                s->st[t][i].fl |= ST_ALT;
            return;
        }
}

void gen_track(song_t *s, uint32_t t, uint32_t seed)
{
    gs = seed * 2654435761u + 0x9E37u + t;
    switch (t) {
    case T_KICK: gen_kick(s); break;
    case T_BASS: gen_bass(s); break;
    case T_HATS: gen_hats(s); break;
    case T_CLAP: gen_clap(s); break;
    case T_PERC: gen_perc(s); break;
    case T_ACID: gen_acid(s); throw_last(s, t, 15); break;
    case T_STAB: gen_stab(s); throw_last(s, t, s->style == ST_HYPNO ? 55u : 35u); break;
    default: gen_fx(s); break;
    }
}

/* a mutation: a few steps changed, in the track's own way (the kick keeps its four) */
void gen_mutate(song_t *s, uint32_t t, uint32_t seed)
{
    uint32_t n, k, len = s->len[t] ? s->len[t] : 16u;
    gs = seed * 2246822519u + 0x51u + t;
    if (t == T_KICK)
        return;
    n = 1u + (uint32_t)pick(3);
    for (k = 0; k < n; k++) {
        step_t *st = &s->st[t][(uint32_t)pick((int32_t)len)];
        uint32_t what = (uint32_t)pick(5);
        if (t == T_HATS || t == T_CLAP || t == T_FX) {   /* drums: a hit moved, a ratchet, a chance */
            if (what < 2u)
                st->fl ^= ST_ON;
            else if (what < 4u)
                st->fl = (uint8_t)((st->fl & ~ST_RAT_M) | ((uint32_t)pick(3) << ST_RAT_SH));
            else
                st->fl = (uint8_t)((st->fl & ~ST_PROB_M) | ((uint32_t)pick(3) << ST_PROB_SH));
            continue;
        }
        switch (what) {
        case 0:                                  /* a note on or off (bass keeps its beat: notes only) */
            if (t != T_BASS)
                st->fl ^= ST_ON;
            break;
        case 1:
        case 2: {                                /* a note moved along the scale */
            int32_t d, o = st->note >= 0 ? st->note / 12 : -((11 - st->note) / 12), r = st->note - o * 12;
            for (d = 6; d > 0; d--)
                if (SCALE[s->scale % NSCALE][d] <= r)
                    break;
            st->note = (int8_t)(degree(s, d + 7 * o + (chance(50) ? 1 : -1)));
            if (st->note > 24)
                st->note = (int8_t)(st->note - 12);
            if (st->note < -12)
                st->note = (int8_t)(st->note + 12);
            break;
        }
        case 3:
            st->fl ^= ST_ACC;
            break;
        default:
            if (t == T_ACID)
                st->fl ^= ST_SLIDE;
            else
                st->fl = (uint8_t)((st->fl & ~ST_RAT_M) | ((uint32_t)pick(2) << ST_RAT_SH));
            break;
        }
    }
}

/* ================================================================ a style's sounds === */
/* KICK: TUNE PUNCH DECAY CLICK DRIVE RUMBLE R.TAIL R.TONE      BASS: CUTOFF RESO ENV DECAY DRIVE WAVE SUB GATE
 * HATS: TONE CLOSED OPEN METAL BRIGHT HUMAN SPREAD GRIT          CLAP: TONE DECAY SNAP SPREAD BODY BURSTS DRIVE HP
 * PERC: PITCH FM DECAY SWEEP RATIO NOISE FM-DEC SPREAD           ACID: CUTOFF RESO ENVMOD DECAY ACCENT DRIVE WAVE SLIDE
 * STAB: CUTOFF DETUNE DECAY CHORD BAND ATTACK RESO ENV           FX:   TYPE LENGTH PITCH SWEEP RESO NOISE FM TYPE-2 */
static const uint8_t SND_BASE[NSTYLE][NTRK][NSND] = {
    {   /* RUMBLE: a deep kick, its rumble big and dark, a sub, a snare, dark single stabs */
        {56, 60, 46, 34, 46, 96, 78, 56}, {26, 16, 24, 60, 34, 8, 100, 90}, {54, 18, 40, 40, 56, 40, 50, 16},
        {48, 52, 56, 50, 36, 95, 40, 56}, {96, 50, 20, 20, 66, 24, 20, 84}, {40, 80, 58, 30, 60, 66, 40, 40},
        {40, 28, 34, 48, 40, 0, 62, 56}, {56, 70, 40, 60, 40, 84, 20, 100},
    },
    {   /* HYPNOTIC: a round kick, a lighter rumble, a rolling bass, a shuffle, dub chords */
        {54, 52, 50, 26, 28, 62, 62, 46}, {34, 38, 46, 40, 30, 56, 64, 52}, {48, 14, 34, 28, 48, 64, 64, 0},
        {58, 40, 20, 40, 40, 60, 20, 64}, {100, 34, 30, 10, 36, 6, 30, 92}, {38, 76, 48, 44, 48, 40, 60, 50},
        {46, 34, 28, 75, 30, 0, 68, 64}, {40, 60, 50, 60, 50, 60, 30, 84},
    },
    {   /* INDUSTRIAL: a hard driven kick, its rumble gritty, metal, a snare, atonal stabs, glitches */
        {60, 80, 36, 66, 78, 86, 66, 70}, {48, 50, 68, 30, 90, 30, 50, 40}, {68, 22, 32, 72, 76, 30, 50, 80},
        {78, 40, 72, 50, 52, 90, 90, 60}, {112, 92, 20, 40, 100, 50, 18, 100}, {48, 84, 70, 26, 70, 100, 20, 30},
        {54, 64, 16, 30, 62, 0, 70, 70}, {120, 30, 50, 60, 70, 50, 60, 104},
    },
    {   /* ACID: a tight kick, a low rumble, an off-beat bass, the 303 up front, minor 9 stabs */
        {58, 66, 42, 46, 44, 48, 48, 54}, {36, 28, 48, 34, 40, 10, 70, 50}, {58, 18, 40, 34, 64, 40, 40, 8},
        {60, 44, 30, 50, 50, 95, 40, 46}, {98, 44, 22, 30, 50, 10, 24, 80}, {54, 92, 74, 36, 76, 70, 0, 40},
        {50, 40, 24, 95, 20, 0, 56, 58}, {70, 40, 60, 70, 60, 20, 40, 8},
    },
};
/*                                 KICK BASS HATS CLAP PERC ACID STAB FX */
static const uint8_t MIX_LVL[NTRK] = {96, 84, 54, 72, 60, 74, 74, 50};
static const uint8_t MIX_PAN[NTRK] = {64, 64, 72, 62, 52, 64, 64, 64};
static const uint8_t MIX_DLY[NTRK] = {0, 0, 6, 14, 40, 30, 72, 62};
static const uint8_t MIX_REV[NTRK] = {0, 0, 14, 40, 34, 16, 52, 58};
static const uint8_t TEMPO[NSTYLE] = {130, 128, 142, 138};

void gen_defaults(song_t *s, uint32_t style)
{
    uint32_t t, i;
    s->magic = SONG_MAGIC;
    s->style = (uint8_t)(style % NSTYLE);
    s->root = 9;                                 /* A minor-ish: the rumble sits low and full */
    s->scale = SC_PHRYG;
    s->tempo = TEMPO[s->style];
    s->swing = 0;
    s->autoarr = 1;
    s->seclen = 64;
    s->evolve = 60;
    s->mute = 0;
    for (t = 0; t < NTRK; t++) {
        for (i = 0; i < NSND; i++)
            s->snd[t][i] = SND_BASE[s->style][t][i];
        s->mix[t][MX_LEVEL] = MIX_LVL[t];
        s->mix[t][MX_PAN] = MIX_PAN[t];
        s->mix[t][MX_DELAY] = MIX_DLY[t];
        s->mix[t][MX_REVERB] = MIX_REV[t];
        s->len[t] = 16;
    }
    s->fx[FX_DTIME] = 3;                         /* 3/16: the dub delay */
    s->fx[FX_DFB] = s->style == ST_HYPNO ? 80 : 62;
    s->fx[FX_DTONE] = 44;                        /* darker as it repeats */
    s->fx[FX_DLEVEL] = 76;
    s->fx[FX_RSIZE] = 84;                        /* a big dark room */
    s->fx[FX_RDAMP] = 84;
    s->fx[FX_RLEVEL] = 62;
    s->fx[FX_RWIDTH] = 100;
    s->fx[FX_SC] = s->style == ST_HYPNO ? 60 : 44;
    s->fx[FX_SCREL] = 40;
    s->fx[FX_DRIVE] = s->style == ST_INDUS ? 46 : 18;
    s->fx[FX_CRUSH] = 0;
    s->fx[FX_FILTER] = 64;
    s->fx[FX_FRES] = 34;
    s->fx[FX_WIDTH] = 64;
    s->fx[FX_LEVEL] = 100;
    s->lfo[0][LF_TGT] = s->style == ST_ACID ? LT_ACIDCUT : LT_STABCUT;
    s->lfo[0][LF_RATE] = 6;                      /* 4 bars */
    s->lfo[0][LF_DEPTH] = 100;
    s->lfo[0][LF_SHAPE] = 0;
    s->lfo[1][LF_TGT] = LT_DLYFB;
    s->lfo[1][LF_RATE] = 7;                      /* 8 bars */
    s->lfo[1][LF_DEPTH] = 88;
    s->lfo[1][LF_SHAPE] = 1;
}

/* ===================================================================== presets === */
/* a preset: its style, tempo, key, scale, swing; its patterns' seed; its LFOs; the delay's time; up to eight sounds
 * nudged ({track, sound, value}; track 8: an effect, 9: a mix level) */
typedef struct {
    const char *name;
    uint8_t style, tempo, root, scale, swing;
    uint16_t seed;
    uint8_t lfo[2][NLF];
    uint8_t dtime;
    uint8_t tw[8][3];
} preset_t;
#define TW_END {255, 0, 0}
enum { C_, Db, D_, Eb, E_, F_, Gb, G_, Ab, A_, Bb, B_ };
static const preset_t PRESET[NPRESETS] = {
    /* ------------------------------------------------------------------- RUMBLE */
    {"STYX", ST_RUMBLE, 130, A_, SC_PHRYG, 0, 101, {{LT_STABCUT, 6, 100, 0}, {LT_DLYFB, 7, 90, 1}}, 3,
     {TW_END}},
    {"BUNKER", ST_RUMBLE, 132, F_, SC_AEOL, 0, 202, {{LT_HATDEC, 5, 104, 0}, {LT_REVERB, 7, 92, 0}}, 3,
     {{T_KICK, 5, 110}, {T_KICK, 6, 96}, TW_END}},
    {"CATACOMB", ST_RUMBLE, 129, G_, SC_PHRYG, 0, 303, {{LT_PERCPIT, 4, 100, 5}, {LT_STABCUT, 7, 96, 0}}, 5,
     {{T_KICK, 7, 40}, {T_PERC, 4, 100}, TW_END}},
    {"TREMOR", ST_RUMBLE, 133, E_, SC_LOCRIAN, 0, 404, {{LT_DJ, 8, 74, 0}, {LT_HATDEC, 4, 100, 1}}, 3,
     {{T_KICK, 4, 70}, {T_KICK, 5, 120}, TW_END}},
    {"SUBTERRA", ST_RUMBLE, 128, D_, SC_AEOL, 0, 505, {{LT_STABCUT, 6, 104, 0}, {LT_PAN, 5, 110, 0}}, 2,
     {{T_KICK, 7, 30}, {9, T_BASS, 84}, TW_END}},
    {"MAGMA", ST_RUMBLE, 131, Ab, SC_PHRYG, 0, 606, {{LT_REVERB, 6, 100, 0}, {LT_PERCFM, 4, 100, 5}}, 3,
     {{T_KICK, 4, 80}, {T_KICK, 7, 76}, TW_END}},
    {"BASALT", ST_RUMBLE, 130, B_, SC_PHRYG, 0, 707, {{LT_STABDET, 7, 100, 0}, {LT_DLYSEND, 6, 96, 0}}, 3,
     {{T_STAB, 3, 75}, TW_END}},
    {"OBSIDIAN", ST_RUMBLE, 132, C_, SC_HARM, 0, 808, {{LT_HATDEC, 3, 104, 5}, {LT_STABCUT, 8, 100, 0}}, 5,
     {{T_HATS, 7, 60}, TW_END}},
    {"UNDERTOW", ST_RUMBLE, 129, Gb, SC_AEOL, 8, 909, {{LT_DLYFB, 6, 100, 0}, {LT_ACIDCUT, 7, 100, 0}}, 3,
     {{9, T_ACID, 72}, TW_END}},
    {"PLUTO", ST_RUMBLE, 134, A_, SC_LOCRIAN, 0, 1010, {{LT_FXPIT, 4, 92, 5}, {LT_REVERB, 8, 100, 1}}, 3,
     {{T_KICK, 6, 110}, TW_END}},
    /* ----------------------------------------------------------------- HYPNOTIC */
    {"LETHE", ST_HYPNO, 128, A_, SC_DORIAN, 0, 111, {{LT_STABCUT, 7, 104, 0}, {LT_DLYFB, 8, 92, 1}}, 3,
     {TW_END}},
    {"ASPHODEL", ST_HYPNO, 126, F_, SC_AEOL, 6, 222, {{LT_PAN, 5, 110, 0}, {LT_BASSCUT, 6, 90, 0}}, 3,
     {{T_STAB, 3, 95}, TW_END}},
    {"NOCTURN", ST_HYPNO, 129, D_, SC_DORIAN, 0, 333, {{LT_STABDET, 6, 100, 1}, {LT_DLYSEND, 7, 96, 0}}, 5,
     {{T_STAB, 4, 60}, TW_END}},
    {"MONOLITH", ST_HYPNO, 130, E_, SC_PHRYG, 0, 444, {{LT_PERCPIT, 5, 100, 5}, {LT_STABCUT, 8, 100, 0}}, 3,
     {{T_KICK, 5, 84}, TW_END}},
    {"PENDULUM", ST_HYPNO, 127, G_, SC_AEOL, 10, 555, {{LT_PAN, 3, 120, 1}, {LT_HATDEC, 5, 100, 0}}, 2,
     {{T_PERC, 1, 60}, TW_END}},
    {"HALO", ST_HYPNO, 125, Bb, SC_DORIAN, 0, 666, {{LT_REVERB, 7, 100, 0}, {LT_STABCUT, 6, 100, 2}}, 3,
     {{T_STAB, 2, 50}, {T_STAB, 5, 30}, TW_END}},
    {"TIDAL", ST_HYPNO, 128, C_, SC_AEOL, 0, 777, {{LT_DJ, 8, 80, 0}, {LT_BASSCUT, 5, 96, 0}}, 3,
     {{T_BASS, 5, 90}, TW_END}},
    {"SPIRAL", ST_HYPNO, 131, Eb, SC_PHRYG, 0, 888, {{LT_ACIDCUT, 7, 104, 0}, {LT_PERCFM, 4, 100, 0}}, 3,
     {{9, T_ACID, 66}, TW_END}},
    {"MIRRORS", ST_HYPNO, 129, Ab, SC_DORIAN, 4, 999, {{LT_STABCUT, 5, 100, 0}, {LT_DLYFB, 6, 96, 0}}, 4,
     {{T_STAB, 3, 110}, TW_END}},
    {"ECLIPTIC", ST_HYPNO, 130, B_, SC_AEOL, 0, 1111, {{LT_HATDEC, 6, 100, 5}, {LT_STABDET, 7, 100, 0}}, 3,
     {{T_HATS, 5, 90}, TW_END}},
    /* --------------------------------------------------------------- INDUSTRIAL */
    {"CERBERUS", ST_INDUS, 142, E_, SC_PHRYG, 0, 121, {{LT_PERCFM, 4, 110, 5}, {LT_DJ, 8, 76, 0}}, 3,
     {TW_END}},
    {"FOUNDRY", ST_INDUS, 140, F_, SC_LOCRIAN, 0, 232, {{LT_PERCPIT, 3, 110, 5}, {LT_FXPIT, 4, 92, 5}}, 2,
     {{T_PERC, 4, 120}, TW_END}},
    {"ANVIL", ST_INDUS, 145, D_, SC_PHRYG, 0, 343, {{LT_HATDEC, 4, 104, 2}, {LT_ACIDCUT, 6, 104, 0}}, 3,
     {{T_KICK, 4, 120}, TW_END}},
    {"FURNACE", ST_INDUS, 138, Gb, SC_HARM, 0, 454, {{LT_REVERB, 5, 100, 0}, {LT_ACIDRES, 6, 100, 0}}, 3,
     {{8, FX_DRIVE, 70}, TW_END}},
    {"REACTOR", ST_INDUS, 148, A_, SC_LOCRIAN, 0, 565, {{LT_FXPIT, 2, 96, 5}, {LT_PERCFM, 5, 104, 0}}, 1,
     {{8, FX_CRUSH, 20}, TW_END}},
    {"RIVET", ST_INDUS, 144, C_, SC_PHRYG, 0, 676, {{LT_PERCPIT, 2, 104, 5}, {LT_STABCUT, 6, 100, 0}}, 3,
     {{T_PERC, 2, 10}, TW_END}},
    {"CHAINS", ST_INDUS, 141, G_, SC_PHRYGDOM, 0, 787, {{LT_HATDEC, 5, 110, 0}, {LT_DLYFB, 6, 100, 5}}, 3,
     {{T_CLAP, 6, 120}, TW_END}},
    {"PISTON", ST_INDUS, 146, Eb, SC_PHRYG, 0, 898, {{LT_DJ, 7, 80, 0}, {LT_PERCFM, 3, 110, 5}}, 3,
     {{T_KICK, 1, 100}, TW_END}},
    {"SCRAPYARD", ST_INDUS, 143, Bb, SC_LOCRIAN, 0, 919, {{LT_FXPIT, 3, 100, 5}, {LT_HATDEC, 4, 104, 5}}, 2,
     {{T_FX, 0, 120}, {T_FX, 7, 104}, TW_END}},
    {"TURBINE", ST_INDUS, 150, Db, SC_PHRYG, 0, 1212, {{LT_ACIDCUT, 5, 110, 0}, {LT_DJ, 8, 76, 0}}, 3,
     {{T_KICK, 5, 110}, TW_END}},
    /* --------------------------------------------------------------------- ACID */
    {"ACHERON", ST_ACID, 138, A_, SC_PHRYG, 0, 131, {{LT_ACIDCUT, 6, 108, 0}, {LT_ACIDRES, 7, 96, 1}}, 3,
     {TW_END}},
    {"CHARON", ST_ACID, 136, E_, SC_AEOL, 0, 242, {{LT_ACIDENV, 5, 110, 0}, {LT_DLYFB, 7, 96, 0}}, 3,
     {{T_ACID, 6, 100}, TW_END}},
    {"PHLEGETHON", ST_ACID, 140, F_, SC_PHRYG, 0, 353, {{LT_ACIDCUT, 4, 116, 1}, {LT_ACIDRES, 8, 100, 0}}, 3,
     {{T_ACID, 5, 100}, TW_END}},
    {"ACID RAIN", ST_ACID, 137, D_, SC_DORIAN, 6, 464, {{LT_ACIDCUT, 7, 110, 0}, {LT_PERCPIT, 5, 100, 0}}, 2,
     {TW_END}},
    {"CORRODE", ST_ACID, 142, G_, SC_PHRYG, 0, 575, {{LT_ACIDRES, 6, 104, 0}, {LT_ACIDCUT, 3, 100, 5}}, 3,
     {{8, FX_DRIVE, 40}, TW_END}},
    {"VITRIOL", ST_ACID, 139, C_, SC_HARM, 0, 686, {{LT_ACIDCUT, 6, 112, 2}, {LT_REVERB, 6, 96, 0}}, 5,
     {{T_ACID, 4, 110}, TW_END}},
    {"SULPHUR", ST_ACID, 135, Bb, SC_AEOL, 0, 797, {{LT_ACIDENV, 7, 104, 0}, {LT_STABCUT, 6, 100, 0}}, 3,
     {{9, T_STAB, 62}, TW_END}},
    {"MERCURY", ST_ACID, 141, Gb, SC_PHRYGDOM, 0, 909, {{LT_ACIDCUT, 5, 110, 0}, {LT_FXPIT, 4, 92, 5}}, 3,
     {{T_ACID, 0, 44}, TW_END}},
    {"ACID BATH", ST_ACID, 144, Eb, SC_PHRYG, 0, 1313, {{LT_ACIDRES, 4, 110, 5}, {LT_ACIDCUT, 6, 104, 0}}, 3,
     {{T_ACID, 1, 108}, TW_END}},
    {"ORPHEUS", ST_ACID, 136, B_, SC_DORIAN, 4, 1414, {{LT_ACIDCUT, 8, 110, 0}, {LT_STABDET, 6, 100, 0}}, 4,
     {{T_STAB, 3, 75}, TW_END}},
};
const char *const PRESET_NAME[NPRESETS] = {
    "STYX", "BUNKER", "CATACOMB", "TREMOR", "SUBTERRA", "MAGMA", "BASALT", "OBSIDIAN", "UNDERTOW", "PLUTO",
    "LETHE", "ASPHODEL", "NOCTURN", "MONOLITH", "PENDULUM", "HALO", "TIDAL", "SPIRAL", "MIRRORS", "ECLIPTIC",
    "CERBERUS", "FOUNDRY", "ANVIL", "FURNACE", "REACTOR", "RIVET", "CHAINS", "PISTON", "SCRAPYARD", "TURBINE",
    "ACHERON", "CHARON", "PHLEGETHON", "ACID RAIN", "CORRODE", "VITRIOL", "SULPHUR", "MERCURY", "ACID BATH", "ORPHEUS",
};

void gen_preset(song_t *s, uint32_t p)
{
    const preset_t *pr = &PRESET[p % NPRESETS];
    uint32_t t, k;
    gen_defaults(s, pr->style);
    s->tempo = pr->tempo;
    s->root = pr->root;
    s->scale = pr->scale;
    s->swing = pr->swing;
    for (k = 0; k < 2u; k++)
        for (t = 0; t < NLF; t++)
            s->lfo[k][t] = pr->lfo[k][t];
    s->fx[FX_DTIME] = pr->dtime;
    for (k = 0; k < 8u && pr->tw[k][0] != 255u; k++) {
        uint8_t a = pr->tw[k][0], b = pr->tw[k][1], v = pr->tw[k][2];
        if (a < NTRK)
            s->snd[a][b % NSND] = v;
        else if (a == 8u)
            s->fx[b % NFX] = v;
        else
            s->mix[b % NTRK][MX_LEVEL] = v;
    }
    for (t = 0; t < NTRK; t++)
        gen_track(s, t, (uint32_t)pr->seed * 31u + t * 7u);
    for (k = 0; k < 11u && pr->name[k]; k++)
        s->name[k] = pr->name[k];
    s->name[k] = 0;
}

/* INIT: a blank song to write your own: the style's sounds and effects, every track empty, the arrangement off */
void gen_init(song_t *s, uint32_t style)
{
    static const char NAME[] = "INIT";
    uint32_t t;
    gen_defaults(s, style);
    s->autoarr = 0;
    s->evolve = 0;
    for (t = 0; t < NTRK; t++)
        gen_clear(s, t);
    for (t = 0; t < sizeof NAME; t++)
        s->name[t] = NAME[t];
}
