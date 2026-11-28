/* The game menu and the disk change menu, drawn by hand into a 320x170 picture: no core needed. */
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "font5x7.h"
#include "linux_keys.h"
#include "menu.h"
#include "platform.h"

#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define BACK   RGB(53, 40, 121)          /* the C64's two blues */
#define LIGHT  RGB(134, 122, 222)
#define WHITE  RGB(255, 255, 255)

#define ROWS    7
#define ROW_H   18
#define LIST_Y  26
#define NAME_X  8
#define NAME_W  (23 * 12)                /* 23 characters at double size */

static uint16_t screen[SCREEN_W * SCREEN_H];

/* ---- files ----------------------------------------------------------------------------------------------------------- */
static int has_type(const char *name, const char *const *types)
{
    const char *dot = strrchr(name, '.');
    if (name[0] == '.' || !dot) return 0;
    for (; *types; types++)
        if (!strcasecmp(dot + 1, *types)) return 1;
    return 0;
}

static const char *const disk_types[] = { "d64", "d71", "d81", "g64", "x64", NULL };
static const char *const game_types[] = { "d64", "d71", "d81", "g64", "x64", "t64", "tap", "prg", "p00", "crt", "vsf",
                                          NULL };

int menu_is_disk(const char *path)
{
    const char *slash = strrchr(path, '/');
    return has_type(slash ? slash + 1 : path, disk_types);
}

static int is_autostart(const char *name)
{
    return !strncasecmp(name, "autostart.", 10) && strrchr(name, '.') == name + 9;
}

static int by_name(const void *a, const void *b)
{
    const char *x = *(char *const *)a, *y = *(char *const *)b;
    int d = strcasecmp(x, y);
    return d ? d : strcmp(x, y);
}

static size_t scan(const char *dir, const char *const *types, char ***names)
{
    char **list = NULL, path[1024];
    size_t count = 0, room = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    struct stat st;
    while (d && (e = readdir(d))) {
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (!has_type(e->d_name, types) || stat(path, &st) || !S_ISREG(st.st_mode)) continue;
        if (count == room) {
            char **more = realloc(list, (room = room ? 2 * room : 64) * sizeof *list);
            if (!more) break;
            list = more;
        }
        if ((list[count] = strdup(e->d_name))) count++;
    }
    if (d) closedir(d);
    if (count) qsort(list, count, sizeof *list, by_name);
    *names = list;
    return count;
}

static void forget(char **names, size_t count)
{
    for (size_t i = 0; i < count; i++) free(names[i]);
    free(names);
}

int menu_autostart(const char *dir, char *path, size_t size)
{
    char **names;
    size_t count = scan(dir, game_types, &names);
    int found = 0;
    for (size_t i = 0; i < count && !found; i++)
        if (is_autostart(names[i])) found = snprintf(path, size, "%s/%s", dir, names[i]) < (int)size;
    forget(names, count);
    return found;
}

/* Sides and disks of one game usually differ in a single character ("side 1" / "side 2", "_a" / "_b"). */
static int sibling(const char *a, const char *b)
{
    int different = 0;
    for (; *a && *b; a++, b++)
        different += tolower((unsigned char)*a) != tolower((unsigned char)*b);
    return !*a && !*b && different == 1;
}

/* The disk to offer first: the next side after the one in the drive, after the last one the first again. */
static size_t next_disk(char **names, size_t count, const char *current)
{
    size_t here = count, first = count;
    for (size_t i = 0; i < count; i++)
        if (!strcmp(names[i], current)) here = i;
    if (here == count) return 0;
    for (size_t i = 0; i < count; i++) {
        if (!sibling(names[i], current)) continue;
        if (i > here) return i;
        if (first == count) first = i;
    }
    return first < count ? first : here;
}

/* File name without extension, as the font can show it: "_" is a space, German umlauts are spelled out
 * (also the decomposed form macOS writes), other non-ASCII characters become "?". */
