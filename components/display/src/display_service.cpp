#include "display_service.h"

#include "display_config.h"
#include "display_bsp.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl_bsp.h"

namespace {

const char *TAG = "display_service";
DisplayPort *s_display = nullptr;
bool s_display_inited = false;
#if DISPLAY_UI_PERF_LOG_ENABLED
uint32_t s_flush_chunks = 0;
uint32_t s_rlcd_tx_count = 0;
#endif

void display_lvgl_flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *px_map)
{
    if (s_display == nullptr) {
        ESP_LOGE(TAG, "display not ready in flush callback");
        lv_display_flush_ready(display);
        return;
    }

#if DISPLAY_UI_PERF_LOG_ENABLED
    ++s_flush_chunks;
#endif

    uint16_t *buffer = reinterpret_cast<uint16_t *>(px_map);
    for (int y = area->y1; y <= area->y2; ++y) {
        for (int x = area->x1; x <= area->x2; ++x) {
            const uint8_t color = (*buffer < 0x7fff) ? ColorBlack : ColorWhite;
            s_display->RLCD_SetPixel(static_cast<uint16_t>(x), static_cast<uint16_t>(y), color);
            ++buffer;
        }
    }

    if (lv_display_flush_is_last(display)) {
#if DISPLAY_UI_PERF_LOG_ENABLED
        const int64_t tx_start_us = esp_timer_get_time();
#endif
        s_display->RLCD_Display();
#if DISPLAY_UI_PERF_LOG_ENABLED
        ++s_rlcd_tx_count;
        const int64_t tx_ms = (esp_timer_get_time() - tx_start_us) / 1000;
        ESP_LOGI(TAG,
                 "UI_PERF flush_chunks=%u rLCD_tx_count=%u tx_ms=%lld",
                 (unsigned)s_flush_chunks,
                 (unsigned)s_rlcd_tx_count,
                 (long long)tx_ms);
        s_flush_chunks = 0;
        s_rlcd_tx_count = 0;
#endif
    }
    lv_display_flush_ready(display);
}

}  // namespace

extern "C" esp_err_t display_service_init(void)
{
    if (s_display_inited) {
        return ESP_OK;
    }

    static DisplayPort display(
        DISPLAY_MOSI_GPIO,
        DISPLAY_SCLK_GPIO,
        DISPLAY_DC_GPIO,
        DISPLAY_CS_GPIO,
        DISPLAY_RST_GPIO,
        DISPLAY_SCREEN_WIDTH,
        DISPLAY_SCREEN_HEIGHT);

    s_display = &display;
    s_display->RLCD_Init();
    Lvgl_PortInit(DISPLAY_SCREEN_WIDTH, DISPLAY_SCREEN_HEIGHT, display_lvgl_flush_cb);

    s_display_inited = true;
    ESP_LOGI(TAG, "display service init ok");
    return ESP_OK;
}

extern "C" bool display_lock(uint32_t timeout_ms)
{
    if (!Lvgl_lock(static_cast<int>(timeout_ms))) {
        ESP_LOGE(TAG, "failed to lock LVGL");
        return false;
    }

    return true;
}

extern "C" void display_unlock(void)
{
    Lvgl_unlock();
}
