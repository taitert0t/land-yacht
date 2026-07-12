/**
 * ui_system.h — SCREEN_SYSTEM (new screen): the 8 node rows large,
 * plus the dashboard's own IP/RSSI/uptime.
 */

#ifndef UI_SYSTEM_H
#define UI_SYSTEM_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *ui_system_create(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif

#endif /* UI_SYSTEM_H */
