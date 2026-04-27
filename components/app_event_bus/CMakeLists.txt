idf_component_register(
    SRCS "app_event_bus.c"
    INCLUDE_DIRS "include"
    REQUIRES app_config esp_timer freertos log
)
