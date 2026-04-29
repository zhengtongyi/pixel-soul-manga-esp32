idf_component_register(
    SRCS "app_chat_overlay_controller.c"
    INCLUDE_DIRS "include"
    REQUIRES app_event_bus app_ui esp_timer log
)
