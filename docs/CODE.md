# How CP64 is put together

For whoever has to change or repair it later. CP64 itself is under 2000 lines of C; the emulator is the unchanged
VICE core, loaded at run time through the libretro interface. Nobody needs to understand the core to work on CP64.

## Where to look

| Something is wrong with ... | File |
|---|---|
| keys, `Alt` combinations, picture scaling, sound, timing, disk change, port memory, restart | `src/main.c` |
| help page, game menu, disk menu, which files are listed, "next side" | `src/menu.c` |
| USB joystick or gamepad | `src/pad.c` |
| display (direct DRM output) | `src/drm_lcd.c` |
| device keyboard, speaker, fallback to the framebuffer | `src/plat_fb.c` |
| the desktop window / the windowless test version | `src/plat_sdl.c` / `src/plat_headless.c` |
| what happens before CP64 starts, first-start demo | `launcher/run-cp64.sh` |
| installation, dependencies, licence texts in the package | `scripts/build_deb.py`, `packaging/debian/` |
| store listing | `app-builder.json` |

`src/platform.h` is the border: `main.c` and `menu.c` know nothing about the hardware, each `plat_*.c` implements the
same few functions. A new device means a new `plat_*.c`.

## What happens at run time

1. The wrapper `run-cp64.sh` prepares the folders and starts `cp64` with `--games ~/cp64/games`.
2. `main()` initialises the platform, then shows the help page and either starts `autostart.*` or runs the menu. No
   core is loaded yet.
3. The core is loaded (`dlopen`), gets the game, and the loop runs: read keys and joystick, `retro_run()`, wait for
   the next of 50.125 frames per second. The core calls back with picture and sound.
4. While the core loads from disk it asks for "fast forward": no waiting, no sound, only every tenth picture.
5. `Alt`+`M` unloads the game and **restarts the whole process** with `--menu`. That is on purpose: the core then
   always starts clean.

The display has its own thread (`drm_lcd.c`): sending a picture takes about as long as a frame, so the emulator hands
it over and goes on. If the panel is slower, the newest picture wins.

## Traps found the hard way

- The core shows a black picture unless the frontend answers **every** core option with its default
  (`remember_defaults()` in `main.c`).
- In the Makefile the core type variable is `CORE_TYPE`; `EMU` is used by VICE's own build.
- On current macOS the core only compiles with `-Dfdopen=fdopen` (the Makefile does that).
- Writing to `/dev/fb0` reaches the panel far less often than DRM does (about 16 against 40 full pictures a second),
  hence `drm_lcd.c`. While CP64 owns the display, other programs' output to the framebuffer is not visible.
- `pacat` must not inherit the display file handle (`O_CLOEXEC`).
- A joystick held on C64 port 2 disturbs the C64 keyboard, as on the real machine. Tests have to type first.
- The faster core `x64` is used: the cycle exact `x64sc` needs about 22 ms per frame, 20 are available.

## Files on the device

| Path | |
|---|---|
| `/usr/share/APPLaunch/apps/cp64/` | program, core, demo |
| `/usr/share/APPLaunch/bin/cp64` | the wrapper |
| `~/cp64/games/` | games and disk images |
| `~/.config/cp64/` | `last` (menu selection), `ports` (`<port> <file>`), `demo-placed`, files of the core |
| `$XDG_RUNTIME_DIR/cp64.log` | messages and timings, gone after a reboot |

## Environment variables

| Variable | Effect |
|---|---|
| `CP64_KEYLOG=1` | log every key and joystick signal (off by default) |
| `CP64_VERBOSE=1` | all messages of the core |
| `CP64_FBDEV=1` | framebuffer instead of DRM |
| `CP64_DRM`, `CP64_FB`, `CP64_KEYBOARD` | use another device node |
| `CP64_SCRIPT`, `CP64_SHOT` | headless version only: scripted keys, save the last picture |
| `CP64_CORE`, `CP64_APP` | another core file; another app folder for the wrapper |
| `CP64_HOST`, `CP64_USER` | `deploy.sh`: target device; `install.sh`: launcher user |

## Build, test, release

    make                  # on the device, or on a desktop (SDL2) for the window and headless versions
    make test             # tests/test_cp64.py, no screen needed, under a minute once built
    ./deploy.sh install   # build on the device and install from the sources
    ./deploy.sh test      # tests/on_device.py: display, USB joystick, return to the launcher

Run both tests after a change. The headless tests type into the emulated C64 and check what lands on the disk images,
so they notice a broken joystick or keyboard path without anybody watching.

For a new release: raise `version` in `app-builder.json`, commit, `./deploy.sh package` (a name containing `+dirty`
means something is not committed: do not publish it), push, create a GitHub release. If the core changes, attach its
source to that release and update `VICE_COMMIT` in `scripts/build_deb.py`.

For the store (`czdev publish`): bring your fork of `CardputerZero/packages` up to date first, or creating the branch
fails with "404" when the store's CI workflows have changed. `czdev` pushes over SSH and commits with your global git
identity: check both before running it.

## Not there

Creating empty disks (some games want one for saves), snapshots, playlists (`.m3u`), NTSC.