static void title(const char *name, char *out, size_t size)
{
    const char *slash = strrchr(name, '/');
    if (slash) name = slash + 1;
    const char *dot = strrchr(name, '.');
    const unsigned char *s = (const unsigned char *)name;
    const unsigned char *end = dot ? (const unsigned char *)dot : s + strlen(name);
    size_t n = 0;
    while (s < end && n + 3 < size) {
        const char *word = NULL;
        if (*s == 0xC3 && s + 1 < end) {
            switch (s[1]) {
            case 0xA4: word = "ae"; break;  case 0x84: word = "Ae"; break;
            case 0xB6: word = "oe"; break;  case 0x96: word = "Oe"; break;
            case 0xBC: word = "ue"; break;  case 0x9C: word = "Ue"; break;
            case 0x9F: word = "ss"; break;
            }
        } else if (*s == 0xCC && s + 1 < end && s[1] == 0x88) {
            word = "e";
        }
        if (word) {
            while (*word) out[n++] = *word++;
            s += 2;
            continue;
        }
        if (*s >= 32 && *s < 127) out[n++] = *s == '_' ? ' ' : (char)*s;
        else if (*s >= 0xC0) out[n++] = '?';
        s++;
    }
    out[n] = 0;
}

/* Cuts out the middle of a long name: the end often tells the sides of a game apart. */
static void shorten(char *name, size_t chars)
{
    size_t length = strlen(name), tail = 8, head = chars - 2 - tail;
    if (length <= chars) return;
    memcpy(name + head, "..", 2);
    memmove(name + head + 2, name + length - tail, tail + 1);
}

/* ---- drawing --------------------------------------------------------------------------------------------------------- */
static void fill(int x, int y, int w, int h, uint16_t colour)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            if (i >= 0 && i < SCREEN_W && j >= 0 && j < SCREEN_H) screen[j * SCREEN_W + i] = colour;
}

static void text(int x, int y, const char *s, int scale, uint16_t colour, int clip_left, int clip_right)
{
    for (; *s; s++, x += 6 * scale) {
        unsigned c = (unsigned char)*s - 32u;
        if (c >= 95) continue;
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 8; row++) {
                int px = x + col * scale;
                if ((font5x7[c][col] >> row & 1) && px >= clip_left && px + scale <= clip_right)
                    fill(px, y + row * scale, scale, scale, colour);
            }
    }
}

static void line(int x, int y, const char *s, int scale, uint16_t colour) { text(x, y, s, scale, colour, 0, SCREEN_W); }

static void centred(int y, const char *s, int scale, uint16_t colour)
{
    line((SCREEN_W - (int)strlen(s) * 6 * scale) / 2, y, s, scale, colour);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

void menu_loading(const char *path)
{
    char name[256] = "C64 BASIC";
    if (path && *path) title(path, name, sizeof name);
    shorten(name, 26);
    fill(0, 0, SCREEN_W, SCREEN_H, BACK);
    centred(60, "Loading", 2, LIGHT);
    centred(88, name, 2, WHITE);
    plat_present(screen);
}

/* ---- external joystick ----------------------------------------------------------------------------------------------- */
#define PAD_WAYS (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)

static unsigned pad_before, pad_armed;
static double pad_repeat;

static unsigned pad_now(void) { return plat_pad() & ~PAD_PRESENT; }      /* only what is pushed */

static void pad_reset(void)                          /* whatever is held now does not count */
{
    pad_before = pad_now();
    pad_armed = 0;
}

/* The directions to act on: a new push, or again and again while held. "released" gets the buttons that were
 * pushed here and are now let go: acting on that means no shot is left over for the game. */
static unsigned pad_step(unsigned *released)
{
    unsigned pad = pad_now(), pushed = pad & ~pad_before, ways = pushed & PAD_WAYS;
    if (pushed) {
        pad_repeat = now() + 0.4;
    } else if ((pad & PAD_WAYS) && now() >= pad_repeat) {
        ways = pad & PAD_WAYS;
        pad_repeat = now() + 0.1;
    }
    pad_armed |= pushed;
    *released = pad_armed & ~pad;
    pad_armed &= pad;
    pad_before = pad;
    return ways;
}

/* ---- the help page --------------------------------------------------------------------------------------------------- */
static int help_done;

static void help_key(int code, int down)
{
    if (down != 2 && plat_keylog()) fprintf(stderr, "key %d %s\n", code, down ? "down" : "up");
    if (down == 1) help_done = 1;
}

void menu_help(int seconds, int (*stop)(void))
{
    static const char *const lines[][2] = {
        { "Arrows", "Joystick" },     { "Space", "Fire" },        { "Tab", "Joystick/type" },
        { "Alt+1..8", "F1..F8" },     { "Alt+D", "Change disk" }, { "Alt+M", "Game menu" },
        { "Alt+J / V", "Port / view" }, { "Hold Esc", "Quit" },
    };
    double end = now() + seconds;
    char footer[64];
    help_done = 0;
    pad_reset();
    while (!help_done && !stop() && !plat_wants_quit() && (!seconds || now() < end)) {
        unsigned released;
        plat_poll(help_key);
        pad_step(&released);
        if (released) help_done = 1;
        fill(0, 0, SCREEN_W, SCREEN_H, BACK);
        line(NAME_X, 3, "CP64 help", 2, WHITE);
        line(SCREEN_W - NAME_X - 27 * 6, 2, "green dot: keys=joystick", 1, LIGHT);
        line(SCREEN_W - NAME_X - 27 * 6, 11, "joystick plugged: keys type", 1, LIGHT);
        fill(0, 21, SCREEN_W, 1, LIGHT);
        for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
            line(NAME_X, 24 + (int)i * 16, lines[i][0], 2, LIGHT);
            line(NAME_X + 10 * 12, 24 + (int)i * 16, lines[i][1], 2, WHITE);
        }
        fill(0, 154, SCREEN_W, 1, LIGHT);
        if (seconds) snprintf(footer, sizeof footer, "Autostart in %d s - press any key", (int)(end - now()) + 1);
        else snprintf(footer, sizeof footer, "Press any key or fire");
        centred(159, footer, 1, WHITE);
        plat_present(screen);
        if (plat_realtime) usleep(20000);
    }
}

