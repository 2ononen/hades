/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Axo */
/* HADES — a dark techno performance groovebox for the M-VAVE FM-1 (an fm1-base app)
 *
 * The panel:
 *   PRESET   cue the next song (32 presets, INIT, 16 user songs): stopped it comes in at once; playing, SEL mixes
 *            into it as a DJ would (this one breaks down, the next builds in) and SAVE cuts to it on the next bar
 *   ALGO     the selected track          SELECT   the tempo          K1..K4   the page's four
 *   HOME  PERFORM: the keys mute, solo, roll, stop, sweep, rise, throw; the knobs the DJ filter, its resonance, the
 *         pump, the drive
 *   SEQ   STEP: the white keys the selected track's 16 steps (tap: on / off; held: the knobs edit that step), the
 *         black keys the eight tracks, MUTATE, NEW, CLEAR; the knobs the track's length, transpose, swing, evolve
 *   ARP   KEYS: the keys play the selected track (REC: into its steps); the knobs its sound
 *   EDIT  SOUND 1 / 2 (press again)      ENV  MIX: level, pan, delay, reverb      LFO  LFO 1 / 2
 *   FX    DELAY / REVERB / PUMP / OUT (press again)      GLO  SONG / ARRANGE / SET (press again)
 *   PLAY  start / stop     REC  live record     SEL  mix into the cued song (none cued: a fill)
 *   SAVE  cut to the cued song; held 1.5 s: save this song to a user slot
 *   OCT- / OCT+  KEYS: the octave; STEP: the pattern turned a step
 *
 * Part of the unity build (device/unity.c, host/plat_host.c), after the platform: gfx.c and announce.c are in scope.
 * The sound engine is dsp/hades_dsp.c, the generators dsp/hades_gen.c: units of their own at -O2. */
#include "fastmath.h"
#include "dsp/hades_dsp.h"

#define SET_MAGIC 0x44494F31u          /* "DIO1" */
#define SET_VERSION 1u                 /* the settings object's layout */
#define NUSER 16u
#define SLOT_INIT NPRESETS             /* 0..39 the presets, 40 INIT, 41..56 the user songs */
#define SLOT_USER (NPRESETS + 1u)
#define NSLOT (SLOT_USER + NUSER)

typedef struct {
    uint32_t magic;
    uint8_t version, slot, octave_p2, sync;      /* octave + 2 */
    uint8_t set_on, set_drops, set_mix, set_order;
    uint8_t init_style, rsv[3];
} settings_t;
static settings_t set;
static song_t user[NUSER];
static uint8_t song_dirty;

/* ====================================================================== pages === */
enum { PG_PERF, PG_STEP, PG_SND1, PG_SND2, PG_MIX, PG_LFO1, PG_LFO2, PG_DELAY, PG_REVERB, PG_PUMP, PG_OUT, PG_SONG,
       PG_ARR, PG_SET, NPAGES };
static const char *const PAGE_NAME[NPAGES] = {"PERFORM", "STEP", "SOUND 1", "SOUND 2", "MIX", "LFO 1", "LFO 2",
                                              "DELAY", "REVERB", "PUMP", "OUT", "SONG", "ARRANGE", "SET"};
static const uint8_t PAGE_BTN[NPAGES] = {B_HOME, B_SEQ, B_EDIT, B_EDIT, B_ENV, B_LFO, B_LFO, B_FX, B_FX, B_FX, B_FX,
                                         B_GLO, B_GLO, B_GLO};
enum { KM_PERF, KM_STEP, KM_KEYS };
static const char *const MODE_NAME[3] = {"PERFORM", "STEP", "KEYS"};
/* a knob: what it changes */
enum { K_NONE, K_SND, K_MIX, K_FX, K_LFO, K_SONG, K_SET, K_LEN, K_TRANS, K_STEPV };
typedef struct {
    uint8_t kind, idx;
    const char *name;
} knob_t;
static const knob_t KNOB[NPAGES][4] = {
    {{K_FX, FX_FILTER, "FILTER"}, {K_FX, FX_FRES, "RESO"}, {K_FX, FX_SC, "PUMP"}, {K_FX, FX_DRIVE, "DRIVE"}},
    {{K_LEN, 0, "LENGTH"}, {K_TRANS, 0, "TRANSP"}, {K_SONG, 1, "SWING"}, {K_SONG, 6, "EVOLVE"}},
    {{K_SND, 0, 0}, {K_SND, 1, 0}, {K_SND, 2, 0}, {K_SND, 3, 0}},
    {{K_SND, 4, 0}, {K_SND, 5, 0}, {K_SND, 6, 0}, {K_SND, 7, 0}},
    {{K_MIX, MX_LEVEL, "LEVEL"}, {K_MIX, MX_PAN, "PAN"}, {K_MIX, MX_DELAY, "DELAY"}, {K_MIX, MX_REVERB, "REVERB"}},
    {{K_LFO, 0, "TARGET"}, {K_LFO, 1, "RATE"}, {K_LFO, 2, "DEPTH"}, {K_LFO, 3, "SHAPE"}},
    {{K_LFO, 4, "TARGET"}, {K_LFO, 5, "RATE"}, {K_LFO, 6, "DEPTH"}, {K_LFO, 7, "SHAPE"}},
    {{K_FX, FX_DTIME, "TIME"}, {K_FX, FX_DFB, "FEEDBK"}, {K_FX, FX_DTONE, "TONE"}, {K_FX, FX_DLEVEL, "LEVEL"}},
    {{K_FX, FX_RSIZE, "SIZE"}, {K_FX, FX_RDAMP, "DAMP"}, {K_FX, FX_RLEVEL, "LEVEL"}, {K_FX, FX_RWIDTH, "WIDTH"}},
    {{K_FX, FX_SC, "PUMP"}, {K_FX, FX_SCREL, "RELEASE"}, {K_FX, FX_DRIVE, "DRIVE"}, {K_FX, FX_CRUSH, "CRUSH"}},
    {{K_FX, FX_FILTER, "FILTER"}, {K_FX, FX_FRES, "RESO"}, {K_FX, FX_WIDTH, "WIDTH"}, {K_FX, FX_LEVEL, "LEVEL"}},
    {{K_SONG, 0, "TEMPO"}, {K_SET, 4, "SYNC"}, {K_SONG, 2, "KEY"}, {K_SONG, 3, "SCALE"}},
    {{K_SONG, 4, "AUTO"}, {K_SONG, 5, "SECTIONS"}, {K_SONG, 6, "EVOLVE"}, {K_SONG, 7, "STYLE"}},
    {{K_SET, 0, "SET"}, {K_SET, 1, "PEAKS"}, {K_SET, 2, "CHANGE"}, {K_SET, 3, "ORDER"}},
};
static const char *const STEPK_NAME[4] = {"NOTE", "ACC/SLD", "CHANCE", "RATCHET"};
static const char *const ORDER_NAME[4] = {"JOURNEY", "STYLE", "USER", "SHUFFLE"};

static struct {
    uint8_t page, mode, trk;
    int8_t octave;
    char msg[2][24];
    uint32_t msg_until;
    uint32_t keys, btn;
    int8_t key_note[NKEYS];
    int8_t cue;                          /* a song cued (slot), -1 none */
    uint8_t cur;                         /* the slot that plays */
    uint32_t loads_seen, cue_t;
    int8_t step_held;                    /* STEP: the white key held (its step), -1 none */
    uint8_t step_turned;
    uint32_t save_t;
    uint8_t save_stage;
    uint32_t turned_at[4], last_turn[NE];
    uint8_t redraw_head, redraw_page;
    uint32_t cpu_t, frame;
    uint32_t set_queued_loads;
    int32_t transp;
} ui;

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}
static void int_text(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}
static const char *const NOTE_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

static const char *slot_name(uint32_t s)
{
    if (s < NPRESETS)
        return PRESET_NAME[s];
    if (s == SLOT_INIT)
        return "INIT";
    return user[s - SLOT_USER].magic == SONG_MAGIC ? user[s - SLOT_USER].name : "(EMPTY)";
}
static void slot_label(uint32_t s, char *b)    /* "SOLAR FLARE", "U3 MY TUNE" */
{
    b[0] = 0;
    if (s >= SLOT_USER) {
        text_cat(b, "U");
        int_text((int32_t)(s - SLOT_USER + 1u), b + 1);
        text_cat(b, " ");
    }
    text_cat(b, slot_name(s));
}

/* ======================================================================= the song === */
static void song_for(uint32_t s, song_t *out)  /* a slot's song, made */
{
    if (s < NPRESETS)
        gen_preset(out, s);
    else if (s >= SLOT_USER && user[s - SLOT_USER].magic == SONG_MAGIC)
        *out = user[s - SLOT_USER];
    else
        gen_init(out, set.init_style);
}

static void song_go(uint32_t s, uint8_t how)   /* a slot into dn_next, and on its way (LD_*) */
{
    if (dsp_ctl.load)
        return;                                /* (one at a time: the last is still coming in) */
    song_for(s, &dn_next);
    if (set.set_on)
        dn_next.autoarr = 1;
    ui.cue = (int8_t)s;
    dsp_ctl.load = dsp_ctl.play ? how : LD_NOW;
}

static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    set.version = SET_VERSION;
    set.slot = 0;
    set.octave_p2 = 2;
    set.sync = 0;
    set.set_on = 0;
    set.set_drops = 2;
    set.set_mix = 1;
    set.set_order = 0;
    set.init_style = ST_RUMBLE;
}

