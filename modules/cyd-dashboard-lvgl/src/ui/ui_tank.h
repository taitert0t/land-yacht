/**
 * ui_tank.h — reusable FRESH / GRAY tank level indicator.
 *
 * FRESH renders as a water DROPLET, GRAY as a "poo" pile (with the
 * happy/surprised/angry/neutral face easter egg). The silhouettes are
 * NOT built from LVGL corner-radius geometry (that came out jagged);
 * instead the animated fill is a plain rectangle and an anti-aliased
 * alpha MASK (see ui_tank_masks.c) sits in front of it — the smooth
 * shaped edge comes from the mask's sub-pixel coverage, not from
 * primitive radius math. Behavior is unchanged: bottom-up fill
 * proportional to pct, same colour thresholds, same face states.
 *
 * Shared between the MAIN grid's small FRESH/GRAY tiles and the
 * full-size WATER screen — same widget, different w/h. Masks are
 * generated at the exact draw size so they are smooth at both.
 */

#ifndef UI_TANK_H
#define UI_TANK_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_TANK_FRESH = 0,
    UI_TANK_GRAY  = 1,
} ui_tank_kind_t;

typedef struct {
    ui_tank_kind_t kind;
    lv_obj_t *outline;      /* w x h container; body/interior colour   */
    lv_obj_t *fill;         /* plain rect, bottom-aligned, animated     */
    lv_obj_t *plate_img;    /* A8 mask: cuts fill to the silhouette     */
    lv_obj_t *stroke_img;   /* A8 mask: anti-aliased outline ring       */
    /* The mask DESCRIPTORS + their pixel buffers are malloc'd (system
     * heap, NOT owned by LVGL). ui_tank_create registers a DELETE handler
     * on `outline` that frees these when the tank's screen is destroyed —
     * otherwise every WATER/MAIN visit would re-malloc tens of KB and leak
     * it. Each tank owns its own masks, so per-tank freeing is safe. */
    lv_image_dsc_t *plate_dsc;
    lv_image_dsc_t *stroke_dsc;
    int32_t inner_h;
    /* GRAY only: face state groups (happy/surprised/angry/neutral) */
    lv_obj_t *face_happy;
    lv_obj_t *face_surprised;
    lv_obj_t *face_angry;
    lv_obj_t *face_neutral;
} ui_tank_t;

void ui_tank_create(ui_tank_t *t, lv_obj_t *parent, ui_tank_kind_t kind,
                    int32_t w, int32_t h, const lv_font_t *face_font);

/* pct < 0 => empty/muted fill; -1 also selects the GRAY neutral face
 * (contract's "deliberate decision": unknown shows neutral, not happy). */
void ui_tank_update(ui_tank_t *t, float pct);

#ifdef __cplusplus
}
#endif

#endif /* UI_TANK_H */
