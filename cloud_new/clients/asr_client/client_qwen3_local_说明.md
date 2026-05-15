# client_qwen3_local 工作说明

本文说明 [client_qwen3_local.py](client_qwen3_local.py) 如何工作、一次 ASR 请求的逻辑顺序是什么，以及维护和接入时需要关注哪些行为。

## 1. 模块定位

`client_qwen3_local.py` 实现的是 `cloud_new` ASR 客户端体系里的本地 Qwen3 ASR provider。

它的职责是：

1. 接收统一的 `AsrRequest`。
2. 校验并读取音频输入。
3. 把 PCM/WAV 音频转成 float32 mono samples。
4. 调用本地 `Qwen3ASRModel` 做语音识别。
5. 把模型输出转换成统一的 `AsrResult`。
6. 用队列和后台 worker 控制本地模型的串行推理、背压、取消和关闭。

它不是远程 HTTP client，而是在当前 Python 进程里加载本地模型并执行推理。

## 2. 总体执行链路

建议按运行时顺序理解，而不是按源码顺序理解。整体可以分成两个阶段：client 创建阶段和单次转写请求阶段。

```text
配置与创建阶段（通常启动时发生一次）

asr_client.config.json / env / explicit path
        |
        v
config.py
  load_asr_client_config()
        |
        v
factory.py
  create_asr_client()
        |
        v
client_qwen3_local.py
  Qwen3LocalAsrClient.__init__()
        |
        v
_load_model()
  - check model_path
  - import torch / qwen_asr
  - Qwen3ASRModel.from_pretrained()
        |
        v
client ready
  - model loaded
  - queue not created yet
  - worker not started yet
```

```text
单次转写请求阶段（每次 transcribe 调用）

caller
  await client.transcribe(AsrRequest)
        |
        v
transcribe()
  - reject if closing
  - validate audio source
  - ensure queue / worker
        |
        v
_AsrJob queued
        |
        v
_worker_loop()
  - serially consume jobs
  - skip cancelled jobs
  - run sync inference in thread
        |
        v
_transcribe_sync()
  - load_float32_mono_audio()
  - model.transcribe(audio=(samples, sample_rate), language=...)
  - _extract_text(results)
        |
        v
AsrResult
  - transcript
  - timing
  - provider_info.raw
```

核心路径是：配置解析 -> provider 选择 -> client 初始化并加载模型 -> 请求入队 -> worker 串行消费 -> 同步推理 -> 结果组装。

## 3. 配置从哪里来

配置入口是 [config.py](config.py) 里的 `load_asr_client_config()`。

它会解析出通用 `AsrClientConfig`，字段包括：

- `provider`
- `model`
- `model_path`
- `language`
- `device_map`
- `dtype`
- `max_new_tokens`
- `max_queue_size`

配置文件查找顺序是：

1. 调用方显式传入的配置路径。
2. 环境变量 `PIXEL_SOUL_ASR_CONFIG`。
3. 当前目录下的 `asr_client.config.json`。
4. fallback 到 `asr_client.config.example.json`。

当前 [asr_client.config.json](asr_client.config.json) 默认 provider 是 `qwen3_local`，并配置了本地模型路径、设备、dtype、语言和队列大小。

## 4. factory 如何选择 qwen3_local

创建入口是 [factory.py](factory.py) 里的 `create_asr_client()`。

它会把这些 provider 名称映射到 `Qwen3LocalAsrClient`：

- `qwen3_local`
- `qwen3-local`
- `local_qwen3`
- `local-qwen3-asr`
- `qwen3-asr-local`

匹配后，factory 会把通用 `AsrClientConfig` 转成 `Qwen3LocalAsrConfig`，再创建 `Qwen3LocalAsrClient`。

如果 provider 不在支持列表中，会抛出 `ASR_UNSUPPORTED_PROVIDER`。

## 5. Qwen3LocalAsrConfig 字段含义

`Qwen3LocalAsrConfig` 是本地 Qwen3 ASR client 的专用配置。

字段说明：

- `model_path`
  - 本地模型路径。
  - 必须显式配置。
  - `_load_model()` 会检查路径是否存在。

- `device_map`
  - 传给 `Qwen3ASRModel.from_pretrained()`。
  - 当前默认是 `cuda:0`。

- `dtype`
  - 控制模型加载精度。
  - 支持 `bf16` / `bfloat16`、`fp16` / `float16` / `half`、`fp32` / `float32`。

