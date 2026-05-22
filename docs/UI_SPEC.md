# Pixel Soul Manga UI 规范 v0.5-interaction

## 1. 显示约束

| 项目 | 约束 |
|---|---|
| 分辨率 | 400×300 |
| 方向 | 横屏 |
| 色彩 | 1bit 黑白 |
| UI 框架 | LVGL |
| 风格 | 黑白像素漫画风 |

禁止依赖灰阶、渐变、阴影、半透明、复杂抗锯齿和整屏复杂 bitmap。

## 2. Shell 尺寸

v0.5 采用三主页面 + 全局 AI Footer：

```text
0   ┌────────────────────────┐
    │ Top Status Bar         │ 32 px
32  ├────────────────────────┤
    │ Main Page Content      │ 212 px  内容框：x=6, y=38, w=388, h=212
250 ├────────────────────────┤
    │ FooterBar / AI Footer  │ 42 px   底栏：x=6, y=252, w=388, h=42
294 └────────────────────────┘
```

实现上保留 6px 左右边距，使内容区与 FooterBar 统一宽度。

## 3. FooterBar 设计

FooterBar 是全局固定底栏，不归单个页面直接管理。

默认模式显示页面操作提示：

| 页面 | 默认 Footer |
|---|---|
| Home | `BOOT 下一页` / `BOOT长按 AI` / `BOOT双击 HOME` |
| Game | `KEY 得分` / `KEY长按 连击` |
| Info | `KEY 长按3秒配网` |

视觉结构：

- 白底黑框，圆角 4。
- `BOOT` / `KEY` chip 为黑底白字。
- 多组操作之间使用竖向虚线分隔。
- AI Footer 激活时隐藏默认操作容器，只显示 AI 文本。
- 页面切换只更新主 content；AI Footer 激活时，Footer 不随 BOOT 单击/双击页面切换而回到默认提示。

## 4. AI Footer 长文本策略

Footer 长文本采用统一策略：**优先短句，超出 Footer 宽度时水平循环滚动**。

- App/Footer model 保留协议内完整回复文本，不再额外按短字节数截断。
- Footer label 使用 `LV_LABEL_LONG_SCROLL_CIRCULAR`。
- AI 回复使用独立 `pixel_soul_cn_chat_16` 字库，覆盖 3500 常用汉字、日常对话扩展字和常见标点。
- P0 不做自定义分段轮播；如实机刷新压力过高，P1 再回退到分段轮播。

AI 状态文本：

| 状态 | 显示 |
|---|---|
| Listening | `LISTENING...` |
| Thinking | `THINKING...` |
| Speaking | 云端回复文本 |
| Result | `<text>` |
| Done | `DONE` |
| Error | `AI ERROR`，随后自动回默认 Footer |

音频上传和等待云端处理统一显示 `THINKING...`，不单独显示 `UPLOADING...`；设备侧不区分 `display_text / speak_text`，Footer 直接显示云端返回的 `text`。

## 5. 字体规范

| 内容 | 字体策略 |
|---|---|
| 状态栏 | 项目中文/数字字体 + LVGL 内置 symbol |
| Footer | 默认操作提示使用 `pixel_soul_cn_16`，AI 回复使用 `pixel_soul_cn_chat_16` |
| 主时间 | `pixel_soul_num_50` |
| 中文正文 | `pixel_soul_cn_16/20/24` |
| 自定义图标 | 页面专用 icon font |

## 6. 线条规范

| 元素 | 建议 |
|---|---:|
| 普通边框 | 2 px |
| 重点边框 | 3 px |
| 分割线 | 1-2 px |
| 漫画装饰线 | 少量、粗线 |

## 7. 页面 UI

### Home

- 不使用 content 外边框，只保留三个主要容器边框。
- 左侧显示 `206×206` 角色图资源。
- 右上为时间卡：短实线、星形图标、日期、虚线、大号时间。
- 右下为环境卡：温度、湿度两行，星星/温度/湿度均使用自定义图标字体。

### Game

- 不使用 content 外边框。
- 背景使用 `img_game_bg`，木鱼使用 `img_game_muyu_idle` / `img_game_muyu_hit`。
- 气泡显示 `功德+N`。
- KEY 单击加 1 并触发 hit 图，180ms 后回 idle。
- KEY 长按按 180ms 间隔连续加分。
- P0 不要求显示独立 Combo 计数或底部分数栏。

### Info

- 使用单个内容框承载 6 行设备状态：Wi-Fi、IP、AI、Mic、SD Card、Time。
- 行列表采用 Flex column 均匀分布；每行内部固定列宽，图标、名称、冒号和值垂直居中。
- 右下角使用 `INFO_CAT` 图像趴在内容框下横线附近。
- LVGL 内置 symbol 与自定义 icon font 分开使用。

### AI Footer

- AI 状态只显示在 Footer，不创建独立 Chat 页面。
- 如果 AI Footer 打开，不改变当前主页面内容。
