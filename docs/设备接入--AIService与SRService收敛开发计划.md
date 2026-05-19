# 设备接入--AIService与SRService收敛开发计划

## 1. 背景和当前决策

当前设备侧已经完成了 AIService 最小主链路：激活 AI、建立 Cloud WebSocket、生成 `session_id / turn_id`、上传一轮 PCM、接收文本和 PCM、通过 AudioService 播放回复、支持 cancel / end / timeout / reconnect / late result protection。

但当前实现仍保留了 KEY 触发 AI 录音的过渡逻辑，例如：

- AI active 时 KEY 单击 cancel 当前 turn。
- AI active 时 KEY 长按开始录音。
- AI active 时 KEY 松开结束录音。
- AIService 内部仍有固定时长录音和按住录音路径。

最新决策是取消 AIService 的 KEY 按键对话逻辑，将完整 App 的 AI 语音输入主链路收敛到 SRService：

```text
KEY 不再参与 AIService 对话逻辑。
AIService 不再直接录音。
SRService 负责唤醒、VAD、录音封口、10s 超时和 turn PCM 管理。
AIService 只负责 session、turn、Cloud、回复播放、cancel、end、reconnect、timeout。
AppCore 负责把 SRService 事件编排到 AIService。
```

## 2. 总体目标

完成后，普通 App 上电后的 AI 语音交互应为：

```text
设备上电
  |
  v
SRService 启动并持续监听麦克风
  |
  +-- AI 未激活
  |     |
  |     v
  |   WakeNet 监听唤醒词
  |     |
  |     +-- 检测到唤醒词
  |           |
  |           v
  |         AppCore -> ai_service_activate()
  |
  v
AIService connect + hello
  |
  v
Footer: Listening
  |
  v
SRService 等待 VAD speech_start
  |
  +-- speech_start
  |     |
  |     v
  |   SRService 开始收集 turn PCM
  |
  +-- speech_end / 10s timeout
        |
        v
      AppCore -> sr_service_take_turn_audio()
        |
        v
      AppCore -> ai_service_submit_pcm_turn()
        |
        v
      AIService -> Cloud audio turn
        |
        v
      Footer: Thinking
        |
        v
      Cloud 回复 text + PCM
        |
        v
      Footer: Speaking + reply text
        |
        v
      AudioService 播放回复 PCM
        |
        v
      Footer: Listening
        |
        v
      等待下一轮 VAD speech_start
```

## 3. 交互规则

### 3.1 BOOT

BOOT 保留 AI 激活和会话结束能力：

```text
AI inactive:
  BOOT 长按 -> ai_service_activate()

AI active:
  BOOT 长按 -> ai_service_end() / ai_service_deactivate()
```

如后续 PRD 需要，也可以扩展为：

```text
AI active:
  BOOT 单击 -> ai_service_cancel()
  BOOT 双击 -> ai_service_end() + PageManager go home
```

但本轮收敛重点是取消 KEY 与 AIService 的绑定，不强制调整 BOOT 的现有语义。

### 3.2 KEY

KEY 不再进入 AIService 对话逻辑。

取消以下行为：

```text
AI active + KEY single click -> ai_service_cancel()
AI active + KEY long press -> ai_service_record_hold_start()
AI active + KEY long release -> ai_service_record_hold_stop()
```

KEY 后续只用于页面自身交互，例如翻页、菜单、Info 页 Wi-Fi 重置等，不参与 AI turn。

### 3.3 SR WakeNet

```text
AI inactive:
  WakeNet detected -> APP_EVENT_AI_WAKE_WORD -> ai_service_activate()

AI active:
  WakeNet detected -> 忽略或仅刷新 Listening UI，不重复 activate
```

WakeNet 只负责从未激活进入 AI active，不负责提交 turn。

### 3.4 SR VAD

```text
AI active 且 AIService state 为 LISTENING:
  VAD speech_start -> SRService 开始收集 turn PCM
  VAD speech_end   -> SRService 封口 turn PCM，并发出 SPEECH_END
```

AppCore 收到 `SPEECH_END` 后：

```text
sr_service_take_turn_audio()
ai_service_submit_pcm_turn(pcm, pcm_len, duration_ms)
sr_service_release_turn_audio(pcm)
```

### 3.5 10s 最大录音

10s 最大录音时长由 SRService 管理。