- `language`
  - 转写时传给 `model.transcribe(..., language=...)`。
  - 当前是 client 配置级别字段，不是每个请求动态覆盖。

- `max_new_tokens`
  - 传给模型加载逻辑，用于限制生成长度。

- `max_queue_size`
  - 后台 ASR job 队列容量。
  - 小于 1 会直接报 `ASR_INVALID_CONFIG`。

## 6. client 初始化顺序

`Qwen3LocalAsrClient.__init__()` 的执行顺序是：

1. 保存传入配置；没有传入时使用默认 `Qwen3LocalAsrConfig()`。
2. 校验 `max_queue_size >= 1`。
3. 记录模型加载开始时间。
4. 立即调用 `_load_model()` 加载本地模型。
5. 记录 `model_load_ms` 和 `model_loaded_at_ms`。
6. 初始化 `_queue = None`。
7. 初始化 `_worker_task = None`。
8. 初始化 `_closing = False`。

关键点：模型是 client 创建时立即加载的，不是第一次 `transcribe()` 时才加载。

但 queue 和 worker 是懒创建的：第一次调用 `transcribe()` 时才会创建。

## 7. 模型加载逻辑

`_load_model()` 负责加载本地 Qwen3 ASR 模型。

执行顺序：

1. 检查 `model_path` 是否配置。
2. 检查 `model_path` 指向的路径是否存在。
3. 动态导入 `torch` 和 `Qwen3ASRModel`。
4. 调用 `Qwen3ASRModel.from_pretrained()` 加载模型。

模型加载调用形态是：

```python
Qwen3ASRModel.from_pretrained(
    self.config.model_path,
    dtype=_resolve_torch_dtype(torch, self.config.dtype),
    device_map=self.config.device_map,
    max_new_tokens=self.config.max_new_tokens,
)
```

这里把 `torch` 和 `qwen_asr` 放在 `_load_model()` 内部导入，是为了避免模块 import 阶段就强制要求本地模型依赖存在。普通单测可以 patch `_load_model()`，不需要真实加载模型。

## 8. transcribe 的完整时序

`transcribe()` 是上层调用 ASR 的入口。

完整顺序是：

1. 检查 `_closing`。
   - 如果 client 正在关闭，抛出 `ASR_CLIENT_CLOSED`。
2. 调用 `validate_audio_source()` 校验音频来源。
   - 请求必须且只能提供 `audio_path` 或 `audio_bytes` 中的一种。
3. 调用 `_ensure_worker()`。
   - 如果 queue 不存在，创建 `asyncio.Queue(maxsize=max_queue_size)`。
   - 如果 worker 不存在或已经结束，创建后台 worker task。
4. 创建当前请求的 future。
5. 创建 `_AsrJob`。
   - 保存 request。
   - 保存 future。
   - 保存入队时间 `enqueued_at_ms`。
6. 使用 `put_nowait()` 把 job 放入队列。
7. 如果队列已满，抛出 `ASR_PROVIDER_BUSY`。
8. `await future`，等待 worker 设置结果或异常。
9. 如果调用方取消等待，则 cancel future 并重新抛出 `CancelledError`。

这个设计让 `transcribe()` 对外是 async 接口，但真正的模型推理不会直接阻塞 event loop。

## 9. queue 和 worker 的职责

queue 和 worker 的作用不是并发 batch，而是串行化和背压。

worker 主循环 `_worker_loop()` 会：

1. 从 queue 中取出 job。
2. 如果取到 `_StopJob`，退出 worker。
3. 如果 job 的 future 已取消，跳过这个 job。
4. 使用 `asyncio.to_thread()` 调用 `_transcribe_sync()`。
5. 推理成功后设置 `future.set_result(result)`。
6. 推理失败后设置 `future.set_exception(exc)`。
7. 最后调用 `queue.task_done()`。

同一个 `Qwen3LocalAsrClient` 内只有一个 worker，因此模型调用是串行的。这样可以降低本地模型并发访问的风险，也让队列容量成为明确的背压边界。

## 10. 音频输入如何进入模型

`_transcribe_sync()` 会先调用 [audio_input.py](audio_input.py) 里的 `load_float32_mono_audio()`。

音频来源规则：

- 必须提供 `audio_path` 或 `audio_bytes`。
- 不能两个都提供。
- 不能两个都不提供。

支持的音频格式：

- `pcm_s16le`
- `wav`

