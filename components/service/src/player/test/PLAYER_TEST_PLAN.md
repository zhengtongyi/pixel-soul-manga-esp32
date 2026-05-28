# Player / TTSPlayer TDD 测试计划

## 1. 测试目标

验证 Player 模块面向云端 TTS PCM 下行的最小公开行为：

```text
shared audio_rx_ringbuf -> TTSPlayer -> AudioService output
```

测试只通过 public API 验证行为，不检查内部 task 实现。

## 2. 测试文件组织

所有 Player 模块 TDD 计划和脚本放在：

```text
components/service/src/player/test/
  PLAYER_TEST_PLAN.md
  test_tts_player.c
  test_01_play_ringbuf_pcm.py
  test_02_clear_drops_queued_pcm.py
```

`components/test/src/test_tts_player.c` 只作为 ESP-IDF test component 的最小编译适配入口。

## 3. 测试开关

测试开关使用源码宏，默认关闭，不新增 CMake 测试开关：

```c
#define TEST_TTS_PLAYER_T01_ENABLED 0
#define TEST_TTS_PLAYER_T02_ENABLED 0
```

## 4. T01 play ringbuf pcm

行为：

```text
给定 TTSPlayer 配置了 audio_rx_ringbuf，
当测试入口向 audio_rx_ringbuf 写入 16kHz mono PCM，
则 TTSPlayer 通过 AudioService output 播放，并能 clean stop。
```

验收：

```text
- tts_player_create() 返回 ESP_OK。
- tts_player_start() 返回 ESP_OK。
- audio_service_is_output_active() == true。
- rb_write(audio_rx_ringbuf, pcm, len, timeout) 成功。
- tts_player_stop() 返回 ESP_OK。
- stop 后 audio_service_is_output_active() == false。
```

## 5. T02 clear drops queued pcm

行为：

```text
给定 TTSPlayer 已启动且 audio_rx_ringbuf 中存在待播 PCM，
当调用 tts_player_clear()，
则 audio_rx_ringbuf 被清空，player task 不退出，后续仍可 stop。
```

验收：

```text
- clear 前 rb_bytes_filled(audio_rx_ringbuf) > 0。
- tts_player_clear() 返回 ESP_OK。
- clear 后 rb_bytes_filled(audio_rx_ringbuf) == 0。
- audio_service_is_output_active() == true。
- tts_player_stop() 返回 ESP_OK。
```

## 6. 后续不做

```text
- 不测 session/turn/generation。
- 不测 WebSocket JSON。
- 不测 WAV/MP3 decoder。
- 不测 UI/Footer。
```
