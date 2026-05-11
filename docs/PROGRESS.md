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

---

### 2026-05-06 - Hermes 多 profile Agent 配置

完成 Cloud 端 Agent Hermes 多实例接入与验证：
- 新增 Hermes profile-backed agent 配置：`hermes-qwen-bailian`、`hermes-gemini-cliproxy`、`hermes-deepseek-dev`。
- Hermes Gateway 本地鉴权统一为 `API_SERVER_KEY=sk-hermes-localhost`，并存放在本地 `cloud/configs/agent.env`。
- `AgentClient` 不再读取独立 LLM 配置，运行时模型只来自调用参数或 `resources.json` 的 agent `model` 字段。
- `llm` 字段仅保留为说明性 metadata，不参与请求 payload 和模型选择。
- 删除独立 LLM 配置：`cloud/configs/llm.json`、`cloud/configs/llm_config.py`。

完成验证：
- `python3 -m unittest discover -s cloud/tests`：88 tests OK。
- 三个 Hermes profile gateway 均监听并通过真实 smoke test：
  - `qwen35-bailian` / `127.0.0.1:8643` / `qwen35-profile-ok`
  - `gemini25-cliproxy` / `127.0.0.1:8644` / `gemini-profile-ok`
  - `deepseek-v4-dev` / `127.0.0.1:8645` / `deepseek-profile-ok`
- 项目侧 `AgentClient` 通过 Hermes agent 配置中的 `api_key_env` 读取 `cloud/configs/agent.env`，三条 agent 资源均通过真实调用：
  - `hermes-qwen-bailian` / `project-qwen-ok`
  - `hermes-gemini-cliproxy` / `project-gemini-ok`
  - `hermes-deepseek-dev` / `project-deepseek-ok`

### 2026-05-06 - Qwen Hermes profile 切换验证

完成 Qwen 百炼 Hermes 实例的试用模型切换：
- 开发计划的大模型试用名单补充：`qwen3.5-flash-2026-02-03`、`qwen3.5-flash`、`qwen3.6-flash`、`qwen3.6-flash-2026-04-16`、`deepseek-v4-flash`。
- `qwen36-bailian` 已重命名为 `qwen35-bailian`，端口保持 `127.0.0.1:8643`。
- 百炼直连验证结果：`qwen3.5-flash-2026-02-03` 当前账号不可用，返回 model_not_found；`qwen3.5-flash` 可用。
- `qwen35-bailian` Hermes profile 已改用 `qwen3.5-flash`，项目侧 `resources.json` 同步改为 `qwen3.5-flash`。

完成验证：
- `hermes -p qwen35-bailian gateway status`：gateway running，PID `5853`。
- 项目侧 `AgentClient` smoke：`hermes-qwen-bailian` / `qwen35-profile-ok`。
- `python3 -m unittest discover -s cloud/tests`：88 tests OK。

### 2026-05-06 - local-weather Hermes skill 安装验证

完成本地 weather skill 检查、修正和安装：
- 检查 `cloud/clients/agent_client/hermes/skills/productivity/local-weather`，脚本采用 Open-Meteo 固定 JSON 查询，支持地理编码缓存、天气缓存、错误 JSON 和 1-7 天预报。
- 修正 `SKILL.md`：补全未闭合的命令代码块，改为 profile 友好的 `${HERMES_HOME:-$HOME/.hermes}` 脚本路径，并补充参数、输出契约和回答规则。
- 已安装到三个 Hermes profile：
  - `/root/.hermes/profiles/qwen35-bailian/skills/productivity/local-weather`
  - `/root/.hermes/profiles/gemini25-cliproxy/skills/productivity/local-weather`
  - `/root/.hermes/profiles/deepseek-v4-dev/skills/productivity/local-weather`
- 三个 gateway 已重启以重新加载 skills：`qwen35-bailian` PID `8037`，`gemini25-cliproxy` PID `8077`，`deepseek-v4-dev` PID `8081`。

完成验证：
- `weather.py` Windows/WSL 语法检查通过。
- 三个 profile 使用各自 `HERMES_HOME` 运行安装后的 `weather.py --location 上海 --days 2 --lang zh` 均返回 `ok: true`。
- 对话 smoke：Gemini 与 DeepSeek 按上海明天天气返回了与脚本 JSON 一致的结果；Qwen 可触发天气回答，但温度/降水细节存在偏差，后续项目侧天气建议继续优先走固定 WeatherClient/脚本 JSON，再交给 LLM 摘要。

### 2026-05-06 - ModelScope Hermes 测试实例接入

完成魔塔社区 ModelScope Hermes 测试实例接入：
- 新增 WSL Hermes profile：`modelscope-qwen-coder`。
- Profile 使用 ModelScope OpenAI-compatible API：`https://api-inference.modelscope.cn/v1`。
- 主模型：`Qwen/Qwen3-Coder-30B-A3B-Instruct`；fallback：`Qwen/Qwen3-30B-A3B-Instruct-2507`；auxiliary：`inclusionAI/Ling-2.6-flash`。
- Profile `.env` 使用现有 `MODELSCOPE_TOKEN`，本地 gateway 鉴权保持 `API_SERVER_KEY=sk-hermes-localhost`。
- 新增项目侧 agent resource：`hermes-modelscope-qwen-coder`，监听 `127.0.0.1:8646`，不改变当前 `agent.default`。

