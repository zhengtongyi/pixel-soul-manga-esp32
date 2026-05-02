idf_component_register(
    SRCS
        "src/test_audio.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        service
        log
)

target_link_libraries(${COMPONENT_LIB} PRIVATE m)
