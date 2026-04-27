# Pixel Soul Manga UI 规范 v0.5-interaction

## 1. 显示约束

| 项目 | 约束 |
|---|---|
| 分辨率 | 400×300 |
| 方向 | 横屏 |
| 色彩 | 1bit 黑白 |
| UI 框架 | LVGL |
| 风格 | 黑白像素漫画风 |

禁止依赖：

- 灰阶
- 渐变
- 阴影
- 半透明
- 复杂抗锯齿
- 整屏复杂 bitmap

## 2. 页面结构

v0.5 采用三主页面 + AI Footer：

```text
Top Status Bar
Main Page Content
FooterBar / AI Footer
```

建议高度：

| 区域 | 高度建议 |
|---|---:|
| Top Status Bar | 28-32 px |
| FooterBar | 42-52 px |
| Main Content | 216-230 px |

## 3. FooterBar 设计

FooterBar 是本版本的核心交互组件。

### 3.1 默认 Footer

用于显示页面操作提示。

示例：

```text
BOOT下一页  双击HOME  长按AI
```

Game 页示例：

```text
KEY得分  长按连击  BOOT下一页
```

### 3.2 AI Footer

BOOT 长按或唤醒词触发后，默认 Footer 替换为 AI Footer。

状态文本：

| 状态 | 显示 |
|---|---|
| Listening | `LISTENING...` |
| Uploading | `UPLOADING...` |
| Thinking | `THINKING...` |
| Speaking | `SPEAKING...` |
| Result | `AI: <display_text>` |
| Error | `AI ERROR` |

## 4. AI Footer 长文本策略

由于 Footer 区域高度有限，长文本显示需要分阶段实现。

### 4.1 P0：截断显示

- 如果文本超过可视宽度，截断并显示省略号。
- 示例：`AI: 今天可能会下雨...`

### 4.2 P1：分段轮播

- 将文本按 14-18 个中文字符切段。
- 每段显示约 1.2-1.8 秒。
- 不做连续滚动，降低刷新压力。

### 4.3 P2：水平滚动

推荐参数：

| 项目 | 建议 |
|---|---:|
| 滚动方向 | 从右向左 |
| 首轮停顿 | 800 ms |
| 末尾停顿 | 1000 ms |
| 滚动速度 | 20-40 px/s |
| 刷新频率 | 5-10 fps |
| 循环次数 | 1-2 次 |

如果实机刷新压力过高，应回退到分段轮播。

## 5. 字体规范

| 内容 | 建议字号 |
|---|---:|
| 状态栏 | 12-16 px |
| Footer 状态 | 16-18 px |
| 主时间 | 40-56 px |
| 中文正文 | ≥16 px |
| 标签 | 12-16 px |

## 6. 线条规范

| 元素 | 建议 |
|---|---:|
| 普通边框 | 2 px |
| 重点边框 | 3 px |
| 分割线 | 1-2 px |
| 漫画装饰线 | 少量、粗线 |

## 7. 角色 Sprite

建议尺寸：

| 尺寸 | 资源占用 |
|---|---:|
| 64×64 1bit | 512 bytes |
| 96×96 1bit | 1152 bytes |

每个状态建议 2-4 帧。

## 8. 页面 UI 要点

### Home

- 左侧或中央显示角色。
- 右侧/底部显示时间、日期、温湿度。
- Footer 默认显示导航与 AI 提示。

### Game

- 木鱼/得分元素保持图标化。
- KEY 单击反馈必须清晰。
- 连击和得分应大字号显示。

### Info

- 使用列表形式展示设备状态。
- 不做复杂配置入口。
- P0 只展示状态，后续可扩展分组。

### AI Footer

- AI 状态优先显示在底部。
- 长文本不进入主页面区域。
- 如果 AI Footer 打开，不改变当前主页面内容。

