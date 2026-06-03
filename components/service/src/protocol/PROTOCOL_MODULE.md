# Protocol 模块说明

## 1. 模块定位

`Protocol` 是 AI Session WebSocket 抽象协议的 JSON 构建与解析模块。

它只负责：

```text
- 构建 Client -> Server JSON message
- 解析 Server -> Client JSON message
- 校验 JSON object、type、必填字段、字段类型和固定音频格式
- 把协议错误转换为 protocol_error_t
```

它不负责：

```text
- 不建立或关闭 WebSocket
- 不发送或接收 WebSocket frame
- 不处理 binary audio frame
- 不维护 active session / active turn / output context
- 不判断第一帧是否为 session_start
- 不控制 SRService、AudioService、页面或按键
- 不连接 ASR、Agent、TTS 或任何 provider
```

模块源码：

```text
include/protocol.h
src/protocol/protocol.c
src/protocol/test/test_protocol.c
```

## 2. 对外接口

### 2.1 构建消息

```c
esp_err_t protocol_build_session_start(const char *client_id,
                                       const char *trace_id,
                                       char *out,
                                       size_t out_size,
                                       size_t *out_len);

esp_err_t protocol_build_wake_start(const char *session_id,
                                    const char *trace_id,
                                    const char *reason,
                                    bool cold_start_warmup,
                                    char *out,
                                    size_t out_size,
                                    size_t *out_len);

esp_err_t protocol_build_session_close(const char *session_id,
                                       const char *trace_id,
                                       const char *reason,
                                       char *out,
                                       size_t out_size,
                                       size_t *out_len);

esp_err_t protocol_build_turn_terminate(const char *session_id,
                                        const char *turn_id,
                                        const char *trace_id,
                                        const char *reason,
                                        char *out,
                                        size_t out_size,
                                        size_t *out_len);

esp_err_t protocol_build_error(const protocol_error_t *error,
                               const char *session_id,
                               const char *turn_id,
                               const char *trace_id,
                               char *out,
                               size_t out_size,
                               size_t *out_len);
```

语义：

```text
protocol_build_session_start()
  -> 构建 session_start
  -> 带 protocol_version / client_id / 固定 input/output media config

protocol_build_wake_start()
  -> 构建 wake_start
  -> 表达本地唤醒已发生，可带 reason 和 cold_start_warmup

protocol_build_session_close()
  -> 构建 session_close
  -> 表达当前 session 结束原因

protocol_build_turn_terminate()
  -> 构建 turn_terminate
  -> 表达当前 turn 被设备侧主动终止，session 继续保持 active

protocol_build_error()
  -> 构建 error
  -> 用于上报协议错误或诊断错误
```

注意：

```text
- 调用方提供 out buffer。
- out_len 是 WebSocket text frame 应发送的长度，不包含末尾 '\0'。
- 返回 ESP_OK 后，out 才可交给 websocket_task_send_json()。
- buffer 建议使用 PROTOCOL_JSON_MAX_LEN。
```

### 2.2 解析消息

```c
esp_err_t protocol_parse_text(const char *json,
                              size_t len,
                              protocol_message_t *out,
                              protocol_error_t *error);
```

语义：

```text
protocol_parse_text()
  -> 解析 WebSocket text frame
  -> 成功时填充 protocol_message_t
  -> 失败时填充 protocol_error_t
```

当前解析的 Server -> Client 消息：

```text
session_start_ack
turn_new
output_text
turn_done
session_close
error
turn_terminate_ack
```

`session_start`、`wake_start` 和 `turn_terminate` 是 Client -> Server 消息，当前固件端只构建，不作为服务端下行消息解析。

## 3. 核心结构体

```c
typedef struct {
    protocol_msg_type_t type;
    bool accepted;
    char client_id[64];
    char session_id[64];
    char turn_id[64];
    char trace_id[64];
    char reason[32];
    int chunk_index;
    char text[256];
    double confidence;
    int output_text_chunks;
    int output_binary_chunks;
    protocol_media_config_t input_media_config;
    protocol_media_config_t output_media_config;
    protocol_error_t error;
} protocol_message_t;
```

设计取舍：

```text
- 使用定长数组承载 ID 和文本，避免把 cJSON* 或堆内存所有权暴露给上层。
- 解析到超长字符串时返回 invalid_message。
- protocol_message_t 是解析结果，不是 session 状态对象。
```

