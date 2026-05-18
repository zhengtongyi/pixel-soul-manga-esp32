#include "app_data_flow.h"

#include "app_nav_flow.h"
#include "app_page_manager.h"
#include "app_ui.h"
#include "ai_service.h"
#include "audio_service.h"
#include "network_service.h"
#include "sensor_service.h"
#include "sr_service.h"
#include "time_service.h"

#include <stdio.h>

static void copy_text(char *out, size_t out_size, const char *text, const char *fallback)
{
    if (out == NULL || out_size == 0) {
        return;
    }

    snprintf(out, out_size, "%s", (text != NULL && text[0] != '\0') ? text : fallback);
}

static bool network_ready(const network_snapshot_t *net)
{
    return net != NULL &&
           (net->status == NETWORK_STATUS_CONNECTED || (net->wifi_connected && net->has_ip)) &&
           net->has_ip;
}

static const char *info_ai_status_from_network(const network_snapshot_t *net)
{
    if (network_ready(net)) {
        return "Ready";
    }

    if (net != NULL &&
        (net->status == NETWORK_STATUS_PROVISIONING ||
         net->status == NETWORK_STATUS_CONFIG_REQUIRED ||
         net->provisioning_active)) {
        return "Setup Wi-Fi";
    }

    return "Offline";
}

static const char *info_ai_state_text(const ai_service_snapshot_t *ai,
                                      const network_snapshot_t *net)
{
    if (ai == NULL) {
        return info_ai_status_from_network(net);
    }

    switch (ai->state) {
    case AI_SERVICE_STATE_IDLE:
        return ai->active ? "Ready" : info_ai_status_from_network(net);
    case AI_SERVICE_STATE_LISTENING:
        return "Listening";
    case AI_SERVICE_STATE_THINKING:
        return "Thinking";
    case AI_SERVICE_STATE_SPEAKING:
        return "Speaking";
    case AI_SERVICE_STATE_ERROR:
        return "Error";
    default:
        return "Unknown";
    }
}

static const char *info_sr_state_text(const sr_service_snapshot_t *sr)
{
    if (sr == NULL) {
        return "N/A";
    }

    switch (sr->state) {
    case SR_SERVICE_STATE_DISABLED:
        return "Disabled";
    case SR_SERVICE_STATE_INIT:
        return "Init";
    case SR_SERVICE_STATE_LISTENING:
        return "Listening";
    case SR_SERVICE_STATE_WAKE_DETECTED:
        return "Wake";
    case SR_SERVICE_STATE_SPEECH_ACTIVE:
        return "Speech";
    case SR_SERVICE_STATE_PLAYBACK_GUARD:
        return "Guard";
    case SR_SERVICE_STATE_PAUSED:
        return "Paused";
    case SR_SERVICE_STATE_ERROR:
        return "Error";
    default:
        return "Unknown";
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
                           const sr_service_snapshot_t *sr,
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

    const char *owner = "None";
    if (audio->input_owner == AUDIO_INPUT_OWNER_SR) {
        owner = "SR";
    } else if (audio->input_owner == AUDIO_INPUT_OWNER_TEST) {
        owner = "Test";
    }

    if (audio->input_owner == AUDIO_INPUT_OWNER_NONE) {
        snprintf(out, out_size, "None");
        return;
    }

    uint32_t rms = audio->input_rms != 0 ? audio->input_rms :
        (sr != NULL ? sr->rms : 0);
    snprintf(out, out_size, "%s RMS%u", owner, (unsigned)rms);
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
    out->wifi_connected = network_ready(net);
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
                             const sensor_snapshot_t *sensor,
                             const time_snapshot_t *time,
                             const ai_service_snapshot_t *ai,
                             const sr_service_snapshot_t *sr,
                             const audio_snapshot_t *audio,
                             app_info_model_t *out)
{
    copy_text(out->wifi_text, sizeof(out->wifi_text), NULL, "Disconnected");
    copy_text(out->ip_text, sizeof(out->ip_text), NULL, "--.--.--.--");
    copy_text(out->ai_text, sizeof(out->ai_text), info_ai_state_text(ai, net), "Offline");
    copy_text(out->sr_text, sizeof(out->sr_text), info_sr_state_text(sr), "N/A");
    copy_text(out->time_text, sizeof(out->time_text), info_time_text(time), "N/A");
    copy_text(out->sensor_text, sizeof(out->sensor_text), NULL, "N/A");
    build_mic_text(audio, sr, out->mic_text, sizeof(out->mic_text));

    if (sensor != NULL) {
        if (sensor->valid) {
            copy_text(out->sensor_text, sizeof(out->sensor_text), sensor->env_text, "N/A");
        } else if (sensor->status == SENSOR_STATUS_ERROR) {
            copy_text(out->sensor_text, sizeof(out->sensor_text), NULL, "Error");
        }
    }

    if (net == NULL) {
        return;
    }

    if (network_ready(net)) {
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

static void project_service_snapshots(void)
{
    sensor_snapshot_t sensor;
    time_snapshot_t time;
    ai_service_snapshot_t ai;
    sr_service_snapshot_t sr;
    audio_snapshot_t audio;

    sensor_service_get_snapshot(&sensor);
    time_service_get_snapshot(&time);
    ai_service_get_snapshot(&ai);
    sr = sr_service_get_snapshot();
    audio_service_get_snapshot(&audio);
    const network_snapshot_t *network = network_service_get_snapshot();

    app_status_model_t status_model;
    app_home_model_t home_model;
    app_info_model_t info_model;

    build_status_model(&time, network, &status_model);
    build_home_model(&time, &sensor, &home_model);
    build_info_model(network, &sensor, &time, &ai, &sr, &audio, &info_model);

    app_ui_set_status_model(&status_model);
    app_ui_set_home_model(&home_model);
    app_ui_set_info_model(&info_model);
}

void app_data_flow_refresh_runtime_status(void)
{
    project_service_snapshots();
    if (app_page_manager_get_current_page() == APP_PAGE_INFO) {
        app_nav_flow_refresh_data_bound_page();
    }
}

void app_data_flow_load_initial_snapshots(void)
{
    /* AppCore flow 负责把 Service snapshot 投影为 UI model，UI 不直接依赖 Service 类型。 */
    project_service_snapshots();
}

void app_data_flow_handle_event(app_event_type_t type)
{
    switch (type) {
    case APP_EVENT_SENSOR_UPDATED:
        project_service_snapshots();
        app_nav_flow_refresh_data_bound_page();
        break;

    case APP_EVENT_TIME_UPDATED:
        project_service_snapshots();
        app_ui_refresh_status_bar(app_page_manager_get_current_page());
        app_nav_flow_refresh_data_bound_page();
        break;

    case APP_EVENT_NETWORK_UPDATED: {
        const network_snapshot_t *snap = network_service_get_snapshot();
        if (snap != NULL) {
            if (network_ready(snap)) {
                time_service_on_network_connected();
                time_service_refresh_snapshot();
            } else if (!snap->wifi_connected || !snap->has_ip) {
                time_service_on_network_disconnected();
            }
        }

        project_service_snapshots();
        app_ui_refresh_status_bar(app_page_manager_get_current_page());
        app_nav_flow_refresh_data_bound_page();
        break;
    }

    default:
        break;
    }
}
