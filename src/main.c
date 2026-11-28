/* CP64: a minimal libretro frontend for the VICE C64 core, made for the 320x170 CardputerZero.
 *
 *   cp64 [options] [game.d64|.prg|.crt|.tap|.vsf]
 *
 * With --games DIR and no game: DIR/autostart.* if there is one, else the menu (menu.c). Alt+M goes back to it.
 * Alt+D changes the disk in drive 8, offering the images of DIR (without --games: of the game's folder).
 *
 * See README.md for the keys. */
#include <dlfcn.h>
#include "linux_keys.h"
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "libretro.h"
#include "menu.h"
#include "platform.h"

/* ---- core ------------------------------------------------------------------------------------------------------------ */
#define CORE_FUNCTIONS(X) \
    X(retro_init) X(retro_deinit) X(retro_run) X(retro_reset) X(retro_load_game) X(retro_unload_game) \
    X(retro_set_environment) X(retro_set_video_refresh) X(retro_set_audio_sample) X(retro_set_audio_sample_batch) \
    X(retro_set_input_poll) X(retro_set_input_state) X(retro_get_system_av_info) X(retro_set_controller_port_device)
#define DECLARE(name) static __typeof__(name) *p_##name;
CORE_FUNCTIONS(DECLARE)

/* ---- state ----------------------------------------------------------------------------------------------------------- */
/* Position of the 320x200 C64 screen inside the core's uncropped PAL picture (384x272). */
#define INNER_X 32
#define INNER_Y 35
#define INNER_W 320
#define INNER_H 200

enum { VIEW_SQUASH, VIEW_FIT, VIEW_PAN, VIEW_COUNT };
static const char *view_names[VIEW_COUNT] = { "squash", "fit", "pan" };

static int view = VIEW_SQUASH, pan_y = 15, joy_mode = 1, joy_port = 2, show_every = 1;
static int options_dirty, fast_forward, quit_requested, back_to_menu, terminated;
static const char *games_dir;
static retro_keyboard_event_t core_keyboard;
static uint8_t retrok_down[RETROK_LAST];
static int joy_up, joy_down, joy_left, joy_right, joy_fire;     /* keys acting as joystick */
static unsigned pad;                                             /* external joystick, PAD_* */
static int pad_present;
static char ports_file[1200];                                    /* the joystick port each game needs */
static const char *game_name = "";
static uint16_t out[SCREEN_W * SCREEN_H];
static long frame_no, frames_shown;
static double blit_seconds;
static const char *system_dir = ".";
static struct retro_disk_control_callback disk;      /* the core's drive tray */
static char disk_dir[1024], first_disk[1024], in_drive[1024];
static int change_disk_wanted;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* ---- video ----------------------------------------------------------------------------------------------------------- */
typedef struct { uint16_t a, b, w; } Tap;  /* source indices and weight of b in 0..32 */

static void make_taps(Tap *t, int dst, int src)
{
    for (int i = 0; i < dst; i++) {
        double pos = (i + 0.5) * src / dst - 0.5;
        if (pos < 0) pos = 0;
        int a = (int)pos;
        int b = a + 1 < src ? a + 1 : a;
        /* sharpen: only the middle of a source pixel's edge gets blended */
        double f = (pos - a - 0.5) * 1.6 + 0.5;
        f = f < 0 ? 0 : f > 1 ? 1 : f;
        t[i].a = a; t[i].b = b; t[i].w = (uint16_t)(f * 32 + 0.5);
    }
}

static inline uint16_t mix(uint16_t a, uint16_t b, unsigned w)
{
    uint32_t x = (a | ((uint32_t)a << 16)) & 0x07E0F81F;
    uint32_t y = (b | ((uint32_t)b << 16)) & 0x07E0F81F;
    uint32_t r = ((x * (32 - w) + y * w) >> 5) & 0x07E0F81F;
    return (uint16_t)(r | (r >> 16));
}

