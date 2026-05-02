#pragma once

#include "app_ui_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_HOME_PET_SLOT_MORNING = 0,
    APP_HOME_PET_SLOT_STUDY_AM,
    APP_HOME_PET_SLOT_LUNCH,
    APP_HOME_PET_SLOT_STUDY_PM,
    APP_HOME_PET_SLOT_DINNER,
    APP_HOME_PET_SLOT_FUN,
    APP_HOME_PET_SLOT_SLEEP,
    APP_HOME_PET_SLOT_UNKNOWN,
} app_home_pet_slot_t;

typedef struct {
    const char *date_text;
    const char *hour_text;
    const char *minute_text;
    const char *temp_text;
    const char *humidity_text;
    app_home_pet_slot_t pet_slot;
} app_home_view_model_t;

void app_home_page_render(lv_obj_t *parent, const app_home_view_model_t *view_model);
void app_home_page_reset_refs(void);
void app_home_page_update_pet(app_home_pet_slot_t slot);

#ifdef __cplusplus
}
#endif
