/**
 * ui_battery.c — SCREEN_BATTERY.
 *
 * Fed entirely by landyacht/battery/bms + landyacht/battery/bms/cells
 * (contract §DECIDED).
 *
 * Layout (320x240):
 *   ┌ BATTERY   BLE UP            < BACK ┐  header
 *   │ (arc)  13.4V   T1 81F  CHARGE      │  gauge | metrics | temps | status
 *   │  76%   8.2A    T2 82F  DISCHARGE   │
 *   │ 142Ah  110W    MOS 86F BALANCE     │
 *   │ remain SOH97 143cyc                │
 *   ├───────────────────────────────────┤
 *   │ █ █ █ █   delta 9mV  min c1        │  tall cell rectangles + PAUSE BLE
 *   │ c1 c2c3c4              [PAUSE BLE]  │
 *   └───────────────────────────────────┘
 *
 * Cells fill on a fixed 3.00V (empty) -> 3.40V (full) scale so a
 * resting LiFePO4 cell (~3.28V) reads ~70% and small differences are
 * eyeballable. min-cell blue, max-cell orange, others steel; the
 * unfilled part is C_DIM so a low cell never reads as "no data".
 */

#include "ui_battery.h"
#include "ui_scale.h"
#include "ui_theme.h"
#include "ui_toast.h"
#include "ui_gauge.h"
#include "ui_nav.h"
#include "../data/data_store.h"

#include <stdio.h>
#include <string.h>

/* Cell fill scale, millivolts. */
#define CELL_MV_EMPTY 3000
#define CELL_MV_FULL  3400

static lv_obj_t *s_screen;
static ui_gauge_t s_gauge;
static lv_obj_t *s_ah_label;
static lv_obj_t *s_volts_label, *s_amps_label, *s_watts_label;
static lv_obj_t *s_cyc_label, *s_soh_label;
static lv_obj_t *s_t1_label, *s_t2_label, *s_mos_label;
static lv_obj_t *s_cell_col[8], *s_cell_bar[8], *s_cell_v[8];
static lv_obj_t *s_delta_label, *s_minmax_label, *s_max_label;
static lv_obj_t *s_chg_pill, *s_dis_pill, *s_bal_pill, *s_ble_chip;
static lv_obj_t *s_ble_btn_label;   /* PAUSE BLE / RESUME BLE toggle text */
static lv_obj_t *s_alarm_box, *s_alarm_label;
static lv_obj_t *s_stale_tag;

static void refresh_cb(lv_timer_t *timer);

static void back_cb(lv_event_t *e) { LV_UNUSED(e); ui_nav_go(UI_SCREEN_MAIN); }

static void pause_ble_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    const data_store_commands_t *cmd = data_store_commands();
    if(!cmd->battery_command) return;
    /* Toggle: pause when the link is up, resume when it's down/paused — so the
     * user can always get BLE back from the dashboard (bms-node takes both). */
    if(data_store()->battery.ble_up) {
        cmd->battery_command("ble_pause");
        /* Optimistic flip: relabel to RESUME immediately instead of waiting
         * ~5s for the BMS to report ble:down (owner found the lag confusing). */
        data_store()->battery.ble_up = false;
        data_store_mark_dirty(DS_DIRTY_BATTERY);
        ui_toast_show(s_screen, "BLE PAUSED", C_AMBER);
    } else {
        cmd->battery_command("ble_resume");
        ui_toast_show(s_screen, "BLE RESUMING", C_GREEN);
    }
}

/* ----- small builders --------------------------------------------- */

static lv_obj_t *col_container(lv_obj_t *parent, int32_t w)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(c, 2, 0);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static lv_obj_t *val_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "--");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, ui_c(color), 0);
    return l;
}

/* Full-width filled status pill: green/red bg, always white text. */
static lv_obj_t *status_pill(lv_obj_t *parent, const char *text)
{
    lv_obj_t *p = lv_obj_create(parent);
    lv_obj_remove_style_all(p);
    lv_obj_set_width(p, LV_PCT(100));
    lv_obj_set_height(p, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, 4, 0);
    lv_obj_set_style_pad_ver(p, 2, 0);
    lv_obj_set_style_pad_hor(p, 2, 0);
    lv_obj_remove_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, text);
    /* 14px — owner wanted CHG/DCHG/BAL bigger/more legible */
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(l, ui_c(C_WHITE), 0);
    lv_obj_center(l);
    lv_obj_set_user_data(p, l);
    return p;
}

