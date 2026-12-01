"""CP64 without a window: drives build/cp64-headless with scripted keys and checks what comes out.

    make test            (or: python3 -m unittest discover -s tests -v)

Nothing here needs a screen or somebody looking: the checks read the log, the files CP64 writes and the disk images
the emulated C64 saves to. The Linux-only parts (DRM output, evdev joystick) are covered by tests/on_device.py.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "build" / "cp64-headless"
CORE = ROOT / "build" / ("vice_x64_libretro." + ("dylib" if sys.platform == "darwin" else "so"))

# Linux input key codes
ESC, ENTER, TAB, SHIFT, SPACE, ALT, UP, DOWN = 1, 28, 15, 42, 57, 56, 103, 108
LETTERS = dict(zip("abcdefghijklmnopqrstuvwxyz", [30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16,
                                                  19, 31, 20, 22, 47, 17, 45, 21, 44]))
KEYS = dict(LETTERS, **{str(n): n + 1 for n in range(1, 10)})
KEYS.update({"0": 11, " ": SPACE, ",": 51})
SHIFTED = {'"': 40, ":": 39}
# headless platform: codes 1000 + PAD_* stand for the external joystick
PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_FIRE, PAD_PRESENT = 1001, 1002, 1004, 1008, 1016, 1032

DIRECTORY = 357 * 256                      # track 18 sector 0 of a D64


class Script:
    """Key presses by poll number (one poll per emulated frame or menu pass)."""

    def __init__(self):
        self.at, self.events = 5, []

    def wait(self, polls):
        self.at += polls

    def down(self, code):
        self.events.append(f"{self.at}:{code}:1")

    def up(self, code):
        self.events.append(f"{self.at}:{code}:0")

    def tap(self, *codes, then=6):
        for code in codes:                 # one after the other, as a hand does: the modifier first
            self.down(code)
            self.wait(4)
        for code in codes[::-1]:
            self.up(code)
            self.wait(3)
        self.wait(then)

    def type(self, text):
        for ch in text:
            self.tap(SHIFT, SHIFTED[ch]) if ch in SHIFTED else self.tap(KEYS[ch])
        self.tap(ENTER)


def blank_disk(path, name):
    image = bytearray(174848)
    image[DIRECTORY:DIRECTORY + 4] = bytes([18, 1, 0x41, 0])
    for track in range(1, 36):
        sectors = 21 if track < 18 else 19 if track < 25 else 18 if track < 31 else 17
        free = (1 << sectors) - 1
        if track == 18:
            free &= ~3                     # the block map and the first directory sector
        entry = DIRECTORY + 4 * track
        image[entry:entry + 4] = bytes([bin(free).count("1")]) + free.to_bytes(3, "little")
    image[DIRECTORY + 0x90:DIRECTORY + 0xAB] = (name.encode().ljust(16, b"\xa0") + b"\xa0\xa001\xa02A"
                                                + b"\xa0" * 4)
    image[DIRECTORY + 256:DIRECTORY + 258] = bytes([0, 255])
    path.write_bytes(image)


def files_on(path):
    """Names in the directory of a D64."""
    image, names, track, sector = path.read_bytes(), [], 18, 1
    while track == 18:
        block = image[DIRECTORY + sector * 256:DIRECTORY + (sector + 1) * 256]
        for i in range(8):
            if block[i * 32 + 2]:
                names.append(block[i * 32 + 5:i * 32 + 21].rstrip(b"\xa0").decode("latin-1"))
        track, sector = block[0], block[1]
    return names


class Base(unittest.TestCase):
    def setUp(self):
        if not APP.exists() or not CORE.exists():
            self.fail('build first: "make"')
        folder = tempfile.mkdtemp(prefix="cp64-test-")
        self.addCleanup(shutil.rmtree, folder)
        self.games, self.system = Path(folder, "games"), Path(folder, "system")
        self.games.mkdir()
        self.system.mkdir()

    def disks(self, *names):
        for name in names:
            blank_disk(self.games / f"{name}.d64", name.upper())

    def command(self, frames=None):
        command = [str(APP), "--core", str(CORE), "--system", str(self.system), "--games", str(self.games)]
        return command + (["--frames", str(frames)] if frames else [])

    def run_app(self, script, frames=None, keylog=None, timeout=240):
        """Runs until CP64 ends by itself (a key quits, or the frame count is reached) and returns its log."""
        env = {k: v for k, v in os.environ.items() if k != "CP64_KEYLOG"}
        env["CP64_SCRIPT"] = ",".join(script.events)
        if keylog is not None:
            env["CP64_KEYLOG"] = keylog
        done = subprocess.run(self.command(frames), env=env, capture_output=True, text=True, timeout=timeout)
        self.assertEqual(done.returncode, 0, done.stderr[-2000:])
        return done.stderr

    def still_waiting(self, script, seconds=2.0):
        """True if CP64 is still there after a while, i.e. a page or menu is waiting for a key."""
        env = dict(os.environ, CP64_SCRIPT=",".join(script.events))
        process = subprocess.Popen(self.command(), env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            time.sleep(seconds)
            return process.poll() is None
        finally:
            process.terminate()
            process.wait(timeout=30)

    def basic(self, with_stick=False):
        """A script that has reached the C64 BASIC prompt, keys typing."""
        s = Script()
        if with_stick:
            s.down(PAD_PRESENT)
        s.tap(ENTER)                       # help page
        s.tap(UP)                          # the menu wraps to its last entry, C64 BASIC
        s.tap(ENTER)
        s.wait(220)
        if not with_stick:
            s.tap(TAB)                     # joystick keys off
        return s

    def insert_disk(self, s):
        s.tap(ALT, KEYS["d"], then=10)
        s.tap(ENTER, then=60)              # the offered one


class Menus(Base):
    def test_help_waits_for_a_key(self):
        self.disks("a")
        self.assertTrue(self.still_waiting(Script()))

    def test_escape_leaves_the_menu(self):
        self.disks("a")
        s = Script()
        s.tap(ENTER)                       # help page
        s.tap(ESC)
        self.run_app(s, timeout=30)

    def test_h_brings_the_help_back(self):
        self.disks("a")
        s = Script()
        s.tap(ENTER)
        s.tap(LETTERS["h"])
        s.tap(ESC)                         # leaves the help page only, not the menu
        self.assertTrue(self.still_waiting(s))

    def test_menu_starts_the_selected_game_and_remembers_it(self):
        self.disks("alpha", "bravo", "charlie")
        s = Script()
        s.tap(ENTER)
        s.tap(DOWN)
        s.tap(ENTER)
        self.run_app(s, frames=60)
        self.assertEqual((self.system / "last").read_text(), "bravo.d64")

    def test_joystick_works_the_menu(self):
        self.disks("alpha", "bravo", "charlie")
        s = Script()
        for code in (PAD_FIRE, PAD_DOWN, PAD_DOWN, PAD_FIRE):
            s.tap(code)
        self.run_app(s, frames=60)
        self.assertEqual((self.system / "last").read_text(), "charlie.d64")

    def test_autostart_goes_on_by_itself(self):
        self.disks("a", "autostart")
        log = self.run_app(Script(), frames=50)
        self.assertIn("autostart " + str(self.games / "autostart.d64"), log)

    def test_alt_m_returns_to_the_menu(self):
        self.disks("autostart")
        s = Script()
        s.tap(LETTERS["q"])                # leaves the help page, means nothing in the menu
        s.wait(40)
        s.tap(ALT, LETTERS["m"])
        s.wait(100)
        s.tap(ESC)                         # in the menu of the restarted CP64
        log = self.run_app(s, timeout=60)
        self.assertIn("menu: 1 games", log)


class Disks(Base):
    def test_the_next_side_is_offered_and_saving_goes_there(self):
        self.disks("game side 1", "game side 2", "zzz")
        s = self.basic()
        self.insert_disk(s)                # nothing inserted yet: the first one
        self.insert_disk(s)                # then the next side
        s.type('save"here",8')
        s.wait(900)
        log = self.run_app(s, frames=s.at)
        inserted = [line.rsplit("/", 1)[1] for line in log.splitlines() if line.startswith("disk inserted")]
        self.assertEqual(inserted, ["game side 1.d64", "game side 2.d64"])
        self.assertEqual(files_on(self.games / "game side 2.d64"), ["HERE"])
        self.assertEqual(files_on(self.games / "game side 1.d64"), [])


class Joystick(Base):
    # The program saves only after the C64 has seen "up" and then "fire" on port 2.
    PROGRAM = ("10 wait 56320,1,1:wait 56320,16,16", '20 save"seen",8')

    def run_program(self, hold):
        self.disks("a")
        s = self.basic()
        self.insert_disk(s)
        for line in self.PROGRAM:
            s.type(line)
        s.type("run")
        s.wait(30)
        for code in hold:                  # held from here on
            s.down(code)
            s.wait(10)
        s.wait(900)
        self.run_app(s, frames=s.at)
        return files_on(self.games / "a.d64")

    def test_external_joystick_reaches_port_2(self):
        self.assertEqual(self.run_program((PAD_UP, PAD_FIRE)), ["SEEN"])

    def test_nothing_happens_without_the_joystick(self):
        self.assertEqual(self.run_program(()), [])

    def test_keys_type_while_a_joystick_is_plugged_in(self):
        self.disks("a")
        s = self.basic(with_stick=True)    # no Tab: f z x c and space must arrive as characters
        self.insert_disk(s)
        s.type('save"fzxc fzxc",8')
        s.wait(900)
        log = self.run_app(s, frames=s.at)
        self.assertIn("joystick plugged in, joystick keys off", log)
        self.assertEqual(files_on(self.games / "a.d64"), ["FZXC FZXC"])

    def test_port_is_remembered_per_game(self):
        self.disks("alpha", "bravo")
        first = Script()
        first.tap(ENTER)
        first.tap(ENTER, then=30)
        first.tap(ALT, LETTERS["j"])
        self.run_app(first, frames=60)
        self.assertEqual((self.system / "ports").read_text(), "1 alpha.d64\n")

        again = Script()
        again.tap(ENTER)
        again.tap(ENTER)
        self.assertIn("joystick port 1 (remembered for alpha.d64)", self.run_app(again, frames=40))

        other = Script()
        other.tap(ENTER)
        other.tap(DOWN)
        other.tap(ENTER)
        self.assertNotIn("remembered", self.run_app(other, frames=40))


class Logging(Base):
    def keys_in_log(self, keylog):
        self.disks("a")
        s = Script()
        s.tap(ENTER)
        s.tap(ESC)
        log = self.run_app(s, keylog=keylog, timeout=30)
        return any(line.startswith("key ") for line in log.splitlines())

    def test_keys_are_not_logged_by_default(self):
        self.assertFalse(self.keys_in_log(None))
        self.assertFalse(self.keys_in_log("0"))

    def test_keys_are_logged_on_request(self):
        self.assertTrue(self.keys_in_log("1"))


class LauncherWrapper(unittest.TestCase):
    """launcher/run-cp64.sh with a stand-in for the app and a throwaway home folder."""

    def setUp(self):
        folder = tempfile.mkdtemp(prefix="cp64-wrapper-")
        self.addCleanup(shutil.rmtree, folder)
        self.folder = Path(folder)
        (self.folder / "app" / "demo").mkdir(parents=True)
        shutil.copy(ROOT / "demo" / "Maze demo.prg", self.folder / "app" / "demo")
        (self.folder / "app" / "cp64").write_text("#!/bin/sh\nexit 0\n")
        (self.folder / "app" / "cp64").chmod(0o755)
        self.games = self.folder / "home" / "cp64" / "games"
        (self.folder / "home").mkdir()

    def start(self):
        env = dict(os.environ, HOME=str(self.folder / "home"), CP64_APP=str(self.folder / "app"),
                   XDG_RUNTIME_DIR=str(self.folder))
        subprocess.run(["sh", str(ROOT / "launcher" / "run-cp64.sh")], env=env, check=True, timeout=30)
        return sorted(p.name for p in self.games.iterdir())

    def test_demo_comes_once(self):
        self.assertEqual(self.start(), ["Maze demo.prg"])
        (self.games / "Maze demo.prg").unlink()
        self.assertEqual(self.start(), [])          # deleted stays deleted

    def test_own_games_are_left_alone(self):
        self.games.mkdir(parents=True)
        (self.games / "mine.d64").touch()
        self.assertEqual(self.start(), ["mine.d64"])


if __name__ == "__main__":
    unittest.main()
