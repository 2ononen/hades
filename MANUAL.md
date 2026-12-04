# HADES — manual

HADES is a dark techno groovebox: eight tracks, a kick with its own rumble, a step sequencer, generators, an arranger
and a set mode, so the FM-1 can play a whole night on its own, and you can play it.

## The panel

| Control | What it does |
|---|---|
| PLAY | start / stop (from the top of the arrangement) |
| PRESET | cue the next song: the 40 presets, INIT, then the 16 user slots. Stopped, the song comes in at once |
| SEL | mix into the cued song (this one breaks down for 8 bars, the next builds in for 8 and peaks; the tempo glides). Nothing cued: a fill |
| SAVE | cut to the cued song on the next bar. Held 1.5 s: save this song (to the cued user slot, else the user slot it came from, else the first empty one) |
| ALGO | the selected track |
| SELECT | the tempo |
| K1..K4 | the page's four knobs |
| HOME | PERFORM: the keys perform (below) |
| SEQ | STEP: the keys are the selected track's steps |
| ARP | KEYS: the keys play the selected track |
| EDIT | SOUND 1 / SOUND 2 of the selected track (press again) |
| ENV | MIX of the selected track: level, pan, delay, reverb |
| LFO | LFO 1 / LFO 2 |
| FX | DELAY / REVERB / PUMP / OUT (press again) |
| GLO | SONG / ARRANGE / SET (press again) |
| REC | live record: KEYS' notes go into the selected track's steps, on the nearest step |
| OCT- / OCT+ | KEYS: the octave. STEP: the selected track's pattern nudged a step earlier / later |

## The keys

**PERFORM** (HOME). White keys 1..8 mute the eight tracks (KICK BASS HATS CLAP PERC ACID STAB FX; lit = playing).
White keys 9..16 are held effects: ROLL 1/4, ROLL 1/8, ROLL 1/16, ROLL 1/32, TAPE STOP, SWEEP (a high-pass rising over
two bars), RISER (noise rising and a snare roll over two bars; let go: the impact), THROW (everything into the delay).
Black keys 1..8 solo a track (press again: unsolo). Black 9: a FILL. Black 10: jump to a BUILD (four bars, then the
peak). Black 11: jump to a BREAK.

**STEP** (SEQ). The 16 white keys are the selected track's steps: lit the playhead and the accented steps, half-lit
the steps on. Tap a step: on / off. Hold a step and turn the knobs: K1 its NOTE, K2 ACC/SLD (accent; slide: on ACID,
BASS and STAB the pitch bends into the next note; and THROW: on BASS PERC ACID STAB that note goes into the delay and
the reverb, on HATS the open hat, on CLAP the snare, on FX its TYPE 2), K3 its CHANCE (100, 75, 50, 25 %), K4 its
RATCHET (1..4 hits in the step). Black keys 1..8 select the track; black 9 MUTATE (a few steps changed in the track's
style), black 10 NEW (a new pattern in the style), black 11 CLEAR. The knobs, no step held: the track's LENGTH (1..16:
polymeters), TRANSPOSE (every note a semitone), SWING, EVOLVE.

**KEYS** (ARP). All 27 keys play the selected track; C4 is the song's key. With REC on, what you play is written into
its steps.

## The tracks and their sounds

