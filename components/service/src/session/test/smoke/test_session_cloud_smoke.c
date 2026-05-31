#include "test.h"

#if TEST_SESSION_CLOUD_SMOKE_ENABLED

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ringbuf.h"
#include "session.h"
#include "test_service_common.h"

#ifndef TEST_SESSION_CLOUD_SMOKE_URI
#define TEST_SESSION_CLOUD_SMOKE_URI "ws://192.168.1.6:8769"
#endif

#ifndef TEST_SESSION_CLOUD_SMOKE_SCENARIO
#define TEST_SESSION_CLOUD_SMOKE_SCENARIO 2
#endif

#define TEST_SESSION_CLOUD_SMOKE_NETWORK_TIMEOUT_MS 20000U
#define TEST_SESSION_CLOUD_SMOKE_READY_TIMEOUT_MS   15000U
#define TEST_SESSION_CLOUD_SMOKE_WAKE_GUARD_MS      3500U
#define TEST_SESSION_CLOUD_SMOKE_WAKE_GUARD_TIMEOUT_MS 70000U
#define TEST_SESSION_CLOUD_SMOKE_TURN_NEW_TIMEOUT_MS 60000U
#define TEST_SESSION_CLOUD_SMOKE_SPEAKING_MS        45000U
#define TEST_SESSION_CLOUD_SMOKE_DONE_MS            90000U
#define TEST_SESSION_CLOUD_SMOKE_CLOSE_MS           10000U
#define TEST_SESSION_CLOUD_SMOKE_POLL_MS            100U
#define TEST_SESSION_CLOUD_SMOKE_SERVER_TIMEOUT_MS  60000U
#define TEST_SESSION_CLOUD_SMOKE_JSON_QUEUE_LEN     8U
#define TEST_SESSION_CLOUD_SMOKE_RINGBUF_BLOCK_SIZE 1024
#define TEST_SESSION_CLOUD_SMOKE_TX_BLOCKS          32
#define TEST_SESSION_CLOUD_SMOKE_RX_BLOCKS          32
#define TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_BYTES    640U
#define TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS       20U
#define TEST_SESSION_CLOUD_SMOKE_QUIET_TAIL_CHUNKS  100U
#define TEST_SESSION_CLOUD_SMOKE_QUIET_TAIL_RMS_MAX 15U
#define TEST_SESSION_CLOUD_SMOKE_NOISE_LOG_CHUNKS   25U
#define TEST_SESSION_CLOUD_SMOKE_AWAIT_NOISE_INTERVAL_MS 200U
#define TEST_SESSION_CLOUD_SMOKE_NOISE_SKIP_LOG_CHUNKS 10U
#define TEST_SESSION_CLOUD_SMOKE_TASK_STACK_BYTES   8192U

#include "session_cloud_noise_16k.raw.inc"
#include "session_cloud_weather1_16k.raw.inc"
#include "session_cloud_weather2_16k.raw.inc"
#include "session_cloud_long_story_16k.raw.inc"
#include "session_cloud_interrupt_16k.raw.inc"
#include "session_cloud_stop_16k.raw.inc"

static const char *TAG = "session_cloud";

typedef struct {
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
    TaskHandle_t drain_task;
    volatile bool drain_running;
    volatile uint32_t rx_binary_bytes;
    size_t noise_offset;
    uint32_t noise_chunks;
    uint32_t noise_bytes;
    uint32_t noise_skips;
    uint32_t quiet_seed;
    uint32_t quiet_bytes;
} session_cloud_env_t;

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
    bool require_session_id;
    bool require_turn_id;
    const char *turn_id;
    const char *not_turn_id;
} session_cloud_expect_t;

static void test_run_session_cloud_smoke_body(void);
static void test_session_cloud_smoke_task(void *arg);
static bool run_cloud_02_weather_multi_turn(void);
static bool run_cloud_03_output_replacement(void);
static bool run_cloud_04_stop_exact_projection(void);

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

static bool session_expect_matches(const session_snapshot_t *snap, const session_cloud_expect_t *expect)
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
    if (expect->require_session_id && snap->session_id[0] == '\0') {
        return false;
    }
    if (expect->require_turn_id && snap->active_turn_id[0] == '\0') {
        return false;
    }
    if (expect->turn_id != NULL && strcmp(snap->active_turn_id, expect->turn_id) != 0) {
        return false;
    }
    if (expect->not_turn_id != NULL && snap->active_turn_id[0] != '\0' && strcmp(snap->active_turn_id, expect->not_turn_id) == 0) {
        return false;
    }
    return snap->last_error == ESP_OK;
}

static bool wait_for_snapshot(const char *case_id,
                              const session_cloud_expect_t *expect,
                              uint32_t timeout_ms,
                              session_snapshot_t *out)
{
    const uint32_t loops = timeout_ms / TEST_SESSION_CLOUD_SMOKE_POLL_MS;
    for (uint32_t i = 0; i < loops; ++i) {
        session_snapshot_t snap = session_get_snapshot();
        if (session_expect_matches(&snap, expect)) {
            ESP_LOGI(TAG,
                     "SESSION_CLOUD_SMOKE %s SNAP state=%s active=%d wake=%d streaming=%d output=%d session=%s turn=%s",
                     case_id,
                     session_state_name(snap.state),
                     snap.session_active ? 1 : 0,
                     snap.wake_sent ? 1 : 0,
                     snap.streaming_enabled ? 1 : 0,
                     snap.output_context_active ? 1 : 0,
                     snap.session_id,
                     snap.active_turn_id);
            if (out != NULL) {
                *out = snap;
            }
            return true;
        }
        if ((i % 10U) == 0U) {
            ESP_LOGI(TAG,
                     "SESSION_CLOUD_SMOKE %s WAIT state=%s active=%d wake=%d streaming=%d output=%d err=%s session=%s turn=%s",
                     case_id,
                     session_state_name(snap.state),
                     snap.session_active ? 1 : 0,
                     snap.wake_sent ? 1 : 0,
                     snap.streaming_enabled ? 1 : 0,
                     snap.output_context_active ? 1 : 0,
                     esp_err_to_name(snap.last_error),
                     snap.session_id,
                     snap.active_turn_id);
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_POLL_MS));
    }
    return false;
}

