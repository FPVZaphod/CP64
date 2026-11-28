/* CardputerZero, the same way TBOT Zero and APTool do it:
 *   LCD      directly through DRM/KMS (drm_lcd.c); else, or with CP64_FBDEV=1, mmap of the framebuffer
 *   keyboard evdev device "tca8418", not grabbed
 *   sound    a pipe into pacat (PipeWire; ALSA "default" would be HDMI) */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "drm_lcd.h"
#include "pad.h"
#include "platform.h"

const int plat_realtime = 1;
static int fb = -1, keyboard = -1, audio = -1, use_drm;
static pid_t player = -1;
static uint8_t *screen;
static size_t stride = SCREEN_W * 2;

static int read_line(const char *path, char *buf, size_t size)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char *ok = fgets(buf, (int)size, f);
    fclose(f);
    if (ok) buf[strcspn(buf, "\n")] = 0;
    return ok != NULL;
}

static int find_node(const char *fmt, const char *match1, const char *match2, int count)
{
    char path[128], name[128];
    for (int i = 0; i < count; i++) {
        snprintf(path, sizeof path, fmt, i);
        if (read_line(path, name, sizeof name) && (strcasestr(name, match1) || strcasestr(name, match2))) return i;
    }
    return -1;
}

static int open_display(void)
{
    char path[128], value[32];
    const char *dev = getenv("CP64_FB");
    int n = 0;
    if (dev) sscanf(dev, "/dev/fb%d", &n);
    else n = find_node("/sys/class/graphics/fb%d/name", "panel-mipi-dbi", "st7789v_m5st", 8);
    if (n < 0) { fprintf(stderr, "LCD framebuffer not found\n"); return 1; }
    snprintf(path, sizeof path, "/sys/class/graphics/fb%d/bits_per_pixel", n);
    if (read_line(path, value, sizeof value) && atoi(value) != 16) { fprintf(stderr, "fb%d is not 16 bpp\n", n); return 1; }
    snprintf(path, sizeof path, "/sys/class/graphics/fb%d/stride", n);
    if (read_line(path, value, sizeof value)) stride = (size_t)atoi(value);
    snprintf(path, sizeof path, "/dev/fb%d", n);
    fb = open(path, O_RDWR);
    if (fb < 0) { perror(path); return 1; }
    screen = mmap(NULL, stride * SCREEN_H, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (screen == MAP_FAILED) { perror("mmap"); return 1; }
    snprintf(path, sizeof path, "/sys/class/graphics/fb%d/blank", n);
    FILE *f = fopen(path, "w");
    if (f) { fputs("0", f); fclose(f); }
    return 0;
}

static void open_keyboard(void)
{
    char path[128];
    const char *dev = getenv("CP64_KEYBOARD");
    if (!dev) {
        int n = find_node("/sys/class/input/event%d/device/name", "tca8418", "tca8418", 32);
        if (n >= 0) { snprintf(path, sizeof path, "/dev/input/event%d", n); dev = path; }
    }
    keyboard = dev ? open(dev, O_RDONLY | O_NONBLOCK) : -1;
    if (keyboard < 0) fprintf(stderr, "keyboard (tca8418) not available\n");
}

static void open_audio(void)
{
    int p[2];
    char rate[32];
    if (pipe(p)) return;
    snprintf(rate, sizeof rate, "--rate=%d", AUDIO_RATE);
    player = fork();
    if (player == 0) {
        dup2(p[0], 0);
        close(p[0]); close(p[1]);
        execlp("pacat", "pacat", "--raw", "--format=s16le", "--channels=1", rate, "--latency-msec=60", (char *)NULL);
        perror("pacat");
        _exit(127);
    }
    close(p[0]);
    audio = p[1];
    fcntl(audio, F_SETFL, O_NONBLOCK);
    fcntl(audio, F_SETPIPE_SZ, 8192);                /* about 90 ms: keeps the delay short */
}

int plat_init(void)
{
    use_drm = !getenv("CP64_FBDEV") && !drm_lcd_open();
    if (!use_drm && open_display()) return 1;
    fprintf(stderr, "display: %s\n", use_drm ? "DRM" : "framebuffer");
    open_keyboard();
    open_audio();
    return 0;
}

void plat_present(const uint16_t *p)
{
    static uint16_t shown[SCREEN_W * SCREEN_H];
    if (use_drm) { drm_lcd_present(p); return; }
    for (int y = 0; y < SCREEN_H; y++) {             /* only changed lines: less to send over SPI */
        const uint16_t *line = p + y * SCREEN_W;
        if (memcmp(line, shown + y * SCREEN_W, SCREEN_W * 2)) {
            memcpy(screen + y * stride, line, SCREEN_W * 2);
            memcpy(shown + y * SCREEN_W, line, SCREEN_W * 2);
        }
    }
}

void plat_poll(key_fn key)
{
    struct input_event e;
    while (keyboard >= 0 && read(keyboard, &e, sizeof e) == (ssize_t)sizeof e)
        if (e.type == EV_KEY) key(e.code, e.value);
}

void plat_audio(const int16_t *s, size_t n)
{
    if (audio >= 0 && write(audio, s, n * 2) < 0 && errno != EAGAIN) { close(audio); audio = -1; }
}

unsigned plat_pad(void) { return pad_poll(); }

int plat_wants_quit(void) { return 0; }

void plat_shutdown(void)
{
    if (audio >= 0) close(audio);
    if (player > 0) waitpid(player, NULL, 0);
    if (use_drm) drm_lcd_close();
    if (screen && screen != MAP_FAILED) { memset(screen, 0, stride * SCREEN_H); munmap(screen, stride * SCREEN_H); }
    if (fb >= 0) close(fb);
    if (keyboard >= 0) close(keyboard);
}
