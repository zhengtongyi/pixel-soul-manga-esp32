# Pixel Soul Manga 架构摘要

本文档是架构快速摘要。完整技术方案见 `docs/TECHNICAL_DESIGN.md`，云端方案见 `docs/CLOUD_ARCHITECTURE.md`。

## 1. 总体架构

```text
ESP32 Device
  UI Pages
  Controllers
  Services
  Drivers
  ESP-IDF / FreeRTOS / LVGL
      |
      | WebSocket / HTTPS
      v
Pixel Soul Cloud
  Gateway
  Session Manager
  Orchestrator
  ASR / LLM / TTS Adapters
  Device Registry
  Persona Config
```

## 2. 设备端架构

```text
Application Layer
  PageManager / ChatController / GameController / InfoController / PetStateMachine

Service Layer
  EventBus / ButtonService / DisplayService / UIService / SensorService / RTCService
  AudioService / NetworkService / StorageService / AIService

Driver Layer
  RLCD / SHTC3 / PCF85063 / ES8311 / ES7210 / SD / KEY / BOOT / Wi-Fi

Platform Layer
  ESP-IDF / FreeRTOS / LVGL / ESP Components
```

## 3. 核心原则

- 成熟组件负责底层通用能力。
- 自研模块负责产品逻辑和状态流转。
- 所有外部输入都转换为 AppEvent。
- 页面不直接访问底层驱动。
- Chat 不直接访问云端，通过 AIService 和 AIClient。
- P0 使用 MockAIClient，P3 接入 CustomCloudAIClient。

## 4. 关键组件

| 能力 | 组件/模块 |
|---|---|
| 按键 | `espressif/button` + ButtonService |
| UI | LVGL + 1bit UI Components |
| 页面 | PageManager |
| 事件 | EventBus |
| AI | AIService + MockAIClient / CustomCloudAIClient |
| 音频 | AudioService |
| 网络 | NetworkService |
| 存储 | NVS + FATFS/SD |

## 5. 分阶段

| 阶段 | 目标 |
|---|---|
| P0 | 固件产品壳闭环 |
| P1 | 本地外设数据闭环 |
| P2 | 音频与资源闭环 |
| P3 | 自研云端 AI 接入 |
| Cloud P0 | Mock WebSocket Server |
| Cloud P1 | 文本 LLM |
| Cloud P2 | 非流式语音 |
| Cloud P3 | 流式语音 |