static bool wait_idle(const char *case_id)
{
    const session_cloud_expect_t expect = {
        .check_state = true,
        .state = SESSION_STATE_IDLE,
        .check_active = true,
        .active = false,
        .check_wake = true,
        .wake = false,
        .check_streaming = true,
        .streaming = false,
    };
    return wait_for_snapshot(case_id, &expect, TEST_SESSION_CLOUD_SMOKE_CLOSE_MS, NULL);
}

static bool wake_guard_ready(const session_snapshot_t *snap)
{
    return snap->last_error == ESP_OK &&
           snap->state == SESSION_STATE_LISTENING &&
           snap->session_active &&
           snap->wake_sent &&
           snap->streaming_enabled &&
           !snap->output_context_active &&
           snap->session_id[0] != '\0';
}

static bool write_noise_chunk(session_cloud_env_t *env, const char *case_id, const char *phase);
static void copy_noise_pcm(session_cloud_env_t *env, uint8_t *buf, size_t len);

static bool wait_wake_guard(session_cloud_env_t *env, const char *case_id, session_snapshot_t *out)
{
    bool output_seen = false;
    uint32_t output_start_ms = 0;
    const uint32_t loops = TEST_SESSION_CLOUD_SMOKE_WAKE_GUARD_TIMEOUT_MS / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS;

    for (uint32_t i = 0; i < loops; ++i) {
        session_snapshot_t snap = session_get_snapshot();
        uint32_t elapsed_ms = i * TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS;
        if (!output_seen && snap.state == SESSION_STATE_SPEAKING && snap.output_context_active) {
            output_seen = true;
            output_start_ms = elapsed_ms;
            ESP_LOGW(TAG,
                     "SESSION_CLOUD_SMOKE %s WAKE_OUTPUT_SEEN elapsed_ms=%u session=%s turn=%s",
                     case_id,
                     (unsigned)elapsed_ms,
                     snap.session_id,
                     snap.active_turn_id);
        }

        if (output_seen && snap.last_error != ESP_OK) {
            ESP_LOGE(TAG,
                     "SESSION_CLOUD_SMOKE %s FAIL reason=wake_guard_error err=%s session=%s turn=%s",
                     case_id,
                     esp_err_to_name(snap.last_error),
                     snap.session_id,
                     snap.active_turn_id);
            return false;
        }

        if (output_seen && wake_guard_ready(&snap)) {
            uint32_t since_output_ms = elapsed_ms - output_start_ms;
            if (since_output_ms >= TEST_SESSION_CLOUD_SMOKE_WAKE_GUARD_MS) {
                ESP_LOGW(TAG,
                         "SESSION_CLOUD_SMOKE %s WAKE_GUARD_READY since_output_ms=%u session=%s baseline_turn=%s",
                         case_id,
                         (unsigned)since_output_ms,
                         snap.session_id,
                         snap.active_turn_id);
                if (out != NULL) {
                    *out = snap;
                }
                return true;
            }
        }

        if (output_seen &&
            snap.session_active && snap.wake_sent && snap.streaming_enabled &&
            !write_noise_chunk(env, case_id, "wake_guard")) {
            return false;
        }

        if ((i % (500U / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS)) == 0U) {
            ESP_LOGI(TAG,
                     "SESSION_CLOUD_SMOKE %s WAKE_GUARD_WAIT state=%s active=%d wake=%d streaming=%d output=%d output_seen=%d since_output_ms=%u err=%s session=%s turn=%s",
                     case_id,
                     session_state_name(snap.state),
                     snap.session_active ? 1 : 0,
                     snap.wake_sent ? 1 : 0,
                     snap.streaming_enabled ? 1 : 0,
                     snap.output_context_active ? 1 : 0,
                     output_seen ? 1 : 0,
                     output_seen ? (unsigned)(elapsed_ms - output_start_ms) : 0U,
                     esp_err_to_name(snap.last_error),
                     snap.session_id,
                     snap.active_turn_id);
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS));
    }
    return false;
}

static void drain_task(void *arg)
{
    session_cloud_env_t *env = (session_cloud_env_t *)arg;
    uint8_t buf[TEST_SESSION_CLOUD_SMOKE_RINGBUF_BLOCK_SIZE];

    while (env->drain_running) {
        int got = rb_read(env->audio_rx_ringbuf, (char *)buf, sizeof(buf), pdMS_TO_TICKS(100));
        if (got > 0) {
            env->rx_binary_bytes += (uint32_t)got;
        }
    }
    vTaskDelete(NULL);
}

