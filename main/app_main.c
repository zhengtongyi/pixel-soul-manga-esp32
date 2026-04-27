#include "app_core.h"
#include "esp_log.h"

void app_main(void)
{
    ESP_LOGI("main", "Pixel Soul Manga start");
    ESP_ERROR_CHECK(app_core_start());
}
