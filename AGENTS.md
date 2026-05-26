# AGENTS.md

本文件面向 Codex、AI 编码助手与后续开发工程师。优先使用中文回复。

## 使用方式

开发时优先读取：

1. `docs/PRD.md`

## 项目上下文

Pixel Soul Manga 是一个 ESP32-S3 桌面 AI 宠物终端：

- 屏幕：400×300 横屏，1bit 黑白反射屏。
- 输入：`KEY` + `BOOT_KEY`。
- UI：LVGL，1bit 原生设计，不依赖灰阶、渐变、阴影、半透明。
- AI：自研 Pixel Soul Cloud，云端唯一实现为 `cloud_new`，固件端后续通过 `AIService` / `WsClient` 对接。
- MVP：`Home / Game / Info` 三主页面 + 全局 `AI Footer / ChatOverlay`。

## 固件交互基线

### BOOT_KEY

- 单击：下一页。页面循环：`Home -> Game -> Info -> Home`。
- 双击：返回 Home。
- 长按：打开 AI Footer，进入 `LISTENING...`，开始 AI 会话。

### 唤醒词

- 默认唤醒词："你好，小智"。
- 检测到唤醒词后，行为等同于 `BOOT` 长按。
- 后续可配置为"你好，像素魂"。

### KEY

- Home：暂无操作。
- Game：单击得分，长按连击/连续得分。
- Info：暂无操作。
- AI Footer：暂无操作，后续可扩展为打断/清空。

## 强制架构约束

1. 页面只允许通过 `PageManager` 切换。
2. AI 会话只允许通过 `ChatOverlayController` / `AIService` 启动。
3. 按键底层必须使用 `espressif/button` 组件，项目层封装为 `ButtonService`。
4. Button 回调中禁止直接操作 LVGL、页面对象、音频、网络。
5. Button 回调只允许投递 AppEvent。
6. LVGL API 只允许在 LVGL/UI Task 中调用。
7. AI 后端必须通过 `AIService` 统一管理，固件 mock 阶段可使用本地 mock，云端联调阶段通过 `WsClient` 对接 `cloud_new`。
8. 音频播放、录音、TTS、提示音必须通过 `AudioService` 统一管理。
9. 唤醒词和 AFE mono PCM stream 必须通过 `sr` 模块统一管理，不得绕过 AudioService 直接抢占麦克风；当前主链路不在设备侧重新引入本地 VAD 分段或 stop intent 判断。
10. 页面不得直接访问底层驱动。
11. 不得使用整屏复杂 bitmap 作为 UI 主体。
12. Footer 长文本滚动不强制实现，允许先截断或分段轮播。

## 代码开发风格

本项目按个人开发者长期维护优化，优先选择简洁、直接、低嵌套的实现。

