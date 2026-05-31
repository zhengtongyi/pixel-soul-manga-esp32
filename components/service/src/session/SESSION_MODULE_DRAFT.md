# Session 模块说明

## Stop reason 补充

- `session_stop()` 保持默认语义：active session 下发送 `session_close(reason="client_request")`，用于通用测试和非 App 专用调用。
- `session_stop_with_reason(reason)` 允许调用方指定 close reason，并使用同一个值作为 `trace_id`。
- AppApplication 的 BOOT 长按主动退出调用 `session_stop_with_reason("user_exit")`，因此协议帧为 `session_close(reason="user_exit")`。

## 1. 模块定位

`Session` 是设备侧 AI Session owner。它负责维护抽象 AI 会话协议中的 session / turn 上下文，并用一套业务状态描述设备侧会话阶段。

当前实现处于 TDD 初版：

```text
- 已建立 Session public API、业务状态模型和 host test 驱动的协议消息处理骨架。
- 已验证 session_start_ack、turn_new、output_text、session_close mismatch、server_busy、timeout 等核心状态转移。
- 已新增 session_adapters.c，将默认真实 adapter 接到 WebSocketTask create/start/notify/send_json 和 SRService streaming gate。
- 已接入 WebSocketTask rx_queue worker、tts_player create/start/clear/stop 生命周期和 close/error/timeout 收口路径。
```

核心边界仍保持：

```text
SRService -> audio_tx_ringbuf -> WebSocketTask -> cloud -> WebSocketTask -> audio_rx_ringbuf -> tts_player/AudioService
```

Session 不逐帧搬运音频；它只决定协议会话、turn 上下文和管道生命周期。

一句话边界：

```text
Protocol 管消息格式；WebSocketTask 管 WebSocket IO 和 ringbuf 搬运；SRService 管 wake 和上行 PCM source；tts_player 管下行 PCM sink；Session 管业务状态、session/turn 上下文和管道开关时机。
```

## 2. 当前文件边界

```text
components/service/include/session.h
  - Session public API、状态、配置、snapshot。

components/service/src/session/session.c
  - 当前实现：状态模型、host test JSON feed、真实 worker rx poll、关键协议消息处理、timeout/mismatch/server_busy 收口。

components/service/src/session/session_internal.h
  - Session 私有 adapter 边界声明，不进入 public API。

components/service/src/session/session_adapters.c
  - 默认真实 adapter：session_adapter_start_transport() 创建 tx/rx queue、创建并启动 WebSocketTask、bind WebSocketTask、notify connect；session_adapter_send_json() 通过 WebSocketTask 发送 JSON；session_adapter_enable_streaming() 调用 SRService streaming gate；close/clear/stop 负责 WebSocketTask 与 TTS 下行资源生命周期。

components/service/src/session/test/
  - Session TDD 测试计划和 Python host 行为测试脚本。
```

`components/service/CMakeLists.txt` 已接入：

```text
src/session/session.c
src/session/session_adapters.c
```

## 3. Public API

### 3.1 配置

```c
typedef struct {
    const char *client_id;
    const char *websocket_uri;
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
    uint32_t server_message_timeout_ms;
    uint32_t json_queue_len;
} session_config_t;
```

字段语义：

```text
client_id
  - 写入 session_start。

websocket_uri
  - 后续真实接入 WebSocketTask 时传给 WebSocketTask。

audio_tx_ringbuf
  - 上行音频管道：SRService 写，WebSocketTask 读。

audio_rx_ringbuf
  - 下行音频管道：WebSocketTask 写，tts_player 读。

server_message_timeout_ms
  - 对应协议中的 client side server_message_timeout。

json_queue_len
  - 后续真实接入 WebSocketTask 时用于创建 tx/rx queue。
```

### 3.2 状态 snapshot

```c
typedef struct {
    session_state_t state;
    bool session_active;
    bool wake_sent;
    bool streaming_enabled;
    bool output_context_active;
    char session_id[PROTOCOL_ID_MAX_LEN];
    char active_turn_id[PROTOCOL_ID_MAX_LEN];
    esp_err_t last_error;
} session_snapshot_t;
```

snapshot 只暴露诊断和业务状态，不暴露内部 queue、task handle、WebSocketTask handle 或播放器对象。

### 3.3 生命周期

```c
esp_err_t session_start(const session_config_t *config);
esp_err_t session_stop(void);
session_snapshot_t session_get_snapshot(void);
```

当前实现语义：

