# 风险登记表 v0.5-interaction

| 编号 | 风险 | 概率 | 影响 | 等级 | 应对措施 | 验证方式 | 状态 |
|---|---|---:|---:|---|---|---|---|
| R-001 | 1bit UI 实机可读性不足 | 高 | 高 | P0 | 使用降维 UI、限制字体和边框、避免灰阶 | P0 UI Spike | Open |
| R-002 | RLCD 刷新性能不足 | 中 | 高 | P0 | 降低动画帧率，Footer 滚动后置 | 页面切换与 Footer Mock 测试 | Open |
| R-003 | Footer 水平滚动导致卡顿 | 中 | 中 | P1/P2 | P0 截断，P1 分段轮播，P2 再滚动 | Footer 文本压力测试 | Open |
| R-004 | BOOT 单击与 AI Footer 关闭逻辑冲突 | 中 | 中 | P0 | AI Footer 激活时 BOOT 单击优先关闭，不翻页 | 按键验收 AC-KEY-005 | Open |
| R-005 | 唤醒词误触发 | 中 | 中 | P2 | 阈值调试，增加确认音效，支持关闭唤醒词 | WakeWordService 测试 | Open |
| R-006 | 唤醒词占用 Mic，和 AI 录音冲突 | 高 | 高 | P2 | AudioService 统一仲裁，AI 会话期间暂停唤醒词 | Mic 资源测试 | Open |
| R-007 | 用户说出唤醒词后第一句话丢失 | 中 | 中 | P2 | MVP 采用唤醒后再说问题；高级版再做连续捕获 | 语音流程测试 | Open |
| R-008 | 云端回复过长，Footer 显示不下 | 高 | 中 | P3 | Cloud v1 统一 reply_text，优先控制在 100 中文字符内，端侧保留 UTF-8 安全截断/滚动 | 协议测试 | Open |
| R-009 | 自研云端范围膨胀 | 高 | 高 | P3 | Cloud P0-P3 分阶段，不在 P0 做真实 AI | 里程碑审查 | Open |
| R-010 | 音频链路调试复杂 | 高 | 高 | P2 | 先 WAV 播放，再 Mic RMS，再 AI 音频 | Audio Spike | Open |
| R-011 | 设备云端协议漂移 | 中 | 高 | P3 | 以 cloud/docs/CLOUD_PROTOCOL.md 的 HTTP v1 为当前对接基线，WebSocket 作为后续扩展 | 协议兼容测试 | Open |
| R-012 | API Key 泄露 | 中 | 高 | P3 | 第三方 AI Key 只保存在云端，ESP32 不保存 | 代码审查 | Open |
| R-013 | LVGL 线程安全问题 | 中 | 高 | P0 | 只允许 UI Task 调用 LVGL API | 静态检查/代码审查 | Open |
| R-014 | KEY 长按连击刷分过快影响 UI | 中 | 低 | P0 | 连击限速 150-200ms 或改为一次性 +5 | Game 测试 | Open |
| R-015 | Info 页状态过多导致拥挤 | 中 | 低 | P1 | P0 只做核心状态，后续分组 | UI 验收 | Open |

## 风险处理优先级

P0 必须优先验证：

1. R-001：1bit UI 可读性。
2. R-002：页面刷新性能。
3. R-004：BOOT 交互冲突。
4. R-013：LVGL 线程安全。

P2 前必须验证：

1. R-006：Mic 资源仲裁。
2. R-010：音频链路。

P3 前必须验证：

1. R-008：reply_text 长度。
2. R-011：协议稳定性。
3. R-012：API Key 安全。
