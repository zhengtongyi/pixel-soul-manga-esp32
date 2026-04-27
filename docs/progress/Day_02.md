# Day 2 Progress - Product App Shell

## 今日目标

完成 Pixel Soul Manga 的产品壳基础架构，使设备具备最小页面系统、双按键交互、事件总线和 LVGL 页面显示能力。

## 今日完成

- 新建独立工程 `pixel-soul-manga-esp32`。
- 新增 `components/app_*` 组件化架构。
- 实现 `app_types`，统一定义页面类型。
- 实现 `app_event_bus`，使用 FreeRTOS Queue 分发 AppEvent。
- 实现 `app_button_service`，基于 `espressif/button` 管理 KEY / BOOT_KEY。
- 实现 `app_display_service`，封装 RLCD + LVGL 初始化。
- 实现 `app_ui`，完成持久化 Shell + Content Container 页面框架。
- 实现 `app_page_manager`，完成 Home / Chat / Game / Info 页面流转。
- 实现 `app_core`，统一初始化产品 App。
- `app_main.c` 保持干净，只启动 `app_core_start()`。
- 完成编译、烧录和基础验证。

## 当前页面流转

```text
启动 -> Home

KEY 短按:
Home -> Game -> Info -> Home

BOOT 长按:
任意页面 -> Chat

BOOT 短按:
Chat -> previous_page
非 Chat 页面 -> Home

BOOT 双击:
任意页面 -> Home