```text
SR_RECORDING
  |
  +-- VAD silence 满足 silence_end_window_ms -> SPEECH_END
  |
  +-- duration >= max_record_ms -> TIMEOUT
  |
  +-- bytes >= max_bytes -> TIMEOUT
```

`TIMEOUT` 不是 Cloud thinking timeout，而是本轮用户说话采集超时。SRService 可以选择：

```text
PCM 有效:
  发出 SPEECH_END 或 TIMEOUT 后由 AppCore 提交 turn

PCM 无效或太短:
  丢弃 turn，并通过 AppCore / Footer 显示短错误
```

## 4. 模块边界

### 4.1 SRService 负责

SRService 是语音输入感知和 turn PCM 生产者，负责：

- 通过 AudioService input 长期占用麦克风。
- 初始化 ESP-SR AFE / WakeNet / VAD。
- AI 未激活时监听唤醒词。
- AI 已激活时监听 VAD speech_start / speech_end。
- 维护 pre-roll buffer，补回语音开头。
- 维护 turn PCM buffer。
- 判断最大录音时长和最大字节数。
- 产生 `WAKE_WORD / SPEECH_START / SPEECH_END / INTERRUPT / TIMEOUT / ERROR` 事件。
- 提供 `sr_service_take_turn_audio()` 和 `sr_service_release_turn_audio()`。
- 根据 AIService state 和 AudioService playback active 做 playback guard。
- 在 THINKING / SPEAKING 中检测稳定用户语音，支持后续 interrupt。

SRService 不负责：

- 不生成 `session_id`。
- 不生成 `turn_id`。
- 不调用 Cloud / ws_client。
- 不播放 TTS。
- 不直接操作 UI。
- 不保存第三方 AI API Key。
- 不记录或暴露 `agent_session_key`。

### 4.2 AIService 负责

AIService 是 AI 会话和 turn 的唯一业务 owner，负责：

- 生成和维护设备侧 `session_id`。
- 生成和维护设备侧 `turn_id`。
- 维护 active/state/snapshot/generation。
- 连接 Cloud WebSocket。
- 发送 hello。
- 发送 audio turn metadata + PCM。
- 接收 Cloud text + PCM。
- 通过 AudioService output 播放 PCM。
- 处理 cancel / end。
- 处理 Cloud busy / timeout / reconnect。
- 丢弃 stale result。
- 通过事件通知 AppCore 更新 Footer / Info / SR state。

AIService 不负责：

- 不直接读取麦克风。
- 不再维护固定录音主链路。
- 不再维护 KEY 按住录音主链路。
- 不判断 VAD speech_start / speech_end。
- 不维护 pre-roll / turn PCM buffer。
- 不直接操作 UI 页面。
- 不保存第三方 AI API Key。
- 不记录或暴露 `agent_session_key`。

### 4.3 AppCore 负责

AppCore 是业务编排层，负责：

- 把 ButtonService、SRService、AIService 事件串起来。
- WakeNet 事件触发 `ai_service_activate()`。
- VAD speech_end / timeout 后取 SR turn PCM 并提交 AIService。
- AIService state/event 变化后同步 SRService 的 AI state 和 playback guard。
- 驱动 ChatOverlay / Footer 展示状态。
- 保持 Home / Game / Info 主页面不被 AI Footer 打断。

AppCore 不负责：

- 不直接处理 Cloud 协议。
- 不直接读写音频硬件。
- 不保存 turn PCM 长期状态。

## 5. 状态模型收敛

### 5.1 AIService 状态语义

建议将 AIService 状态收敛为：

```c
typedef enum {
    AI_SERVICE_STATE_IDLE = 0,
    AI_SERVICE_STATE_LISTENING,
    AI_SERVICE_STATE_THINKING,
    AI_SERVICE_STATE_SPEAKING,
    AI_SERVICE_STATE_ERROR,
} ai_service_state_t;
```

语义：

```text
IDLE:
  AI 未激活，或者 end 后回到未激活状态。

LISTENING:
  AI 已激活，等待 SRService 检测用户说话。
  这不是 AIService 自己录音，而是表示上层可提交下一轮语音。

THINKING:
  已提交 turn，等待 Cloud 回复。

SPEAKING:
  正在播放 Cloud 回复音频。

ERROR:
  出现错误。错误是否结束 active 取决于错误类型。
```

当前 `IDLE + active=true` 表示“AI 已激活但等待按键录音”，后续应改为：

