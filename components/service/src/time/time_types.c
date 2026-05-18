#include "time_service.h"

const char *time_sync_source_to_str(time_sync_source_t source)
{
    switch (source) {
    case TIME_SYNC_SOURCE_RTC:
        return "RTC";
    case TIME_SYNC_SOURCE_SNTP:
        return "SNTP";
    case TIME_SYNC_SOURCE_NONE:
    default:
        return "N/A";
    }
}
