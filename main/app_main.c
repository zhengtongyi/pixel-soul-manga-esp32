#include "app_application.h"
#include "bsp_board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "test.h"

#define TEST_PROTOCOL_GATES_ENABLED \
    (TEST_CLOUD_PROTOCOL_ENABLED || TEST_WS_CLIENT_CONTRACT_ENABLED || TEST_AI_SERVICE_PROTOCOL_ENABLED)

#if TEST_PROTOCOL_GATES_ENABLED
static void run_protocol_gate_tests(void *arg)
{
    (void)arg;

    /* 协议门禁允许一次固件串行跑完，避免只执行第一个启用项。 */
#if TEST_CLOUD_PROTOCOL_ENABLED
    test_run_cloud_protocol();
#endif

#if TEST_WS_CLIENT_CONTRACT_ENABLED
    test_run_ws_client_contract();
#endif

#if TEST_AI_SERVICE_PROTOCOL_ENABLED
    test_run_ai_service_protocol();
#endif

    ESP_LOGW("main", "TEST_PROTOCOL_GATES: DONE");
    vTaskDelete(NULL);
}
#endif

void app_main(void)
{
    ESP_LOGI("main", "Pixel Soul Manga start");

#if TEST_PROTOCOL_GATES_ENABLED
    /* 协议测试栈上对象较多，单独给测试任务分配栈，避免 main task 溢出。 */
    if (xTaskCreate(run_protocol_gate_tests,
                    "protocol_gates",
                    8192,
                    NULL,
                    tskIDLE_PRIORITY + 1,
                    NULL) != pdPASS) {
        ESP_LOGE("main", "TEST_PROTOCOL_GATES: FAIL create_task");
    }
    return;
#endif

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

#if TEST_WS_CLIENT_SMOKE_ENABLED
    test_run_ws_client_smoke();
    return;
#endif

#if TEST_AI_SERVICE_SMOKE_ENABLED
    test_run_ai_service_smoke();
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