static esp_err_t env_start(session_cloud_env_t *env, const char *client_id)
{
    memset(env, 0, sizeof(*env));
    env->quiet_seed = 0x50534d30U;
    env->audio_tx_ringbuf = rb_create(TEST_SESSION_CLOUD_SMOKE_RINGBUF_BLOCK_SIZE,
                                      TEST_SESSION_CLOUD_SMOKE_TX_BLOCKS);
    env->audio_rx_ringbuf = rb_create(TEST_SESSION_CLOUD_SMOKE_RINGBUF_BLOCK_SIZE,
                                      TEST_SESSION_CLOUD_SMOKE_RX_BLOCKS);
    if (env->audio_tx_ringbuf == NULL || env->audio_rx_ringbuf == NULL) {
        return ESP_ERR_NO_MEM;
    }

    env->drain_running = true;
    BaseType_t task_ret = xTaskCreate(drain_task,
                                      "session_rx_drain",
                                      4096,
                                      env,
                                      4,
                                      &env->drain_task);
    if (task_ret != pdPASS) {
        env->drain_running = false;
        return ESP_ERR_NO_MEM;
    }

    session_config_t config = {
        .client_id = client_id,
        .websocket_uri = TEST_SESSION_CLOUD_SMOKE_URI,
        .audio_tx_ringbuf = env->audio_tx_ringbuf,
        .audio_rx_ringbuf = env->audio_rx_ringbuf,
        .server_message_timeout_ms = TEST_SESSION_CLOUD_SMOKE_SERVER_TIMEOUT_MS,
        .json_queue_len = TEST_SESSION_CLOUD_SMOKE_JSON_QUEUE_LEN,
    };
    return session_start(&config);
}

static void env_destroy(session_cloud_env_t *env)
{
    (void)session_stop();
    vTaskDelay(pdMS_TO_TICKS(200));

    env->drain_running = false;
    if (env->audio_rx_ringbuf != NULL) {
        (void)rb_unblock_reader(env->audio_rx_ringbuf);
    }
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

static bool write_chunk(ringbuf_handle_t rb, const uint8_t *data, size_t len)
{
    int written = rb_write(rb, (char *)data, (int)len, pdMS_TO_TICKS(1000));
    return written == (int)len;
}

static void copy_noise_pcm(session_cloud_env_t *env, uint8_t *buf, size_t len)
{
    size_t copied = 0;
    while (copied < len) {
        size_t available = session_cloud_noise_16k_pcm_len - env->noise_offset;
        size_t chunk = len - copied;
        if (chunk > available) {
            chunk = available;
        }
        memcpy(&buf[copied], &session_cloud_noise_16k_pcm[env->noise_offset], chunk);
        copied += chunk;
        env->noise_offset += chunk;
        if (env->noise_offset >= session_cloud_noise_16k_pcm_len) {
            env->noise_offset = 0;
        }
    }
}

static void fill_quiet_pcm(session_cloud_env_t *env, uint8_t *buf, size_t len)
{
    for (size_t i = 0; i + 1U < len; i += 2U) {
        env->quiet_seed = env->quiet_seed * 1664525U + 1013904223U;
        int16_t sample = (int16_t)((int32_t)(env->quiet_seed % 41U) - 20);
        buf[i] = (uint8_t)(sample & 0xff);
        buf[i + 1U] = (uint8_t)(((uint16_t)sample >> 8) & 0xff);
    }
}

static bool write_noise_chunk(session_cloud_env_t *env, const char *case_id, const char *phase)
{
    uint8_t noise[TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_BYTES];
    copy_noise_pcm(env, noise, sizeof(noise));
    if (!write_chunk(env->audio_tx_ringbuf, noise, sizeof(noise))) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=noise_write phase=%s", case_id, phase);
        return false;
    }

    env->noise_chunks++;
    env->noise_bytes += sizeof(noise);
    if ((env->noise_chunks % TEST_SESSION_CLOUD_SMOKE_NOISE_LOG_CHUNKS) == 0U) {
        ESP_LOGI(TAG,
                 "SESSION_CLOUD_SMOKE %s NOISE_TX phase=%s bytes=%u chunks=%u",
                 case_id,
                 phase,
                 (unsigned)env->noise_bytes,
                 (unsigned)env->noise_chunks);
    }
    return true;
}

static bool write_noise_chunk_best_effort(session_cloud_env_t *env, const char *case_id, const char *phase)
{
    uint8_t noise[TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_BYTES];
    copy_noise_pcm(env, noise, sizeof(noise));

    int written = rb_write(env->audio_tx_ringbuf,
                           (char *)noise,
                           sizeof(noise),
                           pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS));
    if (written <= 0) {
        env->noise_skips++;
        if ((env->noise_skips % TEST_SESSION_CLOUD_SMOKE_NOISE_SKIP_LOG_CHUNKS) == 1U) {
            ESP_LOGW(TAG,
                     "SESSION_CLOUD_SMOKE %s NOISE_TX_SKIP phase=%s skips=%u bytes=%u",
                     case_id,
                     phase,
                     (unsigned)env->noise_skips,
                     (unsigned)env->noise_bytes);
        }
        return true;
    }

    env->noise_chunks++;
    env->noise_bytes += (uint32_t)written;
    if (written != (int)sizeof(noise)) {
        env->noise_skips++;
        ESP_LOGW(TAG,
                 "SESSION_CLOUD_SMOKE %s NOISE_TX_SKIP phase=%s partial=%d skips=%u bytes=%u",
                 case_id,
                 phase,
                 written,
                 (unsigned)env->noise_skips,
                 (unsigned)env->noise_bytes);
    } else if ((env->noise_chunks % TEST_SESSION_CLOUD_SMOKE_NOISE_LOG_CHUNKS) == 0U) {
        ESP_LOGI(TAG,
                 "SESSION_CLOUD_SMOKE %s NOISE_TX phase=%s bytes=%u chunks=%u",
                 case_id,
                 phase,
                 (unsigned)env->noise_bytes,
                 (unsigned)env->noise_chunks);
    }
    return true;
}

