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

// I2C bus
#define APP_I2C_MASTER_PORT              0
#define APP_I2C_MASTER_SCL_GPIO          14
#define APP_I2C_MASTER_SDA_GPIO          13
#define APP_I2C_MASTER_FREQ_HZ           400000
#define APP_I2C_TIMEOUT_MS               1000

// SHTC3
#define APP_SHTC3_I2C_ADDR               0x70
#define APP_SHTC3_READ_INTERVAL_MS       3000
#define APP_SHTC3_TEMP_OFFSET_C          (-4.0f)

// PCF85063
#define APP_PCF85063_I2C_ADDR            0x51

// Time service
#define APP_TIME_TIMEZONE                "CST-8"
#define APP_TIME_SNTP_SERVER             "pool.ntp.org"
#define APP_TIME_VALID_MIN_YEAR          2024
#define APP_TIME_TICK_INTERVAL_MS        1000
#define APP_TIME_RTC_SYNC_THRESHOLD_SEC  2
#define APP_TIME_RTC_WRITE_MIN_INTERVAL_MS (10 * 60 * 1000)
