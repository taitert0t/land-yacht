/**
 * ui_history.h — SCREEN_HISTORY: TEMP HISTORY line-chart drill-down
 * (logging-design.md §6 query protocol; reached by tapping the MAIN
 * screen's TEMP tile).
 */

#ifndef UI_HISTORY_H
#define UI_HISTORY_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *ui_history_create(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif

#endif /* UI_HISTORY_H */
