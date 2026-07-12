/**
 * ui_sleep.c — screen-sleep / backlight idle management.
 * See ui_sleep.h for the behavioral contract (legacy port).
 */

#include "ui_sleep.h"

/* Legacy thresholds/levels, 1:1 (cyd-dashboard/src/main.cpp tickBacklight). */
#define SLEEP_DIM_MS   60000u
#define SLEEP_OFF_MS  120000u
#define BL_ON    255u
#define BL_DIM    50u
#define BL_OFF     0u

static ui_sleep_bl_fn s_bl_fn;
static uint8_t  s_bl_level = BL_ON;
static lv_obj_t *s_shield;      /* non-NULL == asleep (backlight off) */

static void bl_set(uint8_t level)
{
    if(level == s_bl_level) return;
    s_bl_level = level;
    if(s_bl_fn) s_bl_fn(level);
}

/* Wake-tap consumption (legacy bugfix): the shield is the topmost
 * clickable object, so LVGL delivers the whole press..release gesture
 * to IT, never to the widgets underneath. Backlight restores on PRESS
 * (instant wake, like legacy's touch poll); the shield is deleted only
 * on RELEASE — deleting it mid-press would reset the indev and let the
 * still-held touch re-target the widget under the finger, which is
 * exactly the fall-through the legacy fix existed to stop. */
static void shield_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if(code == LV_EVENT_PRESSED) {
        bl_set(BL_ON);
    }
    else if(code == LV_EVENT_RELEASED) {
        if(s_shield) {
            lv_obj_delete_async(s_shield);   /* async: never free mid-event */
            s_shield = NULL;
        }
        lv_display_trigger_activity(NULL);   /* restart the idle clock */
    }
}

void ui_sleep_now(void)
{
    bl_set(BL_OFF);
    if(s_shield) return;

    /* Full-screen opaque-black shield on the (screen-independent) top
     * layer: with the backlight off it's invisible anyway, and it
     * guarantees a dark framebuffer — the legacy "fill the screen with
     * dark" feel, and instant-dark on ZZ even before PWM settles. */
    lv_obj_t *sh = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(sh);
    lv_obj_set_size(sh, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(sh, 0, 0);
    lv_obj_set_style_bg_color(sh, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(sh, LV_OPA_COVER, 0);
    lv_obj_remove_flag(sh, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(sh, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(sh, shield_event_cb, LV_EVENT_ALL, NULL);
    s_shield = sh;
}

/* Idle tick — the LVGL analogue of legacy tickBacklight(now). While the
 * shield is up we do nothing: a ZZ-forced sleep has near-zero idle time
 * and must NOT be un-dimmed by the threshold logic; the only wake path
 * is the shield's own press handler. */
static void sleep_tick_cb(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    if(s_shield) return;

    uint32_t idle = lv_display_get_inactive_time(NULL);
    if(idle >= SLEEP_OFF_MS)      ui_sleep_now();
    else if(idle >= SLEEP_DIM_MS) bl_set(BL_DIM);
    else                          bl_set(BL_ON);
}

void ui_sleep_init(ui_sleep_bl_fn bl_fn)
{
    s_bl_fn = bl_fn;
    s_bl_level = BL_ON;
    if(s_bl_fn) s_bl_fn(BL_ON);
    lv_timer_create(sleep_tick_cb, 500, NULL);
}
