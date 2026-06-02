#include "app_footer_bar.h"

#include <stdio.h>
#include <string.h>

#include "display_config.h"
#include "display_service.h"
#include "esp_log.h"

LV_FONT_DECLARE(pixel_soul_cn_16);
LV_FONT_DECLARE(pixel_soul_cn_chat_16);

#define FOOTER_BAR_X                 6
#define FOOTER_BAR_W                 388
#define FOOTER_BAR_H                 42
#define FOOTER_BAR_Y                 (DISPLAY_SCREEN_HEIGHT - FOOTER_BAR_H - 6)
#define FOOTER_TEXT_MAX_BYTES        APP_FOOTER_TEXT_MAX_LEN

#define FOOTER_INNER_Y               6
#define FOOTER_GROUP_H               30
#define FOOTER_GROUP_GAP             2
#define FOOTER_DASH_W                2
#define FOOTER_DASH_GAP              4

typedef struct {
    const char *key;
    const char *action;
    int group_w;
    int chip_w;
    int action_w;
} footer_action_t;

typedef enum {
    FOOTER_MODE_DEFAULT = 0,
    FOOTER_MODE_AI_THINKING,
    FOOTER_MODE_AI_TEXT_SCROLL,
    FOOTER_MODE_AI_ERROR,
} footer_mode_t;

typedef struct {
    lv_obj_t *root;
    footer_mode_t mode;
    app_page_t current_page;
    app_page_t rendered_default_page;
    char text_buf[FOOTER_TEXT_MAX_BYTES];
    lv_obj_t *reply_label;
    bool default_rendered;
    bool ready;
} footer_bar_t;

static const char *TAG = "footer_bar";
static footer_bar_t s_footer;

static void footer_reset_reply_refs(void)
{
    s_footer.reply_label = NULL;
}

static void footer_clean_root(void)
{
    lv_obj_clean(s_footer.root);
    footer_reset_reply_refs();
}

static lv_obj_t *footer_create_plain(lv_obj_t *parent)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    return obj;
}

static void footer_apply_font(lv_obj_t *label, lv_color_t color)
{
    lv_obj_set_style_text_font(label, &pixel_soul_cn_16, 0);
    lv_obj_set_style_text_color(label, color, 0);
}

static void footer_apply_ai_text_font(lv_obj_t *label, lv_color_t color)
{
    /* AI 回复是动态中文，使用独立常用字库，避免静态 UI 裁剪字库缺字。 */
    lv_obj_set_style_text_font(label, &pixel_soul_cn_chat_16, 0);
    lv_obj_set_style_text_color(label, color, 0);
}

static void footer_create_dashed_divider(lv_obj_t *parent, int x)
{
    for (int y = 9; y <= 28; y += 8) {
        lv_obj_t *dash = footer_create_plain(parent);
        lv_obj_set_pos(dash, x, y);
        lv_obj_set_size(dash, FOOTER_DASH_W, 5);
        lv_obj_set_style_bg_color(dash, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(dash, LV_OPA_COVER, 0);
    }
}

static lv_obj_t *footer_create_group(lv_obj_t *parent, int x, int w)
{
    lv_obj_t *group = footer_create_plain(parent);
    lv_obj_set_pos(group, x, FOOTER_INNER_Y);
    lv_obj_set_size(group, w, FOOTER_GROUP_H);
    lv_obj_set_style_bg_opa(group, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(group, 0, 0);
    lv_obj_set_style_pad_all(group, 2, 0);
    lv_obj_set_style_pad_column(group, 4, 0);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(group,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    return group;
}

static void footer_create_chip(lv_obj_t *parent, const char *text, int w)
{
    lv_obj_t *chip = footer_create_plain(parent);
    lv_obj_set_size(chip, w, 22);
    lv_obj_set_style_bg_color(chip, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chip, 0, 0);
    lv_obj_set_style_radius(chip, 2, 0);
    lv_obj_set_style_pad_all(chip, 0, 0);

    lv_obj_t *label = lv_label_create(chip);
    lv_label_set_text(label, text);
    footer_apply_font(label, lv_color_white());
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(label);
}

static void footer_create_action_group(lv_obj_t *parent, const footer_action_t *action, int x)
{
    lv_obj_t *group = footer_create_group(parent, x, action->group_w);
    footer_create_chip(group, action->key, action->chip_w);

    lv_obj_t *action_cell = footer_create_plain(group);
    lv_obj_set_size(action_cell, action->action_w, 22);
    lv_obj_set_style_bg_opa(action_cell, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(action_cell, 0, 0);

    lv_obj_t *label = lv_label_create(action_cell);
    lv_label_set_text(label, action->action);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    footer_apply_font(label, lv_color_black());
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(label);
}

static int footer_actions_width(const footer_action_t *actions, size_t count)
{
    int width = 0;

    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            width += FOOTER_GROUP_GAP + FOOTER_DASH_W + FOOTER_GROUP_GAP;
        }
        width += actions[i].group_w;
    }

    return width;
}

static void footer_render_actions_unlocked(const footer_action_t *actions, size_t count)
{
    int x = (FOOTER_BAR_W - footer_actions_width(actions, count)) / 2;

    footer_clean_root();

    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            x += FOOTER_GROUP_GAP;
            footer_create_dashed_divider(s_footer.root, x);
            x += FOOTER_DASH_W + FOOTER_GROUP_GAP;
        }

        footer_create_action_group(s_footer.root, &actions[i], x);
        x += actions[i].group_w;
    }
}

