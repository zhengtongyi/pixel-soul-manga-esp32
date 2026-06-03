# UI 原型说明 v0.5-interaction

v0.5 后，UI 原型应从“四页面”更新为：

1. Home 主页面。
2. Game 主页面。
3. Info 主页面。
4. AI Footer 状态组件，而不是独立 Chat 页面。

AI Footer 至少需要以下状态原型：

- Default Footer：普通操作提示。
- Cold Start：`WAIT SESSION`。
- Listening：`LISTENING...`。
- Thinking：`THINKING...`。
- Speaking：`SPEAKING...` 或 AI 文本。
- Result：`AI: <text>`。
- Error：`AI ERROR`。

长文本阶段策略：

- P0：截断。
- P1：分段轮播。
- P2：水平滚动。

建议后续补充以下 PNG：

```text
home_1bit_v0.5.png
game_1bit_v0.5.png
info_1bit_v0.5.png
footer_default.png
footer_listening.png
footer_thinking.png
footer_result_scroll.png
footer_error.png
```
