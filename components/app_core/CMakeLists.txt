idf_component_register(
    SRCS "app_core.c"
    INCLUDE_DIRS "include"
    REQUIRES app_button_service app_display_service app_event_bus app_page_manager app_types app_ui esp_common log
)