```text
active=false + IDLE       -> AI 未激活
active=true  + LISTENING  -> AI 已激活，等待 SR turn
```

### 5.2 SRService 状态语义

建议 SRService 状态为：

```c
typedef enum {
    SR_SERVICE_STATE_DISABLED = 0,
    SR_SERVICE_STATE_INIT,
    SR_SERVICE_STATE_WAKE_LISTENING,
    SR_SERVICE_STATE_AI_LISTENING,
    SR_SERVICE_STATE_SPEECH_ACTIVE,
    SR_SERVICE_STATE_PLAYBACK_GUARD,
    SR_SERVICE_STATE_PAUSED,
    SR_SERVICE_STATE_ERROR,
} sr_service_state_t;
```

语义：

```text
WAKE_LISTENING:
  AI 未激活，只监听唤醒词。

AI_LISTENING:
  AI 已激活，等待 VAD speech_start。

SPEECH_ACTIVE:
  已检测到用户开始说话，正在收集 turn PCM。

PLAYBACK_GUARD:
  AI 正在 SPEAKING 或刚播放结束，抑制普通 VAD，允许稳定语音触发 interrupt。

PAUSED:
  输入资源被其他模块临时占用，或 SR 被上层暂停。
```

### 5.3 状态联动

```text
AIService IDLE active=false
  -> SRService WAKE_LISTENING

AIService LISTENING active=true
  -> SRService AI_LISTENING

AIService THINKING
  -> SRService AI_LISTENING + interrupt confirm enabled

AIService SPEAKING
  -> SRService PLAYBACK_GUARD + interrupt confirm enabled

AIService ERROR
  -> SRService 根据 active 决定回 WAKE_LISTENING 或 AI_LISTENING
```

## 6. SRService 任务模型

### 6.1 总体任务图

```text
AudioService input token lease
  |
  v
+-------------------+
| sr_feed_task      |
|-------------------|
| read PCM          |
| update rms/peak   |
| write pre-roll    |
| append turn PCM   |
| feed AFE          |
+---------+---------+
          |
          v
+-------------------+
| ESP-SR AFE        |
+---------+---------+
          |
          v
+-------------------+
| sr_detect_task    |
|-------------------|
| fetch AFE result  |
| WakeNet detect    |
| VAD debounce      |
| interrupt confirm |
| emit event        |
+---------+---------+
          |
          v
AppCore / AppEventBus
```

### 6.2 WakeNet 分支

```text
SR WAKE_LISTENING
  |
  v
WakeNet detected
  |
  +-- dedup window 未通过
  |     -> ignore
  |
  +-- dedup window 通过
        -> emit SR_SERVICE_EVENT_WAKE_WORD
        -> AppCore -> ai_service_activate()
```

### 6.3 VAD 分支

```text
SR AI_LISTENING
  |
  v
VAD speech frame
  |
  +-- speech_ms < speech_start_window_ms
  |     -> continue
  |
  +-- speech_ms >= speech_start_window_ms
        -> copy pre-roll to turn buffer
        -> speech_active=true
        -> emit SR_SERVICE_EVENT_SPEECH_START
        -> state=SPEECH_ACTIVE
```

```text
SR SPEECH_ACTIVE
  |
  v
VAD silence frame
  |
  +-- silence_ms < silence_end_window_ms
  |     -> continue append PCM
  |
  +-- silence_ms >= silence_end_window_ms
        -> seal turn buffer
        -> emit SR_SERVICE_EVENT_SPEECH_END
        -> state=AI_LISTENING
```

### 6.4 10s timeout 分支

```text
SR SPEECH_ACTIVE
  |
  +-- duration_ms >= max_record_ms
  |     |
  |     +-- current_bytes >= min_turn_bytes
  |     |     -> seal turn buffer
  |     |     -> emit SR_SERVICE_EVENT_TIMEOUT
  |     |     -> AppCore 提交 turn
  |     |
  |     +-- current_bytes < min_turn_bytes
  |           -> drop turn buffer
  |           -> emit SR_SERVICE_EVENT_TIMEOUT
  |           -> AppCore 显示短错误
  |
  +-- current_bytes >= max_bytes
        -> 同 max_record_ms
```

### 6.5 Interrupt 分支

本轮可以先保留接口和状态，不必一次性做到最复杂。推荐目标逻辑：

