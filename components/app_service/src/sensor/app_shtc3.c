#include "app_shtc3.h"

#include "app_config.h"
#include "app_i2c_bus.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

#define SHTC3_CMD_READ_ID           0xEFC8
#define SHTC3_CMD_SOFT_RESET        0x805D
#define SHTC3_CMD_SLEEP             0xB098
#define SHTC3_CMD_WAKEUP            0x3517
#define SHTC3_CMD_MEAS_T_RH_POLLING 0x7866

static const char *TAG = "shtc3";

static uint8_t shtc3_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0xFF;

    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];

        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x80) {
                crc = (crc << 1) ^ 0x31;
            } else {
                crc <<= 1;
            }
        }
    }

    return crc;
}

static bool shtc3_check_crc(const uint8_t *data, size_t len, uint8_t checksum)
{
    return shtc3_crc8(data, len) == checksum;
}

static esp_err_t shtc3_write_cmd(app_shtc3_t *ctx, uint16_t cmd)
{
    uint8_t buf[2] = {
        (uint8_t)(cmd >> 8),
        (uint8_t)(cmd & 0xFF),
    };

    return app_i2c_write(ctx->dev, buf, sizeof(buf));
}

static float shtc3_calc_temperature(uint16_t raw)
{
    return -45.0f + 175.0f * ((float)raw / 65536.0f) + APP_SHTC3_TEMP_OFFSET_C;
}

static float shtc3_calc_humidity(uint16_t raw)
{
    return 100.0f * ((float)raw / 65536.0f);
}

static esp_err_t shtc3_read_id(app_shtc3_t *ctx)
{
    uint8_t cmd[2] = {
        (uint8_t)(SHTC3_CMD_READ_ID >> 8),
        (uint8_t)(SHTC3_CMD_READ_ID & 0xFF),
    };
    uint8_t rx[3] = {0};

    esp_err_t ret = app_i2c_write_read(ctx->dev, cmd, sizeof(cmd), rx, sizeof(rx));
    if (ret != ESP_OK) {
        return ret;
    }

    if (!shtc3_check_crc(rx, 2, rx[2])) {
        return ESP_ERR_INVALID_CRC;
    }

    ctx->device_id = ((uint16_t)rx[0] << 8) | rx[1];
    return ESP_OK;
}

esp_err_t app_shtc3_init(app_shtc3_t *ctx)
{
    if (ctx == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(ctx, 0, sizeof(*ctx));

    esp_err_t ret = app_i2c_bus_add_device(APP_SHTC3_I2C_ADDR,
                                           APP_I2C_MASTER_FREQ_HZ,
                                           &ctx->dev);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "add device failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ret = shtc3_write_cmd(ctx, SHTC3_CMD_WAKEUP);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "wakeup failed: %s", esp_err_to_name(ret));
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(50));

    ret = shtc3_write_cmd(ctx, SHTC3_CMD_SOFT_RESET);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "soft reset failed: %s", esp_err_to_name(ret));
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    ret = shtc3_read_id(ctx);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "read id failed: %s", esp_err_to_name(ret));
        return ret;
    }

    shtc3_write_cmd(ctx, SHTC3_CMD_SLEEP);

    ctx->ready = true;

    ESP_LOGI(TAG, "SHTC3 init ok, id=0x%04X", ctx->device_id);
    return ESP_OK;
}

esp_err_t app_shtc3_read(app_shtc3_t *ctx, float *temperature_c, float *humidity_percent)
{
    if (ctx == NULL || !ctx->ready || temperature_c == NULL || humidity_percent == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t ret = shtc3_write_cmd(ctx, SHTC3_CMD_WAKEUP);
    if (ret != ESP_OK) {
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(2));

    ret = shtc3_write_cmd(ctx, SHTC3_CMD_MEAS_T_RH_POLLING);
    if (ret != ESP_OK) {
        shtc3_write_cmd(ctx, SHTC3_CMD_SLEEP);
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t rx[6] = {0};
    ret = app_i2c_read(ctx->dev, rx, sizeof(rx));

    // ensure SHTC3 goes back to sleep regardless of result
    shtc3_write_cmd(ctx, SHTC3_CMD_SLEEP);

    if (ret != ESP_OK) {
        return ret;
    }

    if (!shtc3_check_crc(&rx[0], 2, rx[2])) {
        return ESP_ERR_INVALID_CRC;
    }

    if (!shtc3_check_crc(&rx[3], 2, rx[5])) {
        return ESP_ERR_INVALID_CRC;
    }

    uint16_t raw_t = ((uint16_t)rx[0] << 8) | rx[1];
    uint16_t raw_h = ((uint16_t)rx[3] << 8) | rx[4];

    *temperature_c = shtc3_calc_temperature(raw_t);
    *humidity_percent = shtc3_calc_humidity(raw_h);

    return ESP_OK;
}

bool app_shtc3_is_ready(const app_shtc3_t *ctx)
{
    return ctx != NULL && ctx->ready;
}