static bool write_noise_for_ms(session_cloud_env_t *env, const char *case_id, const char *phase, uint32_t duration_ms)
{
    const uint32_t chunks = duration_ms / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS;
    for (uint32_t i = 0; i < chunks; ++i) {
        if (!write_noise_chunk(env, case_id, phase)) {
            ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=noise_guard_write phase=%s chunk=%u",
                     case_id,
                     phase,
                     (unsigned)i);
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS));
    }
    return true;
}

static bool write_audio_sample(session_cloud_env_t *env,
                               const char *case_id,
                               const char *label,
                               const uint8_t *pcm,
                               size_t pcm_len)
{
    size_t sent = 0;
    while (sent < pcm_len) {
        size_t chunk = pcm_len - sent;
        if (chunk > TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_BYTES) {
            chunk = TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_BYTES;
        }
        if (!write_chunk(env->audio_tx_ringbuf, &pcm[sent], chunk)) {
            ESP_LOGE(TAG,
                     "SESSION_CLOUD_SMOKE %s FAIL reason=pcm_write label=%s offset=%u",
                     case_id,
                     label,
                     (unsigned)sent);
            return false;
        }
        sent += chunk;
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS));
    }

    uint8_t quiet[TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_BYTES];
    for (uint32_t i = 0; i < TEST_SESSION_CLOUD_SMOKE_QUIET_TAIL_CHUNKS; ++i) {
        fill_quiet_pcm(env, quiet, sizeof(quiet));
        if (!write_chunk(env->audio_tx_ringbuf, quiet, sizeof(quiet))) {
            ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=quiet_tail_write chunk=%u", case_id, (unsigned)i);
            return false;
        }
        env->quiet_bytes += sizeof(quiet);
        if (((i + 1U) % TEST_SESSION_CLOUD_SMOKE_NOISE_LOG_CHUNKS) == 0U) {
            ESP_LOGI(TAG,
                     "SESSION_CLOUD_SMOKE %s QUIET_TAIL bytes=%u chunks=%u rms_max=%u",
                     case_id,
                     (unsigned)env->quiet_bytes,
                     (unsigned)(i + 1U),
                     (unsigned)TEST_SESSION_CLOUD_SMOKE_QUIET_TAIL_RMS_MAX);
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS));
    }

    ESP_LOGW(TAG,
             "SESSION_CLOUD_SMOKE %s AUDIO_SENT label=%s pcm_bytes=%u noise_bytes=%u quiet_bytes=%u quiet_rms_max=%u",
             case_id,
             label,
             (unsigned)pcm_len,
             (unsigned)env->noise_bytes,
             (unsigned)env->quiet_bytes,
             (unsigned)TEST_SESSION_CLOUD_SMOKE_QUIET_TAIL_RMS_MAX);
    return true;
}

static bool snapshot_session_matches(const session_snapshot_t *snap,
                                     const char *expected_session_id,
                                     const char *case_id,
                                     const char *phase)
{
    if (expected_session_id == NULL || expected_session_id[0] == '\0') {
        return true;
    }
    if (strcmp(snap->session_id, expected_session_id) == 0) {
        return true;
    }
    ESP_LOGE(TAG,
             "SESSION_CLOUD_SMOKE %s FAIL reason=session_changed phase=%s expected=%s actual=%s",
             case_id,
             phase,
             expected_session_id,
             snap->session_id);
    return false;
}

static bool wait_turn_new_after_silence(const char *case_id,
                                        const char *label,
                                        const session_cloud_expect_t *expect,
                                        session_snapshot_t *out)
{
    const uint32_t loops = TEST_SESSION_CLOUD_SMOKE_TURN_NEW_TIMEOUT_MS / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS;
    for (uint32_t i = 0; i < loops; ++i) {
        session_snapshot_t snap = session_get_snapshot();
        if (session_expect_matches(&snap, expect)) {
            ESP_LOGI(TAG,
                     "SESSION_CLOUD_SMOKE %s SNAP state=%s active=%d wake=%d streaming=%d output=%d session=%s turn=%s",
                     case_id,
                     session_state_name(snap.state),
                     snap.session_active ? 1 : 0,
                     snap.wake_sent ? 1 : 0,
                     snap.streaming_enabled ? 1 : 0,
                     snap.output_context_active ? 1 : 0,
                     snap.session_id,
                     snap.active_turn_id);
            if (out != NULL) {
                *out = snap;
            }
            return true;
        }

        if ((i % (500U / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS)) == 0U) {
            ESP_LOGI(TAG,
                     "SESSION_CLOUD_SMOKE %s WAIT_TURN_NEW label=%s state=%s active=%d wake=%d streaming=%d output=%d err=%s session=%s turn=%s",
                     case_id,
                     label,
                     session_state_name(snap.state),
                     snap.session_active ? 1 : 0,
                     snap.wake_sent ? 1 : 0,
                     snap.streaming_enabled ? 1 : 0,
                     snap.output_context_active ? 1 : 0,
                     esp_err_to_name(snap.last_error),
                     snap.session_id,
                     snap.active_turn_id);
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS));
    }
    return false;
}

