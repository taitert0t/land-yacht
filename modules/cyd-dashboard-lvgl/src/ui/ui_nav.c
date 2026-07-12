#include "ui_nav.h"
#include "ui_main.h"
#include "ui_level.h"
#include "ui_fuel.h"
#include "ui_water.h"
#include "ui_waterfill.h"
#include "ui_battery.h"
#include "ui_system.h"
#include "ui_history.h"

#include <string.h>

static lv_obj_t *screens[UI_SCREEN_COUNT];
static ui_screen_id_t s_active = UI_SCREEN_COUNT;   /* none loaded yet */

typedef lv_obj_t *(*ui_create_fn)(lv_obj_t *);
static const ui_create_fn creators[UI_SCREEN_COUNT] = {
    [UI_SCREEN_MAIN]    = ui_main_create,
    [UI_SCREEN_LEVEL]   = ui_level_create,
    [UI_SCREEN_FUEL]    = ui_fuel_create,
    [UI_SCREEN_WATER]   = ui_water_create,
    [UI_SCREEN_BATTERY] = ui_battery_create,
    [UI_SCREEN_SYSTEM]  = ui_system_create,
    [UI_SCREEN_FRESH]   = ui_fresh_create,
    [UI_SCREEN_GRAY]    = ui_gray_create,
    [UI_SCREEN_HISTORY] = ui_history_create,
};

/* DESTROY-ON-LEAVE: only ONE screen is ever alive. On the ESP32 (~200KB
 * heap, no PSRAM) keeping every visited screen accumulated their objects
 * plus the draw-layer buffers their content forces (rotated faces, A8 tank
 * masks) until the renderer could no longer allocate draw buffers and the
 * display froze. So navigating now BUILDS the target fresh and DELETES the
 * screen we came from (freeing every object, timer, and mask it owned).
 * Each screen frees its own lv_timer on LV_EVENT_DELETE, and each ui_tank
 * frees its malloc'd A8 masks the same way — so a full delete reclaims
 * everything. Net: at most the active screen is alive (plus a momentary
 * two during the switch). The sim (huge heap) behaves identically. */

void ui_nav_init(void)
{
    screens[UI_SCREEN_MAIN] = creators[UI_SCREEN_MAIN](lv_obj_create(NULL));
    lv_screen_load(screens[UI_SCREEN_MAIN]);
    s_active = UI_SCREEN_MAIN;
}

void ui_nav_go(ui_screen_id_t id)
{
    if(id < 0 || id >= UI_SCREEN_COUNT) return;
    if(id == s_active) return;                 /* already here, no-op */

    ui_screen_id_t prev = s_active;

    /* Build + show the target FIRST — you cannot delete the active screen,
     * so it must stop being active before we free it. */
    screens[id] = creators[id](lv_obj_create(NULL));
    lv_screen_load(screens[id]);
    s_active = id;

    /* Now free the screen we left (fires its DELETE handlers: timer + masks). */
    if(prev >= 0 && prev < UI_SCREEN_COUNT && screens[prev] != NULL) {
        lv_obj_t *old = screens[prev];
        screens[prev] = NULL;
        lv_obj_delete(old);
    }
}

lv_obj_t *ui_nav_screen(ui_screen_id_t id)   /* only the active screen is non-NULL */
{
    if(id < 0 || id >= UI_SCREEN_COUNT) return NULL;
    return screens[id];
}

bool ui_nav_parse_name(const char *name, ui_screen_id_t *out)
{
    if(strcmp(name, "main") == 0 || strcmp(name, "modebar") == 0) { *out = UI_SCREEN_MAIN; return true; }
    if(strcmp(name, "level") == 0)   { *out = UI_SCREEN_LEVEL;   return true; }
    if(strcmp(name, "fuel") == 0)    { *out = UI_SCREEN_FUEL;    return true; }
    if(strcmp(name, "water") == 0)   { *out = UI_SCREEN_WATER;   return true; }
    if(strcmp(name, "battery") == 0) { *out = UI_SCREEN_BATTERY; return true; }
    if(strcmp(name, "system") == 0)  { *out = UI_SCREEN_SYSTEM;  return true; }
    if(strcmp(name, "fresh") == 0)   { *out = UI_SCREEN_FRESH;   return true; }
    if(strcmp(name, "gray") == 0)    { *out = UI_SCREEN_GRAY;    return true; }
    if(strcmp(name, "history") == 0) { *out = UI_SCREEN_HISTORY; return true; }
    return false;
}
