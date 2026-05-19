# ButtonService 模块说明

## 1. 模块定位

ButtonService 负责把板上的 KEY 和 BOOT 两个物理按键包装成稳定的按键事件能力。

它不要求 AppCore 或 UI 直接理解 GPIO、按键消抖、长按计时、双击识别等底层细节。上层只需要：

```text
1. 初始化 ButtonService。
2. 注册按键事件回调。
3. 在回调中接收 button_service_event_t。
4. 由 AppCore 决定不同按键事件对应的产品行为。
```

当前链路是：

```text
BSP board config / service_config
  -> button_service_init()
  -> iot_button backend
  -> ButtonService callback adapter
  -> AppCore button event callback
  -> AppEvent / 产品状态机
```

ButtonService 的边界：

```text
ButtonService 负责：
  - 读取 Service 层按键 GPIO 配置。
  - 创建 KEY / BOOT 两个 iot_button 实例。
  - 注册单击、双击、长按、长按持续、长按释放等 callback。
  - 把底层 callback 统一转换成 button_service_event_t。
  - 给上层提供按键 ID / action 字符串转换函数。

ButtonService 不负责：
  - 决定 Home/Game/Info 页面跳转。
  - 决定 AI activate/cancel/end。
  - 决定配网、重置、业务动作。
  - 直接操作 UI。
```

## 2. 文件结构

```text
components/service/include/button_service.h
components/service/src/button/button_service.c
```

职责划分：

| 文件 | 作用 |
| --- | --- |
| `button_service.h` | 对外公开 ButtonService API、按键 ID、按键 action 和事件结构。 |
| `button_service.c` | ButtonService 主逻辑：创建按键、注册 iot_button callback、派发统一事件。 |

## 2.1 配置来源

ButtonService 当前使用 Service config 中映射过的 GPIO 和时间参数：

```text
SERVICE_GPIO_KEY
SERVICE_GPIO_BOOT_KEY
SERVICE_BUTTON_SHORT_PRESS_MS
SERVICE_BUTTON_DOUBLE_CLICK_MS
SERVICE_BUTTON_LONG_PRESS_MS
SERVICE_KEY_LONG_PRESS_MS
SERVICE_KEY_LONG_REPEAT_MS
SERVICE_KEY_PROVISIONING_PRESS_MS
```

其中：

```text
SERVICE_GPIO_KEY      -> BSP_BUTTON_KEY_GPIO
SERVICE_GPIO_BOOT_KEY -> BSP_BUTTON_BOOT_GPIO
```

也就是说：

```text
BSP 提供板级按键 GPIO。
Service config 定义 ButtonService 使用哪个 GPIO 和按键时间阈值。
ButtonService 只消费这些配置，不直接承担产品业务。
```

## 3. 对外接口

### 3.1 `button_service_init()`

```c
esp_err_t button_service_init(button_service_event_cb_t event_cb, void *ctx);
```

作用：

```text
初始化 ButtonService，创建 KEY / BOOT 两个按键对象，并注册按键事件回调。
```

入参：

| 参数 | 作用 |
| --- | --- |
| `event_cb` | 按键事件回调，可以为 NULL。 |
| `ctx` | 回调上下文，ButtonService 不解释，只原样传回。 |

内部主要步骤：

```text
1. 保存 event callback 和 ctx。
2. 如果已经初始化过，直接返回 ESP_OK。
3. 创建 KEY button。
4. 注册 KEY 单击、双击、长按开始、长按持续、长按释放 callback。
5. 创建 BOOT button。
6. 注册 BOOT 单击、双击、长按开始、长按释放 callback。
7. 标记 ButtonService 已初始化。
```

重要逻辑：

```text
1. ButtonService 是一次性初始化模块，重复调用不会重复创建按键对象。
2. callback 可以为 NULL，此时按键事件只在内部被识别，不会通知上层。
3. 任意一个按键创建或 callback 注册失败，init 会返回错误。
```

失败分支：

```text
KEY 创建失败             -> 返回错误
KEY callback 注册失败    -> 返回错误
BOOT 创建失败            -> 返回错误
BOOT callback 注册失败   -> 返回错误
```

注意：

```text
当前代码没有 deinit/stop 接口。
如果 init 中途失败，已经创建的 button handle 当前没有统一回收逻辑。
```

### 3.2 `button_action_to_str()`

```c
const char *button_action_to_str(button_action_t action);
```

作用：

