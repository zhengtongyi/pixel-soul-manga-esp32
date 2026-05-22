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

#define BSP_AUDIO_I2S_BCLK_IO            GPIO_NUM_9
#define BSP_AUDIO_I2S_WS_IO              GPIO_NUM_45
#define BSP_AUDIO_I2S_DOUT_IO            GPIO_NUM_8
#define BSP_AUDIO_I2S_DIN_IO             GPIO_NUM_10
#define BSP_AUDIO_I2S_MCLK_IO            GPIO_NUM_16
#define BSP_AUDIO_PA_EN_IO               GPIO_NUM_46
#define BSP_AUDIO_SAMPLE_RATE_HZ         16000
#define BSP_AUDIO_CHANNELS               1
#define BSP_AUDIO_BITS_PER_SAMPLE        16

#define BSP_SD_MOUNT_POINT               "/sdcard"
#define BSP_SD_CLK_GPIO                  GPIO_NUM_38
#define BSP_SD_CMD_GPIO                  GPIO_NUM_21
#define BSP_SD_D0_GPIO                   GPIO_NUM_39
#define BSP_SD_BUS_WIDTH                 1
#define BSP_SD_MAX_FILES                 5
#define BSP_SD_ALLOC_UNIT_SIZE           (16 * 1024)
