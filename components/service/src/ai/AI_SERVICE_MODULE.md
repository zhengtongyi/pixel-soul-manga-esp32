# AIService 模块说明

## 1. 业务职责

`AIService` 是设备侧 AI 会话 owner，负责把 App/SR 侧的唤醒、音频 turn、取消、结束请求串行收口到同一个 worker 中。

当前主链路：

```text
App / SRService
  -> ai_service_activate() / ai_service_submit_pcm_turn() / ai_service_cancel() / ai_service_end()
  -> AIService command queue
  -> ai_service_worker_task
  -> WsClient
  -> cloud_new
  -> audio_chunk / event / error / disconnect
  -> AudioService playback
```

`AIService` 负责：

- 管理 `active/state/session_id/turn_id/generation`。
- 生成设备侧 `session_id` 和 `turn_id`。
- 通过 `WsClient` 建立 cloud_new WebSocket 连接。
- 发送 `connect / hello / audio / cancel / end`。
- 接收 cloud_new 下行 `hello_ack / event / audio_chunk / error / disconnect`。
- 播放 cloud_new 返回的 PCM。
- 维护 `ai_service_snapshot_t`，通过 callback 通知 App/UI。
- 用 `recv_watchdog_timeout_ms` 收口长时间无下行进展的 AI 会话。

`AIService` 不负责：

- 麦克风采集和 VAD，音频 turn 由 `SRService` 提供。
- Wi-Fi 配网和网络状态维护。
- 直接操作 UI。
- 保存 provider key 或 cloud 内部 `agent_session_key`。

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
| `ai_service.c` | public API、配置解析、命令队列、snapshot/event、session/turn/generation 辅助函数。 |
| `ai_service_worker.h` | worker 内部共享上下文和私有辅助接口。 |
| `ai_service_worker.c` | 唯一 WebSocket I/O owner，负责连接、短轮询 recv、发送音频、播放、cancel/end/watchdog。 |

## 3. 配置

`ai_service_config_t` 当前字段：

```c
typedef struct {
    const char *cloud_uri;
    const char *device_id;
    uint32_t recv_watchdog_timeout_ms;
    ai_service_event_cb_t event_cb;
    void *event_ctx;
} ai_service_config_t;
```

关键配置：

| 配置 | 当前值/范围 | 含义 |
| --- | --- | --- |
| `cloud_uri` | 默认 `ws://192.168.1.2:8765` | cloud_new WebSocket 地址。 |
| `device_id` | 默认由 Wi-Fi MAC 派生 | 设备连接身份。 |
| `recv_watchdog_timeout_ms` | 默认 `45000`，最大 `120000` | active session 内 45 秒没有真实 cloud 下行 frame 时收口会话。 |
| `event_cb` / `event_ctx` | 可为 `NULL` | App/UI 订阅 AI 状态变化。 |

为什么这样配置：

- 45 秒是用户体验兜底，覆盖“用户不再说话”“服务器繁忙”“连接假活跃”三类场景。
- cloud_new 自身 `recv_json` idle timeout 为 60 秒，设备侧更短，先让设备回到可控 UI。
- 最大 120 秒只保留为产品上限，避免误配置导致设备长期卡在 AI Footer。

## 4. Worker 模型

`ai_service_worker_task` 是单 worker、单 I/O owner：

```text
inactive:
  xQueueReceive(command, 1000ms)
  -> handle activate/cancel/end/submit

active + client exists:
  1. non-blocking xQueueReceive(command)
  2. ws_client_recv_next_timeout(..., 250ms)
  3. real cloud frame -> feed recv watchdog
  4. local recv timeout -> 不喂狗
  5. 45s 无真实 cloud frame -> end(reason="device_recv_watchdog_timeout")
```

这个模型的目的：

- `WsClient` 不被 AppFlow/SR 侧并发调用。
- `SUBMIT_PCM_TURN` 只投递命令，worker 内发送音频后立即回到短轮询 recv。
- LISTENING 阶段 cloud 主动断开、BOOT 长按退出、设备 watchdog 都能被 worker 及时处理。

## 5. 状态语义

| 状态 | 含义 |
| --- | --- |
| `IDLE` | 非 active，或 active 初始短暂状态。 |
| `THINKING` | 连接、hello warmup、已上传音频后等待 cloud 下行。 |
| `LISTENING` | 等用户说话，SRService 可触发 VAD turn。 |
| `SPEAKING` | 正在播放 cloud_new 返回的 audio_chunk。 |
| `ERROR` | 服务器异常、连接异常或超时错误。 |

主要事件：

