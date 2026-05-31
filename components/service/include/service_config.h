#pragma once

#include "bsp_config.h"

#define SERVICE_GPIO_KEY                         BSP_BUTTON_KEY_GPIO
#define SERVICE_GPIO_BOOT_KEY                    BSP_BUTTON_BOOT_GPIO

#define SERVICE_BUTTON_SHORT_PRESS_MS            80
#define SERVICE_BUTTON_DOUBLE_CLICK_MS           200
#define SERVICE_BUTTON_LONG_PRESS_MS             500
#define SERVICE_KEY_LONG_PRESS_MS                200
#define SERVICE_KEY_LONG_REPEAT_MS               180
#define SERVICE_KEY_PROVISIONING_PRESS_MS        3000

#define SERVICE_NETWORK_AP_SSID_PREFIX           "PixelSoul-AP"
#define SERVICE_NETWORK_AP_PASSWORD              "pixelsoul"
#define SERVICE_NETWORK_AP_CHANNEL               6
#define SERVICE_NETWORK_AP_MAX_CONN              4
#define SERVICE_NETWORK_CONNECT_TIMEOUT_MS       15000

#define SERVICE_SENSOR_SHTC3_I2C_ADDR            0x70
#define SERVICE_SENSOR_SHTC3_TEMP_OFFSET_C       (-4.0f)
#define SERVICE_SHTC3_READ_INTERVAL_MS           3000

#define SERVICE_TIME_TIMEZONE                    "CST-8"
#define SERVICE_TIME_SNTP_SERVER                 "pool.ntp.org"
#define SERVICE_TIME_PCF85063_I2C_ADDR           0x51
#define SERVICE_TIME_VALID_MIN_YEAR              2024
#define SERVICE_TIME_TICK_INTERVAL_MS            1000
#define SERVICE_TIME_RTC_SYNC_THRESHOLD_SEC      2
#define SERVICE_TIME_RTC_WRITE_MIN_INTERVAL_MS   (10 * 60 * 1000)

#define SERVICE_AUDIO_ES8311_ADDR                0x18
#define SERVICE_AUDIO_ES7210_ADDR                0x40
