# client_gpt_sovits_api 工作说明

本文说明 [client_gpt_sovits_api.py](client_gpt_sovits_api.py) 如何工作、一次 GPT-SoVITS TTS 请求的逻辑顺序是什么，以及维护和接入时需要关注哪些行为。

本文只描述 `gpt_sovits_api` provider，不覆盖 `voxcpm2` provider。

## 1. 模块定位

`client_gpt_sovits_api.py` 实现的是 `cloud_new` TTS 客户端体系里的 GPT-SoVITS HTTP API provider。

它的职责是：

1. 接收统一的 `TtsRequest`。
2. 校验文本、输出模式和 prompt 音频输入限制。
3. 根据 `voice_id` 选择 GPT-SoVITS 参考音色 preset。
4. 构造 GPT-SoVITS API 请求 payload。
5. 通过 HTTP POST 调用 GPT-SoVITS API。
6. 校验 provider 返回的是音频而不是 JSON 错误。
7. 按请求要求返回 bytes 或写入本地文件。
8. 用队列和后台 worker 控制请求串行处理、背压、取消和关闭。

它不是本地模型加载器，而是面向已经启动的 GPT-SoVITS API 服务发起 HTTP 请求。

## 2. 总体执行链路

建议按运行时顺序理解，而不是按源码顺序理解。整体可以分成两个阶段：client 创建阶段和单次合成请求阶段。

```text
配置与创建阶段（通常启动时发生一次）

tts_client.config.json / env / explicit path
        |
        v
config.py
  load_tts_client_config()
        |
        v
factory.py
  create_tts_client()
        |
        v
client_gpt_sovits_api.py
  GptSovitsApiTtsClient.__init__()
        |
        v
_validate_config()
  - check base_url / gpt_path / sovits_path
  - check default_voice_id
  - check voice presets
  - check queue / timeout boundaries
        |
        v
client ready
  - config validated
  - queue not created yet
  - worker not started yet
```

```text
单次合成请求阶段（每次 synthesize 调用）

caller
  await client.synthesize(TtsRequest)
        |
        v
synthesize()
  - reject if closing
  - validate text / output config
  - ensure queue / worker
        |
        v
_TtsJob queued
        |
        v
_worker_loop()
  - serially consume jobs
  - skip cancelled jobs
  - run sync HTTP call in thread
        |
        v
_synthesize_sync()
  - select voice preset
  - _build_payload()
  - _post_tts()
  - _build_audio_ref()
  - validate_audio_ref()
        |
        v
TtsResult
  - audio
  - timing
  - provider_info.raw
```

核心路径是：配置解析 -> provider 选择 -> client 初始化并校验配置 -> 请求入队 -> worker 串行消费 -> HTTP 调用 GPT-SoVITS -> 音频结果组装。

## 3. 配置从哪里来

配置入口是 [config.py](config.py) 里的 `load_tts_client_config()`。

它会解析出通用 `TtsClientConfig`，GPT-SoVITS 相关字段包括：

- `provider`
- `url`
- `default_voice_id`
- `max_text_chars`
- `max_queue_size`
- `timeout_s`
- `voices`
- `gpt_path`
- `sovits_path`
- `model_version`
- `default_text_language`
- `top_k`
- `top_p`
- `temperature`
- `speed`
- `cut_punc`
- `sample_steps`
- `if_sr`
- `default_format`

配置文件查找顺序是：

1. 调用方显式传入的配置路径。
2. 环境变量 `PIXEL_SOUL_TTS_CONFIG`。
3. 当前目录下的 `tts_client.config.json`。
4. fallback 到 `tts_client.config.example.json`。

当前 [tts_client.config.example.json](tts_client.config.example.json) 中的 `gpt_sovits_api` 配置给出了 GPT-SoVITS API 地址、模型路径、默认音色、生成参数和 voice preset 示例。

## 4. factory 如何选择 gpt_sovits_api

创建入口是 [factory.py](factory.py) 里的 `create_tts_client()`。

它会把这些 provider 名称映射到 `GptSovitsApiTtsClient`：

