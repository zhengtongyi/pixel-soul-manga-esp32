#include "test.h"

#if TEST_AUDIO_SERVICE_SMOKE_ENABLED || TEST_AUDIO_RECORD_SMOKE_ENABLED || TEST_AUDIO_AEC_TDM_SMOKE_ENABLED

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "audio_service.h"
#include "esp_err.h"
#include "esp_log.h"
#include "test_service_common.h"

static const char *TAG = "test_audio_service";

#define TEST_AUDIO_SERVICE_READ_ROUNDS   3
#define TEST_AUDIO_SERVICE_WRITE_ROUNDS  3
#define TEST_AUDIO_SERVICE_TIMEOUT_MS    1000U
#define TEST_AUDIO_SERVICE_TONE_HZ       440.0f
#define TEST_AUDIO_SERVICE_TONE_GAIN     6000.0f
#define TEST_AUDIO_AEC_TDM_TONE_GAIN     2500.0f
#define TEST_AUDIO_AEC_TDM_LOG_READS     10
#define TEST_AUDIO_AEC_TDM_IDLE_LOGS     6
#define TEST_AUDIO_AEC_TDM_VOICE_LOGS    20
#define TEST_AUDIO_AEC_TDM_PLAY_LOGS     18
#define TEST_AUDIO_SERVICE_TWO_PI        6.28318530717958647692f

static int16_t s_audio_input[AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES];
static int16_t s_audio_output[AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES];
static int16_t s_audio_aec_input[AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES * 4U];

typedef struct {
    uint64_t sums[4];
    uint32_t peaks[4];
    size_t frames;
} tdm_slot_metrics_t;

static void fill_tone_with_gain(int16_t *buffer, size_t samples, float *phase, float gain)
{
    const float step = TEST_AUDIO_SERVICE_TWO_PI * TEST_AUDIO_SERVICE_TONE_HZ /
                       (float)AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ;

    for (size_t i = 0; i < samples; ++i) {
        buffer[i] = (int16_t)(sinf(*phase) * gain);
        *phase += step;
        if (*phase >= TEST_AUDIO_SERVICE_TWO_PI) {
            *phase -= TEST_AUDIO_SERVICE_TWO_PI;
        }
    }
}

static void fill_tone(int16_t *buffer, size_t samples, float *phase)
{
    fill_tone_with_gain(buffer, samples, phase, TEST_AUDIO_SERVICE_TONE_GAIN);
}

static void log_audio_snapshot(const char *prefix)
{
    audio_snapshot_t snapshot = {0};
    audio_service_get_snapshot(&snapshot);
    ESP_LOGI(TAG,
             "%s state=%d event=%d err=%s in_active=%d out_active=%d in_bytes=%u out_bytes=%u rms=%lu peak=%d volume=%d",
             prefix,
             snapshot.state,
             snapshot.last_event,
             esp_err_to_name(snapshot.last_error),
             snapshot.input_active ? 1 : 0,
             snapshot.output_active ? 1 : 0,
             (unsigned)snapshot.input_bytes,
             (unsigned)snapshot.output_bytes,
             (unsigned long)snapshot.input_rms,
             (int)snapshot.input_peak,
             snapshot.volume);
}

static uint32_t test_audio_isqrt_u64(uint64_t value)
{
    uint64_t result = 0;
    uint64_t bit = 1ULL << 62;

    while (bit > value) {
        bit >>= 2;
    }

    while (bit != 0) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }

    return (uint32_t)result;
}

static void tdm_metrics_accumulate(tdm_slot_metrics_t *metrics, const int16_t *pcm, size_t samples)
{
    size_t frames = samples / 4U;

    if (metrics == NULL || pcm == NULL) {
        return;
    }

    for (size_t i = 0; i < frames; ++i) {
        for (size_t slot = 0; slot < 4U; ++slot) {
            int32_t sample = pcm[i * 4U + slot];
            int32_t sample_abs = sample < 0 ? -sample : sample;
            if (sample_abs > INT16_MAX) {
                sample_abs = INT16_MAX;
            }
            if ((uint32_t)sample_abs > metrics->peaks[slot]) {
                metrics->peaks[slot] = (uint32_t)sample_abs;
            }
            metrics->sums[slot] += (uint64_t)((int64_t)sample * (int64_t)sample);
        }
    }

    metrics->frames += frames;
}

