/**
 * ui_level.c — SCREEN_LEVEL (contract §1.B).
 *
 * REBOOT now has a visible pressed/toast acknowledgement (contract's
 * new-work item — legacy had only a Serial.println). Live values
 * refresh unconditionally on a 500ms timer (matching legacy's
 * time-driven redraw for this screen, distinct from MAIN's
 * dirty-flag-gated approach, contract §3.4).
 */

#include "ui_level.h"
#include "ui_scale.h"
#include "ui_theme.h"
#include "ui_toast.h"
#include "ui_nav.h"
#include "../data/data_store.h"

#include <stdio.h>
#include <string.h>
#include <math.h>

static lv_obj_t *s_screen;
static lv_obj_t *s_pitch_tube, *s_pitch_bubble, *s_pitch_deg;
static lv_obj_t *s_roll_tube, *s_roll_bubble, *s_roll_deg;
static lv_obj_t *s_hint1, *s_hint2;
static lv_obj_t *s_footer, *s_footer_label;
static lv_obj_t *s_zeroed_label, *s_wake_label;
static int32_t s_pitch_travel, s_roll_travel;

/* Duty-cycle lease (topic contract): while this screen lives the gyro is
 * held ACTIVE by re-publishing {"cmd":"active"} every 60s; leaving the
 * screen releases it with {"cmd":"idle"} (gyro then stops gyro/level,
 * heartbeat continues). */
static lv_timer_t *s_lease_timer;
static uint32_t s_entry_seq;   /* gyro_level_seq snapshot at screen entry */

/* Calibration dialog. s_dialog is the SCRIM root — non-NULL == open.
 * Parented to the SCREEN (not lv_layer_top): created last it still
 * covers everything, the screen's destroy-on-leave frees it for free
 * (OOM law), and the sim's screenshot harness — which snapshots
 * lv_screen_active() only — can capture it. Its own LV_EVENT_DELETE
 * callback NULLs this pointer on every deletion path. */
static lv_obj_t *s_dialog;

static void refresh_cb(lv_timer_t *timer);

static void back_cb(lv_event_t *e) { LV_UNUSED(e); ui_nav_go(UI_SCREEN_MAIN); }

static void gyro_cmd(const char *cmd, const char *axis)
{
    const data_store_commands_t *c = data_store_commands();
    if(c->gyro_command) c->gyro_command(cmd, axis);
}

static void lease_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    gyro_cmd("active", NULL);
}

static void reboot_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    lv_obj_set_style_bg_color(btn, ui_c(C_RED), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);

    const data_store_commands_t *cmd = data_store_commands();
    if(cmd->gyro_reboot) cmd->gyro_reboot();

    ui_toast_show(s_screen, "REBOOT SENT", C_RED);
}

/*----------------------------------------------------------
 * Calibration dialog (modal on lv_layer_top)
 *--------------------------------------------------------*/

static void dialog_close(void)
{
    if(s_dialog) {
        /* async: this is usually called from a child button's own event.
         * NULL immediately so a second tap can't schedule a double free;
         * the scrim's DELETE cb re-NULLs harmlessly. */
        lv_obj_t *d = s_dialog;
        s_dialog = NULL;
        lv_obj_delete_async(d);
    }
}

static void dialog_close_cb(lv_event_t *e) { LV_UNUSED(e); dialog_close(); }

/* Fires on EVERY deletion path — button close, scrim tap, or the screen
 * being destroyed on leave (the scrim is a screen child). */
static void dialog_on_delete(lv_event_t *e)
{
    LV_UNUSED(e);
    s_dialog = NULL;
}

/* user_data = axis ("lr"/"fb"/"both") for set_zero, NULL = clear_zero */
static void dialog_zero_cb(lv_event_t *e)
{
    const char *axis = (const char *)lv_event_get_user_data(e);
    if(axis) {
        gyro_cmd("set_zero", axis);
        if(strcmp(axis, "lr") == 0)      ui_toast_show(s_screen, "L/R zeroed", C_GREEN);
        else if(strcmp(axis, "fb") == 0) ui_toast_show(s_screen, "F/B zeroed", C_GREEN);
        else                              ui_toast_show(s_screen, "Both axes zeroed", C_GREEN);
    }
    else {
        gyro_cmd("clear_zero", NULL);
        ui_toast_show(s_screen, "Calibration cleared", C_BLUE);
    }
    dialog_close();
}

