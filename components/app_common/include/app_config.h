#pragma once

#define APP_SCREEN_WIDTH                 400
#define APP_SCREEN_HEIGHT                300

#define APP_DISPLAY_MOSI_GPIO            12
#define APP_DISPLAY_SCLK_GPIO            11
#define APP_DISPLAY_DC_GPIO              5
#define APP_DISPLAY_CS_GPIO              40
#define APP_DISPLAY_RST_GPIO             41

#define APP_GPIO_KEY                     18
#define APP_GPIO_BOOT_KEY                0

#define APP_BUTTON_DEBOUNCE_MS           30
#define APP_BUTTON_SHORT_PRESS_MS        80
#define APP_BUTTON_DOUBLE_CLICK_MS       280
#define APP_BUTTON_LONG_PRESS_MS         500
#define APP_KEY_LONG_REPEAT_MS           180
#define APP_KEY_PROVISIONING_PRESS_MS    3000

#define APP_EVENT_QUEUE_LENGTH           32
#define APP_EVENT_POST_TIMEOUT_MS        10
#define APP_DISPLAY_LVGL_TICK_MS         5
#define APP_DISPLAY_LVGL_TASK_STACK      4096
#define APP_DISPLAY_LVGL_TASK_PRIORITY   4
#define APP_DISPLAY_LOCK_TIMEOUT_MS      2000

#define APP_NETWORK_AP_SSID_PREFIX       "PixelSoul-AP"
#define APP_NETWORK_AP_PASSWORD          "pixelsoul"
#define APP_NETWORK_AP_CHANNEL           6
#define APP_NETWORK_AP_MAX_CONN          4
#define APP_NETWORK_CONNECT_TIMEOUT_MS   15000
#define APP_NETWORK_RETRY_MAX            3
