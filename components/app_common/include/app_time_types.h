#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_TIME_SYNC_SOURCE_NONE = 0,
    APP_TIME_SYNC_SOURCE_RTC,
    APP_TIME_SYNC_SOURCE_SNTP,
} app_time_sync_source_t;

typedef struct {
    bool valid;

    app_time_sync_source_t sync_source;

    bool rtc_present;
    bool rtc_valid;
    bool sntp_synced;

    int year;
    int month;
    int day;
    int weekday;
    int hour;
    int minute;
    int second;

    int64_t updated_at_ms;
    int64_t last_sync_ms;

    char date_text[16];       // "THU 04/30" / "DATE N/A"
    char time_text[8];        // "20:35" / "--:--"
    char hour_text[4];        // "20" / "--"
    char minute_text[4];      // "35" / "--"
    char source_text[16];     // "SNTP" / "RTC" / "N/A"
} app_time_snapshot_t;

const char *app_time_sync_source_to_str(app_time_sync_source_t source);

#ifdef __cplusplus
}
#endif
