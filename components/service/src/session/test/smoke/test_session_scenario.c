#include "test.h"

#if TEST_SESSION_SCENARIO_ENABLED

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ringbuf.h"
#include "session.h"
#include "test_service_common.h"

#ifndef TEST_SESSION_SCENARIO_URI
#define TEST_SESSION_SCENARIO_URI "ws://192.168.1.6:8781"
#endif

#define TEST_SESSION_SCENARIO_NETWORK_TIMEOUT_MS 20000U
#define TEST_SESSION_SCENARIO_READY_TIMEOUT_MS   5000U
#define TEST_SESSION_SCENARIO_TURN_TIMEOUT_MS    5000U
#define TEST_SESSION_SCENARIO_CLOSE_TIMEOUT_MS   6000U
#define TEST_SESSION_SCENARIO_POLL_MS            100U
#define TEST_SESSION_SCENARIO_RINGBUF_BLOCK_SIZE 1024
#define TEST_SESSION_SCENARIO_RINGBUF_BLOCKS     16
#define TEST_SESSION_SCENARIO_JSON_QUEUE_LEN     8U
#define TEST_SESSION_SCENARIO_SERVER_TIMEOUT_MS  2500U
#define TEST_SESSION_SCENARIO_PCM_BYTES          1024U
#define TEST_SESSION_SCENARIO_TASK_STACK_BYTES   8192U

static const char *TAG = "session_scenario";

typedef struct {
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
} session_scenario_env_t;

typedef struct {
    bool check_state;
    session_state_t state;
    bool check_active;
    bool active;
    bool check_wake;
    bool wake;
    bool check_streaming;
    bool streaming;
    bool check_output_context;
    bool output_context;
    const char *turn_id;
    bool require_session_id;
} session_scenario_expect_t;

static void test_run_session_scenario_body(void);
static void test_session_scenario_task(void *arg);
static bool run_scenario_01(void);
static bool run_scenario_02(void);
static bool run_scenario_03(void);
static bool run_scenario_04(void);
static bool run_scenario_05(void);
static bool run_scenario_06(void);
static bool run_scenario_07(void);
static bool run_scenario_08(void);

static const char *session_state_name(session_state_t state)
{
    switch (state) {
    case SESSION_STATE_IDLE:
        return "IDLE";
    case SESSION_STATE_LISTENING:
        return "LISTENING";
    case SESSION_STATE_THINKING:
        return "THINKING";
    case SESSION_STATE_SPEAKING:
        return "SPEAKING";
    case SESSION_STATE_ERROR:
        return "ERROR";
    default:
        return "UNKNOWN";
    }
}

static bool session_expect_matches(const session_snapshot_t *snap, const session_scenario_expect_t *expect)
{
    if (expect->check_state && snap->state != expect->state) {
        return false;
    }
    if (expect->check_active && snap->session_active != expect->active) {
        return false;
    }
    if (expect->check_wake && snap->wake_sent != expect->wake) {
        return false;
    }
    if (expect->check_streaming && snap->streaming_enabled != expect->streaming) {
        return false;
    }
    if (expect->check_output_context && snap->output_context_active != expect->output_context) {
        return false;
    }
    if (expect->turn_id != NULL && strcmp(snap->active_turn_id, expect->turn_id) != 0) {
        return false;
    }
    if (expect->require_session_id && snap->session_id[0] == '\0') {
        return false;
    }
    return snap->last_error == ESP_OK;
}

