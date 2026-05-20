#include "bsp_gpio.h"

esp_err_t bsp_gpio_set_level(gpio_num_t gpio, int level)
{
    if (gpio == GPIO_NUM_NC) {
        return ESP_OK;
    }

    return gpio_set_level(gpio, level);
}
