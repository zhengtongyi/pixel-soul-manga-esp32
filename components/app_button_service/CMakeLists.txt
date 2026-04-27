idf_component_register(
    SRCS "app_button_service.c"
    INCLUDE_DIRS "include"
    REQUIRES app_config app_event_bus esp_timer espressif__button log
)
