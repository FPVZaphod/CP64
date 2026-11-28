/* Direct DRM/KMS output to the CardputerZero LCD (see drm_lcd.c). */
#ifndef DRM_LCD_H
#define DRM_LCD_H

#include <stdint.h>

int  drm_lcd_open(void);                       /* 0 = ok; otherwise use the framebuffer */
void drm_lcd_present(const uint16_t *rgb565);  /* SCREEN_W * SCREEN_H, returns at once */
void drm_lcd_close(void);

#endif
