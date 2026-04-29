#include "app_network_portal.h"
#include "app_network_portal_page.h"

#include <string.h>
#include <stdlib.h>
#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_wifi.h"

static const char *TAG = "net_portal";

#define URI_INDEX          "/"
#define URI_SCAN           "/scan"
#define URI_CONNECT        "/connect"
#define URI_DONE           "/done"
#define URI_STATUS         "/status"

#define PORTAL_ROOT_URL    "http://192.168.4.1/"

static httpd_handle_t         s_server;
static app_network_connect_fn s_on_connect;
static void                  *s_connect_ctx;
static char                   s_connected_ssid[33];
static char                   s_connected_ip[16];
static bool                   s_connected;
static char                   s_status_str[16];
static char                   s_status_msg[48];

static void set_connected_info(const char *ssid, const char *ip)
{
    if (ssid != NULL) {
        strncpy(s_connected_ssid, ssid, sizeof(s_connected_ssid) - 1);
    } else {
        s_connected_ssid[0] = '\0';
    }
    if (ip != NULL) {
        strncpy(s_connected_ip, ip, sizeof(s_connected_ip) - 1);
    } else {
        s_connected_ip[0] = '\0';
    }
    s_connected = (ssid != NULL && ssid[0] != '\0');
}

static void set_connect_status(const char *status, const char *message)
{
    if (status != NULL) {
        strncpy(s_status_str, status, sizeof(s_status_str) - 1);
    } else {
        s_status_str[0] = '\0';
    }
    if (message != NULL) {
        strncpy(s_status_msg, message, sizeof(s_status_msg) - 1);
    } else {
        s_status_msg[0] = '\0';
    }
}

static esp_err_t send_json(httpd_req_t *req, const char *json)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t send_redirect_to_root(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", PORTAL_ROOT_URL);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "text/plain");
    httpd_resp_send(req, "Redirecting", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

/* ---- captive portal probe handlers ---- */

static esp_err_t handle_captive_probe(httpd_req_t *req)
{
    return send_redirect_to_root(req);
}

static esp_err_t handle_catch_all(httpd_req_t *req)
{
    return send_redirect_to_root(req);
}

/* ---- page / API handlers ---- */

static esp_err_t handle_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_send(req, app_network_portal_index_html, app_network_portal_index_html_len);
    return ESP_OK;
}

static esp_err_t handle_scan(httpd_req_t *req)
{
    wifi_scan_config_t scan_config = {0};
    esp_err_t err = esp_wifi_scan_start(&scan_config, true);
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Scan failed");
        return ESP_FAIL;
    }

    uint16_t ap_num = 0;
    esp_wifi_scan_get_ap_num(&ap_num);
    if (ap_num == 0) {
        send_json(req, "{\"ap_list\":[]}");
        return ESP_OK;
    }

    wifi_ap_record_t *ap_records = malloc(sizeof(wifi_ap_record_t) * ap_num);
    if (ap_records == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Memory failed");
        return ESP_FAIL;
    }

    err = esp_wifi_scan_get_ap_records(&ap_num, ap_records);
    if (err != ESP_OK) {
        free(ap_records);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Get AP failed");
        return ESP_FAIL;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON *array = cJSON_CreateArray();
    if (root == NULL || array == NULL) {
        free(ap_records);
        cJSON_Delete(root);
        cJSON_Delete(array);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON failed");
        return ESP_FAIL;
    }

    for (uint16_t i = 0; i < ap_num; i++) {
        cJSON *ap = cJSON_CreateObject();
        if (ap == NULL) {
            continue;
        }
        cJSON_AddStringToObject(ap, "ssid", (const char *)ap_records[i].ssid);
        cJSON_AddNumberToObject(ap, "rssi", ap_records[i].rssi);
        cJSON_AddNumberToObject(ap, "auth", ap_records[i].authmode);
        cJSON_AddItemToArray(array, ap);
    }

    cJSON_AddItemToObject(root, "ap_list", array);
    char *json_str = cJSON_PrintUnformatted(root);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (json_str != NULL) {
        httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
    } else {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON failed");
    }

    free(ap_records);
    cJSON_Delete(root);
    free(json_str);
    return ESP_OK;
}

static esp_err_t handle_connect(httpd_req_t *req)
{
    char content[256] = {0};
    int ret = httpd_req_recv(req, content, sizeof(content) - 1);
    if (ret <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid request");
        return ESP_FAIL;
    }

    cJSON *root = cJSON_Parse(content);
    if (root == NULL) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    cJSON *ssid_json = cJSON_GetObjectItem(root, "ssid");
    cJSON *password_json = cJSON_GetObjectItem(root, "password");

    if (ssid_json == NULL || ssid_json->valuestring == NULL || strlen(ssid_json->valuestring) == 0) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing SSID");
        return ESP_FAIL;
    }

    char ssid[33] = {0};
    char password[65] = {0};
    strncpy(ssid, ssid_json->valuestring, sizeof(ssid) - 1);
    if (password_json != NULL && password_json->valuestring != NULL) {
        strncpy(password, password_json->valuestring, sizeof(password) - 1);
    }
    cJSON_Delete(root);

    ESP_LOGI(TAG, "connect request: ssid=%s", ssid);

    if (s_on_connect == NULL) {
        send_json(req, "{\"status\":\"error\",\"message\":\"not available\"}");
        return ESP_OK;
    }

    esp_err_t err = s_on_connect(ssid, password, s_connect_ctx);

    if (err == ESP_OK) {
        set_connect_status("connecting", NULL);
        send_json(req, "{\"status\":\"connecting\"}");
    } else {
        send_json(req, "{\"status\":\"error\",\"message\":\"connect request failed\"}");
    }

    return ESP_OK;
}