static void settings_load(void)
{
    uint32_t k;
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || set.magic != SET_MAGIC ||
        set.version != SET_VERSION || set.slot >= NSLOT || set.octave_p2 > 4u || set.set_drops < 1u ||
        set.set_drops > 8u || set.set_order > 3u || set.init_style >= NSTYLE || set.sync > 1u)
        settings_defaults();
    for (k = 0; k < 2u; k++)
        if (plat_store_load(OBJ_USER0 + k, &user[k * 8u], 8u * sizeof(song_t)) != (int)(8u * sizeof(song_t)))
            memset(&user[k * 8u], 0, 8u * sizeof(song_t));
    for (k = 0; k < NUSER; k++)                /* (a damaged song: none) */
        if (user[k].magic == SONG_MAGIC && (user[k].style >= NSTYLE || user[k].scale >= NSCALE || user[k].tempo < 60u ||
                                            user[k].tempo > 200u))
            user[k].magic = 0;
}

void app_init(void)
{
    uint32_t seed;
    settings_load();
    ui.octave = (int8_t)((int32_t)set.octave_p2 - 2);
    ui.cue = -1;
    ui.step_held = -1;
    ui.trk = T_ACID;
    ui.cur = set.slot;
    song_for(set.slot, &dn_song);
    dsp_ctl.ext = set.sync;
    seed = plat_ticks24() ^ ((uint32_t)plat_dev_id() * 2654435761u) ^ 0x5EEDu;
    dsp_init(seed ? seed : 1u);
    ui.loads_seen = dsp_viz.loads;
}

/* MIDI in: notes play the selected track (channel any), the clock and Start / Stop when SYNC follows it */
static void midi_in(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu;
        if (st >= 0xF8u) {
            if (dsp_ctl.ext)
                dsp_midi_rt(st);
            continue;
        }
        if ((st & 0xF0u) == 0x90u && d2)
            dsp_key_on(ui.trk, (int32_t)d1 - dsp_track_base(ui.trk), d2);
        else if ((st & 0xF0u) == 0x80u || (st & 0xF0u) == 0x90u)   /* (a note on at 0 is a note off) */
            dsp_key_off(ui.trk, (int32_t)d1 - dsp_track_base(ui.trk));
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    midi_in();
    dsp_render(lr, n, master_q12);
}

void app_panic(void) { dsp_panic(); }

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1400u;
    ui.redraw_head = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

/* ===================================================================== the knobs === */
static uint8_t *song_field(uint32_t i)        /* the SONG and ARRANGE pages' bytes */
{
    switch (i) {
    case 0: return &dn_song.tempo;
    case 1: return &dn_song.swing;
    case 2: return &dn_song.root;
    case 3: return &dn_song.scale;
    case 4: return &dn_song.autoarr;
    case 5: return &dn_song.seclen;
    case 6: return &dn_song.evolve;
    default: return &dn_song.style;
    }
}
static int32_t knob_max(const knob_t *k)
{
    switch (k->kind) {
    case K_FX: return k->idx == FX_DTIME ? NDTIME - 1 : 127;
    case K_LFO: {
        uint32_t f = k->idx & 3u;
        return f == 0u ? NLT - 1 : f == 1u ? NLRATE - 1 : f == 3u ? NLSHAPE - 1 : 127;
    }
    case K_SONG:
        switch (k->idx) {
        case 0: return 200;
        case 2: return 11;
        case 3: return NSCALE - 1;
        case 4: return 1;
        case 5: return 2;
        case 7: return NSTYLE - 1;
        default: return 127;
        }
    case K_SET: return k->idx == 0u || k->idx == 2u || k->idx == 4u ? 1 : k->idx == 1u ? 8 : 3;
    case K_LEN: return 16;
    default: return 127;
    }
}
static int32_t knob_get(const knob_t *k)
{
    switch (k->kind) {
    case K_SND: return dn_song.snd[ui.trk][k->idx];
    case K_MIX: return dn_song.mix[ui.trk][k->idx];
    case K_FX: return dn_song.fx[k->idx];
    case K_LFO: return dn_song.lfo[k->idx >> 2][k->idx & 3u];
    case K_SONG:
        if (k->idx == 5u)
            return dn_song.seclen < 43u ? 0 : dn_song.seclen < 86u ? 1 : 2;
        return *song_field(k->idx);
    case K_SET:
        return k->idx == 0u ? set.set_on : k->idx == 1u ? set.set_drops : k->idx == 2u ? set.set_mix : k->idx == 4u ? set.sync
                                                                                                         : set.set_order;
    case K_LEN: return dn_song.len[ui.trk] ? dn_song.len[ui.trk] : 16;
    case K_TRANS: return ui.transp;
    default: return 0;
    }
}
static void knob_set(const knob_t *k, int32_t v)
{
    v = clamp(v, k->kind == K_SONG && k->idx == 0u ? 60 : k->kind == K_LEN || (k->kind == K_SET && k->idx == 1u) ? 1 : 0,
              knob_max(k));
    switch (k->kind) {
    case K_SND: dn_song.snd[ui.trk][k->idx] = (uint8_t)v; break;
    case K_MIX: dn_song.mix[ui.trk][k->idx] = (uint8_t)v; break;
    case K_FX: dn_song.fx[k->idx] = (uint8_t)v; break;
    case K_LFO: dn_song.lfo[k->idx >> 2][k->idx & 3u] = (uint8_t)v; break;
    case K_SONG:
        if (k->idx == 5u)
            dn_song.seclen = (uint8_t)(v == 0 ? 30 : v == 1 ? 64 : 100);
        else
            *song_field(k->idx) = (uint8_t)v;
        break;
    case K_SET:
        if (k->idx == 0u)
            set.set_on = (uint8_t)v;
        else if (k->idx == 1u)
            set.set_drops = (uint8_t)v;
        else if (k->idx == 2u)
            set.set_mix = (uint8_t)v;
        else if (k->idx == 4u) {
            set.sync = (uint8_t)v;
            dsp_ctl.ext = set.sync;
        } else
            set.set_order = (uint8_t)v;
        return;
    case K_LEN: dn_song.len[ui.trk] = (uint8_t)v; break;
    default: return;
    }
    song_dirty = 1;
}
static void knob_text(const knob_t *k, int32_t v, char *b)   /* a value as the screen shows it */
{
    static const char *const CHORD_NAME[6] = {"ONE", "FIFTH", "MINOR", "MIN7", "MIN9", "SUS"};
    static const char *const FXT_NAME[8] = {"ZAP", "LASER", "RISE", "DOWN", "SQUELCH", "DRIP", "IMPACT", "GLITCH"};
    b[0] = 0;
    switch (k->kind) {
    case K_SND:
        if (ui.trk == T_STAB && k->idx == 3u) {
            text_cat(b, CHORD_NAME[(uint32_t)(v * 6) / 128u]);
            return;
        }
        if (ui.trk == T_FX && (k->idx == 0u || k->idx == 7u)) {
            text_cat(b, FXT_NAME[(uint32_t)(v * 8) / 128u]);
            return;
        }
        break;
    case K_FX:
        if (k->idx == FX_DTIME) {
            text_cat(b, DT_NAME[v % NDTIME]);
            return;
        }
        if (k->idx == FX_FILTER) {
            text_cat(b, v < 61 ? "LP " : v > 67 ? "HP " : "OPEN");
            if (v < 61 || v > 67)
                int_text(v < 61 ? 61 - v : v - 67, b + 3);
            return;
        }
        break;
    case K_MIX:
        if (k->idx == MX_PAN) {
            if (v == 64)
                text_cat(b, "C");
            else {
                text_cat(b, v < 64 ? "L" : "R");
                int_text(v < 64 ? 64 - v : v - 64, b + 1);
            }
            return;
        }
        break;
    case K_LFO: {
        uint32_t f = k->idx & 3u;
        if (f == 0u)
            text_cat(b, LT_NAME[v % NLT]);
        else if (f == 1u)
            text_cat(b, LR_NAME[v % NLRATE]);
        else if (f == 3u)
            text_cat(b, LS_NAME[v % NLSHAPE]);
        else
            int_text(v - 64, b);
        return;
    }
    case K_SONG:
        switch (k->idx) {
        case 0: int_text(v, b); text_cat(b, " BPM"); return;
        case 2: text_cat(b, NOTE_NAME[v % 12]); return;
        case 3: text_cat(b, SCALE_NAME[v % NSCALE]); return;
        case 4: text_cat(b, v ? "ON" : "OFF"); return;
        case 5: text_cat(b, v == 0 ? "SHORT" : v == 1 ? "NORMAL" : "LONG"); return;
        case 7: text_cat(b, STYLE_NAME[v % NSTYLE]); return;
        default: break;
        }
        break;
    case K_SET:
        if (k->idx == 0u)
            text_cat(b, v ? "ON" : "OFF");
        else if (k->idx == 1u)
            int_text(v, b);
        else if (k->idx == 2u)
            text_cat(b, v ? "MIX" : "CUT");
        else if (k->idx == 4u)
            text_cat(b, v ? "MIDI" : "OWN");
        else
            text_cat(b, ORDER_NAME[v & 3]);
        return;
    case K_TRANS:
        if (v > 0)
            text_cat(b, "+");
        int_text(v, b + (v > 0));
        return;
    default:
        break;
    }
    int_text(v, b);
}