static bool wait_weather_turn(session_cloud_env_t *env,
                              const char *case_id,
                              const char *label,
                              const char *session_id,
                              const char *not_turn_id,
                              session_snapshot_t *done_out)
{
    session_snapshot_t thinking = {0};
    session_snapshot_t speaking = {0};
    session_snapshot_t done = {0};

    session_cloud_expect_t thinking_expect = {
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
        .require_session_id = true,
        .require_turn_id = true,
        .not_turn_id = not_turn_id,
    };
    (void)env;
    if (!wait_turn_new_after_silence(case_id, label, &thinking_expect, &thinking)) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=turn_new_timeout label=%s", case_id, label);
        return false;
    }
    if (!snapshot_session_matches(&thinking, session_id, case_id, "turn_new")) {
        return false;
    }

    const session_cloud_expect_t speaking_expect = {
        .check_state = true,
        .state = SESSION_STATE_SPEAKING,
        .check_active = true,
        .active = true,
        .check_wake = true,
        .wake = true,
        .check_streaming = true,
        .streaming = true,
        .check_output_context = true,
        .output_context = true,
        .require_session_id = true,
        .turn_id = thinking.active_turn_id,
    };
    if (!wait_for_snapshot(case_id, &speaking_expect, TEST_SESSION_CLOUD_SMOKE_SPEAKING_MS, &speaking)) {
        ESP_LOGE(TAG,
                 "SESSION_CLOUD_SMOKE %s FAIL reason=output_text_timeout label=%s turn=%s",
                 case_id,
                 label,
                 thinking.active_turn_id);
        return false;
    }
    if (!snapshot_session_matches(&speaking, session_id, case_id, "output_text")) {
        return false;
    }

    const session_cloud_expect_t done_expect = {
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
        .require_session_id = true,
        .turn_id = speaking.active_turn_id,
    };
    if (!wait_for_snapshot(case_id, &done_expect, TEST_SESSION_CLOUD_SMOKE_DONE_MS, &done)) {
        ESP_LOGE(TAG,
                 "SESSION_CLOUD_SMOKE %s FAIL reason=turn_done_timeout label=%s turn=%s",
                 case_id,
                 label,
                 speaking.active_turn_id);
        return false;
    }
    if (!snapshot_session_matches(&done, session_id, case_id, "turn_done")) {
        return false;
    }
    if (done_out != NULL) {
        *done_out = done;
    }

    ESP_LOGW(TAG,
             "SESSION_CLOUD_SMOKE %s TURN_PASS label=%s session=%s turn=%s",
             case_id,
             label,
             done.session_id,
             done.active_turn_id);
    return true;
}

static bool wait_turn_speaking(session_cloud_env_t *env,
                               const char *case_id,
                               const char *label,
                               const char *session_id,
                               const char *not_turn_id,
                               session_snapshot_t *speaking_out)
{
    session_snapshot_t thinking = {0};
    session_snapshot_t speaking = {0};

    const session_cloud_expect_t thinking_expect = {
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
        .require_session_id = true,
        .require_turn_id = true,
        .not_turn_id = not_turn_id,
    };
    (void)env;
    if (!wait_turn_new_after_silence(case_id, label, &thinking_expect, &thinking)) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=turn_new_timeout label=%s", case_id, label);
        return false;
    }
    if (!snapshot_session_matches(&thinking, session_id, case_id, "turn_new")) {
        return false;
    }

    const session_cloud_expect_t speaking_expect = {
        .check_state = true,
        .state = SESSION_STATE_SPEAKING,
        .check_active = true,
        .active = true,
        .check_wake = true,
        .wake = true,
        .check_streaming = true,
        .streaming = true,
        .check_output_context = true,
        .output_context = true,
        .require_session_id = true,
        .turn_id = thinking.active_turn_id,
    };
    if (!wait_for_snapshot(case_id, &speaking_expect, TEST_SESSION_CLOUD_SMOKE_SPEAKING_MS, &speaking)) {
        ESP_LOGE(TAG,
                 "SESSION_CLOUD_SMOKE %s FAIL reason=output_text_timeout label=%s turn=%s",
                 case_id,
                 label,
                 thinking.active_turn_id);
        return false;
    }
    if (!snapshot_session_matches(&speaking, session_id, case_id, "output_text")) {
        return false;
    }
    if (speaking_out != NULL) {
        *speaking_out = speaking;
    }
    ESP_LOGW(TAG,
             "SESSION_CLOUD_SMOKE %s OUTPUT_ACTIVE label=%s session=%s turn=%s",
             case_id,
             label,
             speaking.session_id,
             speaking.active_turn_id);
    return true;
}

