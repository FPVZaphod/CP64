/* Direct DRM/KMS output to the CardputerZero LCD, with plain kernel ioctls (no libdrm needed).
 *
 * The fbdev emulation collects changes and sends them delayed, which caps the picture rate far below what the SPI
 * link can do. Here one dumb buffer is shown and every picture is pushed with DIRTYFB. That call lasts as long as
 * the transfer, so it runs in its own thread; the newest picture wins if the emulator is faster than the panel.
 *
 * While this program is DRM master, writes to /dev/fb0 do not reach the panel. Closing the device (also by a
 * crash or kill) brings the framebuffer back. */
#define _GNU_SOURCE
#include <drm/drm.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "drm_lcd.h"
#include "platform.h"

#define FRAME_BYTES (SCREEN_W * SCREEN_H * 2)

static int card = -1;
static uint32_t fb_id, handle, pitch;
static uint8_t *map;
static size_t map_size;

static pthread_t sender;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static uint16_t pending[SCREEN_W * SCREEN_H];
static int has_pending, stopping, running;

static int xioctl(unsigned long request, void *arg)
{
    int r;
    do r = ioctl(card, request, arg);
    while (r < 0 && (errno == EINTR || errno == EAGAIN));
    return r;
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static int open_card(void)
{
    const char *wanted = getenv("CP64_DRM");
    for (int i = 0; i < 8; i++) {
        char path[32], name[32] = "";
        snprintf(path, sizeof path, "/dev/dri/card%d", i);
        int fd = open(wanted ? wanted : path, O_RDWR | O_CLOEXEC);  /* CLOEXEC: pacat must not keep it */
        if (fd >= 0) {
            struct drm_version v = { .name = name, .name_len = sizeof name - 1 };
            if (!ioctl(fd, DRM_IOCTL_VERSION, &v) && (wanted || !strncmp(name, "panel-mipi-dbi", 14))) return fd;
            close(fd);
        }
        if (wanted) break;
    }
    return -1;
}

static int set_mode(void)
{
    uint32_t crtcs[8], connectors[8];
    struct drm_mode_card_res res = {
        .crtc_id_ptr = (uintptr_t)crtcs, .count_crtcs = 8,
        .connector_id_ptr = (uintptr_t)connectors, .count_connectors = 8,
    };
    if (xioctl(DRM_IOCTL_MODE_GETRESOURCES, &res) || !res.count_crtcs || !res.count_connectors) return 1;

    struct drm_mode_modeinfo modes[8];
    struct drm_mode_get_connector con = { .connector_id = connectors[0] };
    if (xioctl(DRM_IOCTL_MODE_GETCONNECTOR, &con) || !con.count_modes || con.count_modes > 8) return 1;
    con.modes_ptr = (uintptr_t)modes;
    con.count_props = con.count_encoders = 0;
    if (xioctl(DRM_IOCTL_MODE_GETCONNECTOR, &con)) return 1;
    if (modes[0].hdisplay != SCREEN_W || modes[0].vdisplay != SCREEN_H) return 1;

    struct drm_mode_create_dumb create = { .width = SCREEN_W, .height = SCREEN_H, .bpp = 16 };
    if (xioctl(DRM_IOCTL_MODE_CREATE_DUMB, &create)) return 1;
    handle = create.handle;
    pitch = create.pitch;
    map_size = create.size;

    struct drm_mode_fb_cmd add = { .width = SCREEN_W, .height = SCREEN_H, .pitch = pitch,
                                   .bpp = 16, .depth = 16, .handle = handle };
    if (xioctl(DRM_IOCTL_MODE_ADDFB, &add)) return 1;
    fb_id = add.fb_id;

    struct drm_mode_map_dumb where = { .handle = handle };
    if (xioctl(DRM_IOCTL_MODE_MAP_DUMB, &where)) return 1;
    map = mmap(NULL, map_size, PROT_READ | PROT_WRITE, MAP_SHARED, card, (off_t)where.offset);
    if (map == MAP_FAILED) { map = NULL; return 1; }
    memset(map, 0, map_size);

    struct drm_mode_crtc crtc = { .crtc_id = crtcs[0], .fb_id = fb_id, .set_connectors_ptr = (uintptr_t)connectors,
                                  .count_connectors = 1, .mode = modes[0], .mode_valid = 1 };
    return xioctl(DRM_IOCTL_MODE_SETCRTC, &crtc) ? 1 : 0;   /* fails if somebody else is DRM master */
}

/* Copies the changed lines into the buffer and pushes that band to the panel. Returns 1 if something was sent. */
static int send_picture(const uint16_t *p)
{
    static uint16_t shown[SCREEN_W * SCREEN_H];
    int first = -1, last = -1;
    for (int y = 0; y < SCREEN_H; y++) {
        const uint16_t *line = p + y * SCREEN_W;
        if (memcmp(line, shown + y * SCREEN_W, SCREEN_W * 2)) {
            memcpy(map + y * pitch, line, SCREEN_W * 2);
            memcpy(shown + y * SCREEN_W, line, SCREEN_W * 2);
            if (first < 0) first = y;
            last = y;
        }
    }
    if (first < 0) return 0;
    struct drm_clip_rect band = { .x1 = 0, .y1 = (uint16_t)first, .x2 = SCREEN_W, .y2 = (uint16_t)(last + 1) };
    struct drm_mode_fb_dirty_cmd dirty = { .fb_id = fb_id, .num_clips = 1, .clips_ptr = (uintptr_t)&band };
    if (xioctl(DRM_IOCTL_MODE_DIRTYFB, &dirty)) {
        static int warned;
        if (!warned++) perror("DRM dirtyfb");
        return 0;
    }
    return 1;
}

static void *send_loop(void *unused)
{
    static uint16_t work[SCREEN_W * SCREEN_H];
    double since = now(), busy = 0;
    long sent = 0;
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&lock);
        while (!has_pending && !stopping) pthread_cond_wait(&wake, &lock);
        if (stopping) { pthread_mutex_unlock(&lock); return NULL; }
        memcpy(work, pending, FRAME_BYTES);
        has_pending = 0;
        pthread_mutex_unlock(&lock);

        double start = now();
        if (send_picture(work)) { busy += now() - start; sent++; }
        if (now() - since >= 5.0) {
            if (sent) fprintf(stderr, "panel %.1f fps, %.1f ms per transfer\n", sent / (now() - since), 1000 * busy / sent);
            since = now(); busy = 0; sent = 0;
        }
    }
}

static void release(void)
{
    if (map) munmap(map, map_size);
    if (card >= 0) close(card);          /* frees the buffers and gives the panel back to the framebuffer */
    map = NULL;
    card = -1;
}

int drm_lcd_open(void)
{
    card = open_card();
    if (card < 0) return 1;
    if (set_mode() || pthread_create(&sender, NULL, send_loop, NULL)) { release(); return 1; }
    running = 1;
    return 0;
}

void drm_lcd_present(const uint16_t *p)
{
    pthread_mutex_lock(&lock);
    memcpy(pending, p, FRAME_BYTES);
    has_pending = 1;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

void drm_lcd_close(void)
{
    if (!running) return;
    pthread_mutex_lock(&lock);
    stopping = 1;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    pthread_join(sender, NULL);
    running = 0;
    release();
}
