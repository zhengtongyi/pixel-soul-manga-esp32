#include "app_event_bus.h"

#include <string.h>

#include "app_config.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static const char *TAG = "event_bus";
static QueueHandle_t s_event_queue;

static int64_t app_event_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

esp_err_t app_event_bus_init(void)
{
    if (s_event_queue != NULL) {
        return ESP_OK;
    }

    s_event_queue = xQueueCreate(APP_EVENT_QUEUE_LENGTH, sizeof(app_event_t));
    if (s_event_queue == NULL) {
        ESP_LOGE(TAG, "event bus init failed");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "event bus init ok");
    return ESP_OK;
}

esp_err_t app_event_bus_post(const app_event_t *event)
{
    if (event == NULL || event->type == APP_EVENT_NONE) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_event_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    app_event_t copy = *event;
    if (copy.timestamp_ms == 0) {
        copy.timestamp_ms = app_event_now_ms();
    }

    if (xQueueSend(s_event_queue, &copy, pdMS_TO_TICKS(APP_EVENT_POST_TIMEOUT_MS)) != pdTRUE) {
        ESP_LOGW(TAG, "drop event: %s", app_event_type_to_str(copy.type));
        return ESP_ERR_TIMEOUT;
    }

    if (copy.type == APP_EVENT_SENSOR_UPDATED || copy.type == APP_EVENT_TIME_UPDATED) {
        ESP_LOGD(TAG, "post event: %s", app_event_type_to_str(copy.type));
    } else {
        ESP_LOGI(TAG, "post event: %s", app_event_type_to_str(copy.type));
    }

    return ESP_OK;
}

bool app_event_bus_receive(app_event_t *event, uint32_t timeout_ms)
{
    if (event == NULL || s_event_queue == NULL) {
        return false;
    }

    memset(event, 0, sizeof(*event));
    return xQueueReceive(s_event_queue, event, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

const char *app_event_type_to_str(app_event_type_t type)
{
    switch (type) {
    case APP_EVENT_NONE:
        return "APP_EVENT_NONE";
    case APP_EVENT_BUTTON:
        return "APP_EVENT_BUTTON";

    case APP_EVENT_NAV_NEXT_PAGE:
        return "APP_EVENT_NAV_NEXT_PAGE";
    case APP_EVENT_NAV_HOME:
        return "APP_EVENT_NAV_HOME";
    case APP_EVENT_AI_ACTIVATE:
        return "APP_EVENT_AI_ACTIVATE";

    case APP_EVENT_PAGE_CHANGED:
        return "APP_EVENT_PAGE_CHANGED";

    case APP_EVENT_AI_LISTENING:
        return "APP_EVENT_AI_LISTENING";
    case APP_EVENT_AI_UPLOADING:
        return "APP_EVENT_AI_UPLOADING";
    case APP_EVENT_AI_THINKING:
        return "APP_EVENT_AI_THINKING";
    case APP_EVENT_AI_SPEAKING:
        return "APP_EVENT_AI_SPEAKING";
    case APP_EVENT_AI_REPLY_TEXT:
        return "APP_EVENT_AI_REPLY_TEXT";
    case APP_EVENT_AI_DONE:
        return "APP_EVENT_AI_DONE";
    case APP_EVENT_AI_ERROR:
        return "APP_EVENT_AI_ERROR";

    case APP_EVENT_AUDIO_PLAY_DONE:
        return "APP_EVENT_AUDIO_PLAY_DONE";
    case APP_EVENT_SENSOR_UPDATED:
        return "APP_EVENT_SENSOR_UPDATED";
    case APP_EVENT_TIME_UPDATED:
        return "APP_EVENT_TIME_UPDATED";
    case APP_EVENT_NETWORK_CONNECTED:
        return "APP_EVENT_NETWORK_CONNECTED";
    case APP_EVENT_NETWORK_DISCONNECTED:
        return "APP_EVENT_NETWORK_DISCONNECTED";
    case APP_EVENT_NETWORK_UPDATED:
        return "APP_EVENT_NETWORK_UPDATED";

    default:
        return "APP_EVENT_UNKNOWN";
    }
}

const char *app_button_action_to_str(app_button_action_t action)
{
    switch (action) {
    case APP_BUTTON_ACTION_NONE:
        return "NONE";
    case APP_BUTTON_ACTION_SINGLE_CLICK:
        return "SINGLE_CLICK";
    case APP_BUTTON_ACTION_DOUBLE_CLICK:
        return "DOUBLE_CLICK";
    case APP_BUTTON_ACTION_LONG_PRESS:
        return "LONG_PRESS";
    case APP_BUTTON_ACTION_LONG_HOLD:
        return "LONG_HOLD";
    case APP_BUTTON_ACTION_VERY_LONG_PRESS:
        return "VERY_LONG_PRESS";
    default:
        return "UNKNOWN";
    }
}

const char *app_button_id_to_str(app_button_id_t id)
{
    switch (id) {
    case APP_BUTTON_ID_NONE:
        return "NONE";
    case APP_BUTTON_ID_KEY:
        return "KEY";
    case APP_BUTTON_ID_BOOT:
        return "BOOT";
    default:
        return "UNKNOWN";
    }
}
