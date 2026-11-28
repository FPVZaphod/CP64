#!/usr/bin/env python3
"""Store screenshots (320x170) into screenshot/, made with build/cp64-headless: run "make" first.
All file names are invented and no game is shown: nothing in the pictures belongs to somebody else."""
import os
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXT = "dylib" if sys.platform == "darwin" else "so"
KEYS = dict(zip("abcdefghijklmnopqrstuvwxyz", [30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19,
                                               31, 20, 22, 47, 17, 45, 21, 44]))
KEYS.update({str(n): n + 1 for n in range(1, 10)})
KEYS.update({"0": 11, " ": 57, ".": 52, ";": 39})
SHIFTED = {"$": 5, "(": 10, ")": 11, "+": 13, ":": 39}
ESC, TAB, ENTER, SHIFT, ALT, D, UP = 1, 15, 28, 42, 56, 32, 103
NAMES = ["Adventure side 1.d64", "Adventure side 2.d64", "My first demo.prg", "Space test.d64", "Tape games.tap"]


class Script:
    def __init__(self):
        self.at, self.events = 5, []

    def tap(self, *codes, then=6):
        for code in codes:                       # one after the other, modifier first
            self.events.append(f"{self.at}:{code}:1")
            self.at += 4
        for code in codes[::-1]:
            self.events.append(f"{self.at}:{code}:0")
            self.at += 3
        self.at += then

    def type(self, text):
        for ch in text:
            self.tap(SHIFT, SHIFTED[ch]) if ch in SHIFTED else self.tap(KEYS[ch])
        self.tap(ENTER)


def png(ppm, out):
    data = ppm.read_bytes().split(b"\n", 3)[3]
    rows = b"".join(b"\0" + data[y * 960:(y + 1) * 960] for y in range(170))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    out.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 320, 170, 8, 2, 0, 0, 0))
                    + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def shot(tmp, name, script, frames=None, open_screen=False):
    """open_screen: a menu that waits for keys; it is ended from outside after a moment."""
    ppm = tmp / "shot.ppm"
    command = [str(ROOT / "build/cp64-headless"), "--core", str(ROOT / f"build/vice_x64_libretro.{EXT}"),
               "--system", str(tmp / "system"), "--games", str(tmp / "games")]
    if frames:
        command += ["--frames", str(frames)]
    env = dict(os.environ, CP64_SCRIPT=",".join(script.events), CP64_SHOT=str(ppm))
    run = subprocess.Popen(command, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if open_screen:
        time.sleep(4)
        run.terminate()
    run.wait(timeout=300)
    png(ppm, ROOT / "screenshot" / f"{name}.png")
    print("screenshot/" + name + ".png")


def main():
    (ROOT / "screenshot").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        (tmp / "games").mkdir()
        (tmp / "system").mkdir()
        for name in NAMES:                       # empty images are enough to be listed
            (tmp / "games" / name).write_bytes(bytes(174848) if name.endswith(".d64") else b"\x01\x08\x00\x00")

        shot(tmp, "01-help", Script(), open_screen=True)
        s = Script()
        s.tap(ENTER)
        shot(tmp, "02-menu", s, open_screen=True)

        s = Script()                             # start the first disk, then Alt+D
        s.tap(ENTER)
        s.tap(ENTER, then=60)
        s.tap(ALT, D)
        shot(tmp, "03-change-disk", s, open_screen=True)

        s = Script()                             # C64 BASIC and the famous one-line maze
        s.tap(ENTER)
        s.tap(UP)
        s.tap(ENTER, then=250)
        s.tap(TAB)
        s.type("10 print chr$(205.5+rnd(1));:goto 10")
        s.type("run")
        shot(tmp, "04-basic", s, frames=s.at + 1500)


if __name__ == "__main__":
    main()