static void footer_render_default_unlocked(void)
{
    static const footer_action_t default_actions[] = {
        {"BOOT", "下一页", 116, 52, 46},
        {"BOOT长按", "AI", 112, 82, 22},
        {"BOOT双击", "HOME", 146, 80, 46},
    };
    static const footer_action_t game_actions[] = {
        {"KEY", "得分", 104, 42, 42},
        {"KEY长按", "连击", 124, 70, 42},
    };
    static const footer_action_t info_actions[] = {
        {"KEY", "长按3秒配网", 174, 42, 118},
    };

    if (s_footer.current_page == APP_PAGE_GAME) {
        footer_render_actions_unlocked(game_actions, sizeof(game_actions) / sizeof(game_actions[0]));
        s_footer.rendered_default_page = s_footer.current_page;
        s_footer.default_rendered = true;
        return;
    }

    if (s_footer.current_page == APP_PAGE_INFO) {
        footer_render_actions_unlocked(info_actions, sizeof(info_actions) / sizeof(info_actions[0]));
        s_footer.rendered_default_page = s_footer.current_page;
        s_footer.default_rendered = true;
        return;
    }

    footer_render_actions_unlocked(default_actions, sizeof(default_actions) / sizeof(default_actions[0]));
    s_footer.rendered_default_page = s_footer.current_page;
    s_footer.default_rendered = true;
}

static void footer_render_ai_text_unlocked(const char *text)
{
    footer_clean_root();

    lv_obj_t *label = lv_label_create(s_footer.root);
    lv_obj_set_pos(label, 10, 10);
    lv_obj_set_size(label, FOOTER_BAR_W - 20, 22);
    lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL_CIRCULAR);
    footer_apply_ai_text_font(label, lv_color_black());
    lv_label_set_text(label, text != NULL ? text : "");
}

static lv_obj_t *footer_create_ai_reply_label(void)
{
    lv_obj_t *label = lv_label_create(s_footer.root);
    lv_obj_set_size(label, FOOTER_BAR_W - 20, 22);
    lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL_CIRCULAR);
    footer_apply_ai_text_font(label, lv_color_black());
    return label;
}

static void footer_prepare_ai_reply_unlocked(const char *text)
{
    footer_clean_root();
    s_footer.reply_label = footer_create_ai_reply_label();
    lv_obj_set_pos(s_footer.reply_label, 10, 10);
    lv_label_set_text(s_footer.reply_label, text != NULL ? text : "");
}

static void footer_render_default_locked(void)
{
    footer_render_default_unlocked();
}

static void footer_with_lock(void (*render_cb)(void))
{
    if (!s_footer.ready || render_cb == NULL) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "footer render skipped: LVGL lock timeout");
        return;
    }

    render_cb();
    display_unlock();
}

esp_err_t app_footer_bar_create(lv_obj_t *parent)
{
    if (parent == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_footer.ready) {
        return ESP_OK;
    }

    s_footer.root = footer_create_plain(parent);
    lv_obj_set_pos(s_footer.root, FOOTER_BAR_X, FOOTER_BAR_Y);
    lv_obj_set_size(s_footer.root, FOOTER_BAR_W, FOOTER_BAR_H);
    lv_obj_set_style_bg_color(s_footer.root, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(s_footer.root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(s_footer.root, lv_color_black(), 0);
    lv_obj_set_style_border_width(s_footer.root, 2, 0);
    lv_obj_set_style_radius(s_footer.root, 4, 0);
    lv_obj_set_style_pad_all(s_footer.root, 0, 0);

    s_footer.mode = FOOTER_MODE_DEFAULT;
    s_footer.current_page = APP_PAGE_HOME;
    s_footer.ready = true;
    footer_render_default_unlocked();

    ESP_LOGI(TAG, "footer bar init ok");
    return ESP_OK;
}

void app_footer_bar_set_page(app_page_t page)
{
    s_footer.current_page = page;

    /* 页面切换只更新默认 Footer；AI Footer active 时保留当前对话文本/状态。 */
    if (!s_footer.ready || s_footer.mode != FOOTER_MODE_DEFAULT) {
        return;
    }

    footer_with_lock(footer_render_default_locked);
}

static void footer_set_ai_status_unlocked(footer_mode_t mode, const char *text)
{
    if (!s_footer.ready || mode == FOOTER_MODE_DEFAULT) {
        return;
    }

    text = text != NULL ? text : "";
    if (s_footer.mode == mode && strcmp(s_footer.text_buf, text) == 0) {
        return;
    }

    s_footer.mode = mode;
    s_footer.default_rendered = false;
    snprintf(s_footer.text_buf, sizeof(s_footer.text_buf), "%s", text);

    footer_render_ai_text_unlocked(s_footer.text_buf);
}

static void footer_set_ai_status(footer_mode_t mode, const char *text)
{
    if (!s_footer.ready) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "AI footer skipped: LVGL lock timeout");
        return;
    }
    footer_set_ai_status_unlocked(mode, text);
    display_unlock();
}

