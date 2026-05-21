# AIService 模块说明

## 1. 模块定位

`AIService` 是设备侧 AI 会话 owner，也是当前 SR 事件的唯一消费者。App 只控制 AI 模式开关并消费 AI 状态事件；SRService 保持独立事件源，由 AIService 启停、消费和过滤。

当前主链路：

```text
BOOT long press
  -> AppFlow app_ai_active=true
  -> ai_service_set_enabled(true)
  -> AIService enables SRService
  -> AIService worker stays IDLE

SR WAKE_WORD
  -> AI_CMD_SR_EVENT
  -> AIService worker starts cloud session
  -> connect + hello(cold_start_warmup=true)
  -> wake greeting
  -> LISTENING

SR SPEECH_END/TIMEOUT while LISTENING
  -> AI_CMD_SR_EVENT
  -> sr_service_take_speech_end_audio()
  -> AIService sends audio metadata + PCM
  -> THINKING
  -> audio_chunk / turn_done
  -> SPEAKING / LISTENING

SR SPEECH_END/TIMEOUT while THINKING/SPEAKING
  -> AI_CMD_SR_EVENT
  -> sr_service_take_speech_end_audio()
  -> AIService sends audio purpose=control_probe
  -> cloud ASR confirms stop text
  -> turn_cancelled -> stop playback -> LISTENING

BOOT long press while active
  -> AppFlow app_ai_active=false
  -> ai_service_set_enabled(false)
  -> AIService disables SRService, stops playback, sends end, closes WsClient
  -> IDLE, session_open=false
```

`AIService` 负责：

- 启停 `SRService` 的 active 门控。
- 注册 SR callback，并把 SR 事件转成 worker command。
- 按 AI 状态处理 SR speech：`LISTENING` 上传普通 turn，`THINKING/SPEAKING` 上传 `control_probe`。
- 管理 `session_open/state/session_id/turn_id/generation`。
- 通过 `WsClient` 建立 cloud_new WebSocket 连接。
- 发送 `connect / hello / audio / cancel / end`。
- 接收 `hello_ack / event / audio_chunk / error / disconnect`。
- 调用 `AudioService` 播放 cloud_new 返回的 PCM。
- 用 `recv_watchdog_timeout_ms` 收口长时间无下行进展的会话。
- 维护 `ai_service_snapshot_t`，通过 callback 通知 App/UI。

`AIService` 不负责：

- 不实现 AFE、WakeNet、VAD 或麦克风采集细节。
- 不直接操作 UI。
- 不维护 Wi-Fi 配网状态。
- 不保存 provider key 或 cloud 内部 `agent_session_key`。

## 2. 文件边界

```text
components/service/include/ai_service.h
components/service/src/ai/ai_service.c
components/service/src/ai/ai_service_worker.h
components/service/src/ai/ai_service_worker.c
```

| 文件 | 职责 |
| --- | --- |
| `ai_service.h` | 对外 API、状态、事件、配置和 snapshot。 |
| `ai_service.c` | public API、配置解析、命令队列、SR callback、snapshot/event、session/turn/generation 辅助函数。 |
| `ai_service_worker.h` | worker 内部共享上下文、命令类型和私有辅助接口。 |
| `ai_service_worker.c` | 唯一 WebSocket I/O owner，处理 SR 命令、连接、短轮询 recv、发送音频、播放、cancel/end/watchdog。 |

AppFlow 不包含 `sr_service.h`，也不转发 `SR_SERVICE_EVENT_*`。App 只调用 `ai_service_set_enabled(true/false)`，并消费 `AI_SERVICE_EVENT_*` 更新 Footer。

## 3. Public API

```c
esp_err_t ai_service_init(const ai_service_config_t *config);
esp_err_t ai_service_start(void);
esp_err_t ai_service_set_enabled(bool enabled);
esp_err_t ai_service_start_session(void);
esp_err_t ai_service_stop_session(void);
esp_err_t ai_service_cancel(void);
esp_err_t ai_service_end(void);
esp_err_t ai_service_submit_pcm_turn(const void *pcm, size_t pcm_len, uint32_t duration_ms);
```

主链路使用方式：

- App 激活 AI 模式：`ai_service_set_enabled(true)`。
- App 退出 AI 模式：`ai_service_set_enabled(false)`。
- 唤醒词启动 session：由 AIService 内部消费 `SR_SERVICE_EVENT_WAKE_WORD` 后执行。
- speech 上传：由 AIService 内部消费 `SR_SERVICE_EVENT_SPEECH_END/TIMEOUT` 后执行。