/* the step held in STEP: its four */
static int32_t stepk_get(uint32_t s, uint32_t i)
{
    const step_t *st = &dn_song.st[ui.trk][s];
    switch (i) {
    case 0: return st->note;
    case 1: return (st->fl & ST_ACC ? 1 : 0) | (st->fl & ST_SLIDE ? 2 : 0) | (st->fl & ST_ALT ? 4 : 0);
    case 2: return (st->fl & ST_PROB_M) >> ST_PROB_SH;
    default: return (st->fl & ST_RAT_M) >> ST_RAT_SH;
    }
}
static void stepk_set(uint32_t s, uint32_t i, int32_t v)
{
    step_t *st = &dn_song.st[ui.trk][s];
    switch (i) {
    case 0: st->note = (int8_t)clamp(v, -24, 36); break;
    case 1:
        v = clamp(v, 0, 7);
        st->fl = (uint8_t)((st->fl & ~(ST_ACC | ST_SLIDE | ST_ALT)) | (v & 1 ? ST_ACC : 0u) | (v & 2 ? ST_SLIDE : 0u) |
                           (v & 4 ? ST_ALT : 0u));
        break;
    case 2: st->fl = (uint8_t)((st->fl & ~ST_PROB_M) | ((uint32_t)clamp(v, 0, 3) << ST_PROB_SH)); break;
    default: st->fl = (uint8_t)((st->fl & ~ST_RAT_M) | ((uint32_t)clamp(v, 0, 3) << ST_RAT_SH)); break;
    }
    st->fl |= ST_ON;
    song_dirty = 1;
}
static void stepk_text(uint32_t i, int32_t v, char *b)
{
    static const char *const PR[4] = {"100%", "75%", "50%", "25%"};
    b[0] = 0;
    switch (i) {
    case 0: {
        int32_t n = dsp_track_base(ui.trk) + v;
        text_cat(b, NOTE_NAME[(uint32_t)(n + 120) % 12u]);
        int_text(n / 12 - 1, b + (NOTE_NAME[(uint32_t)(n + 120) % 12u][1] ? 2 : 1));
        break;
    }
    case 1: {
        int alt_thr = ui.trk == T_BASS || ui.trk == T_PERC || ui.trk == T_ACID || ui.trk == T_STAB;
        text_cat(b, v & 1 ? "A" : "-");
        text_cat(b, v & 2 ? "S" : "-");
        text_cat(b, v & 4 ? (alt_thr ? "T" : "X") : "-");
        break;
    }
    case 2: text_cat(b, PR[v & 3]); break;
    default: b[0] = 'X'; int_text(v + 1, b + 1); break;
    }
}

static const char *knob_name(uint32_t pg, uint32_t s)
{
    const knob_t *k = &KNOB[pg][s];
    if (pg == PG_STEP && ui.step_held >= 0)
        return STEPK_NAME[s];
    return k->kind == K_SND ? SND_NAME[ui.trk][k->idx] : k->name;
}

static void page_go(uint32_t pg)
{
    ui.page = (uint8_t)(pg % NPAGES);
    ui.redraw_page = 1;
    if (ann_on()) {
        char t[32] = "PAGE ";
        text_cat(t, PAGE_NAME[ui.page]);
        ann_say(t, 0, ANN_NOW);
    }
}

static void track_go(int32_t t)
{
    ui.trk = (uint8_t)((t + NTRK) % NTRK);
    dsp_ctl.sel = ui.trk;
    ui.redraw_page = 1;
    app_say("TRACK", TRACK_NAME[ui.trk]);
}

/* the user slots: a save goes to the cued one if it is a user slot, then the one playing, then the first empty */
static void save_song(void)
{
    int32_t s = -1;
    uint32_t k;
    char t[24];
    if (ui.cue >= (int8_t)SLOT_USER)
        s = ui.cue - (int32_t)SLOT_USER;
    else if (ui.cur >= SLOT_USER)
        s = (int32_t)ui.cur - (int32_t)SLOT_USER;
    else
        for (k = 0; k < NUSER && s < 0; k++)
            if (user[k].magic != SONG_MAGIC)
                s = (int32_t)k;
    if (s < 0)
        s = NUSER - 1;
    user[s] = dn_song;
    if (ui.cur < SLOT_USER) {                 /* (a preset saved: it keeps its name, and says where it came from) */
        for (k = 0; k < 11u && slot_name(ui.cur)[k]; k++)
            user[s].name[k] = slot_name(ui.cur)[k];
        user[s].name[k] = 0;
    }
    user[s].mute = 0;
    set.slot = (uint8_t)(SLOT_USER + (uint32_t)s);
    ui.cur = set.slot;
    if (plat_store_save(OBJ_USER0 + (uint32_t)s / 8u, &user[(uint32_t)s / 8u * 8u], 8u * sizeof(song_t)) == 0 &&
        plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) {
        song_dirty = 0;
        t[0] = 'U';
        int_text(s + 1, t + 1);
        app_say("SAVED", t);
    } else
        app_say("SAVE", "FAILED");
}

/* SET: the next song, by the order chosen */
static uint32_t set_next(uint32_t cur)
{
    static const uint8_t JOURNEY[NPRESETS] = {10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,
                                              30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
                                              20, 21, 22, 23, 24, 25, 26, 27, 28, 29};
    uint32_t k;
    switch (set.set_order) {
    case 0:                                    /* a night: hypnotic, rumble, acid, then industrial */
        for (k = 0; k < NPRESETS; k++)
            if (JOURNEY[k] == cur)
                return JOURNEY[(k + 1u) % NPRESETS];
        return JOURNEY[0];
    case 1:                                    /* the same style, the next */
        if (cur < NPRESETS)
            return (cur / 10u) * 10u + (cur % 10u + 1u) % 10u;
        return 0;
    case 2:                                    /* the user songs that hold one */
        for (k = 1; k <= NUSER; k++) {
            uint32_t s = ((cur >= SLOT_USER ? cur - SLOT_USER : NUSER - 1u) + k) % NUSER;
            if (user[s].magic == SONG_MAGIC)
                return SLOT_USER + s;
        }
        return cur;
    default:
        return (cur + 1u + (plat_ticks24() >> 4) % (NPRESETS - 1u)) % NPRESETS;
    }
}

/* =================================================================== the input === */
static const uint8_t WHITE_KEYS[16] = PLAT_WHITE_KEYS, BLACK_KEYS[11] = PLAT_BLACK_KEYS;
static int key_white_index(uint32_t k)
{
    uint32_t i;
    for (i = 0; i < 16u; i++)
        if (WHITE_KEYS[i] == k)
            return (int)i;
    return -1;
}
static int key_black_index(uint32_t k)
{
    uint32_t i;
    for (i = 0; i < 11u; i++)
        if (BLACK_KEYS[i] == k)
            return (int)i;
    return -1;
}

static void key_down(uint32_t k, uint32_t vel)
{
    int w = key_white_index(k), b = key_black_index(k);
    if (ui.mode == KM_KEYS) {                  /* the selected track, played: C4 its root */
        int32_t n = (int32_t)k - 7 + 12 * ui.octave;
        ui.key_note[k] = (int8_t)n;
        dsp_key_on(ui.trk, n, vel ? vel : 100u);
        return;
    }
    if (ui.mode == KM_PERF) {
        if (w >= 0 && w < 8) {                 /* a mute */
            uint8_t bit = (uint8_t)(1u << w);
            dn_song.mute ^= bit;
            dsp_ctl.manual |= bit;             /* (held by hand now: AUTO leaves it be) */
            app_say(TRACK_NAME[w], dn_song.mute & bit ? "MUTED" : "ON");
        } else if (w >= 8) {                   /* a performance effect, while held */
            dsp_ctl.perf |= (uint8_t)(1u << (w - 8));
            app_say(PF_NAME[w - 8], "");
        } else if (b >= 0 && b < 8) {          /* a solo */
            dsp_ctl.solo ^= (uint8_t)(1u << b);
            app_say(TRACK_NAME[b], dsp_ctl.solo >> b & 1u ? "SOLO" : "UNSOLO");
        } else if (b == 8) {
            dsp_ctl.fill = 1;
            app_say("FILL", "");
        } else if (b == 9) {
            dsp_ctl.jump = 1 + SEC_BUILD;
            app_say("BUILD", "TO THE PEAK");
        } else if (b == 10) {
            dsp_ctl.jump = 1 + SEC_BREAK;
            app_say("BREAK", "");
        }
        return;
    }
    /* STEP */
    if (w >= 0) {
        ui.step_held = (int8_t)w;
        ui.step_turned = 0;
        ui.redraw_page = 1;
    } else if (b >= 0 && b < 8)
        track_go(b);
    else if (b == 8) {
        gen_mutate(&dn_song, ui.trk, plat_ticks24());
        song_dirty = 1;
        app_say("MUTATE", TRACK_NAME[ui.trk]);
    } else if (b == 9) {
        gen_track(&dn_song, ui.trk, plat_ticks24() ^ 0xA5A5u);
        song_dirty = 1;
        app_say("NEW PATTERN", TRACK_NAME[ui.trk]);
    } else if (b == 10) {
        gen_clear(&dn_song, ui.trk);
        song_dirty = 1;
        app_say("CLEAR", TRACK_NAME[ui.trk]);
    }
}

