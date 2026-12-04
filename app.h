/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Axo */
/* HADES — a dark techno performance groovebox for the M-VAVE FM-1 (an fm1-base app)
 * The app's half of the contract with the platform (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "HADES"
#define APP_SPLASH_RGB RGB(255, 24, 36)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz (a multiple of the DSP's 32) */
#define APP_TOUCH                        /* velocity from the keys (lib/touch.h) */
#define APP_CANVAS_PX (240u * 80u)       /* the drawing strip: the delay, the roll and the reverb want the pool more */

/* the store: the settings, the sixteen user songs (eight an object), the platform's panel calibration */
enum { OBJ_SETTINGS, OBJ_USER0, OBJ_USER1, OBJ_PANEL, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xD4000u, 0xCC000u, 0xDC000u}

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

/* the host simulator's checks (host/plat_host.c "expect"): slot, cue, page, mode, play, rec, track, tempo, mute, solo,
 * steps, set, perf, dirty */
#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
