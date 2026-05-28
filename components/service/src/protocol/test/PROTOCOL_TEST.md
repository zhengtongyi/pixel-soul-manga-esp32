# Protocol 测试说明

## 1. 测试目标

`protocol/test` 只验证 Protocol 模块公开接口的可观察行为：

```text
- Client -> Server JSON 构建结果符合抽象协议
- Server -> Client JSON 可解析为 protocol_message_t
- 非法 JSON 或协议字段错误可转换为 protocol_error_t
```

测试不验证内部 helper、cJSON 调用顺序或私有实现细节。

## 2. TDD 顺序

开发按垂直切片推进：

```text
1. 写一个行为测试，让它失败
2. 写最少实现，让它通过
3. 再写下一个行为测试
4. 所有测试通过后再做小范围重构
```

首个 tracer bullet 是 `session_start` 构建：确认 `protocol_build_session_start()` 输出可解析 JSON，包含 `type`、`protocol_version`、`client_id` 和固定 input/output media config。

## 3. 纯函数测试入口

测试源文件：

```text
components/service/src/protocol/test/test_protocol.c
```

测试开关：

```c
#define TEST_PROTOCOL_ENABLED 1
```

`main/app_main.c` 在该宏开启时调用：

```c
test_run_protocol();
return;
```

默认测试不启动网络、不连接 WebSocket、不访问真实 provider。

## 4. 覆盖场景

当前纯函数测试覆盖：

```text
session_start 构建
session_start_ack 解析
wake_start 构建
turn_new 解析
output_text 解析
turn_done 解析
session_close 构建与解析
error 构建与解析
invalid_json
unsupported_message_type
invalid_message
invalid_media_config
超长字符串
```

## 5. WebSocket mock 联调建议

Protocol 模块不直接依赖 WebSocketTask；联调时应通过未来 AI Session owner 组合：

```text
PC mock server
  <- session_start text frame
  -> session_start_ack text frame
  <- wake_start text frame
  <- binary input audio
  -> turn_new text frame
  -> output_text text frame
  -> binary output audio
  -> turn_done text frame
  -> session_close text frame
```

验证重点：

```text
- WebSocketTask 仍只搬运 text/binary frame
- Protocol 只做 build/parse
- AI Session owner 维护 session_id / turn_id / output context
- binary audio 不携带 JSON metadata
```

PC mock server 默认运行在 Windows 环境；设备 URI 指向 Windows 主机局域网 IPv4，不默认放到 WSL 运行。