static void key_up(uint32_t k)
{
    int w = key_white_index(k);
    if (ui.mode == KM_KEYS) {
        dsp_key_off(ui.trk, ui.key_note[k]);
        return;
    }
    if (ui.mode == KM_PERF) {
        if (w >= 8)
            dsp_ctl.perf &= (uint8_t)~(1u << (w - 8));
        return;
    }
    if (w >= 0 && w == ui.step_held) {         /* STEP: tapped (not turned): on / off */
        if (!ui.step_turned) {
            step_t *st = &dn_song.st[ui.trk][w];
            st->fl ^= ST_ON;
            if ((st->fl & ST_ON) && (ui.trk == T_HATS || ui.trk == T_KICK || ui.trk == T_CLAP))
                st->note = 0;
            song_dirty = 1;
        }
        ui.step_held = -1;
        ui.redraw_page = 1;
    }
}

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k, now = plat_ms();
    int32_t e;
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit))
            key_down(k, touch_vel(k));
        else if (!(keys & bit) && (ui.keys & bit))
            key_up(k);
    }
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        switch (k) {
        case B_HOME:
            ui.mode = KM_PERF;
            page_go(PG_PERF);
            break;
        case B_SEQ:
            ui.mode = KM_STEP;
            page_go(PG_STEP);
            break;
        case B_ARP:
            ui.mode = KM_KEYS;
            page_go(PG_SND1);
            app_say("KEYS", TRACK_NAME[ui.trk]);
            break;
        case B_EDIT:
            page_go(ui.page == PG_SND1 ? PG_SND2 : PG_SND1);
            break;
        case B_ENV:
            page_go(PG_MIX);
            break;
        case B_LFO:
            page_go(ui.page == PG_LFO1 ? PG_LFO2 : PG_LFO1);
            break;
        case B_FX:
            page_go(ui.page >= PG_DELAY && ui.page < PG_OUT ? ui.page + 1u : PG_DELAY);
            break;
        case B_GLO:
            page_go(ui.page >= PG_SONG && ui.page < PG_SET ? ui.page + 1u : PG_SONG);
            break;
        case B_PLAY:
            dsp_ctl.play = (uint8_t)!dsp_ctl.play;
            app_say(dsp_ctl.play ? "PLAY" : "STOP", "");
            break;
        case B_REC:
            dsp_ctl.rec = (uint8_t)!dsp_ctl.rec;
            app_say("RECORD", dsp_ctl.rec ? "ON" : "OFF");
            break;
        case B_SEL:                            /* mix into the cued song; none cued: a fill */
            if (ui.cue >= 0 && !dsp_ctl.load) {
                song_go((uint32_t)ui.cue, LD_MIX);
                app_say("MIX INTO", slot_name((uint32_t)ui.cue));
            } else {
                dsp_ctl.fill = 1;
                app_say("FILL", "");
            }
            break;
        case B_SAVE:
            ui.save_t = now;
            ui.save_stage = 0;
            break;
        case B_OCTDN:
        case B_OCTUP:
            if (ui.mode == KM_STEP) {          /* the pattern turned a step */
                uint32_t len = dn_song.len[ui.trk] ? dn_song.len[ui.trk] : 16u, i;
                step_t tmp[NSTEP];
                for (i = 0; i < len; i++)
                    tmp[(i + (k == B_OCTUP ? 1u : len - 1u)) % len] = dn_song.st[ui.trk][i];
                for (i = 0; i < len; i++)
                    dn_song.st[ui.trk][i] = tmp[i];
                song_dirty = 1;
                app_say("NUDGE", k == B_OCTUP ? "LATER" : "EARLIER");
            } else {
                char t[4];
                ui.octave = (int8_t)clamp(ui.octave + (k == B_OCTUP ? 1 : -1), -2, 2);
                set.octave_p2 = (uint8_t)(ui.octave + 2);
                t[0] = ui.octave < 0 ? '-' : '+';
                t[1] = (char)('0' + (ui.octave < 0 ? -ui.octave : ui.octave));
                t[2] = 0;
                app_say("OCTAVE", t);
            }
            break;
        default:
            break;
        }
    }
    if (ui.save_t) {                           /* SAVE: tap cut to the cued song; held save */
        if (btn >> B_SAVE & 1u) {
            if (ui.save_stage == 0 && now - ui.save_t >= 1500u) {
                ui.save_stage = 1;
                ui.save_t = 0;
                save_song();
            }
        } else {
            if (ui.save_stage == 0) {
                if (ui.cue >= 0 && !dsp_ctl.load) {
                    song_go((uint32_t)ui.cue, LD_BAR);
                    app_say("CUT TO", slot_name((uint32_t)ui.cue));
                } else
                    app_say("HOLD SAVE", "TO SAVE THE SONG");
            }
            ui.save_t = 0;
        }
    }
    for (k = 0; k < NE; k++) {
        int32_t step;
        if ((e = plat_enc((int)k)) == 0)
            continue;
        step = now - ui.last_turn[k] < 45u ? 3 : 1;
        ui.last_turn[k] = now;
        if (k == EN_PRESET) {                  /* cue: stopped, it comes in at once */
            int32_t c = ui.cue >= 0 ? ui.cue : (int32_t)ui.cur;
            char t[24];
            if (dsp_ctl.load)
                continue;
            c = ((c + e) % (int32_t)NSLOT + (int32_t)NSLOT) % (int32_t)NSLOT;   /* (every click counts) */
            ui.cue = (int8_t)c;
            ui.cue_t = now;
            slot_label((uint32_t)c, t);
            if (!dsp_ctl.play) {
                song_go((uint32_t)c, LD_NOW);
                app_say("SONG", t);
            } else
                app_say("NEXT", t);
        } else if (k == EN_ALGO)
            track_go((int32_t)ui.trk + (e > 0 ? 1 : -1));
        else if (k == EN_SELECT) {
            char t[12];
            dn_song.tempo = (uint8_t)clamp((int32_t)dn_song.tempo + e * step, 60, 200);
            song_dirty = 1;
            int_text(dn_song.tempo, t);
            text_cat(t, " BPM");
            app_say("TEMPO", t);
        } else {
            uint32_t slot = k - EN_K1;
            char t[16];
            if (ui.page == PG_STEP && ui.step_held >= 0) {   /* the held step's four */
                int32_t v = stepk_get((uint32_t)ui.step_held, slot) + e;
                stepk_set((uint32_t)ui.step_held, slot, v);
                ui.step_turned = 1;
                stepk_text(slot, stepk_get((uint32_t)ui.step_held, slot), t);
                if (slot == 0u && !dsp_ctl.play) {   /* (stopped: hear the note) */
                    dsp_key_on(ui.trk, dn_song.st[ui.trk][ui.step_held].note, 90u);
                    dsp_key_off(ui.trk, dn_song.st[ui.trk][ui.step_held].note);
                }
                app_say(STEPK_NAME[slot], t);
            } else {
                const knob_t *kn = &KNOB[ui.page][slot];
                int32_t mx = knob_max(kn), d = mx > 20 ? e * step : (e > 0 ? 1 : -1);
                if (kn->kind == K_TRANS) {     /* every note of the track, a semitone */
                    uint32_t i;
                    for (i = 0; i < NSTEP; i++)
                        dn_song.st[ui.trk][i].note = (int8_t)clamp(dn_song.st[ui.trk][i].note + (e > 0 ? 1 : -1), -24, 36);
                    ui.transp += e > 0 ? 1 : -1;
                    song_dirty = 1;
                } else
                    knob_set(kn, knob_get(kn) + d);
                knob_text(kn, knob_get(kn), t);
                app_say(knob_name(ui.page, slot), t);
                if (kn->kind == K_SET && kn->idx == 0u && set.set_on)
                    app_say("SET", "PLAYS ON BY ITSELF");
            }
            ui.turned_at[slot] = now;
            ui.redraw_page = 1;
        }
    }
    if (ui.mode != KM_STEP && ui.step_held >= 0)
        ui.step_held = -1;
    ui.keys = keys;
    ui.btn = btn;
}

void app_input_only(void) { input(); }

/* =================================================================== the colours === */
/* each style its two lights: RUMBLE blood red and steel, HYPNOTIC ice blue and violet, INDUSTRIAL molten amber and
 * white heat, ACID acid green and yellow; the eight tracks their own */
static const uint8_t STYLE_RGB[NSTYLE][2][3] = {
    {{255, 24, 36}, {150, 165, 190}}, {{40, 160, 255}, {130, 80, 255}}, {{255, 110, 0}, {255, 225, 190}},
    {{170, 255, 0}, {255, 225, 0}},
};
static const uint8_t TRK_RGB[NTRK][3] = {{255, 60, 80}, {255, 150, 30}, {255, 235, 80}, {120, 255, 90},
                                         {40, 230, 210}, {60, 160, 255}, {180, 90, 255}, {255, 70, 220}};
static uint16_t rgbb(const uint8_t *c, float b)
{
    b = fm_clampf(b, 0.0f, 1.0f);
    return RGB((int32_t)((float)c[0] * b), (int32_t)((float)c[1] * b), (int32_t)((float)c[2] * b));
}
static uint16_t neon(uint32_t i, float b) { return rgbb(STYLE_RGB[dn_song.style % NSTYLE][i & 1u], b); }
static uint16_t tcol(uint32_t t, float b) { return rgbb(TRK_RGB[t % NTRK], b); }
static uint16_t mix_col(uint16_t a, uint16_t b, float t)
{
    int32_t ra = a >> 11, ga = a >> 5 & 63, ba = a & 31, rb = b >> 11, gb = b >> 5 & 63, bb = b & 31;
    t = fm_clampf(t, 0.0f, 1.0f);
    return (uint16_t)((uint32_t)(ra + (int32_t)((float)(rb - ra) * t)) << 11 |
                      (uint32_t)(ga + (int32_t)((float)(gb - ga) * t)) << 5 | (uint32_t)(ba + (int32_t)((float)(bb - ba) * t)));
}
static float cos_turns(float ph) { return fm_sin_turns(ph + 0.25f); }

