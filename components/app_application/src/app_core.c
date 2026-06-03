#include "app_core.h"

#ifndef TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED
#define TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED 0
#endif

#include "app_application.h"
#include "app_config.h"
#include "app_event_bus.h"
#include "app_model.h"
#include "app_ai_runtime.h"
#include "app_ui.h"
#include "audio_service.h"
#include "button_service.h"
#include "display_service.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "network_service.h"
#include "sd_service.h"
#include "sensor_service.h"
#if TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED
#include "session.h"
#include "sr_service.h"
#endif
#include "time_service.h"

#include <stdbool.h>
#include <stdio.h>

#define APP_GAME_MAX_MERIT 999
#define APP_AI_WAKE_PROMPT_TEXT "请说：你好，小智"
#define APP_AI_WAIT_NETWORK_TEXT "等待网络连接"
#define APP_AI_WAIT_SESSION_TEXT "WAIT SESSION"
#define APP_AI_CHECK_GATEWAY_TEXT "检查AI服务..."
#define APP_AI_GATEWAY_OFFLINE_TEXT "AI服务未连接"
#define APP_GATEWAY_PROBE_INTERVAL_MS 30000U
#define APP_CORE_IDLE_POLL_MS 100U
#define APP_KEY_INTERRUPT_SMOKE_INJECT_DELAY_MS 1000U
#define APP_KEY_INTERRUPT_SMOKE_TIMEOUT_MS      240000U

typedef struct {
    app_model_snapshot_t model;
    app_game_model_t game;
    app_ai_model_t ai;
    app_footer_model_t footer;
    app_page_t current_page;
} app_state_t;

static const char *TAG = "app_core";
static app_state_t s_app;
static bool s_ai_wake_prompt_pending;
static int64_t s_last_gateway_probe_ms;
#if TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED
static bool s_key_interrupt_smoke_started;
static bool s_key_interrupt_smoke_input_ready;
static bool s_key_interrupt_smoke_injected;
static bool s_key_interrupt_smoke_finished;
static int64_t s_key_interrupt_smoke_start_ms;
static int64_t s_key_interrupt_smoke_speaking_ms;
#endif

static void dispatch_event(const app_event_t *event);
static void request_gateway_probe(bool force);
static void handle_gateway_updated_event(void);
static void poll_key_interrupt_smoke(void);

static void post_app_event(app_event_type_t type)
{
    app_event_t event = {
        .type = type,
    };
    esp_err_t ret = app_event_bus_post(&event);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "post event failed: %s", esp_err_to_name(ret));
    }
}

static void on_app_ai_runtime_event(app_ai_runtime_event_t event, void *ctx)
{
    (void)ctx;

    switch (event) {
    case APP_AI_RUNTIME_EVENT_WAKE:
        post_app_event(APP_EVENT_SR_WAKE_WORD);
        break;
    case APP_AI_RUNTIME_EVENT_UPDATED:
        post_app_event(APP_EVENT_SESSION_UPDATED);
        break;
    case APP_AI_RUNTIME_EVENT_ERROR:
        post_app_event(APP_EVENT_SESSION_ERROR);
        break;
    case APP_AI_RUNTIME_EVENT_GATEWAY_UPDATED:
        post_app_event(APP_EVENT_GATEWAY_UPDATED);
        break;
    default:
        break;
    }
}

static void init_app_state(void)
{
    s_app.current_page = APP_PAGE_HOME;
    s_app.game.merit_count = 0;
    s_app.ai.state = APP_AI_STATE_IDLE;
    s_app.ai.gateway_status = APP_AI_GATEWAY_UNKNOWN;
    s_app.ai.active = false;
    s_app.ai.text[0] = '\0';
    s_app.footer.mode = APP_FOOTER_MODE_PAGE_HINTS;
    s_app.footer.text[0] = '\0';
}

static void refresh_service_model(void)
{
    app_model_build_from_services_with_ai(&s_app.ai, &s_app.model);
    app_ui_render_status(s_app.current_page, &s_app.model.status);
}

