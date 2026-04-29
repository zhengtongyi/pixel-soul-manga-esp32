#include "app_ui_internal.h"

#include "app_config.h"
#include "app_display_service.h"
#include "esp_log.h"

#include <stdint.h>
#include <stdio.h>

#define UI_GAME_HIT_MS    700
#define UI_GAME_MAX_MERIT 999

typedef struct {
    lv_obj_t *muyu_img;
    lv_obj_t *merit_label;
    lv_timer_t *hit_timer;
    uint16_t merit_count;
} app_ui_game_ctx_t;

static const char *TAG = "ui_game";
static app_ui_game_ctx_t s_game;

static void game_hit_timer_cb(lv_timer_t *timer)
{
    if (s_game.muyu_img != NULL) {
        lv_image_set_src(s_game.muyu_img, &img_game_muyu_idle);
    }

    lv_timer_pause(timer);
}

void app_ui_page_game_reset_refs(void)
{
    if (s_game.hit_timer != NULL) {
        lv_timer_pause(s_game.hit_timer);
    }

    s_game.muyu_img = NULL;
    s_game.merit_label = NULL;
}

void app_ui_page_game_render(lv_obj_t *parent)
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

void app_ui_page_game_add_merit(void)
{
    if (!app_display_lock(APP_DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "game merit skipped: LVGL lock timeout");
        return;
    }

    if (s_game.merit_label == NULL || s_game.muyu_img == NULL) {
        app_display_unlock();
        return;
    }

    if (s_game.merit_count < UI_GAME_MAX_MERIT) {
        s_game.merit_count++;
    }

    char text[24];
    snprintf(text, sizeof(text), "功德+%u", s_game.merit_count);
    lv_label_set_text(s_game.merit_label, text);
    ESP_LOGI(TAG, "merit=%u", s_game.merit_count);

    lv_image_set_src(s_game.muyu_img, &img_game_muyu_hit);
    if (s_game.hit_timer != NULL) {
        lv_timer_reset(s_game.hit_timer);
        lv_timer_resume(s_game.hit_timer);
    }

    app_display_unlock();
}
