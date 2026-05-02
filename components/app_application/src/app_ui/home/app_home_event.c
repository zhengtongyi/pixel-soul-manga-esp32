#include "app_home_event.h"

#include "app_home_page.h"
#include "app_ui.h"

#include <stdbool.h>
#include <time.h>

static lv_timer_t *s_home_pet_timer;

static app_home_pet_slot_t home_pet_get_slot_by_time(const struct tm *tm_info)
{
    int minutes = tm_info->tm_hour * 60 + tm_info->tm_min;

    if (minutes >= 5 * 60 + 30 && minutes < 8 * 60 + 30) {
        return APP_HOME_PET_SLOT_MORNING;
    }

    if (minutes >= 8 * 60 + 30 && minutes < 11 * 60 + 30) {
        return APP_HOME_PET_SLOT_STUDY_AM;
    }

    if (minutes >= 11 * 60 + 30 && minutes < 13 * 60 + 30) {
        return APP_HOME_PET_SLOT_LUNCH;
    }

    if (minutes >= 13 * 60 + 30 && minutes < 17 * 60 + 30) {
        return APP_HOME_PET_SLOT_STUDY_PM;
    }

    if (minutes >= 17 * 60 + 30 && minutes < 19 * 60 + 30) {
        return APP_HOME_PET_SLOT_DINNER;
    }

    if (minutes >= 19 * 60 + 30 && minutes < 22 * 60) {
        return APP_HOME_PET_SLOT_FUN;
    }

    return APP_HOME_PET_SLOT_SLEEP;
}

static bool home_pet_get_current_slot(app_home_pet_slot_t *out_slot)
{
    const time_snapshot_t *time_snap = app_ui_get_time_snapshot();
    if (out_slot == NULL || time_snap == NULL || !time_snap->valid) {
        return false;
    }

    time_t now = 0;
    struct tm tm_info = {0};

    time(&now);
    localtime_r(&now, &tm_info);

    *out_slot = home_pet_get_slot_by_time(&tm_info);
    return true;
}

static void home_pet_timer_cb(lv_timer_t *timer)
{
    (void)timer;

    app_home_pet_slot_t slot = APP_HOME_PET_SLOT_UNKNOWN;
    if (home_pet_get_current_slot(&slot)) {
        app_home_page_update_pet(slot);
    }
}

static app_home_view_model_t home_build_view_model(void)
{
    const time_snapshot_t *time = app_ui_get_time_snapshot();
    const sensor_snapshot_t *sensor = app_ui_get_sensor_snapshot();

    app_home_view_model_t view_model = {
        .date_text = (time != NULL && time->valid) ? time->date_text : "DATE N/A",
        .hour_text = (time != NULL && time->valid) ? time->hour_text : "--",
        .minute_text = (time != NULL && time->valid) ? time->minute_text : "--",
        .temp_text = (sensor != NULL && sensor->valid) ? sensor->temp_text : "--.-C",
        .humidity_text = (sensor != NULL && sensor->valid) ? sensor->humidity_text : "--%",
        .pet_slot = APP_HOME_PET_SLOT_STUDY_AM,
    };

    app_home_pet_slot_t slot = APP_HOME_PET_SLOT_UNKNOWN;
    if (home_pet_get_current_slot(&slot)) {
        view_model.pet_slot = slot;
    }

    return view_model;
}

void app_ui_page_home_reset_refs(void)
{
    if (s_home_pet_timer != NULL) {
        lv_timer_del(s_home_pet_timer);
        s_home_pet_timer = NULL;
    }

    app_home_page_reset_refs();
}

void app_ui_page_home_render(lv_obj_t *parent)
{
    app_home_view_model_t view_model = home_build_view_model();
    app_home_page_render(parent, &view_model);
    s_home_pet_timer = lv_timer_create(home_pet_timer_cb, 60 * 1000, NULL);
}