static void log_tdm_metrics(const char *prefix, const tdm_slot_metrics_t *metrics)
{
    size_t frames = metrics == NULL ? 0 : metrics->frames;

    ESP_LOGW(TAG,
             "%s rms=[%lu,%lu,%lu,%lu] peak=[%lu,%lu,%lu,%lu]",
             prefix,
             (unsigned long)(frames == 0 ? 0 : test_audio_isqrt_u64(metrics->sums[0] / frames)),
             (unsigned long)(frames == 0 ? 0 : test_audio_isqrt_u64(metrics->sums[1] / frames)),
             (unsigned long)(frames == 0 ? 0 : test_audio_isqrt_u64(metrics->sums[2] / frames)),
             (unsigned long)(frames == 0 ? 0 : test_audio_isqrt_u64(metrics->sums[3] / frames)),
             (unsigned long)(metrics == NULL ? 0 : metrics->peaks[0]),
             (unsigned long)(metrics == NULL ? 0 : metrics->peaks[1]),
             (unsigned long)(metrics == NULL ? 0 : metrics->peaks[2]),
             (unsigned long)(metrics == NULL ? 0 : metrics->peaks[3]));
}

static bool read_tdm_stage(audio_input_token_t token, const char *prefix, int log_rounds)
{
    for (int round = 0; round < log_rounds; ++round) {
        tdm_slot_metrics_t metrics = {0};

        for (int i = 0; i < TEST_AUDIO_AEC_TDM_LOG_READS; ++i) {
            int read = audio_service_read_input(token,
                                                s_audio_aec_input,
                                                sizeof(s_audio_aec_input),
                                                TEST_AUDIO_SERVICE_TIMEOUT_MS);
            if (read != (int)sizeof(s_audio_aec_input)) {
                ESP_LOGE(TAG, "%s: FAIL read=%d", prefix, read);
                return false;
            }
            tdm_metrics_accumulate(&metrics,
                                   s_audio_aec_input,
                                   sizeof(s_audio_aec_input) / sizeof(s_audio_aec_input[0]));
        }

        log_tdm_metrics(prefix, &metrics);
    }

    return true;
}

static bool play_and_read_tdm_stage(audio_input_token_t input_token,
                                    audio_output_token_t output_token,
                                    const char *prefix,
                                    int log_rounds,
                                    float *phase)
{
    for (int round = 0; round < log_rounds; ++round) {
        tdm_slot_metrics_t metrics = {0};

        for (int i = 0; i < TEST_AUDIO_AEC_TDM_LOG_READS; ++i) {
            fill_tone_with_gain(s_audio_output,
                                AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES,
                                phase,
                                TEST_AUDIO_AEC_TDM_TONE_GAIN);
            int written = audio_service_write_output(output_token,
                                                     s_audio_output,
                                                     sizeof(s_audio_output),
                                                     TEST_AUDIO_SERVICE_TIMEOUT_MS);
            int read = audio_service_read_input(input_token,
                                                s_audio_aec_input,
                                                sizeof(s_audio_aec_input),
                                                TEST_AUDIO_SERVICE_TIMEOUT_MS);
            if (written != (int)sizeof(s_audio_output) ||
                read != (int)sizeof(s_audio_aec_input)) {
                ESP_LOGE(TAG,
                         "%s: FAIL written=%d read=%d",
                         prefix,
                         written,
                         read);
                return false;
            }
            tdm_metrics_accumulate(&metrics,
                                   s_audio_aec_input,
                                   sizeof(s_audio_aec_input) / sizeof(s_audio_aec_input[0]));
        }

        log_tdm_metrics(prefix, &metrics);
    }

    return true;
}

