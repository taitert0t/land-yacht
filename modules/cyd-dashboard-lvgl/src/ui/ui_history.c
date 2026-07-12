/**
 * ui_history.c — SCREEN_HISTORY: TEMP HISTORY line-chart drill-down.
 *
 * Implements the CYD side of docs/logging-design.md §6 (history query/
 * reply protocol): a series selector (IN/OUT/BATT -> temp/inside,outside,
 * battery), a window selector (24H/7D/30D), and a chart of up to
 * DS_HIST_MAX points fed from data_store()->history. The screen never
 * talks MQTT itself — it only calls data_store_commands()->history_request()
 * and polls data_store() on its own refresh timer, same pattern as every
 * other detail screen (ui_fuel.c, ui_system.c).
 *
 * OOM law (DECISIONS.md §4): this screen mallocs ONE extra buffer (the
 * chart's ext y-array) beyond the usual lv_obj tree; it is freed on
 * LV_EVENT_DELETE alongside the refresh timer, matching ui_tank's mask
 * lifecycle and every other screen's timer teardown.
 */

#include "ui_history.h"
#include "ui_scale.h"
#include "ui_theme.h"
#include "ui_nav.h"
#include "../data/data_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static lv_obj_t *s_screen;
static lv_obj_t *s_chart;
static lv_chart_series_t *s_series;
static int32_t *s_chart_buf;      /* malloc'd DS_HIST_MAX-int32 ext y-array */
static lv_obj_t *s_waiting_label;
static lv_obj_t *s_hi_label, *s_lo_label;
static lv_obj_t *s_series_btn[3];
static lv_obj_t *s_window_btn[3];

static int s_sel_series;   /* 0=IN, 1=OUT, 2=BATT */
static int s_sel_window;   /* 0=24h, 1=7d, 2=30d */

static const char *SERIES_TOPIC[3] = { "temp/inside", "temp/outside", "temp/battery" };
static const char *SERIES_LABEL[3] = { "IN", "OUT", "BATT" };
static const uint32_t SERIES_COLOR[3] = { C_BLUE, C_GREEN, C_ORANGE };

static const char *WINDOW_STR[3]   = { "24h", "7d", "30d" };
static const char *WINDOW_LABEL[3] = { "24H", "7D", "30D" };

static void back_cb(lv_event_t *e) { LV_UNUSED(e); ui_nav_go(UI_SCREEN_MAIN); }

static inline float centic_to_f(int16_t centic)
{
    return (centic / 100.0f) * 9.0f / 5.0f + 32.0f;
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
    lv_label_set_text(title, "TEMP HISTORY");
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

    return bar;
}

/* Small pill button used for both the series row and the window row.
 * Stashes its label in user_data so set_btn_active() can recolor both
 * bg + text without a second lookup table. */
static lv_obj_t *build_selector_btn(lv_obj_t *parent, const char *text, int32_t w, int32_t h)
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

/* Selected = green pill / dark text (same law as the BATTERY tile's
 * bar-fill label at >30%, ui_main.c); unselected = the house muted
 * dim-button default. */
static void set_btn_active(lv_obj_t *btn, bool active)
{
    lv_obj_t *label = (lv_obj_t *)lv_obj_get_user_data(btn);
    if(active) {
        lv_obj_set_style_bg_color(btn, ui_c(C_GREEN), 0);
        lv_obj_set_style_text_color(label, ui_c(C_BG), 0);
    }
    else {
        lv_obj_set_style_bg_color(btn, ui_c(C_DIM), 0);
        lv_obj_set_style_text_color(label, ui_c(C_MUTED), 0);
    }
}

static void update_selector_styles(void)
{
    for(int i = 0; i < 3; i++) set_btn_active(s_series_btn[i], i == s_sel_series);
    for(int i = 0; i < 3; i++) set_btn_active(s_window_btn[i], i == s_sel_window);
    if(s_series) lv_chart_set_series_color(s_chart, s_series, ui_c(SERIES_COLOR[s_sel_series]));
}

/* Issue a fresh history request for whatever is currently selected. The
 * data layer (main_sim.c mock / main_cyd.cpp MQTT reassembly) owns the
 * re-request-on-timeout behavior; this screen only ever asks once per
 * selection change and then polls data_store() for the answer. */