- 代码风格追求类似 Linux 工程实践：朴素、直接、少抽象、少魔法，优先让业务路径一眼可读。
- 个人长期维护优先级高于“架构完整感”：宁可少几层、少几个接口，也不要为了看起来分层而增加跳转成本。
- 优先写线性业务流程，少写框架式编排；能用 3 个小函数表达的逻辑，不引入类层级、事件系统或通用适配层。
- 默认先用最直接的数据结构和函数完成业务；只有当重复、状态隔离或真实并发边界已经出现时，才引入类、队列、worker 或新模块。
- 业务主线要能按调用顺序阅读：输入校验 -> 状态检查 -> 核心调用 -> 输出处理 -> 错误处理。不要把主线拆散到多个抽象层里。
- 优先删除过渡兼容层、无真实调用方的预留接口和重复包装；保留代码必须能解释当前业务价值。
- 模块只暴露最小必要结果，不把上层协议、状态机、UI/Gateway 事件下沉到 provider client 或 pipeline。
- 不同模块之间力求低耦合、轻依赖，只通过必要的窄接口传递数据；模块只专注自身业务需求和职责。
- 模块边界按真实数据流收敛：底层 client 只管 provider，pipeline 只管业务编排，app/gateway 只管设备协议和连接生命周期；禁止下层反向依赖上层协议。
- 优先复用ESP32官方组件，减少重复造轮子。
- 优先 dataclass / Enum / 小函数，避免复杂类层级。
- 函数只做一件事，命名表达意图，函数需要对应注释。
- 使用 early return 减少嵌套。
- 避免“配置驱动一切”的写法；配置项必须服务当前真实运行路径，不为未来猜测增加开关。
- 不为假设中的未来需求预留抽象层。
- 不为"以后可能用"增加配置项、接口参数、可选分支或适配器；等真实需求出现再加。
- 不写大型状态机；必要状态用清晰 enum 和小型纯函数表达。
- 对长耗时业务优先采用清晰任务模型：上层接收和路由，下层独立 worker/队列串行处理自身消息；避免把 async generator、回调链或事件总线暴露到不需要理解流细节的上层。
- async/await 只用于真实 I/O、模型推理、WebSocket 收发或并发边界；不要为了“异步风格”把简单同步业务拆成难读的异步回调。
- `yield` / async iterator 只在调用方确实需要边生产边消费时使用；如果上层只需要投递任务或等待完成，优先用普通方法、队列或明确的任务对象。
- 错误处理只覆盖真实边界：用户输入、外部输入、空值、非法状态、网络/文件/模型调用。
- 测试按行为场景命名，少 mock 内部实现，多验证输入输出和边界行为。
- 关键模块、核心方法和非显然逻辑需要补充简短中文注释，说明用途、边界或设计取舍。
- 较长代码段和重要逻辑分支需要补充简短中文注释，说明用途、边界或设计取舍。
- 长流程方法需要用简短中文注释标出阶段顺序，例如"阶段 1/2/3"；重要分支需要说明触发条件和处理结果。
- 代码编写时应根据注释规则添加相应注释。
- 注释应帮助 review 和后续维护，不要大段复述代码做了什么。
- Review 时必须检查新增/修改代码是否缺少必要注释；缺失时应补充相应中文注释。
- 单个文件保持短小；如果一个模块开始承担两个职责，优先拆成两个小模块。
- 避免深层嵌套、过长函数、过度泛型、复杂装饰器、动态元编程。

## 开发方法论（借鉴 TCP/IP 经验）

TCP/IP 的成功路径：先有可运行的协议实现（ARPANET → TCP → IP），后有四层模型（RFC 1122）。OSI 的失败路径：先定义七层，再填充协议——会话层和表示层从未被实现。

核心教训：**模型是事后总结，不是事前蓝图。分层是实践收敛的结果，不是设计的第一行。**

### 开发顺序：自底向上，实现驱动

```text
1. PRD 提取不可变需求  →  确定"必须做什么"（R1, R2, ...）
2. 最下层先实现        →  从 provider 适配开始，确保独立可测
3. 上层基于下层构建    →  只消费下层已有的 SDU，不假设下层未来会提供什么
4. 跑通后收敛          →  删除死代码、合并重复、内联过度抽象
5. 文档化              →  记录实际分层和接口契约，不记录理想设计
```

每层只需回答两个问题：
- 我向下依赖什么？（精确到类型名和方法签名）
- 我向上提供什么？（精确到类型名）

### 什么时候加一层

同时满足以下条件才加新层，否则逻辑内联或放入现有层：

- 产出 SDU 的类型与下层**完全不同**（如 bytes → Event）
- 中间有**独立的业务逻辑**需要编排（如 ASR → Agent → TTS 顺序控制）
- 新层可以**用 mock 下层独立测试**

OSI 的教训：会话层和表示层在功能上能独立命名，但工程上不值得独立成层。TCP/IP 没有它们，应用层自己管会话——功能没少，系统更简单。

### 什么时候拆模块 / 什么时候合模块

