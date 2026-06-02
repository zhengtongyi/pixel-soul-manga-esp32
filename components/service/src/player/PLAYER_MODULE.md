# Player / TTSPlayer 模块说明

## 1. 一句话定位

`TTSPlayer` 是设备侧 TTS PCM 播放器：从调用方提供的 shared `audio_rx_ringbuf` 阻塞读取 16kHz mono PCM，并通过 `AudioService` output token 播放。

```text
WebSocketTask binary downlink
  -> audio_rx_ringbuf
  -> TTSPlayer task
  -> AudioService output
  -> codec / speaker
```

`TTSPlayer` 不负责：

- 不创建 WebSocket。
- 不解析 JSON。
- 不管理 `session_id / turn_id / generation`。
- 不判断当前 PCM 是否属于旧 turn。
- 不做 WAV / MP3 decode。
- 不直接调用 I2S、codec 或 `esp_audio_play()`。
- 不更新 UI / Footer。

## 2. 文件边界

```text
components/service/include/tts_player.h
components/service/src/player/tts_player.c
components/service/src/player/PLAYER_MODULE.md
components/service/src/player/test/
```

| 文件 | 职责 |
| --- | --- |
| `tts_player.h` | public API、配置和 opaque handle |
| `tts_player.c` | 单 task PCM 播放循环、start / clear / stop / destroy |
| `test/test_tts_player.c` | 设备侧测试主体 |
| `test/test_*.py` | PC 侧串口 PASS/FAIL 脚本 |

`components/test/src/test_tts_player.c` 只是 ESP-IDF test component 的最小编译适配入口。长期测试入口见 [docs/TESTING.md](../../../../docs/TESTING.md)。

## 3. Public API

### `tts_player_config_init_defaults()`

```c
void tts_player_config_init_defaults(tts_player_config_t *config);
```

填充默认播放参数：

```text
sample_rate_hz  = 16000
channel_count   = 1
bits_per_sample = 16
frame_samples   = 512
volume          = AudioService 默认音量
```

调用方必须再填入：

```c
config.audio_rx_ringbuf = audio_rx_ringbuf;
```

### `tts_player_create()`

```c
esp_err_t tts_player_create(tts_player_t **out_player,
                            const tts_player_config_t *config);
```

创建播放器对象并分配内部 PCM buffer。`audio_rx_ringbuf` 由调用方创建和销毁，`TTSPlayer` 只保存 handle。

### `tts_player_start()`

```c
esp_err_t tts_player_start(tts_player_t *player);
```

启动播放：

1. 通过 `audio_service_start_output()` 获取 output token。
2. 创建 `tts_player` task。
3. task 阻塞等待 `audio_rx_ringbuf` 中的 PCM。

重复 start 已运行的 player 会直接返回 `ESP_OK`。

### `tts_player_clear()`

```c
esp_err_t tts_player_clear(tts_player_t *player);
```

播放打断的最小接口：

```text
rb_reset(audio_rx_ringbuf)
```

语义：

- 清空 ringbuf 中尚未播放的 PCM。
- 不停止 player task。
- 不释放 AudioService output token。
- 不处理 session/turn/generation。

注意：已经写入 I2S/DMA/codec 的短尾音可能继续播放。若后续要求“立刻静音”，应在 `AudioService` 层增加 output flush，或在更上层决定是否重启 output token。

### `tts_player_stop()`

```c
esp_err_t tts_player_stop(tts_player_t *player);
```

停止播放：

1. 设置 `stop_requested=true`。
2. 调用 `rb_unblock_reader(audio_rx_ringbuf)` 唤醒阻塞中的 `rb_read()`。
3. 等 task 退出。
4. 调用 `audio_service_stop_output()` 释放 output token。

### `tts_player_destroy()`

```c
void tts_player_destroy(tts_player_t *player);
```

销毁播放器。内部会先调用 `tts_player_stop()`，再释放 PCM buffer 和 player 对象。

## 4. 核心 task 逻辑

```text
while !stop_requested:
  rb_read(audio_rx_ringbuf, pcm_buf, frame_bytes, portMAX_DELAY)
  if stop_requested: break
  if read <= 0: continue
  audio_service_write_output(output_token, pcm_buf, read, timeout)
```

关键规则：

- 没有 PCM 时依赖 `rb_read(..., portMAX_DELAY)` 自动挂起。
- 有 PCM 时只写入 `AudioService` output。
- short write 只记录 warning，不操作 WebSocket/session。
- stop 必须 unblock ringbuf reader，否则 task 可能无法退出。

## 5. 与后续会话模块的关系

后续会话模块负责组合：

```text
audio_tx_ringbuf: SRService -> WebSocketTask

audio_rx_ringbuf: WebSocketTask -> TTSPlayer
```

TTS 打断建议由会话模块触发：

```text
1. 会话模块判定当前 output context 失效。
2. 调用 tts_player_clear() 清空待播 PCM。
3. 后续旧 turn/generation 的 binary 是否写入 ringbuf，由会话模块控制。
```

`TTSPlayer` 不保存 turn 状态，也不判断新旧音频归属。

## 6. 旧 esp_skainet_player 的位置

当前目录下旧 `esp_skainet_player` 是 Skainet WAV 文件播放器参考：

```text
wav file -> wav_decoder -> queue -> esp_audio_play()
```

它不适合作为云端 TTS 播放主路径，原因：

- 面向本地 WAV playlist，不是流式 PCM。
- 使用 `esp_audio_play()`，绕过 `AudioService` token 模型。
- 不参与当前默认固件链路。

后续如果需要本地提示音或 WAV 播放，可以单独重构为通过 `AudioService` 输出；不要混入当前 `TTSPlayer`。

## 7. 测试

测试目录：

```text
components/service/src/player/test/
```

当前测试：

```text
T01 play ringbuf pcm
T02 clear drops queued pcm
```

测试开关在源码宏中管理，默认关闭：

```c
#define TEST_TTS_PLAYER_T01_ENABLED 0
#define TEST_TTS_PLAYER_T02_ENABLED 0
```

临时启用测试时只修改源码宏，避免通过 CMake 开关触发全量重编译。
