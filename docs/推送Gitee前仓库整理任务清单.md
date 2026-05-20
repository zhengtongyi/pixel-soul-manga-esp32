# 推送 Gitee 前仓库整理任务清单

## 1. 目标

将当前仓库整理成适合公开展示和求职面试阅读的状态：

```text
清晰：入口文档能快速说明项目做什么、完成到哪、亮点是什么。
有条理：源码、文档、测试记录、临时产物边界明确。
可验证：保留必要的构建/实机/云端 smoke 摘要，不提交原始日志和本地产物。
安全：不提交密钥、真实 cookie、签名 URL、本地环境路径、个人运行配置。
```

当前仓库已经具备较多核心内容：ESP32-S3 固件、Service 分层、cloud_new 云端链路、AIService / AudioService / SRService / cloud protocol 相关代码和说明文档。用户补充确认：当前已经完成多轮对话、对话打断、超时退出、主动退出等关键 AI 交互场景；后续整理重点应从“功能是否存在”转为“端云仓库边界、展示叙事、验证摘要和公开仓库卫生”。

推荐最终公开形态：

```text
设备侧仓库：pixel-soul-manga-esp32
  - ESP32-S3 固件、BSP / Service / AppCore / UI、设备侧 cloud protocol/ws_client/AIService。

云端仓库：pixel-soul-cloud-new
  - Gitee 地址：https://gitee.com/zhengtongyi/pixel-soul-cloud-new.git
  - cloud_new Python 服务、ASR/Agent/TTS clients、DeviceSession、VoicePipeline、云端测试。
```
这样比端云代码全部塞进一个仓库更清晰，也更适合求职展示：设备侧突出嵌入式工程能力，云端侧突出 Python 服务、协议、AI pipeline 和测试能力。

## 2. 当前观察到的主要问题

### 2.1 未跟踪临时产物较多

当前根目录存在大量未跟踪 smoke build 目录和日志，例如：

```text
build_ai_service_smoke/
build_audio_aec_tdm_smoke/
build_audio_service_smoke/
build_button_service_smoke/
build_cloud_protocol_smoke/
build_network_service_smoke/
build_sensor_service_smoke/
build_sr_service_smoke/
build_time_service_smoke/
build_ws_client_smoke/

ai_service_smoke.log
audio_aec_tdm_smoke.log
audio_aec_tdm_smoke_interactive.log
audio_service_smoke.log
button_service_smoke.log
cloud_new_runtime.err
cloud_new_runtime.log
cloud_protocol_smoke.log
network_service_smoke.log
sensor_service_smoke.log
sr_service_aec_smoke.log
sr_service_smoke.log
time_service_smoke.log
ws_client_smoke.log
```

这些适合本地调试，不适合提交到 Gitee。应删除或忽略。

### 2.2 `.gitignore` 还不够覆盖当前工作流

当前 `.gitignore` 已覆盖：

```text
build/
.claude/
.vscode/
tools/
assets/
firmware/
cloud/
cloud_new/configs/agent.env
cloud_new/clients/asr_client/asr_client.config.json
cloud_new/clients/models/
cloud_new/clients/tts_client/output/
cloud_new/tests/record/
```

但还缺少当前实际产生的：

```text
build_*/
*.log
*.err
```

可选再评估是否忽略：

```text
cloud_new/clients/tts_client/voice/*.wav
cloud_new/clients/tts_client/voice/*.txt
```

原因：当前有未跟踪本地语音样本：

```text
cloud_new/clients/tts_client/voice/video1_liangzi.wav
cloud_new/clients/tts_client/voice/voice1_liangzi.txt
```

如果它们是演示必需样本，可以移到明确的 fixture 目录并脱敏命名；如果只是本地测试素材，应忽略或删除。

### 2.3 当前存在较多已修改业务文件

当前工作区有多组已修改文件，集中在：

