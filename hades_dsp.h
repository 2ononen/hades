/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Axo */
/* HADES — a dark techno performance groovebox for the M-VAVE FM-1
 * The sound engine and the sequencer (hades_dsp.c), the generators and the presets (hades_gen.c). */
#pragma once
#include <stdint.h>

/* ========================================================================== tracks === */
enum { T_KICK, T_BASS, T_HATS, T_CLAP, T_PERC, T_ACID, T_STAB, T_FX, NTRK };   /* the KICK carries its RUMBLE */
#define NSTEP 16
#define NSND 8                         /* sound parameters a track (two pages of four) */
extern const char *const TRACK_NAME[NTRK];
extern const char *const SND_NAME[NTRK][NSND];

/* a step: its note (semitones from the track's base, the song's key), and its flags */
typedef struct {
    int8_t note;
    uint8_t fl;
} step_t;
#define ST_ON 0x01u
#define ST_ACC 0x02u                   /* accent */
#define ST_SLIDE 0x04u                 /* slide into the next (ACID, BASS, STAB: tied, the pitch glides) */
#define ST_PROB_SH 3                   /* 2 bits: 100 % 75 % 50 % 25 % */
#define ST_PROB_M (3u << ST_PROB_SH)
#define ST_RAT_SH 5                    /* 2 bits: 1 .. 4 hits in the step */
#define ST_RAT_M (3u << ST_RAT_SH)
#define ST_ALT 0x80u                   /* the other sound: HATS open, CLAP snare, FX its second type; on BASS PERC
                                        * ACID STAB a THROW: that note into the delay and the reverb */

/* the mix, a track */
enum { MX_LEVEL, MX_PAN, MX_DELAY, MX_REVERB, NMIX };
/* the effects */
enum {
    FX_DTIME, FX_DFB, FX_DTONE, FX_DLEVEL,     /* DELAY: time (synced), feedback, tone, return */
    FX_RSIZE, FX_RDAMP, FX_RLEVEL, FX_RWIDTH,  /* REVERB */
    FX_SC, FX_SCREL, FX_DRIVE, FX_CRUSH,       /* PUMP: the kick's sidechain, its release; DRIVE, CRUSH */
    FX_FILTER, FX_FRES, FX_WIDTH, FX_LEVEL,    /* MASTER: the DJ filter (64 open), its resonance, width, level */
    NFX
};
/* the two LFOs: target, rate, depth, shape */
enum { LF_TGT, LF_RATE, LF_DEPTH, LF_SHAPE, NLF };
enum { LT_OFF, LT_ACIDCUT, LT_ACIDRES, LT_ACIDENV, LT_BASSCUT, LT_STABCUT, LT_STABDET, LT_PERCPIT, LT_PERCFM,
       LT_HATDEC, LT_FXPIT, LT_DLYFB, LT_DLYSEND, LT_DJ, LT_PAN, LT_REVERB, NLT };
extern const char *const LT_NAME[NLT];
#define NLRATE 9
extern const char *const LR_NAME[NLRATE];          /* 1/16 .. 16 BARS */
#define NLSHAPE 6
extern const char *const LS_NAME[NLSHAPE];         /* SINE TRI SAW RAMP SQUARE S&H */
#define NDTIME 7
extern const char *const DT_NAME[NDTIME];          /* 1/16 1/8T 1/8 3/16 1/4T 1/4 3/8 */

enum { ST_RUMBLE, ST_HYPNO, ST_INDUS, ST_ACID, NSTYLE };   /* rumble, hypnotic, industrial, acid techno */
extern const char *const STYLE_NAME[NSTYLE];
enum { SC_PHRYG, SC_AEOL, SC_DORIAN, SC_HARM, SC_LOCRIAN, SC_PHRYGDOM, NSCALE };
extern const char *const SCALE_NAME[NSCALE];
extern const int8_t SCALE[NSCALE][7];

/* the song: everything a preset or a user slot holds (412 bytes) */
#define SONG_MAGIC 0xADu
typedef struct {
    uint8_t magic, style, root, scale;          /* root: 0 C .. 11 B */
    uint8_t tempo, swing, autoarr, seclen;      /* tempo: BPM; swing 0..127 (0 .. 50 %); AUTO arrangement; its sections */
    uint8_t evolve, mute, dlyfb_pad, flags;     /* evolve: how much the drops mutate; mute: a bit a track */
    uint8_t snd[NTRK][NSND];
    uint8_t mix[NTRK][NMIX];
    uint8_t fx[NFX];
    uint8_t lfo[2][NLF];
    uint8_t len[NTRK];                          /* each track's length, 1..16 (polymeters) */
    step_t st[NTRK][NSTEP];
    char name[12];
} song_t;

