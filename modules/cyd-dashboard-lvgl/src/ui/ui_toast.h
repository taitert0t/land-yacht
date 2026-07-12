/**
 * ui_toast.h — tiny floating acknowledgement banner.
 *
 * Used for actions that legacy only logged to Serial with no visual
 * feedback (contract flags this explicitly for REBOOT and for the
 * mode-bar SOON buttons): shows `text` centered near the bottom of
 * `screen` for ~1.2s, then auto-hides.
 */

#ifndef UI_TOAST_H
#define UI_TOAST_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_toast_show(lv_obj_t *screen, const char *text, uint32_t color);

#ifdef __cplusplus
}
#endif

#endif /* UI_TOAST_H */
