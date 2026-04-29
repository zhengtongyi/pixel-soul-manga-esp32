#include "app_network_service.h"
#include "app_network_storage.h"
#include "app_network_dns.h"
#include "app_network_portal.h"
#include "app_config.h"
#include "app_event_bus.h"

#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/ip_addr.h"

static const char *TAG = "net_service";

#define AP_IP_0      192
#define AP_IP_1      168
#define AP_IP_2      4
#define AP_IP_3      1
#define AP_NETMASK_0 255
#define AP_NETMASK_1 255
#define AP_NETMASK_2 255
#define AP_NETMASK_3 0

#define AP_STOP_DELAY_MS  10000

static const int CONNECTED_BIT = BIT0;
static const int FAIL_BIT      = BIT1;

/* ---- command queue types ---- */

typedef enum {
    APP_NETWORK_CMD_START = 0,
    APP_NETWORK_CMD_CONNECT,
    APP_NETWORK_CMD_START_PROVISIONING,
    APP_NETWORK_CMD_STOP_PROVISIONING,
    APP_NETWORK_CMD_RESET_CREDENTIALS,
    APP_NETWORK_CMD_STOP,
} app_network_cmd_type_t;

typedef struct {
    app_network_cmd_type_t type;
    char ssid[33];
    char password[65];
} app_network_cmd_t;

/* ---- static state ---- */

static bool                   s_initialized;
static bool                   s_ap_running;
static bool                   s_provisioning;
static bool                   s_connecting;
static esp_netif_t           *s_ap_netif;
static esp_netif_t           *s_sta_netif;
static EventGroupHandle_t     s_event_group;
static app_network_snapshot_t s_snapshot;
static esp_timer_handle_t     s_ap_stop_timer;
static QueueHandle_t          s_cmd_queue;
static TaskHandle_t           s_network_task;

/* ---- forward declarations ---- */

static void handle_start(void);
static bool handle_connect(const char *ssid, const char *password);
static void handle_start_provisioning(void);
static void handle_stop_provisioning(void);
static void handle_reset_credentials(void);
static void handle_stop(void);
static void network_service_task(void *arg);

/* ---- helpers ---- */

static void build_ap_ssid(char *buf, size_t len)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);

    snprintf(buf, len, "%s-%02X%02X",
             APP_NETWORK_AP_SSID_PREFIX, mac[4], mac[5]);
}

static void update_snapshot(void)
{
    app_network_snapshot_t *s = &s_snapshot;

    if (s->wifi_connected && s->has_ip) {
        s->status = APP_NETWORK_STATUS_CONNECTED;
    } else if (s_connecting) {
        s->status = APP_NETWORK_STATUS_CONNECTING;
    } else if (s_provisioning) {
        s->status = APP_NETWORK_STATUS_PROVISIONING;
    } else {
        s->status = APP_NETWORK_STATUS_DISCONNECTED;
    }

    app_event_t event = {
        .type = APP_EVENT_NETWORK_UPDATED,
    };
    app_event_bus_post(&event);
}

static esp_err_t connect_callback(const char *ssid, const char *password, void *ctx)
{
    (void)ctx;
    return app_network_service_connect(ssid, password);
}

/* ---- AP stop timer ---- */

static void ap_stop_timer_cb(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "delayed AP stop");

    app_network_portal_stop();
    app_network_dns_stop();

    if (s_ap_netif != NULL) {
        esp_netif_dhcps_stop(s_ap_netif);
        esp_netif_destroy(s_ap_netif);
        s_ap_netif = NULL;
    }

    esp_wifi_set_mode(WIFI_MODE_STA);

    s_ap_running = false;
    s_provisioning = false;
    s_snapshot.provisioning_active = false;
    s_snapshot.ap_ssid[0] = '\0';
    s_snapshot.ap_ip[0] = '\0';
    s_snapshot.portal_url[0] = '\0';
    update_snapshot();
}

static void schedule_ap_stop(void)
{
    if (s_ap_stop_timer != NULL) {
        esp_timer_stop(s_ap_stop_timer);
        esp_timer_start_once(s_ap_stop_timer, (uint64_t)AP_STOP_DELAY_MS * 1000);
    }
}

/* ---- WiFi / IP event handlers ---- */

