/**
 * ui_fuel.c — SCREEN_FUEL (new; contract §2.3 wires the previously
 * receive-only fill_start/fill_stop/fuel_request commands to a UI
 * for the first time).
 */

#include "ui_fuel.h"
#include "ui_scale.h"
#include "ui_theme.h"
#include "ui_toast.h"
#include "ui_gauge.h"
#include "ui_nav.h"
#include "../data/data_store.h"

#include <stdio.h>

static lv_obj_t *s_screen;
static ui_gauge_t s_gauge;
static lv_obj_t *s_fill_btn, *s_fill_label;
static lv_obj_t *s_stale_tag;

static void back_cb(lv_event_t *e) { LV_UNUSED(e); ui_nav_go(UI_SCREEN_MAIN); }

static void fill_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    dashboard_values_t *v = data_store();
    bool now_filling = !v->fuel_filling;
    const data_store_commands_t *cmd = data_store_commands();
    if(cmd->fuel_command) cmd->fuel_command(now_filling ? "fill_start" : "fill_stop");
    ui_toast_show(s_screen, now_filling ? "FILL MODE ON" : "FILL MODE OFF", C_GREEN);
}

static void request_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    const data_store_commands_t *cmd = data_store_commands();
    if(cmd->fuel_request) cmd->fuel_request();
    ui_toast_show(s_screen, "REFRESH REQUESTED", C_BLUE);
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
    lv_label_set_text(title, "FUEL");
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

/* One muted filled rounded-rect primitive (a child of `parent`, so LVGL
 * frees it automatically with the screen — no mask/lifecycle needed). */
static lv_obj_t *pump_rect(lv_obj_t *parent, int32_t x, int32_t y,
                           int32_t w, int32_t h, int32_t r, uint32_t col)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_style_bg_color(o, ui_c(col), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

/* Small delineating gas-pump silhouette, built from plain primitives (body +
 * base + display cutout + nozzle/hose) in one muted colour. Matches the
 * FRESH/GRAY icons' size, colour and anchor so the three read as a set.
 * y_top is the IDENTICAL anchor the water screens use. */
static void build_pump_icon(lv_obj_t *screen, int32_t y_top)
{
    const ui_scale_t *sc = ui_scale();
    int32_t H = (int32_t)(sc->ver_res * 0.13f);   /* ~31px on small */
    if(H < 24) H = 24;
#define S(v) ((int32_t)((v) * H / 34))
    int32_t W = S(28);

    lv_obj_t *box = lv_obj_create(screen);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, W, H);
    /* Top-right corner, just below the header, hugging the right edge — clear
     * of BACK (in the header), the centred gauge, E/F/%, STALE and buttons. */
    lv_obj_align(box, LV_ALIGN_TOP_RIGHT, -sc->pad_screen, y_top);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);

    uint32_t col = C_MUTED;
    /* base plinth (wider foot) */
    pump_rect(box, S(1),  S(30), S(20), S(4),  S(1), col);
    /* pump body */
    pump_rect(box, S(3),  S(1),  S(15), S(31), S(3), col);
    /* display window (bg cutout near the top of the body) */
    pump_rect(box, S(6),  S(5),  S(9),  S(6),  S(1), C_BG);
    /* nozzle/hose: elbow off the body top-right, hose down the right side,
     * and the spout tip pointing back in */
    pump_rect(box, S(15), S(3),  S(9),  S(3),  S(1), col);   /* top elbow  */
    pump_rect(box, S(21), S(3),  S(3),  S(17), S(1), col);   /* hose down  */
    pump_rect(box, S(18), S(18), S(6),  S(3),  S(1), col);   /* spout tip  */
#undef S
}

static lv_obj_t *build_button(lv_obj_t *parent, const char *text, int32_t w, int32_t h)
{
    const ui_scale_t *sc = ui_scale();
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, ui_c(C_DIM), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, sc->radius, 0);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, sc->font_label, 0);
    lv_obj_set_style_text_color(l, ui_c(C_MUTED), 0);
    lv_obj_center(l);
    lv_obj_set_user_data(btn, l);
    return btn;
}

/* Unconditional refresh while active — see the refresh-strategy note
 * in ui_main.c (dirty bits are not consumed by screens). */
