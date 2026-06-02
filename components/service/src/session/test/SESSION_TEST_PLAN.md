# Session TDD 测试计划

## Stop reason 补充

- `test_15_stop_closes_active_session.py` 保持验证 `session_stop()` 默认发送 `session_close(client_request)`。
- `test_22_stop_with_reason.py` 验证 `session_stop_with_reason("user_exit")` 发送 `session_close(user_exit)`。

## 目标

本目录按 tracer bullet 方式验证 `Session` 模块的公开行为。测试脚本参考 `components/service/src/websocket/test` 的组织方式，优先通过可观察状态、发送帧和 adapter 边界验证行为，不直接测试 private/static helper。

## TDD 规则

- 一次只新增一个测试脚本或一个行为断言。
- 先运行并确认失败，再写最小实现通过。
- 当前脚本通过后，才进入下一个行为切片。
- 测试关注 public API、协议帧和业务状态；少量静态契约测试只检查模块边界和集成入口。

## Host/Contract Slices

1. `test_01_initial_state.py`：公开接口存在，初始 snapshot 为 `IDLE`，状态模型包含 `IDLE/LISTENING/THINKING/SPEAKING/ERROR`。
2. `test_02_start_to_listening.py`：`session_start()` 发送 `session_start`，收到 `session_start_ack` 后发送 `wake_start` 并进入 `LISTENING`，但首个 `output_text` 前不打开 SR streaming。
3. `test_03_wake_start_before_streaming.py`：`wake_start` 成功发送前不打开 streaming。
4. `test_04_turn_new_to_thinking.py`：当前 session 的 `turn_new.data.text` 进入 `THINKING`。
5. `test_05_output_text_to_speaking.py`：当前 turn 的 `output_text` 进入 `SPEAKING`。
6. `test_06_turn_replacement_clears_downlink.py`：新 `turn_new` 替换旧 turn，清理下行输出上下文并保持 streaming。
7. `test_07_timeout_closes_pipeline.py`：`WEBSOCKET_RX_IDLE_TIMEOUT` 发送 `session_close(server_message_timeout)` 并收口管道。
8. `test_08_mismatch_and_server_busy.py`：`session_id_mismatch` 不关闭当前 session；`server_busy` 保持 active。
9. `test_09_real_adapter_start_sends_json.py`：非 host `session_start()` 通过真实 adapter 发送 `session_start`。
10. `test_10_real_adapter_streaming_after_wake.py`：非 host adapter 在本地播放 drained 后保持 audio publish 关闭，等待 SR voice activity 再打开。
11. `test_11_real_adapters_registered.py`：真实 adapter 源文件进入 CMake，并连接 WebSocketTask / SRService audio publish 和 voice prefix API。
12. `test_12_real_adapter_starts_transport_before_json.py`：非 host `session_start()` 先启动 transport，再发送 `session_start` JSON。
13. `test_13_rx_queue_poll_registered.py`：adapter 轮询 WebSocket rx queue，并映射 JSON / closed / error / timeout 事件。
14. `test_14_websocket_close_error_cleanup.py`：WebSocket closed/error 事件触发本地 pipeline 收口。
15. `test_15_stop_closes_active_session.py`：active session 下 `session_stop()` 发送 `session_close(client_request)` 并关闭 streaming。
16. `test_16_real_adapter_close_and_tts.py`：真实 adapter 关闭 WebSocket transport，并管理 TTS 下行生命周期。
17. `test_17_session_worker_polls_rx.py`：ESP-IDF 路径创建 Session worker，轮询 WebSocket rx queue 并交给 Session 状态机处理。
18. `test_18_turn_done_returns_to_listening.py`：当前 turn 的 `turn_done` 清 output context，并保持 streaming 回到 `LISTENING`。
19. `test_19_session_scenario_smoke_layout.py`：固定 Session-only smoke runner、mock server、宏和入口布局。
20. `test_26_json_dispatch_readability_static.py`：`session_handle_json()` 保持 parse + switch 的主流程，每个协议消息由独立 handler 处理。

## Session-only Smoke

第一阶段设备场景只验证 Session 会话层：

- `session_start`
- `session_start_ack`
- `wake_start`
- binary gate
- `turn_new`
- `output_text`
- `turn_done`
- `session_close`
- `error(server_busy)`

它不验证 UI、BOOT、WakeNet、ASR、Hermes、TTS provider 或真实播放音质。

设备 runner 位于：

```text
components/service/src/session/test/smoke/test_session_scenario.c
```

mock server 位于：

```text
tools/session_scenario_mock_server.py
```

构建入口：

```bash
idf.py -DTEST_SESSION_SCENARIO_ENABLED=1 build
```

默认 mock URI：

```text
ws://192.168.1.6:8781
```

Phase 1 通过信号：

```text
TEST_SESSION_SCENARIO: PASS total=8 failed=0
```

## Session-only Cloud Smoke

`test_20_session_cloud_smoke_layout.py` covers the cloud smoke layout: macro, app entrypoint, test CMake registration, adapter bypass, real gateway URI, runner, and embedded 16 kHz PCM asset.

The cloud smoke keeps UI, BOOT, WakeNet, SR, and local TTS playback out of scope. It uses Session + WebSocketTask only, connects to the real gateway, sends one embedded 16 kHz mono PCM sample, and requires `turn_new`, `output_text`, and `turn_done` before stopping the session.

Build entry:

```bash
idf.py -DTEST_SESSION_CLOUD_SMOKE_ENABLED=1 -DTEST_SESSION_CLOUD_SMOKE_URI=ws://192.168.1.6:8769 build
```

Pass signal:

```text
TEST_SESSION_CLOUD_SMOKE: PASS total=1 failed=0
```

## 后续边界场景

第二阶段再补边界/负例，包括：错误 `session_id` 收口、非 retryable error、未知中性消息、WebSocket close/error、adapter start/send/worker 失败清理，以及 mock server 的 wake gate 规则独立验证。