static void scale(const uint8_t *src, size_t pitch, int dst_w, int dst_h, int src_h, int src_y)
{
    static Tap tx[SCREEN_W], ty[SCREEN_H];
    static int have_w, have_h, have_src_h;
    if (have_w != dst_w || have_h != dst_h || have_src_h != src_h) {
        make_taps(tx, dst_w, INNER_W);
        make_taps(ty, dst_h, src_h);
        have_w = dst_w; have_h = dst_h; have_src_h = src_h;
    }
    int left = (SCREEN_W - dst_w) / 2;
    for (int y = 0; y < dst_h; y++) {
        const uint16_t *r0 = (const uint16_t *)(src + (src_y + ty[y].a) * pitch) + INNER_X;
        const uint16_t *r1 = (const uint16_t *)(src + (src_y + ty[y].b) * pitch) + INNER_X;
        uint16_t *d = out + y * SCREEN_W + left;
        for (int x = 0; x < dst_w; x++) {
            uint16_t top = mix(r0[tx[x].a], r0[tx[x].b], tx[x].w);
            uint16_t bottom = mix(r1[tx[x].a], r1[tx[x].b], tx[x].w);
            d[x] = mix(top, bottom, ty[y].w);
        }
    }
}

static void video_refresh(const void *data, unsigned width, unsigned height, size_t pitch)
{
    if (!data || (frame_no % show_every) || (fast_forward && (frame_no % 10)))
        return;
    if (width < INNER_X + INNER_W || height < INNER_Y + INNER_H) {
        static int warned;
        if (!warned++) fprintf(stderr, "unexpected picture size %ux%u\n", width, height);
        return;
    }
    double t = now();
    memset(out, 0, sizeof out);
    if (view == VIEW_FIT)         scale(data, pitch, 272, SCREEN_H, INNER_H, INNER_Y);
    else if (view == VIEW_SQUASH) scale(data, pitch, SCREEN_W, SCREEN_H, INNER_H, INNER_Y);
    else                          scale(data, pitch, SCREEN_W, SCREEN_H, SCREEN_H, INNER_Y + pan_y);
    if (joy_mode)                                    /* small green mark: keys act as joystick */
        for (int y = SCREEN_H - 3; y < SCREEN_H; y++)
            for (int x = 0; x < 3; x++) out[y * SCREEN_W + x] = 0x07E0;
    plat_present(out);
    blit_seconds += now() - t;
    frames_shown++;
}

/* ---- audio ----------------------------------------------------------------------------------------------------------- */
static size_t audio_batch(const int16_t *data, size_t frames)
{
    int16_t mono[1024];
    for (size_t done = 0; done < frames && !fast_forward; ) {
        size_t n = frames - done > 1024 ? 1024 : frames - done;
        for (size_t i = 0; i < n; i++)
            mono[i] = (int16_t)((data[2 * (done + i)] + data[2 * (done + i) + 1]) / 2);
        plat_audio(mono, n);
        done += n;
    }
    return frames;
}

static void audio_sample(int16_t l, int16_t r) { int16_t s[2] = { l, r }; audio_batch(s, 1); }

/* ---- joystick port per game ------------------------------------------------------------------------------------------ */
/* ports_file holds one line "<port> <file name>" for every game whose port was ever switched. */
static int saved_port(void)
{
    char entry[1100];
    int port = 0;
    FILE *f = fopen(ports_file, "r");
    while (f && fgets(entry, sizeof entry, f)) {
        entry[strcspn(entry, "\n")] = 0;
        if ((entry[0] == '1' || entry[0] == '2') && entry[1] == ' ' && !strcmp(entry + 2, game_name))
            port = entry[0] - '0';
    }
    if (f) fclose(f);
    return port;
}

static void save_port(void)
{
    char entry[1100], fresh[1210];
    if (!game_name[0]) return;                       /* plain BASIC: nothing to remember it by */
    snprintf(fresh, sizeof fresh, "%s.new", ports_file);
    FILE *out = fopen(fresh, "w"), *in = fopen(ports_file, "r");
    while (out && in && fgets(entry, sizeof entry, in)) {
        entry[strcspn(entry, "\n")] = 0;
        if (strlen(entry) > 2 && strcmp(entry + 2, game_name)) fprintf(out, "%s\n", entry);
    }
    if (in) fclose(in);
    if (!out) return;
    fprintf(out, "%d %s\n", joy_port, game_name);
    if (!fclose(out)) rename(fresh, ports_file);
}

