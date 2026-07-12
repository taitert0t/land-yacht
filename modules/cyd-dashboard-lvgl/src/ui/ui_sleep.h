/**
 * ui_sleep.h — screen-sleep / backlight idle management (port of the
 * legacy cyd-dashboard tickBacklight/wakeScreen behavior).
 *
 * Idle is measured with lv_display_get_inactive_time(NULL), which only
 * input (touch) resets — MQTT-driven redraws do NOT keep the screen
 * awake, exactly like the legacy lastTouchMs model. Thresholds match
 * legacy 1:1: 60s -> dim (level 50), 120s -> off (0), active -> 255.
 *
 * Wake semantics (legacy bugfix preserved): a touch while DIMMED just
 * restores 255 and passes through to widgets; a touch while OFF is
 * CONSUMED by a full-screen input shield on lv_layer_top() so it never
 * reaches the widgets underneath.
 *
 * Backlight writes are device-only, routed through a callback:
 * main_cyd.cpp registers analogWrite(21, level); main_sim.c registers a
 * printf stub. All sleep/shield/ZZ logic itself is platform-agnostic.
 */

#ifndef UI_SLEEP_H
#define UI_SLEEP_H

#include <stdint.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*ui_sleep_bl_fn)(uint8_t level);

/* Register the platform backlight setter, then start the idle tick.
 * Call ONCE after lv_init()/display creation (the tick timer is global
 * and persists across screen navigation — it is NOT screen-owned, so
 * the destroy-on-leave law doesn't apply to it). */
void ui_sleep_init(ui_sleep_bl_fn bl_fn);

/* Immediate sleep (the header [zz] button): backlight 0 + input shield
 * up. Next touch wakes and is consumed. */
void ui_sleep_now(void);

#ifdef __cplusplus
}
#endif

#endif /* UI_SLEEP_H */
