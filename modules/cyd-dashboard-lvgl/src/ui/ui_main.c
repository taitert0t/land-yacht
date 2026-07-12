/**
 * ui_main.c — SCREEN_MAIN, faithful port of contract §1.A.
 *
 * New behavior vs legacy (intended per contract §0/§5): tiles now
 * navigate to detail screens on tap (DIESEL->FUEL, FRESH+GRAY->WATER,
 * BATTERY->BATTERY, SYSTEM->SYSTEM); mode-bar LIGHTING/ACCESS/+MORE
 * are visibly disabled with a "SOON" tag instead of silent no-ops;
 * BATTERY tile is fed by real bms data, never the legacy fake
 * `20.0 + pct/100*9.6` voltage formula; tiles whose backing node is
 * stale dim to 40% opacity with a small STALE tag.
 */

#include "ui_main.h"
#include "ui_scale.h"
#include "ui_theme.h"
#include "ui_toast.h"
#include "ui_gauge.h"
#include "ui_tank.h"
#include "ui_nav.h"
#include "ui_sleep.h"
#include "../data/data_store.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static lv_obj_t *s_screen;
static lv_obj_t *s_clock_label;
static lv_obj_t *s_alert_row;

static ui_gauge_t s_diesel;
static lv_obj_t  *s_diesel_tile, *s_diesel_stale;

static ui_tank_t  s_fresh, s_gray;
static lv_obj_t  *s_fresh_tile, *s_fresh_stale, *s_fresh_readout;
static lv_obj_t  *s_gray_tile,  *s_gray_stale,  *s_gray_readout;

static lv_obj_t *s_temp_value[3];
static lv_obj_t *s_temp_row[3];

static lv_obj_t *s_batt_tile, *s_batt_stale, *s_batt_bar, *s_batt_pct_label, *s_batt_volts_label;

static lv_obj_t *s_sys_dot[DS_NODE_COUNT];
static const char *s_sys_name[DS_NODE_COUNT] = {
    "WiFi", "MQTT", "Fuel", "Water", "Door", "Gyro", "Temp", "Power"
};

/*----------------------------------------------------------
 * helpers
 *--------------------------------------------------------*/

static void border_bottom(lv_obj_t *o)
{
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(o, ui_c(C_BORDER), 0);
    lv_obj_set_style_border_width(o, 1, 0);
}

static void border_right(lv_obj_t *o)
{
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_color(o, ui_c(C_BORDER), 0);
    lv_obj_set_style_border_width(o, 1, 0);
}

static void border_right_bottom(lv_obj_t *o)
{
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_RIGHT | LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(o, ui_c(C_BORDER), 0);
    lv_obj_set_style_border_width(o, 1, 0);
}

static lv_obj_t *stale_tag_create(lv_obj_t *tile)
{
    lv_obj_t *tag = lv_label_create(tile);
    lv_label_set_text(tag, "STALE");
    lv_obj_set_style_text_color(tag, ui_c(C_RED), 0);
    lv_obj_add_flag(tag, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_align(tag, LV_ALIGN_TOP_RIGHT, -2, 2);
    lv_obj_add_flag(tag, LV_OBJ_FLAG_HIDDEN);
    return tag;
}

static void apply_stale(lv_obj_t *tile, lv_obj_t *tag, bool stale)
{
    lv_obj_set_style_opa(tile, stale ? LV_OPA_40 : LV_OPA_COVER, 0);
    if(stale) lv_obj_remove_flag(tag, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(tag, LV_OBJ_FLAG_HIDDEN);
}

static void nav_cb(lv_event_t *e)
{
    ui_screen_id_t id = (ui_screen_id_t)(intptr_t)lv_event_get_user_data(e);
    ui_nav_go(id);
}

/* Whole-tile tap: ui_tank/ui_gauge build sub-objects (arc, bar, mask
 * images, pills) that are clickable-by-default and swallow the press
 * before it can bubble to the tile's CLICKED handler. Strip CLICKABLE
 * from every descendant so a tap anywhere on the tile — droplet, poo,
 * gauge, number — passes up to the (still-clickable) tile itself. */
static void strip_child_clicks(lv_obj_t *obj)
{
    uint32_t n = lv_obj_get_child_count(obj);
    for(uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(obj, i);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE);
        strip_child_clicks(c);
    }
}

static void soon_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    ui_toast_show(s_screen, "COMING SOON", C_AMBER);
}