| Track | SOUND 1 | SOUND 2 |
|---|---|---|
| KICK | TUNE, PUNCH (the pitch drop: its depth and time), DECAY, CLICK (its level and the brightness over the kick) | DRIVE, RUMBLE (how much rumble), R.TAIL (how long the rumble rings), R.TONE (the rumble's low-pass, 45 .. 320 Hz) |
| BASS | CUTOFF, RESO, ENV, DECAY | DRIVE, WAVE (saw .. square), SUB, GATE |
| HATS | TONE, CLOSED (decay), OPEN (decay), METAL | BRIGHT, HUMAN, SPREAD, GRIT |
| CLAP | TONE, DECAY, SNAP (clap .. snare), SPREAD | BODY, BURSTS, DRIVE, HP |
| PERC | PITCH, FM, DECAY, SWEEP | RATIO, NOISE, FM DEC, SPREAD |
| ACID | CUTOFF, RESO, ENVMOD, DECAY | ACCENT, DRIVE, WAVE, SLIDE |
| STAB | CUTOFF, DETUNE, DECAY, CHORD (ONE, FIFTH, MINOR, MIN7, MIN9, SUS: the shape held as the notes move, as dub chords do) | BAND (a resonant band over the low-pass, opening with the envelope), ATTACK, RESO, ENV |
| FX | TYPE, LENGTH, PITCH, SWEEP | RESO, NOISE, FM, TYPE 2 |

**The rumble.** The kick goes into a small dark room of its own (four combs and two diffusers, at an eighth of the
sample rate: only the lows are wanted); that room is driven (by the kick's DRIVE and the RUMBLE amount), low-passed
at R.TONE, rings for R.TAIL, and is ducked by the kick itself, so the kick stays clean and the rumble swells up
between the hits. RUMBLE at 0 turns it off. It is part of the KICK track: muting the kick mutes it.

FX types: ZAP, LASER, RISE, DOWN, SQUELCH, DRIP, IMPACT, GLITCH.

## The effects

- **DELAY**: TIME (1/16, 1/8T, 1/8, 3/16, 1/4T, 1/4, 3/8, on the tempo), FEEDBK, TONE (darker as it repeats), LEVEL.
  Each track sends to it by its MIX page's DELAY; THROW steps and the THROW key send all the way. The STAB sends a lot
  by default: the dub chord's echoes.
- **REVERB**: SIZE, DAMP, LEVEL, WIDTH.
- **PUMP**: the kick's sidechain on the bass, perc, acid, stab, FX and both returns: PUMP (how deep), RELEASE; DRIVE
  (compresses and saturates the whole) and CRUSH.
- **OUT**: the DJ FILTER (left of the middle a low-pass, right a high-pass), RESO, WIDTH, LEVEL.

## The LFOs

Each: TARGET (ACID CUT, ACID RES, ACID ENV, BASS CUT, STAB CUT, STAB DET, PERC PIT, PERC FM, HAT DEC, FX PITCH, DLY FB,
DLY SEND, DJ FILT, PAN, REVERB), RATE (1/16 .. 16 BARS, on the song's bars), DEPTH (both ways), SHAPE (SINE, TRI,
SAW, RAMP, SQUARE, S&H).

## Songs, the arrangement, the set

**SONG**: TEMPO, SYNC (OWN: its own clock; MIDI: an external MIDI clock leads, with its Start, Stop, Continue), KEY,
SCALE (PHRYGIAN, AEOLIAN, DORIAN, HARM MIN, LOCRIAN, PHRYG DOM). SWING is on the STEP page.
**ARRANGE**: AUTO (the arranger on / off), SECTIONS (SHORT, NORMAL, LONG), EVOLVE (how much the peaks change), STYLE
(the style the generators write in: RUMBLE, HYPNOTIC, INDUSTRIAL, ACID).

With AUTO on a song goes INTRO (16 bars: kick, hats, FX; then perc and clap), BUILD (8: the bass and the rest come
in; the last bars a riser and a rising filter, and in industrial and acid a snare roll; the last beat a gap), PEAK
(32: everything; a fill every 8 bars; every 8 bars a track may mutate, and a new peak may bring a new acid or stab
line), BREAK (16: kick and bass out, the stab, acid and FX in the delay and reverb), then BUILD, PEAK, BREAK again. A
track you mute or unmute by hand is yours from then on: AUTO leaves it be until the next song.

**SET**: SET (on: songs follow each other by themselves), PEAKS (after how many peaks a song moves on), CHANGE (MIX:
the DJ's mix; CUT: on the bar), ORDER: JOURNEY (a night: hypnotic, then rumble, acid, and industrial), STYLE (the
same style's next), USER (your songs), SHUFFLE. Cue a song yourself any time and it plays next.

## The presets

RUMBLE (128..134 BPM; the kick and its rumble are the bass): STYX, BUNKER, CATACOMB, TREMOR, SUBTERRA, MAGMA, BASALT,
OBSIDIAN, UNDERTOW, PLUTO.
HYPNOTIC (125..131; rolling bass, a shuffle, dub chords in the delay, loops of their own lengths): LETHE, ASPHODEL,
NOCTURN, MONOLITH, PENDULUM, HALO, TIDAL, SPIRAL, MIRRORS, ECLIPTIC.
INDUSTRIAL (138..150; driven kicks and rumble, metal, snares, atonal stabs, glitches): CERBERUS, FOUNDRY, ANVIL,
FURNACE, REACTOR, RIVET, CHAINS, PISTON, SCRAPYARD, TURBINE.
ACID (135..144; the 303 up front, minor 9 stabs): ACHERON, CHARON, PHLEGETHON, ACID RAIN, CORRODE, VITRIOL, SULPHUR,
MERCURY, ACID BATH, ORPHEUS.
INIT: every track empty, the arranger off: write your own. Save it (SAVE held) and it is a user song, in the set too.

## MIDI

HADES sends MIDI clock, Start and Stop on USB while it leads. With the SONG page's SYNC on MIDI it follows a MIDI
clock instead (USB or the TRS jack): its tempo, Start, Stop, Continue; the header's EXT is lit while one comes. Notes
in play the selected track.

## The screen

The colours are the style's: RUMBLE blood red and steel, HYPNOTIC ice blue and violet, INDUSTRIAL molten amber and
white heat, ACID acid green and yellow. PERFORM is the pit: a warehouse corridor running at you with the tempo; every
kick sends a frame of light out of the dark and pulses the heart at its far end; the tracks' lasers sweep down from
the ceiling as they hit; the rumble shakes the room and writes itself along the floor like a seismograph; a roll
strobes, a riser pulls the light into the middle, a tape stop stalls it all. STEP shows all eight tracks' patterns
with their playheads; SOUND the selected track's notes as a piano roll; MIX the meters; LFO its wave; DELAY the
echoes; REVERB its rings; PUMP the sidechain's gain; OUT the DJ filter; SONG, ARRANGE and SET the arrangement and the
songs coming.
