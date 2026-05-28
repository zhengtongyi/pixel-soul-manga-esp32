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

typedef struct {
    sr_service_config_t config;
    sr_service_snapshot_t snapshot;
    sr_service_event_cb_t event_cb;
    void *event_ctx;
    SemaphoreHandle_t lock;

    int64_t last_ringbuf_drop_log_ms;
    size_t ringbuf_dropped_bytes;
    bool stream_enabled;

    int64_t last_tdm_log_ms;
    int64_t last_afe_log_ms;
    bool started;
    bool run_enabled;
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

void update_state_locked(sr_service_state_t state);
void clear_runtime_state_locked(void);
void emit_event(sr_service_event_t event);
void set_error_locked(esp_err_t error);

void free_buffers(void);
void copy_text_config(sr_service_config_t *dst, const sr_service_config_t *src);
esp_err_t alloc_buffers_locked(void);

esp_err_t start_audio_input_if_needed_locked(void);
void stop_audio_input_if_needed(void);

void update_levels_locked(const void *pcm, size_t bytes);
void log_tdm_trace_if_needed(const void *pcm, size_t bytes);
void log_afe_trace_if_needed(const void *pcm, size_t bytes);
void sr_wakeup_close_locked(void);
void sr_stream_reset_locked(void);
void sr_stream_write_locked(const void *pcm, size_t bytes);