- `gpt_sovits_api`
- `gpt-sovits-api`
- `gpt_sovits`
- `gpt-sovits`

匹配后，factory 会把通用 `TtsClientConfig` 转成 `GptSovitsApiTtsConfig`，再创建 `GptSovitsApiTtsClient`。

如果 provider 不在支持列表中，会抛出 `TTS_UNSUPPORTED_PROVIDER`。

## 5. GptSovitsApiTtsConfig 字段含义

`GptSovitsApiTtsConfig` 是 GPT-SoVITS API provider 的专用配置。

字段说明：

- `base_url`
  - GPT-SoVITS API 服务地址。
  - 发送请求时会使用 `base_url.rstrip("/") + "/"`。

- `gpt_path`
  - GPT 模型路径。
  - 当前 client 会把它记录到 `provider_info.raw`，用于追踪实际配置。

- `sovits_path`
  - SoVITS 模型路径。
  - 当前 client 会把它记录到 `provider_info.raw`。

- `model_version`
  - 返回结果中的 `provider_info.model`。

- `default_voice_id`
  - 默认音色 preset id。
  - 必须配置，并且必须存在于 `voices`。

- `default_text_language`
  - 当请求 voice 没有指定 language 时使用。

- `top_k` / `top_p` / `temperature`
  - GPT-SoVITS 采样参数。

- `speed`
  - 默认语速。
  - 请求级 `TtsVoiceConfig.speed` 可以覆盖它。

- `cut_punc`
  - 传给 GPT-SoVITS 的切分标点配置。

- `sample_steps`
  - 采样步数。

- `if_sr`
  - 是否启用超分相关参数。

- `default_format`
  - 当前默认音频格式，通常是 `wav`。
  - 用于构造 `TtsAudioRef.format` 和文件后缀。

- `max_text_chars`
  - 文本长度上限。
  - 超过会抛出 `TTS_TEXT_TOO_LONG`。

- `max_queue_size`
  - 后台 TTS job 队列容量。
  - 小于 1 会抛出 `TTS_INVALID_CONFIG`。

- `timeout_s`
  - HTTP 请求超时时间。
  - 小于等于 0 会抛出 `TTS_INVALID_CONFIG`。

- `voices`
  - voice preset 字典。
  - key 必须与 preset 的 `voice_id` 一致。

## 6. GptSovitsVoicePreset 字段含义

`GptSovitsVoicePreset` 表示一个 GPT-SoVITS 参考音色。

字段说明：

- `voice_id`
  - 音色 id。
  - 必须与配置字典中的 key 一致。

- `refer_wav_path`
  - 参考音频路径。
  - 会放入 GPT-SoVITS payload 的 `refer_wav_path`。

- `prompt_text`
  - 参考音频对应的提示文本。
  - 如果请求里没有覆盖 prompt_text，就使用 preset 的 prompt_text。

- `prompt_language`
  - prompt_text 的语言。
  - 默认是 `zh`。

配置加载时，`prompt_text` 可以直接写在配置里，也可以通过 `prompt_text_path` 从文件读取；相对路径会按配置文件所在目录解析。

## 7. client 初始化顺序

`GptSovitsApiTtsClient.__init__()` 的执行顺序是：

1. 保存传入配置；没有传入时使用默认 `GptSovitsApiTtsConfig()`。
2. 调用 `_validate_config()` 校验配置。
3. 初始化 `_queue = None`。
4. 初始化 `_worker_task = None`。
5. 初始化 `_closing = False`。
6. 初始化 `_request_lock = asyncio.Lock()`。

关键点：GPT-SoVITS client 初始化时不会加载本地模型，也不会立即访问 HTTP 服务；它只校验本地配置结构。

queue 和 worker 是懒创建的：第一次调用 `synthesize()` 时才会创建。

## 8. 配置校验逻辑

`_validate_config()` 会检查：

1. `base_url` 不能为空。
2. `gpt_path` 不能为空。
3. `sovits_path` 不能为空。
4. `max_queue_size >= 1`。
5. `timeout_s > 0`。
6. `default_voice_id` 必须配置。
7. `default_voice_id` 必须存在于 `voices`。
8. 每个 voice preset 的 key 必须等于 preset.voice_id。
9. 每个 preset 必须配置 `refer_wav_path`。
10. 每个 preset 必须配置 `prompt_text`。
11. 每个 preset 必须配置 `prompt_language`。