```text
cloud_new/app/
cloud_new/clients/asr_client/
cloud_new/clients/tts_client/
cloud_new/pipeline/
cloud_new/scripts/
cloud_new/tests/
components/display/display_bsp.cpp
components/service/src/ai/AI_SERVICE_MODULE.md
components/service/src/ai/ai_service_worker.c
docs/设备接入--设计开发要求.md
```

这些不是仓库卫生问题，而是业务变更。推送前应单独 review 和验证，避免和“清理日志/build 产物”混在一个提交里。

### 2.4 文档入口还可以更适合求职展示

根 README 已经说明项目目标和当前 v0.6 cloud_new 方向，但还可以增强：

```text
项目亮点
当前完成状态
演示路径
架构阅读路线
构建/运行/配网/云端启动步骤
已完成与未完成边界
```

当前 docs 下有不少设计文档，适合开发，但对面试官来说需要一个更清晰的导航页。

### 2.5 端云代码放在同一仓库会影响展示聚焦

当前工作区同时包含设备侧固件和 `cloud_new` 云端代码。对于开发期协作，这样方便联调；但对于 Gitee 公开展示和求职阅读，端云混在一个仓库会带来几个问题：

```text
1. README 入口变重，面试官不容易判断先看设备还是云端。
2. 设备侧 ESP-IDF 构建依赖和云端 Python 运行依赖混在一起。
3. cloud_new 的 env、模型、record、provider smoke 更容易污染设备侧仓库。
4. 提交历史和 issue 粒度不清晰：嵌入式改动与云端 pipeline 改动混在一起。
```

建议将设备侧和 `cloud_new` 拆成两个公开仓库，并在两个 README 中互相链接。

推荐边界：

```text
设备侧仓库保留：
- main/
- components/
- docs/ 中设备侧产品、架构、验收文档
- main/idf_component.yml
- dependencies.lock
- 设备侧 cloud_protocol / cloud_transport / ws_client / AIService

云端仓库保留：
- cloud_new/app/
- cloud_new/clients/
- cloud_new/pipeline/
- cloud_new/audio/
- cloud_new/scripts/
- cloud_new/tests/
- cloud_new 相关设计、测试、部署文档
```

设备侧仓库只需要在 README 中说明：云端实现见 `pixel-soul-cloud-new`。云端仓库只需要在 README 中说明：设备固件见 `pixel-soul-manga-esp32`。

## 3. P0：推送前必须完成

### 3.1 清理本地构建产物和日志

任务：

- 删除根目录未跟踪 smoke build 目录：
  - `build_*_smoke/`
  - `build_audio_aec_tdm_smoke/`
- 删除或迁出根目录本地日志：
  - `*_smoke.log`
  - `cloud_new_runtime.log`
  - `cloud_new_runtime.err`
- 确认删除后 `git status --short --untracked-files=normal` 不再出现这些产物。

建议 `.gitignore` 补充：

```gitignore
# Local smoke build output
build_*/

# Local runtime / smoke logs
*.log
*.err
```

注意：如果未来要保留少数可展示日志，不要放根目录原始日志；应放到 `docs/` 中人工整理成摘要。

### 3.2 复核敏感配置和本地样本

任务：

- 确认以下文件不包含真实密钥、cookie、token、签名 URL：

```text
cloud_new/clients/asr_client/asr_client.config.example.json
cloud_new/clients/agent_client/agent_client.config.example.json
cloud_new/clients/tts_client/tts_client.config.example.json
cloud_new/clients/asr_client/client_qwen3_api.py
cloud_new/clients/tts_client/config.py
cloud_new/tests/app/test_app_integration.py
cloud_new/tests/tts_client/test_tts_client_smoke.py
```

- 确认这些本地配置不入库：

```text
cloud_new/configs/agent.env
cloud_new/clients/asr_client/asr_client.config.json
cloud_new/clients/models/
cloud_new/tests/record/
```

- 处理本地语音样本：

```text
cloud_new/clients/tts_client/voice/video1_liangzi.wav
cloud_new/clients/tts_client/voice/voice1_liangzi.txt
```

