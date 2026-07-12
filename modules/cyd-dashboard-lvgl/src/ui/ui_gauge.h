/**
 * ui_gauge.h — reusable semicircle fuel gauge (contract §1.A.3).
 *
 * Built on LVGL's lv_arc widget (bg angles 180->360) instead of the
 * legacy per-pixel scanline arc — that per-pixel technique was the
 * primary flicker source (contract §4.3). The arc's own knob is
 * styled as the "needle": LVGL always positions it exactly at the
 * current value's angle, so it inherently satisfies the "needle tip
 * lies on the fill arc's leading edge" parity check without any
 * separate needle-line geometry.
 *
 * Shared between the MAIN grid's small DIESEL tile and the full-size
 * FUEL screen gauge — same widget, different `size_px`.
 */

#ifndef UI_GAUGE_H
#define UI_GAUGE_H

#include "lvgl.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    lv_obj_t *arc;
    lv_obj_t *pct_label;
    lv_obj_t *e_label;
    lv_obj_t *f_label;
    lv_obj_t *banner;
    lv_obj_t *banner_label;
    uint32_t (*color_fn)(float);   /* arc/readout color law. Default colorForFuelPct
                                    * (low=red). GRAY tank sets colorForGrayPct so red
                                    * means FULL/needs-dumping (inverted). */
} ui_gauge_t;

/* Creates the gauge as children of `parent`, top-aligned, occupying
 * a size_px x size_px square (only the top half is visually filled —
 * that's the point of a semicircle gauge). pct_font sized for the
 * "NN%" readout, ef_font for the small "E"/"F" end labels. */
void ui_gauge_create(ui_gauge_t *g, lv_obj_t *parent, int32_t size_px,
                     const lv_font_t *pct_font, const lv_font_t *ef_font);

/* pct < 0 => "--" / muted. filling => shows the green FILLING banner. */
void ui_gauge_update(ui_gauge_t *g, float pct, bool filling);

/* Override the arc/readout color law (default colorForFuelPct, low=red).
 * The GRAY water tank passes colorForGrayPct so red means FULL. NULL restores
 * the default. */
void ui_gauge_set_color_fn(ui_gauge_t *g, uint32_t (*fn)(float));

#ifdef __cplusplus
}
#endif

#endif /* UI_GAUGE_H */
