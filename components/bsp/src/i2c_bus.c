#include "i2c_bus.h"

#include "bsp_i2c.h"
#include "bsp_config.h"
#include "freertos/FreeRTOS.h"

#include <string.h>

esp_err_t i2c_bus_init(void)
{
    return bsp_i2c_bus_init();
}

bool i2c_bus_is_ready(void)
{
    return bsp_i2c_bus_is_ready();
}

i2c_master_bus_handle_t i2c_bus_get_handle(void)
{
    i2c_master_bus_handle_t bus = NULL;
    if (bsp_i2c_bus_get(&bus) != ESP_OK) {
        return NULL;
    }

    return bus;
}

esp_err_t i2c_bus_add_device(uint8_t device_address,
                                 uint32_t scl_speed_hz,
                                 i2c_master_dev_handle_t *out_dev)
{
    i2c_master_bus_handle_t bus = NULL;

    if (out_dev == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (bsp_i2c_bus_get(&bus) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = device_address,
        .scl_speed_hz = scl_speed_hz,
    };

    return i2c_master_bus_add_device(bus, &dev_cfg, out_dev);
}

esp_err_t i2c_bus_write(i2c_master_dev_handle_t dev,
                        const uint8_t *data,
                        size_t len)
{
    if (dev == NULL || data == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_transmit(dev, data, len, pdMS_TO_TICKS(BSP_I2C_TIMEOUT_MS));
}

esp_err_t i2c_bus_read(i2c_master_dev_handle_t dev,
                       uint8_t *data,
                       size_t len)
{
    if (dev == NULL || data == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    return i2c_master_receive(dev, data, len, pdMS_TO_TICKS(BSP_I2C_TIMEOUT_MS));
}

esp_err_t i2c_bus_write_read(i2c_master_dev_handle_t dev,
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
                                       pdMS_TO_TICKS(BSP_I2C_TIMEOUT_MS));
}

esp_err_t i2c_bus_read_reg(i2c_master_dev_handle_t dev,
                           uint8_t reg,
                           uint8_t *data,
                           size_t len)
{
    return i2c_bus_write_read(dev, &reg, 1, data, len);
}

esp_err_t i2c_bus_write_reg(i2c_master_dev_handle_t dev,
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

    return i2c_bus_write(dev, buf, len + 1);
}
