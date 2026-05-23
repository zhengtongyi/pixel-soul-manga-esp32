#include "app_application.h"
#include "bsp_board.h"
#include "esp_log.h"
#include "test.h"

void app_main(void)
{
    ESP_LOGI("main", "Pixel Soul Manga start");

#if TEST_SENSOR_SERVICE_SMOKE_ENABLED
    test_run_sensor_service_smoke();
    return;
#endif

#if TEST_TIME_SERVICE_SMOKE_ENABLED
    test_run_time_service_smoke();
    return;
#endif

#if TEST_AUDIO_SERVICE_SMOKE_ENABLED
    test_run_audio_service_smoke();
    return;
#endif

#if TEST_AUDIO_RECORD_SMOKE_ENABLED
    test_run_audio_record_smoke();
    return;
#endif

#if TEST_AUDIO_AEC_TDM_SMOKE_ENABLED
    test_run_audio_aec_tdm_smoke();
    return;
#endif

#if TEST_BUTTON_SERVICE_SMOKE_ENABLED
    test_run_button_service_smoke();
    return;
#endif

#if TEST_NETWORK_SERVICE_SMOKE_ENABLED
    test_run_network_service_smoke();
    return;
#endif

#if TEST_CLOUD_PROTOCOL_ENABLED
    test_run_cloud_protocol();
    return;
#endif

#if TEST_WS_CLIENT_SMOKE_ENABLED
    test_run_ws_client_smoke();
    return;
#endif

#if TEST_WS_CLIENT_CONTRACT_ENABLED
    test_run_ws_client_contract();
    return;
#endif

#if TEST_AI_SERVICE_SMOKE_ENABLED
    test_run_ai_service_smoke();
    return;
#endif

#if TEST_AI_SERVICE_PROTOCOL_ENABLED
    test_run_ai_service_protocol();
    return;
#endif

#if TEST_SR_SERVICE_SMOKE_ENABLED
    test_run_sr_service_smoke();
    return;
#endif

    ESP_ERROR_CHECK(bsp_board_init(NULL));

#if TEST_AUDIO_DAY8_ENABLED
    test_run_audio_day8();
#endif

    ESP_ERROR_CHECK(app_application_start());
}
