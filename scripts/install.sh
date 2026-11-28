#!/usr/bin/env bash
# Development install ON THE DEVICE, as root (./deploy.sh install), from the build directory this script lies in.
set -euo pipefail
cd "$(dirname "$0")/.."
APP_USER="${CP64_USER:-pi}"
APP=/usr/share/APPLaunch/apps/cp64
install -D -m 0755 build/cp64 "$APP/cp64"
install -D -m 0755 build/vice_x64_libretro.so "$APP/vice_x64_libretro.so"
install -D -m 0644 "demo/Maze demo.prg" "$APP/demo/Maze demo.prg"
install -D -m 0755 launcher/run-cp64.sh /usr/share/APPLaunch/bin/cp64
install -D -m 0644 launcher/cp64.png /usr/share/APPLaunch/share/images/cp64.png
install -D -m 0644 launcher/cp64.desktop /usr/share/APPLaunch/applications/cp64.desktop
install -d -o "$APP_USER" -g "$APP_USER" "/home/$APP_USER/cp64" "/home/$APP_USER/cp64/games"
runuser -u "$APP_USER" -- env XDG_RUNTIME_DIR="/run/user/$(id -u "$APP_USER")" systemctl --user restart APPLaunch.service \
  || echo "restart the launcher by hand (or reboot)"
echo "Done: CP64 is in the launcher menu. Games go to /home/$APP_USER/cp64/games."