需要注意：这里不会检查 `refer_wav_path` 文件是否存在，因为 GPT-SoVITS API 接收的是路径字符串，实际可用性由后端服务环境决定。

## 9. synthesize 的完整时序

`synthesize()` 是上层调用 TTS 的入口。

完整顺序是：

1. 检查 `_closing`。
   - 如果 client 正在关闭，抛出 `TTS_CLIENT_CLOSED`。
2. 调用 `validate_tts_request()` 校验请求。
   - 文本必须是非空字符串。
   - 文本长度不能超过 `max_text_chars`。
   - output mode 只能是 `bytes` 或 `file`。
   - `preferred_format` 当前只支持 `wav` 或空。
   - file 模式必须提供 `output_dir`。
   - `prompt_audio_bytes` 暂不支持。
3. 调用 `_ensure_worker()`。
   - 如果 queue 不存在，创建 `asyncio.Queue(maxsize=max_queue_size)`。
   - 如果 worker 不存在或已经结束，创建后台 worker task。
4. 创建当前请求的 future。
5. 创建 `_TtsJob`。
   - 保存 request。
   - 保存 future。
   - 保存入队时间 `enqueued_at_ms`。
6. 使用 `put_nowait()` 把 job 放入队列。
7. 如果队列已满，抛出 `TTS_PROVIDER_BUSY`。
8. `await future`，等待 worker 设置结果或异常。
9. 如果调用方取消等待，则 cancel future 并重新抛出 `CancelledError`。

这个设计让 `synthesize()` 对外是 async 接口，但实际 HTTP 请求由后台 worker 放到线程里执行。

## 10. queue 和 worker 的职责

queue 和 worker 的作用不是并发请求，而是串行化和背压。

worker 主循环 `_worker_loop()` 会：

1. 从 queue 中取出 job。
2. 如果取到 `_StopJob`，退出 worker。
3. 如果 job 的 future 已取消，跳过这个 job。
4. 进入 `_request_lock`。
5. 使用 `asyncio.to_thread()` 调用 `_synthesize_sync()`。
6. 合成成功后设置 `future.set_result(result)`。
7. 合成失败后设置 `future.set_exception(exc)`。
8. 最后调用 `queue.task_done()`。

同一个 `GptSovitsApiTtsClient` 内只有一个 worker，并且同步 HTTP 调用外面还有 `_request_lock`，因此请求会串行调用 GPT-SoVITS API。队列满时返回 `TTS_PROVIDER_BUSY`，这是背压信号，不是 provider 损坏。

## 11. GPT-SoVITS payload 如何构造

`_synthesize_sync()` 会先选择 voice preset：

1. 优先使用 `request.voice.voice_id`。
2. 如果请求没有指定 voice_id，使用 `config.default_voice_id`。
3. 如果找不到对应 preset，抛出 `TTS_INVALID_CONFIG`。

然后调用 `_build_payload()` 生成 HTTP JSON payload。

payload 字段包括：

- `refer_wav_path`
  - 来自选中的 voice preset。

- `prompt_text`
  - 优先使用 `request.voice.prompt_text`。
  - 未提供时使用 preset.prompt_text。

- `prompt_language`
  - 来自 preset.prompt_language。

- `text`
  - 来自 `request.text.strip()`。

- `text_language`
  - 优先使用 `request.voice.language`。
  - 未提供时使用 `config.default_text_language`。

- `cut_punc`
  - 来自 config。

- `top_k`
  - 来自 config。

- `top_p`
  - 来自 config。

- `temperature`
  - 来自 config。

- `speed`
  - 优先使用 `request.voice.speed`。
  - 未提供时使用 `config.speed`。

- `inp_refs`
  - 当前固定为空列表。

- `sample_steps`
  - 来自 config。

- `if_sr`
  - 来自 config。

## 12. HTTP 请求和响应处理

`_post_tts()` 会向 `_tts_url()` 发起 HTTP POST。

