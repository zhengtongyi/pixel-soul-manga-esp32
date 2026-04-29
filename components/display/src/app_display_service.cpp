#include "app_display_service.h"

#include "app_config.h"
#include "display_bsp.h"
#include "esp_log.h"
#include "lvgl_bsp.h"

namespace {

const char *TAG = "display_service";
DisplayPort *s_display = nullptr;
bool s_display_inited = false;

void app_lvgl_flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *px_map)
{
    if (s_display == nullptr) {
        ESP_LOGE(TAG, "display not ready in flush callback");
        lv_display_flush_ready(display);
        return;
    }

    uint16_t *buffer = reinterpret_cast<uint16_t *>(px_map);
    for (int y = area->y1; y <= area->y2; ++y) {
        for (int x = area->x1; x <= area->x2; ++x) {
            const uint8_t color = (*buffer < 0x7fff) ? ColorBlack : ColorWhite;
            s_display->RLCD_SetPixel(static_cast<uint16_t>(x), static_cast<uint16_t>(y), color);
            ++buffer;
        }
    }

    s_display->RLCD_Display();
    lv_display_flush_ready(display);
}

}  // namespace

extern "C" esp_err_t app_display_service_init(void)
{
    if (s_display_inited) {
        return ESP_OK;
    }

    static DisplayPort display(
        APP_DISPLAY_MOSI_GPIO,
        APP_DISPLAY_SCLK_GPIO,
        APP_DISPLAY_DC_GPIO,
        APP_DISPLAY_CS_GPIO,
        APP_DISPLAY_RST_GPIO,
        APP_SCREEN_WIDTH,
        APP_SCREEN_HEIGHT);

    s_display = &display;
    s_display->RLCD_Init();
    Lvgl_PortInit(APP_SCREEN_WIDTH, APP_SCREEN_HEIGHT, app_lvgl_flush_cb);

    s_display_inited = true;
    ESP_LOGI(TAG, "display service init ok");
    return ESP_OK;
}

extern "C" bool app_display_lock(uint32_t timeout_ms)
{
    if (!Lvgl_lock(static_cast<int>(timeout_ms))) {
        ESP_LOGE(TAG, "failed to lock LVGL");
        return false;
    }

    return true;
}

extern "C" void app_display_unlock(void)
{
    Lvgl_unlock();
}