static void set_pill(lv_obj_t *p, bool on)
{
    lv_obj_set_style_bg_color(p, ui_c(on ? C_GREEN : C_RED), 0);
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
    lv_label_set_text(title, "BATTERY");
    lv_obj_set_style_text_color(title, ui_c(C_WHITE), 0);
    lv_obj_set_style_text_font(title, sc->font_label, 0);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);

    s_ble_chip = lv_label_create(bar);
    lv_label_set_text(s_ble_chip, "BLE");
    lv_obj_set_style_text_color(s_ble_chip, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(s_ble_chip, sc->font_label, 0);
    lv_obj_align(s_ble_chip, LV_ALIGN_CENTER, 0, 0);

    s_stale_tag = lv_label_create(bar);
    lv_label_set_text(s_stale_tag, "STALE");
    lv_obj_set_style_text_color(s_stale_tag, ui_c(C_RED), 0);
    lv_obj_set_style_text_font(s_stale_tag, sc->font_label, 0);
    lv_obj_align(s_stale_tag, LV_ALIGN_LEFT_MID, 64, 0);
    lv_obj_add_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);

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

    return bar;
}

/* ----- refresh ---------------------------------------------------- */

static void refresh_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if(lv_screen_active() != s_screen) return;

    dashboard_values_t *v = data_store();
    ds_battery_t *b = &v->battery;

    ui_gauge_update(&s_gauge, b->soc_pct, false);

    char buf[24];
    snprintf(buf, sizeof(buf), "%.0f Ah", (double)b->remain_ah);
    lv_label_set_text(s_ah_label, buf);

    snprintf(buf, sizeof(buf), "%.1fV", (double)b->volts);
    lv_label_set_text(s_volts_label, buf);
    snprintf(buf, sizeof(buf), "%.1fA", (double)b->amps);
    lv_label_set_text(s_amps_label, buf);
    snprintf(buf, sizeof(buf), "%.0fW", (double)b->watts);
    lv_label_set_text(s_watts_label, buf);
    snprintf(buf, sizeof(buf), "%lucyc", (unsigned long)b->cycles);
    lv_label_set_text(s_cyc_label, buf);
    snprintf(buf, sizeof(buf), "SOH %.0f%%", (double)b->soh_pct);
    lv_label_set_text(s_soh_label, buf);

    snprintf(buf, sizeof(buf), "T1 %.0f\xC2\xB0" "F", (double)b->temp_t1_f);
    lv_label_set_text(s_t1_label, buf);
    snprintf(buf, sizeof(buf), "T2 %.0f\xC2\xB0" "F", (double)b->temp_t2_f);
    lv_label_set_text(s_t2_label, buf);
    snprintf(buf, sizeof(buf), "MOS %.0f\xC2\xB0" "F", (double)b->temp_mos_f);
    lv_label_set_text(s_mos_label, buf);

    set_pill(s_chg_pill, b->chg_en);
    set_pill(s_dis_pill, b->dis_en);
    set_pill(s_bal_pill, b->balancing);

    /* cells: fixed 3.00V->3.40V fill scale, count bars only */
    ds_cells_t *c = &v->cells;
    int n = c->count;
    if(n < 0) n = 0; if(n > 8) n = 8;
    for(int i = 0; i < 8; i++) {
        if(i >= n) { lv_obj_add_flag(s_cell_col[i], LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_remove_flag(s_cell_col[i], LV_OBJ_FLAG_HIDDEN);
        int32_t mv = c->mv[i];
        if(mv < CELL_MV_EMPTY) mv = CELL_MV_EMPTY;
        if(mv > CELL_MV_FULL)  mv = CELL_MV_FULL;
        lv_bar_set_value(s_cell_bar[i], mv, LV_ANIM_OFF);
        /* single uniform fill — owner found the per-cell min/max colors
         * confusing; the "min cN / max cN" text still conveys balance. */
        lv_obj_set_style_bg_color(s_cell_bar[i], ui_c(C_STEEL), LV_PART_INDICATOR);
        /* per-cell voltage above the bar (owner request); the min cell's
         * label is blue and the max cell's is orange, matching the legend. */
        char vbuf[8];
        snprintf(vbuf, sizeof(vbuf), "%.2f", (double)c->mv[i] / 1000.0);
        lv_label_set_text(s_cell_v[i], vbuf);
        uint32_t vcolor = C_STEEL;
        if(i == c->min_idx)      vcolor = C_BLUE;
        else if(i == c->max_idx) vcolor = C_ORANGE;
        lv_obj_set_style_text_color(s_cell_v[i], ui_c(vcolor), 0);
    }
    snprintf(buf, sizeof(buf), "delta %dmV", c->delta_mv);
    lv_label_set_text(s_delta_label, buf);
    /* two-label legend: min in blue, max in orange, explaining the colored
     * per-cell voltage labels above. */
    snprintf(buf, sizeof(buf), "min c%d", c->min_idx + 1);
    lv_label_set_text(s_minmax_label, buf);
    snprintf(buf, sizeof(buf), "max c%d", c->max_idx + 1);
    lv_label_set_text(s_max_label, buf);

    lv_label_set_text(s_ble_chip, b->ble_up ? "BLE UP" : "BLE DOWN");
    lv_obj_set_style_text_color(s_ble_chip, ui_c(b->ble_up ? C_GREEN : C_MUTED), 0);
    lv_label_set_text(s_ble_btn_label, b->ble_up ? "PAUSE BLE" : "RESUME BLE");
    lv_obj_set_style_text_color(s_ble_btn_label, ui_c(b->ble_up ? C_AMBER : C_GREEN), 0);

    if(b->alarm_count > 0) {
        char abuf[128] = "";
        for(int i = 0; i < b->alarm_count; i++) {
            if(i > 0) strncat(abuf, " | ", sizeof(abuf) - strlen(abuf) - 1);
            strncat(abuf, b->alarms[i], sizeof(abuf) - strlen(abuf) - 1);
        }
        lv_label_set_text(s_alarm_label, abuf);
        lv_obj_remove_flag(s_alarm_box, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        lv_obj_add_flag(s_alarm_box, LV_OBJ_FLAG_HIDDEN);
    }

    if(b->stale) lv_obj_remove_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_stale_tag, LV_OBJ_FLAG_HIDDEN);
}

/* Destroy-on-leave: free the (non-child) refresh timer and drop s_screen. */
static void ui_battery_on_delete(lv_event_t *e)
{
    lv_timer_delete((lv_timer_t *)lv_event_get_user_data(e));
    s_screen = NULL;
}

/* ----- build ------------------------------------------------------ */

lv_obj_t *ui_battery_create(lv_obj_t *screen)
{
    const ui_scale_t *sc = ui_scale();
    s_screen = screen;

    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, sc->hor_res, sc->ver_res);
    lv_obj_set_style_bg_color(screen, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_header(screen);

    lv_obj_t *content = lv_obj_create(screen);
    lv_obj_remove_style_all(content);
    lv_obj_set_size(content, sc->hor_res, sc->ver_res - sc->status_bar_h);
    lv_obj_align(content, LV_ALIGN_TOP_LEFT, 0, sc->status_bar_h);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(content, sc->pad_screen, 0);
    lv_obj_set_style_pad_row(content, sc->gap, 0);
    lv_obj_set_scroll_dir(content, LV_DIR_VER);

    /* proportional metrics for the two sizes */
    int32_t inner_w   = sc->hor_res - 2 * sc->pad_screen;
    int32_t gauge_sz  = (int32_t)(sc->hor_res * 0.28f);
    int32_t col_met_w = (int32_t)(inner_w * 0.20f);
    int32_t col_tmp_w = (int32_t)(inner_w * 0.20f);
    int32_t col_sts_w = (int32_t)(inner_w * 0.20f);   /* room for the bigger 14px CHG/DCHG/BAL */

    /* alarm banner (first, so it shows at the top when active) */
    s_alarm_box = lv_obj_create(content);
    lv_obj_remove_style_all(s_alarm_box);
    lv_obj_set_width(s_alarm_box, LV_PCT(100));
    lv_obj_set_height(s_alarm_box, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(s_alarm_box, ui_c(C_RED), 0);
    lv_obj_set_style_bg_opa(s_alarm_box, LV_OPA_40, 0);
    lv_obj_set_style_radius(s_alarm_box, 4, 0);
    lv_obj_set_style_pad_all(s_alarm_box, 4, 0);
    lv_obj_add_flag(s_alarm_box, LV_OBJ_FLAG_HIDDEN);
    s_alarm_label = lv_label_create(s_alarm_box);
    lv_label_set_text(s_alarm_label, "");
    lv_obj_set_style_text_font(s_alarm_label, sc->font_label, 0);
    lv_obj_set_style_text_color(s_alarm_label, ui_c(C_WHITE), 0);
    lv_label_set_long_mode(s_alarm_label, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_alarm_label, LV_PCT(100));

    /* ---- top row: gauge | metrics | temps | status ---- */
    lv_obj_t *top = lv_obj_create(content);
    lv_obj_remove_style_all(top);
    lv_obj_set_width(top, LV_PCT(100));
    lv_obj_set_height(top, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_remove_flag(top, LV_OBJ_FLAG_SCROLLABLE);

    /* gauge holder (plain — ui_gauge uses absolute alignment) + Ah under it */
    /* Ah readout: font_title (20px), not font_value (28px) — a 3-digit
     * "408 Ah" at 28px is wider than the gauge holder and clipped on
     * both sides; 20px fits inside gauge_sz uncut. */
    const lv_font_t *ah_font = sc->font_title;
    lv_obj_t *gh = lv_obj_create(top);
    lv_obj_remove_style_all(gh);
    int32_t gh_h = gauge_sz / 2 + sc->font_title->line_height + ah_font->line_height + sc->font_label->line_height + 8;
    lv_obj_set_size(gh, gauge_sz, gh_h);
    lv_obj_remove_flag(gh, LV_OBJ_FLAG_SCROLLABLE);
    ui_gauge_create(&s_gauge, gh, gauge_sz, sc->font_title, sc->font_label);
    /* nudge the gauge's E/F end labels down a touch (owner request) */
    lv_obj_set_style_translate_y(s_gauge.e_label, 7, 0);
    lv_obj_set_style_translate_y(s_gauge.f_label, 7, 0);

    int32_t ah_y = gauge_sz / 2 + sc->font_title->line_height + 2;
    s_ah_label = lv_label_create(gh);
    lv_label_set_text(s_ah_label, "-- Ah");
    lv_obj_set_style_text_font(s_ah_label, ah_font, 0);
    lv_obj_set_style_text_color(s_ah_label, ui_c(C_WHITE), 0);
    lv_obj_align(s_ah_label, LV_ALIGN_TOP_MID, 0, ah_y);

    lv_obj_t *ah_sub = lv_label_create(gh);
    lv_label_set_text(ah_sub, "remaining");
    lv_obj_set_style_text_font(ah_sub, sc->font_label, 0);
    lv_obj_set_style_text_color(ah_sub, ui_c(C_MUTED), 0);
    lv_obj_align(ah_sub, LV_ALIGN_TOP_MID, 0, ah_y + ah_font->line_height);

    /* metrics column */
    lv_obj_t *met = col_container(top, col_met_w);
    s_volts_label = val_label(met, sc->font_title, C_WHITE);
    s_amps_label  = val_label(met, sc->font_label, C_STEEL);
    s_watts_label = val_label(met, sc->font_label, C_STEEL);
    s_cyc_label   = val_label(met, sc->font_label, C_MUTED);
    s_soh_label   = val_label(met, sc->font_label, C_MUTED);

    /* temps column */
    lv_obj_t *tmp = col_container(top, col_tmp_w);
    s_t1_label  = val_label(tmp, sc->font_label, C_WHITE);
    s_t2_label  = val_label(tmp, sc->font_label, C_WHITE);
    s_mos_label = val_label(tmp, sc->font_label, C_WHITE);

    /* status column (far right): CHG / DCHG / BAL (short so they don't
     * squeeze the metrics/cell columns) */
    lv_obj_t *sts = col_container(top, col_sts_w);
    lv_obj_set_style_pad_row(sts, 3, 0);
    s_chg_pill = status_pill(sts, "CHG");
    s_dis_pill = status_pill(sts, "DCHG");
    s_bal_pill = status_pill(sts, "BAL");

    /* ---- bottom row: cell rectangles | delta + pause button ---- */
    lv_obj_t *bottom = lv_obj_create(content);
    lv_obj_remove_style_all(bottom);
    lv_obj_set_width(bottom, LV_PCT(100));
    lv_obj_set_flex_grow(bottom, 1);
    lv_obj_set_flex_flow(bottom, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bottom, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(bottom, LV_OBJ_FLAG_SCROLLABLE);

    /* cell bars container */
    lv_obj_t *bars = lv_obj_create(bottom);
    lv_obj_remove_style_all(bars);
    lv_obj_set_size(bars, (int32_t)(inner_w * 0.55f), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(bars, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bars, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(bars, LV_OBJ_FLAG_SCROLLABLE);

    int32_t bar_w = (int32_t)(sc->hor_res * 0.075f);
    int32_t bar_h = (int32_t)(sc->ver_res * 0.24f);   /* trimmed to make room for the per-cell voltage above */
    for(int i = 0; i < 8; i++) {
        lv_obj_t *cc = lv_obj_create(bars);
        lv_obj_remove_style_all(cc);
        lv_obj_set_size(cc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(cc, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(cc, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(cc, 2, 0);
        lv_obj_remove_flag(cc, LV_OBJ_FLAG_SCROLLABLE);
        s_cell_col[i] = cc;

        /* per-cell voltage, small font, sits above the bar */
        lv_obj_t *vl = lv_label_create(cc);
        lv_label_set_text(vl, "-.--");
        lv_obj_set_style_text_font(vl, sc->font_small, 0);
        lv_obj_set_style_text_color(vl, ui_c(C_STEEL), 0);
        s_cell_v[i] = vl;

        lv_obj_t *bar = lv_bar_create(cc);
        lv_obj_set_size(bar, bar_w, bar_h);
        lv_bar_set_range(bar, CELL_MV_EMPTY, CELL_MV_FULL);
        lv_bar_set_value(bar, CELL_MV_EMPTY, LV_ANIM_OFF);
        /* square corners + explicit full border so all four sides of the
         * thin cell outline render (radius rounding dropped the top edge). */
        lv_obj_set_style_radius(bar, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(bar, 0, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(bar, ui_c(C_DIM), LV_PART_MAIN);
        lv_obj_set_style_border_width(bar, 1, LV_PART_MAIN);      /* thin cell outline */
        lv_obj_set_style_border_color(bar, ui_c(C_MUTED), LV_PART_MAIN);
        lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_FULL, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, ui_c(C_STEEL), LV_PART_INDICATOR);
        s_cell_bar[i] = bar;

        char cbuf[8];
        snprintf(cbuf, sizeof(cbuf), "c%d", i + 1);
        lv_obj_t *cl = lv_label_create(cc);
        lv_label_set_text(cl, cbuf);
        lv_obj_set_style_text_font(cl, sc->font_label, 0);
        lv_obj_set_style_text_color(cl, ui_c(C_MUTED), 0);
    }

    /* right side: delta / min-max readout + PAUSE BLE button */
    lv_obj_t *side = lv_obj_create(bottom);
    lv_obj_remove_style_all(side);
    lv_obj_set_size(side, (int32_t)(inner_w * 0.40f), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(side, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(side, 4, 0);
    lv_obj_remove_flag(side, LV_OBJ_FLAG_SCROLLABLE);

    s_delta_label = val_label(side, sc->font_label, C_WHITE);
    lv_label_set_text(s_delta_label, "delta --mV");

    /* min/max readout as a color legend: two labels side by side, min blue,
     * max orange, mirroring the colored per-cell voltage labels. */
    lv_obj_t *legend = lv_obj_create(side);
    lv_obj_remove_style_all(legend);
    lv_obj_set_size(legend, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(legend, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(legend, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(legend, 8, 0);
    lv_obj_remove_flag(legend, LV_OBJ_FLAG_SCROLLABLE);
    s_minmax_label = val_label(legend, sc->font_label, C_BLUE);
    lv_label_set_text(s_minmax_label, "min --");
    s_max_label = val_label(legend, sc->font_label, C_ORANGE);
    lv_label_set_text(s_max_label, "max --");

    lv_obj_t *pause_btn = lv_obj_create(side);
    lv_obj_remove_style_all(pause_btn);
    lv_obj_set_style_bg_color(pause_btn, ui_c(C_DIM), 0);
    lv_obj_set_style_bg_opa(pause_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pause_btn, 4, 0);
    lv_obj_set_size(pause_btn, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(pause_btn, 8, 0);
    lv_obj_set_style_pad_ver(pause_btn, 3, 0);
    lv_obj_add_flag(pause_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(pause_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(pause_btn, pause_ble_cb, LV_EVENT_CLICKED, NULL);
    s_ble_btn_label = lv_label_create(pause_btn);
    lv_label_set_text(s_ble_btn_label, "PAUSE BLE");
    lv_obj_set_style_text_font(s_ble_btn_label, sc->font_label, 0);
    lv_obj_set_style_text_color(s_ble_btn_label, ui_c(C_AMBER), 0);

    lv_timer_t *timer = lv_timer_create(refresh_cb, 100, NULL);
    lv_obj_add_event_cb(screen, ui_battery_on_delete, LV_EVENT_DELETE, timer);
    data_store_mark_dirty(DS_DIRTY_BATTERY | DS_DIRTY_CELLS | DS_DIRTY_NODES);

    return screen;
}
