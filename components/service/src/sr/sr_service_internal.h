#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "audio_service.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sr_service.h"

#ifdef SR_SERVICE_ESP_SR_ENABLED
#include "esp_afe_config.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#endif

#ifndef SR_SERVICE_ESP_SR_ENABLED
#define SR_SERVICE_ESP_SR_ONLY __attribute__((unused))
#else
#define SR_SERVICE_ESP_SR_ONLY
#endif

#ifndef SR_SERVICE_HOST_TEST
#define SR_SERVICE_HOST_TEST_ONLY __attribute__((unused))
#else
#define SR_SERVICE_HOST_TEST_ONLY
#endif

#define SR_SERVICE_FEED_TASK_STACK_BYTES   4096U
#define SR_SERVICE_DETECT_TASK_STACK_BYTES 4096U
#define SR_SERVICE_TASK_PRIORITY           5U
#define SR_SERVICE_READ_TIMEOUT_MS         100U
#define SR_SERVICE_FETCH_TIMEOUT_MS        2000U
#ifndef SR_SERVICE_MIC_GAIN_DB
#define SR_SERVICE_MIC_GAIN_DB             12.0f
#endif
#define SR_SERVICE_RINGBUF_DROP_LOG_MS     1000U

typedef enum {
    SR_RUN_STOPPED = 0,
    SR_RUN_PAUSED,
    SR_RUN_LISTENING,
    SR_RUN_STREAMING,
    SR_RUN_ERROR,
} sr_run_state_t;

typedef struct {
    sr_service_config_t config;
    sr_service_event_cb_t event_cb;
    void *event_ctx;
    SemaphoreHandle_t lock;

    esp_err_t last_error;
    int64_t last_wake_ms;
    uint32_t rms;
    int16_t peak;

    int64_t last_ringbuf_drop_log_ms;
    size_t ringbuf_dropped_bytes;

    int64_t last_tdm_log_ms;
    int64_t last_afe_log_ms;
    sr_run_state_t run_state;
    bool reset_afe_on_resume;
    audio_input_token_t input_token;

#ifdef SR_SERVICE_ESP_SR_ENABLED
    srmodel_list_t *models;
    const esp_afe_sr_iface_t *afe_handle;
    esp_afe_sr_data_t *afe_data;
    TaskHandle_t feed_task;
    TaskHandle_t detect_task;
    int16_t *feed_buf;
    size_t feed_bytes;
    volatile bool stop_requested;
#endif
} sr_service_ctx_t;

extern sr_service_ctx_t s_sr;

int64_t sr_now_ms(void);
void sr_lock(void);
void sr_unlock(void);

void sr_enter_paused_locked(void);
void sr_enter_listening_locked(void);
bool sr_enter_streaming_locked(int64_t now_ms);
void sr_enter_error_locked(esp_err_t error);
bool sr_run_state_is_started(sr_run_state_t state);
bool sr_run_state_is_enabled(sr_run_state_t state);
bool sr_run_state_is_streaming(sr_run_state_t state);
sr_service_snapshot_t sr_snapshot_build_locked(void);
void emit_event(sr_service_event_t event);

void free_buffers(void);
void copy_text_config(sr_service_config_t *dst, const sr_service_config_t *src);
esp_err_t alloc_buffers_locked(void);

esp_err_t start_audio_input_if_needed_locked(void);
void stop_audio_input_if_needed(void);

void update_levels_locked(const void *pcm, size_t bytes);
void log_tdm_trace_if_needed(const void *pcm, size_t bytes);
void log_afe_trace_if_needed(const void *pcm, size_t bytes);
void sr_stream_reset_locked(void);
void sr_stream_write_locked(const void *pcm, size_t bytes);