static void refresh_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if(lv_screen_active() != s_screen) return;

    dashboard_values_t *v = data_store();
    ui_gauge_update(&s_gauge, v->fuel_pct, v->fuel_filling);

    lv_label_set_text(s_fill_label, v->fuel_filling ? "FILL MODE: ON" : "FILL MODE: OFF");
    lv_obj_set_style_text_color(s_fill_label, ui_c(v->fuel_filling ? C_GREEN : C_MUTED), 0);

    bool stale = !v->nodes[DS_NODE_FUEL].online;
    if(stale) lv_obj_remove_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);
}

/* Destroy-on-leave: free the (non-child) refresh timer and drop s_screen. */
static void ui_fuel_on_delete(lv_event_t *e)
{
    lv_timer_delete((lv_timer_t *)lv_event_get_user_data(e));
    s_screen = NULL;
}

lv_obj_t *ui_fuel_create(lv_obj_t *screen)
{
    const ui_scale_t *sc = ui_scale();
    s_screen = screen;

    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, sc->hor_res, sc->ver_res);
    lv_obj_set_style_bg_color(screen, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_header(screen);

    /* gauge holder positioned below the header so ui_gauge's internal
     * TOP_MID/TOP_LEFT/TOP_RIGHT alignments (relative to (0,0) of its
     * immediate parent) land in the right place with no manual
     * offset math after creation. */
    lv_obj_t *holder = lv_obj_create(screen);
    lv_obj_remove_style_all(holder);
    lv_obj_set_size(holder, sc->hor_res, sc->ver_res - sc->status_bar_h - sc->footer_h - sc->pad_screen * 2);
    /* Push the whole gauge assembly (arc + E/F + % + banner, all children of
     * holder) DOWN ~13% of screen height so it sits lower / better centred. */
    int32_t gauge_dy = (int32_t)(sc->ver_res * 0.13f);
    lv_obj_align(holder, LV_ALIGN_TOP_MID, 0, sc->status_bar_h + sc->pad_screen + gauge_dy);
    lv_obj_remove_flag(holder, LV_OBJ_FLAG_SCROLLABLE);

    /* Delineating gas-pump icon in the empty top-right region below the
     * header (identical anchor to the FRESH/GRAY screens). */
    build_pump_icon(screen, sc->status_bar_h + 3);

    int32_t gauge_size = (int32_t)(sc->ver_res * 0.55f);
    if(gauge_size > sc->hor_res * 0.55f) gauge_size = (int32_t)(sc->hor_res * 0.55f);
    ui_gauge_create(&s_gauge, holder, gauge_size, sc->font_value, sc->font_title);
    lv_obj_align(s_gauge.arc, LV_ALIGN_TOP_MID, 0, 0);
    /* ui_gauge places E/F at the holder's TOP_LEFT/TOP_RIGHT; on this
     * full-width holder that strands them at the screen edges. Re-anchor
     * them to the arc's lower ends and nudge down + inward so they hug
     * the arc instead of the border. */
    int32_t ef_dn = sc->font_title->line_height / 2 + 6;
    lv_obj_align_to(s_gauge.e_label, s_gauge.arc, LV_ALIGN_LEFT_MID,  2, ef_dn);
    lv_obj_align_to(s_gauge.f_label, s_gauge.arc, LV_ALIGN_RIGHT_MID, -2, ef_dn);

    int32_t btn_w = (sc->hor_res - sc->pad_screen * 3) / 2;
    int32_t btn_h = sc->footer_h;

    lv_obj_t *fill_btn = build_button(screen, "FILL MODE", btn_w, btn_h);
    lv_obj_align(fill_btn, LV_ALIGN_BOTTOM_LEFT, sc->pad_screen, -sc->pad_screen);
    lv_obj_add_event_cb(fill_btn, fill_cb, LV_EVENT_CLICKED, NULL);
    s_fill_btn = fill_btn;
    s_fill_label = (lv_obj_t *)lv_obj_get_user_data(fill_btn);

    lv_obj_t *refresh_btn = build_button(screen, "REFRESH", btn_w, btn_h);
    lv_obj_align(refresh_btn, LV_ALIGN_BOTTOM_RIGHT, -sc->pad_screen, -sc->pad_screen);
    lv_obj_add_event_cb(refresh_btn, request_cb, LV_EVENT_CLICKED, NULL);

    lv_timer_t *timer = lv_timer_create(refresh_cb, 100, NULL);
    lv_obj_add_event_cb(screen, ui_fuel_on_delete, LV_EVENT_DELETE, timer);
    data_store_mark_dirty(DS_DIRTY_FUEL);

    return screen;
}