/* the song that plays: the app edits it as it likes (bytes: no tearing worth hearing) */
extern song_t dn_song;

/* ======================================================================== controls === */
enum { PF_ROLL4, PF_ROLL8, PF_ROLL16, PF_ROLL32, PF_STOP, PF_SWEEP, PF_RISER, PF_THROW, NPF };
extern const char *const PF_NAME[NPF];
typedef struct {
    volatile uint8_t play;                      /* the sequencer runs */
    volatile uint8_t perf;                      /* the performance effects held: a bit each, PF_* */
    volatile uint8_t solo;                      /* a bit a track: only those sound (0: none soloed) */
    volatile uint8_t rec;                       /* live record: KEYS' notes go into the selected track's steps */
    volatile uint8_t sel;                       /* the selected track (KEYS play it, REC writes it) */
    volatile uint8_t eco;                       /* the CPU guard: 1 fewer stab voices, 2 and the reverb lighter */
    volatile uint8_t ext;                       /* follow MIDI clock */
    volatile uint8_t load;                      /* a song waits in dn_next: LD_BAR on the next bar, LD_NOW at once,
                                                 * LD_MIX as a DJ would: this one breaks down, the next builds in */
    volatile uint8_t fill;                      /* a fill asked for: the next bar's last beat */
    volatile uint8_t arr_reset;                 /* the arrangement back to its start */
    volatile uint8_t manual;                    /* a bit a track: muted by hand, so AUTO leaves it be */
    volatile uint8_t jump;                      /* the arrangement jumps on the next bar: 1 + SEC_* (0 none) */
} dsp_ctl_t;
enum { LD_NONE, LD_BAR, LD_NOW, LD_MIX };
extern dsp_ctl_t dsp_ctl;
extern song_t dn_next;

/* ============================================================== what the screen sees === */
enum { SEC_INTRO, SEC_BUILD, SEC_DROP, SEC_BREAK, NSEC };
extern const char *const SEC_NAME[NSEC];
typedef struct {
    uint8_t step[NTRK];                         /* where each track is */
    uint32_t trig[NTRK];                        /* hits, counted */
    float lvl[NTRK];                            /* each track's level now (peaks, falling) */
    float kick, pump, rumble;   /* the kick's envelope; the sidechain's gain; the rumble's level */
    uint32_t bar, beat16;                       /* since PLAY */
    float phase;                                /* within the 16th, 0..1 */
    uint8_t section, sec_bar, sec_len;          /* the arrangement */
    uint8_t auto_mute;                          /* the arrangement's mutes now */
    float lfo[2];
    float acid_cut, stab_cut, dj;               /* acid's cutoff (Hz), the stab's, the DJ filter (-1 lp .. 1 hp) */
    int8_t acid_note, bass_note;
    float tempo;                                /* the tempo now (an external clock's, when followed) */
    float peak, gr;
    float riser, stop;                          /* the riser's level 0..1; the tape stop's speed 1..0 */
    uint8_t roll;                               /* the roll's division held (0 none, 4, 8, 16, 32) */
    float dly[2], rev;                          /* peaks */
#define VIZ_SCOPE 120
    float scope[VIZ_SCOPE];                     /* the output, every 4th sample */
    uint32_t scope_w;
    uint32_t loads;                             /* songs come in, counted */
    uint8_t ext_ok;                             /* an external clock is coming */
    uint8_t mixing;                             /* a mix to the next song is under way */
    uint32_t drops;                             /* drops begun since this song came in */
} dsp_viz_t;
extern dsp_viz_t dsp_viz;

/* ============================================================================ calls === */
void dsp_init(uint32_t seed);
void dsp_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void dsp_panic(void);
void dsp_key_on(uint32_t trk, int32_t note, uint32_t vel);   /* a track played from the keys: note from its base */
void dsp_key_off(uint32_t trk, int32_t note);
void dsp_midi_rt(uint32_t status);                          /* MIDI clock in: 0xF8, 0xFA, 0xFB, 0xFC */
int32_t dsp_track_base(uint32_t trk);                        /* a track's base note (MIDI) in the song's key */

/* ====================================================================== generators === */
#define NPRESETS 40
extern const char *const PRESET_NAME[NPRESETS];
void gen_preset(song_t *s, uint32_t p);                      /* a factory preset, whole */
void gen_track(song_t *s, uint32_t trk, uint32_t seed);      /* a new pattern for a track, in the song's style */
void gen_mutate(song_t *s, uint32_t trk, uint32_t seed);     /* a few steps changed */
void gen_clear(song_t *s, uint32_t trk);
void gen_defaults(song_t *s, uint32_t style);                /* a style's sounds, mix, effects */
void gen_init(song_t *s, uint32_t style);                    /* INIT: the style's sounds, every pattern empty */
