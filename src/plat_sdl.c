/* Desktop window (3x) for development. */
#include <SDL.h>
#include <stdio.h>

#include "linux_keys.h"
#include "platform.h"

const int plat_realtime = 1;
static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static SDL_AudioDeviceID audio;
static int quit;

int plat_init(void)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    window = SDL_CreateWindow("CP64", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, SCREEN_W * 3, SCREEN_H * 3, 0);
    renderer = window ? SDL_CreateRenderer(window, -1, 0) : NULL;
    texture = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING,
                                           SCREEN_W, SCREEN_H) : NULL;
    if (!texture) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_AudioSpec want = { 0 };
    want.freq = AUDIO_RATE; want.format = AUDIO_S16SYS; want.channels = 1; want.samples = 512;
    audio = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if (audio) SDL_PauseAudioDevice(audio, 0);
    return 0;
}

void plat_present(const uint16_t *p)
{
    SDL_UpdateTexture(texture, NULL, p, SCREEN_W * 2);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

/* Letters follow the label on the key (QWERTZ stays QWERTZ), everything else the key's position. */
static int linux_code(const SDL_Keysym *k)
{
    static const int letters[26] = { KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L,
        KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z };
    if (k->sym >= 'a' && k->sym <= 'z') return letters[k->sym - 'a'];
    SDL_Scancode s = k->scancode;
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return KEY_1 + (s - SDL_SCANCODE_1);
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F8) return KEY_F1 + (s - SDL_SCANCODE_F1);
    switch (s) {
    case SDL_SCANCODE_0: return KEY_0;               case SDL_SCANCODE_ESCAPE: return KEY_ESC;
    case SDL_SCANCODE_RETURN: return KEY_ENTER;      case SDL_SCANCODE_BACKSPACE: return KEY_BACKSPACE;
    case SDL_SCANCODE_TAB: return KEY_TAB;           case SDL_SCANCODE_SPACE: return KEY_SPACE;
    case SDL_SCANCODE_MINUS: return KEY_MINUS;       case SDL_SCANCODE_EQUALS: return KEY_EQUAL;
    case SDL_SCANCODE_LEFTBRACKET: return KEY_LEFTBRACE;
    case SDL_SCANCODE_RIGHTBRACKET: return KEY_RIGHTBRACE;
    case SDL_SCANCODE_BACKSLASH: return KEY_BACKSLASH;
    case SDL_SCANCODE_SEMICOLON: return KEY_SEMICOLON;
    case SDL_SCANCODE_APOSTROPHE: return KEY_APOSTROPHE;
    case SDL_SCANCODE_GRAVE: return KEY_GRAVE;       case SDL_SCANCODE_COMMA: return KEY_COMMA;
    case SDL_SCANCODE_PERIOD: return KEY_DOT;        case SDL_SCANCODE_SLASH: return KEY_SLASH;
    case SDL_SCANCODE_LSHIFT: return KEY_LEFTSHIFT;  case SDL_SCANCODE_RSHIFT: return KEY_RIGHTSHIFT;
    case SDL_SCANCODE_LCTRL: return KEY_LEFTCTRL;    case SDL_SCANCODE_RCTRL: return KEY_RIGHTCTRL;
    case SDL_SCANCODE_LALT: return KEY_LEFTALT;      case SDL_SCANCODE_RALT: return KEY_RIGHTALT;
    case SDL_SCANCODE_UP: return KEY_UP;             case SDL_SCANCODE_DOWN: return KEY_DOWN;
    case SDL_SCANCODE_LEFT: return KEY_LEFT;         case SDL_SCANCODE_RIGHT: return KEY_RIGHT;
    case SDL_SCANCODE_HOME: return KEY_HOME;         case SDL_SCANCODE_DELETE: return KEY_DELETE;
    default: return 0;
    }
}

void plat_poll(key_fn key)
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) quit = 1;
        if ((e.type == SDL_KEYDOWN && !e.key.repeat) || e.type == SDL_KEYUP) {
            int code = linux_code(&e.key.keysym);
            if (code) key(code, e.type == SDL_KEYDOWN);
        }
    }
}

void plat_audio(const int16_t *s, size_t n)
{
    if (audio && SDL_GetQueuedAudioSize(audio) < AUDIO_RATE / 5)    /* at most 100 ms behind */
        SDL_QueueAudio(audio, s, (Uint32)(n * 2));
}

unsigned plat_pad(void) { return 0; }                /* joysticks: only on the device */

int plat_wants_quit(void) { return quit; }
void plat_shutdown(void) { SDL_Quit(); }
