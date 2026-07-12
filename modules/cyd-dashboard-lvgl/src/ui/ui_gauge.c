#include "ui_gauge.h"
#include "ui_theme.h"

#include <stdio.h>

void ui_gauge_create(ui_gauge_t *g, lv_obj_t *parent, int32_t size_px,
                     const lv_font_t *pct_font, const lv_font_t *ef_font)
{
    int32_t w = size_px > 16 ? size_px - 8 : size_px;

    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_set_size(arc, w, w);
    lv_arc_set_bg_angles(arc, 180, 360);
    lv_arc_set_rotation(arc, 0);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_value(arc, 0);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);

    int32_t line_w = w / 11;
    if(line_w < 2) line_w = 2;
    lv_obj_set_style_arc_color(arc, ui_c(C_DIM), LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, line_w, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, ui_c(C_MUTED), LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(arc, line_w, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(arc, ui_c(C_MUTED), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(arc, LV_OPA_COVER, LV_PART_KNOB);
    int32_t knob = w / 8;
    if(knob < 5) knob = 5;
    lv_obj_set_style_pad_all(arc, knob / 2, LV_PART_KNOB);
    lv_obj_align(arc, LV_ALIGN_TOP_MID, 0, 0);
    g->arc = arc;

    int32_t mid_y = w / 2;

    lv_obj_t *e = lv_label_create(parent);
    lv_label_set_text(e, "E");
    lv_obj_set_style_text_font(e, ef_font, 0);
    lv_obj_set_style_text_color(e, ui_c(C_MUTED), 0);
    lv_obj_align(e, LV_ALIGN_TOP_LEFT, 0, mid_y - 4);
    g->e_label = e;

    lv_obj_t *f = lv_label_create(parent);
    lv_label_set_text(f, "F");
    lv_obj_set_style_text_font(f, ef_font, 0);
    lv_obj_set_style_text_color(f, ui_c(C_MUTED), 0);
    lv_obj_align(f, LV_ALIGN_TOP_RIGHT, 0, mid_y - 4);
    g->f_label = f;

    lv_obj_t *pct = lv_label_create(parent);
    lv_label_set_text(pct, "--");
    lv_obj_set_style_text_font(pct, pct_font, 0);
    lv_obj_set_style_text_color(pct, ui_c(C_MUTED), 0);
    lv_obj_align(pct, LV_ALIGN_TOP_MID, 0, mid_y + 4);
    g->pct_label = pct;

    lv_obj_t *banner = lv_obj_create(parent);
    lv_obj_remove_style_all(banner);
    lv_obj_set_style_bg_color(banner, ui_c(C_GREEN), 0);
    lv_obj_set_style_bg_opa(banner, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(banner, 4, 0);
    lv_obj_set_size(banner, w, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(banner, 2, 0);
    lv_obj_align(banner, LV_ALIGN_TOP_MID, 0, mid_y + 4 + (pct_font->line_height) + 4);
    lv_obj_add_flag(banner, LV_OBJ_FLAG_HIDDEN);
    g->banner = banner;

    lv_obj_t *blabel = lv_label_create(banner);
    lv_label_set_text(blabel, "FILLING");
    lv_obj_set_style_text_color(blabel, ui_c(C_BG), 0);
    lv_obj_center(blabel);
    g->banner_label = blabel;

    g->color_fn = colorForFuelPct;   /* low=red default; gray overrides */
}

void ui_gauge_set_color_fn(ui_gauge_t *g, uint32_t (*fn)(float))
{
    g->color_fn = fn ? fn : colorForFuelPct;
}

void ui_gauge_update(ui_gauge_t *g, float pct, bool filling)
{
    int32_t v = (int32_t)(pct < 0 ? 0 : (pct > 100 ? 100 : pct));
    lv_arc_set_value(g->arc, v);

    uint32_t col = g->color_fn(pct);
    lv_obj_set_style_arc_color(g->arc, ui_c(col), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g->arc, ui_c(col), LV_PART_KNOB);

    char buf[8];
    if(pct < 0) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%d%%", (int)pct);
    lv_label_set_text(g->pct_label, buf);
    lv_obj_set_style_text_color(g->pct_label, ui_c(col), 0);

    if(filling) lv_obj_remove_flag(g->banner, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g->banner, LV_OBJ_FLAG_HIDDEN);
}