/* ---- the list -------------------------------------------------------------------------------------------------------- */
typedef struct {
    char **names;
    size_t files;
    int disks;                           /* the disk change menu instead of the game menu */
    const char *in_drive;                /* disk menu: file name of the inserted disk */
} List;

static size_t selected, entries;
static int chosen, leaving, esc_down, help_wanted;
static double selected_since;

static void move(long step, int wrap)
{
    if (!entries) return;
    long to = (long)selected + step;
    if (to < 0) to = wrap ? (long)entries - 1 : 0;
    if (to >= (long)entries) to = wrap ? 0 : (long)entries - 1;
    selected = (size_t)to;
    selected_since = now();
}

static void menu_key(int code, int down)
{
    if (down != 2 && plat_keylog()) fprintf(stderr, "key %d %s\n", code, down ? "down" : "up");
    if (code == KEY_ESC) {                           /* leave on release, so the launcher gets no half key press */
        if (down == 1) esc_down = 1;
        else if (!down && esc_down) leaving = 1;
        return;
    }
    if (!down) return;
    switch (code) {
    case KEY_UP:    case KEY_F: case KEY_SEMICOLON: move(-1, 1); break;
    case KEY_DOWN:  case KEY_X: case KEY_DOT:       move(1, 1); break;
    case KEY_LEFT:  case KEY_Z: case KEY_COMMA:     move(-ROWS, 0); break;
    case KEY_RIGHT: case KEY_C: case KEY_SLASH:     move(ROWS, 0); break;
    case KEY_ENTER: case KEY_KPENTER: case KEY_SPACE:
        if (down == 1 && entries) chosen = 1;
        break;
    case KEY_H:
        if (down == 1) help_wanted = 1;
        break;
    }
}

