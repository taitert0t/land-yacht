#include "ui_tank.h"
#include "ui_tank_masks.h"
#include "ui_theme.h"

#include <stdlib.h>   /* free(): masks live on the system heap (malloc) */

/* Empty-tank interior tint (visible through the transparent part of
 * the plate above the fill line) — a hair lighter than the screen bg
 * so the silhouette reads even when nearly empty. */
#define C_TANK_INTERIOR  0x14181Cu
/* Outline ring tints: a light aqua rim for the water droplet, a warm
 * tan rim for the poo pile. Purely the outline stroke — the FILL
 * colour laws (colorForFreshPct / colorForGrayPct) are untouched. */
#define C_RIM_FRESH      0x8FD3FFu
#define C_RIM_GRAY       0xB79A78u

static lv_obj_t *face_group(lv_obj_t *parent, const char *text,
                            const lv_font_t *font, int32_t y_off)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    /* BLACK glyph, no background pill (owner prefers black; halo removed). The
     * fill exaggeration keeps low levels high enough that the centered face
     * lands on the coloured fill. */
    lv_obj_set_style_text_color(l, ui_c(C_SURFACE), 0);
    /* The emoticons are authored sideways ( :) :O >:( :| ). Rotate the
     * label 90 deg CW so they read UPRIGHT — two eyes across the top,
     * mouth curve below (`)`->smile, `(`->frown, `O`->open, `|`->flat).
     * transform_pivot is the label centre so it spins in place. */
    lv_obj_set_style_transform_pivot_x(l, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(l, LV_PCT(50), 0);
    lv_obj_set_style_transform_rotation(l, 900, 0);
    /* Sit low on the pile: the dark face reads against the fill. */
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y_off);
    lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
    return l;
}