`_tts_url()` 的结果是：

```text
base_url.rstrip("/") + "/"
```

请求特点：

- method 是 `POST`。
- body 是 JSON。
- `Content-Type` 是 `application/json`。
- `Accept` 是 `audio/*, application/json`。
- timeout 使用 `config.timeout_s`。

响应处理规则：

1. HTTPError 会读取响应体，并包装成 `TTS_PROVIDER_ERROR`。
2. OSError 会包装成 `TTS_PROVIDER_ERROR`。
3. 响应体为空会抛出 `TTS_PROVIDER_ERROR`。
4. 如果响应 `Content-Type` 是 JSON，或响应体看起来像 JSON，会抛出 `TTS_PROVIDER_ERROR`。
5. 只有非空、非 JSON 的响应体才会被当作音频 bytes 返回。

这可以避免把 GPT-SoVITS 返回的 JSON 错误误当作音频。

## 13. 音频结果如何返回

`_build_audio_ref()` 根据请求的输出模式构造 `TtsAudioRef`。

### bytes 模式

当 `request.output.mode == "bytes"` 时：

- 不写文件。
- 返回 `TtsAudioRef(bytes_data=audio_bytes, format=default_format, mime_type=...)`。

### file 模式

当 `request.output.mode == "file"` 时：

1. 使用 `request.output.output_dir`。
2. 必要时创建输出目录。
3. 生成 `tts_<uuid>.<format>` 文件名。
4. 写入音频 bytes。
5. 返回 `TtsAudioRef(path=..., format=default_format, mime_type=...)`。

构造完 audio ref 后会调用 `validate_audio_ref()`，确保 bytes 非空或文件存在且非空。

## 14. TtsResult 返回结构

`_synthesize_sync()` 最后返回统一 `TtsResult`。

主要字段：

- `audio`
  - bytes 模式下包含 `bytes_data`。
  - file 模式下包含 `path`。
  - 同时包含 `format` 和 `mime_type`。

- `timing`
  - `started_at_ms`
  - `ended_at_ms`
  - `latency_ms`
  - `provider_latency_ms`

- `provider_info`
  - `provider = "gpt_sovits_api"`
  - `model = config.model_version`
  - `voice_id = 实际使用的 voice_id`
  - `request_id = None`
  - `raw = {...}`

`provider_info.raw` 中包含：

- `trace_id`
- `queue_wait_ms`
- `base_url`
- `gpt_path`
- `sovits_path`
- `request`
- `response_content_type`
- `bytes_len`

这些字段适合调试、测试记录和性能观察，不建议业务逻辑强依赖 `raw` 的具体结构。

## 15. 错误和关闭行为

### 配置错误

这些情况通常会抛出 `TTS_INVALID_CONFIG`：

- `base_url` 为空
- `gpt_path` 为空
- `sovits_path` 为空
- `max_queue_size < 1`
- `timeout_s <= 0`
- `default_voice_id` 未配置
- `default_voice_id` 不存在于 `voices`
- voice preset id 不匹配
- voice preset 缺少 `refer_wav_path`
- voice preset 缺少 `prompt_text`
- voice preset 缺少 `prompt_language`
- 请求指定了不存在的 `voice_id`
- output mode 或 preferred_format 不支持
- file 模式缺少 `output_dir`
- 请求使用了暂不支持的 `prompt_audio_bytes`

### 输入文本错误

这些情况会被视为输入错误：

- `text` 不是字符串
- `text` 去掉空白后为空
- `text` 超过 `max_text_chars`

空文本会抛出 `TTS_INPUT_EMPTY`；超长文本会抛出 `TTS_TEXT_TOO_LONG`。

### provider busy

如果队列已满，`synthesize()` 会抛出 `TTS_PROVIDER_BUSY`。

这表示当前 GPT-SoVITS provider 忙，调用方可以稍后重试；它不代表 API 服务不可用。

### provider error

这些情况通常会包装成 `TTS_PROVIDER_ERROR`：