| 事件 | 用途 |
| --- | --- |
| `AI_SERVICE_EVENT_LISTENING` | App 更新 Footer，SRService 进入监听策略。 |
| `AI_SERVICE_EVENT_THINKING` | App 显示等待态。 |
| `AI_SERVICE_EVENT_SPEAKING` | App/SRService 知道播放开始，Footer 显示回复文本。 |
| `AI_SERVICE_EVENT_REPLY_TEXT` | App 显示当前回复文本。 |
| `AI_SERVICE_EVENT_DONE` | 会话正常结束，Footer 回页面提示。 |
| `AI_SERVICE_EVENT_ERROR` | 显示错误并退出 active。 |

## 6. 超时策略

设备侧只保留一个会话收口 watchdog：

```text
recv_watchdog_timeout_ms = 45000
```

喂狗规则：

- 收到真实 cloud frame 才喂狗，例如 `hello_ack / event / audio_chunk / error / disconnect`。
- `WS_CLIENT_RESULT_TIMEOUT` 是本地短轮询超时，不算 cloud 进展，不喂狗。
- 发送 audio turn 后会重新进入 active 短轮询，等待 cloud 下行。

触发行为：

```text
state == LISTENING:
  send end(reason="device_recv_watchdog_timeout")
  close client
  state -> IDLE, active=false, event DONE

state == THINKING/SPEAKING/CONNECTING:
  send end(reason="device_recv_watchdog_timeout")
  close client
  state -> ERROR, active=false, message="Timeout"
```

App 层不再维护 `APP_AI_NO_SPEECH_TIMEOUT_MS`。无语音、服务器无响应和连接假活跃统一由 `AIService` worker watchdog 收口。

## 7. 音频 turn

`ai_service_submit_pcm_turn()` 行为：

1. 校验 `pcm != NULL`、`pcm_len > 0`。
2. 限制 `pcm_len <= AI_SERVICE_MAX_UPLOAD_PCM_BYTES`，当前约 11 秒 16k/16-bit/mono PCM。
3. 复制 PCM 到命令对象，投递 `AI_CMD_SUBMIT_PCM_TURN`。
4. worker 在 `LISTENING` 状态下生成 `turn_id`，进入 `THINKING`。
5. worker 发送 `audio` metadata + binary PCM。
6. worker 回到短轮询 recv，等待 `audio_chunk / turn_done / error / disconnect`。

`audio_chunk` 处理：

- 只接受当前 `session_id / turn_id` 对应的 chunk。
- 先更新 snapshot 文本和 `reply_pcm_len`，再发布 `SPEAKING / REPLY_TEXT`。
- 播放期间按 4096 bytes 分片写入 AudioService，并在分片间消费 cancel/end 命令。
- 收到 `turn_done` 后回到 `LISTENING`。

## 8. cancel / end

`cancel`：

- 取消当前 turn，不结束 active session。
- 如果有当前 `turn_id`，发送 `cancel(reason="user_cancel")`。
- 停止播放并回到 `LISTENING`。

`end`：

- 结束 active session。
- 发送 `end(session_id, reason)`，普通用户结束 reason 为 `NULL`。
- watchdog 结束 reason 为 `device_recv_watchdog_timeout`。
- 清理 `WsClient`，进入非 active `IDLE`。

BOOT 长按退出 AI 时，App 只调用 `ai_service_deactivate()`；实际 cloud end 仍由 worker 串行发送，避免 WebSocket 竞态。
BOOT 单击/双击属于页面导航，不直接调用 `AIService`；AI active 时页面切换不应覆盖 AI Footer。

## 9. 验证点

Host/static：

- `ai_service.c` 不直接调用 `ws_client_send_*()` / `ws_client_recv_*()`。
- `ai_service_worker.c` 是唯一 WebSocket I/O owner。
- `ws_client_recv_next_timeout()` 使用短轮询。
- `recv_watchdog_timeout_ms` 默认 45 秒，上限 120 秒。
- AppFlow 不再包含 no-speech timer。

实机 smoke：

- 唤醒后进入 `LISTENING`。
- 正常说话：`SPEECH_END -> submit SR turn -> THINKING -> audio_chunk -> SPEAKING -> turn_done -> LISTENING`。
- 任意 AI active 状态下 BOOT 长按：worker 收到 end，停止播放，清理 `WsClient`，状态变为 `active=false,state=IDLE`。
- 唤醒后不说话：约 45 秒设备发送 `end(reason="device_recv_watchdog_timeout")` 并退出 AI Footer。
- 服务器无响应：约 45 秒进入 `Timeout` 错误。
- cloud_new 主动 `disconnect(idle_timeout)`：设备清理 session，不假活跃。