static void request_current(void)
{
    const data_store_commands_t *cmd = data_store_commands();
    if(cmd->history_request) {
        cmd->history_request(SERIES_TOPIC[s_sel_series], WINDOW_STR[s_sel_window]);
    }
}

static void series_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if(idx == s_sel_series) return;
    s_sel_series = idx;
    update_selector_styles();
    request_current();
}

static void window_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if(idx == s_sel_window) return;
    s_sel_window = idx;
    update_selector_styles();
    request_current();
}

/* Unconditional refresh while active — see the refresh-strategy note in
 * ui_main.c (dirty bits are not consumed by screens). Re-copies the whole
 * DS_HIST_MAX buffer every tick; that's ~300 int16->int32 conversions,
 * cheap enough at a slow (150ms) cadence even on the CYD. */
static void refresh_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if(lv_screen_active() != s_screen) return;

    dashboard_values_t *v = data_store();
    ds_history_t *h = &v->history;

    bool match = h->n > 0 &&
                 strcmp(h->series, SERIES_TOPIC[s_sel_series]) == 0 &&
                 h->window == (uint8_t)s_sel_window;

    if(!match || !h->complete) {
        lv_obj_remove_flag(s_waiting_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_chart, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    lv_obj_add_flag(s_waiting_label, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_chart, LV_OBJ_FLAG_HIDDEN);

    uint16_t n = h->n > DS_HIST_MAX ? DS_HIST_MAX : h->n;
    int32_t vmin = INT32_MAX, vmax = INT32_MIN;
    for(uint16_t i = 0; i < DS_HIST_MAX; i++) {
        if(i >= n || h->v[i] == DS_HIST_GAP) {
            s_chart_buf[i] = LV_CHART_POINT_NONE;
            continue;
        }
        int32_t fdeg = (int32_t)lroundf(centic_to_f(h->v[i]));
        s_chart_buf[i] = fdeg;
        if(fdeg < vmin) vmin = fdeg;
        if(fdeg > vmax) vmax = fdeg;
    }

    char buf[16];
    if(vmin == INT32_MAX) {           /* every bucket was a gap */
        vmin = 0; vmax = 100;
        lv_label_set_text(s_hi_label, "--");
        lv_label_set_text(s_lo_label, "--");
    }
    else {
        snprintf(buf, sizeof(buf), "%d\xC2\xB0" "F", (int)vmax);
        lv_label_set_text(s_hi_label, buf);
        snprintf(buf, sizeof(buf), "%d\xC2\xB0" "F", (int)vmin);
        lv_label_set_text(s_lo_label, buf);
    }

    int32_t pad = (vmax > vmin) ? 2 : 5;   /* flat series still gets visible headroom */
    lv_chart_set_axis_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, vmin - pad, vmax + pad);
    lv_chart_refresh(s_chart);
}

/* Destroy-on-leave: free the (non-child) refresh timer AND the malloc'd
 * chart ext-array — the chart object itself is a screen child and is
 * freed by lv_obj_delete(screen), but its ext y-array is our own heap
 * block and LVGL never touches it. */
static void ui_history_on_delete(lv_event_t *e)
{
    lv_timer_delete((lv_timer_t *)lv_event_get_user_data(e));
    if(s_chart_buf) {
        free(s_chart_buf);
        s_chart_buf = NULL;
    }
    s_chart = NULL;
    s_series = NULL;
    s_waiting_label = NULL;
    s_hi_label = NULL;
    s_lo_label = NULL;
    s_screen = NULL;
}