- HTTP 请求返回错误状态码
- HTTP 请求超时或网络失败
- GPT-SoVITS 返回空响应
- GPT-SoVITS 返回 JSON 而不是音频
- 返回音频为空
- 写入或校验输出音频失败

### 关闭流程

`close(drain=True)` 的行为：

1. 设置 `_closing = True`，拒绝新请求。
2. 等待 queue 中已有 job 处理完成。
3. 投递 `_StopJob`。
4. 等待 worker 退出。

`close(drain=False)` 的行为：

1. 设置 `_closing = True`。
2. 调用 `_fail_pending_jobs()`，让队列中尚未处理的 job 失败。
3. 投递 `_StopJob`。
4. 等待 worker 退出。

需要注意：`close(drain=False)` 不一定能中断已经进入 `asyncio.to_thread()` 的 HTTP 请求线程。

## 16. 测试场景描述

这里不按“覆盖率”描述，而按行为场景描述。

### 场景一：GPT-SoVITS 配置加载

目标：确认配置文件可以正确解析 GPT-SoVITS provider。

应验证：

- provider 是 `gpt_sovits_api`。
- `url`、`gpt_path`、`sovits_path`、`model_version` 正确解析。
- 生成参数如 `top_k`、`top_p`、`temperature`、`speed`、`sample_steps`、`if_sr` 正确解析。
- voice preset 的 `refer_wav_path` 会按配置文件目录解析。
- `prompt_text_path` 会被读取成 `prompt_text`。

对应测试场景在 [test_tts_client_smoke.py](../../tests/tts_client/test_tts_client_smoke.py) 的 `test_config_loads_gpt_sovits_api_provider`。

### 场景二：factory 创建 GPT-SoVITS client

目标：确认 provider 别名可以创建 `GptSovitsApiTtsClient`。

应验证：

- `gpt-sovits-api` 可以映射到 `gpt_sovits_api` provider。
- 创建后的 client.provider 是 `gpt_sovits_api`。
- 未支持的 provider 会被拒绝。

对应测试场景是 `test_factory_creates_gpt_sovits_api_client` 和 `test_factory_rejects_unsupported_provider`。

### 场景三：TTS 请求输入校验

目标：确认无效请求在调用 provider 前被拒绝。

应验证：

- 空文本会失败。
- 超过 `max_text_chars` 的文本会失败。
- 不支持的 output mode 会失败。
- 不支持的 preferred_format 会失败。
- file 模式缺少 output_dir 会失败。
- `prompt_audio_bytes` 暂不支持，会失败。

对应测试场景是 `test_tts_request_validation_rejects_tts_specific_invalid_inputs`。

### 场景四：按 voice_id 选择音色并返回 bytes

目标：确认请求指定的 voice preset 会进入 GPT-SoVITS payload。

应验证：

- 请求指定 `voice_id` 时使用对应 preset。
- `refer_wav_path` 来自选中的 preset。
- `prompt_text` 默认来自选中的 preset。
- `text` 会 strip 后发送。
- `text_language` 没有请求级 language 时使用默认语言。
- `speed` 没有请求级覆盖时使用 config 默认值。
- 返回结果是 bytes，不写文件。
- `provider_info.voice_id` 是实际使用的 voice_id。

对应测试场景是 `test_gpt_sovits_api_uses_selected_voice_preset_for_bytes_output`。

### 场景五：请求指定不存在的 voice_id

目标：确认不会向 GPT-SoVITS API 发送无效 voice 请求。

应验证：

- 请求指定不存在的 voice_id 会抛出 `TTS_INVALID_CONFIG`。
- HTTP mock server 不会收到 payload。

对应测试场景是 `test_gpt_sovits_api_rejects_missing_voice_preset`。

### 场景六：file 输出模式和完整 HTTP 参数

目标：确认 GPT-SoVITS payload 和文件输出行为符合预期。

应验证：

- HTTP 请求路径是 `/`。
- payload 包含 `refer_wav_path`、`prompt_text`、`prompt_language`、`text`、`text_language`。
- payload 包含 `top_k`、`top_p`、`temperature`、`speed`、`cut_punc`、`sample_steps`、`if_sr`、`inp_refs`。
- 请求级 `prompt_text` 可以覆盖 preset prompt_text。
- 请求级 `speed` 可以覆盖 config speed。
- file 模式会写入 output_dir 下的新 wav 文件。
- 返回 `TtsAudioRef.path`，而不是 `bytes_data`。
- `provider_info.raw` 中记录 `gpt_path` 和 `sovits_path`。

