/**
 * ui_system.c — SCREEN_SYSTEM (new; promotes the 8-node SYSTEM tile
 * per contract §0 with fw/uptime/rssi detail, plus the dashboard's
 * own link info).
 */

#include "ui_system.h"
#include "ui_scale.h"
#include "ui_theme.h"
#include "ui_toast.h"
#include "ui_nav.h"
#include "../data/data_store.h"

#include <stdio.h>

static lv_obj_t *s_screen;
static lv_obj_t *s_dot[DS_NODE_COUNT];
static lv_obj_t *s_detail[DS_NODE_COUNT];
static lv_obj_t *s_self_label;
static const char *s_names[DS_NODE_COUNT] = {
    "WiFi", "MQTT", "Fuel", "Water", "Door", "Gyro", "Temp", "Power"
};

static void back_cb(lv_event_t *e) { LV_UNUSED(e); ui_nav_go(UI_SCREEN_MAIN); }

/* SETUP: arms the brain's setup/interview mode ({"cmd":"setup"} ->
 * landyacht/wroom/command); the brain then raises its captive-portal
 * AP so a phone can join and (re)configure the system. */
static void setup_cb(lv_event_t *e)
{
    LV_UNUSED(e);
    const data_store_commands_t *cmd = data_store_commands();
    if(cmd->wroom_setup) cmd->wroom_setup();
    ui_toast_show(s_screen, "SETUP ARMED - JOIN LandYacht AP", C_AMBER);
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
    lv_label_set_text(title, "SYSTEM");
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

/* Unconditional refresh while active — see the refresh-strategy note
 * in ui_main.c (dirty bits are not consumed by screens). */
static void refresh_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if(lv_screen_active() != s_screen) return;

    dashboard_values_t *v = data_store();
    for(int i = 0; i < DS_NODE_COUNT; i++) {
        ds_node_t *n = &v->nodes[i];
        lv_obj_set_style_bg_color(s_dot[i], ui_c(n->online ? C_GREEN : C_RED), 0);
        char buf[64];
        if(i == DS_NODE_WIFI || i == DS_NODE_MQTT) {
            snprintf(buf, sizeof(buf), "%s", n->online ? "connected" : "down");
        }
        else if(n->fw[0]) {
            snprintf(buf, sizeof(buf), "fw %s  up %lus  %ddBm",
                     n->fw, (unsigned long)n->uptime_s, (int)n->rssi);
        }
        else {
            snprintf(buf, sizeof(buf), "%s", n->online ? "heartbeat only" : "no data");
        }
        lv_label_set_text(s_detail[i], buf);
    }

    char sbuf[64];
    snprintf(sbuf, sizeof(sbuf), "dashboard: %s   %ddBm   up %lus",
             v->self_ip[0] ? v->self_ip : "--", (int)v->self_rssi, (unsigned long)v->self_uptime_s);
    lv_label_set_text(s_self_label, sbuf);
}

/* Destroy-on-leave: free the (non-child) refresh timer and drop s_screen. */
static void ui_system_on_delete(lv_event_t *e)
{
    lv_timer_delete((lv_timer_t *)lv_event_get_user_data(e));
    s_screen = NULL;
}

lv_obj_t *ui_system_create(lv_obj_t *screen)
{
    const ui_scale_t *sc = ui_scale();
    s_screen = screen;

    lv_obj_remove_style_all(screen);
    lv_obj_set_size(screen, sc->hor_res, sc->ver_res);
    lv_obj_set_style_bg_color(screen, ui_c(C_BG), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    build_header(screen);

    s_self_label = lv_label_create(screen);
    lv_label_set_text(s_self_label, "dashboard: --");
    lv_obj_set_style_text_font(s_self_label, sc->font_label, 0);
    lv_obj_set_style_text_color(s_self_label, ui_c(C_MUTED), 0);
    lv_obj_set_pos(s_self_label, sc->pad_screen, sc->status_bar_h + 4);
    /* clip so the (long) self line can't run under the SETUP pill */
    lv_obj_set_width(s_self_label, (int32_t)(sc->hor_res * 0.72f));
    lv_label_set_long_mode(s_self_label, LV_LABEL_LONG_CLIP);

    /* SETUP pill, right end of the self-info band (house C_DIM/C_MUTED,
     * same recipe as the header's BACK) — arms the brain's setup mode. */
    lv_obj_t *setup = lv_obj_create(screen);
    lv_obj_remove_style_all(setup);
    lv_obj_set_style_bg_color(setup, ui_c(C_DIM), 0);
    lv_obj_set_style_bg_opa(setup, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(setup, 4, 0);
    lv_obj_set_size(setup, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(setup, 8, 0);
    lv_obj_set_style_pad_ver(setup, 1, 0);
    lv_obj_align(setup, LV_ALIGN_TOP_RIGHT, -sc->pad_screen, sc->status_bar_h + 2);
    lv_obj_add_flag(setup, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(setup, setup_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *sl = lv_label_create(setup);
    lv_label_set_text(sl, "SETUP");
    lv_obj_set_style_text_color(sl, ui_c(C_MUTED), 0);
    lv_obj_set_style_text_font(sl, sc->font_small, 0);

    lv_obj_t *list = lv_obj_create(screen);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, sc->hor_res - 2 * sc->pad_screen,
                    sc->ver_res - sc->status_bar_h - sc->font_label->line_height - 12);
    lv_obj_align(list, LV_ALIGN_BOTTOM_MID, 0, -sc->pad_screen);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 3, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);

    for(int i = 0; i < DS_NODE_COUNT; i++) {
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_flex_grow(row, 1);
        lv_obj_set_style_bg_color(row, ui_c(C_SURFACE), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_pad_hor(row, 8, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *dot = lv_obj_create(row);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 8, 8);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, ui_c(C_RED), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);
        s_dot[i] = dot;

        lv_obj_t *name = lv_label_create(row);
        lv_label_set_text(name, s_names[i]);
        lv_obj_set_style_text_font(name, sc->font_label, 0);
        lv_obj_set_style_text_color(name, ui_c(C_WHITE), 0);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 16, 0);

        lv_obj_t *det = lv_label_create(row);
        lv_label_set_text(det, "no data");
        lv_obj_set_style_text_font(det, sc->font_label, 0);
        lv_obj_set_style_text_color(det, ui_c(C_MUTED), 0);
        lv_obj_align(det, LV_ALIGN_RIGHT_MID, 0, 0);
        s_detail[i] = det;
    }

    lv_timer_t *timer = lv_timer_create(refresh_cb, 200, NULL);
    lv_obj_add_event_cb(screen, ui_system_on_delete, LV_EVENT_DELETE, timer);
    data_store_mark_dirty(DS_DIRTY_NODES);

    return screen;
}