static bool wait_output_guard_still_active(session_cloud_env_t *env,
                                           const char *case_id,
                                           const char *label,
                                           const char *turn_id)
{
    const uint32_t loops = TEST_SESSION_CLOUD_SMOKE_WAKE_GUARD_MS / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS;
    const uint32_t noise_interval_chunks =
        TEST_SESSION_CLOUD_SMOKE_AWAIT_NOISE_INTERVAL_MS / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS;

    for (uint32_t i = 0; i < loops; ++i) {
        session_snapshot_t snap = session_get_snapshot();
        if (!snap.session_active || !snap.wake_sent || !snap.streaming_enabled ||
            strcmp(snap.active_turn_id, turn_id) != 0) {
            ESP_LOGE(TAG,
                     "SESSION_CLOUD_SMOKE %s FAIL reason=output_guard_state_changed label=%s state=%s turn=%s expected_turn=%s",
                     case_id,
                     label,
                     session_state_name(snap.state),
                     snap.active_turn_id,
                     turn_id);
            return false;
        }
        if (snap.state != SESSION_STATE_SPEAKING || !snap.output_context_active) {
            ESP_LOGE(TAG,
                     "SESSION_CLOUD_SMOKE %s FAIL reason=blocked_test_window label=%s state=%s output=%d turn=%s",
                     case_id,
                     label,
                     session_state_name(snap.state),
                     snap.output_context_active ? 1 : 0,
                     snap.active_turn_id);
            return false;
        }
        if ((i % noise_interval_chunks) == 0U) {
            (void)write_noise_chunk_best_effort(env, case_id, "output_guard");
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS));
    }

    ESP_LOGW(TAG,
             "SESSION_CLOUD_SMOKE %s OUTPUT_GUARD_READY label=%s turn=%s since_output_ms=%u",
             case_id,
             label,
             turn_id,
             (unsigned)TEST_SESSION_CLOUD_SMOKE_WAKE_GUARD_MS);
    return true;
}

static bool wait_replacement_turn_change_during_output(session_cloud_env_t *env,
                                                       const char *case_id,
                                                       const char *label,
                                                       const char *session_id,
                                                       const char *old_turn_id,
                                                       session_snapshot_t *out)
{
    (void)env;
    const uint32_t loops = TEST_SESSION_CLOUD_SMOKE_TURN_NEW_TIMEOUT_MS / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS;

    for (uint32_t i = 0; i < loops; ++i) {
        session_snapshot_t snap = session_get_snapshot();
        if (!snapshot_session_matches(&snap, session_id, case_id, "replacement_wait")) {
            return false;
        }
        if (snap.active_turn_id[0] != '\0' && strcmp(snap.active_turn_id, old_turn_id) != 0) {
            if (out != NULL) {
                *out = snap;
            }
            ESP_LOGW(TAG,
                     "SESSION_CLOUD_SMOKE %s REPLACEMENT_TURN label=%s state=%s old_turn=%s new_turn=%s",
                     case_id,
                     label,
                     session_state_name(snap.state),
                     old_turn_id,
                     snap.active_turn_id);
            return true;
        }
        if (snap.state == SESSION_STATE_LISTENING && !snap.output_context_active &&
            strcmp(snap.active_turn_id, old_turn_id) == 0) {
            ESP_LOGE(TAG,
                     "SESSION_CLOUD_SMOKE %s FAIL reason=blocked_test_window label=%s old_turn_done_before_replacement turn=%s",
                     case_id,
                     label,
                     old_turn_id);
            return false;
        }
        if ((i % (500U / TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS)) == 0U) {
            ESP_LOGI(TAG,
                     "SESSION_CLOUD_SMOKE %s WAIT_REPLACEMENT label=%s state=%s output=%d old_turn=%s current_turn=%s",
                     case_id,
                     label,
                     session_state_name(snap.state),
                     snap.output_context_active ? 1 : 0,
                     old_turn_id,
                     snap.active_turn_id);
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_PCM_CHUNK_MS));
    }
    return false;
}

static bool wait_specific_turn_done(const char *case_id,
                                    const char *label,
                                    const char *session_id,
                                    const char *turn_id)
{
    const session_cloud_expect_t done_expect = {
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
        .require_session_id = true,
        .turn_id = turn_id,
    };
    session_snapshot_t done = {0};
    if (!wait_for_snapshot(case_id, &done_expect, TEST_SESSION_CLOUD_SMOKE_DONE_MS, &done)) {
        ESP_LOGE(TAG,
                 "SESSION_CLOUD_SMOKE %s FAIL reason=turn_done_timeout label=%s turn=%s",
                 case_id,
                 label,
                 turn_id);
        return false;
    }
    return snapshot_session_matches(&done, session_id, case_id, "turn_done");
}

static bool wait_stop_done_without_output_text(const char *case_id,
                                               const char *session_id,
                                               const char *turn_id)
{
    const uint32_t loops = TEST_SESSION_CLOUD_SMOKE_DONE_MS / TEST_SESSION_CLOUD_SMOKE_POLL_MS;
    for (uint32_t i = 0; i < loops; ++i) {
        session_snapshot_t snap = session_get_snapshot();
        if (!snapshot_session_matches(&snap, session_id, case_id, "stop_wait")) {
            return false;
        }
        if (strcmp(snap.active_turn_id, turn_id) == 0 &&
            snap.state == SESSION_STATE_SPEAKING &&
            snap.output_context_active) {
            ESP_LOGE(TAG,
                     "SESSION_CLOUD_SMOKE %s FAIL reason=stop_output_text_unexpected turn=%s",
                     case_id,
                     turn_id);
            return false;
        }
        if (strcmp(snap.active_turn_id, turn_id) == 0 &&
            snap.state == SESSION_STATE_LISTENING &&
            !snap.output_context_active &&
            snap.session_active &&
            snap.streaming_enabled) {
            ESP_LOGW(TAG,
                     "SESSION_CLOUD_SMOKE %s STOP_TURN_DONE turn=%s",
                     case_id,
                     turn_id);
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(TEST_SESSION_CLOUD_SMOKE_POLL_MS));
    }
    ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=stop_turn_done_timeout turn=%s", case_id, turn_id);
    return false;
}