/* Full-width house pill for the dialog stack. */
static lv_obj_t *dialog_pill(lv_obj_t *parent, const char *text,
                             lv_event_cb_t cb, void *user_data)
{
    const ui_scale_t *sc = ui_scale();
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, LV_PCT(100), sc->footer_h - 8);
    lv_obj_set_style_bg_color(btn, ui_c(C_DIM), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, 4, 0);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);

    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(l, sc->font_label, 0);
    lv_obj_center(l);
    return btn;
}

/* Public (also the sim screenshot hook): opens the modal. Safe no-op if
 * already open. Everything is a child of the scrim, so ONE delete —
 * from Close/scrim tap, a zero action, or the screen's own DELETE
 * handler — frees the whole dialog (OOM law). */
void ui_level_show_calibrate(void)
{
    const ui_scale_t *sc = ui_scale();
    if(s_dialog || s_screen == NULL) return;

    /* dark scrim over the whole screen; tapping outside the panel closes */
    lv_obj_t *scrim = lv_obj_create(s_screen);
    lv_obj_remove_style_all(scrim);
    lv_obj_set_size(scrim, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(scrim, 0, 0);
    lv_obj_set_style_bg_color(scrim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scrim, LV_OPA_60, 0);
    lv_obj_remove_flag(scrim, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scrim, dialog_close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(scrim, dialog_on_delete, LV_EVENT_DELETE, NULL);
    s_dialog = scrim;

    /* house panel (CLICKABLE with no handler so body taps don't fall
     * through to the scrim and close the dialog) */
    lv_obj_t *panel = lv_obj_create(scrim);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, (int32_t)(sc->hor_res * 0.72f), LV_SIZE_CONTENT);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, ui_c(C_SURFACE), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(panel, ui_c(C_BORDER), 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_radius(panel, sc->radius, 0);
    lv_obj_set_style_pad_all(panel, sc->pad_tile + 2, 0);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(panel, 4, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Calibrate Your Level");
    lv_obj_set_style_text_color(title, ui_c(C_WHITE), 0);
    lv_obj_set_style_text_font(title, sc->font_label, 0);

    lv_obj_t *micro = lv_label_create(panel);
    lv_label_set_text(micro, "Level the bus first, then zero an axis.");
    lv_obj_set_style_text_color(micro, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(micro, sc->font_small, 0);
    lv_obj_set_width(micro, LV_PCT(100));

    dialog_pill(panel, "Zero L/R",          dialog_zero_cb, (void *)"lr");
    dialog_pill(panel, "Zero F/B",          dialog_zero_cb, (void *)"fb");
    dialog_pill(panel, "Zero Both",         dialog_zero_cb, (void *)"both");
    dialog_pill(panel, "Clear Calibration", dialog_zero_cb, NULL);
    dialog_pill(panel, "Close",             dialog_close_cb, NULL);
}

static void calibrate_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    ui_level_show_calibrate();
}

static void degree_text(char *buf, int len, float deg, int bucket)
{
    float a = deg < 0 ? -deg : deg;
    if(bucket == 0) snprintf(buf, len, "%.1f\xC2\xB0", (double)a);
    else if(bucket == 6) snprintf(buf, len, "MAX");
    else snprintf(buf, len, "%d\xC2\xB0", bucket);
}

static void build_header(lv_obj_t *parent)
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

    lv_obj_t *land = lv_label_create(bar);
    lv_label_set_text(land, "LAND");
    lv_obj_set_style_text_color(land, ui_c(C_WHITE), 0);
    lv_obj_set_style_text_font(land, sc->font_label, 0);
    lv_obj_align(land, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *yacht = lv_label_create(bar);
    lv_label_set_text(yacht, "YACHT");
    lv_obj_set_style_text_color(yacht, ui_c(C_AMBER), 0);
    lv_obj_set_style_text_font(yacht, sc->font_label, 0);
    lv_obj_align_to(yacht, land, LV_ALIGN_OUT_RIGHT_MID, 6, 0);

    lv_obj_t *title = lv_label_create(bar);
    lv_label_set_text(title, "LEVEL");
    lv_obj_set_style_text_color(title, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(title, sc->font_label, 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, 0);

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
}

/* Small house-styled command pill (the REBOOT look): C_DIM bg, radius 4,
 * muted label, content width via pad_hor so SET LEVEL / RESET / REBOOT
 * self-size on both resolutions. */
static lv_obj_t *build_cmd_button(lv_obj_t *parent, const char *text,
                                  lv_event_cb_t cb)
{
    const ui_scale_t *sc = ui_scale();
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_style_bg_color(btn, ui_c(C_DIM), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(btn, 4, 0);
    lv_obj_set_size(btn, LV_SIZE_CONTENT, sc->footer_h - 8);
    lv_obj_set_style_pad_hor(btn, sc->pad_tile + 2, 0);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(l, sc->font_label, 0);
    lv_obj_center(l);
    return btn;
}

/* Destroy-on-leave: free the (non-child) refresh + lease timers and
 * release the gyro duty-cycle lease ({"cmd":"idle"}). The calibration
 * dialog needs nothing here — it's a screen child (freed with the
 * screen; its own DELETE cb NULLs s_dialog). */
static void ui_level_on_delete(lv_event_t *e)
{
    lv_timer_delete((lv_timer_t *)lv_event_get_user_data(e));
    if(s_lease_timer) {
        lv_timer_delete(s_lease_timer);
        s_lease_timer = NULL;
    }
    gyro_cmd("idle", NULL);
    s_screen = NULL;
}

lv_obj_t *ui_level_create(lv_obj_t *screen)
{
    const ui_scale_t *sc = ui_scale();
    s_screen = screen;

    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, sc->hor_res, sc->ver_res);
    lv_obj_set_style_bg_color(screen, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_header(screen);

    int32_t content_top = sc->status_bar_h + sc->pad_screen;
    int32_t footer_top  = sc->ver_res - sc->footer_h - sc->pad_screen;
    int32_t lh          = sc->font_label->line_height;

    /* pitch tube: vertical, far left, TALL — fills the space down to
     * the footer. Its degree label sits at the bottom-right (below). */
    int32_t px = sc->pad_screen;
    int32_t pw = (int32_t)(sc->hor_res * 0.09f);   /* narrow level tube */
    int32_t p_top = content_top;
    int32_t ph = footer_top - p_top;               /* use the low space */

    s_pitch_tube = lv_obj_create(screen);
    lv_obj_remove_style_all(s_pitch_tube);
    lv_obj_set_size(s_pitch_tube, pw, ph);
    lv_obj_set_pos(s_pitch_tube, px, p_top);
    lv_obj_set_style_border_color(s_pitch_tube, ui_c(C_MUTED), 0);
    lv_obj_set_style_border_width(s_pitch_tube, 2, 0);
    lv_obj_set_style_radius(s_pitch_tube, pw / 2, 0);
    lv_obj_set_style_bg_opa(s_pitch_tube, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_pitch_tube, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ptick = lv_obj_create(s_pitch_tube);
    lv_obj_remove_style_all(ptick);
    lv_obj_set_size(ptick, pw, 2);
    lv_obj_set_style_bg_color(ptick, ui_c(C_MUTED), 0);
    lv_obj_set_style_bg_opa(ptick, LV_OPA_COVER, 0);
    lv_obj_align(ptick, LV_ALIGN_CENTER, 0, 0);

    int32_t pbr = (int32_t)(pw * 0.7f);
    s_pitch_bubble = lv_obj_create(s_pitch_tube);
    lv_obj_remove_style_all(s_pitch_bubble);
    lv_obj_set_size(s_pitch_bubble, pbr, pbr);
    lv_obj_set_style_radius(s_pitch_bubble, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_pitch_bubble, ui_c(C_GREEN), 0);
    lv_obj_set_style_bg_opa(s_pitch_bubble, LV_OPA_COVER, 0);
    lv_obj_align(s_pitch_bubble, LV_ALIGN_CENTER, 0, 0);
    s_pitch_travel = ph / 2 - pbr / 2 - 4;

    /* pitch degrees: prominent, bottom-right of the tube */
    s_pitch_deg = lv_label_create(screen);
    lv_label_set_text(s_pitch_deg, "0.0\xC2\xB0");
    lv_obj_set_style_text_font(s_pitch_deg, sc->font_title, 0);
    lv_obj_align_to(s_pitch_deg, s_pitch_tube, LV_ALIGN_OUT_RIGHT_BOTTOM, sc->gap, 0);

    /* roll tube: horizontal, right of pitch — KEEP its position/size */
    int32_t rx = sc->pad_screen + pw + sc->gap * 2;
    int32_t rw = sc->hor_res - rx - sc->pad_screen;
    int32_t rh = (int32_t)(sc->ver_res * 0.20f);
    int32_t roll_y = content_top + lh + 4;

    s_roll_tube = lv_obj_create(screen);
    lv_obj_remove_style_all(s_roll_tube);
    lv_obj_set_size(s_roll_tube, rw, rh);
    lv_obj_set_pos(s_roll_tube, rx, roll_y);
    lv_obj_set_style_border_color(s_roll_tube, ui_c(C_MUTED), 0);
    lv_obj_set_style_border_width(s_roll_tube, 2, 0);
    lv_obj_set_style_radius(s_roll_tube, rh / 2, 0);
    lv_obj_set_style_bg_opa(s_roll_tube, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_roll_tube, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *rtick = lv_obj_create(s_roll_tube);
    lv_obj_remove_style_all(rtick);
    lv_obj_set_size(rtick, 2, rh);
    lv_obj_set_style_bg_color(rtick, ui_c(C_MUTED), 0);
    lv_obj_set_style_bg_opa(rtick, LV_OPA_COVER, 0);
    lv_obj_align(rtick, LV_ALIGN_CENTER, 0, 0);

    int32_t rbr = (int32_t)(rh * 0.7f);
    s_roll_bubble = lv_obj_create(s_roll_tube);
    lv_obj_remove_style_all(s_roll_bubble);
    lv_obj_set_size(s_roll_bubble, rbr, rbr);
    lv_obj_set_style_radius(s_roll_bubble, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_roll_bubble, ui_c(C_GREEN), 0);
    lv_obj_set_style_bg_opa(s_roll_bubble, LV_OPA_COVER, 0);
    lv_obj_align(s_roll_bubble, LV_ALIGN_CENTER, 0, 0);
    s_roll_travel = rw / 2 - rbr / 2 - 4;

    /* roll degrees: ABOVE the bar, right-aligned to the bar's right end */
    s_roll_deg = lv_label_create(screen);
    lv_label_set_text(s_roll_deg, "0.0\xC2\xB0");
    lv_obj_set_style_text_font(s_roll_deg, sc->font_label, 0);
    lv_obj_set_width(s_roll_deg, rw);
    lv_obj_set_style_text_align(s_roll_deg, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(s_roll_deg, rx, roll_y - lh - 2);

    /* instruction rows: centered in the middle of the region right of
     * the pitch tube. Row1 = pitch fix, Row2 = roll fix. Each shown
     * only when its own axis is off (bucket > 0). */
    int32_t region_x   = px + pw + sc->gap;
    int32_t region_w   = sc->hor_res - region_x - sc->pad_screen;
    int32_t roll_bottom = roll_y + rh;
    int32_t reboot_top  = sc->ver_res - 2 * sc->footer_h + 2;
    int32_t instr_c     = (roll_bottom + reboot_top) / 2;

    /* hint rows stop short of the right-side button column (SET LEVEL /
     * RESET / REBOOT, ~28% of screen width) so centered hint text can
     * never run under the buttons. */
    int32_t hint_w = region_w - (int32_t)(sc->hor_res * 0.28f) - sc->gap;

    s_hint1 = lv_label_create(screen);
    lv_label_set_text(s_hint1, "");
    lv_obj_set_style_text_font(s_hint1, sc->font_label, 0);
    lv_obj_set_width(s_hint1, hint_w);
    lv_obj_set_style_text_align(s_hint1, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_hint1, region_x, instr_c - lh - 2);

    s_hint2 = lv_label_create(screen);
    lv_label_set_text(s_hint2, "");
    lv_obj_set_style_text_font(s_hint2, sc->font_label, 0);
    lv_obj_set_width(s_hint2, hint_w);
    lv_obj_set_style_text_align(s_hint2, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_hint2, region_x, instr_c + 2);

    /* command row above the footer: SET LEVEL + RESET on the left (right
     * of the pitch tube so nothing crowds it), REBOOT kept at its legacy
     * spot on the right. Same band the old REBOOT-only row used. */
    /* right-aligned button column above the footer: CALIBRATE (opens the
     * modal zero dialog) stacked above REBOOT at its legacy spot. */
    int32_t btn_h   = sc->footer_h - 8;
    int32_t y3 = -(sc->footer_h + 6);
    int32_t y2 = y3 - (btn_h + 4);
    lv_obj_t *calb = build_cmd_button(screen, "CALIBRATE", calibrate_cb);
    lv_obj_align(calb, LV_ALIGN_BOTTOM_RIGHT, -sc->pad_screen, y2);
    lv_obj_t *rbtb = build_cmd_button(screen, "REBOOT", reboot_cb);
    lv_obj_align(rbtb, LV_ALIGN_BOTTOM_RIGHT, -sc->pad_screen, y3);

    /* ZEROED tag: small muted indicator in the free left half of the
     * roll-degrees row (the degree text is right-aligned in that row);
     * shown only while the latest gyro/level carried zeroed:true. */
    s_zeroed_label = lv_label_create(screen);
    lv_label_set_text(s_zeroed_label, "ZEROED");
    lv_obj_set_style_text_font(s_zeroed_label, sc->font_label, 0);
    lv_obj_set_style_text_color(s_zeroed_label, ui_c(C_MUTED), 0);
    lv_obj_set_pos(s_zeroed_label, rx, roll_y - lh - 2);
    lv_obj_add_flag(s_zeroed_label, LV_OBJ_FLAG_HIDDEN);

    /* "waking gyro..." hint: centered under the roll bar until the FIRST
     * gyro/level arrives after screen entry — wired power answers fast,
     * but stale bubbles are never shown silently. */
    s_wake_label = lv_label_create(screen);
    lv_label_set_text(s_wake_label, "waking gyro...");
    lv_obj_set_style_text_font(s_wake_label, sc->font_label, 0);
    lv_obj_set_style_text_color(s_wake_label, ui_c(C_MUTED), 0);
    lv_obj_set_width(s_wake_label, rw);
    lv_obj_set_style_text_align(s_wake_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_wake_label, rx, roll_y + rh + 4);

    /* footer status bar */
    s_footer = lv_obj_create(screen);
    lv_obj_remove_style_all(s_footer);
    lv_obj_set_size(s_footer, sc->hor_res - 2, sc->footer_h);
    lv_obj_align(s_footer, LV_ALIGN_BOTTOM_MID, 0, -1);
    lv_obj_set_style_bg_color(s_footer, ui_c(C_SURFACE), 0);
    lv_obj_set_style_bg_opa(s_footer, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_footer, 4, 0);
    lv_obj_remove_flag(s_footer, LV_OBJ_FLAG_SCROLLABLE);

    s_footer_label = lv_label_create(s_footer);
    lv_label_set_text(s_footer_label, "VEHICLE LEVEL");
    lv_obj_set_style_text_font(s_footer_label, sc->font_title, 0);
    lv_obj_set_style_text_color(s_footer_label, ui_c(C_GREEN), 0);
    lv_obj_center(s_footer_label);

    lv_timer_t *timer = lv_timer_create(refresh_cb, 500, NULL);
    lv_obj_add_event_cb(screen, ui_level_on_delete, LV_EVENT_DELETE, timer);

    /* Gyro duty-cycle lease: claim ACTIVE now, renew every 60s while the
     * screen lives (timer freed + idle published on LV_EVENT_DELETE). */
    s_entry_seq = data_store()->gyro_level_seq;
    gyro_cmd("active", NULL);
    s_lease_timer = lv_timer_create(lease_cb, 60000, NULL);

    refresh_cb(NULL);

    return screen;
}

static void refresh_cb(lv_timer_t *timer)
{
    /* timer==NULL is the direct first-paint call from create; the
     * active-screen guard applies only to the periodic timer path. */
    if(timer != NULL && lv_screen_active() != s_screen) return;
    dashboard_values_t *v = data_store();
    float pitch = v->pitch_deg;
    float roll  = v->roll_deg;

    /* zeroed indicator tracks the latest gyro/level's "zeroed" flag */
    if(v->gyro_zeroed) lv_obj_remove_flag(s_zeroed_label, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_zeroed_label, LV_OBJ_FLAG_HIDDEN);

    /* hide the wake hint once ANY gyro/level has landed post-entry */
    if(v->gyro_level_seq != s_entry_seq)
        lv_obj_add_flag(s_wake_label, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(s_wake_label, LV_OBJ_FLAG_HIDDEN);

    int pb = levelBucket(pitch);
    int rb = levelBucket(roll);
    uint32_t pcol = levelColor(pb);
    uint32_t rcol = levelColor(rb);

    int32_t poff = (int32_t)((pb / 6.0f) * s_pitch_travel);
    if(pitch > 0) poff = -poff;    /* front-high moves bubble up */
    lv_obj_align(s_pitch_bubble, LV_ALIGN_CENTER, 0, poff);
    lv_obj_set_style_bg_color(s_pitch_bubble, ui_c(pcol), 0);

    int32_t roff = (int32_t)((rb / 6.0f) * s_roll_travel);
    if(roll < 0) roff = -roff;     /* roll-negative moves bubble left */
    lv_obj_align(s_roll_bubble, LV_ALIGN_CENTER, roff, 0);
    lv_obj_set_style_bg_color(s_roll_bubble, ui_c(rcol), 0);

    char buf[12];
    degree_text(buf, sizeof(buf), pitch, pb);
    lv_label_set_text(s_pitch_deg, buf);
    lv_obj_set_style_text_color(s_pitch_deg, ui_c(pcol), 0);

    degree_text(buf, sizeof(buf), roll, rb);
    lv_label_set_text(s_roll_deg, buf);
    lv_obj_set_style_text_color(s_roll_deg, ui_c(rcol), 0);

    /* Always show the raise-direction whenever an axis is not dead-level
     * (|deg| >= DEADLEVEL). Within tolerance (bucket 0) it's GREEN — a
     * "close, but here's the direction" cue; a real correction (bucket>0)
     * keeps the amber/red axis color. */
    const float DEADLEVEL = 0.4f;
    float pa = pitch < 0 ? -pitch : pitch;
    float ra = roll < 0 ? -roll : roll;

    if(pa >= DEADLEVEL) {
        lv_label_set_text(s_hint1, pitch > 0 ? "^ RAISE FRONT" : "^ RAISE REAR");
        lv_obj_set_style_text_color(s_hint1, ui_c(pb > 0 ? pcol : C_GREEN), 0);
    }
    else {
        lv_label_set_text(s_hint1, "");
    }

    if(ra >= DEADLEVEL) {
        lv_label_set_text(s_hint2, roll > 0 ? "> RAISE RIGHT" : "< RAISE LEFT");
        lv_obj_set_style_text_color(s_hint2, ui_c(rb > 0 ? rcol : C_GREEN), 0);
    }
    else {
        lv_label_set_text(s_hint2, "");
    }

    int worst = pb > rb ? pb : rb;
    const ui_scale_t *sc = ui_scale();
    if(worst == 0) {
        lv_label_set_text(s_footer_label, "VEHICLE LEVEL");
        lv_obj_set_style_text_color(s_footer_label, ui_c(C_GREEN), 0);
        lv_obj_set_style_text_font(s_footer_label, sc->font_title, 0);
    }
    else if(worst <= 3) {
        lv_label_set_text(s_footer_label, "ALMOST LEVEL");
        lv_obj_set_style_text_color(s_footer_label, ui_c(C_AMBER), 0);
        lv_obj_set_style_text_font(s_footer_label, sc->font_title, 0);
    }
    else {
        lv_label_set_text(s_footer_label, "ADJUST LEVELING BLOCKS");
        lv_obj_set_style_text_color(s_footer_label, ui_c(C_RED), 0);
        lv_obj_set_style_text_font(s_footer_label, sc->font_label, 0);
    }
}