static void render_current_page(void)
{
    app_ui_render_frame(s_app.current_page,
                        &s_app.model.status,
                        &s_app.model.home,
                        &s_app.game,
                        &s_app.model.info,
                        &s_app.footer);
}

static void render_ai_state(void)
{
    refresh_service_model();

    if (s_app.current_page == APP_PAGE_INFO) {
        render_current_page();
        return;
    }

    app_ui_render_footer(s_app.current_page, &s_app.footer);
}

static void refresh_data_bound_page(void)
{
    if (s_app.current_page == APP_PAGE_HOME || s_app.current_page == APP_PAGE_INFO) {
        render_current_page();
    }
}

static void update_footer_from_ai(void)
{
    s_app.footer.text[0] = '\0';

    switch (s_app.ai.state) {
    case APP_AI_STATE_WAKE_PROMPT:
        s_app.footer.mode = APP_FOOTER_MODE_AI_STATUS;
        snprintf(s_app.footer.text,
                 sizeof(s_app.footer.text),
                 "%s",
                 s_app.ai.text[0] != '\0' ? s_app.ai.text : APP_AI_WAKE_PROMPT_TEXT);
        break;

    case APP_AI_STATE_LISTENING:
        s_app.footer.mode = APP_FOOTER_MODE_AI_STATUS;
        snprintf(s_app.footer.text,
                 sizeof(s_app.footer.text),
                 "%s",
                 s_app.ai.text[0] != '\0' ? s_app.ai.text : "LISTENING...");
        break;

    case APP_AI_STATE_THINKING:
        s_app.footer.mode = APP_FOOTER_MODE_AI_STATUS;
        snprintf(s_app.footer.text,
                 sizeof(s_app.footer.text),
                 "%s",
                 s_app.ai.text[0] != '\0' ? s_app.ai.text : "THINKING...");
        break;

    case APP_AI_STATE_SPEAKING:
        s_app.footer.mode = APP_FOOTER_MODE_AI_REPLY;
        snprintf(s_app.footer.text,
                 sizeof(s_app.footer.text),
                 "%s",
                 s_app.ai.text[0] != '\0' ? s_app.ai.text : "SPEAKING...");
        break;

    case APP_AI_STATE_ERROR:
        s_app.footer.mode = APP_FOOTER_MODE_AI_ERROR;
        snprintf(s_app.footer.text,
                 sizeof(s_app.footer.text),
                 "%s",
                 s_app.ai.text[0] != '\0' ? s_app.ai.text : "AI ERROR");
        break;

    case APP_AI_STATE_IDLE:
    default:
        s_app.footer.mode = APP_FOOTER_MODE_PAGE_HINTS;
        break;
    }
}

static void set_ai_error(const char *text)
{
    s_app.ai.state = APP_AI_STATE_ERROR;
    s_app.ai.gateway_status = app_ai_runtime_get_gateway_status();
    s_app.ai.active = false;
    snprintf(s_app.ai.text, sizeof(s_app.ai.text), "%s", text != NULL ? text : "AI ERROR");
    update_footer_from_ai();
    render_ai_state();
}

static void show_idle_ai_status(const char *text)
{
    s_app.ai.state = APP_AI_STATE_IDLE;
    s_app.ai.gateway_status = app_ai_runtime_get_gateway_status();
    s_app.ai.active = false;
    s_app.ai.text[0] = '\0';
    s_app.footer.mode = APP_FOOTER_MODE_AI_STATUS;
    snprintf(s_app.footer.text, sizeof(s_app.footer.text), "%s", text != NULL ? text : "");
    render_ai_state();
}

