// Home menu, settings and about screens (portrait, our own layout).
#pragma once

#include <stdint.h>

typedef enum { MENU_HOME, MENU_SETTINGS, MENU_ABOUT } menu_screen_t;

typedef enum {
    MENU_NONE,
    MENU_GO_LIVE,
    MENU_GO_PAN,
    MENU_GO_FIND,
    MENU_GO_SIGNALS,
    MENU_DO_ORIENT,     // portrait <-> landscape
    MENU_DO_FLIP,
    MENU_DO_CALIBRATE,
} menu_action_t;

// Draws a screen from scratch. find_khz is shown on the Find tile.
void menu_show(menu_screen_t screen, int32_t find_khz);
menu_screen_t menu_screen(void);
// A tap at screen (x, y): handles setting toggles and screen changes itself,
// and returns what the scanner must do.
menu_action_t menu_tap(int x, int y);
// Refreshes live figures (About: uptime and memory), at most once a second.
void menu_tick(void);