/* =================================================================== the header === */
static void draw_head(void)
{
    char t[40], n[12];
    uint32_t now = plat_ms();
    int32_t x;
    cv_begin(240, 40, C_BLACK);
    slot_label(ui.cur, t);
    cv_text(8, 3, &FONT_M, t, neon(0, 1.0f));
    {                                         /* the tempo */
        int32_t bpm10 = (int32_t)(dsp_viz.tempo * 10.0f + 0.5f);
        int_text(bpm10 / 10, t);
        text_cat(t, ".");
        int_text(bpm10 % 10, n);
        text_cat(t, n);
        cv_text(232 - text_w(&FONT_B, t), 7, &FONT_B, t, dsp_viz.ext_ok && dsp_ctl.ext ? C_WHITE : neon(1, 1.0f));
    }
    if (now < ui.msg_until) {
        x = cv_text(8, 26, &FONT_XS, ui.msg[0], C_WHITE);
        cv_text(x + 6, 26, &FONT_XS, ui.msg[1], neon(1, 1.0f));
    } else if (ui.cue >= 0 && ui.cue != (int8_t)ui.cur) {
        t[0] = 0;
        text_cat(t, dsp_ctl.load ? (dsp_ctl.load == LD_MIX || dsp_viz.mixing ? "MIXING " : "AT THE BAR ") : "NEXT ");
        x = cv_text(8, 26, &FONT_XS, t, (now >> 8 & 1u) ? C_WHITE : C_GRAY);
        slot_label((uint32_t)ui.cue, t);
        cv_text(x + 2, 26, &FONT_XS, t, neon(1, 1.0f));
    } else {
        t[0] = 0;
        text_cat(t, STYLE_NAME[dn_song.style % NSTYLE]);
        text_cat(t, "  ");
        text_cat(t, NOTE_NAME[dn_song.root % 12u]);
        text_cat(t, " ");
        text_cat(t, SCALE_NAME[dn_song.scale % NSCALE]);
        cv_text(8, 26, &FONT_XS, t, C_GRAY);
    }
    x = 232;
    {
        const char *b0 = 0;
        if (!dsp_ctl.play)
            b0 = "STOP";
        else if (dn_song.autoarr || dsp_viz.mixing) {
            t[0] = 0;
            text_cat(t, SEC_NAME[dsp_viz.section % NSEC]);
            text_cat(t, " ");
            int_text(dsp_viz.sec_bar + 1u, n);
            text_cat(t, n);
            text_cat(t, "/");
            int_text(dsp_viz.sec_len, n);
            text_cat(t, n);
            b0 = t;
        } else {
            int_text((int32_t)dsp_viz.bar + 1, t);
            text_cat(t, ".");
            int_text((int32_t)(dsp_viz.beat16 >> 2 & 3u) + 1, n);
            text_cat(t, n);
            b0 = t;
        }
        if (now >= ui.msg_until)
            x = cv_text(x - text_w(&FONT_XS, b0), 26, &FONT_XS, b0, dsp_viz.section == SEC_DROP ? C_WHITE : neon(0, 0.8f)) -
                text_w(&FONT_XS, b0) - 6;
    }
    if (now >= ui.msg_until && !(ui.cue >= 0 && ui.cue != (int8_t)ui.cur)) {
        if (dsp_ctl.rec)
            x = cv_text(x - text_w(&FONT_XS, "REC"), 26, &FONT_XS, "REC", RGB(255, 40, 40)) - text_w(&FONT_XS, "REC") - 6;
        if (set.set_on)
            x = cv_text(x - text_w(&FONT_XS, "SET"), 26, &FONT_XS, "SET", neon(1, 1.0f)) - text_w(&FONT_XS, "SET") - 6;
        if (dsp_ctl.ext)
            cv_text(x - text_w(&FONT_XS, "EXT"), 26, &FONT_XS, "EXT", dsp_viz.ext_ok ? C_WHITE : C_DIM);
    }
    cv_rect(0, 39, 240, 1, neon(0, 0.35f));
    cv_blit(0, 0);
}

/* ====================================================================== the scene === */
/* the middle of the screen: 240 x 120, drawn in two strips of 60 in turn (cv_oy) */
#define SC_H 120
static struct {
    uint32_t ring_at[8], ring_n, kick_seen, trig_seen[NTRK], flash_at[NTRK];
    float rot, spin, last_t, zt, pump_h[120], rum_h[120];
    uint32_t pump_w, pump_t;
} sc;

static void scene_tick(uint32_t now)           /* once for both strips: the rings, the spin */
{
    uint32_t t;
    float dt = sc.last_t > 0.0f ? ((float)now - sc.last_t) * 0.001f : 0.03f;
    sc.last_t = (float)now;
    dt = fm_minf(dt, 0.1f);
    if (dsp_viz.trig[T_KICK] != sc.kick_seen) {   /* a kick: a ring goes out */
        sc.kick_seen = dsp_viz.trig[T_KICK];
        sc.ring_at[sc.ring_n++ & 7u] = now;
    }
    for (t = 0; t < NTRK; t++)
        if (dsp_viz.trig[t] != sc.trig_seen[t]) {
            sc.trig_seen[t] = dsp_viz.trig[t];
            sc.flash_at[t] = now;
        }
    /* the spin: with the tempo, slowed to a stop by the tape stop, faster in a riser */
    sc.spin = (dsp_ctl.play ? dsp_viz.tempo / 130.0f : 0.15f) * dsp_viz.stop * (1.0f + 2.5f * dsp_viz.riser);
    sc.rot += dt * 0.06f * sc.spin;
    if (sc.rot > 1.0f)
        sc.rot -= 1.0f;
    sc.zt += dt * 0.55f * sc.spin;             /* the corridor: about a frame a beat */
    if (sc.zt > 1.0f)
        sc.zt -= 1.0f;
    if (now - sc.pump_t >= 33u) {
        sc.pump_t = now;
        sc.rum_h[sc.pump_w % 120u] = fm_minf(dsp_viz.rumble * 2.5f, 1.0f);
        sc.pump_h[sc.pump_w++ % 120u] = dsp_viz.pump;
    }
}

static void draw_poly(int32_t cx, int32_t cy, float r, float sq, uint16_t c, uint32_t n)   /* a polygon of n sides */
{
    uint32_t k;
    int32_t px = 0, py = 0;
    for (k = 0; k <= n; k++) {
        float a = (float)k / (float)n + sc.rot * (n < 12u ? 1.0f : 0.0f);
        int32_t x = cx + (int32_t)(cos_turns(a) * r), y = cy + (int32_t)(fm_sin_turns(a) * r * sq);
        if (k)
            cv_line(px, py, x, y, c);
        px = x;
        py = y;
    }
}

/* PERFORM: the pit. A warehouse corridor running at you with the tempo; every kick sends a frame of light out of the
 * dark; the rumble shakes it and writes itself along the floor like a seismograph; the tracks' lasers sweep from the
 * ceiling as they hit; a roll strobes, a riser pulls the light into the middle, a tape stop stalls it all */
static void frame_rect(int32_t cx, int32_t cy, float s, uint16_t c)
{
    int32_t w = (int32_t)(120.0f * s), h = (int32_t)(56.0f * s);
    cv_line(cx - w, cy - h, cx + w, cy - h, c);
    cv_line(cx - w, cy + h, cx + w, cy + h, c);
    cv_line(cx - w, cy - h, cx - w, cy + h, c);
    cv_line(cx + w, cy - h, cx + w, cy + h, c);
}
static void draw_pit(uint32_t now)
{
    uint32_t k, i;
    float kick = dsp_viz.kick, rum = fm_minf(dsp_viz.rumble * 2.5f, 1.0f), strobe = 1.0f;
    int32_t cx = 120, cy = 50, shake = (int32_t)(rum * 3.0f * fm_sin_turns((float)now * 0.031f));
    if (dsp_viz.roll)                          /* a roll strobes */
        strobe = ((now / (uint32_t)(dsp_viz.roll >= 16u ? 40u : 80u)) & 1u) ? 1.0f : 0.3f;
    cy += shake;
    for (k = 0; k < 9u; k++) {                 /* the floor and the ceiling, running to the dark */
        int32_t x = cx + ((int32_t)k - 4) * 70;
        cv_line(cx, cy, x, SC_H - 1, neon(0, 0.10f + 0.05f * kick));
        cv_line(cx, cy, x, 0, neon(1, 0.05f));
    }
    for (k = 0; k < 7u; k++) {                 /* the corridor's frames, coming at you */
        float z = (float)k / 7.0f + sc.zt, s;
        z -= (float)(int32_t)z;
        s = 0.04f + z * z * 1.5f;
        frame_rect(cx, cy, s, neon(k & 1u, (0.05f + 0.25f * z) * strobe));
    }
    for (k = 0; k < 8u; k++) {                 /* the kicks' frames of light */
        uint32_t age = now - sc.ring_at[k];
        float a;
        if (!sc.ring_at[k] || age > 1100u)
            continue;
        a = (float)age * (1.0f / 1100.0f);
        frame_rect(cx, cy, 0.05f + a * a * 1.4f, mix_col(C_WHITE, neon(0, 1.0f), a));
        if (a > 0.1f)
            frame_rect(cx, cy, 0.05f + a * a * 1.4f + 0.02f, neon(1, (1.0f - a) * (1.0f - a) * 0.7f * strobe));
    }
    for (k = 0; k < NTRK; k++) {               /* the lasers: from the ceiling, a track each, as it hits */
        uint32_t age = now - sc.flash_at[k];
        float f = age < 350u ? 1.0f - (float)age * (1.0f / 350.0f) : 0.0f;
        float on = (dsp_ctl.solo ? (dsp_ctl.solo >> k & 1u) : !(dsp_viz.auto_mute >> k & 1u) && !(dn_song.mute >> k & 1u))
                       ? 1.0f : 0.0f;
        float sw = fm_sin_turns(sc.rot * 3.0f + (float)k * 0.125f);
        int32_t x0 = 30 + (int32_t)k * 25, x1 = cx + (int32_t)(sw * 150.0f);
        if (k == T_KICK || f * on < 0.05f)
            continue;
        cv_line(x0, 0, x1, SC_H - 1, tcol(k, f * on * strobe));
        if (f > 0.6f)
            cv_line(x0 + 1, 0, x1 + 1, SC_H - 1, tcol(k, (f - 0.6f) * 2.0f * on));
    }
    {                                          /* the heart: the kick, at the vanishing point */
        int32_t r = 2 + (int32_t)(kick * 9.0f);
        cv_rect(cx - r, cy - r, 2 * r + 1, 2 * r + 1, kick > 0.6f ? C_WHITE : neon(0, 0.3f + kick));
    }
    for (i = 1; i < 120u; i++) {               /* the seismograph: the rumble, along the floor */
        float v0 = sc.rum_h[(sc.pump_w + i - 1u) % 120u], v1 = sc.rum_h[(sc.pump_w + i) % 120u];
        int32_t y0 = 110 + (int32_t)(v0 * 9.0f * (((i - 1u) & 1u) ? 1.0f : -1.0f));
        int32_t y1 = 110 + (int32_t)(v1 * 9.0f * ((i & 1u) ? 1.0f : -1.0f));
        cv_line((int32_t)(i - 1u) * 2, y0, (int32_t)i * 2, y1, mix_col(neon(0, 0.5f), C_WHITE, v1 * 0.6f));
    }
    if (dsp_viz.riser > 0.02f)                 /* a riser: light pulled into the middle */
        for (i = 0; i < 40u; i++) {
            float a = (float)i / 40.0f + sc.rot * 4.0f, r = 30.0f + 110.0f * (1.0f - dsp_viz.riser) * (float)((i * 37u) % 11u) / 10.0f;
            cv_line(cx + (int32_t)(cos_turns(a) * r), cy + (int32_t)(fm_sin_turns(a) * r * 0.5f),
                    cx + (int32_t)(cos_turns(a) * r * 0.8f), cy + (int32_t)(fm_sin_turns(a) * r * 0.4f),
                    mix_col(C_BLACK, C_WHITE, dsp_viz.riser));
        }
}

