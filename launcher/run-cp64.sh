#!/bin/sh
# APPLaunch entry point; runs as the launcher user.
# Games lie in ~/cp64/games. "autostart.<type>" there starts at once, else CP64 shows its menu.
APP="${CP64_APP:-/usr/share/APPLaunch/apps/cp64}"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"    # PipeWire (the speaker)
cd "$APP" || exit 1
mkdir -p "$HOME/.config/cp64" "$HOME/cp64/games"
# at the very first start an empty game folder gets the demo; only once, so a deleted demo stays deleted
if [ ! -e "$HOME/.config/cp64/demo-placed" ]; then
    [ -z "$(ls -A "$HOME/cp64/games")" ] && cp "$APP/demo/Maze demo.prg" "$HOME/cp64/games/"
    touch "$HOME/.config/cp64/demo-placed"
fi
# the log lives in the user's runtime directory (memory, gone after a reboot)
exec "$APP/cp64" --core "$APP/vice_x64_libretro.so" --system "$HOME/.config/cp64" \
    --games "$HOME/cp64/games" "$@" >"$XDG_RUNTIME_DIR/cp64.log" 2>&1
