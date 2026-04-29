#include "app_network_storage.h"

#include <string.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"

static const char *TAG = "net_storage";

#define NVS_NAMESPACE "pixel_soul"
#define KEY_SSID      "ssid"
#define KEY_PASSWORD  "password"

static nvs_handle_t s_nvs_handle;
static bool s_initialized;

esp_err_t app_network_storage_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &s_nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
        return err;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "storage initialized");
    return ESP_OK;
}

esp_err_t app_network_storage_save_creds(const char *ssid, const char *password)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (ssid == NULL || strlen(ssid) == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = nvs_set_str(s_nvs_handle, KEY_SSID, ssid);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save ssid failed: %s", esp_err_to_name(err));
        return err;
    }

    if (password != NULL && strlen(password) > 0) {
        err = nvs_set_str(s_nvs_handle, KEY_PASSWORD, password);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "save password failed: %s", esp_err_to_name(err));
            return err;
        }
    }

    err = nvs_commit(s_nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "credentials saved: ssid=%s", ssid);
    return ESP_OK;
}

esp_err_t app_network_storage_load_creds(char *ssid, size_t *ssid_len,
                                         char *password, size_t *password_len)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (ssid != NULL && ssid_len != NULL) {
        esp_err_t err = nvs_get_str(s_nvs_handle, KEY_SSID, ssid, ssid_len);
        if (err != ESP_OK) {
            return err;
        }
    }

    if (password != NULL && password_len != NULL) {
        esp_err_t err = nvs_get_str(s_nvs_handle, KEY_PASSWORD, password, password_len);
        if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
            return err;
        }
    }

    return ESP_OK;
}

bool app_network_storage_has_creds(void)
{
    if (!s_initialized) {
        return false;
    }

    size_t len = 0;
    esp_err_t err = nvs_get_str(s_nvs_handle, KEY_SSID, NULL, &len);
    return (err == ESP_OK && len > 0);
}

esp_err_t app_network_storage_clear_creds(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = nvs_erase_key(s_nvs_handle, KEY_SSID);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "erase ssid failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_erase_key(s_nvs_handle, KEY_PASSWORD);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "erase password failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_commit(s_nvs_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_commit failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "credentials cleared");
    return ESP_OK;
}
