#include "app_time_types.h"

const char *app_time_sync_source_to_str(app_time_sync_source_t source)
{
    switch (source) {
    case APP_TIME_SYNC_SOURCE_RTC:
        return "RTC";
    case APP_TIME_SYNC_SOURCE_SNTP:
        return "SNTP";
    case APP_TIME_SYNC_SOURCE_NONE:
    default:
        return "N/A";
    }
}
