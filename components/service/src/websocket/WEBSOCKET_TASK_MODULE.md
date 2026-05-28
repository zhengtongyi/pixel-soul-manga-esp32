# WebSocketTask 设计开发说明

## 1. 模块定位

`WebSocketTask` 是一个独立的 WebSocket IO pump。

它只负责：

```text
- 等待外部 notify
- 建立 WebSocket 连接
- 发送 WebSocket text frame
- 发送 WebSocket binary frame
- 接收 WebSocket text / binary / close / error
- 把接收结果转发给外部 queue / ringbuf
- 连接关闭或错误后回到挂起状态
```

它不负责：

```text
- 不做 VAD / endpointing / stop intent
- 不做自动重连策略
- 不 reset ringbuf
```

模块源码：

```text
include/websocket_task.h
src/websocket/websocket_task.c
```

## 2. 对外接口

### 2.1 生命周期接口

```c
esp_err_t websocket_task_create(websocket_task_t **out_task, const websocket_task_config_t *config);
void websocket_task_destroy(websocket_task_t *task);

esp_err_t websocket_task_start(websocket_task_t *task);
void websocket_task_notify_connect(websocket_task_t *task);
```

语义：

```text
websocket_task_create()
  - 保存 config
  - 填充默认 timeout / task 参数
  - 初始 state = WS_STATE_DISCONNECTED

websocket_task_start()
  - 创建 FreeRTOS task
  - task 创建后不会立刻连接

websocket_task_notify_connect()
  - 唤醒 DISCONNECTED 状态下挂起的 task
  - 收到 notify 后才尝试连接

websocket_task_destroy()
  - 删除 task
  - 关闭并销毁 transport
  - 释放 websocket_task_t
```

### 2.2 发送控制接口

```c
esp_err_t websocket_task_send_json(websocket_task_t *task,
                                   const char *json,
                                   size_t len,
                                   TickType_t ticks_to_wait);

esp_err_t websocket_task_set_audio_tx_enabled(websocket_task_t *task,
                                              bool enabled,
                                              TickType_t ticks_to_wait);

esp_err_t websocket_task_close(websocket_task_t *task,
                               TickType_t ticks_to_wait);
```

这些接口本质上都是向 `tx_queue` 投递 `websocket_tx_item_t`：

```text
websocket_task_send_json()
  -> WEBSOCKET_TX_JSON
  -> WebSocketTask 发送 text frame

websocket_task_set_audio_tx_enabled(true)
  -> WEBSOCKET_TX_AUDIO_TX_ENABLE
  -> WebSocketTask 开始从 audio_tx_ringbuf 读取并发送 binary

websocket_task_set_audio_tx_enabled(false)
  -> WEBSOCKET_TX_AUDIO_TX_ENABLE
  -> WebSocketTask 停止读取 audio_tx_ringbuf

websocket_task_close()
  -> WEBSOCKET_TX_CLOSE
  -> WebSocketTask 主动关闭连接并回到 DISCONNECTED
```

注意：

```text
- 这些接口只入队，不直接操作 socket。
- 真正的 WebSocket IO 都在 WebSocketTask 自己的 task 上执行。
- 如果当前 task 处于 DISCONNECTED 并正在等待 notify，tx_queue 中的 item 会等下次连接成功后才被处理。
```

### 2.3 状态查询接口

```c
websocket_state_t websocket_task_get_state(const websocket_task_t *task);
esp_err_t websocket_task_get_last_error(const websocket_task_t *task);
```

语义：

```text
websocket_task_get_state()
  - 返回 WS_STATE_DISCONNECTED 或 WS_STATE_CONNECTED

websocket_task_get_last_error()
  - 返回最近一次连接 / 收发 / close 记录的错误原因
```

## 3. 配置结构

```c
typedef struct {
    const char *uri;
    QueueHandle_t tx_queue;
    QueueHandle_t rx_queue;
    ringbuf_handle_t audio_tx_ringbuf;
    ringbuf_handle_t audio_rx_ringbuf;
    uint32_t connect_timeout_ms;
    uint32_t send_timeout_ms;
    uint32_t recv_timeout_ms;
    uint32_t audio_frames_per_loop;
    uint32_t task_stack_size;
    UBaseType_t task_priority;
} websocket_task_config_t;
```

必填项：