处理结果是 `AudioArray`：

- `samples`：float32 mono 音频数组
- `sample_rate`：采样率

然后传给模型：

```python
model.transcribe(
    audio=(audio.samples, audio.sample_rate),
    language=self.config.language,
)
```

注意：本地模型收到的不是原始文件路径，而是已经标准化后的 `(samples, sample_rate)`。

## 11. 模型输出如何变成 transcript

`_extract_text()` 负责从模型返回值中提取文本。

规则是：

1. 如果 `results` 为空，返回空字符串。
2. 取第一个结果 `results[0]`。
3. 如果第一个结果是 dict，读取 `text` 字段。
4. 否则读取对象属性 `text`。
5. 如果取到的值不是字符串，返回空字符串。

当前实现只取首个候选结果，不做多候选合并，也不做额外文本后处理。

## 12. AsrResult 返回结构

`_transcribe_sync()` 最后返回统一 `AsrResult`。

主要字段：

- `transcript`
  - `_extract_text(results).strip()` 的结果。

- `segments`
  - 当前固定为空列表。

- `confidence`
  - 当前固定为 `None`。

- `timing`
  - `started_at_ms`
  - `ended_at_ms`
  - `latency_ms`
  - `provider_latency_ms`

- `provider_info`
  - `provider = "qwen3_local"`
  - `model = self.config.model_path`
  - `request_id = None`
  - `raw = {...}`

`provider_info.raw` 中包含：

- `trace_id`
- `queue_wait_ms`
- `audio_prepare_ms`
- `infer_latency_ms`
- `model_load_ms`
- `model_loaded_at_ms`
- `audio_duration_ms`
- `bytes_len`
- `language`
- `sample_rate`
- `result_count`

这些字段适合调试、测试记录和性能观察，不建议业务逻辑强依赖 `raw` 的具体结构。

## 13. 错误和关闭行为

### 配置错误

这些情况通常会抛出 `ASR_INVALID_CONFIG`：

- `max_queue_size < 1`
- `model_path` 未配置
- `model_path` 指向的路径不存在
- 配置文件不是合法 JSON
- 配置字段类型不符合预期

### provider 不支持

factory 收到未知 provider 时，会抛出 `ASR_UNSUPPORTED_PROVIDER`。

### 输入音频错误

这些情况会被视为输入错误：

- 没有提供音频来源
- 同时提供 `audio_path` 和 `audio_bytes`
- `audio_path` 指向的文件不存在
- `audio_bytes` 为空
- 音频格式不支持
- PCM 元数据不符合要求

### provider busy

如果队列已满，`transcribe()` 会抛出 `ASR_PROVIDER_BUSY`。

这表示当前本地 provider 忙，调用方可以稍后重试；它不代表模型加载失败或推理失败。

### provider error

这些情况通常会包装成 `ASR_PROVIDER_ERROR`：

- 缺少 `torch` 或 `qwen_asr`
- `Qwen3ASRModel.from_pretrained()` 失败
- `model.transcribe()` 推理失败
- 不支持的 dtype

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

需要注意：`close(drain=False)` 不一定能中断已经进入 `asyncio.to_thread()` 的底层模型推理线程。

## 14. 测试场景描述

这里不按“覆盖率”描述，而按行为场景描述。

### 场景一：请求输入校验

目标：确认 ASR 请求必须提供合法音频来源。

应验证：

- 不提供音频来源会失败。
- 同时提供 `audio_path` 和 `audio_bytes` 会失败。
- 只提供 `audio_bytes` 可以成功。
- 只提供 `audio_path` 可以成功。

对应测试场景在 [test_asr_client_core.py](../../tests/asr_client/test_asr_client_core.py) 的 `test_asr_request_validation`。

### 场景二：factory 和配置初始化

目标：确认 provider 选择和 client 初始化行为符合预期。

应验证：

- 默认 provider 是 `qwen3_local`。
- 未知 provider 会被拒绝。
- `qwen3_local` 必须有有效 `model_path`。
- 创建 `Qwen3LocalAsrClient` 时会立即触发模型加载。

对应测试场景是 `test_asr_factory`。

### 场景三：队列串行处理

目标：确认多个请求不会并发调用同一个本地模型。

应验证：

- 多个请求可以排队完成。
- 模型最大同时活跃调用数为 1。
- 返回结果按入队顺序完成。
- 每个请求的 `trace_id` 可以正确进入 `provider_info.raw`。

