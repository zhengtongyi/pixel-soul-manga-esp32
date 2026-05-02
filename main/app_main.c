#include "app_application.h"
#include "esp_log.h"
#include "test.h"

void app_main(void)
{
    ESP_LOGI("main", "Pixel Soul Manga start");

#if TEST_AUDIO_DAY8_ENABLED
    test_run_audio_day8();
#endif

    ESP_ERROR_CHECK(app_application_start());
}
