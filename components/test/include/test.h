#pragma once

#ifndef TEST_AUDIO_DAY8_ENABLED
#define TEST_AUDIO_DAY8_ENABLED 0
#endif

#ifndef TEST_SENSOR_SERVICE_SMOKE_ENABLED
#define TEST_SENSOR_SERVICE_SMOKE_ENABLED 0
#endif

#ifndef TEST_TIME_SERVICE_SMOKE_ENABLED
#define TEST_TIME_SERVICE_SMOKE_ENABLED 0
#endif

#ifndef TEST_AUDIO_SERVICE_SMOKE_ENABLED
#define TEST_AUDIO_SERVICE_SMOKE_ENABLED 0
#endif

#ifndef TEST_AUDIO_RECORD_SMOKE_ENABLED
#define TEST_AUDIO_RECORD_SMOKE_ENABLED 0
#endif

#ifndef TEST_AUDIO_AEC_TDM_SMOKE_ENABLED
#define TEST_AUDIO_AEC_TDM_SMOKE_ENABLED 0
#endif

#ifndef TEST_BUTTON_SERVICE_SMOKE_ENABLED
#define TEST_BUTTON_SERVICE_SMOKE_ENABLED 0
#endif

#ifndef TEST_NETWORK_SERVICE_SMOKE_ENABLED
#define TEST_NETWORK_SERVICE_SMOKE_ENABLED 0
#endif

#ifndef TEST_WEBSOCKET_TASK_T01_ENABLED
#define TEST_WEBSOCKET_TASK_T01_ENABLED 0
#endif

#ifndef TEST_WEBSOCKET_TASK_T02_ENABLED
#define TEST_WEBSOCKET_TASK_T02_ENABLED 0
#endif

#ifndef TEST_WEBSOCKET_TASK_T03_ENABLED
#define TEST_WEBSOCKET_TASK_T03_ENABLED 0
#endif

#ifndef TEST_WEBSOCKET_TASK_T04_ENABLED
#define TEST_WEBSOCKET_TASK_T04_ENABLED 0
#endif

#ifndef TEST_WEBSOCKET_TASK_T05_ENABLED
#define TEST_WEBSOCKET_TASK_T05_ENABLED 0
#endif

#ifndef TEST_WEBSOCKET_TASK_T06_ENABLED
#define TEST_WEBSOCKET_TASK_T06_ENABLED 0
#endif

#ifndef TEST_WEBSOCKET_TASK_T07_ENABLED
#define TEST_WEBSOCKET_TASK_T07_ENABLED 0
#endif

#ifndef TEST_WEBSOCKET_TASK_T08_ENABLED
#define TEST_WEBSOCKET_TASK_T08_ENABLED 0
#endif

#ifndef TEST_TTS_PLAYER_T01_ENABLED
#define TEST_TTS_PLAYER_T01_ENABLED 0
#endif

#ifndef TEST_TTS_PLAYER_T02_ENABLED
#define TEST_TTS_PLAYER_T02_ENABLED 0
#endif

#ifndef TEST_PROTOCOL_ENABLED
#define TEST_PROTOCOL_ENABLED 0
#endif

#ifndef TEST_SR_SERVICE_SMOKE_ENABLED
#define TEST_SR_SERVICE_SMOKE_ENABLED 0
#endif

#ifndef TEST_SR_AEC_QUALITY_SMOKE_ENABLED
#define TEST_SR_AEC_QUALITY_SMOKE_ENABLED 0
#endif

#ifndef TEST_SR_WAKE_SMOKE_ENABLED
#define TEST_SR_WAKE_SMOKE_ENABLED 0
#endif

#ifndef TEST_SR_WAKE_RINGBUF_ENABLED
#define TEST_SR_WAKE_RINGBUF_ENABLED 0
#endif

#ifndef TEST_SR_TTS_ECHO_UPLOAD_ENABLED
#define TEST_SR_TTS_ECHO_UPLOAD_ENABLED 0
#endif