static void request_gateway_probe(bool force)
{
    if (!APP_SESSION_ENABLED) {
        return;
    }

    const network_snapshot_t *network = network_service_get_snapshot();
    if (!app_model_network_ready(network)) {
        return;
    }
    if (!force && app_ai_runtime_has_active_session()) {
        return;
    }

    app_ai_gateway_status_t status = app_ai_runtime_get_gateway_status();
    if (!force && status == APP_AI_GATEWAY_CHECKING) {
        return;
    }

    int64_t now_ms = esp_timer_get_time() / 1000;
    if (!force &&
        s_last_gateway_probe_ms > 0 &&
        now_ms - s_last_gateway_probe_ms < APP_GATEWAY_PROBE_INTERVAL_MS) {
        return;
    }

    esp_err_t ret = app_ai_runtime_probe_gateway_async();
    if (ret == ESP_OK) {
        s_last_gateway_probe_ms = now_ms;
    } else {
        ESP_LOGW(TAG, "gateway probe request failed: %s", esp_err_to_name(ret));
    }
}

static void show_ai_wake_prompt(void)
{
    if (!APP_SESSION_ENABLED) {
        set_ai_error("AI DISABLED");
        return;
    }

    const network_snapshot_t *network = network_service_get_snapshot();
    if (!app_model_network_ready(network)) {
        ESP_LOGW(TAG, "AI wake prompt ignored: network not ready");
        show_idle_ai_status(APP_AI_WAIT_NETWORK_TEXT);
        return;
    }

    app_ai_gateway_status_t gateway = app_ai_runtime_get_gateway_status();
    if (gateway != APP_AI_GATEWAY_ONLINE) {
        ESP_LOGW(TAG, "AI wake prompt waits for gateway: status=%d", gateway);
        s_ai_wake_prompt_pending = true;
        show_idle_ai_status(APP_AI_CHECK_GATEWAY_TEXT);
        request_gateway_probe(true);
        return;
    }

    if (!app_ai_runtime_is_active()) {
        esp_err_t ret = app_ai_runtime_activate();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "AI activate failed: %s", esp_err_to_name(ret));
            set_ai_error("AI ERROR");
            return;
        }
    }

    s_ai_wake_prompt_pending = false;
    show_idle_ai_status(APP_AI_WAKE_PROMPT_TEXT);
}

static void handle_session_updated_event(void)
{
    app_ai_runtime_get_ai_model(&s_app.ai);
    update_footer_from_ai();
    render_ai_state();
}

static void poll_ai_runtime(void)
{
    if (APP_SESSION_ENABLED && app_ai_runtime_poll()) {
        handle_session_updated_event();
    }
}

#if TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED
static void post_key_interrupt_smoke_click(void)
{
    app_event_t event = {
        .type = APP_EVENT_BUTTON,
        .timestamp_ms = esp_timer_get_time() / 1000,
        .payload.button = {
            .id = BUTTON_ID_KEY,
            .action = BUTTON_ACTION_SINGLE_CLICK,
        },
    };
    esp_err_t ret = app_event_bus_post(&event);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "TEST_APP_KEY_INTERRUPT post key failed: %s", esp_err_to_name(ret));
    }
}

static void key_interrupt_smoke_fail(const char *reason, esp_err_t error)
{
    if (s_key_interrupt_smoke_finished) {
        return;
    }
    s_key_interrupt_smoke_finished = true;
    ESP_LOGE(TAG,
             "TEST_APP_KEY_INTERRUPT FAIL reason=%s err=%s",
             reason != NULL ? reason : "unknown",
             esp_err_to_name(error));
}