```text
AIService THINKING or SPEAKING
  |
  v
SR detects VAD speech
  |
  +-- speech stable < interrupt_confirm_ms
  |     -> ignore
  |
  +-- speech stable >= interrupt_confirm_ms
        -> copy pre-roll
        -> enter SPEECH_ACTIVE
        -> emit SR_SERVICE_EVENT_INTERRUPT
        -> AppCore -> ai_service_cancel()
        -> 后续 speech_end/timeout 后提交新 turn
```

注意：`INTERRUPT` 不应直接提交 PCM。它只表示“用户开始抢话，需要取消当前 turn/播放”。真正提交仍由后续 `SPEECH_END / TIMEOUT` 完成。

## 7. AIService 收敛计划

### 7.1 移除 KEY 录音主链路

从默认 App 逻辑中移除：

```text
ai_service_record_and_submit_turn()
ai_service_record_hold_start()
ai_service_record_hold_stop()
```

处理方式建议：

1. 第一轮先从 AppCore 移除调用，让普通 App 不再使用。
2. API 可以短期保留给 smoke/debug，避免一次性破坏测试。
3. 后续测试迁移完成后，再从公开头文件移除或改为 test-only 编译宏。

### 7.2 状态语义调整

将当前 `set_ai_idle_state()` 拆成两个语义：

```text
set_inactive_idle_state()
  -> state=IDLE
  -> active=false
  -> message=""
  -> event DONE 或 IDLE

set_listening_state()
  -> state=LISTENING
  -> active=true
  -> message="Listening..."
  -> event LISTENING
```

这些路径成功后应进入 LISTENING：

```text
activate 成功后
wake greeting 播放完成后
turn 回复播放完成后
cancel 当前 turn 后
reconnect 成功后
可恢复 turn error 后
```

这些路径进入 IDLE active=false：

```text
init 默认状态
end/deactivate 后
严重错误后，如未配置 Cloud URI、网络不可用、重连失败
```

### 7.3 AIService 只接收完整 PCM turn

最终 App 主链路只使用：

```c
esp_err_t ai_service_submit_pcm_turn(const void *pcm,
                                     size_t pcm_len,
                                     uint32_t duration_ms);
```

AIService 收到 turn 后：

```text
check active && client && state == LISTENING
  |
  +-- 不满足 -> AI Not Ready
  |
  +-- 满足
        -> generation++
        -> make_turn_id()
        -> state=THINKING
        -> send audio turn
        -> wait reply
        -> play reply
        -> state=LISTENING
```

### 7.4 cancel/end 行为

```text
cancel:
  - 取消当前 turn 或播放。
  - 不结束 session。
  - 成功后回 LISTENING。
  - 如果当前没有 active turn，可以 no-op 并保持 LISTENING。

end/deactivate:
  - 结束 session。
  - 停止播放。
  - cleanup ws_client。
  - active=false。
  - state=IDLE。
```

### 7.5 错误分类

建议分为两类：

```text
fatal error:
  - AI Not Configured
  - Network Offline on activate
  - reconnect exhausted
  -> active=false, state=ERROR 或 IDLE with error

turn error:
  - Cloud busy
  - turn timeout
  - audio playback failed
  - empty reply
  -> 短错误提示
  -> active=true
  -> 回 LISTENING
```

避免单轮错误直接让用户退出 AI 会话。

### 7.6 AIService 文件拆分

建议拆分为：

```text
components/service/include/ai_service.h
components/service/src/ai_service.c
components/service/src/ai_service_worker.c
components/service/src/ai_service_worker.h
```

职责：

```text
ai_service.c:
  - public API
  - active/state/snapshot/generation
  - session_id / turn_id
  - event_cb
  - worker 生命周期
  - worker event 过滤和状态更新

ai_service_worker.c:
  - 串行执行任务
  - ws_client create/connect/send/recv
  - hello
  - audio turn
  - cancel turn
  - end session
  - AudioService output playback
  - reconnect attempt
```

边界原则：

```text
controller 管“能不能做”和“状态怎么变”。
worker 管“具体怎么发送、接收、播放”。
worker 不直接操作 UI，不直接解释 BOOT/KEY/SR 事件。
```

## 8. AppCore 收敛计划

### 8.1 移除 AI active KEY 特判

删除或停用：

```text
if button->id == BUTTON_ID_KEY && ai_service_is_active():
    dispatch_ai_active_key_button(...)
```

KEY 回归普通页面逻辑：

```text
BUTTON_ID_KEY -> dispatch_key_button(action)
```