lv_obj_t *ui_history_create(lv_obj_t *screen)
{
    const ui_scale_t *sc = ui_scale();
    s_screen = screen;
    s_sel_series = 0;   /* always opens on IN / 24H — matches contract default */
    s_sel_window = 0;

    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, sc->hor_res, sc->ver_res);
    lv_obj_set_style_bg_color(screen, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_header(screen);

    /* series selector row, directly under the header */
    int32_t sel_h = sc->font_label->line_height + 8;
    int32_t sel_y = sc->status_bar_h + 4;
    int32_t btn_w = (sc->hor_res - sc->pad_screen * 2 - sc->gap * 2) / 3;
    for(int i = 0; i < 3; i++) {
        lv_obj_t *btn = build_selector_btn(screen, SERIES_LABEL[i], btn_w, sel_h);
        lv_obj_set_pos(btn, sc->pad_screen + i * (btn_w + sc->gap), sel_y);
        lv_obj_add_event_cb(btn, series_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_series_btn[i] = btn;
    }

    /* window selector row, footer */
    int32_t win_h = sc->footer_h;
    int32_t win_y = sc->ver_res - win_h - sc->pad_screen;
    for(int i = 0; i < 3; i++) {
        lv_obj_t *btn = build_selector_btn(screen, WINDOW_LABEL[i], btn_w, win_h);
        lv_obj_set_pos(btn, sc->pad_screen + i * (btn_w + sc->gap), win_y);
        lv_obj_add_event_cb(btn, window_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_window_btn[i] = btn;
    }

    /* chart fills the remaining middle band */
    int32_t chart_y = sel_y + sel_h + 4;
    int32_t chart_h = win_y - 4 - chart_y;
    lv_obj_t *chart = lv_chart_create(screen);
    lv_obj_set_pos(chart, sc->pad_screen, chart_y);
    lv_obj_set_size(chart, sc->hor_res - sc->pad_screen * 2, chart_h);
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, DS_HIST_MAX);
    lv_chart_set_div_line_count(chart, 4, 0);
    lv_obj_set_style_bg_color(chart, ui_c(C_SURFACE), 0);
    lv_obj_set_style_bg_opa(chart, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chart, 0, 0);
    lv_obj_set_style_line_color(chart, ui_c(C_BORDER), LV_PART_MAIN);
    lv_obj_set_style_size(chart, 0, 0, LV_PART_INDICATOR);  /* no point markers, line only */
    lv_obj_remove_flag(chart, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(chart, LV_OBJ_FLAG_HIDDEN);   /* shown once refresh_cb confirms data */
    s_chart = chart;

    /* Malloc'd ext y-array (freed in ui_history_on_delete — see OOM law
     * note above); every slot starts as "no point" so a partial reply
     * never draws garbage in the un-filled tail. */
    s_chart_buf = (int32_t *)malloc(sizeof(int32_t) * DS_HIST_MAX);
    for(int i = 0; i < DS_HIST_MAX; i++) s_chart_buf[i] = LV_CHART_POINT_NONE;

    lv_chart_series_t *series = lv_chart_add_series(chart, ui_c(SERIES_COLOR[0]), LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_series_ext_y_array(chart, series, s_chart_buf);
    s_series = series;

    lv_obj_t *hi = lv_label_create(chart);
    lv_obj_set_style_text_font(hi, sc->font_small, 0);
    lv_obj_set_style_text_color(hi, ui_c(C_MUTED), 0);
    lv_obj_align(hi, LV_ALIGN_TOP_RIGHT, -4, 2);
    lv_label_set_text(hi, "--");
    s_hi_label = hi;

    lv_obj_t *lo = lv_label_create(chart);
    lv_obj_set_style_text_font(lo, sc->font_small, 0);
    lv_obj_set_style_text_color(lo, ui_c(C_MUTED), 0);
    lv_obj_align(lo, LV_ALIGN_BOTTOM_RIGHT, -4, -2);
    lv_label_set_text(lo, "--");
    s_lo_label = lo;

    /* waiting-for-data overlay: a SIBLING of the chart (not a child) —
     * it must stay visible while the chart itself is hidden, and a
     * hidden parent hides its children in LVGL. Sized/positioned to
     * sit centered over the chart's area instead. */
    lv_obj_t *waiting = lv_label_create(screen);
    lv_label_set_text(waiting, "waiting for data...");
    lv_obj_set_style_text_font(waiting, sc->font_label, 0);
    lv_obj_set_style_text_color(waiting, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_align(waiting, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(waiting, sc->hor_res - sc->pad_screen * 2);
    lv_obj_set_pos(waiting, sc->pad_screen, chart_y + chart_h / 2 - sc->font_label->line_height / 2);
    s_waiting_label = waiting;

    update_selector_styles();

    lv_timer_t *timer = lv_timer_create(refresh_cb, 150, NULL);
    lv_obj_add_event_cb(screen, ui_history_on_delete, LV_EVENT_DELETE, timer);

    request_current();

    return screen;
}