static bool wait_for_snapshot(const char *scenario_id, const session_scenario_expect_t *expect, uint32_t timeout_ms)
{
    const uint32_t loops = timeout_ms / TEST_SESSION_SCENARIO_POLL_MS;
    for (uint32_t i = 0; i < loops; ++i) {
        session_snapshot_t snap = session_get_snapshot();
        if (session_expect_matches(&snap, expect)) {
            ESP_LOGI(TAG,
                     "SESSION_SCENARIO %s SNAP state=%s active=%d wake=%d streaming=%d output=%d session=%s turn=%s",
                     scenario_id,
                     session_state_name(snap.state),
                     snap.session_active ? 1 : 0,
                     snap.wake_sent ? 1 : 0,
                     snap.streaming_enabled ? 1 : 0,
                     snap.output_context_active ? 1 : 0,
                     snap.session_id,
                     snap.active_turn_id);
            return true;
        }
        if ((i % 10U) == 0U) {
            ESP_LOGI(TAG,
                     "SESSION_SCENARIO %s WAIT state=%s active=%d wake=%d streaming=%d output=%d err=%s session=%s turn=%s",
                     scenario_id,
                     session_state_name(snap.state),
                     snap.session_active ? 1 : 0,
                     snap.wake_sent ? 1 : 0,
                     snap.streaming_enabled ? 1 : 0,
                     snap.output_context_active ? 1 : 0,
                     esp_err_to_name(snap.last_error),
                     snap.session_id,
                     snap.active_turn_id);
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_SCENARIO_POLL_MS));
    }
    return false;
}

static bool wait_ready(const char *scenario_id)
{
    const session_scenario_expect_t expect = {
        .check_state = true,
        .state = SESSION_STATE_LISTENING,
        .check_active = true,
        .active = true,
        .check_wake = true,
        .wake = true,
        .check_streaming = true,
        .streaming = true,
        .require_session_id = true,
    };
    return wait_for_snapshot(scenario_id, &expect, TEST_SESSION_SCENARIO_READY_TIMEOUT_MS);
}

static bool wait_turn_done(const char *scenario_id, const char *turn_id)
{
    const session_scenario_expect_t expect = {
        .check_state = true,
        .state = SESSION_STATE_LISTENING,
        .check_active = true,
        .active = true,
        .check_wake = true,
        .wake = true,
        .check_streaming = true,
        .streaming = true,
        .check_output_context = true,
        .output_context = false,
        .turn_id = turn_id,
        .require_session_id = true,
    };
    return wait_for_snapshot(scenario_id, &expect, TEST_SESSION_SCENARIO_TURN_TIMEOUT_MS);
}

static bool wait_idle(const char *scenario_id, uint32_t timeout_ms)
{
    const session_scenario_expect_t expect = {
        .check_state = true,
        .state = SESSION_STATE_IDLE,
        .check_active = true,
        .active = false,
        .check_wake = true,
        .wake = false,
        .check_streaming = true,
        .streaming = false,
    };
    return wait_for_snapshot(scenario_id, &expect, timeout_ms);
}

static void scenario_env_destroy(session_scenario_env_t *env)
{
    (void)session_stop();
    vTaskDelay(pdMS_TO_TICKS(200));
    if (env->audio_tx_ringbuf != NULL) {
        (void)rb_destroy(env->audio_tx_ringbuf);
        env->audio_tx_ringbuf = NULL;
    }
    if (env->audio_rx_ringbuf != NULL) {
        (void)rb_destroy(env->audio_rx_ringbuf);
        env->audio_rx_ringbuf = NULL;
    }
}

static esp_err_t scenario_env_start(session_scenario_env_t *env, const char *scenario_id)
{
    memset(env, 0, sizeof(*env));
    env->audio_tx_ringbuf = rb_create(TEST_SESSION_SCENARIO_RINGBUF_BLOCK_SIZE,
                                      TEST_SESSION_SCENARIO_RINGBUF_BLOCKS);
    env->audio_rx_ringbuf = rb_create(TEST_SESSION_SCENARIO_RINGBUF_BLOCK_SIZE,
                                      TEST_SESSION_SCENARIO_RINGBUF_BLOCKS);
    if (env->audio_tx_ringbuf == NULL || env->audio_rx_ringbuf == NULL) {
        scenario_env_destroy(env);
        return ESP_ERR_NO_MEM;
    }

    session_config_t config = {
        .client_id = scenario_id,
        .websocket_uri = TEST_SESSION_SCENARIO_URI,
        .audio_tx_ringbuf = env->audio_tx_ringbuf,
        .audio_rx_ringbuf = env->audio_rx_ringbuf,
        .server_message_timeout_ms = TEST_SESSION_SCENARIO_SERVER_TIMEOUT_MS,
        .json_queue_len = TEST_SESSION_SCENARIO_JSON_QUEUE_LEN,
    };
    return session_start(&config);
}

