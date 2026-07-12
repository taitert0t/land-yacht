/**
 * ui_scale.h — screen-size table for the LandYacht dashboard.
 *
 * Two hardware targets share one UI codebase:
 *   UI_SIZE_SMALL  320x240  — CYD (ESP32 + ILI9341)
 *   UI_SIZE_LARGE  800x480  — future ESP32-S3 RGB panel
 *
 * RULE: all layout code (grid cells, paddings, radii, font tiers)
 * MUST go through ui_scale() — never hardcode pixel values in
 * screens. If a metric you need is missing, add it to the table.
 *
 * Selection:
 *   - sim:    ./program --size small|large  (main_sim.c calls
 *             ui_scale_select() before building any UI)
 *   - device: build flag / boot code picks the entry for the panel.
 */

#ifndef UI_SCALE_H
#define UI_SCALE_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    UI_SIZE_SMALL = 0,   /* 320x240 — CYD */
    UI_SIZE_LARGE = 1,   /* 800x480 — future S3 panel */
} ui_size_t;

typedef struct {
    const char *name;          /* "small" / "large" */
    int32_t hor_res;           /* display width  in px */
    int32_t ver_res;           /* display height in px */

    /* layout metrics */
    int32_t pad_screen;        /* outer margin around screen content */
    int32_t pad_tile;          /* inner padding of a tile/card */
    int32_t gap;               /* gutter between grid cells */
    int32_t radius;            /* corner radius for tiles/cards */
    int32_t header_h;          /* height of the title/status bar */

    /* home-screen grid shape */
    int32_t grid_cols;
    int32_t grid_rows;

    /* MAIN grid bands (contract §1.A) — proportional to the legacy
     * 320x240 canvas (status 18px / alert 14px / mode-bar 18px of
     * 240 total). Tile area between alert bar and mode bar splits
     * 60/40 top/bottom row, computed at runtime from measured height. */
    int32_t status_bar_h;
    int32_t alert_bar_h;
    int32_t modebar_h;
    int32_t footer_h;          /* LEVEL screen status footer */

    /* font tiers (see lv_conf.h for the enabled set) */
    const lv_font_t *font_title;   /* screen titles / header */
    const lv_font_t *font_value;   /* big tile values */
    const lv_font_t *font_label;   /* small captions / units */
    const lv_font_t *font_small;   /* dense rows (TEMP / SYSTEM tiles) */
} ui_scale_t;

/* Pick the active size. Call ONCE, before creating any UI. */
void ui_scale_select(ui_size_t size);

/* The active scale table entry (defaults to UI_SIZE_SMALL). */
const ui_scale_t *ui_scale(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_SCALE_H */
