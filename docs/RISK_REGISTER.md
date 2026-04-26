# Pixel Soul Manga 风险登记表

| 字段 | 内容 |
|---|---|
| 文档版本 | v0.4-cn |
| 状态 | 中文风险基线 |

## 风险清单

| ID | 风险 | 概率 | 影响 | 等级 | 缓解策略 | 验证方式 | 状态 |
|---|---|---|---|---|---|---|---|
| R-001 | 1bit UI 实机可读性不足 | 高 | 高 | P0 | 使用降维 UI；中文 >=16px；边框 2-3px | P0 UI Spike | Open |
| R-002 | RLCD flush 性能不足 | 中 | 高 | P0 | 降低动画帧率；少用整屏刷新 | 页面切换与动画测试 | Open |
| R-003 | Button 短按/长按/双击误触 | 中 | 中 | P0 | 使用 `espressif/button`；串口验证事件 | Button Spike | Open |
| R-004 | 模块耦合失控 | 中 | 高 | P0 | 强制 EventBus + Service/Controller 分层 | Code Review | Open |
| R-005 | LVGL 线程安全问题 | 中 | 高 | P0 | 只有 LVGL Task 操作 UI；回调只投递事件 | 压力测试 | Open |
| R-006 | 音频链路调试困难 | 高 | 高 | P2 | 先 WAV 播放，再 Mic RMS，再 AI 音频 | Audio Spike | Open |
| R-007 | 自研云端范围膨胀 | 高 | 高 | Cloud | 分 Cloud P0-P3，不一开始做流式 | 里程碑检查 | Open |
| R-008 | 端云协议漂移 | 中 | 高 | Cloud | 冻结 CLOUD_PROTOCOL；协议版本化 | 协议兼容测试 | Open |
| R-009 | API Key 泄露 | 中 | 高 | Cloud | Key 只保存在云端；固件不存第三方 Key | 代码审查 | Open |
| R-010 | ASR/LLM/TTS 延迟过高 | 中 | 中 | Cloud P2 | MVP 接受非流式；后续流式优化 | 延迟统计 | Open |
| R-011 | SoftAP 配网复杂 | 中 | 中 | P2 | P0 写死配置；P2 再做 SoftAP | 配网 Spike | Open |
| R-012 | SD 卡缺失导致崩溃 | 中 | 中 | P2 | StorageService 提供默认内置资源 | 拔卡测试 | Open |
| R-013 | 资源过大占用 Flash/RAM | 中 | 中 | P1/P2 | 禁止整屏复杂图片；使用小 sprite | 资源预算检查 | Open |
| R-014 | 真实云端 AI 阻塞 P0 | 高 | 高 | P0 | P0 必须使用 MockAIClient | P0 验收 | Mitigated |
| R-015 | Info 替代 Settings 导致配置能力不足 | 中 | 低 | MVP | 配置通过 SoftAP/Web 完成，Info 仅展示 | PRD 审查 | Accepted |

## 优先验证 Spike

1. **UI Spike**：实机显示 Home 1bit 静态页。
2. **Button Spike**：验证 KEY / BOOT 的短按、长按、双击事件。
3. **PageManager Spike**：跑通 Home / Game / Info / Chat 流转。
4. **Cloud P0 Spike**：WebSocket Mock Server 返回固定 AI 状态和文本。
5. **Audio Spike**：KEY 播放 WAV，Mic 输出 RMS。

## 风险管理原则

- P0 阶段只验证产品壳，不接真实云端。
- 每个高风险模块必须先做 Spike，再进入正式实现。
- 新增需求必须评估是否扩大 MVP 范围。
- 风险状态应随开发推进更新。