static bool write_fake_pcm(session_scenario_env_t *env, const char *scenario_id)
{
    static uint8_t pcm[TEST_SESSION_SCENARIO_PCM_BYTES];
    for (size_t i = 0; i < sizeof(pcm); ++i) {
        pcm[i] = (uint8_t)(i & 0xffU);
    }

    int written = rb_write(env->audio_tx_ringbuf, (char *)pcm, sizeof(pcm), pdMS_TO_TICKS(100));
    if (written != (int)sizeof(pcm)) {
        ESP_LOGE(TAG, "SESSION_SCENARIO %s FAIL reason=fake_pcm_write written=%d", scenario_id, written);
        return false;
    }
    ESP_LOGI(TAG, "SESSION_SCENARIO %s PCM_WRITTEN bytes=%u", scenario_id, (unsigned)sizeof(pcm));
    return true;
}

static bool start_case(session_scenario_env_t *env, const char *scenario_id)
{
    ESP_LOGW(TAG, "SESSION_SCENARIO %s START", scenario_id);
    esp_err_t ret = scenario_env_start(env, scenario_id);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SESSION_SCENARIO %s FAIL reason=session_start err=%s", scenario_id, esp_err_to_name(ret));
        scenario_env_destroy(env);
        return false;
    }
    return true;
}

static bool finish_case(const char *scenario_id, bool ok, session_scenario_env_t *env)
{
    if (ok) {
        ESP_LOGW(TAG, "SESSION_SCENARIO %s PASS", scenario_id);
    } else {
        session_snapshot_t snap = session_get_snapshot();
        ESP_LOGE(TAG,
                 "SESSION_SCENARIO %s FAIL reason=unexpected_snapshot state=%s active=%d wake=%d streaming=%d output=%d err=%s session=%s turn=%s",
                 scenario_id,
                 session_state_name(snap.state),
                 snap.session_active ? 1 : 0,
                 snap.wake_sent ? 1 : 0,
                 snap.streaming_enabled ? 1 : 0,
                 snap.output_context_active ? 1 : 0,
                 esp_err_to_name(snap.last_error),
                 snap.session_id,
                 snap.active_turn_id);
    }
    scenario_env_destroy(env);
    return ok;
}

static bool run_scenario_01(void)
{
    const char *id = "session_01_handshake_wake_gate";
    session_scenario_env_t env;
    if (!start_case(&env, id)) {
        return false;
    }
    bool ok = wait_ready(id) && write_fake_pcm(&env, id);
    if (ok) {
        const session_scenario_expect_t expect = {
            .check_state = true,
            .state = SESSION_STATE_THINKING,
            .check_active = true,
            .active = true,
            .check_wake = true,
            .wake = true,
            .check_streaming = true,
            .streaming = true,
            .check_output_context = true,
            .output_context = true,
            .turn_id = "turn_gate",
        };
        ok = wait_for_snapshot(id, &expect, TEST_SESSION_SCENARIO_TURN_TIMEOUT_MS);
    }
    return finish_case(id, ok, &env);
}

static bool run_scenario_02(void)
{
    const char *id = "session_02_single_turn";
    session_scenario_env_t env;
    if (!start_case(&env, id)) {
        return false;
    }
    bool ok = wait_ready(id) && wait_turn_done(id, "turn_001");
    return finish_case(id, ok, &env);
}

static bool run_scenario_03(void)
{
    const char *id = "session_03_multi_turn_same_session";
    session_scenario_env_t env;
    if (!start_case(&env, id)) {
        return false;
    }
    bool ok = wait_ready(id) && wait_turn_done(id, "turn_002");
    return finish_case(id, ok, &env);
}

