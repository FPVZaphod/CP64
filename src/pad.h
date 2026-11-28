/* USB joysticks and gamepads through evdev (see pad.c, Linux only). */
#ifndef PAD_H
#define PAD_H

/* PAD_* bits held right now, all connected sticks together, and PAD_PRESENT if there is one; never waits. */
unsigned pad_poll(void);

#endif