static bool run_cloud_02_weather_multi_turn(void)
{
    const char *id = "cloud_02_weather_multi_turn";
    session_cloud_env_t env;
    session_snapshot_t baseline = {0};
    session_snapshot_t weather1_done = {0};
    session_snapshot_t weather2_done = {0};
    bool ok = false;

    ESP_LOGW(TAG, "SESSION_CLOUD_SMOKE %s START", id);
    esp_err_t ret = env_start(&env, id);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=session_start err=%s", id, esp_err_to_name(ret));
        env_destroy(&env);
        return false;
    }

    if (!wait_wake_guard(&env, id, &baseline)) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=wake_guard_failed", id);
        env_destroy(&env);
        return false;
    }

    const char *wake_turn_id = baseline.active_turn_id[0] != '\0' ? baseline.active_turn_id : NULL;
    if (!write_audio_sample(&env,
                            id,
                            "weather1",
                            session_cloud_weather1_16k_pcm,
                            session_cloud_weather1_16k_pcm_len) ||
        !wait_weather_turn(&env, id, "weather1", baseline.session_id, wake_turn_id, &weather1_done)) {
        env_destroy(&env);
        return false;
    }

    if (!write_noise_for_ms(&env, id, "between_weather_turns", TEST_SESSION_CLOUD_SMOKE_WAKE_GUARD_MS)) {
        env_destroy(&env);
        return false;
    }

    if (!write_audio_sample(&env,
                            id,
                            "weather2",
                            session_cloud_weather2_16k_pcm,
                            session_cloud_weather2_16k_pcm_len) ||
        !wait_weather_turn(&env, id, "weather2", baseline.session_id, weather1_done.active_turn_id, &weather2_done)) {
        env_destroy(&env);
        return false;
    }

    if (strcmp(weather1_done.active_turn_id, weather2_done.active_turn_id) == 0) {
        ESP_LOGE(TAG,
                 "SESSION_CLOUD_SMOKE %s FAIL reason=turn_id_reused turn=%s",
                 id,
                 weather2_done.active_turn_id);
        env_destroy(&env);
        return false;
    }

    ret = session_stop();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=session_stop err=%s", id, esp_err_to_name(ret));
        env_destroy(&env);
        return false;
    }

    ok = wait_idle(id);
    if (ok) {
        ESP_LOGW(TAG,
                 "SESSION_CLOUD_SMOKE %s PASS rx_binary_bytes=%u",
                 id,
                 (unsigned)env.rx_binary_bytes);
    } else {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=idle_after_stop_timeout", id);
    }
    env_destroy(&env);
    return ok;
}

static bool run_cloud_03_output_replacement(void)
{
    const char *id = "cloud_03_output_replacement";
    session_cloud_env_t env;
    session_snapshot_t baseline = {0};
    session_snapshot_t first_speaking = {0};
    session_snapshot_t replacement = {0};
    bool ok = false;

    ESP_LOGW(TAG, "SESSION_CLOUD_SMOKE %s START", id);
    esp_err_t ret = env_start(&env, id);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=session_start err=%s", id, esp_err_to_name(ret));
        env_destroy(&env);
        return false;
    }
    if (!wait_wake_guard(&env, id, &baseline)) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=baseline_timeout", id);
        env_destroy(&env);
        return false;
    }

    const char *wake_turn_id = baseline.active_turn_id[0] != '\0' ? baseline.active_turn_id : NULL;
    if (!write_audio_sample(&env,
                            id,
                            "long_story",
                            session_cloud_long_story_16k_pcm,
                            session_cloud_long_story_16k_pcm_len) ||
        !wait_turn_speaking(&env, id, "long_story", baseline.session_id, wake_turn_id, &first_speaking) ||
        !wait_output_guard_still_active(&env, id, "long_story", first_speaking.active_turn_id) ||
        !write_audio_sample(&env,
                            id,
                            "interrupt",
                            session_cloud_interrupt_16k_pcm,
                            session_cloud_interrupt_16k_pcm_len) ||
        !wait_replacement_turn_change_during_output(&env,
                                                    id,
                                                    "interrupt",
                                                    baseline.session_id,
                                                    first_speaking.active_turn_id,
                                                    &replacement)) {
        env_destroy(&env);
        return false;
    }

    if (replacement.state != SESSION_STATE_SPEAKING || !replacement.output_context_active) {
        const session_cloud_expect_t speaking_expect = {
            .check_state = true,
            .state = SESSION_STATE_SPEAKING,
            .check_active = true,
            .active = true,
            .check_wake = true,
            .wake = true,
            .check_streaming = true,
            .streaming = true,
            .check_output_context = true,
            .output_context = true,
            .require_session_id = true,
            .turn_id = replacement.active_turn_id,
        };
        if (!wait_for_snapshot(id, &speaking_expect, TEST_SESSION_CLOUD_SMOKE_SPEAKING_MS, &replacement)) {
            ESP_LOGE(TAG,
                     "SESSION_CLOUD_SMOKE %s FAIL reason=replacement_output_text_timeout turn=%s",
                     id,
                     replacement.active_turn_id);
            env_destroy(&env);
            return false;
        }
    }

    ok = wait_specific_turn_done(id, "replacement", baseline.session_id, replacement.active_turn_id);
    if (ok) {
        ret = session_stop();
        ok = ret == ESP_OK && wait_idle(id);
    }

    if (ok) {
        ESP_LOGW(TAG,
                 "SESSION_CLOUD_SMOKE %s PASS first_turn=%s replacement_turn=%s rx_binary_bytes=%u",
                 id,
                 first_speaking.active_turn_id,
                 replacement.active_turn_id,
                 (unsigned)env.rx_binary_bytes);
    } else {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=replacement_completion", id);
    }
    env_destroy(&env);
    return ok;
}

