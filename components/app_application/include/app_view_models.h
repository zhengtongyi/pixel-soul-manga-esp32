#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_HOME_PET_SLOT_MORNING = 0,
    APP_HOME_PET_SLOT_STUDY_AM,
    APP_HOME_PET_SLOT_LUNCH,
    APP_HOME_PET_SLOT_STUDY_PM,
    APP_HOME_PET_SLOT_DINNER,
    APP_HOME_PET_SLOT_FUN,
    APP_HOME_PET_SLOT_SLEEP,
    APP_HOME_PET_SLOT_UNKNOWN,
} app_home_pet_slot_t;

typedef struct {
    char time_text[8];
    bool wifi_connected;
} app_status_model_t;

typedef struct {
    char date_text[16];
    char hour_text[4];
    char minute_text[4];
    char temp_text[16];
    char humidity_text[16];
    app_home_pet_slot_t pet_slot;
} app_home_model_t;

typedef struct {
    char wifi_text[40];
    char ip_text[16];
    char ai_text[24];
    char time_text[24];
    char mic_text[32];
    char sd_text[32];
} app_info_model_t;

typedef struct {
    uint16_t merit_count;
} app_game_model_t;

typedef enum {
    APP_AI_STATE_IDLE = 0,
    APP_AI_STATE_WAKE_PROMPT,
    APP_AI_STATE_LISTENING,
    APP_AI_STATE_THINKING,
    APP_AI_STATE_SPEAKING,
    APP_AI_STATE_ERROR,
} app_ai_state_t;

typedef enum {
    APP_AI_GATEWAY_UNKNOWN = 0,
    APP_AI_GATEWAY_CHECKING,
    APP_AI_GATEWAY_ONLINE,
    APP_AI_GATEWAY_OFFLINE,
} app_ai_gateway_status_t;

#define APP_AI_TEXT_MAX_LEN 256

typedef struct {
    app_ai_state_t state;
    app_ai_gateway_status_t gateway_status;
    bool active;
    char text[APP_AI_TEXT_MAX_LEN];
} app_ai_model_t;

typedef enum {
    APP_FOOTER_MODE_PAGE_HINTS = 0,
    APP_FOOTER_MODE_AI_STATUS,
    APP_FOOTER_MODE_AI_REPLY,
    APP_FOOTER_MODE_AI_ERROR,
} app_footer_mode_t;

#define APP_FOOTER_TEXT_MAX_LEN 256

typedef struct {
    app_footer_mode_t mode;
    char text[APP_FOOTER_TEXT_MAX_LEN];
} app_footer_model_t;

#ifdef __cplusplus
}
#endif
