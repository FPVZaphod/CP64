/* No window, no sound, no waiting: for tests and as a benchmark.
 *   CP64_SHOT=file.ppm   write the last picture on exit
 *   CP64_SCRIPT="300:57:1,310:57:0"   at poll number : key code : 1 press / 0 release
 *                                     codes 1000+PAD_* hold or release the external joystick */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

const int plat_realtime = 0;
static uint16_t last[SCREEN_W * SCREEN_H];
static long polls, samples, loud;
static const char *script;
static unsigned pad;

int plat_init(void) { script = getenv("CP64_SCRIPT"); return 0; }
void plat_present(const uint16_t *p) { memcpy(last, p, sizeof last); }

void plat_poll(key_fn key)
{
    long at; int code, down, used;
    polls++;
    while (script && sscanf(script, "%ld:%d:%d%n", &at, &code, &down, &used) == 3 && at <= polls) {
        if (code >= 1000) pad = down ? pad | (unsigned)(code - 1000) : pad & ~(unsigned)(code - 1000);
        else key(code, down);
        script += used;
        if (*script == ',') script++;
    }
}

void plat_audio(const int16_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++) loud += s[i] > 500 || s[i] < -500;
    samples += (long)n;
}

unsigned plat_pad(void) { return pad; }

int plat_wants_quit(void) { return 0; }

void plat_shutdown(void)
{
    const char *path = getenv("CP64_SHOT");
    fprintf(stderr, "audio: %ld samples, %ld above noise\n", samples, loud);
    if (!path) return;
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        unsigned v = last[i], r = v >> 11, g = (v >> 5) & 63, b = v & 31;
        unsigned char rgb[3] = { (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}