static void draw(const List *list, size_t top)
{
    char name[256], info[32];
    fill(0, 0, SCREEN_W, SCREEN_H, BACK);
    line(NAME_X, 4, list->disks ? "Change disk" : "CP64", 2, WHITE);
    if (list->disks) snprintf(info, sizeof info, "drive 8");
    else snprintf(info, sizeof info, list->files == 1 ? "1 game" : "%zu games", list->files);
    line(SCREEN_W - NAME_X - (int)strlen(info) * 6, 8, info, 1, LIGHT);
    fill(0, 22, SCREEN_W, 1, LIGHT);

    for (size_t row = 0; row < ROWS && top + row < entries; row++) {
        size_t i = top + row;
        int y = LIST_Y + (int)row * ROW_H, shift = 0, is_file = i < list->files;
        uint16_t colour = i == selected ? BACK : WHITE;
        if (is_file) title(list->names[i], name, sizeof name);
        else strcpy(name, "C64 BASIC");
        if (i == selected) fill(2, y - 1, SCREEN_W - 4, ROW_H, LIGHT);

        int over = (int)strlen(name) * 12 - 2 - NAME_W;
        if (over > 0 && i == selected) {             /* long name: wait, scroll to its end, wait, start again */
            double span = over / 40.0 + 2.0;
            double t = now() - selected_since;
            t -= span * (long)(t / span);
            shift = t < 1.0 ? 0 : (int)((t - 1.0) * 40.0);
            if (shift > over) shift = over;
        } else {
            shorten(name, 23);
        }
        text(NAME_X - shift, y + 1, name, 2, colour, NAME_X, NAME_X + NAME_W);

        if (is_file) {
            const char *dot = strrchr(list->names[i], '.');
            if (list->disks && !strcmp(list->names[i], list->in_drive)) strcpy(info, "in");
            else if (!list->disks && is_autostart(list->names[i])) strcpy(info, "AUTO");
            else snprintf(info, sizeof info, "%.4s", dot ? dot + 1 : "");
            line(SCREEN_W - NAME_X - (int)strlen(info) * 6, y + 5, info, 1, i == selected ? BACK : LIGHT);
        }
    }
    if (!list->files && list->disks) {
        centred(LIST_Y + 2 * ROW_H, "No disk images found", 1, LIGHT);
    } else if (!list->files) {
        centred(LIST_Y + 2 * ROW_H, "No games yet.", 1, WHITE);
        centred(LIST_Y + 3 * ROW_H, "Copy .d64 .prg .crt files to ~/cp64/games", 1, LIGHT);
        centred(LIST_Y + 4 * ROW_H, "autostart.d64 there starts right away", 1, LIGHT);
    }

    fill(0, 154, SCREEN_W, 1, LIGHT);
    centred(159, list->disks ? "Arrows: select  Enter: insert  Esc: back"
                             : "Arrows: select  Enter: start  H: help  Esc: quit", 1, LIGHT);
}

/* Runs the list from entry "first" until a choice (1) or the way out (0). */
static int run(const List *list, size_t first, int (*stop)(void))
{
    size_t top = 0;
    entries = list->files + (list->disks ? 0 : 1);   /* the game menu ends with the plain C64 */
    selected = first < entries ? first : 0;
    chosen = leaving = esc_down = help_wanted = 0;
    selected_since = now();
    pad_reset();
    while (!chosen && !leaving && !stop() && !plat_wants_quit()) {
        unsigned released, ways;
        plat_poll(menu_key);
        ways = pad_step(&released);
        if (ways & PAD_UP) move(-1, 1);
        if (ways & PAD_DOWN) move(1, 1);
        if (ways & PAD_LEFT) move(-ROWS, 0);
        if (ways & PAD_RIGHT) move(ROWS, 0);
        if ((released & PAD_FIRE) && entries) chosen = 1;
        if (help_wanted && !list->disks) {
            menu_help(0, stop);
            help_wanted = esc_down = 0;
            pad_reset();
        }
        if (selected < top) top = selected;
        if (selected >= top + ROWS) top = selected - ROWS + 1;
        draw(list, top);
        plat_present(screen);
        if (plat_realtime) usleep(20000);
    }
    return chosen;
}

static void remember(const char *last_file, const char *name)
{
    FILE *f = fopen(last_file, "w");
    if (!f) return;
    fputs(name, f);
    fclose(f);
}

int menu_run(const char *dir, const char *last_file, char *path, size_t size, int (*stop)(void))
{
    char last[512] = "";
    List list = { NULL, 0, 0, "" };
    list.files = scan(dir, game_types, &list.names);

    size_t first = 0;
    FILE *f = fopen(last_file, "r");
    if (f) {
        if (fgets(last, sizeof last, f)) last[strcspn(last, "\n")] = 0;
        fclose(f);
    }
    for (size_t i = 0; i < list.files; i++)
        if (!strcmp(list.names[i], last)) first = i;
    fprintf(stderr, "menu: %zu games in %s\n", list.files, dir);

    int start = run(&list, first, stop);
    if (start) {
        if (selected < list.files) {
            snprintf(path, size, "%s/%s", dir, list.names[selected]);
            remember(last_file, list.names[selected]);
        } else {
            path[0] = 0;
        }
    }
    forget(list.names, list.files);
    return start;
}

int menu_disk(const char *dir, const char *current, char *path, size_t size, int (*stop)(void))
{
    const char *slash = strrchr(current, '/');
    List list = { NULL, 0, 1, slash ? slash + 1 : current };
    list.files = scan(dir, disk_types, &list.names);

    int insert = run(&list, next_disk(list.names, list.files, list.in_drive), stop);
    if (insert) insert = snprintf(path, size, "%s/%s", dir, list.names[selected]) < (int)size;
    forget(list.names, list.files);
    return insert;
}