处理建议：

```text
如果是个人录音/临时 prompt：删除或加入 ignore。
如果是项目 fixture：改成中性命名，放入 tests/fixtures 或 docs/demo_assets，并在 README 说明用途。
```

### 3.3 拆分提交范围

不要把以下内容混成一个提交：

```text
1. 仓库卫生清理：.gitignore、删除日志/build 产物。
2. cloud_new 业务代码改动。
3. device/service 业务代码改动。
4. 文档展示整理。
5. 测试记录/验收摘要。
```

推荐提交顺序：

```text
commit 1: chore: ignore local smoke artifacts
commit 2: docs: add Gitee showcase cleanup checklist
commit 3: cloud: update ASR/TTS client integration
commit 4: service: update AI playback diagnostics
commit 5: docs: refresh public project overview
```

实际提交消息应以最终 diff 为准。

### 3.4 明确当前完成边界

推送前 README 和展示文档必须明确：

```text
已完成：
- ESP32-S3 三页面 UI：Home / Game / Info。
- ButtonService / NetworkService / SensorService / TimeService 基础链路。
- Wi-Fi APSTA 配网到 STA 连接。
- 设备侧 cloud_protocol / cloud_transport / ws_client 协议链路。
- AudioService 输入/输出 token 租约模型。
- AIService 接入 cloud_new，支持 session / turn / TTS 下行播放。
- cloud_new 已完成多轮对话、对话打断、超时退出、主动退出等关键场景。

仍在推进或需要展示时说明：
- SRService 真实 Wake/VAD 全链路仍需继续完善和长期实机验证。
- 设备普通固件上电后的完整语音闭环需要最终验收记录。
- 端云建议拆成两个仓库分别展示，当前仓库整理时要明确边界。
```

不要把“已经有设计/模块能力”描述成“所有产品化细节都已完成”；但也不要低估当前进度，关键 AI 对话控制场景已经完成，应在 README 和验收摘要中明确写出来。

## 4. P1：展示文档整理

### 4.1 增强根 README

任务：更新 `README.md` 为求职展示入口。

建议结构：

```text
1. 项目一句话介绍
2. 实物/截图/视频入口
3. 核心功能
4. 技术亮点
5. 系统架构图
6. 当前完成状态
7. 快速开始
8. 文档导航
9. 面试可讲点
10. 后续计划
```

建议重点突出：

```text
ESP32-S3 + 400x300 1bit 反射屏
LVGL 页面系统
Service / AppCore / UI 分层
APSTA 配网门户
RTC + SNTP 时间链路
SHTC3 传感器链路
AudioService token 租约模型
cloud_new WebSocket 音频协议
端云 AI 语音交互闭环设计
```

### 4.2 新增 docs 文档导航

建议新增：

```text
docs/README.md
```

内容按用途分组：

```text
产品与需求：PRD、业务需求
架构设计：TECHNICAL_DESIGN、App与Service逻辑架构梳理、设计开发要求
模块说明：Service 各模块说明、cloud_new client/app/pipeline 说明
测试验收：测试策略、验收记录、smoke 摘要
归档资料：历史计划、Review 与整改意见
```

目标：面试官进入 `docs/` 后不会迷路。

### 4.3 新增展示总览文档

建议新增：

```text
docs/项目展示说明.md
```

内容建议：

```text
项目背景
产品目标
端侧架构
云端架构
关键链路：配网、传感器/时间、AI 音频 turn、TTS 播放
工程亮点
当前状态
可演示路径
```

这份文档比设计文档更短，更面向“快速理解项目价值”。

### 4.4 新增验收摘要

建议新增：

```text
docs/项目验收记录.md
```

不要贴原始日志，整理成表格：

```text
验证项 | 验证方式 | 结果 | 证据摘要 | 备注
```

建议覆盖：

```text
idf.py build
Home/Game/Info 页面切换
BOOT 单击/双击/长按
Info 页 KEY 长按配网
APSTA 配网到 STA
SHTC3 温湿度
PCF85063/SNTP 时间
AudioService smoke
Cloud protocol smoke
ws_client smoke
AIService cloud_new smoke
cloud_new Python tests
```