/* ---- input ----------------------------------------------------------------------------------------------------------- */
static const struct { int code, retrok; } keymap[] = {
    {KEY_ESC, RETROK_ESCAPE}, {KEY_1, RETROK_1}, {KEY_2, RETROK_2}, {KEY_3, RETROK_3}, {KEY_4, RETROK_4},
    {KEY_5, RETROK_5}, {KEY_6, RETROK_6}, {KEY_7, RETROK_7}, {KEY_8, RETROK_8}, {KEY_9, RETROK_9}, {KEY_0, RETROK_0},
    {KEY_MINUS, RETROK_MINUS}, {KEY_EQUAL, RETROK_EQUALS}, {KEY_BACKSPACE, RETROK_BACKSPACE},
    {KEY_Q, RETROK_q}, {KEY_W, RETROK_w}, {KEY_E, RETROK_e}, {KEY_R, RETROK_r}, {KEY_T, RETROK_t}, {KEY_Y, RETROK_y},
    {KEY_U, RETROK_u}, {KEY_I, RETROK_i}, {KEY_O, RETROK_o}, {KEY_P, RETROK_p},
    {KEY_LEFTBRACE, RETROK_LEFTBRACKET}, {KEY_RIGHTBRACE, RETROK_RIGHTBRACKET}, {KEY_ENTER, RETROK_RETURN},
    {KEY_KPENTER, RETROK_RETURN}, {KEY_LEFTCTRL, RETROK_LCTRL}, {KEY_RIGHTCTRL, RETROK_LCTRL},
    {KEY_A, RETROK_a}, {KEY_S, RETROK_s}, {KEY_D, RETROK_d}, {KEY_F, RETROK_f}, {KEY_G, RETROK_g}, {KEY_H, RETROK_h},
    {KEY_J, RETROK_j}, {KEY_K, RETROK_k}, {KEY_L, RETROK_l}, {KEY_SEMICOLON, RETROK_SEMICOLON},
    {KEY_APOSTROPHE, RETROK_QUOTE}, {KEY_GRAVE, RETROK_BACKQUOTE}, {KEY_LEFTSHIFT, RETROK_LSHIFT},
    {KEY_BACKSLASH, RETROK_BACKSLASH}, {KEY_Z, RETROK_z}, {KEY_X, RETROK_x}, {KEY_C, RETROK_c}, {KEY_V, RETROK_v},
    {KEY_B, RETROK_b}, {KEY_N, RETROK_n}, {KEY_M, RETROK_m}, {KEY_COMMA, RETROK_COMMA}, {KEY_DOT, RETROK_PERIOD},
    {KEY_SLASH, RETROK_SLASH}, {KEY_RIGHTSHIFT, RETROK_RSHIFT}, {KEY_SPACE, RETROK_SPACE},
    {KEY_CAPSLOCK, RETROK_CAPSLOCK}, {KEY_F1, RETROK_F1}, {KEY_F2, RETROK_F2}, {KEY_F3, RETROK_F3},
    {KEY_F4, RETROK_F4}, {KEY_F5, RETROK_F5}, {KEY_F6, RETROK_F6}, {KEY_F7, RETROK_F7}, {KEY_F8, RETROK_F8},
    {KEY_UP, RETROK_UP}, {KEY_DOWN, RETROK_DOWN}, {KEY_LEFT, RETROK_LEFT}, {KEY_RIGHT, RETROK_RIGHT},
    {KEY_HOME, RETROK_HOME}, {KEY_DELETE, RETROK_DELETE},
};

static int lookup(int code)
{
    for (size_t i = 0; i < sizeof keymap / sizeof *keymap; i++)
        if (keymap[i].code == code) return keymap[i].retrok;
    return 0;
}

static void send_key(int retrok, int down)
{
    if (!retrok || !core_keyboard) return;
    retrok_down[retrok] = (uint8_t)down;
    core_keyboard(down != 0, (unsigned)retrok, 0, 0);
}