static const char *wifi_disconnect_reason_to_msg(uint16_t reason)
{
    switch (reason) {
    case 2:  return "认证过期";
    case 3:  return "认证断开";
    case 4:  return "关联过期";
    case 5:  return "设备已满";
    case 15: return "密码错误";
    case 201: return "连接失败";
    case 202: return "认证失败";
    case 204: return "握手超时";
    case 205: return "未找到网络";
    default: return NULL;
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;

    if (event_id == WIFI_EVENT_AP_STACONNECTED) {
        wifi_event_ap_staconnected_t *ev = (wifi_event_ap_staconnected_t *)event_data;
        ESP_LOGI(TAG, "AP station connected: " MACSTR, MAC2STR(ev->mac));
    } else if (event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        ESP_LOGI(TAG, "AP station disconnected");
    } else if (event_id == WIFI_EVENT_STA_CONNECTED) {
        ESP_LOGI(TAG, "STA connected to AP");
        s_snapshot.wifi_connected = true;
        update_snapshot();
    } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)event_data;
        ESP_LOGI(TAG, "STA disconnected: reason=%d", ev->reason);
        s_snapshot.wifi_connected = false;
        s_snapshot.has_ip = false;
        s_snapshot.sta_ssid[0] = '\0';
        s_snapshot.sta_ip[0] = '\0';
        const char *reason_msg = wifi_disconnect_reason_to_msg(ev->reason);
        if (reason_msg != NULL) {
            snprintf(s_snapshot.reason, sizeof(s_snapshot.reason), "%s", reason_msg);
        } else {
            snprintf(s_snapshot.reason, sizeof(s_snapshot.reason), "未知错误 (%d)", ev->reason);
        }

        if (s_event_group != NULL) {
            xEventGroupSetBits(s_event_group, FAIL_BIT);
        }

        update_snapshot();
    }
}

static void ip_event_handler(void *arg, esp_event_base_t event_base,
                              int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;

    if (event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)event_data;
        snprintf(s_snapshot.sta_ip, sizeof(s_snapshot.sta_ip),
                 IPSTR, IP2STR(&ev->ip_info.ip));
        s_snapshot.has_ip = true;
        ESP_LOGI(TAG, "STA got IP: %s", s_snapshot.sta_ip);

        if (s_event_group != NULL) {
            xEventGroupSetBits(s_event_group, CONNECTED_BIT);
        }

        update_snapshot();
    }
}

/* ---- internal async handlers (run on network_service_task) ---- */

static void connect_sta_wifi(const char *ssid, const char *password)
{
    xEventGroupClearBits(s_event_group, CONNECTED_BIT | FAIL_BIT);

    wifi_config_t wifi_config = {0};
    strncpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid) - 1);
    if (password != NULL && strlen(password) > 0) {
        strncpy((char *)wifi_config.sta.password, password,
                sizeof(wifi_config.sta.password) - 1);
    }
    wifi_config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wifi_config.sta.failure_retry_cnt = 1;
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    /* ensure WiFi is started in the right mode */
    if (!s_ap_running) {
        esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "set STA mode failed: %s", esp_err_to_name(err));
        }
        err = esp_wifi_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "wifi start failed: %s", esp_err_to_name(err));
            s_snapshot.status = APP_NETWORK_STATUS_ERROR;
            snprintf(s_snapshot.reason, sizeof(s_snapshot.reason),
                     "start failed: %s", esp_err_to_name(err));
            s_connecting = false;
            update_snapshot();
            return;
        }
    }

    esp_err_t err = esp_wifi_disconnect();
    if (err != ESP_OK &&
        err != ESP_ERR_WIFI_NOT_STARTED &&
        err != ESP_ERR_WIFI_NOT_CONNECT) {
        ESP_LOGE(TAG, "disconnect failed: %s", esp_err_to_name(err));
    }

    err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set STA config failed: %s", esp_err_to_name(err));
        s_snapshot.status = APP_NETWORK_STATUS_ERROR;
        snprintf(s_snapshot.reason, sizeof(s_snapshot.reason),
                 "config failed: %s", esp_err_to_name(err));
        s_connecting = false;
        update_snapshot();
        return;
    }

    err = esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi connect failed: %s", esp_err_to_name(err));
        s_snapshot.status = APP_NETWORK_STATUS_ERROR;
        snprintf(s_snapshot.reason, sizeof(s_snapshot.reason),
                 "connect failed: %s", esp_err_to_name(err));
        s_connecting = false;
        update_snapshot();
        return;
    }

    EventBits_t bits = xEventGroupWaitBits(
        s_event_group, CONNECTED_BIT | FAIL_BIT,
        pdTRUE, pdFALSE, pdMS_TO_TICKS(APP_NETWORK_CONNECT_TIMEOUT_MS));

    if (bits & CONNECTED_BIT) {
        ESP_LOGI(TAG, "connected to %s, IP=%s", ssid, s_snapshot.sta_ip);
        strncpy(s_snapshot.sta_ssid, ssid, sizeof(s_snapshot.sta_ssid) - 1);
        s_connecting = false;
        app_network_storage_save_creds(ssid, password);
        app_network_portal_set_connected_info(ssid, s_snapshot.sta_ip);

        if (s_provisioning) {
            schedule_ap_stop();
        }

        update_snapshot();
        return;
    }

    ESP_LOGE(TAG, "connect to %s failed or timed out", ssid);
    s_connecting = false;

    if (s_snapshot.reason[0] == '\0') {
        snprintf(s_snapshot.reason, sizeof(s_snapshot.reason), "网络连接超时");
    }

    app_network_portal_set_connect_status("failed", s_snapshot.reason);

    s_snapshot.status = s_provisioning ? APP_NETWORK_STATUS_PROVISIONING
                                        : APP_NETWORK_STATUS_DISCONNECTED;
    update_snapshot();
}

