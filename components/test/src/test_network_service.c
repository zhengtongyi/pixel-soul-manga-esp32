#include "test.h"

#if TEST_NETWORK_SERVICE_SMOKE_ENABLED

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network_service.h"
#include "test_service_common.h"

static const char *TAG = "test_network_service";

#define TEST_NETWORK_SERVICE_TIMEOUT_MS 20000

static volatile int s_network_updates;

static void test_network_service_on_update(void *ctx)
{
    (void)ctx;
    s_network_updates++;
}

void test_run_network_service_smoke(void)
{
    ESP_LOGW(TAG, "TEST_NETWORK_SERVICE: START");

    esp_err_t ret = network_service_init(test_network_service_on_update, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_NETWORK_SERVICE_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_NETWORK_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_NETWORK_SERVICE_INIT: PASS");

    ret = network_service_start_async();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_NETWORK_SERVICE_START: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_NETWORK_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_NETWORK_SERVICE_START: PASS");

    if (test_network_wait_connected(TAG, "TEST_NETWORK_SERVICE", TEST_NETWORK_SERVICE_TIMEOUT_MS)) {
        const network_snapshot_t *snapshot = network_service_get_snapshot();
        ESP_LOGW(TAG,
                 "TEST_NETWORK_SERVICE: PASS status=%s ssid=%s ip=%s updates=%d",
                 network_status_to_str(snapshot->status),
                 snapshot->sta_ssid,
                 snapshot->sta_ip,
                 (int)s_network_updates);
        return;
    }

    const network_snapshot_t *snapshot = network_service_get_snapshot();
    ESP_LOGE(TAG,
             "TEST_NETWORK_SERVICE: FAIL status=%s wifi=%d ip=%d provisioning=%d reason=%s updates=%d",
             network_status_to_str(snapshot->status),
             snapshot->wifi_connected ? 1 : 0,
             snapshot->has_ip ? 1 : 0,
             snapshot->provisioning_active ? 1 : 0,
             snapshot->reason,
             (int)s_network_updates);
}

#endif