`ai_service_start_session()` 和 `ai_service_submit_pcm_turn()` 保留为窄调试/测试入口，主业务不让 App 直接碰 SR 或 WebSocket。

## 4. 配置

```c
typedef struct {
    const char *cloud_uri;
    const char *device_id;
    uint32_t recv_watchdog_timeout_ms;
    ai_service_event_cb_t event_cb;
    void *event_ctx;
} ai_service_config_t;
```

| 配置 | 当前值/范围 | 含义 |
| --- | --- | --- |
| `cloud_uri` | 默认 `ws://192.168.1.2:8765` | cloud_new WebSocket 地址。 |
| `device_id` | 默认由 Wi-Fi MAC 派生 | 设备连接身份。 |
| `recv_watchdog_timeout_ms` | 默认 `45000`，最大 `120000` | session_open 期间没有真实 cloud frame 的收口时间。 |
| `event_cb` / `event_ctx` | 可为 `NULL` | App/UI 订阅 AI 状态变化。 |

45 秒 watchdog 是设备侧体验兜底。cloud_new 自身 `recv_json` idle timeout 为 60 秒，设备侧更短，可以先回到可控 UI。

## 5. Worker 模型

AIService 保持单 worker、单 I/O owner：

```text
enabled=false:
  handle_worker_disabled()
  xTaskNotifyWait(portMAX_DELAY)

enabled=true + no session/client:
  state=IDLE
  xQueueReceive(command, 1000ms)
  command: SR_EVENT / START / CANCEL / END / SUBMIT

session_open + client exists:
  1. non-blocking xQueueReceive(command)
  2. ws_client_recv_next_timeout(..., 250ms)
  3. real cloud frame -> feed recv watchdog
  4. WS_CLIENT_RESULT_TIMEOUT -> 不喂狗
  5. 45s 无真实 cloud frame -> end(reason="device_recv_watchdog_timeout")
```

设计取舍：

- `WsClient` 只在 worker 内串行使用，避免 App/SR 侧并发 send/recv。
- SR callback 只投递 `AI_CMD_SR_EVENT`，不做网络、播放或长耗时逻辑。
- `SUBMIT_PCM_TURN` 在 worker 内发送后立即回到短轮询 recv，cloud 主动 `disconnect` 能被及时消费。
- 播放长 TTS 时分片写入 AudioService，片间消费 cancel/end 和 SR speech end；BOOT 退出不会被整段音频阻塞，播放打断改为 ASR 文本确认后执行。

## 6. SR 事件消费规则

```text
WAKE_WORD:
  enabled && !session_open -> start cloud session
  otherwise drop

SPEECH_START:
  log only
  不取消当前 turn，不停止播放

SPEECH_END / TIMEOUT:
  session_open && state == LISTENING && client != NULL
    -> sr_service_take_speech_end_audio()
    -> duration >= 500ms
    -> send audio turn
  session_open && state in {THINKING, SPEAKING} && client != NULL
    -> sr_service_take_speech_end_audio()
    -> duration >= 250ms
    -> send audio purpose=control_probe
    -> wait cloud turn_cancelled/control_probe_done
  otherwise
    -> take and release speech audio if present
    -> drop

INTERRUPT:
  drop; 本轮打断入口收敛到 SPEECH_END/TIMEOUT + control_probe

ERROR:
  AI_SERVICE_EVENT_ERROR
```

清 SR event 队列必须由 worker 边界显式执行，不放进 `ai_service_set_listening_state()` 这类 setter。session 开启、wake_done、turn_done、remote turn_cancelled、session end、watchdog、disable/end 收口会清旧 SR event。`SPEECH_START` 不清队列，因为同一段用户语音的 `SPEECH_END/TIMEOUT` 还要用于普通 turn 或 control_probe。

状态 helper 约束：

- `ai_service_set_listening_state()` 只更新 snapshot 并通知 `AI_SERVICE_EVENT_LISTENING`。
- `voice_pipeline_busy` 不是致命错误；设备复用本地 cancel 的 generation 作废语义，清掉当前 turn、保留 session，并用 `AI_SERVICE_EVENT_LISTENING` 显示 `AI Busy`，等待用户重试。
- 需要丢弃旧 SR event 的调用点必须直接写 `ai_service_drain_pending_sr_events()`，让副作用在业务主线上可见。
- `ai_service_cancel()` 保留为公开兼容入口；播放中抢话不再走本地 VAD-start cancel，而是等云端 `control_probe` 文本确认。

### 6.1 播放打断问题记录

