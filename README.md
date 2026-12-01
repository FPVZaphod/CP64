# CP64

A C64 emulator for the **M5Stack CardputerZero** (320x170, Raspberry Pi CM0, Debian 13). CP = CardPuter.
CP64 is a small frontend of its own, written in C, around the [VICE](https://vice-emu.sourceforge.io/) C64 core
([vice-libretro](https://github.com/libretro/vice-libretro)).

![help](screenshot/01-help.png) ![menu](screenshot/02-menu.png)
![change disk](screenshot/03-change-disk.png) ![BASIC](screenshot/04-basic.png)

## Features

- Game menu for one folder, optional autostart
- Disk changes while a game is running
- Built-in keys as joystick and as C64 keyboard
- USB joysticks and gamepads, plugged in at any time
- Joystick port remembered per game
- Picture straight to the display through DRM/KMS, sound over the speaker

The emulation runs at full PAL speed (50 frames per second). The display link shows about 40 to 50 of them,
depending on how much of the picture changes. The cycle exact core `x64sc` is too slow for this device and is not used.

## Adding games

No games are included, only a one-line BASIC maze ([demo/](demo), made by `scripts/make_demo.py`) which is put into
the empty game folder at the very first start. Delete it whenever you like. Copy your own `.d64 .d71 .d81 .g64 .x64 .t64 .tap .prg .p00 .crt .vsf` files into
`~/cp64/games` of the launcher user (the folder is created at the first start), for example:

    scp "My Game.d64" pi@<device>:cp64/games/

A file called `autostart.<type>` starts right away.

## Keys

A help page with the most important ones appears at every start (`H` brings it back in the menu).

| Key | |
|---|---|
| Arrows (without `Fn`: `F Z X C`) | joystick |
| `Space` | fire |
| `Tab` | keys as joystick / as keyboard (green dot = joystick) |
| `Alt` + `1`…`8` | F1…F8 |
| `Alt` + `D` | change disk |
| `Alt` + `M` | back to the game menu |
| `Alt` + `J` | joystick port 1/2 (default 2, remembered per game) |
| `Alt` + `V` | view: full width / proportional / 1:1 (then `Alt` + up/down moves) |
| `Alt` + `C`, `Alt` + `H`, `Alt` + `Esc` | Commodore key, CLR/HOME, RESTORE |
| `Esc` | RUN/STOP; **hold for 2 s to quit** |
| `Alt` + `R`, `Alt` + `Q` | reset, quit |

**Disk change:** the menu lists all disk images of the folder and preselects the next side of the same game, meaning a
name that differs in exactly one character (`Game 1.d64` / `Game 2.d64`). Whatever a game saves goes into the image
that is inserted. CP64 cannot create empty disks.

**USB joystick:** direction is the left stick, hat or d-pad, every button is fire. While one is plugged in, the built-in
keys type normally.

While CP64 runs it owns the display, so overlays of the launcher are not visible.

## Building

On the device (needs `gcc`, `g++`, `make`):

    git clone https://github.com/libretro/vice-libretro.git vendor/vice-libretro
    git -C vendor/vice-libretro checkout 1aee3768761e4dba73e794642d5bc71515618dee
    make

On a Mac or Linux desktop `make` builds an SDL2 window version (`build/cp64-sdl`) and a headless one for tests.
From a Mac, `./deploy.sh package` compiles on the device and writes the store package to `dist/`.

`make test` runs the tests that need no screen, `./deploy.sh test` those on the device. How the code is organised is
described in [docs/CODE.md](docs/CODE.md).

## License and rights

CP64 is free software under the **GNU General Public License, version 2 or later** (see `LICENSE`).

The emulator core is [vice-libretro](https://github.com/libretro/vice-libretro) (VICE, GPL), built without changes
from commit `1aee3768`; its source is also attached to the releases of this repository.

**The core contains the C64 system and drive ROMs (BASIC, KERNAL, character set, floppy DOS). They are not covered by
the GPL and remain the property of their respective owners.**

This project is not affiliated with or endorsed by the owners of the Commodore trademarks or ROMs.
