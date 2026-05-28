cmake_minimum_required(VERSION 3.16)

if(TEST_AUDIO_RECORD_SMOKE_ENABLED)
    add_compile_definitions(TEST_AUDIO_RECORD_SMOKE_ENABLED=1)
endif()

if(TEST_SR_SERVICE_SMOKE_ENABLED)
    add_compile_definitions(TEST_SR_SERVICE_SMOKE_ENABLED=1)
endif()

if(TEST_SR_AEC_QUALITY_SMOKE_ENABLED)
    add_compile_definitions(TEST_SR_AEC_QUALITY_SMOKE_ENABLED=1)
endif()

if(TEST_SR_WAKE_SMOKE_ENABLED)
    add_compile_definitions(TEST_SR_WAKE_SMOKE_ENABLED=1)
endif()

if(DEFINED TEST_SR_WAKE_SMOKE_TIMEOUT_MS)
    add_compile_definitions(TEST_SR_WAKE_SMOKE_TIMEOUT_MS=${TEST_SR_WAKE_SMOKE_TIMEOUT_MS})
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

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pixel_soul_manga)