```text
session_start()
  - 校验 config 和 client_id。
  - reset 当前 snapshot。
  - 先调用 session_adapter_start_transport(config)。
  - 默认真实 adapter 会创建 tx/rx queue、创建并启动 WebSocketTask、bind task、notify connect。
  - 使用 protocol_build_session_start() 构造 session_start。
  - 通过 session_send_json() 发送。
  - host-test 构建下发送到 test hook。
  - 非 host 构建下通过 session_adapter_send_json() 转发；默认 adapter 使用 WebSocketTask send_json。

session_stop()
  - active session 下先发送 session_close(reason="client_request")。
  - 关闭 streaming、停止 worker、停止 TTS 下行、关闭 WebSocket transport。
  - reset snapshot 到 IDLE。

session_get_snapshot()
  - 返回当前 Session snapshot。
```

## 4. 单一业务状态模型

Session 只保留一套业务状态：

```c
typedef enum {
    SESSION_STATE_IDLE = 0,
    SESSION_STATE_LISTENING,
    SESSION_STATE_THINKING,
    SESSION_STATE_SPEAKING,
    SESSION_STATE_ERROR,
} session_state_t;
```

### 4.1 IDLE

含义：

```text
- Session 未激活。
- 没有 active session_id。
- wake_start 尚未发送。
- SR streaming 未打开。
- 没有 active turn / output context。
```

进入场景：

```text
- 初始状态。
- session_stop()。
- timeout / close / cleanup 后 reset。
```

当前代码行为：

```text
session_reset_snapshot()
  -> state = SESSION_STATE_IDLE
  -> last_error = ESP_OK
  -> 其他字段清零
```

### 4.2 LISTENING

含义：

```text
- AI Session 已创建。
- session_id 已保存。
- wake_start 已成功发送。
- SR streaming 已允许打开。
- 设备正在上传或准备上传 AFE 后 PCM。
- 等待 Server 识别有效人声并下发 turn_new。
```

进入场景：

```text
session_start_ack accepted=true
  -> protocol_build_wake_start(session_id)
  -> session_send_json(wake_start) 成功
  -> session_enable_streaming(true) 成功
  -> state = LISTENING
```

关键约束：

```text
wake_start 发送成功前，禁止打开 streaming。
```

当前测试覆盖：

```text
test_02_start_to_listening.py
test_03_wake_start_before_streaming.py
```

### 4.3 THINKING

含义：

```text
- Server 已识别到新的有效人声。
- 已收到 turn_new。
- active_turn_id 已更新。
- turn_new.data.text 是用户 ASR 文本。
- 等待 Server 下发 output_text 或下行 binary TTS。
```

进入场景：

```text
turn_new(session_id=current, turn_id=non-empty)
  -> 如果已有 output_context_active，先 clear downlink
  -> active_turn_id = msg.turn_id
  -> output_context_active = true
  -> state = THINKING
```

业务规则：

```text
- turn_new 是强边界。
- 新 turn_new 会替换旧 turn。
- 替换旧 turn 时只清下行播放队列，不关闭上行 streaming。
```

当前测试覆盖：

```text
test_04_turn_new_to_thinking.py
test_06_turn_replacement_clears_downlink.py
```

### 4.4 SPEAKING

含义：

```text
- 已收到当前 turn 的 output_text。
- 设备进入播报阶段。
- output_text 是 Assistant 回复文本，不是 ASR 文本。
- SR streaming 保持开启，继续上传音频，支持用户在播报期间打断。
```

进入场景：

```text
output_text(session_id=current, turn_id=active_turn_id)
  -> output_context_active = true
  -> state = SPEAKING
```

业务规则：

```text
- SPEAKING 不关闭 streaming。
- 本地不因进入 SPEAKING 自动 stop SR。
- 如果 SPEAKING 期间收到新的 turn_new，说明 Server 识别到新有效人声，旧 turn 被替换，Session 清下行并回到 THINKING。
```

当前测试覆盖：

```text
test_05_output_text_to_speaking.py
test_06_turn_replacement_clears_downlink.py
```

### 4.5 ERROR

含义：

```text
- 协议 parse、消息语义、send、streaming 或其他边界错误。
- 当前实现会在部分错误路径设置 state = ERROR。
```

当前进入场景：

```text
- protocol_parse_text() 失败。
- session_start_ack accepted=false 或缺失 session_id。
- build/send wake_start 失败。
- session_enable_streaming(true) 失败。
- 非 server_busy 的 error 消息。
```

后续真实集成时，ERROR 应负责：

```text
- sr_service_set_streaming(false)
- tts_player_clear()/tts_player_stop()
- 尽力发送 session_close 或 error
- websocket_task_close()
- 清理 session / turn context
```

## 5. 消息处理主线

当前 host-test 初版通过 `session_test_feed_json()` 喂入 JSON；真实集成时这些 JSON 将来自 WebSocketTask 的 `WEBSOCKET_RX_JSON`。

### 5.1 session_start

方向：Client -> Server。

触发：`session_start(config)`。

当前行为：

```text
protocol_build_session_start(config->client_id, trace_id="session_start")
  -> session_send_json()
```

