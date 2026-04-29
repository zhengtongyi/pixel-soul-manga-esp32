#include "app_i2c_bus.h"

#include "app_config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#include <string.h>

static const char *TAG = "i2c_bus";

static i2c_master_bus_handle_t s_bus;
static bool s_ready;

esp_err_t app_i2c_bus_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = APP_I2C_MASTER_PORT,
        .scl_io_num = APP_I2C_MASTER_SCL_GPIO,
        .sda_io_num = APP_I2C_MASTER_SDA_GPIO,
        .glitch_ignore_cnt = 7,
        .flags = {
            .enable_internal_pullup = true,
        },
    };

    esp_err_t ret = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "new master bus failed: %s", esp_err_to_name(ret));
        s_ready = false;
        return ret;
    }

    s_ready = true;
    ESP_LOGI(TAG, "I2C bus init ok, port=%d, scl=%d, sda=%d",
             APP_I2C_MASTER_PORT,
             APP_I2C_MASTER_SCL_GPIO,
             APP_I2C_MASTER_SDA_GPIO);

    return ESP_OK;
}

bool app_i2c_bus_is_ready(void)
{
    return s_ready && s_bus != NULL;
}

i2c_master_bus_handle_t app_i2c_bus_get_handle(void)
{
    return s_bus;
}

esp_err_t app_i2c_bus_add_device(uint8_t device_address,
                                 uint32_t scl_speed_hz,
                                 i2c_master_dev_handle_t *out_dev)
{
    if (!app_i2c_bus_is_ready() || out_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = device_address,
        .scl_speed_hz = scl_speed_hz,
    };

    return i2c_master_bus_add_device(s_bus, &dev_cfg, out_dev);
}

esp_err_t app_i2c_write(i2c_master_dev_handle_t dev,
                        const uint8_t *data,
                        size_t len)
{
    if (dev == NULL || data == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_transmit(dev, data, len, pdMS_TO_TICKS(APP_I2C_TIMEOUT_MS));
}

esp_err_t app_i2c_read(i2c_master_dev_handle_t dev,
                       uint8_t *data,
                       size_t len)
{
    if (dev == NULL || data == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_receive(dev, data, len, pdMS_TO_TICKS(APP_I2C_TIMEOUT_MS));
}

esp_err_t app_i2c_write_read(i2c_master_dev_handle_t dev,
                             const uint8_t *write_buf,
                             size_t write_len,
                             uint8_t *read_buf,
                             size_t read_len)
{
    if (dev == NULL || write_buf == NULL || write_len == 0 ||
        read_buf == NULL || read_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_transmit_receive(dev,
                                       write_buf,
                                       write_len,
                                       read_buf,
                                       read_len,
                                       pdMS_TO_TICKS(APP_I2C_TIMEOUT_MS));
}

esp_err_t app_i2c_read_reg(i2c_master_dev_handle_t dev,
                           uint8_t reg,
                           uint8_t *data,
                           size_t len)
{
    return app_i2c_write_read(dev, &reg, 1, data, len);
}

esp_err_t app_i2c_write_reg(i2c_master_dev_handle_t dev,
                            uint8_t reg,
                            const uint8_t *data,
                            size_t len)
{
    if (dev == NULL || data == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t buf[16];

    if (len + 1 > sizeof(buf)) {
        return ESP_ERR_INVALID_SIZE;
    }

    buf[0] = reg;
    memcpy(&buf[1], data, len);

    return app_i2c_write(dev, buf, len + 1);
}