/* STEP: the whole song: eight rows of sixteen, its playheads, the held step */
static void draw_grid(uint32_t now)
{
    uint32_t t, i;
    for (t = 0; t < NTRK; t++) {
        int32_t y = (int32_t)t * 15;
        uint32_t len = dn_song.len[t] ? dn_song.len[t] : 16u, cur = dsp_viz.step[t];
        int sel = t == ui.trk, on = !(dn_song.mute >> t & 1u) && !(dsp_viz.auto_mute >> t & 1u);
        uint32_t age = now - sc.flash_at[t];
        cv_text(1, y + 1, &FONT_T, TRACK_NAME[t], sel ? C_WHITE : tcol(t, on ? 0.8f : 0.3f));
        if (sel)
            cv_rect(0, y + 13, 26, 1, tcol(t, 1.0f));
        for (i = 0; i < NSTEP; i++) {
            const step_t *st = &dn_song.st[t][i];
            int32_t x = 28 + (int32_t)i * 13;
            uint16_t c;
            if (i >= len) {
                cv_rect(x, y + 6, 11, 1, C_LINE);
                continue;
            }
            if (st->fl & ST_ON) {
                float b = (st->fl & ST_ACC ? 1.0f : 0.65f) * (on ? 1.0f : 0.35f);
                c = tcol(t, b);
                if (dsp_ctl.play && i == cur && age < 120u)
                    c = C_WHITE;
                cv_rect(x, y + 1, 11, 11, c);
                if (st->fl & ST_RAT_M) {       /* ratchets: dots */
                    uint32_t r = ((st->fl & ST_RAT_M) >> ST_RAT_SH) + 1u, j;
                    for (j = 0; j < r; j++)
                        cv_pset(x + 2 + (int32_t)j * 2, y + 10, C_BLACK);
                }
                if (st->fl & ST_SLIDE)         /* a slide: into the next */
                    cv_rect(x + 11, y + 5, 2, 2, c);
                if (st->fl & ST_ALT)
                    cv_rect(x + 4, y + 4, 3, 3, C_BLACK);
                if (st->fl & ST_PROB_M)
                    cv_rect(x, y + 1, 11, 1, C_BLACK);
            } else
                cv_rect(x, y + 1, 11, 11, (i & 3u) == 0u ? C_LINE : RGB(18, 18, 24));
            if (dsp_ctl.play && i == cur)      /* the playhead of this row (its own length) */
                cv_rect(x, y + 12, 11, 1, sel ? C_WHITE : neon(0, 0.8f));
            if (sel && (int32_t)i == ui.step_held) {
                cv_rect(x - 1, y, 13, 1, C_WHITE);
                cv_rect(x - 1, y + 12, 13, 1, C_WHITE);
                cv_rect(x - 1, y, 1, 13, C_WHITE);
                cv_rect(x + 11, y, 1, 13, C_WHITE);
            }
        }
    }
}

/* SOUND: the selected track's notes as a piano roll, its level, the sound going out */
static void draw_track(uint32_t now)
{
    uint32_t i, t = ui.trk, len = dn_song.len[t] ? dn_song.len[t] : 16u;
    int32_t px = 0, py = 30, lo = 99, hi = -99;
    uint32_t base = dsp_viz.scope_w;
    float g = 0.0f;
    for (i = 0; i < VIZ_SCOPE; i++)
        g = fm_maxf(g, fm_fabsf(dsp_viz.scope[i]));
    g = g > 0.02f ? 26.0f / g : 0.0f;
    for (i = 0; i < VIZ_SCOPE; i++) {          /* the scope, top half */
        int32_t y = 30 - (int32_t)(dsp_viz.scope[(base + i) % VIZ_SCOPE] * g);
        if (i)
            cv_line(px, py, (int32_t)i * 2, y, tcol(t, 0.8f));
        px = (int32_t)i * 2;
        py = y;
    }
    cv_text(4, 2, &FONT_XS, TRACK_NAME[t], tcol(t, 1.0f));
    cv_rect(236, 58 - (int32_t)(fm_minf(dsp_viz.lvl[t], 1.0f) * 56.0f), 4, (int32_t)(fm_minf(dsp_viz.lvl[t], 1.0f) * 56.0f) + 1,
            tcol(t, 1.0f));
    for (i = 0; i < len; i++)                  /* the roll, bottom half: the notes' range fitted */
        if (dn_song.st[t][i].fl & ST_ON) {
            lo = dn_song.st[t][i].note < lo ? dn_song.st[t][i].note : lo;
            hi = dn_song.st[t][i].note > hi ? dn_song.st[t][i].note : hi;
        }
    if (hi < lo)
        lo = hi = 0;
    if (hi - lo < 12) {
        lo -= (12 - (hi - lo)) / 2;
        hi = lo + 12;
    }
    for (i = 0; i < NSTEP; i++) {
        int32_t x = 2 + (int32_t)i * 15;
        const step_t *st = &dn_song.st[t][i];
        if (i >= len)
            continue;
        cv_rect(x, 118, 13, 1, (i & 3u) == 0u ? neon(0, 0.5f) : C_LINE);
        if (st->fl & ST_ON) {
            int32_t y = 112 - (st->note - lo) * 46 / (hi - lo);
            uint16_t c = tcol(t, st->fl & ST_ACC ? 1.0f : 0.6f);
            if (dsp_ctl.play && i == dsp_viz.step[t] && now - sc.flash_at[t] < 150u)
                c = C_WHITE;
            cv_rect(x, y, (st->fl & ST_SLIDE) ? 15 : 13, 5, c);
        }
        if (dsp_ctl.play && i == dsp_viz.step[t])
            cv_rect(x, 64, 13, 1, C_WHITE);
    }
}

/* MIX: eight channels, their meters, mutes and solos, pan, sends */
static void draw_mixer(uint32_t now)
{
    uint32_t t;
    (void)now;
    for (t = 0; t < NTRK; t++) {
        int32_t x = 4 + (int32_t)t * 29, h = (int32_t)(fm_minf(dsp_viz.lvl[t] * 1.3f, 1.0f) * 80.0f), k;
        int on = dsp_ctl.solo ? (int)(dsp_ctl.solo >> t & 1u) : !(dn_song.mute >> t & 1u);
        const uint8_t *mx = dn_song.mix[t];
        for (k = 0; k < h; k += 3)             /* the meter, in segments */
            cv_rect(x, 96 - k, 22, 2, k > 66 ? C_WHITE : tcol(t, (on ? 0.4f : 0.15f) + 0.6f * (float)k / 80.0f));
        cv_rect(x, 98, 22, 1, tcol(t, t == ui.trk ? 1.0f : 0.3f));
        cv_rect(x + 10 + ((int32_t)mx[MX_PAN] - 64) * 10 / 64, 102, 3, 3, C_GRAY);
        cv_rect(x, 108, (int32_t)mx[MX_DELAY] * 22 / 127, 2, neon(0, 0.8f));
        cv_rect(x, 112, (int32_t)mx[MX_REVERB] * 22 / 127, 2, neon(1, 0.8f));
        cv_text(x, 2, &FONT_T, TRACK_NAME[t], t == ui.trk ? C_WHITE : tcol(t, on ? 0.9f : 0.3f));
        if (dsp_ctl.solo >> t & 1u)
            cv_text(x, 12, &FONT_T, "S", C_WHITE);
    }
}

/* LFO: its wave going by, where it is, what it moves */
static void draw_lfo(uint32_t now)
{
    uint32_t k = ui.page == PG_LFO2 ? 1u : 0u, x;
    const uint8_t *l = dn_song.lfo[k];
    int32_t py = 0;
    float depth = ((float)l[LF_DEPTH] - 64.0f) / 63.0f;
    (void)now;
    for (x = 0; x < 240u; x += 2u) {
        float ph = (float)x / 120.0f, v;
        ph -= (float)(int32_t)ph;
        switch (l[LF_SHAPE] % NLSHAPE) {
        case 0: v = fm_sin_turns(ph); break;
        case 1: v = ph < 0.5f ? 4.0f * ph - 1.0f : 3.0f - 4.0f * ph; break;
        case 2: v = 1.0f - 2.0f * ph; break;
        case 3: v = 2.0f * ph - 1.0f; break;
        case 4: v = ph < 0.5f ? 1.0f : -1.0f; break;
        default: v = (float)((int32_t)((x / 30u) * 2654435761u >> 28) - 8) / 8.0f; break;
        }
        {
            int32_t y = 60 - (int32_t)(v * depth * 44.0f);
            if (x)
                cv_line((int32_t)x - 2, py, (int32_t)x, y, neon(k, 0.8f));
            py = y;
        }
    }
    cv_rect(0, 60, 240, 1, C_LINE);
    {
        int32_t y = 60 - (int32_t)(dsp_viz.lfo[k] * 44.0f);
        cv_rect(116, y - 3, 7, 7, C_WHITE);
        cv_rect(0, y, 240, 1, neon(k, 0.25f));
    }
    cv_text(4, 2, &FONT_XS, LT_NAME[l[LF_TGT] % NLT], neon(k, 1.0f));
    cv_text(236 - text_w(&FONT_XS, LR_NAME[l[LF_RATE] % NLRATE]), 2, &FONT_XS, LR_NAME[l[LF_RATE] % NLRATE], C_GRAY);
}