static void handle_start(void)
{
    if (app_network_storage_has_creds()) {
        char ssid[33] = {0};
        char password[65] = {0};
        size_t ssid_len = sizeof(ssid);
        size_t password_len = sizeof(password);

        esp_err_t err = app_network_storage_load_creds(ssid, &ssid_len,
                                                        password, &password_len);
        if (err == ESP_OK && ssid_len > 0) {
            ESP_LOGI(TAG, "found saved credentials, auto-connecting to %s", ssid);

            if (handle_connect(ssid, password)) {
                return;
            }

            ESP_LOGW(TAG, "saved credentials failed, start provisioning");
        }
    }

    handle_start_provisioning();
}

static bool handle_connect(const char *ssid, const char *password)
{
    if (ssid == NULL || strlen(ssid) == 0) {
        return false;
    }

    ESP_LOGI(TAG, "connecting to %s", ssid);
    s_connecting = true;
    s_snapshot.status = APP_NETWORK_STATUS_CONNECTING;
    s_snapshot.reason[0] = '\0';
    strncpy(s_snapshot.sta_ssid, ssid, sizeof(s_snapshot.sta_ssid) - 1);
    update_snapshot();

    connect_sta_wifi(ssid, password);

    return s_snapshot.wifi_connected && s_snapshot.has_ip;
}

static void handle_start_provisioning(void)
{
    if (!s_initialized) {
        return;
    }

    if (s_provisioning) {
        return;
    }

    /* build AP SSID with MAC suffix */
    char ap_ssid[33] = {0};
    build_ap_ssid(ap_ssid, sizeof(ap_ssid));

    /* create AP netif */
    s_ap_netif = esp_netif_create_default_wifi_ap();
    if (s_ap_netif == NULL) {
        ESP_LOGE(TAG, "create AP netif failed");
        return;
    }

    /* static IP config */
    esp_netif_ip_info_t ip_info = {0};
    IP4_ADDR(&ip_info.ip, AP_IP_0, AP_IP_1, AP_IP_2, AP_IP_3);
    IP4_ADDR(&ip_info.gw, AP_IP_0, AP_IP_1, AP_IP_2, AP_IP_3);
    IP4_ADDR(&ip_info.netmask, AP_NETMASK_0, AP_NETMASK_1, AP_NETMASK_2, AP_NETMASK_3);

    esp_netif_dhcps_stop(s_ap_netif);
    esp_netif_set_ip_info(s_ap_netif, &ip_info);
    esp_netif_dhcps_start(s_ap_netif);

    /* AP config from app_config.h */
    wifi_config_t wifi_config = {
        .ap = {
            .ssid_len       = strlen(ap_ssid),
            .channel        = APP_NETWORK_AP_CHANNEL,
            .max_connection = APP_NETWORK_AP_MAX_CONN,
            .authmode       = WIFI_AUTH_WPA2_PSK,
        },
    };

    strlcpy((char *)wifi_config.ap.ssid, ap_ssid, sizeof(wifi_config.ap.ssid));
    strlcpy((char *)wifi_config.ap.password, APP_NETWORK_AP_PASSWORD,
            sizeof(wifi_config.ap.password));

    if (strlen(APP_NETWORK_AP_PASSWORD) == 0) {
        wifi_config.ap.authmode = WIFI_AUTH_OPEN;
    }

    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set APSTA mode failed: %s", esp_err_to_name(err));
        return;
    }

    err = esp_wifi_set_config(WIFI_IF_AP, &wifi_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set AP config failed: %s", esp_err_to_name(err));
        return;
    }

    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi start failed: %s", esp_err_to_name(err));
        return;
    }

    /* start captive portal services */
    uint8_t ap_ip[4] = {AP_IP_0, AP_IP_1, AP_IP_2, AP_IP_3};
    err = app_network_dns_start(ap_ip);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "DNS start failed: %s", esp_err_to_name(err));
        return;
    }

    err = app_network_portal_start(connect_callback, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "portal start failed: %s", esp_err_to_name(err));
        app_network_dns_stop();
        return;
    }

    s_ap_running = true;
    s_provisioning = true;
    s_snapshot.provisioning_active = true;
    strlcpy(s_snapshot.ap_ssid, ap_ssid, sizeof(s_snapshot.ap_ssid));
    snprintf(s_snapshot.ap_ip, sizeof(s_snapshot.ap_ip), "%d.%d.%d.%d",
             AP_IP_0, AP_IP_1, AP_IP_2, AP_IP_3);
    snprintf(s_snapshot.portal_url, sizeof(s_snapshot.portal_url),
             "http://%d.%d.%d.%d/", AP_IP_0, AP_IP_1, AP_IP_2, AP_IP_3);
    update_snapshot();

    ESP_LOGI(TAG, "provisioning AP started: %s", ap_ssid);
}

