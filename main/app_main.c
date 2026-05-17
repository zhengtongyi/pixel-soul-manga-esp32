#include "app_application.h"
#include "esp_log.h"
#include "test.h"

void app_main(void)
{
    ESP_LOGI("main", "Pixel Soul Manga start");

#if TEST_WS_CLIENT_SMOKE_ENABLED
    test_run_ws_client_smoke();
    return;
#endif

#if TEST_AI_SERVICE_SMOKE_ENABLED
    test_run_ai_service_smoke();
    return;
#endif

#if TEST_AUDIO_RECORD_SMOKE_ENABLED
    test_run_audio_record_smoke();
    return;
#endif

#if TEST_SR_SERVICE_SMOKE_ENABLED
    test_run_sr_service_smoke();
    return;
#endif

#if TEST_AUDIO_DAY8_ENABLED
    test_run_audio_day8();
#endif

#if TEST_CLOUD_PROTOCOL_ENABLED
    test_run_cloud_protocol();
#endif

    ESP_ERROR_CHECK(app_application_start());
}
