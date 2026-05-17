#include "test.h"

#if TEST_AUDIO_DAY8_ENABLED

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "audio_service.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "test_audio_day8";

#define TEST_AUDIO_ROUNDS              5
#define TEST_AUDIO_FULL_DUPLEX_CHUNKS  5
#define TEST_AUDIO_TIMEOUT_MS          1000U
#define TEST_AUDIO_TONE_HZ             440.0f
#define TEST_AUDIO_TONE_GAIN           8000.0f
#define TEST_AUDIO_TWO_PI              6.28318530717958647692f

static int16_t s_input_buffer[AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES];
static int16_t s_output_buffer[AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES];

static void test_audio_fill_sine(int16_t *buffer, size_t sample_count, float *phase)
{
    float phase_step = TEST_AUDIO_TWO_PI * TEST_AUDIO_TONE_HZ /
                       (float)AUDIO_SERVICE_DEFAULT_SAMPLE_RATE_HZ;

    for (size_t i = 0; i < sample_count; ++i) {
        buffer[i] = (int16_t)(sinf(*phase) * TEST_AUDIO_TONE_GAIN);
        *phase += phase_step;
        if (*phase >= TEST_AUDIO_TWO_PI) {
            *phase -= TEST_AUDIO_TWO_PI;
        }
    }
}

static void test_audio_log_state(const char *label)
{
    audio_service_state_t state = audio_get_state();
    ESP_LOGI(TAG,
             "%s state input=%s output=%s",
             label,
             audio_link_state_to_str(state.input),
             audio_link_state_to_str(state.output));
}

static bool test_audio_expect_state(const char *label,
                                    audio_link_state_t input,
                                    audio_link_state_t output)
{
    audio_service_state_t state = audio_get_state();
    ESP_LOGI(TAG,
             "%s state input=%s output=%s",
             label,
             audio_link_state_to_str(state.input),
             audio_link_state_to_str(state.output));

    if (state.input != input || state.output != output) {
        ESP_LOGE(TAG,
                 "%s expected input=%s output=%s",
                 label,
                 audio_link_state_to_str(input),
                 audio_link_state_to_str(output));
        return false;
    }

    return true;
}

static void test_audio_log_input_stats(const char *label, int read_bytes)
{
    audio_input_stats_t stats = audio_get_input_stats();
    ESP_LOGI(TAG,
             "%s read=%d total_bytes=%llu frames=%llu rms=%lu peak=%d",
             label,
             read_bytes,
             (unsigned long long)stats.bytes,
             (unsigned long long)stats.frames,
             (unsigned long)stats.rms,
             (int)stats.peak);
}

static void test_audio_log_output_stats(const char *label, int written_bytes)
{
    audio_output_stats_t stats = audio_get_output_stats();
    ESP_LOGI(TAG,
             "%s written=%d total_bytes=%llu frames=%llu",
             label,
             written_bytes,
             (unsigned long long)stats.bytes,
             (unsigned long long)stats.frames);
}

void test_run_audio_day8(void)
{
    ESP_LOGW(TAG, "temporary AudioService Day8 self-test start rounds=%d", TEST_AUDIO_ROUNDS);

    esp_err_t ret = audio_service_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "service init failed: %s", esp_err_to_name(ret));
        return;
    }

    ret = audio_service_reset();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "service reset failed: %s", esp_err_to_name(ret));
        return;
    }

    float phase = 0.0f;

    for (int round = 1; round <= TEST_AUDIO_ROUNDS; ++round) {
        bool ok = true;
        bool input_opened = false;
        bool output_opened = false;

        ESP_LOGW(TAG, "round %d/%d begin", round, TEST_AUDIO_ROUNDS);

        ok = test_audio_expect_state("round initial", AUDIO_LINK_STATE_CLOSED, AUDIO_LINK_STATE_CLOSED) && ok;

        ret = audio_input_open();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "input open failed: %s", esp_err_to_name(ret));
            ok = false;
            goto cleanup;
        }
        input_opened = true;
        ok = test_audio_expect_state("after input open", AUDIO_LINK_STATE_OPENED, AUDIO_LINK_STATE_CLOSED) && ok;

        int read_ret = audio_input_read(s_input_buffer,
                                        sizeof(s_input_buffer),
                                        TEST_AUDIO_TIMEOUT_MS);
        if (read_ret < 0) {
            ESP_LOGE(TAG, "input read failed: %d", read_ret);
            ok = false;
            goto cleanup;
        }
        test_audio_log_input_stats("single input read", read_ret);

        ret = audio_output_open();
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "output open failed: %s", esp_err_to_name(ret));
            ok = false;
            goto cleanup;
        }
        output_opened = true;
        ok = test_audio_expect_state("after output open", AUDIO_LINK_STATE_OPENED, AUDIO_LINK_STATE_OPENED) && ok;

        for (int chunk = 1; chunk <= TEST_AUDIO_FULL_DUPLEX_CHUNKS; ++chunk) {
            test_audio_fill_sine(s_output_buffer,
                                 AUDIO_SERVICE_DEFAULT_FRAME_SAMPLES,
                                 &phase);

            int write_ret = audio_output_write(s_output_buffer,
                                               sizeof(s_output_buffer),
                                               TEST_AUDIO_TIMEOUT_MS);
            if (write_ret < 0) {
                ESP_LOGE(TAG, "full-duplex output write failed round=%d chunk=%d ret=%d", round, chunk, write_ret);
                ok = false;
                goto cleanup;
            }

            read_ret = audio_input_read(s_input_buffer,
                                        sizeof(s_input_buffer),
                                        TEST_AUDIO_TIMEOUT_MS);
            if (read_ret < 0) {
                ESP_LOGE(TAG, "full-duplex input read failed round=%d chunk=%d ret=%d", round, chunk, read_ret);
                ok = false;
                goto cleanup;
            }

            test_audio_log_output_stats("full-duplex sine write", write_ret);
            test_audio_log_input_stats("full-duplex input read", read_ret);
        }

cleanup:
        if (input_opened) {
            ret = audio_input_close();
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "input close failed: %s", esp_err_to_name(ret));
                ok = false;
            } else if (output_opened) {
                ok = test_audio_expect_state("after input close", AUDIO_LINK_STATE_CLOSED, AUDIO_LINK_STATE_OPENED) && ok;
            }
        }

        if (output_opened) {
            ret = audio_output_close();
            if (ret != ESP_OK) {
                ESP_LOGE(TAG, "output close failed: %s", esp_err_to_name(ret));
                ok = false;
            }
        }

        ok = test_audio_expect_state("round final", AUDIO_LINK_STATE_CLOSED, AUDIO_LINK_STATE_CLOSED) && ok;
        test_audio_log_state(ok ? "round pass" : "round fail");

        if (!ok) {
            (void)audio_service_reset();
            ESP_LOGE(TAG, "round %d/%d failed", round, TEST_AUDIO_ROUNDS);
        } else {
            ESP_LOGW(TAG, "round %d/%d passed", round, TEST_AUDIO_ROUNDS);
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }

    ESP_LOGW(TAG, "temporary AudioService Day8 self-test finished");
}

#endif