真实集成后：

```text
session_start()
  -> 创建 queue / ringbuf 绑定 / WebSocketTask
  -> websocket_task_start()
  -> websocket_task_notify_connect()
  -> connected 后发送 session_start
```

### 5.2 session_start_ack

方向：Server -> Client。

合法条件：

```text
msg.accepted == true
msg.session_id 非空
```

当前行为：

```text
session_start_ack
  -> protocol_build_wake_start(session_id, reason="wake_word", cold_start_warmup=true)
  -> session_send_json(wake_start)
  -> session_enable_streaming(true)
  -> state = LISTENING
  -> session_active = true
  -> wake_sent = true
  -> streaming_enabled = true
  -> save session_id
```

错误行为：

```text
accepted=false 或 session_id 为空
  -> state = ERROR
  -> last_error = ESP_ERR_INVALID_STATE
```

### 5.3 wake_start

方向：Client -> Server。

当前行为：

```text
session_start_ack accepted=true 后立即构造并发送 wake_start。
```

关键约束：

```text
只有 wake_start 发送成功后，Session 才打开 streaming_enabled。
```

这对应协议要求：

```text
binary input audio MUST 发生在同一 session 的 wake_start 之后。
```

### 5.4 turn_new

方向：Server -> Client。

合法条件：

```text
session_active == true
msg.session_id == current session_id
msg.turn_id 非空
```

当前行为：

```text
turn_new
  -> 如果 output_context_active，session_clear_downlink()
  -> active_turn_id = msg.turn_id
  -> output_context_active = true
  -> state = THINKING
```

业务含义：

```text
turn_new.data.text 是用户 ASR 文本。
新的 turn_new 是强边界，会替换旧 turn。
```

### 5.5 output_text

方向：Server -> Client。

合法条件：

```text
session_active == true
msg.session_id == current session_id
msg.turn_id == active_turn_id
```

当前行为：

```text
output_text
  -> output_context_active = true
  -> state = SPEAKING
```

业务含义：

```text
output_text 是 Assistant 回复文本。
它不代表 binary TTS 的开始或结束边界。
```

### 5.6 session_close

方向：双向。

当前收到 Server `session_close` 的行为：

```text
if msg.session_id == current session_id:
    session_reset_snapshot()
else:
    protocol_build_error(code="session_id_mismatch", scope="session")
    session_send_json(error)
    保持当前 session / streaming / state
```

关键约束：

```text
session_id mismatch 不关闭当前 active session。
```

当前测试覆盖：

```text
test_08_mismatch_and_server_busy.py
```

### 5.7 error

方向：双向。

当前处理：

```text
error(code="server_busy", retryable=true)
  -> 保持当前 state / session_active / streaming_enabled
  -> last_error = ESP_OK

其他 error
  -> state = ERROR
  -> last_error = ESP_FAIL
  -> return ESP_FAIL
```

业务含义：

```text
server_busy 表示 Server 暂时繁忙，但 session 仍可用。
```

### 5.8 server_message_timeout

超时检测职责归属：

```text
WebSocketTask
  - 维护 last_rx_frame_ms。
  - 收到 Server text frame 或 binary frame 时刷新活动时间。
  - 连续 rx_idle_timeout_ms 没有收到 Server frame 时投递 WEBSOCKET_RX_IDLE_TIMEOUT。
  - 只投递事件，不主动断开 WebSocket。

Session
  - 不自行维护 server_message_timeout timer。
  - 只消费 WebSocketTask 上报的 idle timeout 事件。
  - 收到 idle timeout 后按协议发送 session_close(reason="server_message_timeout") 并收口管道。
```

当前 host-test 入口：

```c
esp_err_t session_test_feed_websocket_rx(const session_ws_rx_item_t *item);
```

当前行为：

```text
SESSION_WS_RX_IDLE_TIMEOUT
  -> session_close_for_timeout()

session_close_for_timeout()
  -> if session_active:
       protocol_build_session_close(reason="server_message_timeout")
       session_send_json(session_close)
  -> if streaming_enabled:
       session_enable_streaming(false)
  -> session_reset_snapshot()
```

真实集成时的事件映射：

```text
WebSocketTask rx_queue 收到 WEBSOCKET_RX_IDLE_TIMEOUT
  -> 映射为 SESSION_WS_RX_IDLE_TIMEOUT
  -> Session handler
  -> session_close_for_timeout()
```

设计约束：

```text
- 不在 Session 中新增第二套 60s timer。
- 不把 WebSocket recv timeout 当成 session timeout；recv timeout 只是本轮没有 frame。
- 只有 WebSocketTask 的 idle timeout 事件才触发 server_message_timeout 收口。
```

## 6. 音频管道控制原则