`dispatch_ai_active_key_button()` 可删除，或短期保留但不再调用。

### 8.2 SR 事件接入 AIService

AppCore 对 SR 事件的目标行为：

```text
SR_SERVICE_EVENT_WAKE_WORD:
  if !ai_service_is_active():
      ai_service_activate()

SR_SERVICE_EVENT_SPEECH_START:
  chat overlay show listening/recording

SR_SERVICE_EVENT_SPEECH_END:
  submit_sr_turn_audio("speech_end")

SR_SERVICE_EVENT_TIMEOUT:
  submit_sr_turn_audio("timeout") 或按 PCM 有效性决定是否显示错误

SR_SERVICE_EVENT_INTERRUPT:
  ai_service_cancel()
  chat overlay show listening/interrupting
  后续 SPEECH_END 再 submit turn

SR_SERVICE_EVENT_ERROR:
  chat overlay show "SR Error"
```

### 8.3 AIService event 同步 SRService

```text
AI_SERVICE_EVENT_IDLE / DONE:
  sr_service_set_ai_state(IDLE)
  sr_service_set_playback_active(false)

AI_SERVICE_EVENT_LISTENING:
  sr_service_set_ai_state(LISTENING)
  sr_service_set_playback_active(false)

AI_SERVICE_EVENT_THINKING:
  sr_service_set_ai_state(THINKING)

AI_SERVICE_EVENT_SPEAKING:
  sr_service_set_ai_state(SPEAKING)
  sr_service_set_playback_active(true)

AI_SERVICE_EVENT_ERROR:
  sr_service_set_ai_state(ERROR)
  sr_service_set_playback_active(false)
```

## 9. AudioService 使用规则

### 9.1 Input

普通 App 运行时，AudioService input 的主 owner 是 SRService：

```text
SRService start:
  audio_service_start_input(&config, &input_token)

SRService stop:
  audio_service_stop_input(&input_token)
```

AIService 不再直接调用 input。

AudioService 不再保留业务 owner enum；默认 App 主链路只通过 input/output token 表达资源租约。

### 9.2 Output

AIService 播放回复时使用：

```text
audio_service_start_output(&config, &output_token)
audio_service_write_output(output_token, ...)
audio_service_stop_output(&output_token)
```

SRService 根据 AIService state 或 AudioService snapshot 进入 playback guard。

### 9.3 Full duplex

SRService 长期 input 和 AIService output 可以共存，但必须保持统一音频格式：

```text
sample_rate = 16000
channels = 1
bits_per_sample = 16
```

AudioService 不做重采样、不做通道转换、不做位深转换。

## 10. 文件修改计划

### 10.1 AIService

```text
components/service/include/ai_service.h
components/service/src/ai_service.c
components/service/src/ai_service_worker.c       新增
components/service/src/ai_service_worker.h       新增
components/service/CMakeLists.txt
```

修改点：

- 状态语义从 `IDLE active=true` 收敛到 `LISTENING active=true`。
- 默认 App 不再使用 AIService 录音 API。
- `submit_pcm_turn()` 成为主入口。
- cancel/end/reconnect 成功后状态回 LISTENING 或 IDLE。
- 拆出 worker 串行执行层。

### 10.2 SRService

```text
components/service/include/sr_service.h
components/service/src/sr_service.c
components/service/CMakeLists.txt
main/idf_component.yml
sdkconfig.defaults
partitions.csv
```

修改点：

- 启用 AudioService input token lease。
- 接入 ESP-SR AFE / WakeNet / VAD。
- 实现 pre-roll。
- 实现 turn buffer。
- 实现 speech_start / speech_end debounce。
- 实现 max_record_ms / max_bytes。
- 实现 playback guard。
- 实现 interrupt confirm。
- 完善 snapshot。

### 10.3 AppCore

```text
components/app_application/src/app_core.c
components/app_application/include/app_events.h
```

修改点：

- 移除 AI active KEY 逻辑。
- KEY 回归页面交互。
- SR wake/speech/timeout/interrupt 事件驱动 AIService。
- AIService event 同步 SRService state。

### 10.4 UI / Info

```text
components/app_application/src/app_ui/chat/app_chat_overlay_event.c
components/app_application/src/app_ui/app_footer_bar.c
components/app_application/src/app_ui/info/app_info_event.c
components/app_application/src/app_ui/info/app_info_page.c
```

修改点：