```text
把 button_action_t 转成可读字符串。
```

常见返回：

```text
single_click
double_click
long_press
long_hold
long_release
very_long_press
none
unknown
```

主要用途：

```text
日志、调试输出、AppEvent 文本化。
```

### 3.3 `button_id_to_str()`

```c
const char *button_id_to_str(button_id_t id);
```

作用：

```text
把 button_id_t 转成可读字符串。
```

常见返回：

```text
KEY
BOOT
NONE
UNKNOWN
```

主要用途：

```text
日志、调试输出、AppEvent 文本化。
```

## 4. Event 数据模型

ButtonService 对上层只输出一个轻量事件：

```c
typedef struct {
    button_id_t id;
    button_action_t action;
} button_service_event_t;
```

字段说明：

| 字段 | 说明 |
| --- | --- |
| `id` | 哪个按键触发，当前为 KEY / BOOT。 |
| `action` | 触发了哪种动作，例如单击、双击、长按。 |

事件模型的意义：

```text
ButtonService 只描述“发生了什么按键事实”。
AppCore 再根据当前页面、AI 状态、网络状态等决定“这个事件要做什么”。
```

## 5. 按键 ID 和动作模型

当前按键 ID：

```c
typedef enum {
    BUTTON_ID_NONE = 0,
    BUTTON_ID_KEY,
    BUTTON_ID_BOOT,
} button_id_t;
```

当前动作：

```c
typedef enum {
    BUTTON_ACTION_NONE = 0,
    BUTTON_ACTION_SINGLE_CLICK,
    BUTTON_ACTION_DOUBLE_CLICK,
    BUTTON_ACTION_LONG_PRESS,
    BUTTON_ACTION_LONG_HOLD,
    BUTTON_ACTION_LONG_RELEASE,
    BUTTON_ACTION_VERY_LONG_PRESS,
} button_action_t;
```

动作含义：

| 动作 | 含义 |
| --- | --- |
| `SINGLE_CLICK` | 单击。 |
| `DOUBLE_CLICK` | 双击。 |
| `LONG_PRESS` | 长按开始，达到长按阈值时触发一次。 |
| `LONG_HOLD` | KEY 长按持续期间按固定间隔重复触发。 |
| `LONG_RELEASE` | 长按释放。 |
| `VERY_LONG_PRESS` | KEY 长按超过配网阈值时触发一次。 |

当前 KEY / BOOT 差异：

```text
KEY：支持 single / double / long_press / long_hold / long_release / very_long_press。
BOOT：支持 single / double / long_press / long_release。
```

## 6. 任务模型

ButtonService 自身没有创建 FreeRTOS task，也没有创建 queue/timer。

```text
ButtonService task：无
ButtonService queue：无
ButtonService timer：无
```

按键扫描、消抖、长按计时由底层 `iot_button` 组件处理。

从 ButtonService 视角看，运行模型是 callback 驱动：

```text
iot_button 内部扫描按键
  -> 触发底层 button callback
  -> ButtonService callback adapter
  -> post_button_event()
  -> event_cb(event, ctx)
  -> AppCore
```

ASCII 流程：

```text
button_service_init()
  |
  v
create KEY button
  |
  v
register KEY callbacks
  |
  v
create BOOT button
  |
  v
register BOOT callbacks
  |
  v
按键运行期由 iot_button 触发 callback
  |
  v
post_button_event(id, action)
  |
  v
AppCore callback
```

## 7. 重要逻辑分支

### 7.1 单击 / 双击

```text
KEY single click   -> BUTTON_ID_KEY  + SINGLE_CLICK
KEY double click   -> BUTTON_ID_KEY  + DOUBLE_CLICK
BOOT single click  -> BUTTON_ID_BOOT + SINGLE_CLICK
BOOT double click  -> BUTTON_ID_BOOT + DOUBLE_CLICK
```

这些事件不带业务含义，业务含义由 AppCore 决定。

### 7.2 KEY 长按开始

```text
KEY long press start
  -> 记录 s_key_long_start_ms
  -> 记录 s_last_key_long_post_ms
  -> 清除 s_key_very_long_posted
  -> 发送 LONG_PRESS
```

### 7.3 KEY 长按持续

```text
KEY long hold callback
  |
  v
held_ms >= SERVICE_KEY_PROVISIONING_PRESS_MS ?
  |-- yes 且 very_long 未发送
  |      -> 发送 VERY_LONG_PRESS
  |      -> 本次返回
  |
  no
  |
  v
距离上次 LONG_HOLD >= SERVICE_KEY_LONG_REPEAT_MS ?
  |-- no  -> 忽略
  |-- yes -> 发送 LONG_HOLD
```

