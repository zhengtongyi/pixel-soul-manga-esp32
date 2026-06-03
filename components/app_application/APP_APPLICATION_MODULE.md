# AppApplication 模块说明

## AI Session 退出与预连接口径补充

- BOOT 长按在没有 Session 时只显示 `请说：你好，小智`，不创建 Session，App AI state 保持 `IDLE`。
- SR wake 命中后到云端冷启动反馈文本到达前，Footer 显示 `WAIT SESSION`；云端 `output_text` 到达后显示云端反馈文本。
- 收到 Session 更新后，才由 `session_snapshot_t` 投影为 `LISTENING / THINKING / SPEAKING / ERROR`。
- BOOT 长按在 Session active 或正在连接时必须停止当前 Session 任务。
- App 层主动退出使用 `session_stop_with_reason("user_exit")`，协议帧为 `session_close(reason="user_exit")`。

## 1. 模块定位

`AppApplication` 是设备侧产品编排层。它把按键、页面、Footer、Session 和各 Service snapshot 组织成用户可见行为，但不实现底层协议解析或 WebSocket 收发细节。

当前边界：

- `app_core`：唯一业务编排中心，持有当前页面、Game 分数、AI model、Footer model 和 service 投影快照。
- `app_ai_runtime`：App 层 AI Runtime 适配器，集中管理 SR wake、session ringbuf、`session_start/session_stop` 和 `session_snapshot_t -> app_ai_model_t`。
- `app_model`：只做 Service snapshot + App AI model 到 ViewModel 的纯投影。
- `app_ui`：只做 LVGL 渲染，不直接读取 Service，不决定业务状态。
- `session service`：只负责 AI Session 协议状态机和 transport/downlink adapter，不直接更新 UI。

当前默认固件口径：BOOT 长按只激活 Footer 待唤醒提示；SR wake 才正式启动 AI Session；云端服务仍在独立仓库。

## 2. 文件边界

```text
components/app_application/include/
components/app_application/src/app_core.c
components/app_application/src/app_ai_runtime.c
components/app_application/src/app_model.c
components/app_application/src/app_ui/
```

| 文件 | 职责 |
| --- | --- |
| `include/app_application.h` | App 对外启动入口。 |
| `include/app_core.h` / `src/app_core.c` | 初始化服务、注册回调、消费 AppEvent、执行页面/按键/AI Footer 决策。 |
| `include/app_events.h` | AppEvent 类型定义。 |
| `include/app_event_bus.h` / `src/app_event_bus.c` | App 层事件队列，统一串行化外部回调输入。 |
| `src/app_ai_runtime.h/c` | App 到 Session/SR/ringbuf 的 AI Runtime 窄适配层。 |
| `src/app_model.h/c` | 从 Service snapshot 和 `app_ai_model_t` 构建 UI ViewModel。 |
| `include/app_view_models.h` | Home / Game / Info / AI / Footer 的 UI model。 |
| `src/app_ui/` | 状态栏、页面、Footer、字体和图片渲染。 |

## 3. 启动模型

```text
app_application_start()
  -> app_core_start()
  -> app_event_bus_init()
  -> display_service_init()
  -> app_ui_init()
  -> init_app_state()
  -> sensor/time/sd/audio/network/button init
  -> app_ai_runtime_init()
       -> create audio ringbuf
       -> sr_service_start()
  -> refresh_service_model()
  -> render_current_page()
  -> sensor/time/network start
  -> while true: receive AppEvent -> dispatch_event()
```

关键约束：

- Button / Sensor / Time / Network / SR / Session 回调只投递 `AppEvent`。
- `dispatch_event()` 是业务决策入口。
- Session callback 不直接操作 UI。
- UI 更新只通过 `app_ui_render_frame()`、`app_ui_render_status()`、`app_ui_render_page()`、`app_ui_render_footer()`、`app_ui_update_game()` 和 `app_ui_show_game_hit_feedback()`。

## 4. 输入策略

BOOT 负责系统导航和 AI 会话入口：

| 动作 | 行为 |
| --- | --- |
| 单击 | Home -> Game -> Info -> Home |
| 双击 | 回 Home |
| 长按 | AI inactive 时显示 `请说：你好，小智`；AI Session active 时停止 Session |

KEY 回到页面业务：

| 场景 | 行为 |
| --- | --- |
| AI active + KEY | KEY 只进入 AI 逻辑，不触发 Game 计分、Info 配网或其他页面业务。 |
| AI `SPEAKING` + KEY 按下/单击/长按 | 优先执行 turn 终止：本地立即停止 TTS、清空旧下行 PCM、关闭上行并清空已排队 PCM，发送 `turn_terminate(reason="key_click")`，Footer 回 `LISTENING...`。 |
| KEY single click while AI SPEAKING | 同上，属于协议级 `turn_terminate` 打断，不触发页面 KEY 业务。 |
| Game + KEY 单击/长按/长按保持 | `merit_count` 加 1，最大 999，并显示 hit feedback。 |
| Info + KEY 超长按 | 重置 Wi-Fi 凭据并进入配网。 |
| 非 Game 普通 KEY | 保留给页面业务，当前只记录并忽略。 |
| 非 Info 超长 KEY | 忽略。 |

## 5. AI Session 事件流

```text
BOOT long press
  -> app_core checks network ready
  -> Footer 请说：你好，小智
  -> no session_start yet
```

```text
SRService wake
  -> app_ai_runtime callback
  -> APP_EVENT_SR_WAKE_WORD
  -> app_core checks network ready
  -> app_ai_runtime_start()
  -> session_start
  -> session_start_ack
  -> wake_start
  -> Session state LISTENING
  -> SR streaming remains disabled until first output_text
  -> APP_EVENT_SESSION_UPDATED
  -> Footer WAIT SESSION

```

