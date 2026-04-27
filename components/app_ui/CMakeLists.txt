idf_component_register(
    SRCS "app_ui.c"
    INCLUDE_DIRS "include"
    REQUIRES app_config app_display_service app_types lvgl log
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
