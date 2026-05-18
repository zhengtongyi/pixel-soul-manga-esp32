idf_component_register(
    SRCS
        "display_bsp.cpp"
        "lvgl_bsp.cpp"
        "src/display_service.cpp"
    INCLUDE_DIRS
        "."
        "include"
    REQUIRES
        bsp
        lvgl
        esp_lcd
        esp_timer
        freertos
        esp_common
        log
    PRIV_REQUIRES
        esp_driver_spi
        esp_driver_gpio
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