```text
Server turn_new
  -> Session state THINKING
  -> APP_EVENT_SESSION_UPDATED
  -> Footer THINKING...

Server output_text
  -> Session saves output_text
  -> Session opens SR Voice Activity after playback drains
  -> Session state SPEAKING
  -> APP_EVENT_SESSION_UPDATED
  -> Footer output_text

Server turn_done
  -> Session state LISTENING
  -> APP_EVENT_SESSION_UPDATED
  -> Footer LISTENING...
```

```text
KEY press down / single click while AI SPEAKING
  -> app_ai_runtime_interrupt_output()
  -> session_terminate_turn("key_click")
  -> stop local TTS / clear downlink / clear uplink
  -> active_turn_id="-1"
  -> send turn_terminate(reason="key_click")
  -> Session state LISTENING
  -> Footer LISTENING...
  -> turn_terminate_ack only confirms cloud-side turn invalidation

KEY while AI active but not SPEAKING
  -> consumed by AppCore
  -> no page/Game/Info side effects
```

Session Voice Activity gate:
```text
Wake greeting / THINKING / SPEAKING:
  -> Session closes voice_input_open

Formal LISTENING input window:
  -> Session opens voice_input_open
  -> AppAIRuntime forwards VOICE_ACTIVITY_START to Session
  -> Session publishes voice prefix and opens audio publish
```

Session 收口：

```text
BOOT long press / server close / timeout
  -> session_stop or local close
  -> Session state IDLE
  -> APP_EVENT_SESSION_UPDATED
  -> Footer page hints
```

## 6. 页面与 Footer

`app_core` 持有 `current_page`。页面切换后统一渲染：

```text
render_current_page()
  -> app_ui_render_frame(current_page, status/home/game/info/footer model)
       -> one LVGL lock for status + page + footer
```

默认 Footer：

| 页面 | 默认 Footer |
| --- | --- |
| Home | `BOOT 下一页` / `BOOT长按 AI` / `BOOT双击 HOME` |
| Game | `KEY 得分` / `KEY长按 连击` |
| Info | `KEY 长按3秒配置` |

AI Footer：

| App AI state | Footer |
| --- | --- |
| `IDLE` | 当前页面默认提示 |
| `WAKE_PROMPT` | `请说：你好，小智` |
| `LISTENING` 且 `voice_input_open=false` | `WAIT SESSION` |
| `LISTENING` 且 `voice_input_open=true` | `LISTENING...` |
| `THINKING` | `THINKING...` |
| `SPEAKING` | 云端 `output_text`，没有文本时显示 `SPEAKING...` |
| `ERROR` | `AI ERROR` 或具体错误提示 |

## 7. Snapshot 到 ViewModel

`app_model` 是纯投影层，只读取 Service snapshot，并接收 App 层 AI model：

```text
Sensor / Time / Network / SD / Audio snapshot
app_ai_model_t
  -> app_model_build_from_services_with_ai()
  -> app_status_model_t
  -> app_home_model_t
  -> app_info_model_t
```

Info 页 AI 文案固定使用英文 ASCII，避免字库或编码问题：

| 条件 | Info AI |
| --- | --- |
| 网络未 ready | `Net Offline` |
| Gateway checking | `Checking` |
| Gateway online + AI idle | `Gateway Online` |
| Gateway offline + AI idle | `Gateway Offline` |
| 网络 ready + AI idle | `Ready` |
| AI wake prompt | `Wake Prompt` |
| AI listening | `Listening` |
| AI thinking | `Thinking` |
| AI speaking | `Speaking` |
| AI error | `Error` |

Network 更新时，`app_core` 负责通知 TimeService：

```text
network ready
  -> time_service_on_network_connected()
  -> time_service_refresh_snapshot()

network disconnected or no IP
  -> time_service_on_network_disconnected()
```

## 8. 设计约束

- `app_model` 不调用 UI、页面渲染、网络配网或时间刷新副作用。
- `app_ai_runtime` 是 App 层唯一直接调用 `session_start/session_stop`、`sr_service_start` 和 `rb_create/rb_destroy` 的文件。
- `app_core` 只通过 `app_ai_runtime_*` 操作 AI 会话。
- `app_ui` 不读取 Service snapshot，不缓存业务 model。
- 页面文件只渲染传入 model，不调用 Service。
- `session service` 不直接更新 App UI，不决定按键语义。

## 9. 验证建议

推荐门禁：

```powershell
Get-ChildItem components\app_application\test\test_*.py | Sort-Object Name | ForEach-Object { python $_.FullName }
Get-ChildItem components\service\src\session\test\test_*.py | Sort-Object Name | ForEach-Object { python $_.FullName }
git diff --check -- components/app_application components/service/include/session.h components/service/src/session/session.c
idf.py build
```

人工场景：

- 上电进入 Home。
- BOOT 单击循环 Home -> Game -> Info -> Home。
- BOOT 双击回 Home。
- BOOT 长按显示 `请说：你好，小智`，不发送 `session_start`。
- WakeNet 唤醒后启动 AI Session。
- AI Session active 时 BOOT 长按停止 Session。
- Footer 显示 `请说：你好，小智 / WAIT SESSION / LISTENING... / THINKING... / output_text / AI ERROR`。
- Info 页 AI 字段随 Session 状态变化。
- Game 页 KEY 计分，非 Game 页 KEY 不计分。
- Info 页 KEY 超长按进入配网。
- Sensor / Time / Network 刷新能更新对应页面和状态栏。
