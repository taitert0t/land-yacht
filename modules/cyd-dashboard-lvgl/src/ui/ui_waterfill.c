/**
 * ui_waterfill.c — SCREEN_FRESH / SCREEN_GRAY (new; mirror SCREEN_FUEL).
 *
 * FRESH: arc gauge on fresh_pct, "FILL" mode toggle wired to
 *        water_fresh_command (fill_start/fill_stop).
 * GRAY:  arc gauge on gray_pct, "DUMP" mode toggle wired to
 *        water_gray_command (empty_start/empty_stop).
 *
 * Both share this one builder. Destroy-on-leave means only one is ever
 * alive, so the file-static state (incl. s_is_gray) is safe.
 */

#include "ui_waterfill.h"
#include "ui_scale.h"
#include "ui_theme.h"
#include "ui_toast.h"
#include "ui_gauge.h"
#include "ui_nav.h"
#include "../data/data_store.h"

#include <stdio.h>

static lv_obj_t *s_screen;
static bool s_is_gray;
static ui_gauge_t s_gauge;
static lv_obj_t *s_mode_btn, *s_mode_label;
static lv_obj_t *s_stale_tag;

static void back_cb(lv_event_t *e) { LV_UNUSED(e); ui_nav_go(UI_SCREEN_WATER); }

static void mode_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    dashboard_values_t *v = data_store();
    const data_store_commands_t *cmd = data_store_commands();
    if(s_is_gray) {
        bool now_on = !v->gray_emptying;
        if(cmd->water_gray_command) cmd->water_gray_command(now_on ? "empty_start" : "empty_stop");
        ui_toast_show(s_screen, now_on ? "DUMP MODE ON" : "DUMP MODE OFF",
                      now_on ? C_ORANGE : C_MUTED);
    } else {
        bool now_on = !v->fresh_filling;
        if(cmd->water_fresh_command) cmd->water_fresh_command(now_on ? "fill_start" : "fill_stop");
        ui_toast_show(s_screen, now_on ? "FILL MODE ON" : "FILL MODE OFF", C_GREEN);
    }
}

static void request_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    const data_store_commands_t *cmd = data_store_commands();
    if(cmd->water_request) cmd->water_request();
    ui_toast_show(s_screen, "REFRESH REQUESTED", C_BLUE);
}

static lv_obj_t *build_header(lv_obj_t *parent, const char *title_text)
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
    lv_label_set_text(title, title_text);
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

/* Unconditional refresh while active — dirty bits are not consumed by
 * screens (see refresh-strategy note in ui_main.c). */
static void refresh_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if(lv_screen_active() != s_screen) return;

    dashboard_values_t *v = data_store();
    float pct    = s_is_gray ? v->gray_pct : v->fresh_pct;
    bool  active = s_is_gray ? v->gray_emptying : v->fresh_filling;
    ui_gauge_update(&s_gauge, pct, active);

    if(s_is_gray) {
        lv_label_set_text(s_mode_label, active ? "DUMP MODE: ON" : "DUMP MODE: OFF");
        lv_obj_set_style_text_color(s_mode_label, ui_c(active ? C_ORANGE : C_MUTED), 0);
    } else {
        lv_label_set_text(s_mode_label, active ? "FILL MODE: ON" : "FILL MODE: OFF");
        lv_obj_set_style_text_color(s_mode_label, ui_c(active ? C_GREEN : C_MUTED), 0);
    }

    bool stale = !v->nodes[DS_NODE_WATER].online;
    if(stale) lv_obj_remove_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);
}

/* Destroy-on-leave: free the (non-child) refresh timer and drop s_screen.
 * The header icon is built from plain primitive children of the screen, so
 * LVGL frees them automatically — no mask/heap lifecycle to manage. */
static void ui_waterfill_on_delete(lv_event_t *e)
{
    lv_timer_delete((lv_timer_t *)lv_event_get_user_data(e));
    s_screen = NULL;
}

/* One muted filled rounded-rect primitive (a child of `parent`, auto-freed
 * with the screen). */