## 4. 固定媒体格式

当前协议确认固定音频 profile：

```text
media_type       = audio
format           = pcm_s16le
sample_rate      = 16000
channels         = 1
bits_per_sample  = 16
```

`session_start` 构建时总是写入该 profile。

`session_start_ack` 解析时必须确认 input/output media config 都匹配该 profile；不匹配返回：

```text
error.code = invalid_media_config
```

## 5. 与 WebSocketTask 的组合方式

发送方向：

```text
AI Session owner
  -> protocol_build_session_start()
  -> websocket_task_send_json()
  -> WebSocket text frame
```

接收方向：

```text
WebSocket text frame
  -> WebSocketTask
  -> WEBSOCKET_RX_JSON
  -> AI Session owner
  -> protocol_parse_text()
```

音频方向不经过 protocol：

```text
上行 PCM
  -> audio_tx_ringbuf
  -> WebSocketTask
  -> binary frame

下行 binary audio
  -> WebSocketTask
  -> audio_rx_ringbuf
  -> AudioService 播放路径
```

`Protocol` 不知道 WebSocketTask 的 queue、ringbuf 或 task state；二者通过上层 AI Session owner 组合。

## 6. 典型业务流

```text
WebSocket connect
  -> protocol_build_session_start()
  -> websocket_task_send_json()
  -> protocol_parse_text(session_start_ack)
  -> protocol_build_wake_start()
  -> websocket_task_send_json()
  -> 上层允许 WebSocketTask 发送 binary input audio
  -> protocol_parse_text(turn_new)
  -> protocol_parse_text(output_text)
  -> binary output audio 进入 audio_rx_ringbuf
  -> protocol_parse_text(turn_done)
  -> protocol_build_turn_terminate() 或继续下一 turn
  -> protocol_build_session_close() 或 protocol_parse_text(session_close)
```

`Turn New` 是强边界，但旧 turn 的丢弃、active output context 的切换由 AI Session owner 处理，不在 protocol 模块处理。

## 7. 错误处理

常见返回：

```text
ESP_OK                成功
ESP_ERR_INVALID_ARG   入参为空或不合法
ESP_ERR_INVALID_SIZE  输出 buffer 不足
ESP_ERR_NO_MEM        cJSON 分配失败
ESP_FAIL              JSON 可读但不符合协议
```

常见 `protocol_error_t.code`：

```text
invalid_json
unsupported_message_type
invalid_message
invalid_media_config
```

`protocol_error_t` 只描述解析失败原因，不会主动发送 error message；是否调用 `protocol_build_error()` 由上层决定。

## 8. 测试入口

测试代码：

```text
src/protocol/test/test_protocol.c
```

测试开关：

```c
#define TEST_PROTOCOL_ENABLED 1
```

## 9. turn_terminate

设备侧 `KEY` 单击在 `SPEAKING` 期间会触发协议级 turn 终止。Session 会先本地停止 TTS、清空旧下行 PCM、关闭 audio publish 并清空已排队上行 PCM、把 `active_turn_id` 置为无效值并回到 `LISTENING`，再发送 `turn_terminate` 通知云端取消当前 turn；本地 UX 不等待 ACK。

```json
{
  "type": "turn_terminate",
  "session_id": "sess_001",
  "turn_id": "turn_002",
  "trace_id": "key_click_interrupt_001",
  "reason": "key_click"
}
```

云端收到后立即使该 turn 失效，并返回 `turn_terminate_ack`：

```json
{
  "type": "turn_terminate_ack",
  "session_id": "sess_001",
  "turn_id": "turn_002",
  "trace_id": "key_click_interrupt_001",
  "accepted": true,
  "reason": "key_click"
}
```

`turn_terminate_ack.accepted=true` 表示云端已接收并使当前 turn 失效，不表示 Agent/TTS provider 已经完全退出。`accepted=false` 表示云端没有终止该 turn，例如 `no_active_turn` 或 `turn_mismatch`；设备侧仍保持本地已停止输出的状态。KEY 后旧 turn 下行通过 `active_turn_id` 不匹配直接忽略，直到新的 `turn_new` 到达。

运行方式与其他组件测试一致：`app_main.c` 在测试宏开启后调用 `test_run_protocol()` 并返回，不启动正常应用。

默认测试只覆盖纯函数构建/解析，不启动网络、不连接 WebSocket、不触发 ASR/TTS/Agent/provider。
