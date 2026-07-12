/**
 * ui_level.h — SCREEN_LEVEL, faithful port of contract §1.B.
 */

#ifndef UI_LEVEL_H
#define UI_LEVEL_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *ui_level_create(lv_obj_t *screen);

/* Opens the modal calibration dialog (no-op if already open). Only valid
 * while SCREEN_LEVEL is the active screen — normally driven by the
 * CALIBRATE button; also called directly by the sim's screenshot hook
 * (--screen calibrate) since the static harness can't tap buttons. */
void ui_level_show_calibrate(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_LEVEL_H */
