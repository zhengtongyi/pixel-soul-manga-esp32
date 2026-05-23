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

#ifndef TEST_CLOUD_PROTOCOL_ENABLED
#define TEST_CLOUD_PROTOCOL_ENABLED 0
#endif

#ifndef TEST_WS_CLIENT_SMOKE_ENABLED
#define TEST_WS_CLIENT_SMOKE_ENABLED 0
#endif

#ifndef TEST_WS_CLIENT_CONTRACT_ENABLED
#define TEST_WS_CLIENT_CONTRACT_ENABLED 0
#endif

#ifndef TEST_AI_SERVICE_SMOKE_ENABLED
#define TEST_AI_SERVICE_SMOKE_ENABLED 0
#endif

#ifndef TEST_AI_SERVICE_PROTOCOL_ENABLED
#define TEST_AI_SERVICE_PROTOCOL_ENABLED 0
#endif

#ifndef TEST_SR_SERVICE_SMOKE_ENABLED
#define TEST_SR_SERVICE_SMOKE_ENABLED 0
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

#if TEST_CLOUD_PROTOCOL_ENABLED
void test_run_cloud_protocol(void);
#endif

#if TEST_WS_CLIENT_SMOKE_ENABLED
void test_run_ws_client_smoke(void);
#endif

#if TEST_WS_CLIENT_CONTRACT_ENABLED
void test_run_ws_client_contract(void);
#endif

#if TEST_AI_SERVICE_SMOKE_ENABLED
void test_run_ai_service_smoke(void);
#endif

#if TEST_AI_SERVICE_PROTOCOL_ENABLED
void test_run_ai_service_protocol(void);
#endif

#if TEST_SR_SERVICE_SMOKE_ENABLED
void test_run_sr_service_smoke(void);
#endif

#ifdef __cplusplus
}
#endif