/* [zz] header target — legacy sleep button (cyd-dashboard main.cpp
 * ~line 1022): immediate backlight-off + input shield; the next tap
 * wakes the screen and is consumed by the shield. */
static void sleep_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    ui_sleep_now();
}

/*----------------------------------------------------------
 * status bar
 *--------------------------------------------------------*/

static void build_status_bar(lv_obj_t *parent)
{
    const ui_scale_t *sc = ui_scale();

    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, sc->hor_res, sc->status_bar_h);
    lv_obj_align(bar, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_color(bar, ui_c(C_SURFACE), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    border_bottom(bar);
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

    s_clock_label = lv_label_create(bar);
    lv_label_set_text(s_clock_label, "");
    lv_obj_set_style_text_color(s_clock_label, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(s_clock_label, sc->font_label, 0);
    lv_obj_align(s_clock_label, LV_ALIGN_RIGHT_MID, -34, 0);

    lv_obj_t *zz = lv_label_create(bar);
    lv_label_set_text(zz, "[zz]");
    lv_obj_set_style_text_color(zz, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(zz, sc->font_label, 0);
    lv_obj_align(zz, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_add_flag(zz, LV_OBJ_FLAG_CLICKABLE);
    /* legacy hit zone was a generous corner region (sx>288, sy<18) —
     * extend the label's click area so the whole corner works. */
    lv_obj_set_ext_click_area(zz, 8);
    lv_obj_add_event_cb(zz, sleep_cb, LV_EVENT_CLICKED, NULL);
}

/*----------------------------------------------------------
 * alert bar
 *--------------------------------------------------------*/

static void build_alert_bar(lv_obj_t *parent)
{
    const ui_scale_t *sc = ui_scale();

    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, sc->hor_res, sc->alert_bar_h);
    lv_obj_align(bar, LV_ALIGN_TOP_LEFT, 0, sc->status_bar_h);
    lv_obj_set_style_bg_color(bar, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    border_bottom(bar);
    lv_obj_set_style_pad_left(bar, sc->pad_tile, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, 8, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    s_alert_row = bar;
}

typedef struct { const char *text; uint32_t color; } alert_item_t;

static int build_alert_items(alert_item_t *items, int max)
{
    dashboard_values_t *d = data_store();
    int n = 0;

    if(d->fuel_pct >= 0 && d->fuel_pct < 15 && n < max)      { items[n].text = "~DIESEL"; items[n].color = C_RED; n++; }
    else if(d->fuel_pct >= 15 && d->fuel_pct < 25 && n < max){ items[n].text = "^DIESEL"; items[n].color = C_ORANGE; n++; }

    if(d->fresh_pct >= 0 && d->fresh_pct < 15 && n < max)       { items[n].text = "~FRESH"; items[n].color = C_RED; n++; }
    else if(d->fresh_pct >= 15 && d->fresh_pct < 25 && n < max) { items[n].text = "^FRESH"; items[n].color = C_ORANGE; n++; }

    if(d->gray_pct >= 85 && n < max)                            { items[n].text = "~GRAY"; items[n].color = C_RED; n++; }
    else if(d->gray_pct >= 75 && d->gray_pct < 85 && n < max)   { items[n].text = "^GRAY"; items[n].color = C_ORANGE; n++; }

    float bp = d->battery.soc_pct;
    if(bp >= 0 && bp < 15 && n < max)      { items[n].text = "~BATT"; items[n].color = C_RED; n++; }
    else if(bp >= 15 && bp < 25 && n < max){ items[n].text = "^BATT"; items[n].color = C_ORANGE; n++; }

    if(d->temp_batt_f > 113 && n < max) { items[n].text = "~BATT TEMP"; items[n].color = C_RED; n++; }

    return n;
}

static void refresh_alert_bar(void)
{
    const ui_scale_t *sc = ui_scale();

    alert_item_t items[6];
    int n = build_alert_items(items, 6);

    /* only rebuild children when the alert set actually changed */
    static char last_sig[96];
    char sig[96] = "";
    for(int i = 0; i < n; i++) {
        strncat(sig, items[i].text, sizeof(sig) - strlen(sig) - 1);
        strncat(sig, ";", sizeof(sig) - strlen(sig) - 1);
    }
    if(strcmp(sig, last_sig) == 0) return;
    strcpy(last_sig, sig);

    lv_obj_clean(s_alert_row);

    if(n == 0) {
        lv_obj_t *ok = lv_label_create(s_alert_row);
        lv_label_set_text(ok, "-- ALL SYSTEMS OK --");
        lv_obj_set_style_text_color(ok, ui_c(C_DIM), 0);
        lv_obj_set_style_text_font(ok, sc->font_label, 0);
        return;
    }

    for(int i = 0; i < n; i++) {
        if(i > 0) {
            lv_obj_t *pipe = lv_label_create(s_alert_row);
            lv_label_set_text(pipe, "|");
            lv_obj_set_style_text_color(pipe, ui_c(C_BORDER), 0);
            lv_obj_set_style_text_font(pipe, sc->font_label, 0);
        }
        lv_obj_t *lab = lv_label_create(s_alert_row);
        lv_label_set_text(lab, items[i].text);
        lv_obj_set_style_text_color(lab, ui_c(items[i].color), 0);
        lv_obj_set_style_text_font(lab, sc->font_label, 0);
    }
}

/*----------------------------------------------------------
 * DIESEL / FRESH / GRAY top row
 *--------------------------------------------------------*/

/* Thin green vertical bar dropped into a flex row between two tiles that
 * should read as separate (FRESH | GRAY). Takes ~2px of row width. */
static void row_divider(lv_obj_t *row)
{
    lv_obj_t *d = lv_obj_create(row);
    lv_obj_remove_style_all(d);
    lv_obj_set_width(d, 2);
    lv_obj_set_height(d, LV_PCT(100));
    lv_obj_set_style_bg_color(d, ui_c(C_GREEN), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_remove_flag(d, LV_OBJ_FLAG_SCROLLABLE);
}

static lv_obj_t *tile_base(lv_obj_t *row, int32_t grow)
{
    lv_obj_t *t = lv_obj_create(row);
    lv_obj_remove_style_all(t);
    lv_obj_set_width(t, 0);
    lv_obj_set_height(t, LV_PCT(100));
    lv_obj_set_flex_grow(t, grow);
    lv_obj_set_style_bg_color(t, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE);
    return t;
}

static void build_diesel_tile(lv_obj_t *row)
{
    const ui_scale_t *sc = ui_scale();
    lv_obj_t *t = tile_base(row, 22);
    border_right_bottom(t);
    lv_obj_set_style_pad_all(t, sc->pad_tile, 0);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)UI_SCREEN_FUEL);

    lv_obj_t *lab = lv_label_create(t);
    lv_label_set_text(lab, "DIESEL");
    lv_obj_set_style_text_color(lab, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(lab, sc->font_label, 0);

    /* gauge lives in its own holder below the caption (flex-flowed,
     * flex_grow fills the rest of the tile) so ui_gauge's internal
     * TOP_MID/TOP_LEFT/TOP_RIGHT alignments (relative to (0,0) of its
     * immediate parent) land in the right place with zero manual
     * offset math. */
    lv_obj_t *holder = lv_obj_create(t);
    lv_obj_remove_style_all(holder);
    lv_obj_set_width(holder, LV_PCT(100));
    lv_obj_set_flex_grow(holder, 1);
    lv_obj_remove_flag(holder, LV_OBJ_FLAG_SCROLLABLE);

    int32_t gauge_size = sc->hor_res / 3;
    if(gauge_size > (int32_t)(sc->ver_res * 0.4f)) gauge_size = (int32_t)(sc->ver_res * 0.4f);
    ui_gauge_create(&s_diesel, holder, gauge_size, sc->font_title, sc->font_label);

    /* ui_gauge stacks % / E-F / FILLING downward from the arc, which pushed
     * the FILLING banner off the bottom of this short tile. Re-flow for the
     * diesel instance (leaving the shared widget's defaults for FUEL/BATTERY):
     *   - % rides UP into the arc bowl (centred on the diameter, clear of the
     *     stroke at centre-x, and noticeably above the E/F line),
     *   - E/F sit just below the arc's bottom edge (nudged up a touch),
     *   - the FILLING banner anchors to the BOTTOM of the holder so it stays
     *     fully inside the tile when filling. E/F hug the side edges and the
     *     banner is centred, so their bands don't collide. */
    {
        int32_t gw = gauge_size > 16 ? gauge_size - 8 : gauge_size;
        int32_t mid_y = gw / 2;
        int32_t line_w = gw / 11; if(line_w < 2) line_w = 2;
        /* Push the WHOLE gauge assembly (arc + E/F + %) down so the arc's
         * top edge clears the "DIESEL" title above it. The FILLING banner
         * already moved to the tile bottom, so there's room below. */
        int32_t dy = 10;
        int32_t ef_y  = mid_y + line_w / 2 + 2 + dy;
        int32_t pct_y = mid_y - sc->font_title->line_height / 2 - 2 + dy;
        lv_obj_align(s_diesel.arc, LV_ALIGN_TOP_MID, 0, dy);
        lv_obj_align(s_diesel.e_label, LV_ALIGN_TOP_LEFT,  0, ef_y);
        lv_obj_align(s_diesel.f_label, LV_ALIGN_TOP_RIGHT, 0, ef_y);
        lv_obj_align(s_diesel.pct_label, LV_ALIGN_TOP_MID, 0, pct_y);

        /* FILLING: small, RED, attention-grabbing pill hugging its text at
         * the tile bottom (was a full-width green bar). */
        lv_obj_set_width(s_diesel.banner, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(s_diesel.banner, ui_c(C_RED), 0);
        lv_obj_set_style_pad_hor(s_diesel.banner, 5, 0);
        lv_obj_set_style_pad_ver(s_diesel.banner, 1, 0);
        lv_obj_set_style_text_font(s_diesel.banner_label, sc->font_small, 0);
        lv_obj_set_style_text_color(s_diesel.banner_label, ui_c(C_WHITE), 0);
        lv_obj_align(s_diesel.banner, LV_ALIGN_BOTTOM_MID, 0, -2);
    }

    s_diesel_stale = stale_tag_create(t);
    s_diesel_tile = t;
    strip_child_clicks(t);
}

static void build_fresh_tile(lv_obj_t *row)
{
    const ui_scale_t *sc = ui_scale();
    lv_obj_t *t = tile_base(row, 21);
    border_bottom(t);
    lv_obj_set_style_pad_all(t, sc->pad_tile, 0);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)UI_SCREEN_WATER);

    lv_obj_t *lab = lv_label_create(t);
    lv_label_set_text(lab, "FRESH");
    lv_obj_set_style_text_color(lab, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(lab, sc->font_label, 0);
    lv_obj_align(lab, LV_ALIGN_TOP_LEFT, 0, 0);

    s_fresh_readout = lv_label_create(t);
    lv_label_set_text(s_fresh_readout, "--");
    lv_obj_set_style_text_font(s_fresh_readout, sc->font_label, 0);
    lv_obj_align(s_fresh_readout, LV_ALIGN_TOP_RIGHT, 0, 0);

    /* Match the GRAY poo's enlargement (~+60% w / +37% h off the original
     * hor/6 x ver/4) so the two tanks read as a balanced pair. */
    int32_t tank_w = (int32_t)(sc->hor_res * 0.26f);
    int32_t tank_h = (int32_t)(sc->ver_res * 0.34f);
    ui_tank_create(&s_fresh, t, UI_TANK_FRESH, tank_w, tank_h, sc->font_label);
    lv_obj_align(s_fresh.outline, LV_ALIGN_BOTTOM_MID, 0, 0);

    s_fresh_stale = stale_tag_create(t);
    s_fresh_tile = t;
    strip_child_clicks(t);
}

static void build_gray_tile(lv_obj_t *row)
{
    const ui_scale_t *sc = ui_scale();
    lv_obj_t *t = tile_base(row, 21);
    border_bottom(t);
    lv_obj_set_style_pad_all(t, sc->pad_tile, 0);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)UI_SCREEN_WATER);

    lv_obj_t *lab = lv_label_create(t);
    lv_label_set_text(lab, "GRAY");
    lv_obj_set_style_text_color(lab, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(lab, sc->font_label, 0);
    lv_obj_align(lab, LV_ALIGN_TOP_LEFT, 0, 0);

    s_gray_readout = lv_label_create(t);
    lv_label_set_text(s_gray_readout, "--");
    lv_obj_set_style_text_font(s_gray_readout, sc->font_label, 0);
    lv_obj_align(s_gray_readout, LV_ALIGN_TOP_RIGHT, 0, 0);

    /* Poo reads too small with lots of dead space up top — enlarge it
     * ~60-70% within the tile (same ui_tank helper, just a bigger draw
     * size; the mask is regenerated at this size so it stays smooth). */
    int32_t tank_w = (int32_t)(sc->hor_res * 0.26f);
    int32_t tank_h = (int32_t)(sc->ver_res * 0.34f);
    ui_tank_create(&s_gray, t, UI_TANK_GRAY, tank_w, tank_h, sc->font_title);
    lv_obj_align(s_gray.outline, LV_ALIGN_BOTTOM_MID, 0, 0);

    s_gray_stale = stale_tag_create(t);
    s_gray_tile = t;
    strip_child_clicks(t);
}

/*----------------------------------------------------------
 * TEMP / BATTERY / SYSTEM bottom row
 *--------------------------------------------------------*/

static void build_temp_tile(lv_obj_t *row)
{
    const ui_scale_t *sc = ui_scale();
    /* Narrower than before (was 107): the freed width goes to SYSTEM so
     * its 8 labels fit un-truncated. */
    lv_obj_t *t = tile_base(row, 88);
    border_right(t);
    lv_obj_set_style_pad_all(t, sc->pad_tile, 0);
    lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(t, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(t, 2, 0);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)UI_SCREEN_HISTORY);

    lv_obj_t *lab = lv_label_create(t);
    lv_label_set_text(lab, "TEMP");
    lv_obj_set_style_text_color(lab, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(lab, sc->font_label, 0);

    const char *names[3] = { "IN", "OUT", "BATT" };
    for(int i = 0; i < 3; i++) {
        lv_obj_t *pill = lv_obj_create(t);
        lv_obj_remove_style_all(pill);
        lv_obj_set_width(pill, LV_PCT(100));
        lv_obj_set_flex_grow(pill, 1);
        lv_obj_set_style_bg_color(pill, ui_c(C_SURFACE), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, sc->radius / 2, 0);
        lv_obj_set_style_pad_hor(pill, 5, 0);
        lv_obj_remove_flag(pill, LV_OBJ_FLAG_SCROLLABLE);
        s_temp_row[i] = pill;

        /* smaller row text so the tile can shrink (owner req) */
        lv_obj_t *n = lv_label_create(pill);
        lv_label_set_text(n, names[i]);
        lv_obj_set_style_text_color(n, ui_c(C_MUTED), 0);
        lv_obj_set_style_text_font(n, sc->font_small, 0);
        lv_obj_align(n, LV_ALIGN_LEFT_MID, 0, 0);

        lv_obj_t *v = lv_label_create(pill);
        lv_label_set_text(v, "--");
        lv_obj_set_style_text_font(v, sc->font_small, 0);
        lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
        s_temp_value[i] = v;
    }

    strip_child_clicks(t);
}

static void build_battery_tile(lv_obj_t *row)
{
    const ui_scale_t *sc = ui_scale();
    /* Narrowed (was 107) to hand horizontal room to SYSTEM. */
    lv_obj_t *t = tile_base(row, 95);
    border_right(t);
    lv_obj_set_style_pad_all(t, sc->pad_tile, 0);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)UI_SCREEN_BATTERY);

    lv_obj_t *lab = lv_label_create(t);
    lv_label_set_text(lab, "BATTERY");
    lv_obj_set_style_text_color(lab, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(lab, sc->font_label, 0);
    lv_obj_align(lab, LV_ALIGN_TOP_LEFT, 0, 0);

    s_batt_bar = lv_bar_create(t);
    lv_obj_set_size(s_batt_bar, LV_PCT(100), sc->pad_tile * 3);
    lv_obj_align(s_batt_bar, LV_ALIGN_BOTTOM_MID, 0, -2);
    lv_bar_set_range(s_batt_bar, 0, 100);
    lv_obj_set_style_bg_color(s_batt_bar, ui_c(C_DIM), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_batt_bar, ui_c(C_MUTED), LV_PART_INDICATOR);

    s_batt_pct_label = lv_label_create(s_batt_bar);
    lv_label_set_text(s_batt_pct_label, "--");
    lv_obj_center(s_batt_pct_label);

    s_batt_volts_label = lv_label_create(t);
    lv_label_set_text(s_batt_volts_label, "--V");
    lv_obj_set_style_text_color(s_batt_volts_label, ui_c(C_MUTED), 0);
    /* font_small: the narrowed tile is tight. Anchor to the TILE (not the
     * bar via align_to — the bar's flex geometry isn't settled at build
     * time, which pushed the label off-center and clipped it). */
    lv_obj_set_style_text_font(s_batt_volts_label, sc->font_small, 0);
    lv_obj_align(s_batt_volts_label, LV_ALIGN_TOP_MID, 0, sc->font_label->line_height);

    s_batt_stale = stale_tag_create(t);
    s_batt_tile = t;
    strip_child_clicks(t);
}

static void build_system_tile(lv_obj_t *row)
{
    const ui_scale_t *sc = ui_scale();
    /* Widened (was 106) using the room freed by narrowing TEMP+BATTERY,
     * so all 8 node labels render in full. */
    lv_obj_t *t = tile_base(row, 137);
    lv_obj_set_style_pad_all(t, sc->pad_tile, 0);
    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(t, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)UI_SCREEN_SYSTEM);

    lv_obj_t *lab = lv_label_create(t);
    lv_label_set_text(lab, "SYSTEM");
    lv_obj_set_style_text_color(lab, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(lab, sc->font_label, 0);
    lv_obj_align(lab, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *grid = lv_obj_create(t);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, LV_PCT(100), LV_PCT(78));
    lv_obj_align(grid, LV_ALIGN_BOTTOM_MID, 0, 0);
    static int32_t col_dsc[3] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
    static int32_t row_dsc[5] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
    lv_obj_set_grid_dsc_array(grid, col_dsc, row_dsc);
    lv_obj_set_style_pad_column(grid, 3, 0);
    lv_obj_set_style_pad_row(grid, 2, 0);

    for(int i = 0; i < DS_NODE_COUNT; i++) {
        int col = i / 4;
        int r = i % 4;
        lv_obj_t *pill = lv_obj_create(grid);
        lv_obj_remove_style_all(pill);
        lv_obj_set_grid_cell(pill, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, r, 1);
        lv_obj_set_style_bg_color(pill, ui_c(C_SURFACE), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, 4, 0);
        lv_obj_set_style_pad_left(pill, 4, 0);
        lv_obj_remove_flag(pill, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *dot = lv_obj_create(pill);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 6, 6);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, ui_c(C_RED), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);
        s_sys_dot[i] = dot;

        lv_obj_t *n = lv_label_create(pill);
        lv_label_set_text(n, s_sys_name[i]);
        lv_obj_set_style_text_color(n, ui_c(C_MUTED), 0);
        lv_obj_set_style_text_font(n, sc->font_small, 0);
        lv_obj_align(n, LV_ALIGN_LEFT_MID, 10, 0);
    }

    strip_child_clicks(t);
}

/*----------------------------------------------------------
 * mode bar
 *--------------------------------------------------------*/

static void build_mode_bar(lv_obj_t *parent)
{
    const ui_scale_t *sc = ui_scale();

    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, sc->hor_res, sc->modebar_h);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_set_style_bg_color(bar, ui_c(C_SURFACE), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(bar, ui_c(C_BORDER), 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    static const char *names[4] = { "LEVEL", "LIGHTING", "ACCESS", "+ MORE" };
    for(int i = 0; i < 4; i++) {
        lv_obj_t *btn = lv_obj_create(bar);
        lv_obj_remove_style_all(btn);
        lv_obj_set_width(btn, 0);
        lv_obj_set_height(btn, LV_PCT(100));
        lv_obj_set_flex_grow(btn, 1);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        if(i > 0) {
            lv_obj_set_style_border_side(btn, LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_color(btn, ui_c(C_BORDER), 0);
            lv_obj_set_style_border_width(btn, 1, 0);
        }

        lv_obj_t *l = lv_label_create(btn);
        lv_label_set_text(l, names[i]);
        lv_obj_set_style_text_font(l, sc->font_label, 0);
        lv_obj_set_style_text_color(l, ui_c(i == 0 ? C_MUTED : C_DIM), 0);

        if(i == 0) {
            lv_obj_center(l);
            lv_obj_add_event_cb(btn, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)UI_SCREEN_LEVEL);
        }
        else {
            lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
            lv_obj_add_event_cb(btn, soon_cb, LV_EVENT_CLICKED, NULL);
            lv_obj_t *tag = lv_label_create(btn);
            lv_label_set_text(tag, "SOON");
            lv_obj_set_style_text_font(tag, sc->font_label, 0);
            lv_obj_set_style_text_color(tag, ui_c(C_AMBER), 0);
            lv_obj_align(tag, LV_ALIGN_RIGHT_MID, -4, 0);
        }
    }
}

/*----------------------------------------------------------
 * refresh
 *--------------------------------------------------------*/

static void refresh_clock(void)
{
    long epoch = data_store()->epoch_s;
    time_t t = (time_t)epoch;
    struct tm *tm_ = localtime(&t);
    if(tm_ && (tm_->tm_year + 1900) >= 2020) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%02d:%02d", tm_->tm_hour, tm_->tm_min);
        lv_label_set_text(s_clock_label, buf);
    }
    else {
        lv_label_set_text(s_clock_label, "");
    }
}

/* NOTE on refresh strategy: screens deliberately do NOT consume
 * data_store_take_dirty() — with several screens each owning an
 * lv_timer, whichever fired first would take the shared dirty bits
 * and starve the other screens' callbacks. Instead each screen
 * refreshes unconditionally on its own timer while it is the active
 * screen (matching legacy's time-driven redraws, contract §3.4);
 * LVGL itself only invalidates objects whose properties actually
 * changed, so this stays cheap. The dirty API remains in DataStore
 * for the device port's single MQTT consumer. */
static void refresh_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if(lv_screen_active() != s_screen) return;
    dashboard_values_t *v = data_store();

    {
        ui_gauge_update(&s_diesel, v->fuel_pct, v->fuel_filling);
        bool stale = !v->nodes[DS_NODE_FUEL].online;
        apply_stale(s_diesel_tile, s_diesel_stale, stale);
    }

    {
        ui_tank_update(&s_fresh, v->fresh_pct);
        ui_tank_update(&s_gray, v->gray_pct);
        bool stale = !v->nodes[DS_NODE_WATER].online;
        apply_stale(s_fresh_tile, s_fresh_stale, stale);
        apply_stale(s_gray_tile, s_gray_stale, stale);

        char buf[12];
        if(v->fresh_pct < 0) snprintf(buf, sizeof(buf), "--");
        else if(v->fresh_pct < 15) snprintf(buf, sizeof(buf), "~ %d%%", (int)v->fresh_pct);
        else if(v->fresh_pct < 25) snprintf(buf, sizeof(buf), "^ %d%%", (int)v->fresh_pct);
        else snprintf(buf, sizeof(buf), "%d%%", (int)v->fresh_pct);
        lv_label_set_text(s_fresh_readout, buf);
        lv_obj_set_style_text_color(s_fresh_readout, ui_c(colorForFreshPct(v->fresh_pct)), 0);

        if(v->gray_pct < 0) snprintf(buf, sizeof(buf), "--");
        else if(v->gray_pct >= 85) snprintf(buf, sizeof(buf), "~ %d%%", (int)v->gray_pct);
        else if(v->gray_pct >= 75) snprintf(buf, sizeof(buf), "^ %d%%", (int)v->gray_pct);
        else snprintf(buf, sizeof(buf), "%d%%", (int)v->gray_pct);
        lv_label_set_text(s_gray_readout, buf);
        lv_obj_set_style_text_color(s_gray_readout, ui_c(colorForGrayPct(v->gray_pct)), 0);
    }

    {
        float t3[3] = { v->temp_in_f, v->temp_out_f, v->temp_batt_f };
        for(int i = 0; i < 3; i++) {
            char buf[8];
            uint32_t col = C_MUTED;
            if(t3[i] <= -900) {
                snprintf(buf, sizeof(buf), "--");
            }
            else {
                snprintf(buf, sizeof(buf), "%.0f\xC2\xB0" "F", (double)t3[i]);
                if(i == 0)      col = (t3[i] > 85) ? C_RED : (t3[i] < 60) ? C_COLD : C_BLUE;
                else if(i == 1) col = (t3[i] > 95) ? C_RED : (t3[i] < 32) ? C_COLD : C_GREEN;
                else            col = (t3[i] > 113) ? C_RED : C_ORANGE;
            }
            lv_label_set_text(s_temp_value[i], buf);
            lv_obj_set_style_text_color(s_temp_value[i], ui_c(col), 0);
        }
    }

    {
        float pct = v->battery.soc_pct;
        uint32_t col = colorForBattPct(pct);
        int32_t bv = pct < 0 ? 0 : (int32_t)pct;
        lv_bar_set_value(s_batt_bar, bv, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(s_batt_bar, ui_c(col), LV_PART_INDICATOR);

        char buf[8];
        if(pct < 0) snprintf(buf, sizeof(buf), "--");
        else snprintf(buf, sizeof(buf), "%d%%", (int)pct);
        lv_label_set_text(s_batt_pct_label, buf);
        lv_obj_set_style_text_color(s_batt_pct_label, ui_c(bv > 30 ? C_BG : col), 0);

        char vbuf[16];
        if(pct < 0) snprintf(vbuf, sizeof(vbuf), "--V");
        else snprintf(vbuf, sizeof(vbuf), "%.1fV", (double)v->battery.volts);
        lv_label_set_text(s_batt_volts_label, vbuf);

        apply_stale(s_batt_tile, s_batt_stale, v->battery.stale);
    }

    for(int i = 0; i < DS_NODE_COUNT; i++) {
        lv_obj_set_style_bg_color(s_sys_dot[i], ui_c(v->nodes[i].online ? C_GREEN : C_RED), 0);
    }

    refresh_alert_bar();
    refresh_clock();
}

/* Destroy-on-leave: the refresh timer is NOT a child of the screen, so
 * deleting the screen would leak it (and it would keep firing against
 * freed statics). Free it here and drop the stale s_screen pointer. The
 * tank masks are freed by ui_tank's own DELETE handler. */
static void ui_main_on_delete(lv_event_t *e)
{
    lv_timer_delete((lv_timer_t *)lv_event_get_user_data(e));
    s_screen = NULL;
}

/*----------------------------------------------------------
 * build
 *--------------------------------------------------------*/

lv_obj_t *ui_main_create(lv_obj_t *screen)
{
    const ui_scale_t *sc = ui_scale();
    s_screen = screen;

    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, sc->hor_res, sc->ver_res);
    lv_obj_set_style_bg_color(screen, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_status_bar(screen);
    build_alert_bar(screen);

    int32_t tile_area_h = sc->ver_res - sc->status_bar_h - sc->alert_bar_h - sc->modebar_h;
    int32_t top_h = (int32_t)(tile_area_h * 0.6f);
    int32_t bot_h = tile_area_h - top_h;

    lv_obj_t *top_row = lv_obj_create(screen);
    lv_obj_remove_style_all(top_row);
    lv_obj_set_size(top_row, sc->hor_res, top_h);
    lv_obj_align(top_row, LV_ALIGN_TOP_LEFT, 0, sc->status_bar_h + sc->alert_bar_h);
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_remove_flag(top_row, LV_OBJ_FLAG_SCROLLABLE);

    build_diesel_tile(top_row);
    build_fresh_tile(top_row);
    row_divider(top_row);          /* FRESH | GRAY separator */
    build_gray_tile(top_row);

    lv_obj_t *bot_row = lv_obj_create(screen);
    lv_obj_remove_style_all(bot_row);
    lv_obj_set_size(bot_row, sc->hor_res, bot_h);
    lv_obj_align(bot_row, LV_ALIGN_TOP_LEFT, 0, sc->status_bar_h + sc->alert_bar_h + top_h);
    lv_obj_set_flex_flow(bot_row, LV_FLEX_FLOW_ROW);
    lv_obj_remove_flag(bot_row, LV_OBJ_FLAG_SCROLLABLE);

    build_temp_tile(bot_row);
    build_battery_tile(bot_row);
    build_system_tile(bot_row);

    build_mode_bar(screen);

    lv_timer_t *timer = lv_timer_create(refresh_cb, 100, NULL);
    lv_obj_add_event_cb(screen, ui_main_on_delete, LV_EVENT_DELETE, timer);
    data_store_mark_dirty(DS_DIRTY_ALL);
    refresh_alert_bar();

    return screen;
}
