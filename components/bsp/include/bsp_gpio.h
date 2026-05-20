#pragma once

#include "driver/gpio.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t bsp_gpio_set_level(gpio_num_t gpio, int level);

#ifdef __cplusplus
}
#endif
