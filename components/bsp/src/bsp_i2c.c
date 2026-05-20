#include "bsp_i2c.h"

#include "bsp_board.h"
#include "esp_log.h"

static const char *TAG = "bsp_i2c";

static i2c_master_bus_handle_t s_bus;
static bool s_ready;

esp_err_t bsp_i2c_bus_init(void)
{
    if (s_ready) {
        return ESP_OK;
    }

    const bsp_board_config_t *config = bsp_board_get_config();
    if (config == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = config->i2c_port,
        .scl_io_num = config->i2c_scl_io,
        .sda_io_num = config->i2c_sda_io,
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
             config->i2c_port,
             config->i2c_scl_io,
             config->i2c_sda_io);

    return ESP_OK;
}

bool bsp_i2c_bus_is_ready(void)
{
    return s_ready && s_bus != NULL;
}

esp_err_t bsp_i2c_bus_get(i2c_master_bus_handle_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!bsp_i2c_bus_is_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    *out = s_bus;
    return ESP_OK;
}
