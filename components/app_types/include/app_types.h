#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_PAGE_HOME = 0,
    APP_PAGE_CHAT,
    APP_PAGE_GAME,
    APP_PAGE_INFO,
} app_page_t;

const char *app_page_to_str(app_page_t page);

#ifdef __cplusplus
}
#endif
