#include "test.h"

#if TEST_BUTTON_SERVICE_SMOKE_ENABLED

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "button_service.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "test_button_service";

#define TEST_BUTTON_SERVICE_TIMEOUT_MS 120000
#define TEST_BUTTON_SERVICE_POLL_MS    100

typedef struct {
    button_id_t id;
    button_action_t action;
    uint32_t bit;
} test_button_required_event_t;

static const test_button_required_event_t s_required_events[] = {
    {BUTTON_ID_KEY, BUTTON_ACTION_SINGLE_CLICK, 0x01},
    {BUTTON_ID_KEY, BUTTON_ACTION_LONG_PRESS, 0x02},
    {BUTTON_ID_KEY, BUTTON_ACTION_LONG_HOLD, 0x04},
    {BUTTON_ID_KEY, BUTTON_ACTION_LONG_RELEASE, 0x08},
    {BUTTON_ID_KEY, BUTTON_ACTION_VERY_LONG_PRESS, 0x10},
    {BUTTON_ID_BOOT, BUTTON_ACTION_SINGLE_CLICK, 0x20},
    {BUTTON_ID_BOOT, BUTTON_ACTION_DOUBLE_CLICK, 0x40},
    {BUTTON_ID_BOOT, BUTTON_ACTION_LONG_PRESS, 0x80},
};

#define TEST_BUTTON_SERVICE_REQUIRED_MASK 0xffU

static volatile int s_button_events;
static volatile uint32_t s_seen_mask;

static uint32_t test_button_event_bit(button_id_t id, button_action_t action)
{
    for (size_t i = 0; i < sizeof(s_required_events) / sizeof(s_required_events[0]); ++i) {
        if (s_required_events[i].id == id &&
            s_required_events[i].action == action) {
            return s_required_events[i].bit;
        }
    }
    return 0;
}

static void test_button_log_missing(void)
{
    const uint32_t seen_mask = s_seen_mask;

    for (size_t i = 0; i < sizeof(s_required_events) / sizeof(s_required_events[0]); ++i) {
        if ((seen_mask & s_required_events[i].bit) != 0) {
            continue;
        }
        ESP_LOGW(TAG,
                 "TEST_BUTTON_SERVICE_MISSING: id=%s action=%s",
                 button_id_to_str(s_required_events[i].id),
                 button_action_to_str(s_required_events[i].action));
    }
}

static void test_button_service_on_event(const button_service_event_t *event, void *ctx)
{
    (void)ctx;

    if (event == NULL) {
        return;
    }

    s_button_events++;
    const uint32_t event_bit = test_button_event_bit(event->id, event->action);
    if (event_bit != 0) {
        s_seen_mask |= event_bit;
    }

    ESP_LOGW(TAG,
             "TEST_BUTTON_SERVICE_EVENT: id=%s action=%s count=%d seen=0x%02lx required=0x%02x",
             button_id_to_str(event->id),
             button_action_to_str(event->action),
             (int)s_button_events,
             (unsigned long)s_seen_mask,
             TEST_BUTTON_SERVICE_REQUIRED_MASK);
}

void test_run_button_service_smoke(void)
{
    ESP_LOGW(TAG, "TEST_BUTTON_SERVICE: START");
    ESP_LOGW(TAG, "TEST_BUTTON_SERVICE_MANUAL: trigger all KEY/BOOT events within %d ms",
             TEST_BUTTON_SERVICE_TIMEOUT_MS);

    s_button_events = 0;
    s_seen_mask = 0;

    esp_err_t ret = button_service_init(test_button_service_on_event, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_BUTTON_SERVICE_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_BUTTON_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_BUTTON_SERVICE_INIT: PASS");

    const int loops = TEST_BUTTON_SERVICE_TIMEOUT_MS / TEST_BUTTON_SERVICE_POLL_MS;
    for (int i = 0; i < loops; ++i) {
        if ((s_seen_mask & TEST_BUTTON_SERVICE_REQUIRED_MASK) == TEST_BUTTON_SERVICE_REQUIRED_MASK) {
            ESP_LOGW(TAG,
                     "TEST_BUTTON_SERVICE: PASS events=%d seen=0x%02lx",
                     (int)s_button_events,
                     (unsigned long)s_seen_mask);
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_BUTTON_SERVICE_POLL_MS));
    }

    test_button_log_missing();
    ESP_LOGE(TAG,
             "TEST_BUTTON_SERVICE: FAIL events=%d seen=0x%02lx required=0x%02x",
             (int)s_button_events,
             (unsigned long)s_seen_mask,
             TEST_BUTTON_SERVICE_REQUIRED_MASK);
}

#endif
