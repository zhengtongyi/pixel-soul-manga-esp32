#include "time_service.h"

#include "bsp_board.h"
#include "bsp_i2c.h"
#include "service_config.h"
#include "time/pcf85063.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static const char *TAG = "time_service";

static pcf85063_t s_rtc;
static time_snapshot_t s_snapshot;
static SemaphoreHandle_t s_lock;
static esp_timer_handle_t s_tick_timer;

static bool s_initialized;
static bool s_sntp_started;
static int s_last_post_minute = -1;
static int64_t s_last_rtc_write_ms;
static time_service_update_cb_t s_update_cb;
static void *s_update_ctx;

static bool system_time_valid(void)
{
    time_t now = time(NULL);
    struct tm tm_now = {0};

    localtime_r(&now, &tm_now);

    return (tm_now.tm_year + 1900) >= SERVICE_TIME_VALID_MIN_YEAR;
}

static void build_snapshot_from_system_time(time_sync_source_t source)
{
    time_t now = time(NULL);
    struct tm tm_now = {0};

    localtime_r(&now, &tm_now);

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    s_snapshot.valid = system_time_valid();
    s_snapshot.sync_source = source;
    s_snapshot.rtc_present = pcf85063_is_present(&s_rtc);
    s_snapshot.rtc_valid = s_snapshot.rtc_valid;
    s_snapshot.sntp_synced = source == TIME_SYNC_SOURCE_SNTP || s_snapshot.sntp_synced;

    s_snapshot.year = tm_now.tm_year + 1900;
    s_snapshot.month = tm_now.tm_mon + 1;
    s_snapshot.day = tm_now.tm_mday;
    s_snapshot.weekday = tm_now.tm_wday;
    s_snapshot.hour = tm_now.tm_hour;
    s_snapshot.minute = tm_now.tm_min;
    s_snapshot.second = tm_now.tm_sec;
    s_snapshot.updated_at_ms = esp_timer_get_time() / 1000;

    if (s_snapshot.valid) {
        static const char *weekdays[] = {
            "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"
        };

        snprintf(s_snapshot.date_text,
                 sizeof(s_snapshot.date_text),
                 "%s %02d/%02d",
                 weekdays[tm_now.tm_wday],
                 tm_now.tm_mon + 1,
                 tm_now.tm_mday);

        snprintf(s_snapshot.time_text,
                 sizeof(s_snapshot.time_text),
                 "%02d:%02d",
                 tm_now.tm_hour,
                 tm_now.tm_min);

        snprintf(s_snapshot.hour_text,
                 sizeof(s_snapshot.hour_text),
                 "%02d",
                 tm_now.tm_hour);

        snprintf(s_snapshot.minute_text,
                 sizeof(s_snapshot.minute_text),
                 "%02d",
                 tm_now.tm_min);

        snprintf(s_snapshot.source_text,
                 sizeof(s_snapshot.source_text),
                 "%s",
                 time_sync_source_to_str(s_snapshot.sync_source));
    } else {
        snprintf(s_snapshot.date_text, sizeof(s_snapshot.date_text), "DATE N/A");
        snprintf(s_snapshot.time_text, sizeof(s_snapshot.time_text), "--:--");
        snprintf(s_snapshot.hour_text, sizeof(s_snapshot.hour_text), "--");
        snprintf(s_snapshot.minute_text, sizeof(s_snapshot.minute_text), "--");
        snprintf(s_snapshot.source_text, sizeof(s_snapshot.source_text), "N/A");
    }

    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

static void notify_time_updated(void)
{
    if (s_update_cb != NULL) {
        s_update_cb(s_update_ctx);
    }
}

static void time_tick_cb(void *arg)
{
    (void)arg;

    time_t now = time(NULL);
    struct tm tm_now = {0};
    localtime_r(&now, &tm_now);

    time_sync_source_t source = TIME_SYNC_SOURCE_NONE;

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        source = s_snapshot.sync_source;
        xSemaphoreGive(s_lock);
    }

    build_snapshot_from_system_time(source);

    if (tm_now.tm_min != s_last_post_minute) {
        s_last_post_minute = tm_now.tm_min;
        notify_time_updated();
    }
}

static void try_restore_time_from_rtc(void)
{
    const bsp_board_config_t *board_config = bsp_board_get_config();
    i2c_master_bus_handle_t i2c_bus = NULL;

    esp_err_t ret = bsp_i2c_bus_init();
    if (ret == ESP_OK) {
        ret = bsp_i2c_bus_get(&i2c_bus);
    }
    if (ret != ESP_OK || board_config == NULL) {
        ESP_LOGW(TAG, "RTC bus unavailable: %s", esp_err_to_name(ret));
        build_snapshot_from_system_time(TIME_SYNC_SOURCE_NONE);
        return;
    }

    const pcf85063_config_t rtc_config = {
        .bus = i2c_bus,
        .device_address = board_config->pcf85063_addr,
        .scl_speed_hz = board_config->i2c_freq_hz,
        .timeout_ms = board_config->i2c_timeout_ms,
        .valid_min_year = board_config->time_valid_min_year,
    };

    ret = pcf85063_init(&s_rtc, &rtc_config);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "RTC unavailable: %s", esp_err_to_name(ret));
        build_snapshot_from_system_time(TIME_SYNC_SOURCE_NONE);
        return;
    }

    struct tm rtc_tm = {0};
    bool rtc_valid = false;

    ret = pcf85063_read_time(&s_rtc, &rtc_tm, &rtc_valid);
    if (ret != ESP_OK || !rtc_valid) {
        ESP_LOGW(TAG, "RTC time invalid: %s", esp_err_to_name(ret));

        if (s_lock != NULL) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_snapshot.rtc_present = true;
            s_snapshot.rtc_valid = false;
            xSemaphoreGive(s_lock);
        }

        build_snapshot_from_system_time(TIME_SYNC_SOURCE_NONE);
        return;
    }

    time_t rtc_time = mktime(&rtc_tm);

    struct timeval tv = {
        .tv_sec = rtc_time,
        .tv_usec = 0,
    };

    settimeofday(&tv, NULL);

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_snapshot.rtc_present = true;
        s_snapshot.rtc_valid = true;
        s_snapshot.last_sync_ms = esp_timer_get_time() / 1000;
        xSemaphoreGive(s_lock);
    }

    build_snapshot_from_system_time(TIME_SYNC_SOURCE_RTC);
    notify_time_updated();

    ESP_LOGI(TAG, "system time restored from RTC");
}

