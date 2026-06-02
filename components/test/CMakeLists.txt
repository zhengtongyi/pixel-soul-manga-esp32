idf_component_register(
    SRCS
        "src/test_audio.c"
        "src/test_audio_service.c"
        "src/test_button_service.c"
        "src/test_network_service.c"
        "src/test_sensor_service.c"
        "src/test_sr_service.c"
        "../service/src/protocol/test/test_protocol.c"
        "src/test_tts_player.c"
        "src/test_time_service.c"
        "src/test_websocket_task_t01.c"
        "src/test_ws1_smoke.c"
        "../service/src/session/test/smoke/test_session_scenario.c"
        "../service/src/session/test/smoke/test_session_cloud_smoke.c"
    INCLUDE_DIRS
        "include"
        "src"
    REQUIRES
        bsp
        service
        log
)

target_link_libraries(${COMPONENT_LIB} PRIVATE m)

if(DEFINED TEST_SESSION_SCENARIO_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SESSION_SCENARIO_ENABLED=${TEST_SESSION_SCENARIO_ENABLED})
endif()

if(DEFINED TEST_SESSION_SCENARIO_URI)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SESSION_SCENARIO_URI="${TEST_SESSION_SCENARIO_URI}")
endif()

if(DEFINED TEST_SESSION_CLOUD_SMOKE_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SESSION_CLOUD_SMOKE_ENABLED=${TEST_SESSION_CLOUD_SMOKE_ENABLED})
endif()

if(DEFINED TEST_SESSION_CLOUD_SMOKE_URI)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SESSION_CLOUD_SMOKE_URI="${TEST_SESSION_CLOUD_SMOKE_URI}")
endif()

if(DEFINED TEST_SESSION_CLOUD_SMOKE_SCENARIO)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SESSION_CLOUD_SMOKE_SCENARIO=${TEST_SESSION_CLOUD_SMOKE_SCENARIO})
endif()

if(DEFINED TEST_WS1_SMOKE_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_WS1_SMOKE_ENABLED=${TEST_WS1_SMOKE_ENABLED})
endif()

if(DEFINED TEST_WS1_SMOKE_URI)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_WS1_SMOKE_URI="${TEST_WS1_SMOKE_URI}")
endif()

if(DEFINED TEST_WS1_SMOKE_CASE_ID)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_WS1_SMOKE_CASE_ID="${TEST_WS1_SMOKE_CASE_ID}")
endif()

if(DEFINED TEST_WS1_SMOKE_RUN_MS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_WS1_SMOKE_RUN_MS=${TEST_WS1_SMOKE_RUN_MS})
endif()

if(DEFINED TEST_SR_TTS_ECHO_UPLOAD_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SR_TTS_ECHO_UPLOAD_ENABLED=${TEST_SR_TTS_ECHO_UPLOAD_ENABLED})
endif()

if(DEFINED TEST_SR_TTS_ECHO_VOLUME)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_SR_TTS_ECHO_VOLUME=${TEST_SR_TTS_ECHO_VOLUME})
endif()