播放打断依赖“先录音，再 ASR 文本确认”。SR 在 `THINKING/SPEAKING` 期间产出 `SPEECH_START` 时只记录日志；后续 `SPEECH_END/TIMEOUT` 会把这段 PCM 作为 `purpose=control_probe` 上传到 cloud。Cloud 识别到 `停下 / 别说了 / 太吵了` 等停止短句后返回 `turn_cancelled(reason=stop_text)`，AIService 再取消当前 turn、停止 AudioService output，并回到 `LISTENING`。

2026-05-20 实机问题定位：播放期间只说很短的“停下/别说了”时，本地 AFE/VAD 曾持续输出 `speech=0`，没有产出 `SPEECH_START`，因此旧的 VAD-start cancel 没有机会执行。后续说任意更明显句子时虽然可以触发 `SPEECH_START`，但“只要有声音就取消”容易误触发并打断完整回复。当前策略改为等待 `SPEECH_END/TIMEOUT` 后上传 `control_probe`，由 cloud ASR + stop text 决定是否取消。

## 7. 状态语义

| 状态 | 含义 |
| --- | --- |
| `IDLE` | 无云端 session；AI 模式可已启用，但尚未被唤醒。 |
| `THINKING` | 正在连接、hello warmup，或已上传音频后等待 cloud 下行。 |
| `LISTENING` | 等用户说话；此状态的 SR speech PCM 作为普通用户 turn 上传。 |
| `SPEAKING` | 正在播放 cloud_new 返回的 audio_chunk。 |
| `ERROR` | 服务器异常、连接异常、SR 错误或 watchdog 超时。 |

| 事件 | 用途 |
| --- | --- |
| `AI_SERVICE_EVENT_IDLE` | Footer 进入 AI 等待或默认状态。 |
| `AI_SERVICE_EVENT_LISTENING` | App 显示 `Listening...`。 |
| `AI_SERVICE_EVENT_THINKING` | App 显示等待态。 |
| `AI_SERVICE_EVENT_SPEAKING` | App 知道播放开始。 |
| `AI_SERVICE_EVENT_REPLY_TEXT` | App 显示当前回复文本。 |
| `AI_SERVICE_EVENT_DONE` | 会话正常结束，Footer 回页面提示。 |
| `AI_SERVICE_EVENT_ERROR` | 显示错误并关闭当前 session。 |

## 8. 超时策略

设备侧只保留一个 session recv watchdog：

```text
recv_watchdog_timeout_ms = 45000
```

喂狗规则：

- 收到真实 cloud frame 才喂狗，例如 `hello_ack / event / audio_chunk / error / disconnect`。
- 本地短轮询 `WS_CLIENT_RESULT_TIMEOUT` 不算进展。
- 发送 audio turn 后继续等待真实下行 frame。

触发行为：

```text
state == LISTENING:
  send end(reason="device_recv_watchdog_timeout")
  close client
  state -> IDLE, session_open=false, event DONE

state == THINKING/SPEAKING:
  send end(reason="device_recv_watchdog_timeout")
  close client
  state -> ERROR, message="Timeout"
```

cloud_new 60 秒 idle timeout 是服务端兜底；设备 45 秒 watchdog 是用户体验权威。

## 9. 验证点

Host/static：

- AppFlow/AppCore 不包含 `sr_service.h`，不调用 `sr_service_*`。
- `ai_service.c` 注册 SR callback，并在 `ai_service_set_enabled()` 内调用 `sr_service_set_active(true/false)`。
- `ai_service_worker.c` 是唯一 WebSocket I/O owner。
- SR `SPEECH_END/TIMEOUT` 在 `LISTENING` 上传普通 turn，在 `THINKING/SPEAKING` 上传 `control_probe`，其他状态丢弃并释放 PCM。
- SR `SPEECH_START` 只作为起声日志，不直接取消当前 turn。
- `ai_service_set_listening_state()` 不清 SR 队列；需要清队列的 worker 边界必须显式调用 `ai_service_drain_pending_sr_events()`。

实机 smoke：

- 上电未 BOOT 长按，说唤醒词无 cloud 连接。
- BOOT 长按后 Footer 等待唤醒词，cloud_new 仍无连接。
- BOOT 长按后说唤醒词，AIService 启动 session，播放 greeting，进入 `LISTENING`。
- `LISTENING` 说话后出现 `SR SPEECH_END -> ws send audio start -> THINKING`。
- `THINKING/SPEAKING` 阶段说话，`SPEECH_END/TIMEOUT` 上传 `control_probe`；说“停下/别说了/太吵了”后收到 `turn_cancelled`，再停止播放并回 `LISTENING`。
- BOOT 长按退出后 SR active=false、播放停止、WebSocket 关闭、Footer 回页面提示。
