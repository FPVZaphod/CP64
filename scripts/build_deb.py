#!/usr/bin/env python3
"""Builds dist/cp64_<version>-<revision>_arm64.deb (CardputerZero Store layout) - pure Python, no dpkg-deb needed.

The two binaries are compiled on the device and fetched into dist/arm64/ first: ./deploy.sh package does both.

    python3 scripts/build_deb.py                 # version from app-builder.json, revision 1
    CP64_REVISION=2 python3 scripts/build_deb.py

Contents (all root:root; every path is allowed by the store's install-path policy):
  /usr/share/APPLaunch/apps/cp64/          cp64 (frontend), vice_x64_libretro.so (emulator core), demo/
  /usr/share/APPLaunch/bin/cp64            launcher wrapper (the "Exec" of the desktop file)
  /usr/share/APPLaunch/applications/cp64.desktop + share/images/cp64.png
  /usr/share/doc/cp64/                     copyright (licenses and notices), changelog
Check:  dpkg-deb -I dist/*.deb ; dpkg-deb -c dist/*.deb ; dpkg --dry-run -i dist/*.deb
"""
import gzip
import hashlib
import io
import json
import os
import subprocess
import sys
import tarfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
META = json.loads((ROOT / "app-builder.json").read_text(encoding="utf-8"))
PKG = META["package_name"]
APP = f"usr/share/APPLaunch/apps/{PKG}"
ARCH = "arm64"
AUTHOR = META["store"]["author"]
VICE_COMMIT = "1aee3768761e4dba73e794642d5bc71515618dee"
MAINTAINER = f"{AUTHOR['display_name']} <{AUTHOR['github']}@users.noreply.github.com>"
DEPENDS = "libc6 (>= 2.38), libstdc++6, libgcc-s1, pulseaudio-utils"
DESCRIPTION = """C64 emulator for the M5Stack CardputerZero
 CP64 is a small frontend for the VICE C64 core (libretro), made for the 320x170
 display: game menu for ~/cp64/games, disk changes while a game runs, built-in
 keys or a USB joystick, sound over the speaker. No games are included. The core
 contains C64 system ROMs, which belong to their respective owners."""

FONT_NOTICE = """The 5x7 menu font (src/font5x7.h) is the classic LCD font as published, for
example, with the Adafruit GFX library:

Copyright (c) 2012 Adafruit Industries. All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
- Redistributions of source code must retain the above copyright notice,
  this list of conditions and the following disclaimer.
- Redistributions in binary form must reproduce the above copyright notice,
  this list of conditions and the following disclaimer in the documentation
  and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE."""


def sh(*cmd):
    return subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True).stdout.strip()


def committed():
    return bool(sh("git", "rev-parse", "--show-toplevel") == str(ROOT) and not sh("git", "status", "--porcelain"))


def version():
    """<app version>-<revision>; "+dirty" marks a state that is not committed: never publish such a file."""
    ver = f"{META['version']}-{os.environ.get('CP64_REVISION', '1')}"
    return ver if committed() else ver + "+dirty"


def epoch():
    if os.environ.get("SOURCE_DATE_EPOCH"):
        return int(os.environ["SOURCE_DATE_EPOCH"])
    ts = sh("git", "log", "-1", "--format=%ct") if committed() else ""
    return int(ts) if ts.isdigit() else int(time.time())


def paragraph(text):
    return "".join(f" {line}\n" if line.strip() else " .\n" for line in text.strip().splitlines())


def copyright_text():
    gpl = (ROOT / "LICENSE").read_text(encoding="utf-8")
    source = META["store"]["source_repo"]
    return (
        "Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/\n"
        f"Upstream-Name: CP64\nSource: {source}\n\n"
        f"Files: *\nCopyright: 2026 {AUTHOR['display_name']}\nLicense: GPL-2+\n\n"
        f"Files: usr/share/APPLaunch/apps/cp64/vice_x64_libretro.so\n"
        "Copyright: the VICE team and the vice-libretro contributors\nLicense: GPL-2+\n"
        "Comment:\n" + paragraph(
            "Built without changes from https://github.com/libretro/vice-libretro\n"
            f"commit {VICE_COMMIT}.\n"
            f"A copy of that source is attached to the release at {source}/releases\n"
            "The core also contains C64 system and drive ROMs. They are NOT covered by\n"
            "the GPL and remain the property of their respective owners.") + "\n"
        "Files: usr/share/APPLaunch/apps/cp64/cp64\nCopyright: 2026 " + AUTHOR["display_name"] + "\n"
        "License: GPL-2+\nComment:\n" + paragraph(
            "Uses the libretro API header (MIT license, (c) The RetroArch team).\n\n" + FONT_NOTICE) + "\n"
        "License: GPL-2+\n" + paragraph(
            "This program is free software; you can redistribute it and/or modify it under\n"
            "the terms of the GNU General Public License as published by the Free Software\n"
            "Foundation; either version 2 of the License, or (at your option) any later\n"
            "version.\n\n" + gpl)
    ).encode()


