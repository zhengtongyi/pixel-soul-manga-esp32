idf_component_register(
    SRCS
        "src/app_ui.c"
        "src/app_ui_common.c"
        "src/app_ui_page_home.c"
        "src/app_ui_page_game.c"
        "src/app_ui_page_info.c"
        "src/app_footer_bar.c"
        "fonts/pixel_soul_cn_16.c"
        "fonts/pixel_soul_cn_20.c"
        "fonts/pixel_soul_cn_24.c"
        "fonts/pixel_soul_ai_icon_26.c"
        "fonts/pixel_soul_home_icons_16.c"
        "fonts/pixel_soul_home_icons_26.c"
        "fonts/pixel_soul_info_icon_26.c"
        "fonts/pixel_soul_num_40.c"
        "fonts/pixel_soul_num_50.c"
        "images/INFO_CAT.c"
        "images/img_game_bg.c"
        "images/img_game_muyu_hit.c"
        "images/img_game_muyu_idle.c"
        "images/img_home_pet_0_morning.c"
        "images/img_home_pet_1_study_am.c"
        "images/img_home_pet_2_lunch.c"
        "images/img_home_pet_3_study_pm.c"
        "images/img_home_pet_4_dinner.c"
        "images/img_home_pet_5_fun.c"
        "images/img_home_pet_6_sleep.c"
    INCLUDE_DIRS "include"
    REQUIRES app_config app_display_service app_types lvgl log
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
