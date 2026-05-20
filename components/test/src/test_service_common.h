#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "bsp_board.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network_service.h"

static inline esp_err_t test_board_init_buses(bool i2c, bool i2s)
{
    bsp_board_init_config_t config;
    bsp_board_init_config_defaults(&config);
    config.buses.i2c = i2c;
    config.buses.i2s = i2s;
    return bsp_board_init(&config);
}

static inline bool test_network_wait_connected(const char *tag,
                                               const char *prefix,
                                               uint32_t timeout_ms)
{
    const uint32_t poll_ms = 500;
    const uint32_t loops = timeout_ms / poll_ms;

    for (uint32_t i = 0; i < loops; ++i) {
        const network_snapshot_t *snapshot = network_service_get_snapshot();
        if (network_service_is_connected()) {
            ESP_LOGW(tag,
                     "%s_CONNECTED: PASS ssid=%s ip=%s",
                     prefix,
                     snapshot->sta_ssid,
                     snapshot->sta_ip);
            return true;
        }

        if ((i % 4U) == 0U) {
            ESP_LOGI(tag,
                     "%s_WAIT status=%s wifi=%d ip=%d ssid=%s reason=%s",
                     prefix,
                     network_status_to_str(snapshot->status),
                     snapshot->wifi_connected ? 1 : 0,
                     snapshot->has_ip ? 1 : 0,
                     snapshot->sta_ssid,
                     snapshot->reason);
        }
        vTaskDelay(pdMS_TO_TICKS(poll_ms));
    }

    return false;
}

static inline esp_err_t test_network_start_and_wait_connected(const char *tag,
                                                              const char *prefix,
                                                              uint32_t timeout_ms)
{
    esp_err_t ret = network_service_init(NULL, NULL);
    if (ret != ESP_OK) {
        ESP_LOGE(tag, "%s_INIT: FAIL err=%s", prefix, esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGW(tag, "%s_INIT: PASS", prefix);

    ret = network_service_start_async();
    if (ret != ESP_OK) {
        ESP_LOGE(tag, "%s_START: FAIL err=%s", prefix, esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGW(tag, "%s_START: PASS", prefix);

    return test_network_wait_connected(tag, prefix, timeout_ms) ? ESP_OK : ESP_ERR_TIMEOUT;
}
