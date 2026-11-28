/* USB joysticks and gamepads, without a list of models. The kernel already gives them all one shape, and a C64
 * needs little: direction = left stick, hat or d-pad; fire = any button. Sticks may be plugged in at any time. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "pad.h"
#include "platform.h"

#define MAX_PADS 4
#define LONG_BITS (8 * sizeof(unsigned long))
#define LONGS(n) ((n) / LONG_BITS + 1)

typedef struct {
    int fd, node;
    struct input_absinfo range[2];     /* stick x and y */
    unsigned stick, hat, dpad;         /* PAD_* direction bits of each source */
    uint64_t low, high;                /* held buttons: codes from BTN_MISC and from BTN_TRIGGER_HAPPY */
} Pad;

static Pad pads[MAX_PADS];
static int count;

static int test(const unsigned long *bits, int n) { return (bits[n / LONG_BITS] >> (n % LONG_BITS)) & 1; }

/* Something with joystick or gamepad buttons and something to steer with. */
static int is_pad(int fd)
{
    unsigned long key[LONGS(KEY_MAX)] = {0}, abs[LONGS(ABS_MAX)] = {0};
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
    int button = 0;
    for (int c = BTN_JOYSTICK; c < BTN_DIGI; c++) button |= test(key, c);
    return button && ((test(abs, ABS_X) && test(abs, ABS_Y)) || (test(abs, ABS_HAT0X) && test(abs, ABS_HAT0Y))
                      || test(key, BTN_DPAD_UP));
}

static void scan(void)
{
    for (int n = 0; n < 32 && count < MAX_PADS; n++) {
        int known = 0;
        for (int i = 0; i < count; i++) known |= pads[i].node == n;
        if (known) continue;
        char path[32], name[128] = "?";
        snprintf(path, sizeof path, "/dev/input/event%d", n);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (!is_pad(fd)) { close(fd); continue; }
        Pad *p = &pads[count++];
        *p = (Pad){ .fd = fd, .node = n };
        ioctl(fd, EVIOCGABS(ABS_X), &p->range[0]);
        ioctl(fd, EVIOCGABS(ABS_Y), &p->range[1]);
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        fprintf(stderr, "joystick: %s (%s)\n", name, path);
    }
}

/* One axis of a direction pair: replaces both bits. Past half way from the middle counts. */
static void steer(unsigned *dirs, int value, int min, int max, unsigned less, unsigned more)
{
    int quarter = (max - min) / 4;
    *dirs &= ~(less | more);
    if (max <= min) return;
    if (value < min + quarter) *dirs |= less;
    else if (value > max - quarter) *dirs |= more;
}

static void apply(Pad *p, const struct input_event *e)
{
    if (e->type == EV_ABS) {
        switch (e->code) {
        case ABS_X:     steer(&p->stick, e->value, p->range[0].minimum, p->range[0].maximum, PAD_LEFT, PAD_RIGHT); break;
        case ABS_Y:     steer(&p->stick, e->value, p->range[1].minimum, p->range[1].maximum, PAD_UP, PAD_DOWN); break;
        case ABS_HAT0X: p->hat &= ~(PAD_LEFT | PAD_RIGHT);
                        p->hat |= e->value < 0 ? PAD_LEFT : e->value > 0 ? PAD_RIGHT : 0; break;
        case ABS_HAT0Y: p->hat &= ~(PAD_UP | PAD_DOWN);
                        p->hat |= e->value < 0 ? PAD_UP : e->value > 0 ? PAD_DOWN : 0; break;
        }
        return;
    }
    if (e->type != EV_KEY || e->value == 2) return;
    unsigned dir = e->code == BTN_DPAD_UP ? PAD_UP : e->code == BTN_DPAD_DOWN ? PAD_DOWN
                 : e->code == BTN_DPAD_LEFT ? PAD_LEFT : e->code == BTN_DPAD_RIGHT ? PAD_RIGHT : 0;
    uint64_t *held = NULL, bit = 0;
    if (e->code >= BTN_MISC && e->code < BTN_MISC + 64) { held = &p->low; bit = 1ull << (e->code - BTN_MISC); }
    if (e->code >= BTN_TRIGGER_HAPPY && e->code < BTN_TRIGGER_HAPPY + 64) {
        held = &p->high; bit = 1ull << (e->code - BTN_TRIGGER_HAPPY);
    }
    if (dir) p->dpad = e->value ? p->dpad | dir : p->dpad & ~dir;
    else if (held) *held = e->value ? *held | bit : *held & ~bit;
    else return;
    if (plat_keylog()) fprintf(stderr, "joystick button 0x%x %s\n", e->code, e->value ? "down" : "up");
}

unsigned pad_poll(void)
{
    static time_t scanned;
    static unsigned before;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (!scanned || t.tv_sec - scanned >= 2) {        /* plugged in later? */
        scanned = t.tv_sec ? t.tv_sec : 1;
        scan();
    }

    unsigned state = 0;
    for (int i = 0; i < count; i++) {
        Pad *p = &pads[i];
        struct input_event e;
        ssize_t got;
        while ((got = read(p->fd, &e, sizeof e)) == (ssize_t)sizeof e) apply(p, &e);
        if (got < 0 && errno != EAGAIN && errno != EINTR) {   /* unplugged */
            fprintf(stderr, "joystick removed (event%d)\n", p->node);
            close(p->fd);
            pads[i--] = pads[--count];
            continue;
        }
        state |= p->stick | p->hat | p->dpad | (p->low || p->high ? PAD_FIRE : 0);
    }
    if (state != before && plat_keylog()) {
        fprintf(stderr, "joystick state:%s%s%s%s%s\n", state & PAD_UP ? " up" : "", state & PAD_DOWN ? " down" : "",
                state & PAD_LEFT ? " left" : "", state & PAD_RIGHT ? " right" : "", state & PAD_FIRE ? " fire" : "");
    }
    before = state;
    return count ? state | PAD_PRESENT : state;
}