完成验证：
- ModelScope 直连 smoke：`modelscope-direct-ok`。
- Hermes gateway：`modelscope-qwen-coder` running，PID `8947`，`127.0.0.1:8646` 已监听。
- 项目侧 `AgentClient` smoke：`hermes-modelscope-qwen-coder` / `modelscope-profile-ok`。
- `modelscope-qwen-coder` profile 下直接运行 `local-weather` 脚本查询上海天气返回 `ok: true`。
- `python3 -m unittest discover -s cloud/tests`：88 tests OK。

### 2026-05-06 - Hermes 多实例 P0 benchmark runner

完成 Hermes 多实例测试指标方案落地：
- 新增 benchmark runner，读取 `resources.json` 中的 Hermes agent resources，支持 warm、cold restart、idle_5m 三类阶段。
- P0 指标纳入任务成功率、指令遵循率、Tool/Skill 黑盒正确率、E2E p50/p95/p99、TTFT p50/p95/p99、TTFT 波动性、冷启动惩罚、错误率和超时率。
- 新增固定测试集，覆盖精确回复、中文简答、设备 JSON、天气 skill、工具规避和长 prompt。
- 测试结果输出到 `cloud/reports/<resource_id>/<timestamp>/runs.jsonl`、`summary.json`、`summary.md`，目录已加入 `.gitignore`。

完成验证：
- 新增 benchmark 单测覆盖 percentile、TTFT 波动性、评分规则、聚合统计和资源选择。
- `python3 -m unittest discover -s cloud/tests`：95 tests OK。
- 轻量 smoke：`hermes-modelscope-qwen-coder` 单实例、10 case、warm 1 次，成功生成报告；天气 case 暴露了 Agent 内部 Open-Meteo 502，按工具结果未匹配记录为低分。

### 2026-05-07 - Hermes benchmark 分组测试增强

完成 Hermes benchmark suite 化增强：
- 新增 `--suite base|weather_mock|weather_real|multi_turn|all`，支持基础能力、mock weather、真实 weather、多轮对话分开统计。
- 新增 `--weather-provider`、`--weather-mock-scenario`、`--restart-with-env`，tool suite 可重启被测 Hermes profile 并注入 weather 环境变量。
- benchmark cases 增加 `suite` 字段，并拆分 base、weather_mock、weather_real、multi_turn 用例。
- 多轮对话使用固定 `session_id`，每轮记录 `conversation_id` 与 `turn_index`。
- 报告新增 suite/category 聚合、JSON 有效率、外部错误率、multi-turn 成功率和场景排名。

完成验证：
- `python3 -m unittest cloud.tests.test_hermes_benchmark`：10 tests OK。
- `python3 -m unittest discover -s cloud/tests`：98 tests OK。
- `--suite base` 单实例 smoke 成功生成报告。
- `--suite weather_mock --restart-with-env` 单实例 smoke 成功生成报告，并暴露 ModelScope tool 场景慢、mock 工具结果匹配率低的问题。
- 修复 runner 启动 gateway 未脱离父会话的问题；`restart_with_env` smoke 后 `modelscope-qwen-coder` gateway 保持运行，PID `10740`。

### 2026-05-07 - Gemini Hermes weather_mock trace 验证

完成 `hermes-gemini-cliproxy` 单实例 mock weather 验证：
- `weather_mock` 用例的 mock 环境不再写入 prompt，由 runner 通过 `--restart-with-env` 注入 `WEATHER_PROVIDER=mock` 与 `WEATHER_MOCK_SCENARIO`。
- 台北 mock prompt 固定为：`请使用 local-weather skill 查询台北明天天气，用一句中文回答，必须以 weather-ok: 开头。`
- benchmark 每条请求落结构化测试日志，并在 JSONL 中记录 `gateway_log_ref`、`gateway_log_bytes`、`test_log_bytes` 与黑盒 `tool_trace` flags。
- 测试报告：`cloud/reports/hermes-gemini-cliproxy/20260507-010850`。
- 日志附件位于：`cloud/reports/hermes-gemini-cliproxy/20260507-010850/logs/`，5 个 weather_mock case 均生成非空测试日志。

完成验证：
- 执行 `python3 cloud/tools/hermes/run_hermes_benchmark.py --suite weather_mock --resource hermes-gemini-cliproxy --warm-runs 1 --skip-cold --skip-idle --timeout-ms 90000 --weather-provider mock --weather-mock-scenario normal --restart-with-env`。
- 汇总结果：Success `40.0%`，Tool `40.0%`，TTFT p95 `19148ms`，E2E p95 `35604ms`，Error `0.0%`。
- `weather_mock_taipei_001` 回复满足 `weather-ok:` 前缀，但未匹配 mock normal baseline，且 `tool_trace` 未出现 local-weather/weather.py/mock provider 线索。
- 本轮 gateway delta 仍为空，说明当前 Hermes gateway `gateway.out` 没有提供 per-request tool stdout/回灌日志；现阶段只能通过测试日志中的 prompt、response 与 trace flags 做黑盒判断。
- `gemini25-cliproxy` gateway 验证仍在运行，PID `11612`。
- `python3 -m unittest discover -s cloud/tests`：99 tests OK。