/* a filter's response: the DJ filter's */
static void draw_dj(void)
{
    int32_t x, py = 0;
    float dj = dsp_viz.dj, q = 0.7f + 4.5f * (float)dn_song.fx[FX_FRES] / 127.0f;
    float fc = dj > 0.0f ? 16.0f * fm_exp2f(dj * 8.8f) : 19000.0f * fm_exp2f(dj * 8.0f);
    for (x = 0; x < 240; x += 2) {
        float f = 20.0f * fm_exp2f((float)x * (9.97f / 240.0f)), r = f / fc, r2 = r * r, den, m, y;
        den = (1.0f - r2) * (1.0f - r2) + r2 / (q * q);
        m = dj > 0.0f ? r2 / fm_sqrtf(den) : 1.0f / fm_sqrtf(den);
        y = fm_clampf(70.0f - 8.0f * fm_log2f(fm_maxf(m, 1e-4f)), 8.0f, 116.0f);
        if (x)
            cv_line(x - 2, py, x, (int32_t)y, neon(0, 1.0f));
        cv_rect(x, (int32_t)y + 1, 2, 118 - (int32_t)y, neon(1, 0.15f));
        py = (int32_t)y;
    }
}

/* the effects' pages */
static void draw_fx(uint32_t now)
{
    float t = (float)now * 0.001f;
    uint32_t k;
    if (ui.page == PG_DELAY) {                 /* the repeats, walking away left and right as they fade */
        float fbk = 0.15f + 0.8f * (float)dn_song.fx[FX_DFB] / 127.0f, amp = 1.0f;
        float per = 60.0f / fm_maxf(dsp_viz.tempo, 60.0f) / 4.0f * (dn_song.fx[FX_DTIME] + 1u), ph = t / per;
        ph -= (float)(int32_t)ph;
        for (k = 0; k < 9u; k++) {
            int32_t dx = (int32_t)(((float)k + ph) * 13.0f), h = (int32_t)(amp * 50.0f * (0.4f + dsp_viz.dly[k & 1u] * 1.5f));
            h = clamp(h, 1, 56);
            cv_rect(120 - dx - 2, 60 - h, 3, h * 2, neon(k & 1u, amp));
            cv_rect(120 + dx, 60 - h, 3, h * 2, neon(k & 1u, amp));
            amp *= fbk;
        }
        cv_rect(119, 4, 2, 112, C_WHITE);
    } else if (ui.page == PG_REVERB) {         /* rings going out, as big as the room */
        float size = 0.4f + (float)dn_song.fx[FX_RSIZE] / 127.0f, e = fm_minf(dsp_viz.rev * 3.0f + 0.2f, 1.0f);
        for (k = 0; k < 6u; k++) {
            float ph = t * (0.3f / size) + (float)k / 6.0f;
            ph -= (float)(int32_t)ph;
            draw_poly(120, 60, 4.0f + ph * 120.0f * size, 0.5f, neon(k & 1u, e * (1.0f - ph)), 24u);
        }
    } else if (ui.page == PG_PUMP) {           /* the pump: the sidechain's gain, the last four seconds */
        int32_t x, py = 0;
        for (x = 0; x < 120; x++) {
            float v = sc.pump_h[(sc.pump_w + (uint32_t)x) % 120u];
            int32_t y = 110 - (int32_t)(v * 100.0f);
            cv_rect(x * 2, y, 2, 116 - y, neon(1, 0.2f));
            if (x)
                cv_line(x * 2 - 2, py, x * 2, y, neon(0, 1.0f));
            py = y;
        }
        cv_text(4, 2, &FONT_XS, "SIDECHAIN", C_GRAY);
    } else
        draw_dj();
}

/* SONG / ARRANGE / SET: where the song is in its arrangement; the set, coming up */
static void draw_arr(uint32_t now)
{
    static const uint8_t SEC_RGB[NSEC][3] = {{80, 120, 255}, {255, 200, 40}, {255, 40, 200}, {40, 220, 200}};
    uint32_t s, total = 0;
    int32_t x = 4;
    char t[32];
    (void)now;
    for (s = 0; s < NSEC; s++)
        total += s == SEC_DROP ? 32u : s == SEC_INTRO || s == SEC_BREAK ? 16u : 8u;
    for (s = 0; s < NSEC; s++) {               /* the cycle: intro, build, peak, break */
        int32_t w = (int32_t)((s == SEC_DROP ? 32u : s == SEC_INTRO || s == SEC_BREAK ? 16u : 8u) * 232u / total);
        int cur = dsp_viz.section == s && (dn_song.autoarr || dsp_viz.mixing);
        cv_rect(x, 20, w - 2, 26, rgbb(SEC_RGB[s], cur ? 0.9f : 0.25f));
        cv_text(x + 3, 26, &FONT_T, SEC_NAME[s], cur ? C_BLACK : C_GRAY);
        if (cur && dsp_viz.sec_len)
            cv_rect(x + (w - 2) * dsp_viz.sec_bar / dsp_viz.sec_len, 16, 2, 34, C_WHITE);
        x += w;
    }
    cv_text(4, 2, &FONT_XS, dn_song.autoarr || dsp_viz.mixing ? "ARRANGEMENT" : "ARRANGEMENT OFF", C_GRAY);
    t[0] = 0;                                  /* the set */
    text_cat(t, "NOW  ");
    slot_label(ui.cur, t + 5);
    cv_text(4, 62, &FONT_S, t, neon(0, 1.0f));
    t[0] = 0;
    text_cat(t, set.set_on ? "NEXT " : "CUED ");
    if (ui.cue >= 0 && ui.cue != (int8_t)ui.cur)
        slot_label((uint32_t)ui.cue, t + 5);
    else if (set.set_on)
        slot_label(set_next(ui.cur), t + 5);
    else
        text_cat(t, "-");
    cv_text(4, 84, &FONT_S, t, neon(1, 1.0f));
    {
        char d[24] = "PEAKS ";
        char n[6];
        int_text((int32_t)dsp_viz.drops, n);
        text_cat(d, n);
        if (set.set_on) {
            text_cat(d, " / ");
            int_text(set.set_drops, n);
            text_cat(d, n);
            text_cat(d, "  ");
            text_cat(d, ORDER_NAME[set.set_order & 3u]);
        }
        cv_text(4, 106, &FONT_XS, d, C_GRAY);
    }
}

static void draw_scene(uint32_t strip)
{
    uint32_t now = plat_ms();
    if (strip == 0u)
        scene_tick(now);
    cv_begin(240, SC_H / 2, C_BLACK);
    cv_oy = -(int32_t)strip * (SC_H / 2);
    switch (ui.page) {
    case PG_PERF: draw_pit(now); break;
    case PG_STEP: draw_grid(now); break;
    case PG_SND1:
    case PG_SND2: draw_track(now); break;
    case PG_MIX: draw_mixer(now); break;
    case PG_LFO1:
    case PG_LFO2: draw_lfo(now); break;
    case PG_DELAY:
    case PG_REVERB:
    case PG_PUMP:
    case PG_OUT: draw_fx(now); break;
    default: draw_arr(now); break;
    }
    cv_oy = 0;
    cv_blit(0, 40u + strip * (SC_H / 2));
}

/* ==================================================================== the page === */
static void draw_page(void)
{
    char t[24];
    uint32_t now = plat_ms(), s;
    int32_t x;
    cv_begin(240, 80, C_BLACK);
    cv_rect(0, 0, 240, 1, neon(0, 0.35f));
    x = cv_text(8, 4, &FONT_XS, ui.page == PG_STEP && ui.step_held >= 0 ? "STEP EDIT" : PAGE_NAME[ui.page], neon(0, 1.0f));
    for (s = 0; s < NPAGES; s++)
        cv_rect(x + 6 + (int32_t)s * 4, 9, 2, 3, s == ui.page ? neon(0, 1.0f) : C_LINE);
    {
        char o[24];
        o[0] = 0;
        text_cat(o, MODE_NAME[ui.mode]);
        text_cat(o, "  ");
        text_cat(o, TRACK_NAME[ui.trk]);
        cv_text(232 - text_w(&FONT_XS, o), 4, &FONT_XS, o, tcol(ui.trk, 1.0f));
    }
    for (s = 0; s < 4u; s++) {
        int32_t cx = 4 + (int32_t)s * 59, bw, v, mx;
        int lit = ui.turned_at[s] && now - ui.turned_at[s] < 600u;
        const knob_t *kn = &KNOB[ui.page][s];
        if (ui.page == PG_STEP && ui.step_held >= 0) {
            v = stepk_get((uint32_t)ui.step_held, s);
            stepk_text(s, v, t);
            mx = s == 0u ? 60 : s == 1u ? 7 : 3;
            if (s == 0u)
                v += 24;
        } else {
            v = knob_get(kn);
            knob_text(kn, v, t);
            mx = knob_max(kn);
            if (kn->kind == K_TRANS)
                v = mx = 0;
        }
        cv_text(cx + 2, 22, &FONT_XS, knob_name(ui.page, s), lit ? C_WHITE : C_GRAY);
        if (text_w(&FONT_B, t) > 56)           /* (a long value in a smaller hand) */
            cv_text(cx + 2, 40, &FONT_XS, t, lit ? C_WHITE : neon(s & 1u, 1.0f));
        else
            cv_text(cx + 2, 37, &FONT_B, t, lit ? C_WHITE : neon(s & 1u, 1.0f));
        cv_rect(cx + 2, 58, 52, 3, C_LINE);
        bw = mx > 0 ? clamp(v, 0, mx) * 52 / mx : 0;
        cv_rect(cx + 2, 58, bw, 3, lit ? C_WHITE : neon(s & 1u, 0.9f));
    }
    {
        char f[48] = "VOL ";
        int_text((int32_t)(plat_master() * 100u / 4096u), t);
        text_cat(f, t);
        text_cat(f, "%  CPU ");
        int_text((int32_t)plat_cpu_pct(), t);
        text_cat(f, t);
        text_cat(f, "%");
        if (dsp_ctl.eco)
            text_cat(f, "  ECO");
        if (song_dirty)
            text_cat(f, "  *");
        cv_text(8, 66, &FONT_T, f, C_DIM);
        t[0] = 0;
        text_cat(t, STYLE_NAME[dn_song.style % NSTYLE]);
        cv_text(232 - text_w(&FONT_T, t), 66, &FONT_T, t, neon(1, 0.8f));
    }
    cv_blit(0, 160);
}