### 4.5 整理过程型文档

当前 `docs` 下有多份开发计划、架构 Review、整改意见。它们有价值，但不应全部塞到 README 主入口。

建议：

```text
核心入口保留：
- PRD.md
- TECHNICAL_DESIGN.md
- UI_SPEC.md
- 设备接入--业务需求.md
- 设备接入--设计开发要求.md
- 设备接入--App与Service逻辑架构梳理.md

过程资料归档到 docs/archive/ 或在 docs/README.md 中标为“开发过程归档”：
- 各类开发计划
- 阶段性 Review
- 整改意见
- 历史测试计划
```

## 5. P1：源码结构与模块说明整理

### 5.1 补齐 Service 总览

建议新增或完善：

```text
components/service/SERVICE_OVERVIEW.md
```

内容：

```text
Service 层原则
每个 Service 的职责
事件 / snapshot / callback 模型
AudioService token 租约模型
NetworkService APSTA 配网模型
SRService 与 AIService 边界
哪些逻辑不放 Service：页面跳转、按钮业务语义、UI 文案策略
```

### 5.2 统一模块说明命名

当前已有模块说明散落在各目录，例如：

```text
components/service/src/ai/AI_SERVICE_MODULE.md
components/display/DISPLAY_MODULE.md
```

建议统一规则：

```text
每个重要模块一个 *_MODULE.md 或 README.md。
命名尽量一致。
根 README / docs/README.md 能跳转到这些模块说明。
```

### 5.3 清理或说明临时 smoke 入口

当前有很多 smoke build 目录，说明测试过程比较丰富，但最终仓库中应只保留：

```text
测试源代码
测试开关说明
运行命令
摘要记录
```

不保留：

```text
build 目录
固件 bin
串口完整 log
临时运行输出
```

如果存在临时测试宏，应标注用途或收敛为正式 Kconfig / test component 开关。

## 6. P1：端云分仓与 cloud_new 展示整理

### 6.1 推荐将设备侧和 cloud_new 拆成两个仓库

用户补充意见：设备侧代码和 `cloud_new` 代码分为两个代码仓库更合适。这个判断是合理的，建议作为当前整理任务的主路线。

推荐仓库：

```text
pixel-soul-manga-esp32
  定位：设备侧固件仓库。
  内容：ESP-IDF 工程、components、设备侧 docs、设备侧协议/client、设备验收记录。

pixel-soul-cloud-new
  定位：云端 AI 服务仓库。
  Gitee 地址：https://gitee.com/zhengtongyi/pixel-soul-cloud-new.git
  内容：cloud_new Python 服务、ASR/Agent/TTS clients、VoicePipeline、云端 tests、云端部署/验收文档。
```

`pixel-soul-cloud-new` 已在 Gitee 创建，当前可按“本地整理干净 cloud_new 独立目录 -> 本地 `git init` -> 添加远端 -> 推送”的方式发布。由于远端已存在初始提交，第一次推送前需要先处理远端已有 `LICENSE` 提交：推荐本地克隆该空仓库，再把整理后的 cloud_new 内容复制进去提交，避免本地历史和远端初始提交冲突。

建议云端仓库准备方式：

```text
1. git clone https://gitee.com/zhengtongyi/pixel-soul-cloud-new.git
2. 将当前项目中的 cloud_new/ 源码、测试、文档复制到该仓库。
3. 删除或忽略真实 env、models、tests/record、日志、输出音频、本地样本。
4. 补 README.md、.gitignore、.env.example、requirements.txt 或 pyproject.toml。
5. 补 scripts/install.sh、scripts/run_dev.sh、scripts/run_tests.sh。
6. 补 Dockerfile、docker-compose.yml、.dockerignore。
7. 在 WSL Ubuntu-24.04-PIXEL 中验证 venv 开发启动和默认 mock tests。
8. 验证 docker compose up --build 可一键启动。
9. 提交并推送到 Gitee。
```

