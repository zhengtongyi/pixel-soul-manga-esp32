idf_component_register(
    SRCS "app_display_service.cpp"
    INCLUDE_DIRS "include"
    REQUIRES app_config display log lvgl
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
