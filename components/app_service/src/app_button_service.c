#include "app_button_service.h"

#include "app_config.h"
#include "app_event_bus.h"
#include "button_gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "iot_button.h"

static const char *TAG = "button_service";
static button_handle_t s_key_button;
static button_handle_t s_boot_button;
static int64_t s_key_long_start_ms;
static int64_t s_last_key_long_post_ms;
static bool s_key_very_long_posted;

static void post_button_event(app_button_id_t id, app_button_action_t action)
{
    app_event_t event = {
        .type = APP_EVENT_BUTTON,
        .timestamp_ms = esp_timer_get_time() / 1000,
        .payload.button = {
            .id = id,
            .action = action,
        },
    };

    esp_err_t ret = app_event_bus_post(&event);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "post button event failed: %s", esp_err_to_name(ret));
    }
}

static void key_single_click_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    ESP_LOGI(TAG, "KEY single click cb");
    post_button_event(APP_BUTTON_ID_KEY, APP_BUTTON_ACTION_SINGLE_CLICK);
}

static void key_long_press_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;

    const int64_t now_ms = esp_timer_get_time() / 1000;

    s_key_long_start_ms = now_ms;
    s_last_key_long_post_ms = now_ms;
    s_key_very_long_posted = false;

    ESP_LOGI(TAG, "KEY long press start cb");
    post_button_event(APP_BUTTON_ID_KEY, APP_BUTTON_ACTION_LONG_PRESS);
}

static void key_long_press_hold_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;

    const int64_t now_ms = esp_timer_get_time() / 1000;
    const int64_t held_ms = now_ms - s_key_long_start_ms;

    if (!s_key_very_long_posted &&
        held_ms >= APP_KEY_PROVISIONING_PRESS_MS) {
        s_key_very_long_posted = true;
        ESP_LOGI(TAG, "KEY very long press (%lld ms)", held_ms);
        post_button_event(APP_BUTTON_ID_KEY, APP_BUTTON_ACTION_VERY_LONG_PRESS);
        return;
    }

    if (now_ms - s_last_key_long_post_ms < APP_KEY_LONG_REPEAT_MS) {
        return;
    }

    s_last_key_long_post_ms = now_ms;
    ESP_LOGI(TAG, "KEY long press hold cb");
    post_button_event(APP_BUTTON_ID_KEY, APP_BUTTON_ACTION_LONG_HOLD);
}

static void boot_single_click_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    post_button_event(APP_BUTTON_ID_BOOT, APP_BUTTON_ACTION_SINGLE_CLICK);
}

static void boot_long_press_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    post_button_event(APP_BUTTON_ID_BOOT, APP_BUTTON_ACTION_LONG_PRESS);
}

static void boot_double_click_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    post_button_event(APP_BUTTON_ID_BOOT, APP_BUTTON_ACTION_DOUBLE_CLICK);
}

static esp_err_t create_gpio_button(int gpio_num, button_handle_t *out_button)
{
    const button_config_t button_cfg = {
        .long_press_time = APP_BUTTON_LONG_PRESS_MS,
        .short_press_time = APP_BUTTON_SHORT_PRESS_MS,
    };
    const button_gpio_config_t gpio_cfg = {
        .gpio_num = gpio_num,
        .active_level = 0,
        .enable_power_save = false,
        .disable_pull = false,
    };

    return iot_button_new_gpio_device(&button_cfg, &gpio_cfg, out_button);
}

esp_err_t app_button_service_init(void)
{
    esp_err_t ret = create_gpio_button(APP_GPIO_KEY, &s_key_button);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "create KEY failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = create_gpio_button(APP_GPIO_BOOT_KEY, &s_boot_button);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "create BOOT failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_ERROR_CHECK(iot_button_register_cb(s_key_button, BUTTON_SINGLE_CLICK, NULL, key_single_click_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_key_button, BUTTON_LONG_PRESS_START, NULL, key_long_press_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_key_button, BUTTON_LONG_PRESS_HOLD, NULL, key_long_press_hold_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_boot_button, BUTTON_SINGLE_CLICK, NULL, boot_single_click_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_boot_button, BUTTON_LONG_PRESS_START, NULL, boot_long_press_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_boot_button, BUTTON_DOUBLE_CLICK, NULL, boot_double_click_cb, NULL));

    ESP_LOGI(TAG, "button service init ok");
    return ESP_OK;
}
