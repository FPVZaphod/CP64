CORE_DIR := vendor/vice-libretro
CORE_TYPE ?= x64
CFLAGS   ?= -O2 -Wall -Wextra
CFLAGS   += -Isrc -I$(CORE_DIR)/libretro-common/include
JOBS     ?= 2

ifeq ($(shell uname -s),Darwin)
PLATFORM := osx
EXT      := dylib
# the bundled zlib redefines fdopen on Apple systems, which breaks current SDK headers
CORE_CC  := CC='cc -Dfdopen=fdopen'
all: core build/cp64-sdl build/cp64-headless
else
PLATFORM := unix
EXT      := so
CORE_CC  :=
LDLIBS   += -ldl
all: core build/cp64 build/cp64-headless
endif

CORE := build/vice_$(CORE_TYPE)_libretro.$(EXT)
APP_SRC  := src/main.c src/menu.c
APP_DEPS := src/menu.h src/font5x7.h src/linux_keys.h src/platform.h

core: $(CORE)

# The core's build directory is shared between emulator types, so it is cleared before another one is built.
$(CORE): | build
	cd $(CORE_DIR) && rm -rf build && $(MAKE) EMUTYPE=$(CORE_TYPE) platform=$(PLATFORM) $(CORE_CC) -j$(JOBS)
	cp $(CORE_DIR)/vice_$(CORE_TYPE)_libretro.$(EXT) $@

build:
	mkdir -p build

build/cp64: $(APP_SRC) src/plat_fb.c src/drm_lcd.c src/drm_lcd.h src/pad.c src/pad.h $(APP_DEPS) | build
	$(CC) $(CFLAGS) -pthread $(APP_SRC) src/plat_fb.c src/drm_lcd.c src/pad.c -o $@ $(LDLIBS)

build/cp64-headless: $(APP_SRC) src/plat_headless.c $(APP_DEPS) | build
	$(CC) $(CFLAGS) $(APP_SRC) src/plat_headless.c -o $@ $(LDLIBS)

build/cp64-sdl: $(APP_SRC) src/plat_sdl.c $(APP_DEPS) | build
	$(CC) $(CFLAGS) $$(sdl2-config --cflags) $(APP_SRC) src/plat_sdl.c -o $@ $$(sdl2-config --libs) $(LDLIBS)

# without a window or a device; the parts that need the device are in tests/on_device.py
test: core build/cp64-headless
	PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tests -v

clean:
	rm -rf build

.PHONY: all core test clean
