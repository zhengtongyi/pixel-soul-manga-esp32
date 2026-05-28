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
    INCLUDE_DIRS
        "include"
    REQUIRES
        bsp
        service
        log
)

target_link_libraries(${COMPONENT_LIB} PRIVATE m)
