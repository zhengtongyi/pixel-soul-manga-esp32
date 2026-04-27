idf_component_register(
    SRCS "app_page_manager.c"
    INCLUDE_DIRS "include"
    REQUIRES app_event_bus app_types app_ui log
)
