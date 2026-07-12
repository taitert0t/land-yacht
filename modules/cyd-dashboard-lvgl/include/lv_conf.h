/**
 * lv_conf.h — LVGL 9 configuration for the LandYacht dashboard.
 *
 * Shared by BOTH environments (sim + cyd). Anything not defined
 * here falls back to LVGL's defaults (lv_conf_internal.h).
 * Sim-only options (LV_USE_SDL, LV_MEM_SIZE) are injected via
 * -D build flags in platformio.ini, hence the #ifndef guards.
 */

#ifndef LV_CONF_H
#define LV_CONF_H

/*==================== COLOR ====================*/

/* CYD is an ILI9341 — RGB565 all the way through. */
#define LV_COLOR_DEPTH 16

/*==================== MEMORY ===================*/

/* Use the C library's malloc/free (the full ~200KB ESP32 heap) instead of
 * LVGL's small built-in pool. The built-in 64KB pool can't hold the widgets
 * PLUS the draw-layer buffers that the rotated poo faces and A8 tank masks
 * force LVGL to allocate at render time — it OOMs to a white screen. Routing
 * LVGL through malloc also drops the 64KB static pool, freeing static RAM.
 * (UI is built before WiFi on an unfragmented heap; draw-time allocs are
 * small.) On the sim this just uses the host malloc. */
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

/* Only used when LV_USE_STDLIB_MALLOC is BUILTIN (i.e. not anymore); kept so
 * env:sim's -DLV_MEM_SIZE override still resolves cleanly. */
#ifndef LV_MEM_SIZE
    #define LV_MEM_SIZE (64 * 1024U)
#endif

/*==================== HAL ======================*/

#define LV_DPI_DEF 130

/*==================== LOGGING ==================*/

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/*==================== FONTS ====================*/

/* Font tiers used by src/ui/ui_scale.h — keep in sync with it. */
#define LV_FONT_MONTSERRAT_12 1
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_48 1

#define LV_FONT_DEFAULT (&lv_font_montserrat_14)

/*==================== WIDGETS ==================*/
/* LVGL 9 enables the standard widget set by default; leave those
 * defaults in place. Explicitly enable the extras we rely on. */

#define LV_USE_GRID 1
#define LV_USE_FLEX 1

/* Snapshot API — used by the sim's --screenshot flag. */
#define LV_USE_SNAPSHOT 1

/*==================== DRIVERS ==================*/

/* SDL backend is sim-only; env:sim passes -DLV_USE_SDL=1. */
#ifndef LV_USE_SDL
    #define LV_USE_SDL 0
#endif

#endif /* LV_CONF_H */
