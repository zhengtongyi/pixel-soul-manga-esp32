#include "app_game_page.h"

#include <stdio.h>

#define UI_GAME_HIT_MS 700

typedef struct {
    lv_obj_t *muyu_img;
    lv_obj_t *merit_label;
    lv_timer_t *hit_timer;
} app_game_page_ctx_t;

static app_game_page_ctx_t s_game;

static void game_set_merit_text(const app_game_model_t *model)
{
    if (s_game.merit_label == NULL) {
        return;
    }

    char text[24];
    snprintf(text,
             sizeof(text),
             "功德+%u",
             model != NULL ? (unsigned)model->merit_count : 0);
    lv_label_set_text(s_game.merit_label, text);
}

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

void app_game_page_render(lv_obj_t *parent, const app_game_model_t *model)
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

    s_game.merit_label = app_ui_create_label_with_font(parent, "", 150, 24, &pixel_soul_cn_24);
    game_set_merit_text(model);

    if (s_game.hit_timer == NULL) {
        s_game.hit_timer = lv_timer_create(game_hit_timer_cb, UI_GAME_HIT_MS, NULL);
    }
    lv_timer_pause(s_game.hit_timer);
}

void app_game_page_update_model(const app_game_model_t *model)
{
    game_set_merit_text(model);
}

bool app_game_page_show_hit_feedback(void)
{
    if (s_game.muyu_img == NULL) {
        return false;
    }

    lv_image_set_src(s_game.muyu_img, &img_game_muyu_hit);
    if (s_game.hit_timer != NULL) {
        lv_timer_reset(s_game.hit_timer);
        lv_timer_resume(s_game.hit_timer);
    }

    return true;
}
