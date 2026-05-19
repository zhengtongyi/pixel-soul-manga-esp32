#include "test.h"

#if TEST_TIME_SERVICE_SMOKE_ENABLED

#include <stdbool.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "test_service_common.h"
#include "time_service.h"

static const char *TAG = "test_time_service";

#define TEST_TIME_SERVICE_TIMEOUT_MS 5000
#define TEST_TIME_SERVICE_POLL_MS    250

static volatile int s_time_updates;

static void test_time_service_on_update(void *ctx)
{
    (void)ctx;
    s_time_updates++;
}

static bool test_time_snapshot_valid(const time_snapshot_t *snapshot)
{
    return snapshot != NULL &&
           snapshot->rtc_present &&
           snapshot->valid &&
           snapshot->year >= 2024 &&
           snapshot->month >= 1 && snapshot->month <= 12 &&
           snapshot->day >= 1 && snapshot->day <= 31 &&
           snapshot->hour >= 0 && snapshot->hour <= 23 &&
           snapshot->minute >= 0 && snapshot->minute <= 59;
}

static void test_time_log_snapshot(const char *prefix, const time_snapshot_t *snapshot)
{
    ESP_LOGI(TAG,
             "%s valid=%d source=%s rtc_present=%d rtc_valid=%d sntp=%d date=%s time=%s year=%d updates=%d",
             prefix,
             snapshot->valid ? 1 : 0,
             time_sync_source_to_str(snapshot->sync_source),
             snapshot->rtc_present ? 1 : 0,
             snapshot->rtc_valid ? 1 : 0,
             snapshot->sntp_synced ? 1 : 0,
             snapshot->date_text,
             snapshot->time_text,
             snapshot->year,
             (int)s_time_updates);
}

void test_run_time_service_smoke(void)
{
    ESP_LOGW(TAG, "TEST_TIME_SERVICE: START");

    esp_err_t ret = test_board_init_buses(true, false);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TIME_SERVICE_BSP_I2C: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_TIME_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_TIME_SERVICE_BSP_I2C: PASS");

    ret = time_service_init(test_time_service_on_update, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TIME_SERVICE_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_TIME_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_TIME_SERVICE_INIT: PASS");

    ret = time_service_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_TIME_SERVICE_START: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_TIME_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_TIME_SERVICE_START: PASS");

    time_snapshot_t last = {0};
    const int loops = TEST_TIME_SERVICE_TIMEOUT_MS / TEST_TIME_SERVICE_POLL_MS;
    for (int i = 0; i < loops; ++i) {
        time_service_get_snapshot(&last);
        if (test_time_snapshot_valid(&last) && time_service_is_valid()) {
            test_time_log_snapshot("TEST_TIME_SERVICE_SNAPSHOT: PASS", &last);
            ESP_LOGW(TAG, "TEST_TIME_SERVICE: PASS");
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_TIME_SERVICE_POLL_MS));
    }

    test_time_log_snapshot("TEST_TIME_SERVICE_SNAPSHOT: FAIL last", &last);
    ESP_LOGE(TAG, "TEST_TIME_SERVICE: FAIL");
}

#endif
