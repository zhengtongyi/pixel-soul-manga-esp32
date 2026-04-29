#pragma once

#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t app_network_storage_init(void);
esp_err_t app_network_storage_save_creds(const char *ssid, const char *password);
esp_err_t app_network_storage_load_creds(char *ssid, size_t *ssid_len,
                                         char *password, size_t *password_len);
bool app_network_storage_has_creds(void);
esp_err_t app_network_storage_clear_creds(void);

#ifdef __cplusplus
}
#endif
