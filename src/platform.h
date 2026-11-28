/* What the emulator frontend needs from a platform. Three implementations:
 * plat_fb.c (CardputerZero), plat_sdl.c (desktop window), plat_headless.c (tests, benchmark).
 * Keys are Linux input key codes everywhere. */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Key and joystick signals go to the log only on request: CP64_KEYLOG=1 (for finding out what a device sends). */
static inline int plat_keylog(void)
{
    const char *v = getenv("CP64_KEYLOG");
    return v && *v && strcmp(v, "0");
}

#define SCREEN_W 320
#define SCREEN_H 170
#define AUDIO_RATE 44100

typedef void (*key_fn)(int code, int down);

int  plat_init(void);                                /* 0 = ok */
void plat_present(const uint16_t *rgb565);           /* SCREEN_W * SCREEN_H */
void plat_poll(key_fn key);                          /* returns without waiting */
void plat_audio(const int16_t *mono, size_t count);  /* must not block */
unsigned plat_pad(void);                             /* external joystick: PAD_* bits held now */
#define PAD_UP    1u
#define PAD_DOWN  2u
#define PAD_LEFT  4u
#define PAD_RIGHT 8u
#define PAD_FIRE  16u
#define PAD_PRESENT 32u                              /* a joystick is plugged in */
int  plat_wants_quit(void);
void plat_shutdown(void);
extern const int plat_realtime;                      /* 0: run as fast as possible */

#endif
