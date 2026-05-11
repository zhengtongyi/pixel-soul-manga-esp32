是的，这样更好：

```text
所有 Hermes 实例都支持 read/list
但只能读取“当前实例 / 当前 profile”自己的 USER.md / MEMORY.md
```

也就是：

```bash
hermes -p deepseek-v4-flash
  → read user
  → ~/.hermes/profiles/deepseek-v4-flash/memories/USER.md

hermes -p esp32-gemini
  → read user
  → ~/.hermes/profiles/esp32-gemini/memories/USER.md

hermes 默认实例
  → read user
  → ~/.hermes/memories/USER.md
```

## 设计原则

不要传 profile 参数，也不要允许指定路径。

`read/list` 只接受：

```json
{
  "action": "read",
  "target": "user"
}
```

或：

```json
{
  "action": "list",
  "target": "memory"
}
```

然后内部通过当前 Hermes 进程的：

```python
get_hermes_home()
```

自动定位对应 profile 的 memory 目录。

注意：这里不要手写 profile 路径。`get_hermes_home()` 只应该被视为当前
Hermes 进程的唯一数据根；如果启动器没有给该进程设置 profile-scoped
`HERMES_HOME`，它可能回退到默认 `~/.hermes`。因此实现和测试都应该以当前
进程实际解析出的 `get_hermes_home() / "memories"` 为准，而不是仅根据
`active_profile` 文件推断路径。

---

## 推荐实现

### 1. 给 `MemoryStore` 增加 `read`

在 `MemoryStore` 类里加：

```python
def read(self, target: str) -> Dict[str, Any]:
    """Return all current curated memory entries for the selected target.

    This is a full-store listing only:
    - no query parameter
    - no substring search
    - no LLM
    - no session history lookup
    """
    with self._file_lock(self._path_for(target)):
        self._reload_target(target)
        entries = self._entries_for(target)
        message = "Entries listed." if entries else "No entries found."
        return self._success_response(target, message)
```

这里关键是：

```python
self._path_for(target)
```

必须使用当前 `MemoryStore` 的路径管理逻辑。只要现有代码里 `MemoryStore` 是基于：

```python
get_hermes_home() / "memories"
```

那它天然就是 profile 隔离的。

文件不存在时也要兼容：`USER.md` / `MEMORY.md` 不存在、为空，或短暂读失败时，
`read/list` 都不应该报错；应该按空 memory 处理，返回 `success=true`、
`entries=[]`、`entry_count=0`、`usage=0% ...`。现有 `_read_file()` 已经具备
这个行为，`read()` 只要走 `_reload_target()` / `_success_response()` 即可。
不需要为了读取主动创建空的 `USER.md` / `MEMORY.md`，但 `_file_lock()` 可以创建
父目录和 `.lock` 文件。

---

### 2. 在 `memory_tool()` 里加 action 分支

把原来的：

```python
elif action == "remove":
    if not old_text:
        return tool_error("old_text is required for 'remove' action.", success=False)
    result = store.remove(target, old_text)
else:
    return tool_error(f"Unknown action '{action}'. Use: add, replace, remove", success=False)
```

改成：

```python
elif action == "remove":
    if not old_text:
        return tool_error("old_text is required for 'remove' action.", success=False)
    result = store.remove(target, old_text)

elif action in ("read", "list"):
    result = store.read(target)

else:
    return tool_error(
        f"Unknown action '{action}'. Use: add, replace, remove, read, list",
        success=False,
    )
```

不再需要 profile gate。

---

### 3. 更新 schema enum

把：

```python
"enum": ["add", "replace", "remove"],
```

改成：

```python
"enum": ["add", "replace", "remove", "read", "list"],
```

---

### 4. 更新 action 描述

把描述改成类似：

```python
"ACTIONS: add (new entry), replace (update existing -- old_text identifies it), "
"remove (delete -- old_text identifies it), "
"read/list (return all current curated entries for the selected target; no query/search/LLM).\n\n"
```

`old_text` 描述建议改成：

```python
"old_text": {
    "type": "string",
    "description": "Short unique substring identifying the entry to replace or remove. Not used for read/list."
}
```

`content` 描述也可以补一句：

```python
"content": {
    "type": "string",
    "description": "Entry content for add or replace. Not used for read/list/remove."
}
```

---

## 最终语义

### `read/list target=user`

读取当前 profile 的：

```text
<current_hermes_home>/memories/USER.md
```

返回：

```json
{
  "success": true,
  "target": "user",
  "entries": [
    "用户喜欢简短回答",
    "用户正在开发 ESP32 桌宠项目"
  ],
  "usage": "...",
  "entry_count": 2,
  "message": "Entries listed."
}
```

### `read/list target=memory`

读取当前 profile 的：

```text
<current_hermes_home>/memories/MEMORY.md
```

返回该文件按：

```text
\n§\n
```

拆分后的 entries。

---

## 不建议这样做

不要支持：

```json
{
  "action": "read",
  "target": "user",
  "profile": "esp32-prod"
}
```

也不要支持：

```json
{
  "action": "read",
  "path": "/home/xxx/.hermes/..."
}
```

原因：

```text
1. 会破坏 profile 隔离
2. 有越权读取其他实例 memory 的风险
3. 多实例并发时容易读错
4. Hermes 本来就已经通过 HERMES_HOME 管理当前 profile
```

---

## 测试方法

先给两个 profile 写不同记忆：

```bash
hermes -p deepseek-v4-flash
```

添加一条 user memory：

```text
请调用 memory 工具，action=add，target=user，content=这是 deepseek 实例的用户记忆测试
```

再：

```bash
hermes -p esp32-gemini
```

添加：

```text
请调用 memory 工具，action=add，target=user，content=这是 gemini 实例的用户记忆测试
```

然后分别读：

```text
请调用 memory 工具，action=read，target=user，只返回工具结果
```

预期：

```text
deepseek-v4-flash 只能看到 deepseek 的 USER.md
esp32-gemini 只能看到 gemini 的 USER.md
```

同时补一个空文件/缺失文件测试：

```text
在一个没有 USER.md / MEMORY.md 的新 profile 中调用：
memory action=read target=user
memory action=list target=memory
```

预期：

```json
{
  "success": true,
  "entries": [],
  "entry_count": 0,
  "message": "No entries found."
}
```

该测试还应该确认返回结果来自当前进程的 `get_hermes_home()/memories`，而不是
根据 `active_profile` 手动拼出来的路径。

---

## 一句话方案

**把 `read/list` 作为所有 profile 都可用的 memory action；不要做 profile gate；不要传 profile/path；只通过 `get_hermes_home()/memories` 读取当前实例自己的 `USER.md` / `MEMORY.md`。**