/* =================================================================== the lights === */
static void lights(void)
{
    uint32_t now = plat_ms(), lit = 1u << PAGE_BTN[ui.page], mid = 0, dim = 0, k, t;
    uint32_t lk = 0, mk = 0, dk = 0;
    if (dsp_ctl.play)
        lit |= LED_PLAY_GREEN;
    if (dsp_ctl.rec)
        lit |= 1u << B_REC;
    if (ui.cue >= 0 && ui.cue != (int8_t)ui.cur && (now >> 8 & 1u))
        lit |= (1u << B_SEL) | (1u << B_SAVE);
    if (ui.mode == KM_KEYS)
        lit |= 1u << B_ARP;
    lit |= ui.btn;
    if (ui.mode == KM_STEP) {                  /* the steps: on mid, accented lit, the playhead lit */
        uint32_t len = dn_song.len[ui.trk] ? dn_song.len[ui.trk] : 16u;
        for (k = 0; k < 16u; k++) {
            const step_t *st = &dn_song.st[ui.trk][k];
            uint32_t bit = 1u << WHITE_KEYS[k];
            if (k >= len)
                continue;
            if (dsp_ctl.play && k == dsp_viz.step[ui.trk])
                lk |= bit;
            else if ((st->fl & ST_ON) && (st->fl & ST_ACC))
                lk |= bit;
            else if (st->fl & ST_ON)
                mk |= bit;
            else if ((k & 3u) == 0u)
                dk |= bit;
        }
        for (t = 0; t < NTRK; t++) {
            if (t == ui.trk)
                lk |= 1u << BLACK_KEYS[t];
            else
                dk |= 1u << BLACK_KEYS[t];
        }
        dk |= (1u << BLACK_KEYS[8]) | (1u << BLACK_KEYS[9]) | (1u << BLACK_KEYS[10]);
    } else if (ui.mode == KM_PERF) {           /* mutes lit when playing, the effects as held, solos */
        for (t = 0; t < NTRK; t++) {
            int on = !(dn_song.mute >> t & 1u) && !(dsp_viz.auto_mute >> t & 1u);
            if (on)
                lk |= 1u << WHITE_KEYS[t];
            else
                dk |= 1u << WHITE_KEYS[t];
            if (dsp_ctl.solo >> t & 1u)
                lk |= 1u << BLACK_KEYS[t];
            else
                dk |= 1u << BLACK_KEYS[t];
        }
        for (k = 0; k < NPF; k++)
            if (dsp_ctl.perf >> k & 1u)
                lk |= 1u << WHITE_KEYS[8u + k];
            else
                mk |= 1u << WHITE_KEYS[8u + k];
        mk |= (1u << BLACK_KEYS[8]) | (1u << BLACK_KEYS[9]) | (1u << BLACK_KEYS[10]);
    } else {                                   /* KEYS: the root's keys dimly, the held lit */
        for (k = 0; k < NKEYS; k++)
            if (((int32_t)k - 7 + 120) % 12 == 0)
                dk |= 1u << k;
    }
    lk |= ui.keys;
    (void)mid;
    (void)dim;
    plat_lights(lit, lk, 0, dk, 1);
    plat_lights_mid(0, mk);
}

static void speak(void)
{
    if (ann_on() && ann_where()) {
        char t[96] = APP_NAME ". ";
        text_cat(t, slot_name(ui.cur));
        text_cat(t, ". PAGE ");
        text_cat(t, PAGE_NAME[ui.page]);
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

void app_ui_init(void)
{
    touch_on(1);
    palette_set(4);                            /* (the neutral greys; the neons are the styles') */
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.redraw_head = ui.redraw_page = 1;
}

void app_frame(void)
{
    static uint32_t last_head_key, last_pct, last_t;
    uint32_t now = plat_ms(), k;
    input();
    lights();
    speak();
    if (dsp_viz.loads != ui.loads_seen) {      /* a song came in */
        ui.loads_seen = dsp_viz.loads;
        if (ui.cue >= 0) {
            ui.cur = (uint8_t)ui.cue;
            set.slot = ui.cur;
        }
        ui.cue = -1;
        ui.transp = 0;
        song_dirty = 0;
        ui.redraw_head = ui.redraw_page = 1;
    }
    /* SET: after its drops, the song mixes (or cuts) into the next on its own */
    if (set.set_on && dsp_ctl.play && !dsp_ctl.load && !dsp_viz.mixing && ui.cue < 0 &&
        dsp_viz.drops >= set.set_drops && dsp_viz.section == SEC_DROP && dsp_viz.sec_bar + 1u >= dsp_viz.sec_len) {
        uint32_t nx = set_next(ui.cur);
        song_go(nx, set.set_mix ? LD_MIX : LD_BAR);
    }
    if (now - ui.cpu_t >= 400u) {              /* the CPU guard: fewer stab voices, then a lighter reverb */
        uint32_t pct = plat_cpu_pct();
        ui.cpu_t = now;
        if (pct > 88u && dsp_ctl.eco < 2u)
            dsp_ctl.eco++;
        else if (pct < 60u && dsp_ctl.eco)
            dsp_ctl.eco--;
        if (pct / 5u != last_pct / 5u) {
            last_pct = pct;
            ui.redraw_page = 1;
        }
    }
    k = (uint32_t)(dsp_viz.tempo * 10.0f) ^ (uint32_t)dsp_viz.section << 12 ^ (uint32_t)dsp_viz.sec_bar << 16 ^
        (uint32_t)dsp_ctl.play << 24 ^ (uint32_t)dsp_ctl.rec << 25 ^ (uint32_t)(now < ui.msg_until) << 26 ^
        (uint32_t)(ui.cue + 1) << 27 ^ (uint32_t)dsp_ctl.load << 20 ^ (uint32_t)set.set_on << 23 ^ dsp_viz.bar * 977u ^
        (ui.cue >= 0 ? (now >> 8 & 1u) << 31 : 0u) ^ (uint32_t)dsp_viz.ext_ok << 30;
    if (k != last_head_key || (ui.msg_until && now >= ui.msg_until)) {
        if (ui.msg_until && now >= ui.msg_until)
            ui.msg_until = 0;
        last_head_key = k;
        ui.redraw_head = 1;
    }
    for (k = 0; k < 4u; k++)
        if (ui.turned_at[k] && now - ui.turned_at[k] >= 600u) {
            ui.turned_at[k] = 0;
            ui.redraw_page = 1;
        }
    if (now - last_t >= 1000u) {
        last_t = now;
        ui.redraw_page = 1;
    }
    if (ui.redraw_head) {
        ui.redraw_head = 0;
        draw_head();
    }
    if (ui.redraw_page) {
        ui.redraw_page = 0;
        draw_page();
    }
    draw_scene(++ui.frame & 1u ? 0u : 1u);
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "slot"))
        *got = ui.cur;
    else if (!strcmp(what, "cue"))
        *got = ui.cue;
    else if (!strcmp(what, "page"))
        *got = ui.page;
    else if (!strcmp(what, "mode"))
        *got = ui.mode;
    else if (!strcmp(what, "play"))
        *got = dsp_ctl.play;
    else if (!strcmp(what, "rec"))
        *got = dsp_ctl.rec;
    else if (!strcmp(what, "track"))
        *got = ui.trk;
    else if (!strcmp(what, "tempo"))
        *got = dn_song.tempo;
    else if (!strcmp(what, "mute"))
        *got = dn_song.mute;
    else if (!strcmp(what, "solo"))
        *got = dsp_ctl.solo;
    else if (!strcmp(what, "perf"))
        *got = dsp_ctl.perf;
    else if (!strcmp(what, "set"))
        *got = set.set_on;
    else if (!strcmp(what, "dirty"))
        *got = song_dirty;
    else if (!strcmp(what, "load"))
        *got = dsp_ctl.load;
    else if (!strncmp(what, "steps", 5)) {      /* stepsN: track N's steps on, a bit each */
        uint32_t t = (uint32_t)atoi(what + 5) % NTRK, i, m = 0;
        for (i = 0; i < NSTEP; i++)
            if (dn_song.st[t][i].fl & ST_ON)
                m |= 1u << i;
        *got = (int)m;
    } else if (!strncmp(what, "flags", 5)) {    /* flagsNNN: track N/100's step N%100 */
        int v = atoi(what + 5);
        *got = dn_song.st[(v / 100) % NTRK][(v % 100) % NSTEP].fl;
    } else if (!strncmp(what, "note", 4)) {
        int v = atoi(what + 4);
        *got = dn_song.st[(v / 100) % NTRK][(v % 100) % NSTEP].note;
    } else
        return 0;
    return 1;
}
#endif