static bool run_audio_input(void)
{
    audio_input_config_t config = {
        .sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channel_count = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
        .bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .frame_samples = AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES,
        .mic_select = AUDIO_SERVICE_DEFAULT_MIC_SELECT,
        .mic_gain_db = AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB,
    };
    audio_input_token_t token = AUDIO_SERVICE_TOKEN_NONE;

    esp_err_t ret = audio_service_start_input(&config, &token);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_INPUT_START: FAIL err=%s", esp_err_to_name(ret));
        return false;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_SERVICE_INPUT_START: PASS");

    int ok_reads = 0;
    for (int i = 0; i < TEST_AUDIO_SERVICE_READ_ROUNDS; ++i) {
        int read = audio_service_read_input(token,
                                            s_audio_input,
                                            sizeof(s_audio_input),
                                            TEST_AUDIO_SERVICE_TIMEOUT_MS);
        if (read <= 0) {
            ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_INPUT_READ: FAIL read=%d", read);
            break;
        }
        ok_reads++;
        log_audio_snapshot("TEST_AUDIO_SERVICE_INPUT_READ: PASS");
    }

    ret = audio_service_stop_input(&token);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_INPUT_STOP: FAIL err=%s", esp_err_to_name(ret));
        return false;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_SERVICE_INPUT_STOP: PASS");
    return ok_reads == TEST_AUDIO_SERVICE_READ_ROUNDS;
}

static bool run_audio_output(void)
{
    audio_output_config_t config = {
        .sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channel_count = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
        .bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .volume = AUDIO_SERVICE_DEFAULT_VOLUME,
    };
    audio_output_token_t token = AUDIO_SERVICE_TOKEN_NONE;
    float phase = 0.0f;

    esp_err_t ret = audio_service_start_output(&config, &token);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_OUTPUT_START: FAIL err=%s", esp_err_to_name(ret));
        return false;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_SERVICE_OUTPUT_START: PASS");

    int ok_writes = 0;
    for (int i = 0; i < TEST_AUDIO_SERVICE_WRITE_ROUNDS; ++i) {
        fill_tone(s_audio_output, AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES, &phase);
        int written = audio_service_write_output(token,
                                                 s_audio_output,
                                                 sizeof(s_audio_output),
                                                 TEST_AUDIO_SERVICE_TIMEOUT_MS);
        if (written != (int)sizeof(s_audio_output)) {
            ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_OUTPUT_WRITE: FAIL written=%d", written);
            break;
        }
        ok_writes++;
        log_audio_snapshot("TEST_AUDIO_SERVICE_OUTPUT_WRITE: PASS");
    }

    ret = audio_service_stop_output(&token);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_OUTPUT_STOP: FAIL err=%s", esp_err_to_name(ret));
        return false;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_SERVICE_OUTPUT_STOP: PASS");
    return ok_writes == TEST_AUDIO_SERVICE_WRITE_ROUNDS;
}

void test_run_audio_service_smoke(void)
{
    ESP_LOGW(TAG, "TEST_AUDIO_SERVICE: START");

    esp_err_t ret = test_board_init_buses(true, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_BSP_BUS: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_SERVICE_BSP_BUS: PASS");

    ret = audio_service_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_SERVICE_INIT: PASS");

    ret = audio_service_reset();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE_RESET: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE: FAIL");
        return;
    }

    bool input_ok = run_audio_input();
    bool output_ok = run_audio_output();
    log_audio_snapshot("TEST_AUDIO_SERVICE_FINAL");

    if (input_ok && output_ok && !audio_service_is_busy()) {
        ESP_LOGW(TAG, "TEST_AUDIO_SERVICE: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_AUDIO_SERVICE: FAIL input=%d output=%d busy=%d",
                 input_ok ? 1 : 0,
                 output_ok ? 1 : 0,
                 audio_service_is_busy() ? 1 : 0);
    }
}

#if TEST_AUDIO_RECORD_SMOKE_ENABLED
void test_run_audio_record_smoke(void)
{
    test_run_audio_service_smoke();
}
#endif