static lv_obj_t *icon_rect(lv_obj_t *parent, int32_t x, int32_t y,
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

/* Small delineating "which screen am I on" icon in the header->gauge gap,
 * built from plain primitives in one muted colour: a simple droplet (FRESH,
 * round bulb + a rotated-square point on top) or a simple poo pile (GRAY,
 * three stacked rounded tiers). y_top is the IDENTICAL anchor the FUEL pump
 * uses, so all three screens read as a set. */
static void build_icon(lv_obj_t *screen, bool is_gray, int32_t y_top)
{
    const ui_scale_t *sc = ui_scale();
    int32_t H = (int32_t)(sc->ver_res * 0.13f);   /* ~31px on small */
    if(H < 24) H = 24;
#define S(v) ((int32_t)((v) * H / 34))
    int32_t W = S(28);
    uint32_t col = C_MUTED;

    lv_obj_t *box = lv_obj_create(screen);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, W, H);
    /* Top-right corner, just below the header, hugging the right edge — clear
     * of BACK (in the header), the centred gauge, E/F/%, STALE and buttons. */
    lv_obj_align(box, LV_ALIGN_TOP_RIGHT, -sc->pad_screen, y_top);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);

    if(is_gray) {
        /* poo pile: wide, flat, tapering rounded tiers + a small swirl tip
         * that overlaps the top tier, so it reads as a coiled mound. */
        icon_rect(box, (W - S(24)) / 2, S(24), S(24), S(9), S(4), col);  /* base  */
        icon_rect(box, (W - S(18)) / 2, S(16), S(18), S(9), S(4), col);  /* mid   */
        icon_rect(box, (W - S(11)) / 2, S(9),  S(11), S(8), S(4), col);  /* upper */
        icon_rect(box, (W - S(6))  / 2, S(5),  S(6),  S(6), S(3), col);  /* swirl */
    } else {
        /* droplet: round bulb + a rotated-square point whose lower half tucks
         * into the bulb, so it reads as one connected teardrop. A pronounced
         * point (top vertex near the icon top) makes it clearly a drop, not a
         * plain circle. */
        int32_t d = S(20);
        icon_rect(box, (W - d) / 2, S(13), d, d, LV_RADIUS_CIRCLE, col); /* bulb */
        int32_t s  = S(15);
        int32_t yc = S(14);                                    /* tip centre y */
        lv_obj_t *tip = icon_rect(box, (W - s) / 2, yc - s / 2, s, s, S(1), col);
        lv_obj_set_style_transform_pivot_x(tip, LV_PCT(50), 0);
        lv_obj_set_style_transform_pivot_y(tip, LV_PCT(50), 0);
        lv_obj_set_style_transform_rotation(tip, 450, 0);        /* 45 deg -> point up */
    }
#undef S
}

static lv_obj_t *build(lv_obj_t *screen, bool is_gray)
{
    const ui_scale_t *sc = ui_scale();
    s_screen = screen;
    s_is_gray = is_gray;

    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, sc->hor_res, sc->ver_res);
    lv_obj_set_style_bg_color(screen, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_header(screen, is_gray ? "GRAY WATER" : "FRESH WATER");

    /* gauge holder positioned below the header so ui_gauge's internal
     * alignments land right with no manual offset math (see ui_fuel.c). */
    lv_obj_t *holder = lv_obj_create(screen);
    lv_obj_remove_style_all(holder);
    lv_obj_set_size(holder, sc->hor_res, sc->ver_res - sc->status_bar_h - sc->footer_h - sc->pad_screen * 2);
    int32_t gauge_dy = (int32_t)(sc->ver_res * 0.13f);
    lv_obj_align(holder, LV_ALIGN_TOP_MID, 0, sc->status_bar_h + sc->pad_screen + gauge_dy);
    lv_obj_remove_flag(holder, LV_OBJ_FLAG_SCROLLABLE);

    /* Delineating icon in the empty top-right region below the header
     * (identical anchor to the FUEL screen). */
    build_icon(screen, is_gray, sc->status_bar_h + 3);

    int32_t gauge_size = (int32_t)(sc->ver_res * 0.55f);
    if(gauge_size > sc->hor_res * 0.55f) gauge_size = (int32_t)(sc->hor_res * 0.55f);
    ui_gauge_create(&s_gauge, holder, gauge_size, sc->font_value, sc->font_title);
    /* Match each tank's overview color law so the gauge agrees with the
     * droplet/poo: FRESH red=low (warning), GRAY red=high/needs-dumping. */
    ui_gauge_set_color_fn(&s_gauge, is_gray ? colorForGrayPct : colorForFreshPct);
    lv_obj_align(s_gauge.arc, LV_ALIGN_TOP_MID, 0, 0);
    int32_t ef_dn = sc->font_title->line_height / 2 + 6;
    lv_obj_align_to(s_gauge.e_label, s_gauge.arc, LV_ALIGN_LEFT_MID,  2, ef_dn);
    lv_obj_align_to(s_gauge.f_label, s_gauge.arc, LV_ALIGN_RIGHT_MID, -2, ef_dn);

    int32_t btn_w = (sc->hor_res - sc->pad_screen * 3) / 2;
    int32_t btn_h = sc->footer_h;

    lv_obj_t *mode_btn = build_button(screen, is_gray ? "DUMP" : "FILL", btn_w, btn_h);
    lv_obj_align(mode_btn, LV_ALIGN_BOTTOM_LEFT, sc->pad_screen, -sc->pad_screen);
    lv_obj_add_event_cb(mode_btn, mode_cb, LV_EVENT_CLICKED, NULL);
    s_mode_btn = mode_btn;
    s_mode_label = (lv_obj_t *)lv_obj_get_user_data(mode_btn);

    lv_obj_t *refresh_btn = build_button(screen, "REFRESH", btn_w, btn_h);
    lv_obj_align(refresh_btn, LV_ALIGN_BOTTOM_RIGHT, -sc->pad_screen, -sc->pad_screen);
    lv_obj_add_event_cb(refresh_btn, request_cb, LV_EVENT_CLICKED, NULL);

    lv_timer_t *timer = lv_timer_create(refresh_cb, 100, NULL);
    lv_obj_add_event_cb(screen, ui_waterfill_on_delete, LV_EVENT_DELETE, timer);
    data_store_mark_dirty(DS_DIRTY_WATER);

    return screen;
}

lv_obj_t *ui_fresh_create(lv_obj_t *screen) { return build(screen, false); }
lv_obj_t *ui_gray_create(lv_obj_t *screen)  { return build(screen, true); }