```text
uri
  - WebSocket 地址
  - 支持 ws://host[:port][/path]
  - 支持 wss://host[:port][/path]

tx_queue
  - 外部发给 WebSocketTask 的 JSON/control 队列

rx_queue
  - WebSocketTask 发给外部的 JSON/closed/error 队列

audio_tx_ringbuf
  - 外部写入上行 PCM
  - WebSocketTask 读取后发送 binary frame

audio_rx_ringbuf
  - WebSocketTask 写入 cloud 下行 binary audio
  - 外部从这里读取播放数据
```

可选项为 0 时使用默认值：

```text
connect_timeout_ms      -> WEBSOCKET_TASK_CONNECT_TIMEOUT_MS
send_timeout_ms         -> WEBSOCKET_TASK_SEND_TIMEOUT_MS
recv_timeout_ms         -> WEBSOCKET_TASK_RECV_TIMEOUT_MS
audio_frames_per_loop   -> WEBSOCKET_TASK_AUDIO_FRAMES_PER_LOOP
task_stack_size         -> WEBSOCKET_TASK_DEFAULT_STACK_SIZE
task_priority           -> WEBSOCKET_TASK_DEFAULT_PRIORITY
```

## 4. 对外数据通道

WebSocketTask 只通过两类通道与外部交互。

### 4.1 JSON/control：queue

```text
外部 -> tx_queue -> WebSocketTask -> cloud
cloud -> WebSocketTask -> rx_queue -> 外部
```

`tx_queue` item：

```c
typedef enum {
    WEBSOCKET_TX_JSON = 0,
    WEBSOCKET_TX_CLOSE,
    WEBSOCKET_TX_AUDIO_TX_ENABLE,
} websocket_tx_type_t;

typedef struct {
    websocket_tx_type_t type;
    bool enabled;
    size_t len;
    char data[WEBSOCKET_TASK_JSON_MAX_LEN];
} websocket_tx_item_t;
```

含义：

```text
WEBSOCKET_TX_JSON
  - data/len 是要发送的 JSON text
  - WebSocketTask 不解析 JSON

WEBSOCKET_TX_AUDIO_TX_ENABLE
  - enabled 控制是否从 audio_tx_ringbuf 读取上行音频
  - 它不是 cloud 协议帧，只是本地 IO control

WEBSOCKET_TX_CLOSE
  - 主动关闭 WebSocket 连接
  - 关闭后 state 回到 WS_STATE_DISCONNECTED
```

`rx_queue` item：

```c
typedef enum {
    WEBSOCKET_RX_JSON = 0,
    WEBSOCKET_RX_CLOSED,
    WEBSOCKET_RX_ERROR,
} websocket_rx_type_t;

typedef struct {
    websocket_rx_type_t type;
    esp_err_t error;
    size_t len;
    char data[WEBSOCKET_TASK_JSON_MAX_LEN];
} websocket_rx_item_t;
```

含义：

```text
WEBSOCKET_RX_JSON
  - WebSocket text frame 原样复制到 data/len
  - 上层负责解析 JSON 语义

WEBSOCKET_RX_CLOSED
  - peer close 或本地主动 close 后投递

WEBSOCKET_RX_ERROR
  - connect / send / recv / buffer / queue 错误后投递
  - error 保存错误原因
```

### 4.2 binary audio：ringbuf

```text
外部 -> audio_tx_ringbuf -> WebSocketTask -> cloud
cloud -> WebSocketTask -> audio_rx_ringbuf -> 外部
```

当前直接使用 `sr_ringbuf` 原生 API：

```c
rb_read(audio_tx_ringbuf, ...);
rb_write(audio_rx_ringbuf, ...);
```

维护规则：

```text
- audio_tx_ringbuf 只由 WebSocketTask 读取。
- audio_rx_ringbuf 只由 WebSocketTask 写入。
- 上下行不要共用同一个 ringbuf。
- WebSocketTask 不 reset / clear ringbuf。
- WebSocketTask 不关心 ringbuf 背后是否来自 SR。
```

## 5. 状态机

WebSocketTask 只保留两个状态：

```c
typedef enum {
    WS_STATE_DISCONNECTED = 0,
    WS_STATE_CONNECTED,
} websocket_state_t;
```

### 5.1 WS_STATE_DISCONNECTED

语义：

```text
- 当前没有可用连接
- task 挂起等待 notify
- 不轮询 tx_queue
- 不读取 audio_tx_ringbuf
- 不执行 recv
```

进入条件：

```text
- task 初始状态
- connect 失败
- peer close
- transport error
- send error
- 本地主动 close
```

### 5.2 WS_STATE_CONNECTED

语义：

```text
- WebSocket 连接可用
- 每轮固定处理三个动作：
  1. websocket_tx_queue_get()
  2. websocket_audio_tx_ringbuf_get()
  3. websocket_recv_once()
```