- Footer 展示 Listening / Thinking / Speaking / Error。
- Footer 展示 reply text。
- Info 页展示 AI active/state、SR state、Mic rms/peak、turn bytes/duration、network/cloud 状态。

### 10.5 Tests / Smoke

```text
tools/host_tests/test_ai_service.py
tools/host_tests/test_sr_service.py
tools/host_tests/test_app_ai_flow.py
tools/run_sr_smoke.ps1
tools/run_full_app_smoke.ps1
components/test/src/test_sr_service_smoke.c
components/test/src/test_ai_service_smoke.c
```

修改点：

- AIService host test 覆盖 LISTENING state 语义。
- SRService host test 覆盖 WakeNet/VAD/pre-roll/timeout/interrupt。
- Full app smoke 覆盖上电后唤醒词 -> 说话 -> 回复播放。
- 移除默认 App 对 KEY 录音 smoke 的依赖。

## 11. 开发顺序

### 11.1 AIService 状态收敛

1. 将 `IDLE active=true` 替换为 `LISTENING active=true`。
2. activate 成功后进入 LISTENING。
3. turn 播放完成后进入 LISTENING。
4. cancel 成功后进入 LISTENING。
5. end 后进入 IDLE active=false。
6. 更新 AppCore 对 AI event 的处理。
7. 更新 host tests。

### 11.2 移除 KEY AI 逻辑

1. AppCore 删除 AI active 下 KEY 特判。
2. 删除或停用 `dispatch_ai_active_key_button()`。
3. KEY 继续走页面逻辑。
4. 验证页面导航和 Info 页 Wi-Fi 重置不受影响。

### 11.3 SRService 输入主链路

1. SRService 使用 `audio_service_start_input(&config, &input_token)` 长期读取 PCM。
2. 实现 feed task。
3. 实现 detect task。
4. 接 WakeNet 事件。
5. 接 VAD speech_start/speech_end。
6. 实现 turn buffer 和 `take/release_turn_audio()`。
7. AppCore 在 SPEECH_END 后调用 `ai_service_submit_pcm_turn()`。

### 11.4 Timeout / playback guard / interrupt

1. 实现 10s max_record_ms。
2. 实现 max_bytes。
3. 实现 playback guard。
4. THINKING/SPEAKING 中启用 interrupt confirm。
5. AppCore 收到 INTERRUPT 后先 cancel，后续 speech_end 再 submit。

### 11.5 AIService worker 拆分

建议在状态和 SR 主链路跑通后再拆文件，避免同时改业务语义和文件结构。

顺序：

1. 先保留现有行为，通过测试锁定结果。
2. 抽出 `ai_service_worker.h/.c`。
3. 让 worker 只返回 worker event。
4. controller 继续负责 snapshot/event/stale 判断。
5. 跑 host tests 和真实 smoke，确认行为不变。

## 12. Host Test 建议

### 12.1 AIService

必须覆盖：

1. init 后 `IDLE active=false`。
2. activate 成功后 `LISTENING active=true`。
3. submit PCM turn 后进入 `THINKING`。
4. 收到 reply text + PCM 后进入 `SPEAKING`，播放完成后回 `LISTENING`。
5. cancel 当前 turn 后回 `LISTENING`。
6. end 后 `IDLE active=false`。
7. stale generation result 被丢弃。
8. Cloud busy 不暴露敏感信息。
9. `agent_session_key` 不出现在 snapshot/event/log 测试样本中。

### 12.2 SRService

必须覆盖：

1. WakeNet 检测触发 `WAKE_WORD`。
2. WakeNet 防抖。
3. VAD speech_start debounce。
4. 短噪声不触发 speech_start。
5. VAD silence_end debounce。
6. 短暂停顿不触发 speech_end。
7. pre-roll 被复制到 turn buffer 开头。
8. 10s max_record_ms 触发 timeout。
9. max_bytes 触发 timeout。
10. `take_turn_audio()` 后内部 turn 清空。
11. playback guard 中普通 VAD 被抑制。
12. THINKING/SPEAKING 中稳定 speech 触发 interrupt。
13. AudioService input 错误进入 ERROR。

### 12.3 App flow

必须覆盖：

1. Wake -> activate。
2. activate -> LISTENING。
3. speech_start -> overlay listening/recording。
4. speech_end -> submit PCM turn。
5. reply -> Footer text + playback。
6. playback done -> LISTENING。
7. BOOT end -> IDLE。
8. KEY 不再触发 AIService cancel/record。

