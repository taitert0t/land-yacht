/**
 * ui_water.c — SCREEN_WATER (new; promotes FRESH+GRAY tiles per
 * contract §0). Percent history is explicitly out of scope.
 */

#include "ui_water.h"
#include "ui_scale.h"
#include "ui_theme.h"
#include "ui_tank.h"
#include "ui_nav.h"
#include "../data/data_store.h"

#include <stdio.h>
#include <stdint.h>

static lv_obj_t *s_screen;
static ui_tank_t s_fresh, s_gray;
static lv_obj_t *s_fresh_label, *s_gray_label;
static lv_obj_t *s_stale_tag;

static void back_cb(lv_event_t *e) { LV_UNUSED(e); ui_nav_go(UI_SCREEN_MAIN); }

/* Tap the tank silhouette -> its detail screen. Target id is carried in
 * the event user_data so both tanks share one callback (no per-tank
 * statics). Children (fill + A8 masks) bubble their events up to the
 * outline so a tap anywhere on the shape navigates. */
static void tank_tap_cb(lv_event_t *e)
{
    ui_screen_id_t target = (ui_screen_id_t)(intptr_t)lv_event_get_user_data(e);
    ui_nav_go(target);
}

static lv_obj_t *build_header(lv_obj_t *parent)
{
    const ui_scale_t *sc = ui_scale();
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, sc->hor_res, sc->status_bar_h);
    lv_obj_align(bar, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(bar, ui_c(C_SURFACE), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(bar, ui_c(C_BORDER), 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_pad_hor(bar, sc->pad_tile, 0);

    lv_obj_t *title = lv_label_create(bar);
    lv_label_set_text(title, "WATER");
    lv_obj_set_style_text_color(title, ui_c(C_WHITE), 0);
    lv_obj_set_style_text_font(title, sc->font_label, 0);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *back = lv_obj_create(bar);
    lv_obj_remove_style_all(back);
    lv_obj_set_style_bg_color(back, ui_c(C_DIM), 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(back, 4, 0);
    lv_obj_set_size(back, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(back, 8, 0);
    lv_obj_set_style_pad_ver(back, 2, 0);
    lv_obj_align(back, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, "< BACK");
    lv_obj_set_style_text_color(bl, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(bl, sc->font_label, 0);

    s_stale_tag = lv_label_create(bar);
    lv_label_set_text(s_stale_tag, "STALE");
    lv_obj_set_style_text_color(s_stale_tag, ui_c(C_RED), 0);
    lv_obj_align(s_stale_tag, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);

    return bar;
}

static lv_obj_t *build_column(lv_obj_t *parent, const char *name, ui_tank_t *tank,
                              ui_tank_kind_t kind, int32_t x, int32_t col_w,
                              int32_t tank_w, ui_screen_id_t target)
{
    const ui_scale_t *sc = ui_scale();

    lv_obj_t *lab = lv_label_create(parent);
    lv_label_set_text(lab, name);
    lv_obj_set_style_text_font(lab, sc->font_title, 0);
    lv_obj_set_style_text_color(lab, ui_c(C_MUTED), 0);
    lv_obj_set_pos(lab, x, sc->status_bar_h + sc->pad_screen);

    int32_t tank_h = (int32_t)(sc->ver_res * 0.55f);
    /* font_value (bigger) so the rotated emoticon face isn't cramped/smooshed */
    ui_tank_create(tank, parent, kind, tank_w, tank_h, sc->font_value);
    lv_obj_set_pos(tank->outline, x + (col_w - tank_w) / 2, sc->status_bar_h + sc->pad_screen + sc->font_title->line_height + 8);

    /* Make the whole silhouette tap-to-detail. The outline is the tank
     * root; its children (fill + A8 masks) bubble events up so a tap
     * anywhere on the shape reaches the outline's CLICKED handler. */
    lv_obj_add_flag(tank->outline, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(tank->outline, tank_tap_cb, LV_EVENT_CLICKED, (void *)(intptr_t)target);
    if(tank->fill)       lv_obj_add_flag(tank->fill, LV_OBJ_FLAG_EVENT_BUBBLE);
    if(tank->plate_img)  lv_obj_add_flag(tank->plate_img, LV_OBJ_FLAG_EVENT_BUBBLE);
    if(tank->stroke_img) lv_obj_add_flag(tank->stroke_img, LV_OBJ_FLAG_EVENT_BUBBLE);

    lv_obj_t *pct = lv_label_create(parent);
    lv_label_set_text(pct, "--");
    lv_obj_set_style_text_font(pct, sc->font_value, 0);
    lv_obj_set_pos(pct, x, sc->status_bar_h + sc->pad_screen + sc->font_title->line_height + 8 + tank_h + 8);
    lv_obj_set_style_text_align(pct, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(pct, col_w);

    return pct;
}

/* Unconditional refresh while active — see the refresh-strategy note
 * in ui_main.c (dirty bits are not consumed by screens). */
static void refresh_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if(lv_screen_active() != s_screen) return;

    dashboard_values_t *v = data_store();
    ui_tank_update(&s_fresh, v->fresh_pct);
    ui_tank_update(&s_gray, v->gray_pct);

    char buf[8];
    if(v->fresh_pct < 0) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%d%%", (int)v->fresh_pct);
    lv_label_set_text(s_fresh_label, buf);
    lv_obj_set_style_text_color(s_fresh_label, ui_c(colorForFreshPct(v->fresh_pct)), 0);

    if(v->gray_pct < 0) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%d%%", (int)v->gray_pct);
    lv_label_set_text(s_gray_label, buf);
    lv_obj_set_style_text_color(s_gray_label, ui_c(colorForGrayPct(v->gray_pct)), 0);

    bool stale = !v->nodes[DS_NODE_WATER].online;
    if(stale) lv_obj_remove_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);
}

/* Destroy-on-leave: free the (non-child) refresh timer and drop the stale
 * s_screen pointer. The two tanks' A8 masks are freed by ui_tank's own
 * DELETE handler. */
static void ui_water_on_delete(lv_event_t *e)
{
    lv_timer_delete((lv_timer_t *)lv_event_get_user_data(e));
    s_screen = NULL;
}

lv_obj_t *ui_water_create(lv_obj_t *screen)
{
    const ui_scale_t *sc = ui_scale();
    s_screen = screen;

    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, sc->hor_res, sc->ver_res);
    lv_obj_set_style_bg_color(screen, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_header(screen);

    /* Asymmetric columns: the poo needs more horizontal room for its
     * wide flat base, so GRAY gets a wider column (and a wider tank)
     * than the droplet. Both still tile the full width cleanly. */
    int32_t fresh_col_w = (int32_t)(sc->hor_res * 0.44f);
    int32_t gray_col_w  = sc->hor_res - fresh_col_w;
    int32_t fresh_tank_w = (int32_t)(fresh_col_w * 0.62f);
    int32_t gray_tank_w  = (int32_t)(gray_col_w * 0.62f);
    s_fresh_label = build_column(screen, "FRESH", &s_fresh, UI_TANK_FRESH,
                                 0, fresh_col_w, fresh_tank_w, UI_SCREEN_FRESH);
    s_gray_label  = build_column(screen, "GRAY", &s_gray, UI_TANK_GRAY,
                                 fresh_col_w, gray_col_w, gray_tank_w, UI_SCREEN_GRAY);

    lv_timer_t *timer = lv_timer_create(refresh_cb, 100, NULL);
    lv_obj_add_event_cb(screen, ui_water_on_delete, LV_EVENT_DELETE, timer);
    data_store_mark_dirty(DS_DIRTY_WATER);

    return screen;
}