def collect():
    """[(destination without leading slash, content, mode)]"""
    binaries = ROOT / "dist" / ARCH
    for name in ("cp64", "vice_x64_libretro.so"):
        data = (binaries / name).read_bytes() if (binaries / name).exists() else b""
        if data[:4] != b"\x7fELF" or data[18:20] != b"\xb7\x00":     # ELF, machine = AArch64
            sys.exit(f"dist/{ARCH}/{name} is missing or not an arm64 binary: run ./deploy.sh package")
    icon = (ROOT / "launcher" / "cp64.png").read_bytes()
    return [
        (f"{APP}/cp64", (binaries / "cp64").read_bytes(), 0o755),
        (f"{APP}/vice_x64_libretro.so", (binaries / "vice_x64_libretro.so").read_bytes(), 0o644),
        (f"{APP}/demo/Maze demo.prg", (ROOT / "demo" / "Maze demo.prg").read_bytes(), 0o644),
        (f"usr/share/APPLaunch/bin/{META['bin_name']}", (ROOT / "launcher" / "run-cp64.sh").read_bytes(), 0o755),
        (f"usr/share/APPLaunch/applications/{PKG}.desktop", (ROOT / "launcher" / "cp64.desktop").read_bytes(), 0o644),
        (f"usr/share/APPLaunch/share/images/{PKG}.png", icon, 0o644),
        (f"usr/share/doc/{PKG}/copyright", copyright_text(), 0o644),
    ]


def changelog(ver, ts):
    date = time.strftime("%a, %d %b %Y %H:%M:%S +0000", time.gmtime(ts))
    commit = sh("git", "rev-parse", "--short", "HEAD") if committed() else "uncommitted"
    text = f"{PKG} ({ver}) unstable; urgency=low\n\n  * Package built from {commit}.\n\n -- {MAINTAINER}  {date}\n"
    return gzip.compress(text.encode(), 9, mtime=0)


def tar_gz(entries, ts):
    """entries: [(name, kind, mode, data)] -> gzip compressed tar, everything root:root."""
    buf = io.BytesIO()
    with gzip.GzipFile(fileobj=buf, mode="wb", mtime=ts, compresslevel=9) as gz:
        with tarfile.open(fileobj=gz, mode="w", format=tarfile.GNU_FORMAT) as tf:
            for name, kind, mode, data in entries:
                ti = tarfile.TarInfo(name)
                ti.uid = ti.gid = 0
                ti.uname = ti.gname = "root"
                ti.mtime = ts
                ti.mode = mode
                if kind == "dir":
                    ti.type = tarfile.DIRTYPE
                    tf.addfile(ti)
                else:
                    ti.size = len(data)
                    tf.addfile(ti, io.BytesIO(data))
    return buf.getvalue()


def ar(members, ts):
    out = b"!<arch>\n"
    for name, data in members:
        out += (f"{name:<16}{ts:<12}{0:<6}{0:<6}{'100644':<8}{len(data):<10}`\n").encode()
        out += data + (b"\n" if len(data) % 2 else b"")
    return out


def main():
    ver, ts = version(), epoch()
    files = collect()
    files.append((f"usr/share/doc/{PKG}/changelog.gz", changelog(ver, ts), 0o644))

    dirs = sorted({"/".join(f[0].split("/")[:i]) for f in files for i in range(1, len(f[0].split("/")))})
    data_entries = [(f"./{d}/", "dir", 0o755, b"") for d in dirs] + [(f"./{n}", "file", m, d) for n, d, m in files]
    data_tar = tar_gz(data_entries, ts)

    size_kib = (sum(len(d) for _, d, _ in files) + 1023) // 1024
    control = (f"Package: {PKG}\nVersion: {ver}\nSection: games\nPriority: optional\nArchitecture: {ARCH}\n"
               f"Depends: {DEPENDS}\nInstalled-Size: {size_kib}\nMaintainer: {MAINTAINER}\n"
               f"Homepage: {META['store']['source_repo']}\nDescription: {DESCRIPTION}\n").encode()
    md5 = "".join(f"{hashlib.md5(d).hexdigest()}  {n}\n" for n, d, _ in files).encode()
    ctl_entries = [("./", "dir", 0o755, b""), ("./control", "file", 0o644, control),
                   ("./md5sums", "file", 0o644, md5)]
    for script in ("postinst", "postrm"):
        ctl_entries.append((f"./{script}", "file", 0o755, (ROOT / "packaging/debian" / script).read_bytes()))

    deb = ar([("debian-binary", b"2.0\n"), ("control.tar.gz", tar_gz(ctl_entries, ts)), ("data.tar.gz", data_tar)], ts)
    out = ROOT / "dist" / f"{PKG}_{ver}_{ARCH}.deb"
    out.parent.mkdir(exist_ok=True)
    out.write_bytes(deb)
    print(out, f"({len(deb) / 1024:.1f} KiB, {len(files)} files, version {ver})")
    if ver.endswith("+dirty"):
        print("NOTE: not committed - commit before building the file you publish.", file=sys.stderr)


if __name__ == "__main__":
    sys.exit(main())
