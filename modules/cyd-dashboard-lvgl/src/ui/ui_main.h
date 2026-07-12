/**
 * ui_main.h — SCREEN_MAIN, the tile-grid home screen (contract §1.A).
 */

#ifndef UI_MAIN_H
#define UI_MAIN_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *ui_main_create(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif

#endif /* UI_MAIN_H */
