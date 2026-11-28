/* The game and disk menus: they list the files of one folder (see menu.c). plat_init() must have run. */
#ifndef MENU_H
#define MENU_H

#include <stddef.h>

/* Finds "autostart.<known extension>" in the folder. 1 = found, its path is in path. */
int menu_autostart(const char *dir, char *path, size_t size);

/* Shows the menu until a choice is made. 1 = start path ("" = plain C64), 0 = leave CP64.
 * last_file remembers the selection between calls; stop() ends the menu from outside. */
int menu_run(const char *dir, const char *last_file, char *path, size_t size, int (*stop)(void));

/* Picks a disk image of the folder for the running game; current = path of the inserted one ("" = none).
 * 1 = insert path, 0 = leave the drive as it is. */
int menu_disk(const char *dir, const char *current, char *path, size_t size, int (*stop)(void));

/* 1 if the file is a disk image by its name. */
int menu_is_disk(const char *path);

/* The help page, until a key is pressed or, if seconds is not 0, that time has passed. */
void menu_help(int seconds, int (*stop)(void));

/* "Loading ..." screen for a game path (NULL or "" = plain C64). */
void menu_loading(const char *path);

#endif
