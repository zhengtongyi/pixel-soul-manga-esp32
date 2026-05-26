#include "app_test_boot_injector.h"

#ifndef AI_SESSION_AUTO_TEST_ENABLED
#define AI_SESSION_AUTO_TEST_ENABLED 0
#endif

#if AI_SESSION_AUTO_TEST_ENABLED

#include "app_event_bus.h"
#include "button_service.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network_service.h"

static const char *TAG = "AI_SESSION_AUTO_TEST";

#define AUTO_TEST_WAIT_NETWORK_TIMEOUT_MS 60000
#define AUTO_TEST_NETWORK_POLL_MS        500
#define AUTO_TEST_TASK_STACK_SIZE        3072

static TaskHandle_t s_injector_task;

static void log_network_snapshot(const char *prefix)
{
    const network_snapshot_t *snapshot = network_service_get_snapshot();

    ESP_LOGW(TAG,
             "%s status=%s wifi=%d ip=%d sta_ip=%s reason=%s",
             prefix,
             network_status_to_str(snapshot->status),
             snapshot->wifi_connected ? 1 : 0,
             snapshot->has_ip ? 1 : 0,
             snapshot->sta_ip,
             snapshot->reason);
}

static esp_err_t post_boot_long_press(void)
{
    app_event_t event = {
        .type = APP_EVENT_BUTTON,
        .timestamp_ms = esp_timer_get_time() / 1000,
        .payload.button = {
            .id = BUTTON_ID_BOOT,
            .action = BUTTON_ACTION_LONG_PRESS,
        },
    };

    return app_event_bus_post(&event);
}

static void auto_test_boot_injector_task(void *arg)
{
    (void)arg;

    ESP_LOGW(TAG,
             "enabled; waiting network ready before BOOT injection timeout_ms=%d",
             AUTO_TEST_WAIT_NETWORK_TIMEOUT_MS);

    const int64_t start_ms = esp_timer_get_time() / 1000;
    while (!network_service_is_connected()) {
        const int64_t now_ms = esp_timer_get_time() / 1000;
        if (now_ms - start_ms >= AUTO_TEST_WAIT_NETWORK_TIMEOUT_MS) {
            log_network_snapshot("network not ready; skip BOOT injection");
            s_injector_task = NULL;
            vTaskDelete(NULL);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(AUTO_TEST_NETWORK_POLL_MS));
    }

    log_network_snapshot("network ready; inject BOOT LONG_PRESS");

    esp_err_t ret = post_boot_long_press();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "BOOT injection failed: %s", esp_err_to_name(ret));
    } else {
        ESP_LOGW(TAG, "BOOT LONG_PRESS injected");
    }

    s_injector_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t app_test_boot_injector_start(void)
{
    if (s_injector_task != NULL) {
        return ESP_OK;
    }

    if (xTaskCreate(auto_test_boot_injector_task,
                    "ai_auto_boot",
                    AUTO_TEST_TASK_STACK_SIZE,
                    NULL,
                    tskIDLE_PRIORITY + 1,
                    &s_injector_task) != pdPASS) {
        ESP_LOGE(TAG, "create injector task failed");
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

#else

esp_err_t app_test_boot_injector_start(void)
{
    return ESP_OK;
}

#endif
