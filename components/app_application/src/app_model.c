#include "app_model.h"

#include "audio_service.h"
#include "sd_service.h"
#include "sensor_service.h"
#include "time_service.h"

#include <stdio.h>

static void copy_text(char *out, size_t out_size, const char *text, const char *fallback)
{
    if (out == NULL || out_size == 0) {
        return;
    }

    snprintf(out, out_size, "%s", (text != NULL && text[0] != '\0') ? text : fallback);
}

bool app_model_network_ready(const network_snapshot_t *net)
{
    return net != NULL &&
           (net->status == NETWORK_STATUS_CONNECTED || (net->wifi_connected && net->has_ip)) &&
           net->has_ip;
}

static const char *info_ai_status_from_app_ai(const network_snapshot_t *net, const app_ai_model_t *ai)
{
    if (!app_model_network_ready(net)) {
        return "Net Offline";
    }

    if (ai == NULL) {
        return "Ready";
    }

    switch (ai->state) {
    case APP_AI_STATE_WAKE_PROMPT:
        return "Wake Prompt";
    case APP_AI_STATE_LISTENING:
        return "Listening";
    case APP_AI_STATE_THINKING:
        return "Thinking";
    case APP_AI_STATE_SPEAKING:
        return "Speaking";
    case APP_AI_STATE_ERROR:
        return "Error";
    case APP_AI_STATE_IDLE:
    default:
        break;
    }

    switch (ai->gateway_status) {
    case APP_AI_GATEWAY_CHECKING:
        return "Checking";
    case APP_AI_GATEWAY_ONLINE:
        return "Gateway Online";
    case APP_AI_GATEWAY_OFFLINE:
        return "Gateway Offline";
    case APP_AI_GATEWAY_UNKNOWN:
    default:
        return "Ready";
    }
}

static const char *info_time_text(const time_snapshot_t *time)
{
    if (time == NULL) {
        return "N/A";
    }
    if (time->valid) {
        return time->source_text[0] != '\0' ? time->source_text : "Valid";
    }
    if (time->rtc_present) {
        return "RTC";
    }
    return "No RTC";
}

static void build_mic_text(const audio_snapshot_t *audio,
                           char *out,
                           size_t out_size)
{
    if (out == NULL || out_size == 0) {
        return;
    }

    if (audio == NULL) {
        copy_text(out, out_size, NULL, "N/A");
        return;
    }

    if (!audio->input_active) {
        snprintf(out, out_size, "Off");
        return;
    }

    snprintf(out, out_size, "RMS%u", (unsigned)audio->input_rms);
}

static app_home_pet_slot_t home_pet_slot_from_time(const time_snapshot_t *time)
{
    if (time == NULL || !time->valid) {
        return APP_HOME_PET_SLOT_STUDY_AM;
    }

    const int minutes = time->hour * 60 + time->minute;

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

static void build_status_model(const time_snapshot_t *time,
                               const network_snapshot_t *net,
                               app_status_model_t *out)
{
    copy_text(out->time_text,
              sizeof(out->time_text),
              (time != NULL && time->valid) ? time->time_text : NULL,
              "--:--");
    out->wifi_connected = app_model_network_ready(net);
}

static void build_home_model(const time_snapshot_t *time,
                             const sensor_snapshot_t *sensor,
                             app_home_model_t *out)
{
    copy_text(out->date_text,
              sizeof(out->date_text),
              (time != NULL && time->valid) ? time->date_text : NULL,
              "DATE N/A");
    copy_text(out->hour_text,
              sizeof(out->hour_text),
              (time != NULL && time->valid) ? time->hour_text : NULL,
              "--");
    copy_text(out->minute_text,
              sizeof(out->minute_text),
              (time != NULL && time->valid) ? time->minute_text : NULL,
              "--");
    copy_text(out->temp_text,
              sizeof(out->temp_text),
              (sensor != NULL && sensor->valid) ? sensor->temp_text : NULL,
              "--.-C");
    copy_text(out->humidity_text,
              sizeof(out->humidity_text),
              (sensor != NULL && sensor->valid) ? sensor->humidity_text : NULL,
              "--%");
    out->pet_slot = home_pet_slot_from_time(time);
}

static void build_info_model(const network_snapshot_t *net,
                             const sd_service_snapshot_t *sd,
                             const time_snapshot_t *time,
                             const audio_snapshot_t *audio,
                             const app_ai_model_t *ai,
                             app_info_model_t *out)
{
    copy_text(out->wifi_text, sizeof(out->wifi_text), NULL, "Disconnected");
    copy_text(out->ip_text, sizeof(out->ip_text), NULL, "--.--.--.--");
    copy_text(out->ai_text, sizeof(out->ai_text), info_ai_status_from_app_ai(net, ai), "Offline");
    copy_text(out->time_text, sizeof(out->time_text), info_time_text(time), "N/A");
    copy_text(out->sd_text,
              sizeof(out->sd_text),
              (sd != NULL) ? sd->status_text : NULL,
              "N/A");
    build_mic_text(audio, out->mic_text, sizeof(out->mic_text));

    if (net == NULL) {
        return;
    }

    if (app_model_network_ready(net)) {
        copy_text(out->wifi_text,
                  sizeof(out->wifi_text),
                  net->sta_ssid[0] ? net->sta_ssid : NULL,
                  "Connected");
        copy_text(out->ip_text,
                  sizeof(out->ip_text),
                  net->sta_ip[0] ? net->sta_ip : NULL,
                  "--.--.--.--");
    } else if (net->status == NETWORK_STATUS_CONNECTING) {
        copy_text(out->wifi_text, sizeof(out->wifi_text), NULL, "Connecting...");
    } else if (net->status == NETWORK_STATUS_PROVISIONING || net->provisioning_active) {
        copy_text(out->wifi_text,
                  sizeof(out->wifi_text),
                  net->ap_ssid[0] ? net->ap_ssid : NULL,
                  "PixelSoul-AP");
        copy_text(out->ip_text,
                  sizeof(out->ip_text),
                  net->ap_ip[0] ? net->ap_ip : NULL,
                  "192.168.4.1");
    }
}

void app_model_build_from_services_with_ai(const app_ai_model_t *ai, app_model_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }

    sensor_snapshot_t sensor;
    time_snapshot_t time;
    audio_snapshot_t audio;
    sd_service_snapshot_t sd;

    sensor_service_get_snapshot(&sensor);
    time_service_get_snapshot(&time);
    audio_service_get_snapshot(&audio);
    sd_service_get_snapshot(&sd);
    const network_snapshot_t *network = network_service_get_snapshot();

    build_status_model(&time, network, &out->status);
    build_home_model(&time, &sensor, &out->home);
    build_info_model(network, &sd, &time, &audio, ai, &out->info);
}

void app_model_build_from_services(app_model_snapshot_t *out)
{
    app_model_build_from_services_with_ai(NULL, out);
}