## 13. 实机 Smoke 建议

### 13.1 SR wake smoke

```text
步骤：
1. 烧录 SR smoke 固件。
2. 串口提示用户说唤醒词。
3. 设备检测 WakeNet。
4. 输出 SR_SERVICE_SMOKE_WAKE: PASS。
```

### 13.2 SR VAD smoke

```text
步骤：
1. 烧录 SR VAD smoke 固件。
2. 用户说一句话。
3. 检测 SPEECH_START。
4. 用户停止说话。
5. 检测 SPEECH_END。
6. turn bytes > 0，duration > 0。
7. 输出 SR_SERVICE_SMOKE_VAD: PASS。
```

### 13.3 Full App smoke

```text
步骤：
1. 烧录普通 App 固件。
2. 上电进入 Home。
3. 用户说唤醒词。
4. Footer 显示 Connecting / Listening。
5. 用户说一句话。
6. Footer 显示 Thinking。
7. Cloud 返回文本。
8. Footer 显示 reply text。
9. 设备播放 PCM。
10. 播放结束后回 Listening。
11. 输出 FULL_APP_AI_VOICE_FLOW: PASS。
```

### 13.4 Interrupt smoke

```text
步骤：
1. 触发一轮回复播放。
2. 播放中用户持续说话超过 interrupt_confirm_ms。
3. SRService 发出 INTERRUPT。
4. AppCore 调用 ai_service_cancel()。
5. 用户说话结束后提交新 turn。
6. 新 turn 获得 Cloud 回复。
7. 输出 FULL_APP_AI_INTERRUPT: PASS。
```

## 14. 安全和日志要求

必须继续满足：

1. 设备侧不保存第三方 AI API Key。
2. 设备侧不在 API、日志、AppEvent、snapshot 或 UI 中暴露 `agent_session_key`。
3. Cloud 下行如果包含内部敏感字段，设备侧必须忽略，不进入日志和 UI。
4. 日志中的文本内容需要限制长度，避免大段用户语音转写或回复刷屏。
5. PCM buffer 大小必须受 max_bytes 限制，避免内存失控。
6. 超过 120 秒无回复必须 timeout 并回到可恢复状态。

## 15. 最终完成定义

本计划完成必须满足：

1. 普通固件上电后 SRService 自动启动。
2. KEY 不再触发 AIService cancel/record/hold 逻辑。
3. AI 未激活时 WakeNet 能激活 AI。
4. AI activate 成功后进入 `LISTENING active=true`。
5. VAD 能检测 speech_start。
6. VAD 能检测 speech_end。
7. SRService 能产出包含 pre-roll 的 turn PCM。
8. 10s 录音上限能强制封口或丢弃无效 turn。
9. AppCore 能在 speech_end/timeout 后提交 turn 给 AIService。
10. AIService 能生成 turn_id 并上传真实 PCM 到 cloud_new。
11. cloud_new 回复文本能显示在 Footer。
12. cloud_new 回复 PCM 能通过 AudioService 播放。
13. 播放完成后回到 LISTENING，等待下一轮自然语音。
14. BOOT end/deactivate 能结束 AI session。
15. THINKING/SPEAKING 中稳定说话能触发 interrupt。
16. cancel/end 后 late result 不污染 UI 或播放。
17. Info 页能展示 AI/SR/Mic 状态。
18. SR 异常不会导致主 UI 崩溃。
19. host tests 通过。
20. SR smoke 通过。
21. full app smoke 通过。
22. 实机人工场景 checklist 通过。
23. 设备侧不保存第三方 AI API Key。
24. 设备侧不暴露 `agent_session_key`。

## 16. 总结

本轮收敛的核心是把“用户语音输入”彻底从 AIService 和 KEY 按键逻辑中移出，交给 SRService 统一负责。

最终边界应为：

```text
SRService:
  负责听见用户、判断一句话边界、产出 turn PCM。

AIService:
  负责拿到完整 PCM 后完成 session/turn/cloud/playback。

AppCore:
  负责把 SR 事件、AI 事件和 UI 串起来。

KEY:
  不再参与 AI 对话 turn。
```

这样可以减少 AIService 的音频输入复杂度，避免 KEY 录音和 SR 录音两套路径并存，也能让完整 App 行为更接近 PRD 中的自然语音交互闭环。
