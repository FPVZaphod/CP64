#!/usr/bin/env bash
# Mac -> CardputerZero. Target: CP64_HOST, or the line in the file .cp64host, or root@cardputer.local.
#   ./deploy.sh build       copy the sources to /root/cp64 and compile there
#   ./deploy.sh install     build, then install the app and its launcher entry (development install)
#   ./deploy.sh package     build, fetch the binaries and make the store .deb and the source archive in dist/
#   ./deploy.sh game FILE   copy a game (d64, prg, crt, tap) to the device
#   ./deploy.sh test        check the installed CP64 on the device (tests/on_device.py)
#   ./deploy.sh logs | stop | uninstall
set -euo pipefail
cd "$(dirname "$0")"
HOST="${CP64_HOST:-$(cat .cp64host 2>/dev/null || echo root@cardputer.local)}"
SSH=(ssh -o ConnectTimeout=6 "$HOST")
build() {
  rsync -a --exclude '.git' --exclude '/build' --exclude '/dist' --exclude '/vendor/vice-libretro/build' \
    --exclude '*.dylib' --exclude '*.so' --exclude '*.o' --exclude '*.log' --exclude '.DS_Store' \
    --exclude '.cp64host' --exclude '*.local.md' ./ "$HOST:/root/cp64/"
  "${SSH[@]}" 'cd /root/cp64 && make'
}
package() {
  build
  "${SSH[@]}" 'cd /root/cp64/build && mkdir -p stripped && strip -o stripped/cp64 cp64 &&
               strip --strip-unneeded -o stripped/vice_x64_libretro.so vice_x64_libretro.so'
  mkdir -p dist/arm64
  scp -q "$HOST:/root/cp64/build/stripped/cp64" "$HOST:/root/cp64/build/stripped/vice_x64_libretro.so" dist/arm64/
  # the source of the shipped core (GPL): to be attached to the GitHub release
  commit=$(git -C vendor/vice-libretro rev-parse HEAD)
  git -C vendor/vice-libretro archive --format=tar.gz --prefix="vice-libretro-${commit:0:7}/" HEAD \
    > "dist/vice-libretro-${commit:0:7}-source.tar.gz"
  python3 scripts/build_deb.py
  ls -l dist/*.deb dist/*.tar.gz
}
case "${1:-help}" in
  build)   build ;;
  install) build; "${SSH[@]}" 'bash /root/cp64/scripts/install.sh' ;;
  package) package ;;
  game)    scp "$2" "$HOST:/home/pi/cp64/games/"; "${SSH[@]}" 'chown -R pi:pi /home/pi/cp64' ;;
  test)    "${SSH[@]}" 'python3 -I -' < tests/on_device.py ;;
  logs)    "${SSH[@]}" 'tail -n 80 /run/user/$(id -u pi)/cp64.log' ;;
  stop)    "${SSH[@]}" 'pkill -x cp64 || true' ;;
  uninstall) "${SSH[@]}" 'pkill -x cp64; rm -rf /usr/share/APPLaunch/apps/cp64 /usr/share/APPLaunch/bin/cp64 \
             /usr/share/APPLaunch/share/images/cp64.png /usr/share/APPLaunch/applications/cp64.desktop'
           echo "removed (games stay in /home/pi/cp64, build directory in /root/cp64; restart the launcher)" ;;
  *)       sed -n '2,8p' "$0" ;;
esac
