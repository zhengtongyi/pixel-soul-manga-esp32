#include "test.h"

#if TEST_SENSOR_SERVICE_SMOKE_ENABLED

#include <stdbool.h>
#include <stdint.h>

#include "bsp_board.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sensor_service.h"

static const char *TAG = "test_sensor_service";

#define TEST_SENSOR_SERVICE_REQUIRED_SAMPLES  2
#define TEST_SENSOR_SERVICE_TIMEOUT_MS        12000
#define TEST_SENSOR_SERVICE_POLL_MS           250
#define TEST_SENSOR_SERVICE_TEMP_MIN_C        (-20.0f)
#define TEST_SENSOR_SERVICE_TEMP_MAX_C        80.0f
#define TEST_SENSOR_SERVICE_HUMI_MIN_PERCENT  0.0f
#define TEST_SENSOR_SERVICE_HUMI_MAX_PERCENT  100.0f

static volatile int s_update_count;

static void test_sensor_service_on_update(void *ctx)
{
    (void)ctx;
    s_update_count++;
}

static bool test_sensor_service_snapshot_valid(const sensor_snapshot_t *snapshot)
{
    if (snapshot == NULL) {
        return false;
    }

    if (snapshot->status != SENSOR_STATUS_OK || !snapshot->valid) {
        return false;
    }

    if (snapshot->device_id == 0) {
        return false;
    }

    if (snapshot->temperature_c < TEST_SENSOR_SERVICE_TEMP_MIN_C ||
        snapshot->temperature_c > TEST_SENSOR_SERVICE_TEMP_MAX_C) {
        return false;
    }

    if (snapshot->humidity_percent < TEST_SENSOR_SERVICE_HUMI_MIN_PERCENT ||
        snapshot->humidity_percent > TEST_SENSOR_SERVICE_HUMI_MAX_PERCENT) {
        return false;
    }

    return sensor_service_is_ok();
}

static void test_sensor_service_log_snapshot(const char *prefix,
                                             const sensor_snapshot_t *snapshot)
{
    ESP_LOGI(TAG,
             "%s status=%s valid=%d temp=%.1f humi=%.1f id=0x%04X updated=%lld updates=%d is_ok=%d",
             prefix,
             sensor_status_to_str(snapshot->status),
             snapshot->valid ? 1 : 0,
             snapshot->temperature_c,
             snapshot->humidity_percent,
             snapshot->device_id,
             (long long)snapshot->updated_at_ms,
             (int)s_update_count,
             sensor_service_is_ok() ? 1 : 0);
}

void test_run_sensor_service_smoke(void)
{
    ESP_LOGW(TAG, "TEST_SENSOR_SERVICE: START");

    bsp_board_init_config_t board_config;
    bsp_board_init_config_defaults(&board_config);
    board_config.buses.i2c = true;
    board_config.buses.i2s = false;

    esp_err_t ret = bsp_board_init(&board_config);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SENSOR_SERVICE_BSP_I2C: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SENSOR_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_SENSOR_SERVICE_BSP_I2C: PASS");

    ret = sensor_service_init(test_sensor_service_on_update, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SENSOR_SERVICE_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SENSOR_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_SENSOR_SERVICE_INIT: PASS");

    ret = sensor_service_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SENSOR_SERVICE_START: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SENSOR_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_SENSOR_SERVICE_START: PASS");

    /* Wait for SensorService samples without starting the upper App stack. */
    int sample_count = 0;
    int64_t last_updated_at_ms = -1;
    sensor_snapshot_t last_snapshot = {0};

    const int loops = TEST_SENSOR_SERVICE_TIMEOUT_MS / TEST_SENSOR_SERVICE_POLL_MS;
    for (int i = 0; i < loops && sample_count < TEST_SENSOR_SERVICE_REQUIRED_SAMPLES; ++i) {
        sensor_snapshot_t snapshot = {0};
        sensor_service_get_snapshot(&snapshot);
        last_snapshot = snapshot;

        if (snapshot.updated_at_ms != last_updated_at_ms &&
            test_sensor_service_snapshot_valid(&snapshot)) {
            last_updated_at_ms = snapshot.updated_at_ms;
            sample_count++;
            test_sensor_service_log_snapshot("TEST_SENSOR_SERVICE_SAMPLE: PASS", &snapshot);
        }

        vTaskDelay(pdMS_TO_TICKS(TEST_SENSOR_SERVICE_POLL_MS));
    }

    if (sample_count < TEST_SENSOR_SERVICE_REQUIRED_SAMPLES) {
        test_sensor_service_log_snapshot("TEST_SENSOR_SERVICE_SAMPLE: FAIL last", &last_snapshot);
        ESP_LOGE(TAG,
                 "TEST_SENSOR_SERVICE: FAIL samples=%d required=%d timeout_ms=%d",
                 sample_count,
                 TEST_SENSOR_SERVICE_REQUIRED_SAMPLES,
                 TEST_SENSOR_SERVICE_TIMEOUT_MS);
        return;
    }

    ESP_LOGW(TAG, "TEST_SENSOR_SERVICE: PASS samples=%d", sample_count);
}

#endif
