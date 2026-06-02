set(SERVICE_REQUIRES
        bsp
        esp_common
        esp_event
        esp_http_server
        esp_netif
        esp_timer
        esp_wifi
        esp_driver_sdmmc
        espressif__button
        espressif__esp_codec_dev
        fatfs
        json
        log
        lwip
        nvs_flash
        freertos
        tcp_transport
        espressif__esp-sr
)

idf_component_register(
    SRCS
        "src/button/button_service.c"
        "src/network/network_service.c"
        "src/network/network_types.c"
        "src/sensor/sensor_service.c"
        "src/sensor/sensor_types.c"
        "src/sd/sd_service.c"
        "src/time/time_service.c"
        "src/time/time_types.c"
        "src/audio/audio_service.c"
        "src/sensor/shtc3.c"
        "src/time/pcf85063.c"
        "src/audio/audio_codec.c"
        "src/audio/audio_codec_board.c"
        "src/sr/sr_service.c"
        "src/player/tts_player.c"
        "src/protocol/protocol.c"
        "src/websocket/websocket_task.c"
        "src/session/session.c"
        "src/session/session_adapters.c"
        "src/sr_ringbuf/ringbuf.c"
        "src/sr_ringbuf/EspAudioAlloc.c"
        "src/sr_ringbuf/lock.c"
        "src/network/network_storage.c"
        "src/network/network_dns.c"
        "src/network/network_portal.c"
        "src/network/network_portal_page.c"
    INCLUDE_DIRS
        "include"
        "src/sr_ringbuf"
    REQUIRES
        ${SERVICE_REQUIRES}
)

# 第二阶段普通固件默认接入 ESP-SR 后端，旧 CMakeCache 不再影响 SR 主链路。
target_compile_definitions(${COMPONENT_LIB} PRIVATE SR_SERVICE_ESP_SR_ENABLED=1)

if(DEFINED SR_SERVICE_MIC_GAIN_DB)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE SR_SERVICE_MIC_GAIN_DB=${SR_SERVICE_MIC_GAIN_DB})
endif()

if(DEFINED TEST_SESSION_SCENARIO_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SESSION_SCENARIO_ENABLED=${TEST_SESSION_SCENARIO_ENABLED})
endif()

if(DEFINED TEST_SESSION_CLOUD_SMOKE_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SESSION_CLOUD_SMOKE_ENABLED=${TEST_SESSION_CLOUD_SMOKE_ENABLED})
endif()

if(DEFINED TEST_SR_VAD_MODE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SR_VAD_MODE=${TEST_SR_VAD_MODE})
endif()

if(DEFINED TEST_SR_TTS_ECHO_UPLOAD_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SR_TTS_ECHO_UPLOAD_ENABLED=${TEST_SR_TTS_ECHO_UPLOAD_ENABLED})
endif()

if(DEFINED TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED=${TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED})
endif()

if(DEFINED TEST_WS1_SMOKE_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_WS1_SMOKE_ENABLED=${TEST_WS1_SMOKE_ENABLED})
endif()
