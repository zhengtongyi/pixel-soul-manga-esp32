#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_network_dns_start(const uint8_t ip[4]);
esp_err_t app_network_dns_stop(void);
bool app_network_dns_is_running(void);

#ifdef __cplusplus
}
#endif
