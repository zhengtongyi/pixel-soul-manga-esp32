#include "sensor_service.h"

#include "bsp_board.h"
#include "bsp_i2c.h"
#include "service_config.h"
#include "sensor/shtc3.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "sensor_service";

static shtc3_t s_shtc3;
static sensor_snapshot_t s_snapshot;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static bool s_initialized;
static sensor_service_update_cb_t s_update_cb;
static void *s_update_ctx;

static void notify_sensor_updated(void)
{
    if (s_update_cb != NULL) {
        s_update_cb(s_update_ctx);
    }
}

static void sensor_set_unavailable(sensor_status_t status)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    s_snapshot.status = status;
    s_snapshot.valid = false;
    snprintf(s_snapshot.temp_text, sizeof(s_snapshot.temp_text), "--.-C");
    snprintf(s_snapshot.humidity_text, sizeof(s_snapshot.humidity_text), "--%%");
    snprintf(s_snapshot.env_text, sizeof(s_snapshot.env_text), "N/A");
    snprintf(s_snapshot.status_text, sizeof(s_snapshot.status_text),
             status == SENSOR_STATUS_NOT_FOUND ? "N/A" : "Error");
    s_snapshot.updated_at_ms = esp_timer_get_time() / 1000;

    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

static void sensor_update_ok(float temp, float humi)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    s_snapshot.status = SENSOR_STATUS_OK;
    s_snapshot.valid = true;
    s_snapshot.temperature_c = temp;
    s_snapshot.humidity_percent = humi;
    s_snapshot.device_id = s_shtc3.device_id;
    s_snapshot.fail_count = 0;
    s_snapshot.updated_at_ms = esp_timer_get_time() / 1000;

    snprintf(s_snapshot.temp_text, sizeof(s_snapshot.temp_text), "%.1fC", temp);
    snprintf(s_snapshot.humidity_text, sizeof(s_snapshot.humidity_text), "%.0f%%", humi);
    snprintf(s_snapshot.env_text, sizeof(s_snapshot.env_text), "%.1fC / %.0f%%", temp, humi);
    snprintf(s_snapshot.status_text, sizeof(s_snapshot.status_text), "OK");

    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

static void sensor_task(void *arg)
{
    (void)arg;

    while (true) {
        float temp = 0.0f;
        float humi = 0.0f;

        esp_err_t ret = shtc3_read(&s_shtc3, &temp, &humi);
        if (ret == ESP_OK) {
            sensor_update_ok(temp, humi);
            ESP_LOGI(TAG, "SHTC3 %.1fC %.0f%%", temp, humi);
        } else {
            if (s_lock != NULL) {
                xSemaphoreTake(s_lock, portMAX_DELAY);
            }

            s_snapshot.status = SENSOR_STATUS_ERROR;
            s_snapshot.valid = false;
            s_snapshot.fail_count++;
            s_snapshot.updated_at_ms = esp_timer_get_time() / 1000;
            snprintf(s_snapshot.temp_text, sizeof(s_snapshot.temp_text), "--.-C");
            snprintf(s_snapshot.humidity_text, sizeof(s_snapshot.humidity_text), "--%%");
            snprintf(s_snapshot.env_text, sizeof(s_snapshot.env_text), "Error");
            snprintf(s_snapshot.status_text, sizeof(s_snapshot.status_text), "Error");

            if (s_lock != NULL) {
                xSemaphoreGive(s_lock);
            }

            ESP_LOGW(TAG, "SHTC3 read failed: %s", esp_err_to_name(ret));
        }

        notify_sensor_updated();

        vTaskDelay(pdMS_TO_TICKS(SERVICE_SHTC3_READ_INTERVAL_MS));
    }
}

esp_err_t sensor_service_init(sensor_service_update_cb_t update_cb, void *ctx)
{
    s_update_cb = update_cb;
    s_update_ctx = ctx;

    if (s_initialized) {
        return ESP_OK;
    }

    memset(&s_snapshot, 0, sizeof(s_snapshot));
    s_snapshot.status = SENSOR_STATUS_INIT;

    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    const bsp_board_config_t *board_config = bsp_board_get_config();
    i2c_master_bus_handle_t i2c_bus = NULL;

    esp_err_t ret = bsp_i2c_bus_init();
    if (ret == ESP_OK) {
        ret = bsp_i2c_bus_get(&i2c_bus);
    }
    if (ret != ESP_OK || board_config == NULL) {
        ESP_LOGW(TAG, "SHTC3 bus unavailable: %s", esp_err_to_name(ret));
        sensor_set_unavailable(SENSOR_STATUS_NOT_FOUND);

        s_initialized = true;
        return ESP_OK;
    }

    const shtc3_config_t shtc3_config = {
        .bus = i2c_bus,
        .device_address = board_config->shtc3_addr,
        .scl_speed_hz = board_config->i2c_freq_hz,
        .timeout_ms = board_config->i2c_timeout_ms,
        .temperature_offset_c = board_config->shtc3_temp_offset_c,
    };

    ret = shtc3_init(&s_shtc3, &shtc3_config);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SHTC3 unavailable: %s", esp_err_to_name(ret));
        sensor_set_unavailable(SENSOR_STATUS_NOT_FOUND);

        // peripheral not found is not fatal
        s_initialized = true;
        return ESP_OK;
    }

    sensor_set_unavailable(SENSOR_STATUS_INIT);
    s_snapshot.device_id = s_shtc3.device_id;

    s_initialized = true;
    return ESP_OK;
}

esp_err_t sensor_service_start(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (!shtc3_is_ready(&s_shtc3)) {
        notify_sensor_updated();
        return ESP_OK;
    }

    if (s_task != NULL) {
        return ESP_OK;
    }

    BaseType_t ok = xTaskCreate(sensor_task,
                                "sensor_service",
                                3072,
                                NULL,
                                4,
                                &s_task);

    return ok == pdPASS ? ESP_OK : ESP_FAIL;
}

void sensor_service_get_snapshot(sensor_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    *out = s_snapshot;

    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

bool sensor_service_is_ok(void)
{
    bool ok;

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    ok = s_snapshot.status == SENSOR_STATUS_OK && s_snapshot.valid;

    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }

    return ok;
}
