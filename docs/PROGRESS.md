# Pixel Soul Manga ESP32 - Progress

本文档用于记录项目已经完成的进展、已经完成的验证和每日完成记录。

## 文档职责

- `README.md` 只描述项目概况、快速开始、当前版本入口和文档索引。
- `CHANGELOG.md` 只记录版本级变更。
- `PROGRESS.md` 只记录已经完成的状态、每日完成记录和验证结果。
- `docs/pixel_soul_14day_kanban.html` 作为任务清单模板，用于每天结合当前完成记录安排开发任务，不作为进度归档。
- 架构、UI、验收标准、产品需求和云端协议分别维护在对应专项文档中。

---

## 当前阶段

当前项目已完成 **v0.6 RTC / SHTC3 Real Data** 阶段，准备进入 Day 7。

核心架构已从早期四页面模型：

```text
Home / Chat / Game / Info
```

收口为当前 MVP 交互模型：

```text
Home / Game / Info + 全局 AI Footer
```

---

## 当前已完成

- 页面架构已收口为 `Home / Game / Info + 全局 AI Footer`。
- 独立 Chat 页面已移除。
- `FooterBar` 已成为全局底栏。
- `ChatOverlayController` 已接入 AI Footer Mock。
- `Home / Game / Info` 静态 1bit UI 已完成。
- Game 页 KEY 单击/长按、功德增长、木鱼 hit/idle 已完成。
- Day 1 既有代码资产盘点已完成，输出到 `docs/LEGACY_CODE_INVENTORY.md`。
- Day 2 产品壳基础架构已完成。
- 组件收敛已完成：`app_config` / `app_types` / `app_event_bus` 合并为 `app_common`。
- 组件收敛已完成：`app_core` / `app_button_service` / `app_page_manager` / `app_chat_overlay_controller` 合并为 `app_service`。
- 组件收敛已完成：`app_display_service` 合并到 `display`，`app_ui` 保持独立。
- 最终 components 收敛为 `app_common` / `app_service` / `app_ui` / `display`。
- Event model refined:
  - ButtonService now emits only raw APP_EVENT_BUTTON input events.
  - AppCore owns explicit event dispatching.
  - PageManager and ChatOverlayController expose explicit action APIs.
  - Removed old button-derived business events.
- Day 5 Wi-Fi 配网已实现：
  - Async NetworkService 架构（command queue + FreeRTOS task）。
  - AP 配网门户：captive portal + DNS + HTTP server，网页扫描/连接/状态轮询。
  - NVS 凭据持久化，重启自动连接。
  - 配网 AP SSID 基于 MAC 地址生成（PixelSoul-AP-XXXX）。
  - Info 页显示实机网络状态（Wi-Fi / IP / AP 信息）。
- Day 5 Gate Fix 已完成：
  - Saved credentials connect failed -> auto fallback to provisioning。
  - `/connect` 前后端协议修正：前端 `data.status === 'connecting'` + `pollStatus()` 轮询 `/status`。
  - `connect_sta_wifi()` 失败时设置 portal status 为 `"failed"`。
- 新增 Info 页 KEY 长按 3 秒进入 Wi-Fi 配网：
  - 新增 `APP_BUTTON_ACTION_VERY_LONG_PRESS` 按键动作。
  - KEY 3 秒配网仅在 Info 页生效，不影响 Home / Game 页 KEY 行为。
  - 配网触发后会清除旧 Wi-Fi 凭据并启动 PixelSoul-AP-XXXX。

### Day 6 - RTC / SHTC3 真实数据接入

完成 I2C 总线初始化、SHTC3 温湿度驱动、PCF85063 RTC 驱动、TimeService（系统时间唯一出口）和 SensorService，Home / Info 页不再显示硬编码数据。

完成内容：