#ifndef TEST_SESSION_SMOKE_ENABLED
#define TEST_SESSION_SMOKE_ENABLED 0
#endif

#ifndef TEST_SESSION_SCENARIO_ENABLED
#define TEST_SESSION_SCENARIO_ENABLED 0
#endif

#ifndef TEST_SESSION_CLOUD_SMOKE_ENABLED
#define TEST_SESSION_CLOUD_SMOKE_ENABLED 0
#endif

#ifndef TEST_WS1_SMOKE_ENABLED
#define TEST_WS1_SMOKE_ENABLED 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if TEST_AUDIO_DAY8_ENABLED
void test_run_audio_day8(void);
#endif

#if TEST_SENSOR_SERVICE_SMOKE_ENABLED
void test_run_sensor_service_smoke(void);
#endif

#if TEST_TIME_SERVICE_SMOKE_ENABLED
void test_run_time_service_smoke(void);
#endif

#if TEST_AUDIO_SERVICE_SMOKE_ENABLED
void test_run_audio_service_smoke(void);
#endif

#if TEST_AUDIO_RECORD_SMOKE_ENABLED
void test_run_audio_record_smoke(void);
#endif

#if TEST_AUDIO_AEC_TDM_SMOKE_ENABLED
void test_run_audio_aec_tdm_smoke(void);
#endif

#if TEST_BUTTON_SERVICE_SMOKE_ENABLED
void test_run_button_service_smoke(void);
#endif

#if TEST_NETWORK_SERVICE_SMOKE_ENABLED
void test_run_network_service_smoke(void);
#endif

#if TEST_WEBSOCKET_TASK_T01_ENABLED
void test_run_websocket_task_t01(void);
#endif

#if TEST_WEBSOCKET_TASK_T02_ENABLED
void test_run_websocket_task_t02(void);
#endif

#if TEST_WEBSOCKET_TASK_T03_ENABLED
void test_run_websocket_task_t03(void);
#endif

#if TEST_WEBSOCKET_TASK_T04_ENABLED
void test_run_websocket_task_t04(void);
#endif

#if TEST_WEBSOCKET_TASK_T05_ENABLED
void test_run_websocket_task_t05(void);
#endif

#if TEST_WEBSOCKET_TASK_T06_ENABLED
void test_run_websocket_task_t06(void);
#endif

#if TEST_WEBSOCKET_TASK_T07_ENABLED
void test_run_websocket_task_t07(void);
#endif

#if TEST_WEBSOCKET_TASK_T08_ENABLED
void test_run_websocket_task_t08(void);
#endif

#if TEST_TTS_PLAYER_T01_ENABLED
void test_run_tts_player_t01(void);
#endif

#if TEST_TTS_PLAYER_T02_ENABLED
void test_run_tts_player_t02(void);
#endif

#if TEST_PROTOCOL_ENABLED
void test_run_protocol(void);
#endif

#if TEST_SR_SERVICE_SMOKE_ENABLED
void test_run_sr_service_smoke(void);
#endif

#if TEST_SR_AEC_QUALITY_SMOKE_ENABLED
void test_run_sr_aec_quality_smoke(void);
#endif

#if TEST_SR_WAKE_SMOKE_ENABLED
void test_run_sr_wake_smoke(void);
#endif

#if TEST_SR_WAKE_RINGBUF_ENABLED
void test_run_sr_wake_ringbuf(void);
#endif

#if TEST_SR_TTS_ECHO_UPLOAD_ENABLED
void test_run_sr_tts_echo_upload(void);
#endif

#if TEST_SESSION_SMOKE_ENABLED
void test_run_session_smoke(void);
#endif

#if TEST_SESSION_SCENARIO_ENABLED
void test_run_session_scenario(void);
#endif

#if TEST_SESSION_CLOUD_SMOKE_ENABLED
void test_run_session_cloud_smoke(void);
#endif

#if TEST_WS1_SMOKE_ENABLED
void test_run_ws1_smoke(void);
#endif

#ifdef __cplusplus
}
#endif
