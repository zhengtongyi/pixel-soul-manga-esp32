#include "sd_service.h"

#include "bsp_config.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "sd_service";

static sd_service_snapshot_t s_snapshot = {
    .status = SD_SERVICE_STATUS_UNKNOWN,
    .mounted = false,
    .last_error = ESP_OK,
    .capacity_bytes = 0,
    .status_text = "N/A",
};
static sdmmc_card_t *s_card;
static bool s_initialized;

static void set_snapshot(sd_service_status_t status,
                         bool mounted,
                         esp_err_t error,
                         uint64_t capacity_bytes,
                         const char *text)
{
    s_snapshot.status = status;
    s_snapshot.mounted = mounted;
    s_snapshot.last_error = error;
    s_snapshot.capacity_bytes = capacity_bytes;
    snprintf(s_snapshot.status_text, sizeof(s_snapshot.status_text), "%s", text);
}

static bool is_card_missing_error(esp_err_t error)
{
    return error == ESP_ERR_TIMEOUT || error == ESP_ERR_NOT_FOUND;
}

esp_err_t sd_service_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    set_snapshot(SD_SERVICE_STATUS_INIT, false, ESP_OK, 0, "N/A");

    /* v1 只做启动期同步挂载：无卡或挂载失败不阻塞主 App。 */
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {
        .format_if_mount_failed = false,
        .max_files = BSP_SD_MAX_FILES,
        .allocation_unit_size = BSP_SD_ALLOC_UNIT_SIZE,
        .disk_status_check_enable = false,
    };

    /* 引脚按厂家 ESP32-S3-RLCD-4.2 SD Card 示例：SDMMC 1-bit。 */
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot_config = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_config.width = BSP_SD_BUS_WIDTH;
    slot_config.clk = BSP_SD_CLK_GPIO;
    slot_config.cmd = BSP_SD_CMD_GPIO;
    slot_config.d0 = BSP_SD_D0_GPIO;

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(BSP_SD_MOUNT_POINT,
                                            &host,
                                            &slot_config,
                                            &mount_config,
                                            &s_card);
    s_initialized = true;

    if (ret != ESP_OK || s_card == NULL) {
        if (is_card_missing_error(ret)) {
            set_snapshot(SD_SERVICE_STATUS_NOT_FOUND, false, ret, 0, "N/A");
            ESP_LOGW(TAG, "SD card not found: %s", esp_err_to_name(ret));
        } else {
            set_snapshot(SD_SERVICE_STATUS_ERROR, false, ret, 0, "Error");
            ESP_LOGW(TAG, "SD card mount failed: %s", esp_err_to_name(ret));
        }
        return ESP_OK;
    }

    uint64_t capacity_bytes = (uint64_t)s_card->csd.capacity * s_card->csd.sector_size;
    set_snapshot(SD_SERVICE_STATUS_READY, true, ESP_OK, capacity_bytes, "Ready");
    sdmmc_card_print_info(stdout, s_card);
    ESP_LOGI(TAG, "SD card ready mount=%s size=%lluMB",
             BSP_SD_MOUNT_POINT,
             capacity_bytes / (1024ULL * 1024ULL));
    return ESP_OK;
}

void sd_service_get_snapshot(sd_service_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }

    *out = s_snapshot;
}

bool sd_service_is_ready(void)
{
    return s_snapshot.status == SD_SERVICE_STATUS_READY && s_snapshot.mounted;
}
