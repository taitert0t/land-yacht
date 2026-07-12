/**
 * ui_theme.h — color palette + threshold color-law functions.
 *
 * RGB888 values below are exact conversions of the legacy v0.3.0
 * RGB565 palette (see cyd-dashboard/src/main.cpp lines 45-57), done
 * with the standard 5/6/5 -> 8/8/8 channel expansion
 * (round(ch * 255 / max)). Kept centralized so every screen renders
 * an identical, faithful palette.
 *
 * Threshold functions here mirror the legacy colorForXPct() /
 * levelColor() functions 1:1 (see ui-contract.md) so DIESEL/FRESH/
 * GRAY/BATTERY tiles and the LEVEL screen agree on one law each.
 * The one deliberate normalization: GRAY tile fill now uses
 * colorForGrayPct() everywhere (steel/orange/red) instead of legacy's
 * duplicate/inconsistent brown 0x41A6 "fillCol" law (contract bug #8).
 */

#ifndef UI_THEME_H
#define UI_THEME_H

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define C_BG       0x080808u
#define C_SURFACE  0x101410u
#define C_BORDER   0x109221u
#define C_MUTED    0x52596Bu
#define C_DIM      0x292829u
#define C_WHITE    0xFFFFFFu
#define C_AMBER    0xFF2800u
#define C_GREEN    0x4ABE9Cu
#define C_BLUE     0x4AB2FFu
#define C_RED      0xFF1400u
#define C_ORANGE   0xFFB200u
#define C_STEEL    0x7BBAC5u
#define C_BROWN    0x8A5A2Bu   /* poo-fill saddle-brown (deeper/warmer than the 0xB79A78 rim) */
#define C_YELLOW   0xFFFF00u
#define C_COLD     0x8C82FFu   /* cold-temp tint (IN <60F, OUT <32F) */

static inline lv_color_t ui_c(uint32_t hex) { return lv_color_hex(hex); }

/* -1 sentinel = "no data" for all *_pct helpers below. */
static inline uint32_t colorForFuelPct(float pct)
{
    if(pct < 0)   return C_MUTED;
    if(pct < 15)  return C_RED;
    if(pct < 25)  return C_ORANGE;
    if(pct < 50)  return C_AMBER;
    return C_GREEN;
}

static inline uint32_t colorForFreshPct(float pct)
{
    if(pct < 0)  return C_MUTED;
    if(pct < 15) return C_RED;
    if(pct < 25) return C_ORANGE;
    return C_BLUE;
}

/* Single normalized color law for GRAY (steel/orange/red) — see
 * header comment; legacy's separate brown "fillCol" is dropped. */
static inline uint32_t colorForGrayPct(float pct)
{
    if(pct < 0)   return C_MUTED;
    if(pct >= 85) return C_RED;
    if(pct >= 75) return C_ORANGE;
    return C_BROWN;
}

static inline uint32_t colorForBattPct(float pct)
{
    if(pct < 0)  return C_MUTED;
    if(pct < 15) return C_RED;
    if(pct < 25) return C_ORANGE;
    return C_GREEN;
}

/* Leveling bucket table: |deg|<1.5->0, <2.5->2, <3.5->3, <4.5->4,
 * <5.5->5, else 6 ("MAX"). Bucket 1 never occurs (by design, the
 * +-1.5 deadband). */
static inline int levelBucket(float deg)
{
    float a = deg < 0 ? -deg : deg;
    if(a < 1.5f) return 0;
    if(a < 2.5f) return 2;
    if(a < 3.5f) return 3;
    if(a < 4.5f) return 4;
    if(a < 5.5f) return 5;
    return 6;
}

static inline uint32_t levelColor(int bucket)
{
    if(bucket == 0) return C_GREEN;
    if(bucket <= 3) return C_AMBER;
    return C_RED;
}

#ifdef __cplusplus
}
#endif

#endif /* UI_THEME_H */