static int *joy_target(int code)
{
    switch (code) {
    case KEY_UP:    case KEY_F: return &joy_up;
    case KEY_DOWN:  case KEY_X: return &joy_down;
    case KEY_LEFT:  case KEY_Z: return &joy_left;
    case KEY_RIGHT: case KEY_C: return &joy_right;
    case KEY_SPACE:             return &joy_fire;
    }
    return NULL;
}

static double esc_since;

/* Alt + key: the things a C64 has and this keyboard lacks, plus the emulator's own functions. */
static int alt_layer(int code)
{
    if (code >= KEY_1 && code <= KEY_8) return RETROK_F1 + (code - KEY_1);
    switch (code) {
    case KEY_ESC: return RETROK_PAGEUP;              /* RESTORE */
    case KEY_C:   return RETROK_TAB;                 /* Commodore key */
    case KEY_H:   return RETROK_HOME;
    case KEY_J:
        joy_port = 3 - joy_port;
        options_dirty = 1;
        fprintf(stderr, "joystick port %d\n", joy_port);
        save_port();
        break;
    case KEY_V:   view = (view + 1) % VIEW_COUNT; fprintf(stderr, "view %s\n", view_names[view]); break;
    case KEY_UP:    if (pan_y > 0) pan_y -= 5; break;
    case KEY_DOWN:  if (pan_y < INNER_H - SCREEN_H) pan_y += 5; break;
    case KEY_R:   p_retro_reset(); strcpy(in_drive, first_disk); break;  /* the core starts the game again */
    case KEY_D:   change_disk_wanted = 1; break;
    case KEY_Q:   quit_requested = 1; break;
    case KEY_M:   if (games_dir) back_to_menu = quit_requested = 1; break;
    }
    return 0;
}

static int alt;
static int sent[KEY_MAX + 1];                        /* what each held key was translated to */
static int *held_joy[KEY_MAX + 1];

/* Lets go of everything: a menu is about to take the keyboard, so the core would never see the releases. */
static void release_all(void)
{
    for (int code = 0; code <= KEY_MAX; code++) {
        if (sent[code]) send_key(sent[code], 0);
        sent[code] = 0;
        held_joy[code] = NULL;
    }
    joy_up = joy_down = joy_left = joy_right = joy_fire = 0;
    alt = 0;
    esc_since = 0;
}

static void on_key(int code, int down)
{
    if (code < 0 || code > KEY_MAX || down == 2) return;
    if (plat_keylog()) fprintf(stderr, "key %d %s\n", code, down ? "down" : "up");
    if (code == KEY_LEFTALT || code == KEY_RIGHTALT) { alt = down; return; }
    if (code == KEY_ESC) esc_since = down ? now() : 0;

    if (!down) {                                     /* release exactly what was pressed, whatever changed since */
        if (held_joy[code]) { (*held_joy[code])--; held_joy[code] = NULL; }
        if (sent[code]) { send_key(sent[code], 0); sent[code] = 0; }
        return;
    }
    if (code == KEY_TAB) { joy_mode = !joy_mode; fprintf(stderr, "joystick keys %s\n", joy_mode ? "on" : "off"); return; }
    if (alt) {
        sent[code] = alt_layer(code);
        send_key(sent[code], 1);
    } else if (joy_mode && joy_target(code)) {
        held_joy[code] = joy_target(code);
        (*held_joy[code])++;
    } else {
        sent[code] = lookup(code);
        send_key(sent[code], 1);
    }
}

static void input_poll(void) { }

static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
    (void)index;
    if (device == RETRO_DEVICE_KEYBOARD) return id < RETROK_LAST ? retrok_down[id] : 0;
    if (device != RETRO_DEVICE_JOYPAD || port != 0) return 0;
    switch (id) {
    case RETRO_DEVICE_ID_JOYPAD_UP:    return joy_up > 0 || (pad & PAD_UP);
    case RETRO_DEVICE_ID_JOYPAD_DOWN:  return joy_down > 0 || (pad & PAD_DOWN);
    case RETRO_DEVICE_ID_JOYPAD_LEFT:  return joy_left > 0 || (pad & PAD_LEFT);
    case RETRO_DEVICE_ID_JOYPAD_RIGHT: return joy_right > 0 || (pad & PAD_RIGHT);
    case RETRO_DEVICE_ID_JOYPAD_B:     return joy_fire > 0 || (pad & PAD_FIRE);
    }
    return 0;
}