static void handle_stop_provisioning(void)
{
    if (!s_provisioning) {
        return;
    }

    if (s_ap_stop_timer != NULL) {
        esp_timer_stop(s_ap_stop_timer);
    }

    app_network_portal_stop();
    app_network_dns_stop();

    if (s_ap_netif != NULL) {
        esp_netif_dhcps_stop(s_ap_netif);
        esp_netif_destroy(s_ap_netif);
        s_ap_netif = NULL;
    }

    esp_wifi_set_mode(WIFI_MODE_STA);

    s_ap_running = false;
    s_provisioning = false;
    s_snapshot.provisioning_active = false;
    s_snapshot.ap_ssid[0] = '\0';
    s_snapshot.ap_ip[0] = '\0';
    s_snapshot.portal_url[0] = '\0';
    update_snapshot();

    ESP_LOGI(TAG, "provisioning stopped");
}

static void handle_reset_credentials(void)
{
    if (s_ap_stop_timer != NULL) {
        esp_timer_stop(s_ap_stop_timer);
    }

    if (s_provisioning) {
        handle_stop_provisioning();
    }

    esp_wifi_disconnect();
    app_network_storage_clear_creds();

    s_snapshot.wifi_connected = false;
    s_snapshot.has_ip = false;
    s_snapshot.sta_ssid[0] = '\0';
    s_snapshot.sta_ip[0] = '\0';
    s_snapshot.status = APP_NETWORK_STATUS_CONFIG_REQUIRED;
    s_snapshot.reason[0] = '\0';
    update_snapshot();

    ESP_LOGI(TAG, "credentials reset");
}

static void handle_stop(void)
{
    if (s_ap_stop_timer != NULL) {
        esp_timer_stop(s_ap_stop_timer);
    }

    app_network_portal_stop();
    app_network_dns_stop();

    if (s_ap_netif != NULL) {
        esp_netif_dhcps_stop(s_ap_netif);
        esp_netif_destroy(s_ap_netif);
        s_ap_netif = NULL;
    }

    esp_wifi_stop();
    s_ap_running = false;
    s_provisioning = false;
    s_connecting = false;
    s_snapshot.provisioning_active = false;
    s_snapshot.wifi_connected = false;
    s_snapshot.has_ip = false;
    s_snapshot.sta_ssid[0] = '\0';
    s_snapshot.sta_ip[0] = '\0';
    update_snapshot();

    ESP_LOGI(TAG, "stopped");
}

/* ---- network service task ---- */

