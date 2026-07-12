/**
 * ui_fuel.h — SCREEN_FUEL (new screen, promotes the DIESEL tile per
 * contract §0/§2.3): large gauge, FILL MODE toggle, REFRESH.
 */

#ifndef UI_FUEL_H
#define UI_FUEL_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

lv_obj_t *ui_fuel_create(lv_obj_t *screen);

#ifdef __cplusplus
}
#endif

#endif /* UI_FUEL_H */