static bool run_cloud_04_stop_exact_projection(void)
{
    const char *id = "cloud_04_stop_exact_projection";
    session_cloud_env_t env;
    session_snapshot_t baseline = {0};
    session_snapshot_t first_speaking = {0};
    session_snapshot_t stop_turn = {0};
    bool ok = false;

    ESP_LOGW(TAG, "SESSION_CLOUD_SMOKE %s START", id);
    esp_err_t ret = env_start(&env, id);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=session_start err=%s", id, esp_err_to_name(ret));
        env_destroy(&env);
        return false;
    }
    if (!wait_wake_guard(&env, id, &baseline)) {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=baseline_timeout", id);
        env_destroy(&env);
        return false;
    }

    const char *wake_turn_id = baseline.active_turn_id[0] != '\0' ? baseline.active_turn_id : NULL;
    if (!write_audio_sample(&env,
                            id,
                            "long_story",
                            session_cloud_long_story_16k_pcm,
                            session_cloud_long_story_16k_pcm_len) ||
        !wait_turn_speaking(&env, id, "long_story", baseline.session_id, wake_turn_id, &first_speaking) ||
        !wait_output_guard_still_active(&env, id, "long_story", first_speaking.active_turn_id) ||
        !write_audio_sample(&env,
                            id,
                            "stop_exact",
                            session_cloud_stop_16k_pcm,
                            session_cloud_stop_16k_pcm_len) ||
        !wait_replacement_turn_change_during_output(&env,
                                                    id,
                                                    "stop_exact",
                                                    baseline.session_id,
                                                    first_speaking.active_turn_id,
                                                    &stop_turn)) {
        env_destroy(&env);
        return false;
    }

    if (stop_turn.state == SESSION_STATE_SPEAKING && stop_turn.output_context_active) {
        ESP_LOGE(TAG,
                 "SESSION_CLOUD_SMOKE %s FAIL reason=stop_output_text_unexpected turn=%s",
                 id,
                 stop_turn.active_turn_id);
        env_destroy(&env);
        return false;
    }

    ok = wait_stop_done_without_output_text(id, baseline.session_id, stop_turn.active_turn_id);
    if (ok) {
        ret = session_stop();
        ok = ret == ESP_OK && wait_idle(id);
    }

    if (ok) {
        ESP_LOGW(TAG,
                 "SESSION_CLOUD_SMOKE %s PASS first_turn=%s stop_turn=%s rx_binary_bytes=%u",
                 id,
                 first_speaking.active_turn_id,
                 stop_turn.active_turn_id,
                 (unsigned)env.rx_binary_bytes);
    } else {
        ESP_LOGE(TAG, "SESSION_CLOUD_SMOKE %s FAIL reason=stop_projection_completion", id);
    }
    env_destroy(&env);
    return ok;
}

static void test_session_cloud_smoke_task(void *arg)
{
    TaskHandle_t caller = (TaskHandle_t)arg;

    test_run_session_cloud_smoke_body();
    if (caller != NULL) {
        xTaskNotifyGive(caller);
    }
    vTaskDelete(NULL);
}

void test_run_session_cloud_smoke(void)
{
    TaskHandle_t caller = xTaskGetCurrentTaskHandle();
    BaseType_t ok = xTaskCreate(test_session_cloud_smoke_task,
                                "session_cloud",
                                TEST_SESSION_CLOUD_SMOKE_TASK_STACK_BYTES,
                                caller,
                                5,
                                NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "TEST_SESSION_CLOUD_SMOKE_TASK: FAIL");
        ESP_LOGE(TAG, "TEST_SESSION_CLOUD_SMOKE: FAIL total=0 failed=1");
        return;
    }
    (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
}

static void test_run_session_cloud_smoke_body(void)
{
    ESP_LOGW(TAG,
             "TEST_SESSION_CLOUD_SMOKE: START uri=%s audio_bytes=%u",
             TEST_SESSION_CLOUD_SMOKE_URI,
             (unsigned)(session_cloud_weather1_16k_pcm_len + session_cloud_weather2_16k_pcm_len));

    esp_err_t ret = test_network_start_and_wait_connected(TAG,
                                                          "TEST_SESSION_CLOUD_SMOKE_NETWORK",
                                                          TEST_SESSION_CLOUD_SMOKE_NETWORK_TIMEOUT_MS);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_SESSION_CLOUD_SMOKE_NETWORK: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_SESSION_CLOUD_SMOKE: FAIL total=1 failed=1");
        return;
    }

    bool ok = false;
    switch (TEST_SESSION_CLOUD_SMOKE_SCENARIO) {
    case 2:
        ok = run_cloud_02_weather_multi_turn();
        break;
    case 3:
        ok = run_cloud_03_output_replacement();
        break;
    case 4:
        ok = run_cloud_04_stop_exact_projection();
        break;
    default:
        ESP_LOGE(TAG,
                 "TEST_SESSION_CLOUD_SMOKE: FAIL unsupported_scenario=%d",
                 TEST_SESSION_CLOUD_SMOKE_SCENARIO);
        break;
    }
    if (ok) {
        ESP_LOGW(TAG, "TEST_SESSION_CLOUD_SMOKE: PASS total=1 failed=0");
    } else {
        ESP_LOGE(TAG, "TEST_SESSION_CLOUD_SMOKE: FAIL total=1 failed=1");
    }
}

#endif