对应测试场景是 `test_qwen3_local_queue` 的串行队列部分。

### 场景四：队列满时返回 busy

目标：确认本地模型忙时有明确背压行为。

应验证：

- 当第一个请求正在推理、第二个请求占满队列时，第三个请求会失败。
- 失败错误码是 `ASR_PROVIDER_BUSY`。
- 这个错误表示容量不足，不表示 provider 损坏。

对应测试场景是 `test_qwen3_local_queue` 的 queue full 部分。

### 场景五：取消排队任务

目标：确认调用方取消等待后，worker 不会继续处理已取消的排队 job。

应验证：

- 排队中的 task 可以被 cancel。
- worker 取到已取消 job 时会跳过。
- 被取消的 job 不会触发模型调用。
- 已经在推理中的 job 仍可以正常完成。

对应测试场景是 `test_qwen3_local_cancel_close` 的取消部分。

### 场景六：关闭 client

目标：确认关闭后 worker 能退出，新请求会被拒绝。

应验证：

- `close(drain=True)` 会等待队列任务完成后停止 worker。
- worker task 最终进入 done 状态。
- close 后再次调用 `transcribe()` 会返回 `ASR_CLIENT_CLOSED`。
- `close(drain=False)` 会失败 pending jobs，避免请求永久挂起。

对应测试场景是 `test_qwen3_local_cancel_close` 的关闭部分。

### 场景七：真实模型 smoke

目标：确认在真实本地模型、真实音频和真实依赖环境下，完整链路可以跑通。

前置条件：

- `PIXEL_SOUL_ASR_REAL_SMOKE=1`
- `PIXEL_SOUL_ASR_SMOKE_WAV` 指向真实 WAV 文件
- ASR config provider 是 `qwen3_local`
- `model_path` 存在
- 本机具备 `torch`、`qwen_asr`、CUDA/GPU 或相应运行环境

应验证：

- client 可以加载真实模型。
- 真实 WAV 可以转写。
- 返回值的 provider 是 `qwen3_local`。
- `transcript` 是字符串。
- `queue_wait_ms` 和 `infer_latency_ms` 等 raw timing 字段存在。

对应测试场景在 [test_asr_client_smoke.py](../../tests/asr_client/test_asr_client_smoke.py) 的 `test_smoke_qwen3_local_real_model`。

### 场景八：测试记录生成

目标：确认测试过程能留下可追踪记录，方便后续分析。

记录内容包括：

- case 开始和结束事件
- local test call 结果
- real model call 结果
- timing 汇总
- latest 测试结果目录

对应记录逻辑在 [asr_test_recorder.py](../../tests/asr_client/asr_test_recorder.py)。

## 15. 常见误解

1. 模型不是第一次 `transcribe()` 时加载，而是 client 初始化时立即加载。
2. queue 和 worker 是第一次 `transcribe()` 时才创建。
3. `async transcribe()` 不代表模型本身是异步推理；同步推理通过 `asyncio.to_thread()` 放到线程里执行。
4. queue 是背压和串行化机制，不是并发 batch 队列。
5. 队列满返回 `ASR_PROVIDER_BUSY`，不是 `ASR_PROVIDER_ERROR`。
6. `model_path` 必须指向本地存在的模型目录，不会自动下载模型。
7. 取消排队请求可以阻止它被 worker 处理，但不一定能中断已经进入模型推理线程的请求。
8. `_extract_text()` 当前只取首个结果的 `text`。
9. `provider_info.raw` 是调试和观测信息，不建议作为稳定业务接口依赖。
10. core 测试通过只说明 client 逻辑可用，不代表真实模型、GPU、依赖环境都可用；真实链路还需要 smoke 测试。

## 16. 建议维护关注点

后续维护这个 client 时，优先关注这些边界：

1. `model_path` 和运行环境是否匹配。
2. `dtype` 与当前硬件是否兼容。
3. `max_queue_size` 是否符合实际并发压力。
4. `close(drain=True)` 是否可能因为长推理导致等待过久。
5. `close(drain=False)` 是否满足调用方对快速退出的要求。
6. `qwen_asr` 升级后返回结构是否仍兼容 `_extract_text()`。
7. 是否需要把 `language` 从 client 级配置扩展为 request 级配置。
8. 是否需要把当前串行 worker 扩展为多实例或多模型池；如果要扩展，必须重新设计并发安全和显存占用策略。