如果后续需要保留当前 monorepo 中 cloud_new 的提交历史，可以再评估 `git subtree split` 或 `git filter-repo`；当前求职展示目标下，推荐用干净云端仓库重新提交。

分仓后设备侧仓库不应继续保留完整 `cloud_new/` 目录，只保留必要说明：

```text
README：云端实现见 pixel-soul-cloud-new。
docs：保留端云协议摘要和设备侧接入要求。
代码：保留设备侧 cloud_protocol / cloud_transport / ws_client / AIService。
```

分仓后云端仓库应补自己的入口：

```text
README：说明 cloud_new 是 ESP32 设备的云端 AI 服务。
测试策略：说明 mock 测试、real smoke、record 忽略规则。
协议文档：说明 WebSocket JSON + binary PCM 上下行协议。
安全说明：不向设备暴露第三方 API Key / agent_session_key。
```

### 6.2 设备侧仓库中的 cloud_new 处理

如果决定分仓，当前设备侧仓库应执行：

```text
1. 将 cloud_new/ 迁出到独立仓库 pixel-soul-cloud-new。
2. 设备侧 README 删除 cloud_new 代码目录入口，改为外部仓库链接。
3. 设备侧 docs 只保留端云协议、设备接入要求、验收摘要。
4. .gitignore 保留 cloud_new/ 或删除 cloud_new 相关规则，取决于是否还会在本地联调时放置该目录。
```

推荐保守做法：设备侧 `.gitignore` 继续忽略 `cloud_new/`，避免本地联调目录误入库。

```gitignore
# Local cloud backend checkout for device/cloud integration debug
cloud_new/
```

如果还想保留少量 cloud_new 文档副本，不建议复制完整代码；可以在 `docs/` 中写一页 `端云协议摘要.md`。

### 6.3 cloud_new 独立仓库 README

云端仓库建议新增或完善：

```text
cloud_new/README.md
```

内容：

```text
cloud_new 是什么
模块结构：app / clients / pipeline / audio / scripts / tests
启动方式
配置方式
默认 mock 测试
真实 provider smoke 测试
设备侧 WebSocket 协议入口
已完成场景：多轮对话、对话打断、超时退出、主动退出
安全边界：不向设备暴露第三方 API Key / agent_session_key
```

### 6.4 cloud_new 测试记录摘要化

当前 `cloud_new/tests/record/` 已被 `.gitignore` 忽略，这是合理的。

建议把关键测试结果汇总到云端仓库文档：

```text
cloud_new/测试验收摘要.md
```

或设备侧只保留链接和摘要：

```text
docs/项目验收记录.md
```

摘要即可，不提交原始 record。

### 6.5 cloud_new 运行环境与一键部署计划

当前 cloud_new 主要运行在 WSL 的 `Ubuntu-24.04-PIXEL` 实例中。独立云端仓库应同时支持两条路径：

```text
开发调试：WSL Ubuntu-24.04-PIXEL + Python venv + scripts/install.sh。
一键部署：Dockerfile + docker-compose.yml，作为公开展示主推路径。
```

推荐云端仓库补充：

```text
README.md
.env.example
requirements.txt 或 pyproject.toml
Dockerfile
docker-compose.yml
.dockerignore
scripts/install.sh
scripts/run_dev.sh
scripts/run_tests.sh
scripts/docker_up.sh
scripts/docker_down.sh
docs/环境搭建说明.md
docs/部署说明.md
docs/测试验收摘要.md
docs/端云协议说明.md
```

`install.sh` 建议职责：

```text
1. 检查 Python 版本。
2. 创建 .venv。
3. 升级 pip。
4. 安装 requirements.txt / pyproject 依赖。
5. 默认可使用阿里云 PyPI 镜像，允许通过环境变量覆盖。
6. 提示复制 .env.example 为 .env。
7. 不写入真实 API Key、cookie、token、agent_session_key。
```