/* ---- environment ----------------------------------------------------------------------------------------------------- */
static void core_log(enum retro_log_level level, const char *fmt, ...)
{
    if (level < RETRO_LOG_WARN && !getenv("CP64_VERBOSE")) return;
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
}

static const char *option_sid = "ReSID";

/* The core relies on the frontend to hand back the default of every option (colour settings and so on). It
 * announces them as "Description; default|other|..." because we do not claim a newer option interface. */
static struct { char *key, *value; } defaults[512];
static size_t default_count;

static void remember_defaults(const struct retro_variable *v)
{
    for (default_count = 0; v->key && v->value && default_count < 512; v++) {
        const char *first = strstr(v->value, "; ");
        if (!first) continue;
        first += 2;
        defaults[default_count].key = strdup(v->key);
        defaults[default_count].value = strndup(first, strcspn(first, "|"));
        default_count++;
    }
}

static const char *option_value(const char *key)
{
    static const struct { const char *key, *value; } fixed[] = {
        {"vice_c64_model", "C64 PAL auto"}, {"vice_crop", "disabled"}, {"vice_gfx_colors", "16bit"},
        {"vice_sound_sample_rate", "44100"}, {"vice_resid_sampling", "fast"}, {"vice_keyboard_keymap", "symbolic"},
        {"vice_autostart", "enabled"}, {"vice_autoloadwarp", "enabled"}, {"vice_drive_true_emulation", "enabled"},
        {"vice_statusbar_startup", "disabled"}, {"vice_statusbar_messages", "disabled"},
    };
    if (!strcmp(key, "vice_joyport")) return joy_port == 1 ? "1" : "2";
    if (!strcmp(key, "vice_sid_engine")) return option_sid;
    for (size_t i = 0; i < sizeof fixed / sizeof *fixed; i++)
        if (!strcmp(key, fixed[i].key)) return fixed[i].value;
    for (size_t i = 0; i < default_count; i++)
        if (!strcmp(key, defaults[i].key)) return defaults[i].value;
    return NULL;
}

static bool environment(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = system_dir;
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
    case RETRO_ENVIRONMENT_SET_VARIABLES:
        remember_defaults(data);
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = data;
        v->value = option_value(v->key);
        return v->value != NULL;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = options_dirty != 0;
        options_dirty = 0;
        return true;
    case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
        core_keyboard = ((const struct retro_keyboard_callback *)data)->callback;
        return true;
    case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
        disk = *(const struct retro_disk_control_callback *)data;
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = core_log;
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool *)data = true;
        return true;
    case RETRO_ENVIRONMENT_SET_FASTFORWARDING_OVERRIDE:
        if (data) fast_forward = ((const struct retro_fastforwarding_override *)data)->fastforward;
        return true;
    case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
        *(bool *)data = fast_forward != 0;
        return true;
    case RETRO_ENVIRONMENT_SHUTDOWN:
        quit_requested = 1;
        return true;
    }
    return false;
}

/* ---- main ------------------------------------------------------------------------------------------------------------ */
static void on_signal(int sig) { (void)sig; quit_requested = terminated = 1; }
static int stop_menu(void) { return quit_requested; }

static void insert_disk(const char *path)
{
    struct retro_game_info info = { path, NULL, 0, NULL };
    if (!disk.get_num_images()) disk.add_image_index();      /* BASIC without a game has no slot yet */
    unsigned slot = disk.get_image_index();
    if (slot >= disk.get_num_images()) slot = 0;
    disk.set_eject_state(true);                              /* writes the old image back */
    int ok = disk.replace_image_index(slot, &info) && disk.set_image_index(slot) && disk.set_eject_state(false);
    snprintf(in_drive, sizeof in_drive, "%s", ok ? path : "");
    fprintf(stderr, "disk %s: %s\n", ok ? "inserted" : "NOT inserted", path);
}

