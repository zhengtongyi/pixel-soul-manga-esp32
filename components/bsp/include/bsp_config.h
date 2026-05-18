#pragma once

#include "driver/gpio.h"

#define BSP_I2C_MASTER_PORT              0
#define BSP_I2C_MASTER_SCL_GPIO          14
#define BSP_I2C_MASTER_SDA_GPIO          13
#define BSP_I2C_MASTER_FREQ_HZ           400000
#define BSP_I2C_TIMEOUT_MS               1000

#define BSP_BUTTON_KEY_GPIO              GPIO_NUM_18
#define BSP_BUTTON_BOOT_GPIO             GPIO_NUM_0

#define BSP_DISPLAY_MOSI_GPIO            GPIO_NUM_12
#define BSP_DISPLAY_SCLK_GPIO            GPIO_NUM_11
#define BSP_DISPLAY_DC_GPIO              GPIO_NUM_5
#define BSP_DISPLAY_CS_GPIO              GPIO_NUM_40
#define BSP_DISPLAY_RST_GPIO             GPIO_NUM_41

#define BSP_SHTC3_I2C_ADDR               0x70
#define BSP_SHTC3_TEMP_OFFSET_C          (-4.0f)

#define BSP_PCF85063_I2C_ADDR            0x51
#define BSP_TIME_VALID_MIN_YEAR          2024

#define BSP_AUDIO_I2S_BCLK_IO            GPIO_NUM_9
#define BSP_AUDIO_I2S_WS_IO              GPIO_NUM_45
#define BSP_AUDIO_I2S_DOUT_IO            GPIO_NUM_8
#define BSP_AUDIO_I2S_DIN_IO             GPIO_NUM_10
#define BSP_AUDIO_I2S_MCLK_IO            GPIO_NUM_16
#define BSP_AUDIO_PA_EN_IO               GPIO_NUM_46
#define BSP_AUDIO_ES8311_ADDR            0x18
#define BSP_AUDIO_ES7210_ADDR            0x40
#define BSP_AUDIO_SAMPLE_RATE_HZ         16000
#define BSP_AUDIO_CHANNELS               1
#define BSP_AUDIO_BITS_PER_SAMPLE        16