static void footer_set_ai_reply_unlocked(const char *display_text)
{
    if (!s_footer.ready) {
        return;
    }

    const char *text = display_text != NULL ? display_text : "";

    if (s_footer.mode == FOOTER_MODE_AI_TEXT_SCROLL && strcmp(s_footer.text_buf, text) == 0) {
        return;
    }

    if (s_footer.mode != FOOTER_MODE_AI_TEXT_SCROLL ||
        s_footer.reply_label == NULL) {
        snprintf(s_footer.text_buf, sizeof(s_footer.text_buf), "%s", text);
        s_footer.mode = FOOTER_MODE_AI_TEXT_SCROLL;
        s_footer.default_rendered = false;
        footer_prepare_ai_reply_unlocked(s_footer.text_buf);
        return;
    }

    snprintf(s_footer.text_buf, sizeof(s_footer.text_buf), "%s", text);
    s_footer.mode = FOOTER_MODE_AI_TEXT_SCROLL;
    s_footer.default_rendered = false;
    lv_label_set_text(s_footer.reply_label, s_footer.text_buf);
}

static void footer_set_ai_reply(const char *display_text)
{
    if (!s_footer.ready) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "AI text footer skipped: LVGL lock timeout");
        return;
    }
    footer_set_ai_reply_unlocked(display_text);
    display_unlock();
}

static void footer_set_error_unlocked(const char *error_text)
{
    if (!s_footer.ready) {
        return;
    }

    error_text = error_text != NULL ? error_text : "AI ERROR";
    if (s_footer.mode == FOOTER_MODE_AI_ERROR && strcmp(s_footer.text_buf, error_text) == 0) {
        return;
    }

    s_footer.mode = FOOTER_MODE_AI_ERROR;
    s_footer.default_rendered = false;
    snprintf(s_footer.text_buf, sizeof(s_footer.text_buf), "%s", error_text);

    footer_render_ai_text_unlocked(s_footer.text_buf);
}

static void footer_set_error(const char *error_text)
{
    if (!s_footer.ready) {
        return;
    }

    if (!display_lock(DISPLAY_LOCK_TIMEOUT_MS)) {
        ESP_LOGE(TAG, "error footer skipped: LVGL lock timeout");
        return;
    }
    footer_set_error_unlocked(error_text);
    display_unlock();
}

void app_footer_bar_render_model_unlocked(app_page_t page, const app_footer_model_t *model)
{
    if (model == NULL || !s_footer.ready) {
        return;
    }

    s_footer.current_page = page;

    switch (model->mode) {
    case APP_FOOTER_MODE_PAGE_HINTS:
        if (s_footer.mode == FOOTER_MODE_DEFAULT &&
            s_footer.default_rendered &&
            s_footer.rendered_default_page == s_footer.current_page) {
            return;
        }
        s_footer.mode = FOOTER_MODE_DEFAULT;
        footer_render_default_unlocked();
        break;
    case APP_FOOTER_MODE_AI_STATUS:
        footer_set_ai_status_unlocked(FOOTER_MODE_AI_THINKING,
                                      model->text[0] != '\0' ? model->text : "AI");
        break;
    case APP_FOOTER_MODE_AI_REPLY:
        footer_set_ai_reply_unlocked(model->text);
        break;
    case APP_FOOTER_MODE_AI_ERROR:
        footer_set_error_unlocked(model->text[0] != '\0' ? model->text : "AI ERROR");
        break;
    default:
        break;
    }
}

void app_footer_bar_set_model(const app_footer_model_t *model)
{
    if (model == NULL || !s_footer.ready) {
        return;
    }

    switch (model->mode) {
    case APP_FOOTER_MODE_PAGE_HINTS:
        if (s_footer.mode == FOOTER_MODE_DEFAULT &&
            s_footer.default_rendered &&
            s_footer.rendered_default_page == s_footer.current_page) {
            return;
        }
        s_footer.mode = FOOTER_MODE_DEFAULT;
        footer_with_lock(footer_render_default_locked);
        break;
    case APP_FOOTER_MODE_AI_STATUS:
        footer_set_ai_status(FOOTER_MODE_AI_THINKING,
                             model->text[0] != '\0' ? model->text : "AI");
        break;
    case APP_FOOTER_MODE_AI_REPLY:
        footer_set_ai_reply(model->text);
        break;
    case APP_FOOTER_MODE_AI_ERROR:
        footer_set_error(model->text[0] != '\0' ? model->text : "AI ERROR");
        break;
    default:
        break;
    }
}