static lv_obj_t *mask_image(lv_obj_t *parent, const lv_image_dsc_t *dsc, uint32_t color)
{
    lv_obj_t *img = lv_image_create(parent);
    lv_image_set_src(img, dsc);
    lv_obj_set_style_image_recolor(img, ui_c(color), 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    return img;
}

/* Free the malloc'd A8 masks when the tank's root object is deleted (which
 * happens whenever its screen is destroyed under destroy-on-leave). The
 * lv_image children only hold BORROWED pointers to these descriptors, so
 * LVGL never frees them — we must. Deletion is synchronous and the images
 * don't dereference the pixel data while being torn down, so freeing here
 * is safe regardless of child-vs-parent delete order. */
static void tank_delete_cb(lv_event_t *e)
{
    ui_tank_t *t = (ui_tank_t *)lv_event_get_user_data(e);
    if(t->plate_dsc) {
        free((void *)t->plate_dsc->data);
        free(t->plate_dsc);
        t->plate_dsc = NULL;
    }
    if(t->stroke_dsc) {
        free((void *)t->stroke_dsc->data);
        free(t->stroke_dsc);
        t->stroke_dsc = NULL;
    }
}

void ui_tank_create(ui_tank_t *t, lv_obj_t *parent, ui_tank_kind_t kind,
                    int32_t w, int32_t h, const lv_font_t *face_font)
{
    t->kind = kind;

    /* Container = the empty-tank interior. No radius/border: the shape
     * comes entirely from the masks, never from primitive geometry. */
    lv_obj_t *outline = lv_obj_create(parent);
    lv_obj_remove_style_all(outline);
    lv_obj_set_size(outline, w, h);
    lv_obj_set_style_bg_color(outline, ui_c(C_TANK_INTERIOR), 0);
    lv_obj_set_style_bg_opa(outline, LV_OPA_COVER, 0);
    lv_obj_remove_flag(outline, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_clip_corner(outline, false, 0);
    t->outline = outline;

    t->inner_h = h;

    /* Plain rectangular fill, rises from the bottom. Its jagged rect
     * edges are hidden by the plate mask that sits on top. */
    lv_obj_t *fill = lv_obj_create(outline);
    lv_obj_remove_style_all(fill);
    lv_obj_set_size(fill, w, 0);
    lv_obj_set_style_bg_color(fill, ui_c(C_MUTED), 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_align(fill, LV_ALIGN_BOTTOM_MID, 0, 0);
    t->fill = fill;

    t->face_happy = NULL;
    t->face_surprised = NULL;
    t->face_angry = NULL;
    t->face_neutral = NULL;

    if(kind == UI_TANK_GRAY) {
        /* Fixed at the TANK's vertical centre (the poo body), independent of
         * fill — the halo pill keeps it readable over empty or fill. */
        t->face_happy     = face_group(outline, ":)",  face_font, 0);
        t->face_surprised = face_group(outline, ":O",  face_font, 0);
        t->face_angry     = face_group(outline, ">:(", face_font, 0);
        t->face_neutral   = face_group(outline, ":|",  face_font, 0);
    }
    else {  /* UI_TANK_FRESH: water-appropriate faces, sense OPPOSITE the
             * poo — high water = happy, low water = sad. The angry slot is
             * reused as the sad `:(` frown. Fixed at the tank's vertical
             * centre (the droplet body), independent of fill. */
        t->face_happy   = face_group(outline, ":)", face_font, 0);
        t->face_neutral = face_group(outline, ":|", face_font, 0);
        t->face_angry   = face_group(outline, ":(", face_font, 0);
    }

    /* Masks: plate cuts the fill to the silhouette (recoloured to the
     * screen bg), stroke draws the anti-aliased outline on top. */
    lv_image_dsc_t *plate = NULL, *stroke = NULL;
    ui_tank_masks_build(kind, w, h, &plate, &stroke);

    /* Retain the descriptors so tank_delete_cb can free them (and their
     * pixel buffers) when this tank's screen is destroyed. */
    t->plate_dsc  = plate;
    t->stroke_dsc = stroke;

    uint32_t rim = (kind == UI_TANK_GRAY) ? C_RIM_GRAY : C_RIM_FRESH;
    t->plate_img  = plate  ? mask_image(outline, plate,  C_BG) : NULL;
    t->stroke_img = stroke ? mask_image(outline, stroke, rim)  : NULL;

    lv_obj_add_event_cb(outline, tank_delete_cb, LV_EVENT_DELETE, t);
}

/* Remap actual pct -> FILL HEIGHT (%) non-linearly per tank kind, so the
 * warning end of the range occupies MUCH more of the silhouette and its
 * levels are unmistakable on a small tank. ONLY the fill height uses this —
 * the displayed % number and the face thresholds still use the ACTUAL pct.
 * Piecewise-linear, monotonic increasing, clamped 0..100. Three segments so
 * the warning band is stretched hard while the extremes still reach 0/100:
 *   FRESH (warning = LOW):  0-10 -> 0-30, 10-30 -> 30-65, 30-100 -> 65-100
 *                           (10% -> 30% fill, 30% -> 65%; was ~18% / 55%)
 *   GRAY  (warning = HIGH): 0-70 -> 0-45, 70-80 -> 45-75, 80-100 -> 75-100
 *                           (80% -> 75% fill, 70% -> 45%; 70/80/90/100 far apart)
 * Mid values stay believable (fresh 68% -> ~84%, gray 31% -> ~20%). */
static float exaggerate_fill(ui_tank_kind_t kind, float pct)
{
    float p = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
    if(kind == UI_TANK_FRESH) {
        /* Gentle low-end lift for visibility WITHOUT misrepresenting: a near-
         * empty tank still shows a readable sliver, but 20% reads ~30% (a
         * fifth-ish), not half. 10%->15%, 20%->30%, near-linear above. */
        if(p <= 20.0f) return p / 20.0f * 30.0f;
        return 30.0f + (p - 20.0f) / 80.0f * 70.0f;
    }
    /* UI_TANK_GRAY (warning = HIGH): stretch the top hard so 80% reads LOW/mid
     * (owner wants 80% to sit ~60% fill), and 70/80/90/100 spread out. */
    if(p <= 70.0f) return p / 70.0f * 40.0f;                 /* 70 -> 40 */
    return 40.0f + (p - 70.0f) / 30.0f * 60.0f;              /* 80->60, 90->80, 100->100 */
}

void ui_tank_update(ui_tank_t *t, float pct)
{
    float pf = exaggerate_fill(t->kind, pct);
    int32_t fh = (int32_t)(t->inner_h * pf / 100.0f);
    lv_obj_set_height(t->fill, fh);

    uint32_t col = (t->kind == UI_TANK_GRAY) ? colorForGrayPct(pct) : colorForFreshPct(pct);
    lv_obj_set_style_bg_color(t->fill, ui_c(col), 0);

    if(t->kind == UI_TANK_GRAY) {
        lv_obj_add_flag(t->face_happy, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(t->face_surprised, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(t->face_angry, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(t->face_neutral, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *active;
        if(pct < 0)        active = t->face_neutral;
        else if(pct < 75)  active = t->face_happy;
        else if(pct < 85)  active = t->face_surprised;
        else               active = t->face_angry;
        lv_obj_remove_flag(active, LV_OBJ_FLAG_HIDDEN);
        /* Keep the face above the fill but BELOW the masks so it is
         * clipped to the silhouette and the outline reads over it. */
        lv_obj_move_foreground(active);
        if(t->plate_img)  lv_obj_move_foreground(t->plate_img);
        if(t->stroke_img) lv_obj_move_foreground(t->stroke_img);
    }
    else {  /* UI_TANK_FRESH: happy >40%, neutral 20-40%, sad <20% (low
             * fresh water is bad); unknown (pct<0) shows neutral. */
        lv_obj_add_flag(t->face_happy, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(t->face_neutral, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(t->face_angry, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *active;
        if(pct < 0)        active = t->face_neutral;
        else if(pct > 40)  active = t->face_happy;
        else if(pct >= 20) active = t->face_neutral;
        else               active = t->face_angry;   /* sad frown */
        /* Face stays at the tank's vertical centre (set at creation); the
         * halo pill keeps it readable whether the fill is high or low. */
        lv_obj_remove_flag(active, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(active);
        if(t->plate_img)  lv_obj_move_foreground(t->plate_img);
        if(t->stroke_img) lv_obj_move_foreground(t->stroke_img);
    }
}