static bool run_scenario_04(void)
{
    const char *id = "session_04_turn_replacement";
    session_scenario_env_t env;
    if (!start_case(&env, id)) {
        return false;
    }
    bool ok = wait_ready(id) && wait_turn_done(id, "turn_002");
    return finish_case(id, ok, &env);
}

static bool run_scenario_05(void)
{
    const char *id = "session_05_server_busy_keep_active";
    session_scenario_env_t env;
    if (!start_case(&env, id)) {
        return false;
    }
    bool ok = wait_ready(id) && wait_turn_done(id, "turn_001");
    return finish_case(id, ok, &env);
}

static bool run_scenario_06(void)
{
    const char *id = "session_06_server_idle_close";
    session_scenario_env_t env;
    if (!start_case(&env, id)) {
        return false;
    }
    bool ok = wait_ready(id) && wait_idle(id, TEST_SESSION_SCENARIO_CLOSE_TIMEOUT_MS);
    return finish_case(id, ok, &env);
}

static bool run_scenario_07(void)
{
    const char *id = "session_07_client_server_message_timeout";
    session_scenario_env_t env;
    if (!start_case(&env, id)) {
        return false;
    }
    bool ok = wait_ready(id) && wait_idle(id, TEST_SESSION_SCENARIO_CLOSE_TIMEOUT_MS);
    return finish_case(id, ok, &env);
}

static bool run_scenario_08(void)
{
    const char *id = "session_08_client_stop";
    session_scenario_env_t env;
    if (!start_case(&env, id)) {
        return false;
    }
    bool ok = wait_ready(id);
    if (ok) {
        esp_err_t ret = session_stop();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "SESSION_SCENARIO %s FAIL reason=session_stop err=%s", id, esp_err_to_name(ret));
            ok = false;
        } else {
            ok = wait_idle(id, TEST_SESSION_SCENARIO_CLOSE_TIMEOUT_MS);
        }
    }
    return finish_case(id, ok, &env);
}

static void test_session_scenario_task(void *arg)
{
    TaskHandle_t caller = (TaskHandle_t)arg;

    test_run_session_scenario_body();
    if (caller != NULL) {
        xTaskNotifyGive(caller);
    }
    vTaskDelete(NULL);
}

void test_run_session_scenario(void)
{
    TaskHandle_t caller = xTaskGetCurrentTaskHandle();
    BaseType_t ok = xTaskCreate(test_session_scenario_task,
                                "session_scenario",
                                TEST_SESSION_SCENARIO_TASK_STACK_BYTES,
                                caller,
                                5,
                                NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "TEST_SESSION_SCENARIO_TASK: FAIL");
        ESP_LOGE(TAG, "TEST_SESSION_SCENARIO: FAIL total=0 failed=1");
        return;
    }
    (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
}

static void test_run_session_scenario_body(void)
{
    ESP_LOGW(TAG, "TEST_SESSION_SCENARIO: START uri=%s", TEST_SESSION_SCENARIO_URI);

    esp_err_t ret = test_network_start_and_wait_connected(TAG,
                                                          "TEST_SESSION_SCENARIO_NETWORK",
                                                          TEST_SESSION_SCENARIO_NETWORK_TIMEOUT_MS);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SESSION_SCENARIO_NETWORK: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SESSION_SCENARIO: FAIL total=8 failed=8");
        return;
    }

    uint32_t total = 0;
    uint32_t failed = 0;

    bool (*cases[])(void) = {
        run_scenario_01,
        run_scenario_02,
        run_scenario_03,
        run_scenario_04,
        run_scenario_05,
        run_scenario_06,
        run_scenario_07,
        run_scenario_08,
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        ++total;
        if (!cases[i]()) {
            ++failed;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    if (failed == 0) {
        ESP_LOGW(TAG, "TEST_SESSION_SCENARIO: PASS total=%u failed=0", (unsigned)total);
    } else {
        ESP_LOGE(TAG, "TEST_SESSION_SCENARIO: FAIL total=%u failed=%u", (unsigned)total, (unsigned)failed);
    }
}

#endif