static void poll_key_interrupt_smoke(void)
{
    if (!TEST_APP_KEY_INTERRUPT_SMOKE_ENABLED || s_key_interrupt_smoke_finished) {
        return;
    }

    const int64_t now_ms = esp_timer_get_time() / 1000;
    if (s_key_interrupt_smoke_start_ms == 0) {
        s_key_interrupt_smoke_start_ms = now_ms;
        ESP_LOGI(TAG, "TEST_APP_KEY_INTERRUPT START");
    }
    if (now_ms - s_key_interrupt_smoke_start_ms >
        (int64_t)APP_KEY_INTERRUPT_SMOKE_TIMEOUT_MS) {
        key_interrupt_smoke_fail("timeout", ESP_ERR_TIMEOUT);
        return;
    }

    const network_snapshot_t *network = network_service_get_snapshot();
    if (!app_model_network_ready(network)) {
        return;
    }
    if (app_ai_runtime_get_gateway_status() != APP_AI_GATEWAY_ONLINE) {
        request_gateway_probe(false);
        return;
    }
    if (!s_key_interrupt_smoke_started) {
        if (!app_ai_runtime_is_active()) {
            esp_err_t activate_ret = app_ai_runtime_activate();
            if (activate_ret != ESP_OK) {
                key_interrupt_smoke_fail("activate_failed", activate_ret);
                return;
            }
        }
        esp_err_t wake_ret = sr_service_test_feed_wake();
        if (wake_ret != ESP_OK) {
            key_interrupt_smoke_fail("wake_latch_failed", wake_ret);
            return;
        }
        ESP_LOGI(TAG, "TEST_APP_KEY_INTERRUPT WAKE_LATCHED");
        esp_err_t start_ret = app_ai_runtime_start();
        if (start_ret != ESP_OK) {
            key_interrupt_smoke_fail("session_start_failed", start_ret);
            return;
        }
        s_key_interrupt_smoke_started = true;
        ESP_LOGI(TAG, "TEST_APP_KEY_INTERRUPT SESSION_STARTED");
    }

    session_snapshot_t snap = session_get_snapshot();
    if (!s_key_interrupt_smoke_input_ready &&
        snap.session_active &&
        snap.state == SESSION_STATE_LISTENING &&
        snap.voice_input_open) {
        s_key_interrupt_smoke_input_ready = true;
        ESP_LOGI(TAG,
                 "TEST_APP_KEY_INTERRUPT INPUT_READY session=%s",
                 snap.session_id);
    }

    if (!s_key_interrupt_smoke_injected &&
        snap.state == SESSION_STATE_SPEAKING &&
        snap.output_context_active &&
        snap.input_text[0] != '\0') {
        if (s_key_interrupt_smoke_speaking_ms == 0) {
            s_key_interrupt_smoke_speaking_ms = now_ms;
            ESP_LOGI(TAG,
                     "TEST_APP_KEY_INTERRUPT SPEAKING turn=%s",
                     snap.active_turn_id);
            return;
        }
        if (now_ms - s_key_interrupt_smoke_speaking_ms >=
            (int64_t)APP_KEY_INTERRUPT_SMOKE_INJECT_DELAY_MS) {
            s_key_interrupt_smoke_injected = true;
            ESP_LOGI(TAG, "TEST_APP_KEY_INTERRUPT INJECT_KEY");
            post_key_interrupt_smoke_click();
        }
        return;
    }

    if (s_key_interrupt_smoke_injected &&
        snap.state == SESSION_STATE_LISTENING &&
        !snap.output_context_active) {
        s_key_interrupt_smoke_finished = true;
        ESP_LOGI(TAG, "TEST_APP_KEY_INTERRUPT PASS");
        (void)app_ai_runtime_stop();
    }
}
#else
static void poll_key_interrupt_smoke(void)
{
}
#endif

static void handle_session_error_event(void)
{
    set_ai_error("AI ERROR");
}

static void handle_sr_wake_word_event(void)
{
    if (!APP_SESSION_ENABLED) {
        set_ai_error("AI DISABLED");
        return;
    }

    const network_snapshot_t *network = network_service_get_snapshot();
    if (!app_model_network_ready(network)) {
        ESP_LOGW(TAG, "AI wake ignored: network not ready");
        show_idle_ai_status(APP_AI_WAIT_NETWORK_TEXT);
        return;
    }
    if (app_ai_runtime_get_gateway_status() != APP_AI_GATEWAY_ONLINE) {
        ESP_LOGW(TAG, "AI wake ignored: gateway not ready");
        show_idle_ai_status(APP_AI_CHECK_GATEWAY_TEXT);
        request_gateway_probe(true);
        return;
    }

    if (app_ai_runtime_has_active_session()) {
        ESP_LOGI(TAG, "AI wake ignored: session active");
        return;
    }

    ESP_LOGI(TAG, "SR wake: start AI session");
    show_idle_ai_status(APP_AI_WAIT_SESSION_TEXT);

    esp_err_t ret = app_ai_runtime_start();
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "AI session start failed: %s", esp_err_to_name(ret));
        set_ai_error("AI ERROR");
    }
}

