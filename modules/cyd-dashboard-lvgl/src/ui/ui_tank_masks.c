#include "ui_tank_masks.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>   /* malloc/free: masks live on the system heap, not LVGL's pool */

/*----------------------------------------------------------
 * Signed-distance functions (pixel units, negative = inside).
 *--------------------------------------------------------*/

static inline float dot2f(float x, float y) { return x * x + y * y; }
static inline float sgnf(float v) { return v < 0.0f ? -1.0f : 1.0f; }

/* iq's 2D rounded-cone SDF: the exact water-droplet silhouette.
 * Round tip of radius r1 at a, round base of radius r2 at b, joined
 * by the two outer tangent lines -> pointed top, round bottom. */
static float sd_round_cone(float px, float py,
                           float ax, float ay, float r1,
                           float bx, float by, float r2)
{
    float bax = bx - ax, bay = by - ay;
    float l2 = bax * bax + bay * bay;
    float rr = r1 - r2;
    float a2 = l2 - rr * rr;
    float il2 = 1.0f / l2;

    float pax = px - ax, pay = py - ay;
    float y = pax * bax + pay * bay;
    float z = y - l2;
    float x2 = dot2f(pax * l2 - bax * y, pay * l2 - bay * y);
    float y2 = y * y * l2;
    float z2 = z * z * l2;

    float k = sgnf(rr) * rr * rr * x2;
    if(sgnf(z) * a2 * z2 > k) return sqrtf(x2 + z2) * il2 - r2;
    if(sgnf(y) * a2 * y2 < k) return sqrtf(x2 + y2) * il2 - r1;
    return (sqrtf(x2 * a2 * il2) + y * rr) * il2 - r1;
}

/* First-order distance to an axis-aligned ellipse (approx). Good
 * enough near the boundary, which is all the AA / outline need. */
static float sd_ellipse(float px, float py,
                        float cx, float cy, float rx, float ry)
{
    float dx = (px - cx) / rx;
    float dy = (py - cy) / ry;
    float k = sqrtf(dx * dx + dy * dy);
    if(k < 1e-4f) return -((rx < ry) ? rx : ry);
    /* normalise by gradient magnitude for a smoother, more uniform
     * distance than the naive (k-1)*min(rx,ry). */
    float gx = 2.0f * dx / rx;
    float gy = 2.0f * dy / ry;
    float g = sqrtf(gx * gx + gy * gy);
    return (k * k - 1.0f) / (g > 1e-4f ? g : 1e-4f);
}

/* The "poo" pile: a broad, FLAT, wide base with the mass concentrated
 * low, tiers narrowing going up (bottom-heavy — not a symmetric
 * snowman/cone), topped by a curled swirl HOOK that leans to one side.
 * Built from a union (min of SDFs) of flattened ellipses + two round
 * cones forming the hook. */
static float sd_poo(float px, float py, int32_t w, int32_t h, float m)
{
    float fw = (float)w, fh = (float)h;
    float cx = fw * 0.5f;

    /* Wide flat base mound: full width, short height, sitting low. */
    float d = sd_ellipse(px, py, cx, fh * 0.840f, fw * 0.5f - m, fh * 0.155f);
    /* Middle tier: noticeably narrower, still flat. */
    float e = sd_ellipse(px, py, cx, fh * 0.605f, fw * 0.360f, fh * 0.150f);
    if(e < d) d = e;
    /* Upper tier: narrower again -> clear wide->narrow taper. */
    e = sd_ellipse(px, py, cx, fh * 0.410f, fw * 0.235f, fh * 0.130f);
    if(e < d) d = e;

    /* Curled swirl hook: leans up-and-right, then the very tip curls
     * back left to a point. Two round-cone segments = a smooth horn. */
    e = sd_round_cone(px, py, cx, fh * 0.400f, fw * 0.180f,
                      cx + fw * 0.135f, fh * 0.235f, fw * 0.065f);
    if(e < d) d = e;
    e = sd_round_cone(px, py, cx + fw * 0.135f, fh * 0.235f, fw * 0.065f,
                      cx + fw * 0.045f, fh * 0.115f, fw * 0.012f);
    if(e < d) d = e;
    return d;
}