static void sync_rtc_if_needed(void)
{
    if (!pcf85063_is_present(&s_rtc)) {
        return;
    }

    int64_t now_ms = esp_timer_get_time() / 1000;

    if (s_last_rtc_write_ms > 0 &&
        now_ms - s_last_rtc_write_ms < SERVICE_TIME_RTC_WRITE_MIN_INTERVAL_MS) {
        return;
    }

    time_t sys_now = time(NULL);
    struct tm sys_tm = {0};
    localtime_r(&sys_now, &sys_tm);

    struct tm rtc_tm = {0};
    bool rtc_valid = false;

    esp_err_t ret = pcf85063_read_time(&s_rtc, &rtc_tm, &rtc_valid);
    if (ret != ESP_OK || !rtc_valid) {
        ESP_LOGI(TAG, "RTC invalid, write SNTP time back");
        pcf85063_write_time(&s_rtc, &sys_tm);
        s_last_rtc_write_ms = now_ms;
        return;
    }

    time_t rtc_now = mktime(&rtc_tm);
    double diff_sec = difftime(sys_now, rtc_now);

    if (diff_sec < 0) {
        diff_sec = -diff_sec;
    }

    if (diff_sec > SERVICE_TIME_RTC_SYNC_THRESHOLD_SEC) {
        ESP_LOGI(TAG, "RTC drift %.0fs, write back", diff_sec);
        pcf85063_write_time(&s_rtc, &sys_tm);
        s_last_rtc_write_ms = now_ms;
    }
}

static void sntp_sync_cb(struct timeval *tv)
{
    (void)tv;

    ESP_LOGI(TAG, "SNTP sync completed");

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_snapshot.sntp_synced = true;
        s_snapshot.last_sync_ms = esp_timer_get_time() / 1000;
        xSemaphoreGive(s_lock);
    }

    build_snapshot_from_system_time(TIME_SYNC_SOURCE_SNTP);
    sync_rtc_if_needed();
    notify_time_updated();
}

esp_err_t time_service_init(time_service_update_cb_t update_cb, void *ctx)
{
    s_update_cb = update_cb;
    s_update_ctx = ctx;

    if (s_initialized) {
        return ESP_OK;
    }

    memset(&s_snapshot, 0, sizeof(s_snapshot));

    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    setenv("TZ", SERVICE_TIME_TIMEZONE, 1);
    tzset();

    try_restore_time_from_rtc();

    s_initialized = true;
    ESP_LOGI(TAG, "time service init ok");

    return ESP_OK;
}

esp_err_t time_service_start(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (s_tick_timer != NULL) {
        return ESP_OK;
    }

    esp_timer_create_args_t args = {
        .callback = time_tick_cb,
        .name = "time_tick",
    };

    esp_err_t ret = esp_timer_create(&args, &s_tick_timer);
    if (ret != ESP_OK) {
        return ret;
    }

    return esp_timer_start_periodic(s_tick_timer,
                                    SERVICE_TIME_TICK_INTERVAL_MS * 1000);
}

esp_err_t time_service_on_network_connected(void)
{
    esp_err_t ret;

    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (s_sntp_started) {
        /* Wi-Fi 重连后主动 restart SNTP，请求尽快重新同步时间。 */
        ret = esp_netif_sntp_start();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "SNTP restart failed: %s", esp_err_to_name(ret));
            return ret;
        }
        ESP_LOGI(TAG, "SNTP restart requested");
        return ESP_OK;
    }

    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG(SERVICE_TIME_SNTP_SERVER);
    config.sync_cb = sntp_sync_cb;

    ret = esp_netif_sntp_init(&config);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "SNTP init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    s_sntp_started = true;

    ESP_LOGI(TAG, "SNTP started, server=%s", SERVICE_TIME_SNTP_SERVER);
    return ESP_OK;
}

void time_service_on_network_disconnected(void)
{
    // do not clear system time, do not read RTC, do not deinit SNTP
}

void time_service_refresh_snapshot(void)
{
    time_sync_source_t source = TIME_SYNC_SOURCE_NONE;

    if (!s_initialized) {
        return;
    }

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        source = s_snapshot.sync_source;
        xSemaphoreGive(s_lock);
    }

    build_snapshot_from_system_time(source);
}

void time_service_get_snapshot(time_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    *out = s_snapshot;

    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

bool time_service_is_valid(void)
{
    bool valid;

    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    valid = s_snapshot.valid;

    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }

    return valid;
}