#if TEST_AUDIO_AEC_TDM_SMOKE_ENABLED
void test_run_audio_aec_tdm_smoke(void)
{
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM: START");

    esp_err_t ret = test_board_init_buses(true, true);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM_BSP_BUS: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM_BSP_BUS: PASS");

    ret = audio_service_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM_INIT: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM: FAIL");
        return;
    }

    audio_input_config_t input = {
        .sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channel_count = 4,
        .bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .frame_samples = AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES,
        .mic_select = AUDIO_SERVICE_SR_AEC_MIC_SELECT,
        .mic_gain_db = AUDIO_SERVICE_DEFAULT_MIC_GAIN_DB,
    };
    audio_input_token_t input_token = AUDIO_SERVICE_TOKEN_NONE;
    ret = audio_service_start_input(&input, &input_token);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM_INPUT_START: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM: FAIL");
        return;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM_INPUT_START: PASS");

    /* 阶段 1：只采集环境声，建立每个 TDM slot 的底噪基线。 */
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM_STAGE_IDLE: START");
    if (!read_tdm_stage(input_token,
                        "TEST_AUDIO_AEC_TDM_STAGE_IDLE: PASS",
                        TEST_AUDIO_AEC_TDM_IDLE_LOGS)) {
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM: FAIL");
        (void)audio_service_stop_input(&input_token);
        return;
    }

    /* 阶段 2：人工说话窗口，用于确认真实麦克风落在哪些 slot。 */
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM_STAGE_VOICE: SAY_NOW");
    if (!read_tdm_stage(input_token,
                        "TEST_AUDIO_AEC_TDM_STAGE_VOICE: PASS",
                        TEST_AUDIO_AEC_TDM_VOICE_LOGS)) {
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM: FAIL");
        (void)audio_service_stop_input(&input_token);
        return;
    }

    audio_output_config_t output = {
        .sample_rate_hz = AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ,
        .channel_count = AUDIO_SERVICE_DEFAULT_CHANNEL_COUNT,
        .bits_per_sample = AUDIO_SERVICE_DEFAULT_BITS_PER_SAMPLE,
        .volume = AUDIO_SERVICE_DEFAULT_VOLUME,
    };
    audio_output_token_t output_token = AUDIO_SERVICE_TOKEN_NONE;
    ret = audio_service_start_output(&output, &output_token);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM_OUTPUT_START: FAIL err=%s", esp_err_to_name(ret));
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM: FAIL");
        (void)audio_service_stop_input(&input_token);
        return;
    }
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM_OUTPUT_START: PASS");

    float phase = 0.0f;

    /* 阶段 3：只播放 tone，确认播放参考 R 是否出现在独立 slot。 */
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM_STAGE_PLAYBACK: START");
    if (!play_and_read_tdm_stage(input_token,
                                 output_token,
                                 "TEST_AUDIO_AEC_TDM_STAGE_PLAYBACK: PASS",
                                 TEST_AUDIO_AEC_TDM_PLAY_LOGS,
                                 &phase)) {
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM: FAIL");
        (void)audio_service_stop_output(&output_token);
        (void)audio_service_stop_input(&input_token);
        return;
    }

    /* 阶段 4：播放中人工说话，用于观察全双工时麦克风和参考通道是否同时存在。 */
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM_STAGE_FULL_DUPLEX_VOICE: SAY_NOW");
    if (!play_and_read_tdm_stage(input_token,
                                 output_token,
                                 "TEST_AUDIO_AEC_TDM_STAGE_FULL_DUPLEX_VOICE: PASS",
                                 TEST_AUDIO_AEC_TDM_VOICE_LOGS,
                                 &phase)) {
        ESP_LOGE(TAG, "TEST_AUDIO_AEC_TDM: FAIL");
        (void)audio_service_stop_output(&output_token);
        (void)audio_service_stop_input(&input_token);
        return;
    }

    (void)audio_service_stop_output(&output_token);
    (void)audio_service_stop_input(&input_token);
    ESP_LOGW(TAG, "TEST_AUDIO_AEC_TDM: PASS");
}
#endif

#endif