static esp_err_t handle_done(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_send(req, app_network_portal_success_html, app_network_portal_success_html_len);
    return ESP_OK;
}

static esp_err_t handle_status(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON failed");
        return ESP_FAIL;
    }

    if (s_connected) {
        cJSON_AddStringToObject(root, "status", "connected");
        cJSON_AddBoolToObject(root, "connected", true);
        cJSON_AddStringToObject(root, "ssid", s_connected_ssid);
        cJSON_AddStringToObject(root, "ip", s_connected_ip);
    } else if (s_status_str[0] != '\0') {
        cJSON_AddStringToObject(root, "status", s_status_str);
        cJSON_AddBoolToObject(root, "connected", false);
        cJSON_AddStringToObject(root, "ssid", "");
        cJSON_AddStringToObject(root, "ip", "");
        if (s_status_msg[0] != '\0') {
            cJSON_AddStringToObject(root, "message", s_status_msg);
        }
    } else {
        cJSON_AddStringToObject(root, "status", "idle");
        cJSON_AddBoolToObject(root, "connected", false);
        cJSON_AddStringToObject(root, "ssid", "");
        cJSON_AddStringToObject(root, "ip", "");
    }

    char *json_str = cJSON_PrintUnformatted(root);
    if (json_str != NULL) {
        httpd_resp_send(req, json_str, HTTPD_RESP_USE_STRLEN);
    } else {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON failed");
    }

    cJSON_Delete(root);
    free(json_str);
    return ESP_OK;
}

/* ---- URI registration ---- */

static esp_err_t register_uri_handler(httpd_handle_t server, const char *uri,
                                      httpd_method_t method, esp_err_t (*handler)(httpd_req_t *))
{
    httpd_uri_t uri_cfg = {
        .uri      = uri,
        .method   = method,
        .handler  = handler,
        .user_ctx = NULL,
    };
    esp_err_t err = httpd_register_uri_handler(server, &uri_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register URI %s failed: %s", uri, esp_err_to_name(err));
    }
    return err;
}

/* ---- public API ---- */

esp_err_t app_network_portal_start(app_network_connect_fn on_connect, void *ctx)
{
    if (s_server != NULL) {
        return ESP_OK;
    }

    s_on_connect = on_connect;
    s_connect_ctx = ctx;
    s_connected = false;
    s_connected_ssid[0] = '\0';
    s_connected_ip[0] = '\0';
    s_status_str[0] = '\0';
    s_status_msg[0] = '\0';

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_uri_handlers = 16;
    config.uri_match_fn = httpd_uri_match_wildcard;
    config.recv_wait_timeout = 10;
    config.send_wait_timeout = 10;

    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    /* page & API */
    register_uri_handler(s_server, URI_INDEX,   HTTP_GET,  handle_index);
    register_uri_handler(s_server, URI_SCAN,    HTTP_GET,  handle_scan);
    register_uri_handler(s_server, URI_CONNECT, HTTP_POST, handle_connect);
    register_uri_handler(s_server, URI_DONE,    HTTP_GET,  handle_done);
    register_uri_handler(s_server, URI_STATUS,  HTTP_GET,  handle_status);

    /* captive portal probes */
    register_uri_handler(s_server, "/generate_204",       HTTP_GET, handle_captive_probe);
    register_uri_handler(s_server, "/gen_204",            HTTP_GET, handle_captive_probe);
    register_uri_handler(s_server, "/hotspot-detect.html",HTTP_GET, handle_captive_probe);
    register_uri_handler(s_server, "/connecttest.txt",    HTTP_GET, handle_captive_probe);
    register_uri_handler(s_server, "/ncsi.txt",           HTTP_GET, handle_captive_probe);
    register_uri_handler(s_server, "/fwlink",             HTTP_GET, handle_captive_probe);
    register_uri_handler(s_server, "/redirect",           HTTP_GET, handle_captive_probe);
    register_uri_handler(s_server, "/*",                  HTTP_GET, handle_catch_all);

    ESP_LOGI(TAG, "portal started");
    return ESP_OK;
}

esp_err_t app_network_portal_stop(void)
{
    if (s_server == NULL) {
        return ESP_OK;
    }

    esp_err_t err = httpd_stop(s_server);
    if (err == ESP_OK) {
        s_server = NULL;
        s_on_connect = NULL;
        s_connect_ctx = NULL;
        ESP_LOGI(TAG, "portal stopped");
    }
    return err;
}

bool app_network_portal_is_running(void)
{
    return (s_server != NULL);
}

void app_network_portal_set_connected_info(const char *ssid, const char *ip)
{
    set_connected_info(ssid, ip);
    if (s_connected) {
        set_connect_status("connected", NULL);
    }
}

void app_network_portal_set_connect_status(const char *status, const char *message)
{
    set_connect_status(status, message);
}
