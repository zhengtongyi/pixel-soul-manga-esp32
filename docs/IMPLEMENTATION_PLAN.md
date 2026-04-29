# P0 实施计划 v0.5-interaction

## 目标

在不接入真实云端、不实现真实唤醒词、不实现真实音频流的前提下，完成三主页面、按键、AI Footer Mock 的产品壳闭环。

## Step 1：工程骨架

- 创建 ESP-IDF 工程。
- 移植官方 RLCD + LVGL Demo。
- 建立 `components/` 目录。

## Step 2：ButtonService

- 引入 `espressif/button`。
- 注册 KEY / BOOT_KEY。
- 映射事件：
  - BOOT_SINGLE -> APP_EVENT_BUTTON { BOOT, SINGLE_CLICK }
  - BOOT_DOUBLE -> APP_EVENT_BUTTON { BOOT, DOUBLE_CLICK }
  - BOOT_LONG -> APP_EVENT_BUTTON { BOOT, LONG_PRESS }
  - KEY_SINGLE -> APP_EVENT_BUTTON { KEY, SINGLE_CLICK }
  - KEY_LONG -> APP_EVENT_BUTTON { KEY, LONG_PRESS }
  - KEY_HOLD -> APP_EVENT_BUTTON { KEY, LONG_HOLD }
  
  BOOT 按键的业务映射由 AppCore Dispatcher 完成：
  - SINGLE_CLICK -> APP_EVENT_NAV_NEXT_PAGE
  - DOUBLE_CLICK -> APP_EVENT_NAV_HOME
  - LONG_PRESS -> APP_EVENT_AI_ACTIVATE

## Step 3：EventBus

- 实现基础队列。
- 所有输入事件都进入 EventBus。
- 不在回调中直接操作页面。

## Step 4：PageManager

- 实现三页：Home、Game、Info。
- BOOT 单击循环页面。
- BOOT 双击回 Home。

## Step 5：FooterBarManager

- 实现默认 Footer。
- 实现 AI Footer 状态：LISTENING / THINKING / SPEAKING / RESULT / ERROR。

## Step 6：ChatOverlayController + MockAIClient

- BOOT 长按打开 AI Footer。
- 模拟状态：LISTENING -> THINKING -> SPEAKING -> RESULT。
- 显示固定回复：`AI: 记得带伞`。

## Step 7：Game 逻辑

- KEY 单击得分 +1。
- KEY 长按触发连击/连续得分。

## P0 验收

- 开机进入 Home。
- BOOT 单击：Home -> Game -> Info -> Home。
- BOOT 双击：任意状态回 Home。
- BOOT 长按：打开 AI Footer，显示 LISTENING。
- AI Footer Mock 状态完整流转。
- Game KEY 单击得分。
- 1bit UI 可读。