`run_dev.sh` 建议职责：

```text
1. 激活 .venv。
2. 加载 .env。
3. 启动 cloud_new 服务。
4. 默认使用 mock ASR / mock TTS / mock Agent provider。
```

`run_tests.sh` 建议职责：

```text
1. 激活 .venv。
2. 默认只运行不依赖真实第三方 provider 的 mock tests。
3. 真实 ASR/TTS/Agent smoke 必须通过显式环境变量开启。
4. 测试输出只写摘要，不提交原始 record/log/audio 输出。
```

Docker / Compose 建议职责：

```text
1. 固定 Python 运行版本和系统依赖。
2. 安装 cloud_new 依赖。
3. 加载 .env 或环境变量。
4. 映射服务端口。
5. 默认 mock provider，可在 .env 中切换真实 provider。
6. 不把模型权重、真实 .env、测试 record、输出 wav/pcm 打进镜像。
```

推荐 README 中暴露两组命令：

```bash
# WSL / Ubuntu 开发调试
./scripts/install.sh
cp .env.example .env
./scripts/run_dev.sh

# Docker 一键部署
cp .env.example .env
docker compose up --build
```

优先级建议：

```text
P0：.env.example、requirements.txt、scripts/install.sh、scripts/run_dev.sh、scripts/run_tests.sh。
P1：Dockerfile、docker-compose.yml、.dockerignore。
P1：docs/环境搭建说明.md、docs/部署说明.md、docs/测试验收摘要.md。
P2：如果后续引入本地大模型/GPT-SoVITS，再拆独立 compose service，不要一开始塞进主服务镜像。
```



## 7. P2：仓库体积与依赖策略

### 7.1 managed_components 是否入库

结论：**可以不入库，而且对求职展示更推荐不入库**。当前项目已经具备 ESP-IDF Component Manager 还原依赖的基础：

```text
main/idf_component.yml
  - idf >= 5.5.0
  - espressif/button ^4.1.6
  - espressif/esp_codec_dev ^1.5.7
  - espressif/esp-sr ^2.4.0
  - lvgl/lvgl 9.4.0

dependencies.lock
  - 锁定解析后的直接/间接依赖版本
  - target = esp32s3
  - idf = 5.5.3
```

因此其他开发者 clone 后，在 ESP-IDF v5.5.x 环境中执行 `idf.py build`，理论上会根据 `main/idf_component.yml` 和 `dependencies.lock` 自动下载 `managed_components/`。

推荐策略：

```text
不提交 managed_components/。
提交 main/idf_component.yml。
提交 dependencies.lock。
README 中说明首次构建会自动拉取 managed components。
```

优点：

```text
- 仓库显著变小。
- 项目代码不会被第三方源码淹没。
- 更符合 ESP-IDF Component Manager 的常规用法。
- Gitee 展示时更容易看清你自己写的 components/main/cloud protocol 代码。
```

风险和前提：

```text
- 首次构建需要联网访问 ESP Component Registry。
- 国内网络可能访问慢，需要在 README 中给出代理/镜像提示或说明需网络环境。
- 如果某个 managed component 版本未来下架，依赖恢复会受影响；dependencies.lock 可降低但不能完全消除该风险。
- esp-sr / lvgl 等依赖较大，首次下载耗时较长。
```

验证方式：

```text
1. 在干净目录 clone 设备侧仓库。
2. 确认没有 managed_components/。
3. 激活 ESP-IDF v5.5.3 PowerShell 环境。
4. 执行 idf.py build。
5. 确认 managed_components/ 自动生成。
6. 确认 build 成功。
```

建议 `.gitignore` 补充：

```gitignore
# ESP-IDF Component Manager output
managed_components/
```

注意：如果当前 `managed_components/` 已经被 git 跟踪，仅添加 `.gitignore` 不会自动停止跟踪，需要单独执行一次移出索引操作：

```powershell
git rm -r --cached managed_components
```

