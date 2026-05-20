cmake_minimum_required(VERSION 3.16)

if(TEST_WS_CLIENT_SMOKE_ENABLED)
    add_compile_definitions(TEST_WS_CLIENT_SMOKE_ENABLED=1)
endif()

if(TEST_AI_SERVICE_SMOKE_ENABLED)
    add_compile_definitions(TEST_AI_SERVICE_SMOKE_ENABLED=1)
endif()

if(TEST_AI_SERVICE_SMOKE_INPUT_MIC)
    add_compile_definitions(TEST_AI_SERVICE_SMOKE_INPUT_MIC=1)
endif()

if(TEST_AUDIO_RECORD_SMOKE_ENABLED)
    add_compile_definitions(TEST_AUDIO_RECORD_SMOKE_ENABLED=1)
endif()

if(TEST_SR_SERVICE_SMOKE_ENABLED)
    add_compile_definitions(TEST_SR_SERVICE_SMOKE_ENABLED=1)
endif()

if(TEST_SENSOR_SERVICE_SMOKE_ENABLED)
    add_compile_definitions(TEST_SENSOR_SERVICE_SMOKE_ENABLED=1)
endif()

if(TEST_TIME_SERVICE_SMOKE_ENABLED)
    add_compile_definitions(TEST_TIME_SERVICE_SMOKE_ENABLED=1)
endif()

if(TEST_AUDIO_SERVICE_SMOKE_ENABLED)
    add_compile_definitions(TEST_AUDIO_SERVICE_SMOKE_ENABLED=1)
endif()

if(TEST_AUDIO_AEC_TDM_SMOKE_ENABLED)
    add_compile_definitions(TEST_AUDIO_AEC_TDM_SMOKE_ENABLED=1)
endif()

if(TEST_BUTTON_SERVICE_SMOKE_ENABLED)
    add_compile_definitions(TEST_BUTTON_SERVICE_SMOKE_ENABLED=1)
endif()

if(TEST_NETWORK_SERVICE_SMOKE_ENABLED)
    add_compile_definitions(TEST_NETWORK_SERVICE_SMOKE_ENABLED=1)
endif()

if(TEST_CLOUD_PROTOCOL_ENABLED)
    add_compile_definitions(TEST_CLOUD_PROTOCOL_ENABLED=1)
endif()

if(DEFINED TEST_WS_CLIENT_SMOKE_URI)
    add_compile_definitions(TEST_WS_CLIENT_SMOKE_URI="${TEST_WS_CLIENT_SMOKE_URI}")
endif()

if(DEFINED TEST_WS_CLIENT_SMOKE_DEVICE_ID)
    add_compile_definitions(TEST_WS_CLIENT_SMOKE_DEVICE_ID="${TEST_WS_CLIENT_SMOKE_DEVICE_ID}")
endif()

if(DEFINED TEST_AI_SERVICE_SMOKE_URI)
    add_compile_definitions(TEST_AI_SERVICE_SMOKE_URI="${TEST_AI_SERVICE_SMOKE_URI}")
endif()

if(DEFINED TEST_AI_SERVICE_SMOKE_DEVICE_ID)
    add_compile_definitions(TEST_AI_SERVICE_SMOKE_DEVICE_ID="${TEST_AI_SERVICE_SMOKE_DEVICE_ID}")
endif()

if(DEFINED AI_SERVICE_CLOUD_URI)
    add_compile_definitions(AI_SERVICE_CLOUD_URI="${AI_SERVICE_CLOUD_URI}")
endif()

if(DEFINED AI_SERVICE_DEVICE_ID)
    add_compile_definitions(AI_SERVICE_DEVICE_ID="${AI_SERVICE_DEVICE_ID}")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pixel_soul_manga)