## 6. 主循环

主循环固定为极简 `switch`：

```c
while (true) {
    switch (task->state) {
    case WS_STATE_DISCONNECTED:
        websocket_wait_and_connect(task);
        break;

    case WS_STATE_CONNECTED:
        websocket_tx_queue_get(task);
        websocket_audio_tx_ringbuf_get(task);
        websocket_recv_once(task);
        break;

    default:
        websocket_force_close(task);
        task->state = WS_STATE_DISCONNECTED;
        break;
    }
}
```

设计规则：

```text
- 主循环只根据 state 分支。
- 不引入 CONNECTING / CLOSING 状态。
- DISCONNECTED 只等待 notify 并尝试 connect。
- CONNECTED 只做 queue tx、audio tx、recv once。
- 连接失败、收发失败、peer close 都通过 websocket_close_and_disconnect() 回到 DISCONNECTED。
```

## 7. 核心内部函数

### 7.1 websocket_wait_and_connect()

职责：在连接不可用时挂起等待 notify，收到 notify 后尝试连接。

核心行为：

```text
1. audio_tx_enabled = false
2. ulTaskNotifyTake(pdTRUE, portMAX_DELAY)
3. websocket_connect()
4. 成功：last_error = ESP_OK，state = WS_STATE_CONNECTED
5. 失败：post WEBSOCKET_RX_ERROR，state = WS_STATE_DISCONNECTED
```

注意：

```text
- connect 失败后不会自动重连。
- 外部必须再次调用 websocket_task_notify_connect() 才会重新连接。
```

### 7.2 websocket_tx_queue_get()

职责：从 `tx_queue` 取外部控制项并执行。

处理顺序：

```text
WEBSOCKET_TX_JSON
  -> websocket_send_text()
  -> send 失败则 close + error

WEBSOCKET_TX_AUDIO_TX_ENABLE
  -> 更新 audio_tx_enabled

WEBSOCKET_TX_CLOSE
  -> close + closed
```

设计原因：

```text
- JSON/control 优先于 audio。
- 一轮里会尽量清空当前 tx_queue。
- close command 可以及时打断后续 audio tx / recv。
```

### 7.3 websocket_audio_tx_ringbuf_get()

职责：当 `audio_tx_enabled == true` 时，从 `audio_tx_ringbuf` 读取 PCM 并发送 binary frame。

核心行为：

```text
1. 如果 audio_tx_enabled == false，直接返回。
2. 如果 state 已不是 CONNECTED，直接返回。
3. 每轮最多读取 audio_frames_per_loop 次。
4. rb_read(..., 0) 返回 <= 0 表示当前无可发音频，直接返回。
5. websocket_send_binary() 失败则 close + error。
```

设计原因：

```text
- ringbuf 空不是错误。
- 每轮限制 audio frame 数，避免 audio 连续发送导致 recv 饿死。
- 是否打开上行 audio 由外部业务控制，WebSocketTask 不知道 WakeNet / turn 状态。
```

### 7.4 websocket_recv_once()

职责：每轮只接收一次 WebSocket frame，并转发给 queue 或 ringbuf。

处理结果：

```text
WEBSOCKET_FRAME_TEXT
  -> websocket_post_rx_json()
  -> rx_queue 收到 WEBSOCKET_RX_JSON

WEBSOCKET_FRAME_BINARY
  -> rb_write(audio_rx_ringbuf, ...)
  -> binary audio 不进入 rx_queue

WEBSOCKET_FRAME_TIMEOUT
  -> 忽略
  -> 不关闭连接
  -> 不投递事件

WEBSOCKET_FRAME_CLOSED
  -> close + WEBSOCKET_RX_CLOSED

WEBSOCKET_FRAME_ERROR
  -> close + WEBSOCKET_RX_ERROR
```

设计原因：

```text
- recv timeout 只表示当前没有 frame，不代表连接断开。
- text 和 binary 走不同通道，避免音频大块数据挤占 rx_queue。
- 每轮只 recv once，保证主循环持续有机会处理 tx_queue 和 audio_tx_ringbuf。
```

### 7.5 websocket_recv_frame()

职责：把底层 `esp_transport_read()` 结果规范化成内部 `websocket_frame_t`。

核心步骤：

