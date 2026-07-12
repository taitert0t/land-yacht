/**
 * ui_tank_masks.h — anti-aliased silhouette mask generator for the
 * FRESH (water droplet) and GRAY (poo) tanks.
 *
 * The tank fill is a plain LVGL rectangle. The smooth silhouette edge
 * does NOT come from LVGL corner-radius geometry (which came out
 * jagged in the legacy attempt); instead it comes from anti-aliased
 * alpha masks generated here by evaluating a signed-distance function
 * and reading sub-pixel coverage from it:
 *
 *   - "plate"  : an A8 image, OPAQUE (recolored to the screen bg)
 *                everywhere OUTSIDE the silhouette and TRANSPARENT
 *                inside. Laid OVER the fill it cuts the fill rect down
 *                to the smooth shape ("outline as mask, fill behind").
 *   - "stroke" : an A8 image whose alpha is a thin anti-aliased ring
 *                hugging the silhouette edge, recolored to an outline
 *                tint so the empty part of the shape is always visible.
 *
 * Both are generated at the exact w x h the tank is drawn at, so they
 * are smooth at BOTH the small (CYD) and large (panel) sizes — nothing
 * is upscaled/blurred. Buffers are A8 (1 byte/px) and generated at
 * runtime (no giant flash arrays).
 */

#ifndef UI_TANK_MASKS_H
#define UI_TANK_MASKS_H

#include "lvgl.h"
#include "ui_tank.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Generates the plate + stroke A8 masks for `kind` at `w`x`h`.
 * On success *plate_out / *stroke_out receive malloc'd descriptors
 * (LVGL heap) that the caller keeps alive for the widget's lifetime. */
void ui_tank_masks_build(ui_tank_kind_t kind, int32_t w, int32_t h,
                         lv_image_dsc_t **plate_out,
                         lv_image_dsc_t **stroke_out);

#ifdef __cplusplus
}
#endif

#endif /* UI_TANK_MASKS_H */