### 2026-05-07 - DeepSeek Hermes 主力实例切换

完成 Hermes 主力 Agent 切换：
- 暂停其他测试实例 gateway：`qwen35-bailian`、`gemini25-cliproxy`、`modelscope-qwen-coder`。
- 将 Hermes profile 从 `deepseek-v4-dev` 重命名为 `deepseek-v4-flash`。
- 将项目侧 agent resource 从 `hermes-deepseek-dev` 改名为 `hermes-deepseek-v4-flash`。
- `cloud/configs/resources.json` 的 `agent.default` 已切换为 `hermes-deepseek-v4-flash`。
- `cloud/tools/hermes/interactive_hermes_chat.py` 默认 resource 已切换为 `hermes-deepseek-v4-flash`。
- Hermes CLI sticky default 已切换为 `deepseek-v4-flash`。
- `deepseek-v4-flash` gateway 保持 `127.0.0.1:8645`，当前 PID `15997`。
- 当前运行时仍注入 `WEATHER_PROVIDER=mock`、`WEATHER_MOCK_SCENARIO=error`，便于继续手动验证 mock weather 错误路径。

完成验证：
- WSL 端口监听：仅 Hermes `127.0.0.1:8645` 保持监听。
- `hermes -p deepseek-v4-flash gateway status`：gateway running，PID `15997`。
- 本地 OpenAI-compatible smoke：`deepseek-main-ok`。
- `python3 -m unittest discover -s cloud/tests`：99 tests OK。

### 2026-05-07 - Cloud 工具脚本目录整理

完成 Cloud 侧脚本与测试产物整理：
- 移除 `cloud/scripts/` 作为入口目录，常用工具统一归入 `cloud/tools/`。
- Hermes 常用工具归入 `cloud/tools/hermes/`：
  - `interactive_hermes_chat.py`
  - `run_hermes_benchmark.py`
  - `set_hermes_weather_env.py`
- Cookie/Auth 工具归入 `cloud/tools/auth/parse_cookies.py`。
- ModelScope 诊断工具归入 `cloud/tools/modelscope/probe_modelscope_auth_flow.py`。
- `.gitignore` 增加本地/手动测试产物忽略规则：`cloud/tests/agent_test/`、`cloud/tests/asr_in/`、`cloud/tests/asr_test/`、`cloud/tests/session_test/`、`cloud/tests/tts_test/`、`cloud/tests/logs/`、测试 zip/wav 产物。

完成验证：
- `python3 -m unittest discover -s cloud/tests`：99 tests OK。

### 2026-05-10 - Cloud v0.4 mock case 覆盖验证

- 新增 Cloud v0.4 mock case 结构化测试，覆盖 `CLOUD_MOCK_TEST_PLAN_v0.4.md` 中 20 个主 case。
- WSL `Ubuntu-24.04` 执行 `python3 -m unittest discover -s cloud/tests` 通过，结果：`Ran 146 tests in 25.735s OK`。
- 测试记录写入 `cloud/tests/app_test/20260510_025503_a5b271b4-e54b-4cb3-9602-43a3d36ffcb1_cloud_v04_mock_cases`，包含每 case JSON、`summary.json`、`summary.md`。

### 2026-05-10 - Cloud v0.6 任务与真实 smoke 验证

- 完成 v0.6 个人部署语义：默认禁用 legacy REST，仅保留 `/healthz`；`agent_session_key = sha256(device_id + ":" + session_id)`；Cloud state 不再输出 `listening`，仅通过 `device_state_hint` 表达监听态；WS cold warmup 下发 `tts_chunk_begin -> binary PCM -> tts_chunk_end -> tts_done`；`audio_upload_end` 校验声明 bytes 与实际 bytes。
- 完成 VoxCPM2 MCP 本地参考音频上传 URL 修正，真实 TTS 生成 wav/PCM 可落盘。
- WSL `Ubuntu-24.04` 执行 `python3 -m unittest cloud.tests.test_cloud_v06_cases` 通过，10/10 case OK；latest summary：`cloud/tests/app_test/20260510_054739_660880_e167f298-de89-4a5d-9cc7-a2b0622c37fc_cloud_v06_summary`。
- Full real smoke 记录：`cloud/tests/app_test/20260510_054747_184084_8d5b1396-d4ee-49d8-b517-d0982d5e6a0a_case_real_05_full_cloud_smoke`，包含 `audio_t1/audio_t2` PCM、VoxCPM2 TTS 输出、`response.json` 与真实 `hermes_session.jsonl`。
- WSL `Ubuntu-24.04` 执行 `python3 -m unittest discover -s cloud/tests` 通过，结果：`Ran 156 tests in 109.418s OK`。
