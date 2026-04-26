# Firmware

该目录用于存放 ESP32-S3 固件工程。

推荐初始目标：

1. 基于官方 LVGL/RLCD Demo 建立工程骨架。
2. 封装 DisplayService。
3. 使用 `espressif/button` 封装 ButtonService。
4. 实现 EventBus。
5. 实现 PageManager。
6. 跑通 Home / Chat / Game / Info 空页面。
7. 使用 MockAIClient 跑通 Chat 状态机。

P0 阶段不接真实云端 AI。