这一步会影响大量文件，应单独提交，并在提交前完成干净 clone 构建验证。

### 7.2 assets / firmware / tools 的展示策略

当前 `.gitignore` 忽略：

```text
assets/
firmware/
tools/
```

如果要做求职展示，建议不要把所有本地资产放开提交，而是：

```text
保留 docs 中的截图/架构图/验收摘要。
固件 bin 不入库。
工具脚本只提交可复现、无本地路径、无密钥的脚本。
```

## 8. P1：设备侧编译、烧录环境说明

设备侧仓库用于求职展示时，必须补充可复现的 ESP-IDF 环境搭建、编译、烧录和串口监视说明。设备侧不主推 Docker，推荐直接使用 Windows + ESP-IDF PowerShell；WSL/Linux 可作为编译参考，但 Windows 下烧录串口更直接。

### 8.1 README / docs 应补充的设备侧环境信息

建议在根 `README.md` 或新增 `docs/环境搭建说明.md` 中补充：

```text
开发系统：Windows 10/11
ESP-IDF：v5.5.3
目标芯片：ESP32-S3
推荐终端：ESP-IDF PowerShell
依赖恢复：ESP-IDF Component Manager
依赖清单：main/idf_component.yml
锁定版本：dependencies.lock
```

### 8.2 设备侧构建命令

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
```

说明：

```text
本仓库不提交 managed_components/。
首次构建时 ESP-IDF Component Manager 会根据 main/idf_component.yml 和 dependencies.lock 自动下载依赖组件。
如果国内网络访问 ESP Component Registry 较慢，应在 README 中说明需要可访问网络或代理环境。
```

### 8.3 设备侧烧录与串口监视命令

```powershell
idf.py -p COMx flash
idf.py -p COMx monitor
idf.py -p COMx flash monitor
```

其中 `COMx` 替换为实际串口，例如 `COM6`。README 中应说明 `Ctrl + ]` 可退出 monitor。

### 8.4 设备侧环境文档验收标准

```text
1. 新开发者能知道需要安装 ESP-IDF v5.5.3。
2. 新开发者能理解 managed_components/ 为什么不在仓库中。
3. 新开发者能根据 README 完成 idf.py build。
4. 有设备时能根据 README 完成 flash monitor。
5. 文档不包含本机私有路径之外的必要示例；如使用 C:\Espressif 示例，应说明这是 ESP-IDF 安装器默认路径。
```

## 9. P2：安全与公开仓库检查

推送前做一次关键字检查，不输出密钥内容，只确认是否存在真实值：

```text
API_KEY
SECRET
TOKEN
COOKIE
Authorization
OSSAccessKeyId
Signature
agent_session_key
DASHSCOPE_API_KEY
MODELSCOPE
OPENAI_API_KEY
```

处理原则：

```text
示例配置只能保留占位符。
真实 env 不入库。
签名 URL 不入库。
测试输出只留摘要。
设备侧不得保存第三方 AI API Key。
设备侧不得暴露 agent_session_key。
```

## 10. P2：最终验证清单

推送前至少完成：

```text
1. git status 干净或只剩计划提交文件。
2. 未跟踪文件中没有 build/log/env/model/voice 临时产物。
3. 设备侧仓库不包含 cloud_new 完整代码目录，只保留协议摘要或外部仓库链接。
4. managed_components/ 不入库，干净 clone 后可由 idf.py build 自动拉取。
5. idf.py build 通过。
6. cloud_new 独立仓库默认测试通过。
7. 多轮对话、对话打断、超时退出、主动退出等关键 AI 场景已写入验收摘要。
8. README 可在 3 分钟内说明项目价值。
9. docs/README.md 能导航到关键文档。
10. 无真实密钥、签名 URL、个人环境文件。
```

ESP-IDF 构建命令：

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
```

cloud_new 测试建议按项目脚本实际情况执行，默认测试应避免依赖真实第三方 provider；真实 ASR/TTS/Agent smoke 用 env 开关单独跑，结果只写摘要。