这个设计让 KEY 可以同时支持：

```text
1. 长按开始事件。
2. 长按持续重复事件。
3. 超长按配网事件。
```

### 7.4 KEY / BOOT 长按释放

```text
KEY long release  -> BUTTON_ID_KEY  + LONG_RELEASE
BOOT long release -> BUTTON_ID_BOOT + LONG_RELEASE
```

释放事件适合上层结束 hold 行为，但当前 AI 交互方向已经倾向取消 KEY 直接驱动 AI turn。

## 8. 上层使用顺序

典型使用方式：

```text
app_core_start()
  |
  v
button_service_init(on_button_event, app_ctx)
  |
  v
用户按键
  |
  v
ButtonService 产生 button_service_event_t
  |
  v
AppCore 根据当前产品状态决定行为
```

上层不应该：

```text
1. 直接创建 KEY / BOOT 的 iot_button。
2. 在 UI 层直接解释物理按键。
3. 在 ButtonService 里写页面跳转、AI cancel/end、配网业务。
```

## 9. 重要设计取舍

### 9.1 ButtonService 只发事实事件

ButtonService 不把按键事件翻译成业务动作。

```text
按键事件：BOOT double_click
业务动作：可能是返回 Home，也可能是 AI end，也可能未来变成别的行为
```

这种分层让产品交互可以在 AppCore 调整，而不需要改底层按键模块。

### 9.2 KEY 支持 very long press

KEY 的 very long press 当前适合作为配网/重置这类强意图入口。

```text
SERVICE_KEY_PROVISIONING_PRESS_MS = 3000
```

这类动作由 ButtonService 检测时间阈值，但最终是否进入配网仍由 AppCore 决定。

### 9.3 无 stop/deinit

当前按键是常驻输入能力，初始化后一直工作。

```text
如果产品不需要动态关闭按键，暂时没有 stop/deinit 是可接受的。
```

## 10. 当前可验证点

ButtonService 可以通过真实按键 smoke 验证：

```text
1. button_service_init() 返回 ESP_OK。
2. KEY 单击能收到 KEY + SINGLE_CLICK。
3. KEY 双击能收到 KEY + DOUBLE_CLICK。
4. KEY 长按能收到 KEY + LONG_PRESS。
5. KEY 持续长按能按间隔收到 LONG_HOLD。
6. KEY 超过配网阈值能收到 VERY_LONG_PRESS 且只触发一次。
7. KEY 长按释放能收到 LONG_RELEASE。
8. BOOT 单击/双击/长按/释放能收到对应事件。
```

建议 smoke marker：

```text
TEST_BUTTON_SERVICE_INIT: PASS
TEST_BUTTON_KEY_SINGLE: PASS
TEST_BUTTON_KEY_DOUBLE: PASS
TEST_BUTTON_KEY_LONG: PASS
TEST_BUTTON_KEY_VERY_LONG: PASS
TEST_BUTTON_BOOT_SINGLE: PASS
TEST_BUTTON_BOOT_DOUBLE: PASS
TEST_BUTTON_SERVICE: PASS
```

## 11. 当前代码下的注意点

1. ButtonService 没有 snapshot，只有事件回调。
2. ButtonService 没有自己的 FreeRTOS task，底层计时和扫描由 `iot_button` 负责。
3. `button_service_init()` 重复调用会更新 callback/context，但不会重建 button。
4. KEY 支持 `VERY_LONG_PRESS`，BOOT 当前不支持。
5. init 中途失败时，当前没有显式清理已创建的 button handle。
6. 当前没有 deinit/stop 接口。
7. ButtonService 不应承载 AI 或页面业务逻辑。

## 12. 推荐后续补充

短期建议：

```text
1. 增加 ButtonService smoke 测试入口，打印每个按键事件。
2. 在 AppCore 层统一映射按键业务行为，避免 UI 或 Service 直接决策。
3. 明确 KEY very long press 当前是否用于配网、重置或调试入口。
```

如果要进一步增强健壮性：

```text
1. 给 ButtonService 增加 deinit，清理已创建的 iot_button handle。
2. init 中途失败时补充已创建资源的回收。
3. 如后续 BOOT 也需要 very long press，再单独增加，不提前泛化。
```
