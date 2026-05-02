#include "app_game_page.h"

#include <stdio.h>

#define UI_GAME_HIT_MS    700
#define UI_GAME_MAX_MERIT 999

typedef struct {
    lv_obj_t *muyu_img;
    lv_obj_t *merit_label;
    lv_timer_t *hit_timer;
    uint16_t merit_count;
} app_game_page_ctx_t;

static app_game_page_ctx_t s_game;

static void game_hit_timer_cb(lv_timer_t *timer)
{
    if (s_game.muyu_img != NULL) {
        lv_image_set_src(s_game.muyu_img, &img_game_muyu_idle);
    }

    lv_timer_pause(timer);
}

void app_game_page_reset_refs(void)
{
    if (s_game.hit_timer != NULL) {
        lv_timer_pause(s_game.hit_timer);
    }

    s_game.muyu_img = NULL;
    s_game.merit_label = NULL;
}

void app_game_page_render(lv_obj_t *parent)
{
    lv_obj_t *bg = lv_image_create(parent);
    lv_image_set_src(bg, &img_game_bg);
    lv_obj_set_pos(bg, 29, 0);
    app_ui_disable_scroll(bg);

    lv_obj_t *muyu = lv_image_create(parent);
    lv_image_set_src(muyu, &img_game_muyu_idle);
    lv_obj_set_pos(muyu, 0, 75);
    app_ui_disable_scroll(muyu);

    s_game.muyu_img = muyu;
    s_game.merit_count = 0;
    s_game.merit_label = app_ui_create_label_with_font(parent, "功德+0", 150, 24, &pixel_soul_cn_24);

    if (s_game.hit_timer == NULL) {
        s_game.hit_timer = lv_timer_create(game_hit_timer_cb, UI_GAME_HIT_MS, NULL);
    }
    lv_timer_pause(s_game.hit_timer);
}

bool app_game_page_add_merit(uint16_t *out_merit_count)
{
    if (s_game.merit_label == NULL || s_game.muyu_img == NULL) {
        return false;
    }

    if (s_game.merit_count < UI_GAME_MAX_MERIT) {
        s_game.merit_count++;
    }

    char text[24];
    snprintf(text, sizeof(text), "功德+%u", s_game.merit_count);
    lv_label_set_text(s_game.merit_label, text);

    lv_image_set_src(s_game.muyu_img, &img_game_muyu_hit);
    if (s_game.hit_timer != NULL) {
        lv_timer_reset(s_game.hit_timer);
        lv_timer_resume(s_game.hit_timer);
    }

    if (out_merit_count != NULL) {
        *out_merit_count = s_game.merit_count;
    }

    return true;
}
