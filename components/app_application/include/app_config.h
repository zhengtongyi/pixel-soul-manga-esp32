#pragma once

#define APP_EVENT_QUEUE_LENGTH           32
#define APP_EVENT_POST_TIMEOUT_MS        10

#ifndef APP_SESSION_ENABLED
#define APP_SESSION_ENABLED              1
#endif

#ifndef APP_SESSION_WEBSOCKET_URI
#define APP_SESSION_WEBSOCKET_URI        "ws://192.168.1.6:8769"
#endif

#ifndef APP_SESSION_CLIENT_ID
#define APP_SESSION_CLIENT_ID            "pixel_soul_manga_esp32"
#endif