static void go_to_page(app_page_t page)
{
    if (s_app.current_page != page) {
        ESP_LOGI(TAG, "page %s -> %s",
                 app_page_to_str(s_app.current_page),
                 app_page_to_str(page));
        s_app.current_page = page;
    }

    render_current_page();
}

static void go_to_next_page(void)
{
    switch (s_app.current_page) {
    case APP_PAGE_HOME:
        go_to_page(APP_PAGE_GAME);
        break;
    case APP_PAGE_GAME:
        go_to_page(APP_PAGE_INFO);
        break;
    case APP_PAGE_INFO:
    default:
        go_to_page(APP_PAGE_HOME);
        break;
    }
}

static void handle_game_button(button_action_t action)
{
    if (action != BUTTON_ACTION_SINGLE_CLICK &&
        action != BUTTON_ACTION_LONG_PRESS &&
        action != BUTTON_ACTION_LONG_HOLD) {
        ESP_LOGD(TAG, "ignore key action: %d", action);
        return;
    }

    if (s_app.current_page != APP_PAGE_GAME) {
        ESP_LOGI(TAG, "KEY action reserved for page: %s",
                 app_page_to_str(s_app.current_page));
        return;
    }

    if (s_app.game.merit_count < APP_GAME_MAX_MERIT) {
        s_app.game.merit_count++;
    }

    app_ui_update_game(&s_app.game);
    app_ui_show_game_hit_feedback();
    ESP_LOGI(TAG, "merit=%u", (unsigned)s_app.game.merit_count);
}

static bool key_action_can_interrupt(button_action_t action)
{
    return action == BUTTON_ACTION_PRESS_DOWN ||
           action == BUTTON_ACTION_SINGLE_CLICK ||
           action == BUTTON_ACTION_LONG_PRESS ||
           action == BUTTON_ACTION_LONG_HOLD;
}

static void handle_key_button(button_action_t action)
{
    bool ai_mode = app_ai_runtime_is_active() || app_ai_runtime_has_active_session();

    if (ai_mode) {
        if (key_action_can_interrupt(action)) {
            esp_err_t interrupt_ret = app_ai_runtime_interrupt_output();
            if (interrupt_ret == ESP_OK) {
                handle_session_updated_event();
                return;
            }
            if (interrupt_ret != ESP_ERR_INVALID_STATE) {
                ESP_LOGW(TAG,
                         "KEY turn terminate failed: %s",
                         esp_err_to_name(interrupt_ret));
                handle_session_updated_event();
                return;
            }
        }
        ESP_LOGI(TAG,
                 "KEY action ignored in AI mode: %s",
                 button_action_to_str(action));
        return;
    }

    if (action == BUTTON_ACTION_VERY_LONG_PRESS &&
        s_app.current_page == APP_PAGE_INFO) {
        ESP_LOGI(TAG, "Info KEY very long press: reset Wi-Fi and start provisioning");

        esp_err_t ret = network_service_reset_credentials();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "reset Wi-Fi credentials failed: %s", esp_err_to_name(ret));
        }

        ret = network_service_start_provisioning();
        if (ret != ESP_OK) {
            ESP_LOGW(TAG, "start provisioning failed: %s", esp_err_to_name(ret));
        }

        return;
    }

    if (action == BUTTON_ACTION_VERY_LONG_PRESS) {
        ESP_LOGD(TAG, "ignore very long key action on page: %s",
                 app_page_to_str(s_app.current_page));
        return;
    }

    handle_game_button(action);
}

