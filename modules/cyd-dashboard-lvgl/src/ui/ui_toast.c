#include "ui_toast.h"
#include "ui_theme.h"

void ui_toast_show(lv_obj_t *screen, const char *text, uint32_t color)
{
    lv_obj_t *box = lv_obj_create(screen);
    lv_obj_remove_style_all(box);
    lv_obj_set_style_bg_color(box, ui_c(C_SURFACE), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_90, 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_border_color(box, ui_c(color), 0);
    lv_obj_set_style_radius(box, 6, 0);
    lv_obj_set_style_pad_hor(box, 14, 0);
    lv_obj_set_style_pad_ver(box, 6, 0);
    lv_obj_set_size(box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_add_flag(box, LV_OBJ_FLAG_IGNORE_LAYOUT);

    lv_obj_t *label = lv_label_create(box);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, ui_c(color), 0);

    lv_obj_align(box, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_move_foreground(box);

    lv_obj_delete_delayed(box, 1200);
}
