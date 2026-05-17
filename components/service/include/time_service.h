#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TIME_SYNC_SOURCE_NONE = 0,
    TIME_SYNC_SOURCE_RTC,
    TIME_SYNC_SOURCE_SNTP,
} time_sync_source_t;

typedef struct {
    bool valid;

    time_sync_source_t sync_source;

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

    char date_text[16];
    char time_text[8];
    char hour_text[4];
    char minute_text[4];
    char source_text[16];
} time_snapshot_t;

typedef void (*time_service_update_cb_t)(void *ctx);

const char *time_sync_source_to_str(time_sync_source_t source);

esp_err_t time_service_init(time_service_update_cb_t update_cb, void *ctx);
esp_err_t time_service_start(void);

esp_err_t time_service_on_network_connected(void);
void time_service_on_network_disconnected(void);

void time_service_refresh_snapshot(void);
void time_service_get_snapshot(time_snapshot_t *out);
bool time_service_is_valid(void);

#ifdef __cplusplus
}
#endif
