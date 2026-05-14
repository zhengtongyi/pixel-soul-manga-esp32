# Gateway 设计开发说明

本文只描述 `gateway.py` 的最小实现。`DeviceSession` 的连接拥有和业务消息处理，见 [DeviceSession 设计开发说明](./device_session_设计开发说明.md)。

## 1. 文件边界

```text
cloud_new/app/
  gateway.py
  device_session.py
  gateway_业务需求.md
  gateway_设计开发说明.md
  device_session_业务需求.md
  device_session_设计开发说明.md
```

Gateway 只做入口握手，代码应保持短小。

## 2. 运行期对象

```python
sessions: dict[str, DeviceSession]
```

MVP 不新增：

- `device_registry.py`
- `session_registry.py`
- Gateway 输出 buffer
- CSV 设备记忆

## 3. Gateway 主流程

伪代码：

```python
async def handle_device_ws(ws):
    connect = await recv_json(ws)
    device_id = parse_device_id(connect)
    audio_config = parse_audio_config(connect)
    transport = WebSocketTransport(ws)
    session = DeviceSession(
        device_id=device_id,
        pipeline=pipeline_factory(),
        transport=transport,
        audio_config=audio_config,
    )

    old = sessions.get(device_id)
    if old is not None:
        await old.close()

    sessions[device_id] = session
    try:
        await session.run(connect)
    finally:
        if sessions.get(device_id) is session:
            sessions.pop(device_id, None)
```

Gateway 读取第一条 `connect` 后，不再读取该连接上的普通业务消息。

## 4. Gateway 错误

Gateway 只处理入口错误：

1. 第一帧不是 JSON。
2. 第一条消息不是 `connect`。
3. `device_id` 缺失或非法。
4. `audio_config` 缺失或不支持。
5. 创建 `DeviceSession` 失败。

其他业务错误由 `DeviceSession` 返回给设备。

## 5. 测试计划

后续 `gateway.py` 落地后，默认单测只覆盖入口行为：

1. 第一条必须是 `connect`。
2. 合法 `connect` 创建 `DeviceSession`。
3. Gateway 调用 `session.run(connect)`。
4. `run()` 返回后移除 `sessions[device_id]`。
5. 同一 `device_id` 新连接会关闭旧 session。

真实 provider smoke 不属于 Gateway 默认测试。
