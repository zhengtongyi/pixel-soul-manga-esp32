# UI 规范

Pixel Soul Manga ESP32 使用 400x300 横屏 1bit 黑白反射屏。UI 目标是黑白像素漫画风，优先可读、稳定和低刷新压力。

## 显示约束

| 项目 | 约束 |
|---|---|
| 分辨率 | 400x300 |
| 方向 | 横屏 |
| 色彩 | 1bit 黑白 |
| UI 框架 | LVGL |
| 风格 | 黑白像素漫画风 |

避免依赖灰阶、渐变、阴影、半透明、复杂抗锯齿和整屏复杂 bitmap。

## Shell 布局

```text
0   ┌────────────────────────┐
    │ Top Status Bar         │ 32 px
32  ├────────────────────────┤
    │ Main Page Content      │ 212 px  x=6, y=38, w=388, h=212
250 ├────────────────────────┤
    │ FooterBar / AI Footer  │ 42 px   x=6, y=252, w=388, h=42
294 └────────────────────────┘
```

## Footer

FooterBar 是全局固定底栏，不归单个页面直接管理。

默认 Footer：

| 页面 | 默认提示 |
|---|---|
| Home | `BOOT 下一页` / `BOOT长按 AI` / `BOOT双击 HOME` |
| Game | `KEY 得分` / `KEY长按 连击` |
| Info | `KEY 长按3秒配网` |

AI Footer：

| 状态 | 显示 |
|---|---|
| Wake Prompt | `请说：你好，小智` |
| Cold Start | `WAIT SESSION` |
| Listening | `LISTENING...` |
| Thinking | `THINKING...` |
| Speaking | 云端 `output_text` |
| Error | `AI ERROR` 或具体错误提示 |

规则：

- AI Footer 激活时隐藏默认操作提示。
- 页面切换只更新主 content；AI Footer 不因页面切换而自动关闭。
- AI 回复文本使用 `LV_LABEL_LONG_SCROLL_CIRCULAR`，保留完整回复文本，不在 App 层截断。

## 字体

| 内容 | 字体策略 |
|---|---|
| 状态栏 | 项目中文/数字字体 + LVGL 内置 symbol |
| Footer 默认提示 | `pixel_soul_cn_16` |
| AI 回复 | `pixel_soul_cn_chat_16` |
| 主时间 | `pixel_soul_num_50` |
| 中文正文 | `pixel_soul_cn_16/20/24` |
| 自定义图标 | 页面专用 icon font |

## 页面

### Home

- 左侧显示角色图资源。
- 右上显示日期和大号时间。
- 右下显示温度、湿度。
- 保持三个主要容器边框，不使用 content 外边框。

### Game

- 背景使用 `img_game_bg`。
- 木鱼使用 `img_game_muyu_idle` / `img_game_muyu_hit`。
- KEY 单击加 1 并触发 hit 图，短延迟后回 idle。
- P0 不要求独立 Combo 计数或底部分数栏。

### Info

- 内容框承载 Wi-Fi、IP、AI、Mic、SD Card、Time 等状态。
- 行列表使用固定列宽，图标、名称、冒号和值垂直居中。
- 右下角可放置 `INFO_CAT` 装饰图像。

## 图片资料

UI 草图和效果图位于 [ui/](ui/README.md)。
