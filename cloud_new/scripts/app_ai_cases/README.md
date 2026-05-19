# App AI Manual Case Scripts

这些脚本用于“真人说话 + 串口日志判定”的 App AI smoke。每次只跑一个场景，通过后再执行下一个脚本。

默认串口为 `COM6`，默认云端端口为 `8765`。脚本会启动或复用 `cloud_new`，启动串口 monitor，保存本轮日志到 `cloud_new/tests/record/app_ai_scenario_smoke/run_*`。

推荐顺序：

1. `01_wake_greeting.ps1`：真人说“你好小智”，验证唤醒问候和进入 `LISTENING`。
2. `02_single_turn.ps1`：在 `LISTENING` 下说“咋们明天去哪里玩啊”，验证普通一轮问答。
3. `03_multi_turn_weather.ps1`：连续说“明天深圳会下雨吗 / 那后天呢 / 需要带伞吗”，验证多轮上下文。
4. `04_long_reply_chunking.ps1`：说“请用三句话讲一个小故事”，验证长回复分块。
5. `05_thinking_interrupt.ps1`：长回复进入 `THINKING` 后说“等一下我换个问题”，验证思考期打断。
6. `06_speaking_barge_in.ps1`：设备 `SPEAKING` 时说“别说了讲短一点”，验证播放中抢话。
7. `07_stop_control.ps1`：说“停下”，验证控制词不生成 TTS。
8. `08_end_session.ps1`：说“再见”，验证主动结束会话。
9. `09_no_speech_timeout.ps1`：唤醒后不再说话，验证无声超时。
10. `10_noise_guard.ps1`：不说话，只制造键盘等噪声，验证噪声不上报有效 turn。
11. `11_disconnect_recovery.ps1`：进入 `THINKING` 后脚本断开云端，验证断线错误与恢复。

示例：

```powershell
.\cloud_new\scripts\app_ai_cases\01_wake_greeting.ps1
.\cloud_new\scripts\app_ai_cases\02_single_turn.ps1 -SkipCloudStart
```

脚本看到提示后按 `Enter`，然后按提示说话。Codex 代跑时可加 `-NoReadHost`，由 Codex 在聊天中发出说话指令并轮询日志。