## 11. 推荐执行顺序

```text
第一步：确定公开仓库边界
  - 设备侧仓库：保留 ESP-IDF 固件、components、设备侧 docs、设备侧协议/client。
  - cloud_new 仓库：迁出 Python 云端服务、clients、pipeline、tests、云端文档。
  - 云端 Gitee 仓库已建立：https://gitee.com/zhengtongyi/pixel-soul-cloud-new.git。
  - 两个 README 互相链接，不重复提交完整代码。

第二步：仓库卫生
  - 补 .gitignore。
  - 删除 build_* 和 *.log / *.err。
  - 处理本地 voice 样本。
  - 确认 env/config/model/record 不入库。
  - 设备侧仓库忽略 cloud_new/ 本地联调目录。

第三步：依赖瘦身与环境说明
  - managed_components/ 不入库。
  - 保留 main/idf_component.yml 和 dependencies.lock。
  - 设备侧 README / docs 补 ESP-IDF v5.5.3 编译、烧录、串口监视说明。
  - 用干净 clone 验证 idf.py build 能自动下载依赖并编译通过。

第四步：提交范围整理
  - 分组 review 当前 modified 文件。
  - 业务改动、文档改动、清理改动分开提交。

第五步：展示文档
  - 更新 README。
  - 新增 docs/README.md。
  - 新增 docs/项目展示说明.md。
  - 新增 docs/项目验收记录.md。
  - 明确已完成多轮对话、打断、超时退出、主动退出等关键场景。

第六步：模块说明与云端部署入口补齐
  - 补 Service 总览。
  - 设备侧仓库补端云协议摘要。
  - cloud_new 独立仓库补 cloud_new README。
  - cloud_new 独立仓库补 .env.example、install.sh、run_dev.sh、run_tests.sh。
  - cloud_new 独立仓库下阶段补 Dockerfile、docker-compose.yml、.dockerignore；Docker Compose 不阻塞本阶段推送。
  - 模块文档统一入口。

第七步：验证
  - idf.py build。
  - 设备基础 smoke。
  - 设备侧 AIService/cloud_new 联调 smoke 摘要。
  - cloud_new 独立仓库默认测试。
  - 必要 real smoke。

第八步：推送前最终检查
  - git status。
  - 敏感关键词扫描。
  - README 链接检查。
  - Gitee 页面预览。
```

## 12. 推荐最小完成集

如果时间有限，先完成这 14 项即可推送一个清晰版本：

```text
1. 决定并执行端云分仓：设备侧仓库不提交完整 cloud_new/，cloud_new 迁出独立仓库。
2. 云端仓库使用已创建的 Gitee 地址：https://gitee.com/zhengtongyi/pixel-soul-cloud-new.git。
3. 补 .gitignore：build_*/、*.log、*.err、managed_components/、必要时 cloud_new/。
4. 清理根目录 build_* smoke 目录和 *.log/*.err。
5. 处理 cloud_new/clients/tts_client/voice 下本地样本。
6. managed_components/ 移出 git 索引，只保留 main/idf_component.yml 和 dependencies.lock。
7. 用干净 clone 验证 idf.py build 能自动下载依赖并编译通过。
8. 设备侧 README / docs 补 ESP-IDF v5.5.3 编译、烧录、串口监视说明。
9. cloud_new 独立仓库补 .env.example、install.sh、run_dev.sh、run_tests.sh。
10. cloud_new 独立仓库补 Dockerfile、docker-compose.yml、.dockerignore，验证 docker compose up --build。
11. 新增 docs/README.md。
12. 新增 docs/项目展示说明.md。
13. 新增 docs/项目验收记录.md，写入多轮对话、打断、超时退出、主动退出等关键场景。
14. 更新根 README 的展示路线、分仓链接和完成边界。
```

这样即使后续功能还没全部完成，仓库也会呈现为：

```text
目标明确
架构清楚
边界诚实
测试有记录
临时产物干净
适合面试官快速阅读
```
