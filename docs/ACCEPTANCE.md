# Pixel Soul Manga 验收标准 v0.5-interaction

## 1. 按键验收

| 编号 | 验收项 |
|---|---|
| AC-KEY-001 | KEY 和 BOOT_KEY 均使用 `espressif/button` 组件识别事件。 |
| AC-KEY-002 | BOOT 单击在普通状态下切换到下一页。 |
| AC-KEY-003 | BOOT 双击在任意状态返回 Home。 |
| AC-KEY-004 | BOOT 长按在任意主页面打开 AI Footer。 |
| AC-KEY-005 | AI Footer 激活时，BOOT 单击关闭/取消 AI Footer，不执行下一页。 |
| AC-KEY-006 | AI Footer 激活时，BOOT 双击停止 AI 会话并返回 Home。 |
| AC-KEY-007 | AI Footer 激活时，BOOT 长按重新进入 LISTENING。 |
| AC-KEY-008 | Game 页 KEY 单击得分 +1。 |
| AC-KEY-009 | Game 页 KEY 长按触发连击/连续得分。 |
| AC-KEY-010 | Button 回调中不得直接调用 LVGL API。 |

## 2. 页面验收

| 编号 | 验收项 |
|---|---|
| AC-PAGE-001 | 设备启动后默认进入 Home。 |
| AC-PAGE-002 | 页面循环为 Home -> Game -> Info -> Home。 |
| AC-PAGE-003 | v0.5 不存在独立 Chat 页面。 |
| AC-PAGE-004 | Home 显示时间、环境信息和角色区域。 |
| AC-PAGE-005 | Game 显示木鱼、功德反馈和角色/背景。 |
| AC-PAGE-006 | Info 显示设备状态列表。 |
| AC-PAGE-007 | AI Footer 打开时不切换当前主页面。 |

## 3. AI Footer 验收

| 编号 | 验收项 |
|---|---|
| AC-AI-001 | BOOT 长按后 FooterBar 切换为 AI Footer。 |
| AC-AI-002 | AI Footer 初始显示 `LISTENING...`。 |
| AC-AI-003 | Mock 流程可模拟 `LISTENING -> UPLOADING -> THINKING -> SPEAKING -> DONE`。 |
| AC-AI-004 | 收到 AI 回复后 Footer 显示 `AI: <display_text>`。 |
| AC-AI-005 | AI Error 时 Footer 显示错误状态，随后自动回默认 Footer。 |
| AC-AI-006 | AI Footer 可被 BOOT 单击关闭。 |
| AC-AI-007 | AI Footer 可被 BOOT 双击强制关闭并回 Home。 |

## 4. 唤醒词验收

| 编号 | 验收项 |
|---|---|
| AC-WAKE-001 | 系统定义默认唤醒词“你好，小智”。 |
| AC-WAKE-002 | P0 可不实现真实唤醒词，但必须保留 WakeWordService 接口。 |
| AC-WAKE-003 | P1 可通过测试事件模拟 `APP_EVENT_WAKE_WORD_DETECTED`。 |
| AC-WAKE-004 | 唤醒词事件行为必须等同于 BOOT 长按。 |
| AC-WAKE-005 | AI 会话期间 WakeWordService 应暂停监听，避免麦克风资源冲突。 |

## 5. Footer 长文本验收

| 编号 | 验收项 |
|---|---|
| AC-FOOTER-001 | P0 Footer 长文本策略必须固定且清晰。 |
| AC-FOOTER-002 | P1 支持分段轮播显示长文本。 |
| AC-FOOTER-003 | P2 可实现更精细水平滚动，若性能不足可回退到分段轮播。 |
| AC-FOOTER-004 | 云端 `display_text` 不应超过 40 个中文字符。 |
| AC-FOOTER-005 | Footer 滚动或轮播不得影响按键响应。 |

## 6. 系统验收

| 编号 | 验收项 |
|---|---|
| AC-SYS-001 | P0 连续运行 30 分钟不死机。 |
| AC-SYS-002 | 页面切换响应时间小于 300ms。 |
| AC-SYS-003 | AI Footer 打开/关闭响应时间小于 300ms。 |
| AC-SYS-004 | UI 在 1bit 屏上清晰可读。 |
| AC-SYS-005 | 所有 UI 更新必须在 LVGL/UI Task 中执行。 |