### 6.1 上行 audio_tx_ringbuf

```text
SRService 写 audio_tx_ringbuf。
WebSocketTask connected 后读取 audio_tx_ringbuf 并发送 binary。
Session 不逐帧判断 PCM 是否上传。
```

Session 只控制何时允许 SR streaming：

```text
wake_start send success
  -> session_enable_streaming(true)

timeout / stop / close / fatal error
  -> session_enable_streaming(false)
```

host-test 构建下 `session_enable_streaming()` 走测试接缝；默认真实 adapter 调用：

```c
sr_service_set_streaming(true/false)
```

### 6.2 下行 audio_rx_ringbuf

```text
WebSocketTask 收到 cloud binary 后写 audio_rx_ringbuf。
tts_player 从 audio_rx_ringbuf 消费并播放。
Session 不逐帧播放 binary。
```

Session 只在 turn replacement / close / error 时清理下行：

```text
new turn_new while output_context_active
  -> session_clear_downlink()
```

host-test 构建下 `session_clear_downlink()` 走测试接缝；默认真实 adapter 调用：

```c
tts_player_clear()
```

## 7. 当前 TDD 测试覆盖

测试计划：

```text
components/service/src/session/test/SESSION_TEST_PLAN.md
```

已实现脚本：

```text
test_01_initial_state.py
  - 初始状态模型和 CMake 接入。

test_02_start_to_listening.py
  - session_start -> session_start_ack -> wake_start -> LISTENING。

test_03_wake_start_before_streaming.py
  - wake_start 发送失败时不打开 streaming。

test_04_turn_new_to_thinking.py
  - turn_new 进入 THINKING 并保存 active_turn_id。

test_05_output_text_to_speaking.py
  - output_text 进入 SPEAKING，并保持 streaming。

test_06_turn_replacement_clears_downlink.py
  - SPEAKING 中新 turn_new 清下行、更新 turn、保持 streaming。

test_07_timeout_closes_pipeline.py
  - 消费 SESSION_WS_RX_IDLE_TIMEOUT，发送 session_close、关闭 streaming、回 IDLE。

test_08_mismatch_and_server_busy.py
  - session_id mismatch 不关闭当前 session；server_busy 保持 active。

test_09_real_adapter_start_sends_json.py
  - 非 host 路径使用真实 adapter 启动 transport 并发送 session_start。

test_10_real_adapter_streaming_after_wake.py
  - wake_start 成功发送后才打开 SR streaming。

test_11_real_adapters_registered.py
  - 真实 adapter 源文件进入 CMake，并连接 WebSocketTask / SRService API。

test_12_real_adapter_starts_transport_before_json.py
  - session_start() 先启动 transport，再发送 session_start JSON。

test_13_rx_queue_poll_registered.py
  - 私有 adapter 暴露 WebSocket rx queue polling，并映射 JSON / closed / error / timeout。

test_14_websocket_close_error_cleanup.py
  - WebSocket closed/error 事件触发本地 pipeline 收口。

test_15_stop_closes_active_session.py
  - active session 下 session_stop() 发送 session_close(client_request) 并关闭 streaming。

test_16_real_adapter_close_and_tts.py
  - 真实 adapter 关闭 WebSocket transport，并拥有 TTS 下行生命周期。

test_17_session_worker_polls_rx.py
  - ESP-IDF 路径创建 Session worker，轮询 WebSocket rx queue 并交给 Session 状态机处理。

test_18_turn_done_returns_to_listening.py
  - 当前 turn 的 turn_done 清 output context，并保持 streaming 回到 LISTENING。
```

运行方式：

```powershell
Get-ChildItem components\service\src\session\test -Filter test_*.py |
  Sort-Object Name |
  ForEach-Object { python $_.FullName }
```

## 8. 当前未完成事项

当前实现已完成 Session 主链路 tracer bullet；后续按 TDD 继续补强：

```text
- 扩展 mock server / 实机集成测试覆盖更多异常网络和 provider 错误路径。
- 按需要补充播放完成事件或更细粒度的下行播放 snapshot。
- 持续用 host tests 固化启动失败、资源清理和协议 mismatch 行为。
```

## 9. 设计约束

```text
- Session 只保留 IDLE / LISTENING / THINKING / SPEAKING / ERROR 一套业务状态。
- WebSocket connected、session_active、wake_sent、streaming_enabled、output_context_active 是上下文字段，不是对外状态。
- wake_start 发送成功前不允许上传 binary input audio。
- SPEAKING 期间保持 streaming，支持打断。
- turn_new 是强边界，新 turn 替换旧 turn。
- session_id mismatch 不关闭当前 active session。
- server_busy 不关闭 session，也不清管道。
- output_text 不定义 binary audio 边界。
- Session 不逐帧搬运、筛选或修改音频。
```