static void handle_boot_button(button_action_t action)
{
    switch (action) {
    case BUTTON_ACTION_SINGLE_CLICK:
        go_to_next_page();
        break;

    case BUTTON_ACTION_DOUBLE_CLICK:
        go_to_page(APP_PAGE_HOME);
        break;

    case BUTTON_ACTION_LONG_PRESS: {
        bool ai_active = app_ai_runtime_is_active();
        bool session_active = app_ai_runtime_has_active_session();
        ESP_LOGI(TAG,
                 "BOOT long press: ai_active=%d session_active=%d",
                 ai_active ? 1 : 0,
                 session_active ? 1 : 0);
        if (ai_active || session_active) {
            ESP_LOGI(TAG, "BOOT long press: stop AI");
            s_ai_wake_prompt_pending = false;
            esp_err_t ret = app_ai_runtime_stop();
            if (ret != ESP_OK) {
                ESP_LOGW(TAG, "AI session stop failed: %s", esp_err_to_name(ret));
                set_ai_error("AI ERROR");
            }
        } else {
            ESP_LOGI(TAG, "BOOT long press: show wake prompt");
            show_ai_wake_prompt();
        }
        break;
    }

    default:
        ESP_LOGW(TAG, "unhandled BOOT action: %d", action);
        break;
    }
}

static void handle_button_event(const button_service_event_t *button)
{
    if (button == NULL) {
        return;
    }

    switch (button->id) {
    case BUTTON_ID_BOOT:
        handle_boot_button(button->action);
        break;

    case BUTTON_ID_KEY:
        handle_key_button(button->action);
        break;

    default:
        ESP_LOGW(TAG, "unknown button id: %d", button->id);
        break;
    }
}

static void handle_gateway_updated_event(void)
{
    app_ai_gateway_status_t status = app_ai_runtime_get_gateway_status();
    s_app.ai.gateway_status = status;

    if (s_ai_wake_prompt_pending) {
        if (status == APP_AI_GATEWAY_ONLINE) {
            s_ai_wake_prompt_pending = false;
            show_ai_wake_prompt();
            return;
        }
        if (status == APP_AI_GATEWAY_OFFLINE) {
            show_idle_ai_status(APP_AI_GATEWAY_OFFLINE_TEXT);
            return;
        }
        show_idle_ai_status(APP_AI_CHECK_GATEWAY_TEXT);
        return;
    }

    app_ai_runtime_get_ai_model(&s_app.ai);
    refresh_service_model();
    refresh_data_bound_page();
}

static void handle_network_updated_event(void)
{
    const network_snapshot_t *snap = network_service_get_snapshot();
    if (snap != NULL) {
        if (app_model_network_ready(snap)) {
            time_service_on_network_connected();
            time_service_refresh_snapshot();
            request_gateway_probe(false);
        } else if (!snap->wifi_connected || !snap->has_ip) {
            s_ai_wake_prompt_pending = false;
            time_service_on_network_disconnected();
        }
    }

    refresh_service_model();
    refresh_data_bound_page();
}

static void on_button_event(const button_service_event_t *button, void *ctx)
{
    (void)ctx;

    if (button == NULL) {
        return;
    }

    app_event_t event = {
        .type = APP_EVENT_BUTTON,
        .timestamp_ms = esp_timer_get_time() / 1000,
        .payload.button = *button,
    };

    esp_err_t ret = app_event_bus_post(&event);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "post button event failed: %s", esp_err_to_name(ret));
    }
}

static void on_sensor_updated(void *ctx)
{
    (void)ctx;
    post_app_event(APP_EVENT_SENSOR_UPDATED);
}

static void on_time_updated(void *ctx)
{
    (void)ctx;
    post_app_event(APP_EVENT_TIME_UPDATED);
}

static void on_network_updated(void *ctx)
{
    (void)ctx;
    post_app_event(APP_EVENT_NETWORK_UPDATED);
}