```text
1. 调用 esp_transport_read() 读取当前可用数据。
2. read_len == 0：返回 WEBSOCKET_FRAME_TIMEOUT。
3. read_len < 0：检查是否连接关闭，否则返回 WEBSOCKET_FRAME_ERROR。
4. 读取 WebSocket opcode 和完整 payload_len。
5. 如果 payload_len 超过 recv_buf，返回 ESP_ERR_INVALID_SIZE。
6. 如果第一次 read 没有读完整个 payload，继续补读直到完整。
7. 根据 opcode 分发为 TEXT / BINARY / CLOSED / ERROR。
```

维护重点：

```text
- 即使 recv_buf 足够大，也不能假设一次 esp_transport_read() 一定读完整个 WebSocket payload。
- TCP/TLS/read 都可能短读，所以必须根据 payload_len 补读完整 frame。
- frame->data 指向 task->recv_buf，调用方必须在下一次 recv 前消费。
```

### 7.6 websocket_close_and_disconnect()

职责：统一关闭连接并回到 `WS_STATE_DISCONNECTED`。

核心行为：

```text
1. audio_tx_enabled = false
2. websocket_force_close()
3. reason == ESP_OK：post WEBSOCKET_RX_CLOSED
4. reason != ESP_OK：post WEBSOCKET_RX_ERROR
5. state = WS_STATE_DISCONNECTED
```

## 8. WebSocket 连接实现

`websocket_connect()` 使用 ESP-IDF transport 层：

```text
ws://  -> esp_transport_tcp_init()
wss:// -> esp_transport_ssl_init()
         esp_transport_ws_init(parent_transport)
         esp_transport_ws_set_path()
         esp_transport_connect()
```

URI 解析由 `parse_uri()` 完成：

```text
ws://host[:port][/path]
  - 默认 port = 80
  - 默认 path = /

wss://host[:port][/path]
  - 默认 port = 443
  - 默认 path = /
```

## 9. 错误和关闭语义

### 9.1 timeout

```text
recv timeout
  - 不是错误
  - 不关闭连接
  - 不投递 rx_queue
  - state 不变
```

### 9.2 peer close / local close

```text
peer close 或 WEBSOCKET_TX_CLOSE
  - 关闭 transport
  - 投递 WEBSOCKET_RX_CLOSED
  - state = WS_STATE_DISCONNECTED
```

### 9.3 error

```text
connect 失败
send text 失败
send binary 失败
recv error
over-sized frame
rx_queue 满
rx ringbuf 写失败
  - 关闭 transport
  - 投递 WEBSOCKET_RX_ERROR
  - last_error = reason
  - state = WS_STATE_DISCONNECTED
```

## 10. 维护边界

修改本模块时优先保持以下约束：

```text
- 不把业务 JSON 解析放进 WebSocketTask。
- 不在主循环里增加业务状态。
- 不新增自动重连。
- 不让 binary audio 走 rx_queue / tx_queue。
- 不在 WebSocketTask 内 reset ringbuf。
- 不把 audio_tx_enabled 解释成业务状态。
```

如果未来需要扩展，推荐方向是：

```text
- 扩展 tx_queue/rx_queue item 类型，但仍保持 frame/control 层语义。
- 增加更明确的 frame read timeout 配置，避免复用 send_timeout_ms 补读剩余 payload。
- 增加模块级测试脚本，而不是把业务联调问题直接塞进 WebSocketTask。
```

## 11. 阅读源码建议

建议按以下顺序阅读：

```text
1. include/websocket_task.h
   - 先看 config / tx item / rx item / state / public API

2. websocket_task_main()
   - 理解两个 state 和 switch 主循环

3. websocket_wait_and_connect()
   - 理解 DISCONNECTED 如何挂起和连接

4. websocket_tx_queue_get()
   - 理解 JSON/control 如何发送

5. websocket_audio_tx_ringbuf_get()
   - 理解上行 binary audio 如何发送

6. websocket_recv_once()
   - 理解 text/binary/timeout/closed/error 如何分发

7. websocket_recv_frame()
   - 理解底层 transport read 如何转换成内部 frame

8. websocket_close_and_disconnect()
   - 理解所有关闭和错误如何统一收口
```

## 12. 最小心智模型

维护这个模块时，只需要记住：

```text
input:
  - notify
  - tx_queue(JSON/control)
  - audio_tx_ringbuf(binary uplink)

output:
  - rx_queue(JSON/closed/error)
  - audio_rx_ringbuf(binary downlink)

state:
  - WS_STATE_DISCONNECTED: 等 notify，然后 connect
  - WS_STATE_CONNECTED: tx_queue_get + audio_tx_ringbuf_get + recv_once
```

`WebSocketTask` 不理解任何 AI 业务，它只是一个极简 switch 主循环驱动的 WebSocket IO pump。
