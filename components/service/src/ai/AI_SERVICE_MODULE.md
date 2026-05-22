# AIService 模块说明

## 1. 模块定位

`AIService` 是设备侧 AI 会话 owner，也是 `SRService` 事件的唯一业务消费者。App 只负责打开/关闭 AI 模式并消费 `AI_SERVICE_EVENT_*` 更新 Footer；App 不直接包含 `sr_service.h`，也不直接收发 WebSocket。

当前流式 ASR 主链路：

```text
BOOT long press
  -> AppFlow app_ai_active=true
  -> ai_service_set_enabled(true)
  -> AIService enables SRService
  -> 不创建 cloud session，不上传音频

SR WAKE_WORD
  -> AI_CMD_SR_EVENT
  -> connect + hello(cold_start_warmup=true)
  -> wake greeting
  -> audio_stream_start
  -> TX worker 持续读取 sr_service_stream_read() 并发送 binary PCM
  -> RX worker 持续接收 asr_partial/asr_final/reply_text/stream PCM/turn_done/turn_cancelled/disconnect

Cloud asr_final
  -> LISTENING 时 cloud 进入 Agent/TTS 并返回 reply_text + 独立连续 binary PCM
  -> THINKING/SPEAKING 时 cloud 只处理短 stop intent
  -> 命中 stop 后下发 turn_cancelled(reason=stop_text)

BOOT long press while active
  -> ai_service_set_enabled(false)
  -> audio_stream_end + end
  -> stop playback, close WsClient
  -> IDLE, session_open=false
```

AIService 负责：

- 启停 `SRService` 的 active 门控；当前主路径启动 SR 时只启 WakeNet，关闭本地业务 VAD。
- 注册 SR callback，并把 SR 事件转成 worker command。
- 管理 `session_open/state/session_id/turn_id/stream_id/generation`。
- 通过 `WsClient` 建立 cloud WebSocket 连接。
- 发送 `connect / hello / audio_stream_start / binary PCM / audio_stream_end / cancel / end`。
- 接收 `hello_ack / event(reply_text/asr/turn) / stream PCM / audio_chunk / error / disconnect`。
- 调用 `AudioService` 播放 cloud 返回的 PCM。
- 用 `recv_watchdog_timeout_ms` 收口长时间无下行进展的会话。

AIService 不负责：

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
| `ai_service_worker.c` | TX/RX worker 主线、连接、流式音频发送、cloud 下行处理、播放、cancel/end/watchdog。 |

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

主链路只由 App 调用：

- 进入 AI 模式：`ai_service_set_enabled(true)`。
- 退出 AI 模式：`ai_service_set_enabled(false)`。
- 唤醒词启动 session：AIService 内部消费 `SR_SERVICE_EVENT_WAKE_WORD`。

`ai_service_start_session()` 和 `ai_service_submit_pcm_turn()` 保留为调试/测试入口。旧 one-shot audio/control_probe 协议仍可作为回滚路径，但不是当前产品主路径。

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
| `cloud_uri` | 默认 `ws://192.168.1.2:8765` | cloud WebSocket 地址。 |
| `device_id` | 默认由 Wi-Fi MAC 派生 | 设备连接身份。 |
| `recv_watchdog_timeout_ms` | 默认 `15000`，最大 `120000` | session_open 期间没有真实 cloud frame 的收口时间。 |
| `event_cb` / `event_ctx` | 可为 `NULL` | App/UI 订阅 AI 状态变化。 |

## 5. Worker 模型

AIService 当前有两个常驻 worker：

```text
TX worker:
  enabled=false -> disabled 收口并等待 notify
  no session/client -> 等待 SR/APP command
  session_open + stream_active -> 短轮询 command queue + sr ringbuf
  ringbuf 有数据 -> ws_client_send_binary_stream_chunk()
  ringbuf 无数据 -> 10ms sleep

RX worker:
  rx_enabled=false -> 等待 notify
  rx_enabled=true -> ws_client_recv_next_timeout(..., 250ms)
  real cloud frame -> feed recv watchdog
  local recv timeout -> 不喂 watchdog
  15s 无真实 cloud frame -> end(reason="device_recv_watchdog_timeout")
```

