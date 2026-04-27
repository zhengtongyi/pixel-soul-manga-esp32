#include "app_types.h"

const char *app_page_to_str(app_page_t page)
{
    switch (page) {
    case APP_PAGE_HOME:
        return "HOME";
    case APP_PAGE_CHAT:
        return "CHAT";
    case APP_PAGE_GAME:
        return "GAME";
    case APP_PAGE_INFO:
        return "INFO";
    default:
        return "UNKNOWN";
    }
}
