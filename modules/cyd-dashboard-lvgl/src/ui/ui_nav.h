/**
 * ui_nav.h — simple screen registry / navigation.
 *
 * Creates all six screens up front (each on its own lv_obj_t root),
 * then swaps the active LVGL screen with lv_screen_load(). Screens
 * navigate via ui_nav_go() from tap callbacks (tile taps on MAIN,
 * "< BACK" on every detail screen, mode-bar LEVEL button).
 */

#ifndef UI_NAV_H
#define UI_NAV_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_SCREEN_MAIN = 0,
    UI_SCREEN_LEVEL,
    UI_SCREEN_FUEL,
    UI_SCREEN_WATER,
    UI_SCREEN_BATTERY,
    UI_SCREEN_SYSTEM,
    UI_SCREEN_FRESH,
    UI_SCREEN_GRAY,
    UI_SCREEN_HISTORY,
    UI_SCREEN_COUNT
} ui_screen_id_t;

void ui_nav_init(void);
void ui_nav_go(ui_screen_id_t id);
lv_obj_t *ui_nav_screen(ui_screen_id_t id);

/* Parses a --screen NAME argument (main/level/fuel/water/battery/system/
 * fresh/gray/history, plus "modebar" as an alias for main, since the
 * mode-bar SOON buttons live on the MAIN screen rather than a dedicated
 * screen). Returns true and writes *out on match. */
bool ui_nav_parse_name(const char *name, ui_screen_id_t *out);

#ifdef __cplusplus
}
#endif

#endif /* UI_NAV_H */
