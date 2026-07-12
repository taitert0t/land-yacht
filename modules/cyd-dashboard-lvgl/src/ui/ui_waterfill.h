/**
 * ui_waterfill.h — SCREEN_FRESH / SCREEN_GRAY detail screens.
 *
 * Mirrors SCREEN_FUEL (arc gauge + mode button + refresh) for the
 * two water tanks. Reached by tapping the FRESH droplet / GRAY poo
 * on the WATER overview screen. Both creators share one internal
 * builder; only ONE of these screens is ever alive (destroy-on-leave),
 * so file-static state is safe.
 */

#ifndef UI_WATERFILL_H
#define UI_WATERFILL_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *ui_fresh_create(lv_obj_t *screen);
lv_obj_t *ui_gray_create(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif

#endif /* UI_WATERFILL_H */