| 触发条件 | 做法 |
|---|---|
| 一个模块开始做两件**不相关**的事 | 拆成两个模块 |
| 纯函数能解决的问题 | 不建类 |
| 模块只有单测引用，无真实调用方 | 删除模块及其单测 |
| 两个模块 SDU 相同、调用路径始终相同、逻辑 < 30 行 | 合并回调用方 |
| 模块在设计文档中描述但代码中不存在 | 从文档中删除该描述，等实现后再加 |

### 接口契约 > 架构蓝图

TCP/IP 的 RFC 不描述"网络层应该有哪些模块"，只定义 IP 数据报格式、寻址规则、分片行为。架构分层是从接口契约反推的。

我们的文档也同样：只定义每层的 SDU（精确到类型名）、约束（上层不穿透下层、下层不反向依赖）和硬边界（agent_session_key 不下发等）。不定义"这层该有哪些类"。

### 端到端验证优先

TCP/IP 的验收标准不是"各层单测通过"，而是"数据包从源到目的完整送达"。同理：

- 优先跑**端到端 mock**：mock ASR → mock Agent → mock TTS → 验证 PCM 产出
- 真实链路 smoke 验证 provider 可用性、流式延迟、音频质量
- 单测覆盖边界场景（空文本、控制词短路、provider error）
- 不追求各层独立单测覆盖率——只测有真实边界的路径

## 代码开发流程

- 自底向上实现 → 单测验证 → mock 端到端验证 → 收敛删除死代码 → 文档记录实际接口契约

## 测试与运行

固件、ESP-IDF build、组件测试和非 `cloud_new` 任务不默认切到 WSL；后续不再使用 `wsl-auto-runtime` 作为全局运行规则。

仅 `cloud_new` 模块测试使用 WSL `Ubuntu-24.04-PIXEL` 环境。`cloud_new` 是当前唯一云端实现，测试优先按子目录运行 unit/mock 测试，避免默认触发真实模型或外部服务：

```bash
wsl -d Ubuntu-24.04-PIXEL -- bash -lc "cd /mnt/d/Tools/ESP-IDF/projects/pixel-soul-manga-esp32 && python3 -m unittest discover -s cloud_new/tests/agent_client"
wsl -d Ubuntu-24.04-PIXEL -- bash -lc "cd /mnt/d/Tools/ESP-IDF/projects/pixel-soul-manga-esp32 && python3 -m unittest discover -s cloud_new/tests/asr_client"
wsl -d Ubuntu-24.04-PIXEL -- bash -lc "cd /mnt/d/Tools/ESP-IDF/projects/pixel-soul-manga-esp32 && python3 -m unittest discover -s cloud_new/tests/tts_client"
wsl -d Ubuntu-24.04-PIXEL -- bash -lc "cd /mnt/d/Tools/ESP-IDF/projects/pixel-soul-manga-esp32 && python3 -m unittest discover -s cloud_new/tests/pipeline"
wsl -d Ubuntu-24.04-PIXEL -- bash -lc "cd /mnt/d/Tools/ESP-IDF/projects/pixel-soul-manga-esp32 && python3 -m unittest discover -s cloud_new/tests/app"
```

如果某个测试需要真实模型、Hermes、GPT-SoVITS 或第三方 API，必须用环境变量显式开启，不得作为默认单元测试依赖。

真实 provider 行为验证不得用 mock 替代。mock 只用于稳定单元测试、编排逻辑和边界场景；凡是验证 ASR/TTS/Agent/Hermes/模型可用性、流式返回粒度、首包延迟、总耗时、音频质量或真实错误码，必须运行对应真实 provider smoke，并在结论中明确写出实际 provider、模型、endpoint 和失败原因。

## 文档维护规则

- 不再维护集中式完成记录文件；完成记录、验证流水和每日流水不再写入项目文档。
- 需要长期保留的测试产物放入对应 `cloud_new/tests/record/` 子目录；版本级变更写入 `CHANGELOG.md`。
- `README.md` 只保留项目概况、快速开始、当前版本入口和文档索引。
- `CHANGELOG.md` 只记录版本级变更，不记录每日流水、构建流水或实机验证流水。
- 专项文档不得新增短期计划、任务排期、每日完成流水或临时状态流水。
