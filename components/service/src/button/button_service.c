#include "button_service.h"

#include "button_gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "iot_button.h"
#include "service_config.h"

static const char *TAG = "button_service";
static button_handle_t s_key_button;
static button_handle_t s_boot_button;
static int64_t s_key_long_start_ms;
static int64_t s_last_key_long_post_ms;
static bool s_key_very_long_posted;
static button_service_event_cb_t s_event_cb;
static void *s_event_ctx;

static void post_button_event(button_id_t id, button_action_t action)
{
    button_service_event_t event = {
        .id = id,
        .action = action,
    };

    if (s_event_cb != NULL) {
        s_event_cb(&event, s_event_ctx);
    }
}

static void key_press_down_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    ESP_LOGI(TAG, "KEY press down cb");
    post_button_event(BUTTON_ID_KEY, BUTTON_ACTION_PRESS_DOWN);
}

static void key_single_click_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    ESP_LOGI(TAG, "KEY single click cb");
    post_button_event(BUTTON_ID_KEY, BUTTON_ACTION_SINGLE_CLICK);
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
    post_button_event(BUTTON_ID_KEY, BUTTON_ACTION_LONG_PRESS);
}

static void key_long_press_hold_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;

    const int64_t now_ms = esp_timer_get_time() / 1000;
    const int64_t held_ms = now_ms - s_key_long_start_ms;

    if (!s_key_very_long_posted &&
        held_ms >= SERVICE_KEY_PROVISIONING_PRESS_MS) {
        s_key_very_long_posted = true;
        ESP_LOGI(TAG, "KEY very long press (%lld ms)", held_ms);
        post_button_event(BUTTON_ID_KEY, BUTTON_ACTION_VERY_LONG_PRESS);
        return;
    }

    if (now_ms - s_last_key_long_post_ms < SERVICE_KEY_LONG_REPEAT_MS) {
        return;
    }

    s_last_key_long_post_ms = now_ms;
    ESP_LOGI(TAG, "KEY long press hold cb");
    post_button_event(BUTTON_ID_KEY, BUTTON_ACTION_LONG_HOLD);
}

static void key_long_press_up_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    ESP_LOGI(TAG, "KEY long press up cb");
    post_button_event(BUTTON_ID_KEY, BUTTON_ACTION_LONG_RELEASE);
}

static void boot_single_click_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    post_button_event(BUTTON_ID_BOOT, BUTTON_ACTION_SINGLE_CLICK);
}

static void boot_long_press_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    ESP_LOGI(TAG, "BOOT long press cb");
    post_button_event(BUTTON_ID_BOOT, BUTTON_ACTION_LONG_PRESS);
}

static void boot_double_click_cb(void *button_handle, void *usr_data)
{
    (void)button_handle;
    (void)usr_data;
    post_button_event(BUTTON_ID_BOOT, BUTTON_ACTION_DOUBLE_CLICK);
}

static esp_err_t create_gpio_button(int gpio_num,
                                    uint16_t short_press_time_ms,
                                    uint16_t long_press_time_ms,
                                    button_handle_t *out_button)
{
    const button_config_t button_cfg = {
        .long_press_time = long_press_time_ms,
        .short_press_time = short_press_time_ms,
    };
    const button_gpio_config_t gpio_cfg = {
        .gpio_num = gpio_num,
        .active_level = 0,
        .enable_power_save = false,
        .disable_pull = false,
    };

    return iot_button_new_gpio_device(&button_cfg, &gpio_cfg, out_button);
}

esp_err_t button_service_init(button_service_event_cb_t event_cb, void *ctx)
{
    s_event_cb = event_cb;
    s_event_ctx = ctx;

    esp_err_t ret = create_gpio_button(SERVICE_GPIO_KEY,
                                       SERVICE_BUTTON_SHORT_PRESS_MS,
                                       SERVICE_KEY_LONG_PRESS_MS,
                                       &s_key_button);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "create KEY failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* BOOT 需要等待双击窗口；KEY 仍保留较短窗口以保证游戏响应。 */
    ret = create_gpio_button(SERVICE_GPIO_BOOT_KEY,
                             SERVICE_BUTTON_DOUBLE_CLICK_MS,
                             SERVICE_BUTTON_LONG_PRESS_MS,
                             &s_boot_button);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "create BOOT failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_ERROR_CHECK(iot_button_register_cb(s_key_button, BUTTON_PRESS_DOWN, NULL, key_press_down_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_key_button, BUTTON_SINGLE_CLICK, NULL, key_single_click_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_key_button, BUTTON_LONG_PRESS_START, NULL, key_long_press_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_key_button, BUTTON_LONG_PRESS_HOLD, NULL, key_long_press_hold_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_key_button, BUTTON_LONG_PRESS_UP, NULL, key_long_press_up_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_boot_button, BUTTON_SINGLE_CLICK, NULL, boot_single_click_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_boot_button, BUTTON_LONG_PRESS_START, NULL, boot_long_press_cb, NULL));
    ESP_ERROR_CHECK(iot_button_register_cb(s_boot_button, BUTTON_DOUBLE_CLICK, NULL, boot_double_click_cb, NULL));

    ESP_LOGI(TAG, "button service init ok");
    return ESP_OK;
}

const char *button_action_to_str(button_action_t action)
{
    switch (action) {
    case BUTTON_ACTION_NONE:
        return "NONE";
    case BUTTON_ACTION_PRESS_DOWN:
        return "PRESS_DOWN";
    case BUTTON_ACTION_SINGLE_CLICK:
        return "SINGLE_CLICK";
    case BUTTON_ACTION_DOUBLE_CLICK:
        return "DOUBLE_CLICK";
    case BUTTON_ACTION_LONG_PRESS:
        return "LONG_PRESS";
    case BUTTON_ACTION_LONG_HOLD:
        return "LONG_HOLD";
    case BUTTON_ACTION_LONG_RELEASE:
        return "LONG_RELEASE";
    case BUTTON_ACTION_VERY_LONG_PRESS:
        return "VERY_LONG_PRESS";
    default:
        return "UNKNOWN";
    }
}

const char *button_id_to_str(button_id_t id)
{
    switch (id) {
    case BUTTON_ID_NONE:
        return "NONE";
    case BUTTON_ID_KEY:
        return "KEY";
    case BUTTON_ID_BOOT:
        return "BOOT";
    default:
        return "UNKNOWN";
    }
}