对应测试场景是 `test_gpt_sovits_api_synthesizes_with_http_args`。

### 场景七：JSON 响应被视为 provider error

目标：确认 GPT-SoVITS 返回 JSON 时不会被误当作音频。

应验证：

- 200 状态但 body 是 JSON 时会失败。
- HTTP 400 且 JSON 中包含错误 message 时，错误消息会被提取出来。

对应测试场景是 `test_gpt_sovits_api_rejects_json_success_response` 和 `test_gpt_sovits_api_rejects_json_error_response`。

### 场景八：空音频响应被拒绝

目标：确认 provider 返回空音频时不会生成有效结果。

应验证：

- bytes 模式下空响应会失败。
- file 模式下空响应也会失败。

对应测试场景是 `test_gpt_sovits_api_rejects_empty_audio_response` 和 `test_gpt_sovits_api_rejects_empty_file_output`。

### 场景九：队列和超时配置边界

目标：确认 client 初始化会拒绝不合理的队列和超时配置。

应验证：

- `max_queue_size=0` 会失败。
- `timeout_s=0` 会失败。

对应测试场景是 `test_factory_rejects_invalid_queue_and_timeout_boundaries` 中的 GPT-SoVITS 子场景。

### 场景十：测试记录生成

目标：确认测试过程能留下可追踪记录，方便后续分析。

记录内容包括：

- case 开始和结束事件
- real call 结果
- timing 汇总
- latest 测试结果目录

对应记录逻辑在 [tts_test_recorder.py](../../tests/tts_client/tts_test_recorder.py)。

## 17. 常见误解

1. GPT-SoVITS client 初始化时不会加载模型，只校验配置；模型运行在外部 GPT-SoVITS API 服务里。
2. `gpt_path` 和 `sovits_path` 当前主要用于配置追踪和 raw 记录，实际切换模型是否生效取决于后端 API 服务实现。
3. queue 和 worker 是第一次 `synthesize()` 时才创建。
4. `async synthesize()` 不代表 HTTP 请求本身是异步库实现；同步 `urllib.request.urlopen()` 被放到 `asyncio.to_thread()` 中执行。
5. queue 是背压和串行化机制，不是并发 batch 队列。
6. 队列满返回 `TTS_PROVIDER_BUSY`，不是 `TTS_PROVIDER_ERROR`。
7. `refer_wav_path` 不会在 client 初始化时检查文件存在性；它必须对 GPT-SoVITS 服务所在环境有效。
8. 请求级 `prompt_text` 可以覆盖 preset prompt_text，但 `refer_wav_path` 和 `prompt_language` 仍来自 preset。
9. 当前不支持直接在请求里传 `prompt_audio_bytes`。
10. 返回 JSON 会被视为 provider error，即使 HTTP 状态码是 200。
11. `provider_info.raw` 是调试和观测信息，不建议作为稳定业务接口依赖。

## 18. 建议维护关注点

后续维护这个 client 时，优先关注这些边界：

1. GPT-SoVITS API 服务地址是否和 `base_url` 匹配。
2. `refer_wav_path` 是否对 GPT-SoVITS 服务进程可见，而不只是对当前 client 进程可见。
3. 默认音色 `default_voice_id` 是否存在于 `voices`。
4. `max_text_chars` 是否符合后端服务实际限制。
5. `max_queue_size` 是否符合实际并发压力。
6. `timeout_s` 是否覆盖模型冷启动或长文本合成耗时。
7. JSON 错误体结构变化后，`_error_message()` 是否仍能提取有用消息。
8. 如果未来支持 request 级参考音频，需要重新设计 `prompt_audio_bytes`、文件上传和后端路径映射。
9. 如果未来需要并发合成，需要重新评估 GPT-SoVITS API 服务的并发能力、显存占用和队列策略。