/* The emulation stands still while the disk menu is up. */
static void change_disk(void)
{
    static char path[1024];
    if (!disk.replace_image_index || !disk_dir[0]) return;
    release_all();
    if (menu_disk(disk_dir, in_drive, path, sizeof path, stop_menu)) insert_disk(path);
}

static void load_core(const char *path)
{
    void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "cannot load core: %s\n", dlerror()); exit(1); }
#define LOAD(name) \
    *(void **)&p_##name = dlsym(h, #name); \
    if (!p_##name) { fprintf(stderr, "core lacks %s\n", #name); exit(1); }
    CORE_FUNCTIONS(LOAD)
}

static void usage(void)
{
    fprintf(stderr, "usage: cp64 [--core FILE] [--system DIR] [--view squash|fit|pan] [--port 1|2] [--every N]\n"
                    "               [--fastsid] [--frames N] [--games DIR [--menu]] [game]\n");
    exit(2);
}

int main(int argc, char **argv)
{
    const char *core = getenv("CP64_CORE"), *game = NULL;
    long max_frames = 0;
    int menu_first = 0;
    static char chosen[1024], last_file[1024];
    if (!core) core = "./vice_x64_libretro.so";

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--core") && v) core = argv[++i];
        else if (!strcmp(a, "--system") && v) system_dir = argv[++i];
        else if (!strcmp(a, "--port") && v) joy_port = atoi(argv[++i]) == 1 ? 1 : 2;
        else if (!strcmp(a, "--every") && v) show_every = atoi(argv[++i]);
        else if (!strcmp(a, "--frames") && v) max_frames = atol(argv[++i]);
        else if (!strcmp(a, "--fastsid")) option_sid = "FastSID";
        else if (!strcmp(a, "--games") && v) games_dir = argv[++i];
        else if (!strcmp(a, "--menu")) menu_first = 1;      /* skip the autostart */
        else if (!strcmp(a, "--view") && v) {
            for (view = 0; view < VIEW_COUNT && strcmp(view_names[view], v); view++) ;
            if (view == VIEW_COUNT) usage();
            i++;
        } else if (a[0] == '-') usage();
        else game = a;
    }
    if (show_every < 1) show_every = 1;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);                      /* the launcher ends the app */
    signal(SIGPIPE, SIG_IGN);

    if (plat_init()) return 1;
    if (games_dir && !game) {
        int autostart = !menu_first && menu_autostart(games_dir, chosen, sizeof chosen);
        if (!menu_first) menu_help(autostart ? 6 : 0, stop_menu);    /* not again when coming back from a game */
        if (quit_requested) {
            plat_shutdown();
            return 0;
        }
        if (autostart) {
            fprintf(stderr, "autostart %s\n", chosen);
        } else {
            snprintf(last_file, sizeof last_file, "%s/last", system_dir);
            if (!menu_run(games_dir, last_file, chosen, sizeof chosen, stop_menu)) {
                plat_shutdown();
                return 0;
            }
        }
        game = chosen[0] ? chosen : NULL;
        menu_loading(game);
    }

    if (game && menu_is_disk(game)) {
        snprintf(first_disk, sizeof first_disk, "%s", game);
        strcpy(in_drive, first_disk);
    }
    if (games_dir) {
        snprintf(disk_dir, sizeof disk_dir, "%s", games_dir);
    } else if (game) {
        const char *slash = strrchr(game, '/');
        snprintf(disk_dir, sizeof disk_dir, "%.*s", slash ? (int)(slash - game) : 1, slash ? game : ".");
    }

    snprintf(ports_file, sizeof ports_file, "%s/ports", system_dir);
    if (game) {
        const char *slash = strrchr(game, '/');
        game_name = slash ? slash + 1 : game;
        int port = saved_port();
        if (port) {
            joy_port = port;
            fprintf(stderr, "joystick port %d (remembered for %s)\n", port, game_name);
        }
    }

    load_core(core);
    p_retro_set_environment(environment);
    p_retro_init();
    p_retro_set_video_refresh(video_refresh);
    p_retro_set_audio_sample(audio_sample);
    p_retro_set_audio_sample_batch(audio_batch);
    p_retro_set_input_poll(input_poll);
    p_retro_set_input_state(input_state);

    struct retro_game_info info = { game, NULL, 0, NULL };
    if (!p_retro_load_game(game ? &info : NULL)) { fprintf(stderr, "cannot load %s\n", game ? game : "C64"); return 1; }
    p_retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);

    struct retro_system_av_info av;
    p_retro_get_system_av_info(&av);
    double period = 1.0 / (av.timing.fps > 1 ? av.timing.fps : 50.125);
    double next = now(), stats = now(), core_seconds = 0, total = 0;
    long stat_frames = 0, stat_shown = 0;

    while (!quit_requested && !plat_wants_quit() && (!max_frames || frame_no < max_frames)) {
        plat_poll(on_key);
        if (esc_since && now() - esc_since >= 2.0) break;      /* hold Esc for 2 s to leave */
        if (change_disk_wanted) {
            change_disk_wanted = 0;
            change_disk();
            next = stats = now();                              /* the pause counts neither way */
            stat_frames = 0; stat_shown = frames_shown; core_seconds = 0; blit_seconds = 0;
            continue;
        }

        double t = now(), blit_before = blit_seconds;
        pad = plat_pad();
        if (((pad & PAD_PRESENT) != 0) != pad_present) {
            /* Plugged in: the keys are a keyboard again (Space is Space). Pulled out: they are the joystick.
             * Only the change counts, so Tab still decides in between. */
            pad_present = !pad_present;
            joy_mode = !pad_present;
            fprintf(stderr, "joystick %s, joystick keys %s\n", pad_present ? "plugged in" : "gone",
                    joy_mode ? "on" : "off");
        }
        p_retro_run();
        double spent = now() - t - (blit_seconds - blit_before);
        core_seconds += spent;
        total += spent;
        frame_no++;
        stat_frames++;

        if (plat_realtime && !fast_forward) {
            next += period;
            double wait = next - now();
            if (wait > 0) usleep((useconds_t)(wait * 1e6));
            else if (wait < -0.2) next = now();                /* too slow: do not try to catch up */
        } else {
            next = now();
        }

        if (now() - stats >= 5.0) {
            double span = now() - stats;
            long shown = frames_shown - stat_shown;
            fprintf(stderr, "emulated %.1f fps, shown %.1f fps, core %.1f ms, picture %.1f ms%s\n",
                    stat_frames / span, shown / span, 1000 * core_seconds / stat_frames,
                    shown ? 1000 * blit_seconds / shown : 0.0, fast_forward ? " (warp)" : "");
            stats = now(); stat_frames = 0; stat_shown = frames_shown; core_seconds = 0; blit_seconds = 0;
        }
    }
    fprintf(stderr, "%ld frames, core average %.2f ms per frame (%.2f ms available)\n",
            frame_no, frame_no ? 1000 * total / frame_no : 0.0, 1000 * period);

    if (!back_to_menu || terminated) {
        plat_shutdown();
        p_retro_unload_game();
        p_retro_deinit();
        return 0;
    }

    /* Back to the menu: start over in a fresh process, so the core begins from a clean state. The game is
     * unloaded first (this writes the disk image back), then the display is given up. */
    p_retro_unload_game();
    p_retro_deinit();
    plat_shutdown();
    char **again = calloc((size_t)argc + 8, sizeof *again);   /* the port is not carried on: it is per game */
    if (!again) return 1;
    int n = 0;
    again[n++] = argv[0];
    for (int i = 1; i < argc; i++) {                 /* the same call, without the game */
        const char *a = argv[i];
        if (!strcmp(a, "--menu")) continue;
        if (!strcmp(a, "--view")) { i++; continue; }
        if (!strcmp(a, "--fastsid")) { again[n++] = argv[i]; continue; }
        if (a[0] != '-') continue;
        again[n++] = argv[i];
        again[n++] = argv[++i];
    }
    again[n++] = "--view";
    again[n++] = (char *)view_names[view];
    again[n++] = "--menu";
    fflush(NULL);
    execvp(again[0], again);
    perror("restart");
    return 1;
}