static float sd_droplet(float px, float py, int32_t w, int32_t h, float m)
{
    float fw = (float)w, fh = (float)h;
    float cx = fw * 0.5f;
    float r1 = fw * 0.06f;               /* small rounded tip         */
    if(r1 < 1.0f) r1 = 1.0f;
    /* Round bottom radius: as wide as the box allows, but capped by
     * height so the teardrop keeps its aspect (a tapered tip needs
     * room above the base) even in a wide/short tile — otherwise the
     * round cone degenerates. */
    float r2 = fw * 0.5f - m;
    float r2_cap = (fh - 2.0f * m) * 0.40f;   /* fatter, rounder bulb  */
    if(r2 > r2_cap) r2 = r2_cap;
    float by = fh - m - r2;              /* bottom circle centre      */
    /* Classic teardrop: a broad round bottom that smoothly narrows to
     * a point. A single round cone = one continuous silhouette (no
     * neck/tip crease). The apex is offset just slightly so the whole
     * drop eases into a gentle organic lean rather than a hard hook. */
    float ax = cx + fw * 0.045f;         /* subtle lean, not a fishhook */
    float ay = m + r1;
    return sd_round_cone(px, py, cx, by, r2, ax, ay, r1);
}

static float shape_sdf(ui_tank_kind_t kind, float px, float py,
                       int32_t w, int32_t h, float m)
{
    return (kind == UI_TANK_GRAY) ? sd_poo(px, py, w, h, m)
                                  : sd_droplet(px, py, w, h, m);
}

/*----------------------------------------------------------
 * A8 descriptor allocation
 *--------------------------------------------------------*/

static lv_image_dsc_t *make_a8(int32_t w, int32_t h)
{
    /* Allocate from the SYSTEM heap (malloc), NOT LVGL's pool (lv_malloc): on
     * the ESP32 that pool is only 64KB and these masks (~27KB) would starve the
     * widgets -> lv_obj_create returns NULL and the UI crashes to a white
     * screen. The masks live for the whole app lifetime and are never freed. */
    lv_image_dsc_t *d = malloc(sizeof(lv_image_dsc_t));
    if(d == NULL) return NULL;
    uint8_t *buf = malloc((size_t)w * (size_t)h);
    if(buf == NULL) { free(d); return NULL; }

    lv_memzero(d, sizeof(*d));
    d->header.magic  = LV_IMAGE_HEADER_MAGIC;
    d->header.cf     = LV_COLOR_FORMAT_A8;
    d->header.w      = (uint32_t)w;
    d->header.h      = (uint32_t)h;
    d->header.stride = (uint32_t)w;
    d->data_size     = (uint32_t)w * (uint32_t)h;
    d->data          = buf;
    return d;
}

static inline float clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

void ui_tank_masks_build(ui_tank_kind_t kind, int32_t w, int32_t h,
                         lv_image_dsc_t **plate_out,
                         lv_image_dsc_t **stroke_out)
{
    *plate_out = NULL;
    *stroke_out = NULL;
    if(w < 2 || h < 2) return;

    /* stroke width scales with size so it reads at both 80px and 200px */
    float sw = (float)w * 0.035f;
    if(sw < 1.4f) sw = 1.4f;
    float m = sw + 1.0f;                 /* keep the shape off the edge */

    lv_image_dsc_t *plate  = make_a8(w, h);
    lv_image_dsc_t *stroke = make_a8(w, h);
    if(plate == NULL || stroke == NULL) {
        if(plate)  { lv_free((void *)plate->data);  lv_free(plate); }
        if(stroke) { lv_free((void *)stroke->data); lv_free(stroke); }
        return;
    }

    uint8_t *pd = (uint8_t *)plate->data;
    uint8_t *sd = (uint8_t *)stroke->data;

    for(int32_t yy = 0; yy < h; yy++) {
        for(int32_t xx = 0; xx < w; xx++) {
            float px = (float)xx + 0.5f;
            float py = (float)yy + 0.5f;
            float d = shape_sdf(kind, px, py, w, h, m);

            /* coverage of the full shape, 1px anti-aliased edge */
            float cov = clamp01(0.5f - d);
            /* coverage of the shape eroded inward by sw (inner edge) */
            float cov_in = clamp01(0.5f - (d + sw));

            /* plate: opaque bg OUTSIDE the shape, transparent inside */
            int32_t pa = (int32_t)((1.0f - cov) * 255.0f + 0.5f);
            /* stroke: the ring between edge and eroded edge */
            int32_t sa = (int32_t)((cov - cov_in) * 255.0f + 0.5f);

            pd[yy * w + xx] = (uint8_t)(pa < 0 ? 0 : (pa > 255 ? 255 : pa));
            sd[yy * w + xx] = (uint8_t)(sa < 0 ? 0 : (sa > 255 ? 255 : sa));
        }
    }

    *plate_out = plate;
    *stroke_out = stroke;
}
