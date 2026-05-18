#include "pcf85063.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#include <string.h>

#define PCF85063_REG_SECONDS  0x04
#define PCF85063_REG_MINUTES  0x05
#define PCF85063_REG_HOURS    0x06
#define PCF85063_REG_DAYS     0x07
#define PCF85063_REG_WEEKDAYS 0x08
#define PCF85063_REG_MONTHS   0x09
#define PCF85063_REG_YEARS    0x0A

#define PCF85063_SECONDS_VL_BIT 0x80

static const char *TAG = "pcf85063";

static uint8_t bcd_to_dec(uint8_t val)
{
    return (uint8_t)(((val >> 4) * 10) + (val & 0x0F));
}

static uint8_t dec_to_bcd(uint8_t val)
{
    return (uint8_t)(((val / 10) << 4) | (val % 10));
}

static esp_err_t pcf85063_read_reg(pcf85063_t *ctx, uint8_t reg, uint8_t *data, size_t len)
{
    if (ctx == NULL || ctx->dev == NULL || data == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_transmit_receive(ctx->dev,
                                       &reg,
                                       1,
                                       data,
                                       len,
                                       pdMS_TO_TICKS(ctx->timeout_ms));
}

static esp_err_t pcf85063_write_reg(pcf85063_t *ctx,
                                    uint8_t reg,
                                    const uint8_t *data,
                                    size_t len)
{
    if (ctx == NULL || ctx->dev == NULL || data == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t buf[16];
    if (len + 1 > sizeof(buf)) {
        return ESP_ERR_INVALID_SIZE;
    }

    buf[0] = reg;
    memcpy(&buf[1], data, len);

    return i2c_master_transmit(ctx->dev, buf, len + 1, pdMS_TO_TICKS(ctx->timeout_ms));
}

esp_err_t pcf85063_init(pcf85063_t *ctx, const pcf85063_config_t *config)
{
    if (ctx == NULL || config == NULL || config->bus == NULL ||
        config->device_address == 0 || config->scl_speed_hz == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(ctx, 0, sizeof(*ctx));
    ctx->timeout_ms = config->timeout_ms == 0 ? 1000 : config->timeout_ms;
    ctx->valid_min_year = config->valid_min_year == 0 ? 2024 : config->valid_min_year;

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = config->device_address,
        .scl_speed_hz = config->scl_speed_hz,
    };

    esp_err_t ret = i2c_master_bus_add_device(config->bus, &dev_cfg, &ctx->dev);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "add device failed: %s", esp_err_to_name(ret));
        ctx->present = false;
        return ret;
    }

    uint8_t probe = 0;
    ret = pcf85063_read_reg(ctx, PCF85063_REG_SECONDS, &probe, 1);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "probe failed: %s", esp_err_to_name(ret));
        ctx->present = false;
        return ret;
    }

    ctx->present = true;
    ESP_LOGI(TAG, "PCF85063 present");
    return ESP_OK;
}

esp_err_t pcf85063_read_time(pcf85063_t *ctx, struct tm *out_tm, bool *out_valid)
{
    if (ctx == NULL || out_tm == NULL || out_valid == NULL || !ctx->present) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t buf[7] = {0};

    esp_err_t ret = pcf85063_read_reg(ctx, PCF85063_REG_SECONDS, buf, sizeof(buf));
    if (ret != ESP_OK) {
        *out_valid = false;
        return ret;
    }

    bool voltage_low = (buf[0] & PCF85063_SECONDS_VL_BIT) != 0;

    memset(out_tm, 0, sizeof(*out_tm));

    int second = bcd_to_dec(buf[0] & 0x7F);
    int minute = bcd_to_dec(buf[1] & 0x7F);
    int hour   = bcd_to_dec(buf[2] & 0x3F);
    int day    = bcd_to_dec(buf[3] & 0x3F);
    int wday   = bcd_to_dec(buf[4] & 0x07);
    int month  = bcd_to_dec(buf[5] & 0x1F);
    int year   = 2000 + bcd_to_dec(buf[6]);

    out_tm->tm_sec = second;
    out_tm->tm_min = minute;
    out_tm->tm_hour = hour;
    out_tm->tm_mday = day;
    out_tm->tm_mon = month - 1;
    out_tm->tm_year = year - 1900;
    out_tm->tm_wday = wday;
    out_tm->tm_isdst = -1;

    *out_valid = !voltage_low &&
                 year >= ctx->valid_min_year &&
                 month >= 1 && month <= 12 &&
                 day >= 1 && day <= 31 &&
                 hour >= 0 && hour <= 23 &&
                 minute >= 0 && minute <= 59 &&
                 second >= 0 && second <= 59;

    return ESP_OK;
}

esp_err_t pcf85063_write_time(pcf85063_t *ctx, const struct tm *tm_time)
{
    if (ctx == NULL || tm_time == NULL || !ctx->present) {
        return ESP_ERR_INVALID_ARG;
    }

    int year = tm_time->tm_year + 1900;

    if (year < 2000 || year > 2099) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t buf[7] = {
        dec_to_bcd((uint8_t)tm_time->tm_sec),
        dec_to_bcd((uint8_t)tm_time->tm_min),
        dec_to_bcd((uint8_t)tm_time->tm_hour),
        dec_to_bcd((uint8_t)tm_time->tm_mday),
        dec_to_bcd((uint8_t)tm_time->tm_wday),
        dec_to_bcd((uint8_t)(tm_time->tm_mon + 1)),
        dec_to_bcd((uint8_t)(year - 2000)),
    };

    return pcf85063_write_reg(ctx, PCF85063_REG_SECONDS, buf, sizeof(buf));
}

bool pcf85063_is_present(const pcf85063_t *ctx)
{
    return ctx != NULL && ctx->present;
}
