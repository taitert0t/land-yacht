#include "ui_scale.h"

static const ui_scale_t scale_table[] = {
    [UI_SIZE_SMALL] = {
        .name       = "small",
        .hor_res    = 320,
        .ver_res    = 240,
        .pad_screen = 8,
        .pad_tile   = 6,
        .gap        = 6,
        .radius     = 6,
        .header_h   = 30,
        .grid_cols  = 3,
        .grid_rows  = 2,
        .status_bar_h = 18,
        .alert_bar_h  = 14,
        .modebar_h    = 18,
        .footer_h     = 27,
        .font_title = &lv_font_montserrat_20,
        .font_value = &lv_font_montserrat_28,
        .font_label = &lv_font_montserrat_14,
        .font_small = &lv_font_montserrat_12,
    },
    [UI_SIZE_LARGE] = {
        .name       = "large",
        .hor_res    = 800,
        .ver_res    = 480,
        .pad_screen = 16,
        .pad_tile   = 14,
        .gap        = 14,
        .radius     = 12,
        .header_h   = 56,
        .grid_cols  = 3,
        .grid_rows  = 2,
        .status_bar_h = 36,
        .alert_bar_h  = 28,
        .modebar_h    = 36,
        .footer_h     = 54,
        .font_title = &lv_font_montserrat_28,
        .font_value = &lv_font_montserrat_48,
        .font_label = &lv_font_montserrat_20,
        .font_small = &lv_font_montserrat_14,
    },
};

static const ui_scale_t *active = &scale_table[UI_SIZE_SMALL];

void ui_scale_select(ui_size_t size)
{
    if(size == UI_SIZE_SMALL || size == UI_SIZE_LARGE) {
        active = &scale_table[size];
    }
}

const ui_scale_t *ui_scale(void)
{
    return active;
}