- 新增统一 I2C Master Bus（SCL=14, SDA=13），使用 ESP-IDF v5 `i2c_master` API。
- 新增 `app_shtc3` 驱动：CRC-8 校验、wake/measure/sleep 周期、温度补偿。
- 新增 `app_sensor_service`：独立 FreeRTOS task 每 3s 采样、mutex 保护 snapshot、可降级初始化。
- 新增 `app_pcf85063` 驱动：BCD 编解码、VL bit 检测、时间有效性校验。
- 新增 `app_time_service`：系统时间为唯一运行期出口，PCF85063 冷启动兜底，SNTP 在线校准。
- 新增 `app_i2c_bus` 模块：统一 I2C 总线生命周期管理。
- 新增 `app_sensor_types.h` / `app_time_types.h`：传感器和时间快照类型定义。
- 事件驱动：`APP_EVENT_SENSOR_UPDATED` / `APP_EVENT_TIME_UPDATED` 从服务层推送至 UI。
- UI 只消费 snapshot：Home 页温湿度/时间、Info 页传感器状态全部来自快照。
- I2C / 传感器 / RTC 任一初始化失败，系统以降级模式运行，不阻塞、不崩溃。
- 所有外设驱动错误非致命，app_core 持续运行事件循环。

## 已完成验证

- 实机 BOOT/KEY 验证已完成。
- AI Footer Mock 验证已完成。
- Game hit/idle 验证已完成。
- 长时间运行验证已完成。
- `idf.py build` 已通过。
- BOOT 单击已验证：`Home -> Game -> Info -> Home`。
- BOOT 双击已验证：返回 Home。
- BOOT 长按已验证：打开 AI Footer 且不切换主页面。
- Game KEY 单击/长按已验证：功德递增并触发木鱼 hit/idle 反馈。
- Day 6 RTC / SHTC3 实机验证已完成：
  - SNTP 同步成功。
  - Home 时间同步显示成功。
  - Home 温湿度读取并同步显示成功。
  - Info Sensor 行温湿度同步显示成功。
  - 软复位后 PCF85063 快速恢复系统时间成功。

---

## 每日记录

### Day 2 - Product App Shell

完成 Pixel Soul Manga 的产品壳基础架构，使设备具备最小页面系统、双按键交互、事件总线和 LVGL 页面显示能力。

完成内容：

- 新建独立工程 `pixel-soul-manga-esp32`。
- 新增 `components/app_*` 组件化架构。
- 实现 `app_types`，统一定义页面类型。
- 实现 `app_event_bus`，使用 FreeRTOS Queue 分发 AppEvent。
- 实现 `app_button_service`，基于 `espressif/button` 管理 KEY / BOOT_KEY。
- 实现 `app_display_service`，封装 RLCD + LVGL 初始化。
- 实现 `app_ui`，完成持久化 Shell + Content Container 页面框架。
- 实现 `app_page_manager`，完成页面流转基础。
- 实现 `app_core`，统一初始化产品 App。
- `app_main.c` 保持干净，只启动 `app_core_start()`。
- 完成编译、烧录和基础验证。

后续架构调整记录：

- 页面流转从早期 `Home / Chat / Game / Info` 调整为 `Home / Game / Info`。
- Chat 从独立页面调整为全局 AI Footer / ChatOverlay。
- BOOT 单击从返回/退出语义调整为主页面循环。

---

### Day 5 - Wi-Fi Provisioning & Network Service

完成 Wi-Fi 配网功能，包括 Async NetworkService、AP 配网门户、NVS 凭据持久化和 Info 页 KEY 长按 3 秒配网快捷操作。

完成内容：

- Async NetworkService 架构重写（command queue + FreeRTOS task + event bus）。
- AP 配网门户：captive portal DNS + HTTP server + 配网页（扫描/连接/状态轮询）。
- NVS 凭据存储/加载/清除，重启自动连接。
- AP SSID 基于 MAC 地址生成（PixelSoul-AP-XXXX）。
- 配网页 `/connect` 返回 `connecting` 后前端轮询 `/status`。
- Saved credentials connect failed -> auto fallback to provisioning。
- `connect_sta_wifi()` 失败时设置 portal status 为 `"failed"`。
- Info 页 KEY 长按 3 秒：清除旧凭据并启动配网（仅 Info 页生效）。
- 新增 `APP_BUTTON_ACTION_VERY_LONG_PRESS` 按键动作。
- 新增 `app_page_manager_get_current_page()` API。

## 历史记录索引

- `docs/LEGACY_CODE_INVENTORY.md`：既有代码资产盘点。
- `docs/pixel_soul_14day_kanban.html`：14 天任务清单模板。
