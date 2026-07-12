/**
 * ui_battery.h — SCREEN_BATTERY (new screen, first real consumer of
 * the JK BMS topics; contract §4 bug #2 — legacy BATTERY tile was
 * entirely fake/unfed, this replaces that with real data).
 */

#ifndef UI_BATTERY_H
#define UI_BATTERY_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *ui_battery_create(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif

#endif /* UI_BATTERY_H */