static void network_service_task(void *arg)
{
    (void)arg;

    app_network_cmd_t cmd;

    while (true) {
        if (xQueueReceive(s_cmd_queue, &cmd, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        switch (cmd.type) {
        case APP_NETWORK_CMD_START:
            handle_start();
            break;

        case APP_NETWORK_CMD_CONNECT:
            handle_connect(cmd.ssid, cmd.password);
            break;

        case APP_NETWORK_CMD_START_PROVISIONING:
            handle_start_provisioning();
            break;

        case APP_NETWORK_CMD_STOP_PROVISIONING:
            handle_stop_provisioning();
            break;

        case APP_NETWORK_CMD_RESET_CREDENTIALS:
            handle_reset_credentials();
            break;

        case APP_NETWORK_CMD_STOP:
            handle_stop();
            break;

        default:
            break;
        }
    }
}

/* ---- public API ---- */

esp_err_t app_network_service_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    memset(&s_snapshot, 0, sizeof(s_snapshot));
    s_snapshot.status = APP_NETWORK_STATUS_INIT;

    esp_err_t err = app_network_storage_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "storage init failed: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_netif_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "netif init failed: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event loop create failed: %s", esp_err_to_name(err));
        return err;
    }

    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (s_sta_netif == NULL) {
        ESP_LOGE(TAG, "create default STA netif failed");
        return ESP_FAIL;
    }

    wifi_init_config_t wifi_config = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&wifi_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi init failed: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register wifi event handler failed: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &ip_event_handler, NULL, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register IP event handler failed: %s", esp_err_to_name(err));
        return err;
    }

    s_event_group = xEventGroupCreate();
    if (s_event_group == NULL) {
        ESP_LOGE(TAG, "create event group failed");
        return ESP_ERR_NO_MEM;
    }

    esp_timer_create_args_t timer_args = {
        .callback = ap_stop_timer_cb,
        .name = "ap_stop",
    };
    err = esp_timer_create(&timer_args, &s_ap_stop_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "create AP stop timer failed: %s", esp_err_to_name(err));
        return err;
    }

    s_cmd_queue = xQueueCreate(4, sizeof(app_network_cmd_t));
    if (s_cmd_queue == NULL) {
        ESP_LOGE(TAG, "create command queue failed");
        return ESP_ERR_NO_MEM;
    }

    s_initialized = true;
    ESP_LOGI(TAG, "initialized");
    return ESP_OK;
}

esp_err_t app_network_service_start_async(void)
{
    if (!s_initialized || s_cmd_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (s_network_task == NULL) {
        BaseType_t ok = xTaskCreate(
            network_service_task,
            "network_service",
            4096,
            NULL,
            5,
            &s_network_task
        );

        if (ok != pdPASS) {
            ESP_LOGE(TAG, "failed to create network task");
            return ESP_FAIL;
        }
    }

    app_network_cmd_t cmd = {
        .type = APP_NETWORK_CMD_START,
    };

    return xQueueSend(s_cmd_queue, &cmd, 0) == pdTRUE ? ESP_OK : ESP_FAIL;
}

void app_network_service_stop(void)
{
    if (s_cmd_queue == NULL) {
        return;
    }

    app_network_cmd_t cmd = {
        .type = APP_NETWORK_CMD_STOP,
    };

    xQueueSend(s_cmd_queue, &cmd, 0);
}

esp_err_t app_network_service_start_provisioning(void)
{
    if (s_cmd_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    app_network_cmd_t cmd = {
        .type = APP_NETWORK_CMD_START_PROVISIONING,
    };

    return xQueueSend(s_cmd_queue, &cmd, 0) == pdTRUE ? ESP_OK : ESP_FAIL;
}

esp_err_t app_network_service_stop_provisioning(void)
{
    if (s_cmd_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    app_network_cmd_t cmd = {
        .type = APP_NETWORK_CMD_STOP_PROVISIONING,
    };

    return xQueueSend(s_cmd_queue, &cmd, 0) == pdTRUE ? ESP_OK : ESP_FAIL;
}

esp_err_t app_network_service_reset_credentials(void)
{
    if (s_cmd_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    app_network_cmd_t cmd = {
        .type = APP_NETWORK_CMD_RESET_CREDENTIALS,
    };

    return xQueueSend(s_cmd_queue, &cmd, 0) == pdTRUE ? ESP_OK : ESP_FAIL;
}

esp_err_t app_network_service_connect(const char *ssid, const char *password)
{
    if (ssid == NULL || ssid[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_cmd_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    app_network_cmd_t cmd = {
        .type = APP_NETWORK_CMD_CONNECT,
    };

    strlcpy(cmd.ssid, ssid, sizeof(cmd.ssid));
    if (password != NULL) {
        strlcpy(cmd.password, password, sizeof(cmd.password));
    }

    return xQueueSend(s_cmd_queue, &cmd, 0) == pdTRUE ? ESP_OK : ESP_FAIL;
}

const app_network_snapshot_t *app_network_service_get_snapshot(void)
{
    return &s_snapshot;
}

bool app_network_service_is_connected(void)
{
    return s_snapshot.wifi_connected && s_snapshot.has_ip;
}
