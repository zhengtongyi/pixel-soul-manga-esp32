#include "app_application.h"
#include "bsp_board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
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

#if TEST_WEBSOCKET_TASK_T01_ENABLED
    test_run_websocket_task_t01();
    return;
#endif

#if TEST_WEBSOCKET_TASK_T02_ENABLED
    test_run_websocket_task_t02();
    return;
#endif

#if TEST_WEBSOCKET_TASK_T03_ENABLED
    test_run_websocket_task_t03();
    return;
#endif

#if TEST_WEBSOCKET_TASK_T04_ENABLED
    test_run_websocket_task_t04();
    return;
#endif

#if TEST_WEBSOCKET_TASK_T05_ENABLED
    test_run_websocket_task_t05();
    return;
#endif

#if TEST_WEBSOCKET_TASK_T06_ENABLED
    test_run_websocket_task_t06();
    return;
#endif

#if TEST_WEBSOCKET_TASK_T07_ENABLED
    test_run_websocket_task_t07();
    return;
#endif

#if TEST_WEBSOCKET_TASK_T08_ENABLED
    test_run_websocket_task_t08();
    return;
#endif

#if TEST_TTS_PLAYER_T01_ENABLED
    test_run_tts_player_t01();
    return;
#endif

#if TEST_TTS_PLAYER_T02_ENABLED
    test_run_tts_player_t02();
    return;
#endif

#if TEST_PROTOCOL_ENABLED
    test_run_protocol();
    return;
#endif

#if TEST_SR_SERVICE_SMOKE_ENABLED
    test_run_sr_service_smoke();
    return;
#endif

#if TEST_SR_WAKE_RINGBUF_ENABLED
    test_run_sr_wake_ringbuf();
    return;
#endif

#if TEST_SR_TTS_ECHO_UPLOAD_ENABLED
    test_run_sr_tts_echo_upload();
    return;
#endif

#if TEST_SR_AEC_QUALITY_SMOKE_ENABLED
    test_run_sr_aec_quality_smoke();
    return;
#endif

#if TEST_SR_WAKE_SMOKE_ENABLED
    test_run_sr_wake_smoke();
    return;
#endif

#if TEST_SESSION_SMOKE_ENABLED
    test_run_session_smoke();
    return;
#endif

#if TEST_SESSION_SCENARIO_ENABLED
    test_run_session_scenario();
    return;
#endif

#if TEST_SESSION_CLOUD_SMOKE_ENABLED
    test_run_session_cloud_smoke();
    return;
#endif

#if TEST_WS1_SMOKE_ENABLED
    test_run_ws1_smoke();
    return;
#endif

    ESP_ERROR_CHECK(bsp_board_init(NULL));

#if TEST_AUDIO_DAY8_ENABLED
    test_run_audio_day8();
#endif

    ESP_ERROR_CHECK(app_application_start());
}
