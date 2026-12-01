"""The parts that only exist on the CardputerZero: DRM output, evdev keyboard and USB joystick, the launcher wrapper.

    ./deploy.sh test          (runs this file as root on the device, against the installed CP64)

The keyboard is a pipe and the joystick a virtual one (uinput), so the launcher sees none of it. CP64 gets a
throwaway home folder: your games and settings are not touched. Close CP64 before running.
"""
import fcntl
import os
import pwd
import shutil
import struct
import subprocess
import sys
import tempfile
import time

APP = '/usr/share/APPLaunch/bin/cp64'
ESC, ENTER, ALT, D, M = 1, 28, 56, 32, 50
SET_EVBIT, SET_KEYBIT, SET_ABSBIT = 0x40045564, 0x40045565, 0x40045567
DEV_SETUP, ABS_SETUP, CREATE, DESTROY = 0x405c5503, 0x401c5504, 0x5501, 0x5502
EV_SYN, EV_KEY, EV_ABS, ABS_X, ABS_Y, BTN_A = 0, 1, 3, 0, 1, 0x130
failed = []


def check(what, good):
    print(('ok    ' if good else 'FAIL  ') + what)
    if not good:
        failed.append(what)


def event(fd, kind, code, value):
    os.write(fd, struct.pack('qqHHi', 0, 0, kind, code, value))


def create_pad():
    fd = os.open('/dev/uinput', os.O_WRONLY)
    fcntl.ioctl(fd, SET_EVBIT, EV_KEY)
    fcntl.ioctl(fd, SET_EVBIT, EV_ABS)
    fcntl.ioctl(fd, SET_KEYBIT, BTN_A)
    for axis in (ABS_X, ABS_Y):
        fcntl.ioctl(fd, SET_ABSBIT, axis)
        fcntl.ioctl(fd, ABS_SETUP, struct.pack('HH6i', axis, 0, 128, 0, 255, 0, 0, 0))
    fcntl.ioctl(fd, DEV_SETUP, struct.pack('4H80sI', 3, 0x1234, 0x5678, 1, b'CP64 test pad', 0))
    fcntl.ioctl(fd, CREATE)
    time.sleep(1)
    return fd


def remove_pad(fd):
    fcntl.ioctl(fd, DESTROY)
    os.close(fd)


def pad_send(fd, kind, code, value):
    event(fd, kind, code, value)
    event(fd, EV_SYN, 0, 0)
    time.sleep(0.3)


def fire(fd):
    pad_send(fd, EV_KEY, BTN_A, 1)
    pad_send(fd, EV_KEY, BTN_A, 0)


def tap(keyboard, *codes):
    for down, order in ((1, codes), (0, codes[::-1])):
        for code in order:
            event(keyboard, EV_KEY, code, down)
            time.sleep(0.1)


def shown_by():
    """Who owns the framebuffer that is on the panel right now."""
    out = subprocess.run('grep "allocated by" /sys/kernel/debug/dri/1/state', shell=True, capture_output=True, text=True)
    return out.stdout.split('=')[-1].strip()


def main():
    if os.geteuid():
        sys.exit('run as root')
    if not subprocess.run(['pgrep', '-x', 'cp64'], capture_output=True).returncode:
        sys.exit('CP64 is running: close it first')
    pi = pwd.getpwuid(1000)
    home = tempfile.mkdtemp(prefix='cp64-test-')
    games = home + '/cp64/games'
    os.makedirs(games)
    for name in ('game side 1', 'game side 2'):          # blank images are enough
        with open(f'{games}/{name}.d64', 'wb') as f:
            f.write(bytes(174848))
    subprocess.run(['chown', '-R', f'{pi.pw_name}:{pi.pw_name}', home], check=True)
    pipe = home + '.keys'
    os.mkfifo(pipe)
    os.chmod(pipe, 0o666)
    keyboard = os.open(pipe, os.O_RDWR)
    pad = create_pad()
    app = subprocess.Popen(['su', pi.pw_name, '-c',
                            f'env -u XDG_RUNTIME_DIR HOME={home} CP64_KEYBOARD={pipe} {APP}'])
    try:
        time.sleep(4)
        check('the panel shows CP64 (DRM)', shown_by() == 'cp64')
        fire(pad)                                         # help page
        time.sleep(1)
        fire(pad)                                         # start the first entry
        time.sleep(6)
        pad_send(pad, EV_ABS, ABS_X, 0)
        pad_send(pad, EV_ABS, ABS_X, 128)
        tap(keyboard, ALT, D)
        time.sleep(2)
        tap(keyboard, ENTER)                              # the offered disk: the next side
        time.sleep(2)
        remove_pad(pad)
        time.sleep(3)
        pad = create_pad()
        time.sleep(3)
        tap(keyboard, ALT, M)
        time.sleep(4)
        check('still the same process after returning to the menu', app.poll() is None)
        tap(keyboard, ESC)
        check('Esc in the menu ends CP64 cleanly', app.wait(timeout=15) == 0)
    finally:
        if app.poll() is None:
            subprocess.run(['pkill', '-x', 'cp64'])
            app.wait(timeout=15)
        remove_pad(pad)
        os.close(keyboard)
        os.unlink(pipe)
        shutil.rmtree(home)

    with open(f'/run/user/{pi.pw_uid}/cp64.log') as f:
        log = f.read()
    check('DRM output was used', 'display: DRM' in log)
    check('the virtual joystick was found', 'joystick: CP64 test pad' in log)
    check('with a joystick the keys are a keyboard', 'joystick plugged in, joystick keys off' in log)
    check('unplugging was noticed', 'joystick removed' in log)
    check('the next side went into the drive', 'disk inserted: ' + games + '/game side 2.d64' in log)
    check('Alt+M led back to the menu', log.count('menu: 2 games') >= 2)
    check('no keys in the log', not any(line.startswith('key ') for line in log.splitlines()))
    check('the panel is back with the launcher', shown_by() == '[fbcon]')
    if failed:
        print(log)
        sys.exit(f'{len(failed)} check(s) failed')
    print('all checks passed')


main()