设计取舍：

- TX/RX 分离后，持续上传音频不会阻塞 cloud 下行事件接收。
- `WsClient` 允许一个发送侧和一个接收侧并行；发送侧用 `send_lock` 保证 JSON/binary 顺序。
- `ai_service_cleanup_runtime()` 先停 RX，再等 RX 退出 recv，最后销毁 WsClient，避免跨 task 释放底层 transport。
- 新主路径下，`reply_text` 只更新 Footer；独立 binary PCM 首帧启动 AudioService output，后续帧连续 write，直到 `turn_done/turn_cancelled/disconnect/end` 收口。
- 旧 `audio_chunk JSON + binary` 仍保留为回滚路径，按单 chunk 启停 output。

## 6. SR 事件消费规则

```text
WAKE_WORD:
  enabled && no session -> start cloud session + audio_stream_start
  session_open && no stream -> audio_stream_start
  stream_active -> drop

SPEECH_START:
  log only
  不取消当前 turn，不停止播放

SPEECH_END / TIMEOUT:
  仅释放 SR 分段 PCM
  不上传普通 turn，不上传 control_probe
  业务音频已由 sr ringbuf 持续进入 TX worker

INTERRUPT:
  drop

ERROR:
  AI_SERVICE_EVENT_ERROR
```

当前产品主路径下，`ai_service_start()` 会用 `enable_vad=false` 启动 SRService；因此 `SPEECH_START/SPEECH_END/TIMEOUT` 通常不会出现。上述分支只作为诊断、测试或回滚配置启用 VAD 时的兜底处理。

播放中打断由 cloud 侧流式 ASR 判断短 stop intent。设备只响应 cloud 下发的 `turn_cancelled(reason=stop_text)`：停止播放、清理当前 turn、回到 `LISTENING`。

## 7. Timeout 策略

设备侧只有一个 session recv watchdog：

```text
recv_watchdog_timeout_ms = 15000
```

喂狗规则：

- 收到真实 cloud frame 才喂狗，例如 `hello_ack / event / stream PCM / audio_chunk / error / disconnect`。
- 本地短轮询 `WS_CLIENT_RESULT_TIMEOUT` 不算进展。
- 触发后 best-effort 发送 `audio_stream_end` 和 `end(reason="device_recv_watchdog_timeout")`。

触发行为：

```text
any session_open state:
  stop playback
  close current cloud session
  state -> IDLE, session_open=false
  AI/SR 总开关保持启用，等待下一次 WakeNet
```

cloud 侧还有两层兜底：45 秒无上行音频触发 `audio_stream_idle_timeout`；120 秒无 ASR 文本触发 `asr_text_timeout`。设备收到这两类 `disconnect` 时按远端会话结束收口。

## 8. 验证点

- BOOT 长按后只启用 AI/SR，不连接 cloud，不上传音频。
- WakeNet 后出现 `connect -> hello -> audio_stream_start -> binary PCM`，串口 `SR service started` 中 `wake=1`，主路径可见 `vad=0`。
- Cloud 下发 `asr_partial/asr_final` 后设备状态可更新。
- Cloud 下发 `reply_text` 后只更新 Footer，不启动播放。
- Cloud 下发独立 binary PCM 后，首帧启动 output，后续帧连续写入；`turn_done/turn_cancelled/disconnect/end` 停止 output。
- Cloud 下发旧 `audio_chunk` 后设备仍可按回滚路径播放 PCM。
- 播放中说“停下/别说了/太吵了”，cloud 下发 `turn_cancelled` 后设备停止播放并回 `LISTENING`。
- 15 秒无真实下行 frame 后设备关闭本轮 session，AI/SR 保持启用。
