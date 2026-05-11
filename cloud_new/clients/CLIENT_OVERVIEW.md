# cloud_new Client 业务模型与运行逻辑

> 范围：当前 `cloud_new/clients` 实际包含 `asr_client` 与 `tts_client`。未发现独立的 `cloud_new/clients/agent_client` 包。

## 1. 总体抽象

```text
+--------------------------+
| JSON config / env / path |
+-------------+------------+
              |
              v
+--------------------------+
| load_*_client_config()   |
+-------------+------------+
              |
              v
+--------------------------+
| *ClientConfig            |
+-------------+------------+
              |
              v
+--------------------------+
| create_*_client()        |
+-------------+------------+
              |
              v
+--------------------------+
| provider client          |
+-------------+------------+
              |
              v
+--------------------------+
| Request dataclass        |
+-------------+------------+
              |
              v
+--------------------------+
| validate / queue / worker|
+-------------+------------+
              |
              v
+--------------------------+
| model / HTTP / MCP call  |
+-------------+------------+
              |
              v
+--------------------------+
| Result + timing + raw    |
+--------------------------+
```

核心文件分工：

```text
base.py        -> 统一 Client 接口

types.py       -> Request / Result / timing / provider_info

config.py      -> 从 path/env/json 加载配置

factory.py     -> 根据 provider 创建具体实现

errors.py      -> 统一错误码与异常

client_*.py    -> 具体 provider 接入逻辑
```

## 2. ASR Client：音频转文本

当前 provider：

```text
qwen3_local -> Qwen3LocalAsrClient -> 本地 Qwen3-ASR 模型
```

业务流程：

```text
+------------------------------------+
| AsrRequest                         |
| - audio_path or audio_bytes        |
| - metadata(format/rate/ch/lang)    |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| validate_audio_source()            |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| Qwen3LocalAsrClient.transcribe()   |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| asyncio.Queue job                  |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| worker sequentially consumes jobs  |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| load_float32_mono_audio()          |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| Qwen3ASRModel.transcribe()         |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| AsrResult                          |
| - transcript                       |
| - segments                         |
| - timing                           |
| - provider_info                    |
+------------------------------------+
```

生命周期：

```text
create_asr_client()
        |
        v
Qwen3LocalAsrClient.__init__()
        |
        v
load model once
        |
        v
model stays warm while client/process lives
        |
        v
transcribe() reuses loaded model
        |
        v
close() stops queue worker
```

阅读重点：ASR 的慢启动主要来自模型加载；预热后，只要 client 与 Python 进程不退出，后续请求复用同一个模型实例。

## 3. TTS Client：文本转音频

当前 provider：

```text
gpt_sovits_api -> GptSovitsApiTtsClient -> HTTP POST 127.0.0.1:9880

voxcpm2        -> VoxCpm2TtsClient        -> upload ref wav / MCP tools.call / download audio
```

业务流程：

```text
+------------------------------------+
| TtsRequest                         |
| - text                             |
| - voice(voice_id/lang/speed/etc.)  |
| - output(bytes/file/wav)           |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| validate_tts_request()             |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| TtsClient.synthesize()             |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| asyncio.Queue job                  |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| worker sequentially consumes jobs  |
+------------------+-----------------+
                   |
                   v
+------------------------------------+
| provider-specific call             |
+------------------+-----------------+
                   |
       +-----------+------------+
       |                        |
       v                        v
+-------------------+    +-------------------+
| GPT-SoVITS API    |    | VoxCPM2 MCP       |
| POST /            |    | tools/call        |
+---------+---------+    +---------+---------+
          |                        |
          +-----------+------------+
                      |
                      v
+------------------------------------+
| TtsResult                          |
| - audio bytes/path                 |
| - timing                           |
| - provider_info                    |
+------------------------------------+
```

## 4. GPT-SoVITS API Client 细节

```text
+-------------------------------+
| TtsRequest(text, voice_id)    |
+---------------+---------------+
                |
                v
+-------------------------------+
| find voice preset             |
| - refer_wav_path              |
| - prompt_text                 |
| - prompt_language             |
+---------------+---------------+
                |
                v
+-------------------------------+
| build payload                 |
| - text                        |
| - text_language               |
| - refer_wav_path              |
| - prompt_text                 |
| - top_k/top_p/temperature     |
| - speed/sample_steps/if_sr    |
+---------------+---------------+
                |
                v
+-------------------------------+
| HTTP POST /                   |
+---------------+---------------+
                |
                v
+-------------------------------+
| return wav bytes or file path |
+-------------------------------+
```

边界约束：

```text
GptSovitsApiTtsClient only calls API
        |
        v
it does not start/stop GPT-SoVITS service
        |
        v
service lifecycle belongs to cloud runtime startup/shutdown
```

## 5. 配置加载顺序

ASR：

```text
explicit path
     |
     v
PIXEL_SOUL_ASR_CONFIG
     |
     v
asr_client.config.json
     |
     v
asr_client.config.example.json
```

TTS：

```text
explicit path
     |
     v
PIXEL_SOUL_TTS_CONFIG
     |
     v
tts_client.config.json
     |
     v
tts_client.config.example.json
```

## 6. 队列与并发控制

```text
+----------------------+     +--------------------+
| external async calls | --> | validate request   |
+----------------------+     +---------+----------+
                                      |
                                      v
                            +--------------------+
                            | asyncio.Queue      |
                            | max_queue_size     |
                            +---------+----------+
                                      |
                                      v
                            +--------------------+
                            | single worker      |
                            +---------+----------+
                                      |
                                      v
                            +--------------------+
                            | provider call      |
                            +---------+----------+
                                      |
                                      v
                            +--------------------+
                            | future result      |
                            +--------------------+
```

作用：

```text
serialize provider calls
        |
        v
protect GPU/model/external service
        |
        v
use max_queue_size as backpressure
        |
        v
close(drain=True) waits queued jobs then stops worker
```

## 7. 推荐阅读顺序

```text
1. types.py
   -> 先理解业务输入输出

2. base.py
   -> 看统一接口

3. config.py
   -> 看配置如何进入系统

4. factory.py
   -> 看 provider 如何被选择

5. client_*.py
   -> 看 provider 真实调用路径

6. audio_input.py / validation.py / audio_normalizer.py
   -> 看音频输入输出转换细节
```

## 8. 一句话总结

```text
cloud_new Client = config driven
                 + provider factory
                 + typed request/result
                 + async queue serialization
                 + provider implementation isolation
```

ASR 偏本地模型常驻；TTS 偏外部服务/API 调用；二者通过统一的配置、factory、Request/Result 和队列 worker 模型保持一致。
