idf_component_register(
    SRCS
        "src/app_core.c"
        "src/app_event_bus.c"
        "src/app_model.c"
        "src/app_session_controller.c"
        "src/app_types.c"
        "src/app_ui/app_ui.c"
        "src/app_ui/app_ui_common.c"
        "src/app_ui/app_footer_bar.c"
        "src/app_ui/home/app_home_page.c"
        "src/app_ui/info/app_info_page.c"
        "src/app_ui/game/app_game_page.c"
        "src/app_ui/fonts/pixel_soul_cn_16.c"
        "src/app_ui/fonts/pixel_soul_cn_chat_16.c"
        "src/app_ui/fonts/pixel_soul_cn_20.c"
        "src/app_ui/fonts/pixel_soul_cn_24.c"
        "src/app_ui/fonts/pixel_soul_ai_icon_26.c"
        "src/app_ui/fonts/pixel_soul_home_icons_16.c"
        "src/app_ui/fonts/pixel_soul_home_icons_26.c"
        "src/app_ui/fonts/pixel_soul_info_icon_26.c"
        "src/app_ui/fonts/pixel_soul_num_40.c"
        "src/app_ui/fonts/pixel_soul_num_50.c"
        "src/app_ui/images/INFO_CAT.c"
        "src/app_ui/images/img_game_bg.c"
        "src/app_ui/images/img_game_muyu_hit.c"
        "src/app_ui/images/img_game_muyu_idle.c"
        "src/app_ui/images/img_home_pet_0_morning.c"
        "src/app_ui/images/img_home_pet_1_study_am.c"
        "src/app_ui/images/img_home_pet_2_lunch.c"
        "src/app_ui/images/img_home_pet_3_study_pm.c"
        "src/app_ui/images/img_home_pet_4_dinner.c"
        "src/app_ui/images/img_home_pet_5_fun.c"
        "src/app_ui/images/img_home_pet_6_sleep.c"
    INCLUDE_DIRS
        "include"
        "src"
        "src/app_ui"
        "src/app_ui/home"
        "src/app_ui/info"
        "src/app_ui/game"
    REQUIRES
        service
        display
        lvgl
        esp_common
        esp_timer
        freertos
        log
        lwip
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)

if(DEFINED TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED=${TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED})
endif()