esp_err_t app_application_start(void)
{
    return app_core_start();
}

esp_err_t app_core_start(void)
{
    ESP_RETURN_ON_ERROR(app_event_bus_init(), TAG, "event bus init failed");
    ESP_RETURN_ON_ERROR(display_service_init(), TAG, "display service init failed");
    ESP_RETURN_ON_ERROR(app_ui_init(), TAG, "ui init failed");

    init_app_state();

    esp_err_t sensor_ret = sensor_service_init(on_sensor_updated, NULL);
    if (sensor_ret != ESP_OK) {
        ESP_LOGW(TAG, "sensor service init failed: %s", esp_err_to_name(sensor_ret));
    }

    esp_err_t time_ret = time_service_init(on_time_updated, NULL);
    if (time_ret != ESP_OK) {
        ESP_LOGW(TAG, "time service init failed: %s", esp_err_to_name(time_ret));
    }

    esp_err_t sd_ret = sd_service_init();
    if (sd_ret != ESP_OK) {
        ESP_LOGW(TAG, "SD service init failed: %s", esp_err_to_name(sd_ret));
    }

    ESP_RETURN_ON_ERROR(audio_service_init(), TAG, "audio service init failed");
    ESP_RETURN_ON_ERROR(network_service_init(on_network_updated, NULL), TAG, "network service init failed");
    ESP_RETURN_ON_ERROR(button_service_init(on_button_event, NULL), TAG, "button service init failed");

    if (APP_SESSION_ENABLED) {
        const app_ai_runtime_config_t runtime_config = {
            .client_id = APP_SESSION_CLIENT_ID,
            .websocket_uri = APP_SESSION_WEBSOCKET_URI,
            .event_cb = on_app_ai_runtime_event,
            .event_ctx = NULL,
        };
        esp_err_t runtime_ret = app_ai_runtime_init(&runtime_config);
        if (runtime_ret != ESP_OK) {
            ESP_LOGW(TAG, "AI runtime init failed: %s", esp_err_to_name(runtime_ret));
        }
    }

    refresh_service_model();
    render_current_page();

    if (sensor_ret == ESP_OK) {
        sensor_service_start();
    }

    if (time_ret == ESP_OK) {
        time_service_start();
    }

    esp_err_t net_err = network_service_start_async();
    if (net_err != ESP_OK) {
        ESP_LOGW(TAG, "network async start failed: %s", esp_err_to_name(net_err));
    }

    while (true) {
        app_event_t event;

        if (!app_event_bus_receive(&event, APP_CORE_IDLE_POLL_MS)) {
            poll_ai_runtime();
            poll_key_interrupt_smoke();
            request_gateway_probe(false);
            continue;
        }

        dispatch_event(&event);
        poll_ai_runtime();
        poll_key_interrupt_smoke();
    }

    return ESP_OK;
}

static void dispatch_event(const app_event_t *event)
{
    if (event == NULL) {
        return;
    }

    ESP_LOGD(TAG, "dispatch event: %s", app_event_type_to_str(event->type));

    switch (event->type) {
    case APP_EVENT_BUTTON:
        handle_button_event(&event->payload.button);
        break;

    case APP_EVENT_SENSOR_UPDATED:
    case APP_EVENT_TIME_UPDATED:
        refresh_service_model();
        refresh_data_bound_page();
        break;

    case APP_EVENT_NETWORK_UPDATED:
        handle_network_updated_event();
        break;

    case APP_EVENT_SR_WAKE_WORD:
        handle_sr_wake_word_event();
        break;

    case APP_EVENT_SESSION_UPDATED:
        handle_session_updated_event();
        break;

    case APP_EVENT_SESSION_ERROR:
        handle_session_error_event();
        break;

    case APP_EVENT_GATEWAY_UPDATED:
        handle_gateway_updated_event();
        break;

    default:
        ESP_LOGW(TAG, "unhandled event: %s", app_event_type_to_str(event->type));
        break;
    }
}
