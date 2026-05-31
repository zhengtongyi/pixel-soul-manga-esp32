#pragma once

#include "bsp_config.h"

#define DISPLAY_SCREEN_WIDTH             400
#define DISPLAY_SCREEN_HEIGHT            300

#define DISPLAY_MOSI_GPIO                BSP_DISPLAY_MOSI_GPIO
#define DISPLAY_SCLK_GPIO                BSP_DISPLAY_SCLK_GPIO
#define DISPLAY_DC_GPIO                  BSP_DISPLAY_DC_GPIO
#define DISPLAY_CS_GPIO                  BSP_DISPLAY_CS_GPIO
#define DISPLAY_RST_GPIO                 BSP_DISPLAY_RST_GPIO

#define DISPLAY_LVGL_TICK_MS             5
#define DISPLAY_LVGL_TASK_STACK          4096
#define DISPLAY_LVGL_TASK_PRIORITY       4
#define DISPLAY_LOCK_TIMEOUT_MS          2000
#ifndef DISPLAY_UI_PERF_LOG_ENABLED
#define DISPLAY_UI_PERF_LOG_ENABLED      0
#endif
