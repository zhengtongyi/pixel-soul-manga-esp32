# PowerService 模块说明

## 1. 模块定位

PowerService 负责把板载电池与充电状态封装成一个稳定的硬件观测 Service。

它不要求 App 或 UI 直接理解 ADC、分压电阻、电池电压换算、充电芯片 `CHG/STAT` 引脚等底层细节。上层只需要：

```text
1. 初始化 PowerService。
2. 启动周期采样任务。
3. 通过 snapshot 读取当前电池状态。
4. 在数据变化时刷新状态栏模型。
```

PowerService 的边界：

```text
PowerService 负责：
  - 初始化电池 ADC 采样能力。
  - 周期读取电池采样值。
  - 把 ADC 电压换算为电池实际电压。
  - 把电池电压估算为百分比。
  - 可选读取 CHG/STAT GPIO，判断是否正在充电。
  - 维护 power_snapshot_t。
  - 通知上层电源状态有更新。

PowerService 不负责：
  - 页面显示。
  - 状态栏图标选择。
  - 低电量关机。
  - 休眠、省电、动态降频等电源策略。
  - 充电电流、充满状态、健康度等精细电池管理。
```

也就是说，PowerService 是“电源观测能力”，不是完整 PMIC 管理模块。

更具体地说，PowerService 的输入和输出应该非常克制：

```text
输入：
  - ADC 采样值。
  - ADC 校准结果。
  - 电池分压比例。
  - 可选 CHG/STAT GPIO 电平。

输出：
  - power_snapshot_t。
  - 电源状态变化事件或 callback。

不输出：
  - UI 文案。
  - LVGL 图标。
  - 关机/休眠决策。
  - 充电器控制命令。
```

这个边界的目的，是让 PowerService 成为“硬件事实 -> 稳定 snapshot”的转换层。App 看到的是电量事实，不需要知道这些事实来自 ADC、GPIO 还是未来的 PMIC。

## 2. v1 能力范围

v1 只覆盖状态栏需要的最小能力：

```text
Battery Monitor:
  - 读取电池 ADC，默认参考官方 ADC demo 的 ADC1 Channel 3。
  - 输出 voltage_mv。
  - 输出 percent。

Charge Monitor:
  - 支持可选 CHG/STAT GPIO。
  - GPIO 未配置时 charge_valid=false。
  - GPIO 配置后输出 charging=true/false。

UI Link:
  - AppModel 读取 PowerService snapshot。
  - UI 根据 battery_percent 显示电池图标。
  - charging=true 时额外显示 LV_SYMBOL_CHARGE。
```

v1 不使用“电压持续上升”推断充电状态。该方案不需要额外 GPIO，但响应慢且容易误判，所以暂不采用。

## 2.1 前置阅读

实现 PowerService 前建议先读这些官方文档。本文只总结项目设计，外设 API 细节以 Espressif 文档为准。

| 主题 | 官方链接 | 阅读目的 |
| --- | --- | --- |
| ADC Oneshot Driver | [ESP-IDF v5.5.3 ADC Oneshot Mode Driver](https://docs.espressif.com/projects/esp-idf/zh_CN/v5.5.3/esp32s3/api-reference/peripherals/adc_oneshot.html) | 理解 `adc_oneshot_new_unit()`、`adc_oneshot_config_channel()`、`adc_oneshot_read()` 的使用流程。 |
| ADC Calibration Driver | [ESP-IDF v5.5.3 ADC Calibration Driver](https://docs.espressif.com/projects/esp-idf/zh_CN/v5.5.3/esp32s3/api-reference/peripherals/adc_calibration.html) | 理解为什么要把 raw ADC 转成校准后的 mV，再做电池电压换算。 |
| GPIO Driver | [ESP-IDF v5.5.3 GPIO Driver](https://docs.espressif.com/projects/esp-idf/zh_CN/v5.5.3/esp32s3/api-reference/peripherals/gpio.html) | 理解 CHG/STAT 充电状态引脚作为输入 GPIO 时如何配置和读取。 |
| ADC Continuous Driver | [ESP-IDF v5.5.3 ADC Continuous Mode Driver](https://docs.espressif.com/projects/esp-idf/zh_CN/v5.5.3/esp32s3/api-reference/peripherals/adc_continuous.html) | 扩展阅读。PowerService v1 不需要连续采样，但理解它有助于区分 oneshot 与 continuous 的适用场景。 |

PowerService v1 只需要 ADC oneshot + ADC calibration。电池电压是慢变量，状态栏显示不需要 continuous ADC。

## 3. 配置草案

配置建议分为 BSP 板级资源和 Service 业务参数。

```text
BSP config:
  - BSP_BAT_ADC_GPIO
  - BSP_BAT_ADC_UNIT
  - BSP_BAT_ADC_CHANNEL
  - BSP_CHG_STATUS_GPIO

Service config:
  - SERVICE_POWER_BAT_ADC_GPIO
  - SERVICE_POWER_BAT_ADC_UNIT
  - SERVICE_POWER_BAT_ADC_CHANNEL
  - SERVICE_POWER_BAT_ADC_ATTEN
  - SERVICE_POWER_BAT_ADC_BITWIDTH
  - SERVICE_POWER_BAT_DIVIDER_RATIO
  - SERVICE_POWER_CHG_GPIO
  - SERVICE_POWER_CHG_ACTIVE_LEVEL
  - SERVICE_POWER_SAMPLE_INTERVAL_MS
  - SERVICE_POWER_EMPTY_MV
  - SERVICE_POWER_FULL_MV
```

默认值建议：

| 配置项 | 默认值 | 说明 |
| --- | --- | --- |
| `SERVICE_POWER_BAT_ADC_GPIO` | `BSP_BAT_ADC_GPIO` | 电池 ADC 输入 GPIO，官方 ADC demo 对应 `GPIO4/BAT_ADC`。 |
| `SERVICE_POWER_BAT_ADC_UNIT` | `ADC_UNIT_1` | 官方 ADC demo 使用 ADC1。 |
| `SERVICE_POWER_BAT_ADC_CHANNEL` | `ADC_CHANNEL_3` | 官方 ADC demo 使用 Channel 3。 |
| `SERVICE_POWER_BAT_ADC_ATTEN` | `ADC_ATTEN_DB_12` | 覆盖电池分压后的 ADC 输入范围。 |
| `SERVICE_POWER_BAT_ADC_BITWIDTH` | `ADC_BITWIDTH_12` | 官方 ADC demo 使用 12-bit。 |
| `SERVICE_POWER_BAT_DIVIDER_RATIO` | `3.0f` | 电池分压换算比例，按 `200K + 100K` 分压假设。 |
| `SERVICE_POWER_CHG_GPIO` | `GPIO_NUM_NC` | 充电状态 GPIO。未确认接线前默认不可用。 |
| `SERVICE_POWER_CHG_ACTIVE_LEVEL` | `0` | 常见充电芯片 `STAT` 充电时拉低；最终以原理图和实测为准。 |
| `SERVICE_POWER_SAMPLE_INTERVAL_MS` | `30000` | 电量变化慢，30 秒采样一次即可。 |
| `SERVICE_POWER_EMPTY_MV` | `3000` | 百分比线性映射下限，先对齐官方 ADC demo。 |
| `SERVICE_POWER_FULL_MV` | `4120` | 百分比线性映射上限，先对齐官方 ADC demo。 |

如果落地到 `Kconfig` 或 `sdkconfig.defaults`，建议每个配置项都保留类似下面的注释，避免后续维护者只看到一堆数字：

```c
// 电池 ADC 输入 GPIO。当前板卡官方 ADC demo 使用 BAT_ADC，对应 ADC1 Channel 3。
#define SERVICE_POWER_BAT_ADC_GPIO      BSP_BAT_ADC_GPIO

// ADC unit。优先使用 ADC_UNIT_1，避免 ADC2 与 Wi-Fi 等资源存在潜在冲突。
#define SERVICE_POWER_BAT_ADC_UNIT      ADC_UNIT_1

// ADC channel。当前硬件基线来自官方 ADC demo 的 ADC_CHANNEL_3。
#define SERVICE_POWER_BAT_ADC_CHANNEL   ADC_CHANNEL_3

// ADC 衰减。12dB 适合读取更高输入电压范围；这里读取的是电池分压后的 ADC 端电压。
#define SERVICE_POWER_BAT_ADC_ATTEN     ADC_ATTEN_DB_12

// ADC 位宽。12-bit 对齐官方 demo，raw 范围通常为 0-4095。
#define SERVICE_POWER_BAT_ADC_BITWIDTH  ADC_BITWIDTH_12

// 电池实际电压 = ADC 校准电压 * 分压比例。
// 例如 200K + 100K 分压时，ADC 端约为电池电压的 1/3，所以比例约为 3.0。
#define SERVICE_POWER_BAT_DIVIDER_RATIO 3.0f

// 充电状态 GPIO。未确认 CHG/STAT 是否接入 ESP32 前保持 GPIO_NUM_NC。
#define SERVICE_POWER_CHG_GPIO          GPIO_NUM_NC

// 充电有效电平。常见充电芯片 STAT 在充电时拉低，但必须以原理图/实测为准。
#define SERVICE_POWER_CHG_ACTIVE_LEVEL  0

// 采样间隔。电池电压是慢变量，状态栏显示不需要高频读取。
#define SERVICE_POWER_SAMPLE_INTERVAL_MS 30000

// 电量百分比估算下限。低于该电压按 0% 显示。
#define SERVICE_POWER_EMPTY_MV          3000

// 电量百分比估算上限。高于该电压按 100% 显示。
#define SERVICE_POWER_FULL_MV           4120
```

配置原则：

```text
BSP 只描述板子上有什么引脚。
Service config 描述 PowerService 如何使用这些引脚。
App/UI 不直接依赖 GPIO 或 ADC 参数。
```

## 3.1 官方 ADC demo 基线

当前板卡官方示例：

```text
D:\Tools\ESP-IDF\ESP32-S3-RLCD-4.2-Demo\ESP32-S3-RLCD-4.2-Demo\02_ESP-IDF\03_ADC_Test
```

示例中的 ADC 采样路径：

```text
ADC_UNIT_1
ADC_CHANNEL_3
ADC_ATTEN_DB_12
ADC_BITWIDTH_12
adc_cali_create_scheme_curve_fitting()
adc_oneshot_read()
adc_cali_raw_to_voltage()
voltage = calibrated_adc_mv * 0.001f * 3
```

PowerService 实现时应优先复用这个硬件基线，而不是重新猜 ADC 通道。

差异点只保留在 Service 配置中：

```text
官方 demo:
  - 每 1 秒打印一次 ADC raw 和 battery voltage。
  - 电量百分比使用 3.0V 到 4.12V 线性映射。

PowerService:
  - 默认 30 秒采样一次。
  - 输出稳定 snapshot 给 AppModel。
  - 百分比区间仍保留为配置，方便实机校准。
```

## 3.2 关键方法：电池 ADC 采样

采样方法的目标不是直接得到电量，而是得到“当前 ADC 引脚上的校准电压”。建议把这个动作收敛成一个小函数，例如：

```c
static esp_err_t power_read_adc_mv(uint16_t *out_adc_mv);
```

它的输入来自 PowerService 初始化时保存的 ADC 资源：

```text
adc_oneshot_unit_handle_t adc_unit
adc_cali_handle_t adc_cali
SERVICE_POWER_BAT_ADC_CHANNEL
```

它的输出是：

```text
out_adc_mv:
  ADC 引脚端电压，单位 mV。
  注意：这还不是电池实际电压。
```

采样流程：

```text
1. 确认 adc_ready=true。
2. 调用 adc_oneshot_read(adc_unit, channel, &raw)。
3. raw 读取失败：返回错误，不更新电池 snapshot。
4. 调用 adc_cali_raw_to_voltage(adc_cali, raw, &adc_mv)。
5. 校准失败：返回错误，不用 raw 值猜电压。
6. adc_mv 合法后返回 ESP_OK。
```

伪代码：

```c
static esp_err_t power_read_adc_mv(uint16_t *out_adc_mv)
{
    if (!out_adc_mv || !s_power_ctx.adc_ready) {
        return ESP_ERR_INVALID_STATE;
    }

    int raw = 0;
    esp_err_t err = adc_oneshot_read(s_power_ctx.adc_unit,
                                     SERVICE_POWER_BAT_ADC_CHANNEL,
                                     &raw);
    if (err != ESP_OK) {
        return err;
    }

    int adc_mv = 0;
    err = adc_cali_raw_to_voltage(s_power_ctx.adc_cali, raw, &adc_mv);
    if (err != ESP_OK || adc_mv <= 0) {
        return err == ESP_OK ? ESP_ERR_INVALID_RESPONSE : err;
    }

    *out_adc_mv = (uint16_t)adc_mv;
    return ESP_OK;
}
```

为什么 v1 用单次 oneshot 采样：

```text
1. 电池电压是慢变量，不需要 continuous ADC。
2. 状态栏只需要粗略电量，不需要高频波形。
3. 官方 demo 也是 oneshot 读取。
4. 单次采样流程更短，便于先验证硬件基线。
```

如果实机发现电量跳动明显，可以在 v2 增加轻量滤波，但建议仍保持方法边界不变：

```text
v1:
  one raw -> adc_mv

v2:
  N 次 adc_mv -> median/average -> filtered_adc_mv
```

不要让 UI 触发采样。采样属于 PowerService 的周期任务，UI/AppModel 只读取缓存 snapshot。

## 3.3 关键方法：ADC 电压换算为电池电压

`adc_cali_raw_to_voltage()` 得到的是 ADC 引脚端电压，不是电池原始电压。因为电池电压通常高于 ADC 允许输入范围，板子会用分压电阻把电池电压降下来再送入 ADC。

分压模型：

```text
VBAT
  -> R_up
  -> ADC node
  -> R_down
  -> GND
```

抽象局部原理图：

```mermaid
flowchart TB
    VBAT["B+ / VBAT<br/>电池实际电压 battery_mv"]
    RUP["R_up<br/>上分压电阻<br/>示例: 200K"]
    ADCNODE["ADC node / BAT_ADC<br/>ADC 引脚端电压 adc_mv"]
    RDOWN["R_down<br/>下分压电阻<br/>示例: 100K"]
    GND["GND"]
    ADC["ESP32-S3 ADC1 CH3<br/>adc_oneshot_read()<br/>adc_cali_raw_to_voltage()"]

    VBAT --> RUP --> ADCNODE --> RDOWN --> GND
    ADCNODE -. "采样点" .-> ADC
```

读图时抓住两个电压：

```text
battery_mv:
  B+ / VBAT 对 GND 的电压，也就是电池实际电压。

adc_mv:
  ADC node 对 GND 的电压，也就是 ESP32 ADC 实际测到的电压。
```

公式：

```text
adc_mv = battery_mv * R_down / (R_up + R_down)
battery_mv = adc_mv * (R_up + R_down) / R_down
```

当前文档暂按官方 demo 的 `* 3` 作为硬件基线，也就是假设：

```text
R_up = 200K
R_down = 100K
divider_ratio = (200K + 100K) / 100K = 3.0
battery_mv = adc_mv * 3.0
```

建议把换算收敛为一个独立函数：

```c
static uint16_t power_adc_mv_to_battery_mv(uint16_t adc_mv);
```

伪代码：

```c
static uint16_t power_adc_mv_to_battery_mv(uint16_t adc_mv)
{
    float battery_mv = adc_mv * SERVICE_POWER_BAT_DIVIDER_RATIO;

    if (battery_mv < 0) {
        return 0;
    }
    if (battery_mv > UINT16_MAX) {
        return UINT16_MAX;
    }
    return (uint16_t)(battery_mv + 0.5f);
}
```

边界说明：

```text
adc_mv:
  ADC 引脚端电压。

battery_mv:
  估算出的电池实际电压。

SERVICE_POWER_BAT_DIVIDER_RATIO:
  来自硬件分压电阻。当前按官方 demo 暂取 3.0f，后续需要用原理图/实测校准。
```

校准失败时不要绕过 `adc_cali_raw_to_voltage()` 直接用 raw 算电池电压。raw 与真实电压的关系受芯片、衰减、校准参数影响，直接用 raw 会让电量显示更不稳定。

## 3.4 关键方法：电池电压估算百分比

百分比估算是 UI 友好的投影，不是精密 SOC。建议单独收敛成：

```c
static uint8_t power_battery_mv_to_percent(uint16_t battery_mv);
```

v1 线性公式：

```text
percent = (battery_mv - empty_mv) * 100 / (full_mv - empty_mv)
percent = clamp(percent, 0, 100)
```

默认值：

```text
empty_mv = 3000
full_mv  = 4120
```

伪代码：

```c
static uint8_t power_battery_mv_to_percent(uint16_t battery_mv)
{
    if (battery_mv <= SERVICE_POWER_EMPTY_MV) {
        return 0;
    }
    if (battery_mv >= SERVICE_POWER_FULL_MV) {
        return 100;
    }

    uint32_t span = SERVICE_POWER_FULL_MV - SERVICE_POWER_EMPTY_MV;
    uint32_t used = battery_mv - SERVICE_POWER_EMPTY_MV;
    return (uint8_t)((used * 100U + span / 2U) / span);
}
```

为什么不是精密电量：

```text
1. 锂电池电压和容量不是线性关系。
2. 电压受负载、电池内阻、温度、老化影响。
3. 当前没有 fuel gauge，也没有实机放电曲线。
4. v1 目标只是状态栏电量粗略显示。
```

因此百分比字段应该理解为“显示估算值”，不是电池管理系统中的真实 SOC。

## 4. Snapshot 草案

PowerService 对上层暴露只读 snapshot。

```c
typedef struct {
    bool valid;
    uint16_t voltage_mv;
    uint8_t percent;
    bool charge_valid;
    bool charging;
} power_snapshot_t;
```

字段语义：

| 字段 | 语义 |
| --- | --- |
| `valid` | 电池 ADC 数据是否有效。无 ADC、ADC 初始化失败或读数异常时为 `false`。 |
| `voltage_mv` | 换算后的电池实际电压，单位 mV。 |
| `percent` | 电量百分比，范围 `0-100`。 |
| `charge_valid` | 充电状态是否有硬件依据。`SERVICE_POWER_CHG_GPIO=GPIO_NUM_NC` 时为 `false`。 |
| `charging` | 是否正在充电。只有 `charge_valid=true` 时才有业务意义。 |

无效状态建议：

```text
valid=false:
  - voltage_mv=0
  - percent=0

charge_valid=false:
  - charging=false
```

这样 AppModel 和 UI 可以保持简单，不需要猜测未知状态。

snapshot 设计的重点不是字段多，而是语义稳定：

```text
valid=false:
  代表“当前没有可靠电池读数”，不是“电池没电”。

percent=0:
  只有 valid=true 时才代表估算电量为 0%。

charge_valid=false:
  代表“没有硬件依据判断充电”，不是“没有充电”。

charging=false:
  只有 charge_valid=true 时才代表明确未充电。
```

因此 AppModel 投影时建议保留 `battery_valid` 和 `charge_valid`，不要把未知状态直接折叠成低电量或未充电。

## 4.1 Public API 草案

PowerService 对外 API 建议保持少量、只读、事件驱动：

```c
typedef void (*power_service_event_cb_t)(void *user_ctx);

esp_err_t power_service_init(const power_service_config_t *config);
esp_err_t power_service_start(void);
esp_err_t power_service_stop(void);
esp_err_t power_service_get_snapshot(power_snapshot_t *out_snapshot);
esp_err_t power_service_set_event_callback(power_service_event_cb_t cb, void *user_ctx);
```

API 边界：

| API | 职责 | 不做什么 |
| --- | --- | --- |
| `power_service_init()` | 初始化 ADC/GPIO 资源和默认 snapshot。 | 不启动周期任务。 |
| `power_service_start()` | 启动周期采样。 | 不立即刷新 UI。 |
| `power_service_stop()` | 停止采样任务，释放或挂起运行资源。 | 不改变系统电源状态。 |
| `power_service_get_snapshot()` | 复制当前 snapshot。 | 不触发一次新的 ADC 采样。 |
| `power_service_set_event_callback()` | 注册状态变化通知。 | 不传递 UI 模型或文案。 |

为什么 `get_snapshot()` 不直接采样：

```text
1. UI/AppModel 调用 snapshot 时不应阻塞在 ADC 采样和校准流程上。
2. 多个 UI 刷新点读取 snapshot 时，不应引发多次硬件读取。
3. 周期采样和状态变化通知可以让时序更可控。
```

## 5. 核心流程

PowerService 的主流程应保持短而直观：

```text
Init ADC/GPIO
  -> Sample Battery
  -> Read Charge GPIO
  -> Update Snapshot
  -> Notify App if changed
```

建议的运行方式：

```text
power_service_init()
  - 初始化 ADC 采样资源。
  - 如果配置了 CHG GPIO，则初始化 GPIO 输入。
  - 初始化 snapshot 默认值。

power_service_start()
  - 启动周期采样任务。

power_service_task
  - 每 SERVICE_POWER_SAMPLE_INTERVAL_MS 采样一次。
  - 采样后更新 snapshot。
  - 如果 snapshot 发生变化，触发 update callback。
```

核心判断不要分散到 UI：

```text
PowerService:
  - 负责判断 ADC/GPIO 是否有效。
  - 负责输出稳定 snapshot。

AppModel:
  - 负责把 power_snapshot_t 投影到 app_status_model_t。

UI:
  - 负责把 app_status_model_t 映射成 LVGL 图标。
```

建议的内部实现结构：

```text
power_service.c
  - s_power_ctx
  - power_service_init()
  - power_service_start()
  - power_service_get_snapshot()
  - power_sample_once()
  - power_read_battery_mv()
  - power_read_charge_state()
  - power_update_snapshot()
```

内部上下文可以保持很小：

```c
typedef struct {
    power_service_config_t config;
    power_snapshot_t snapshot;
    adc_oneshot_unit_handle_t adc_unit;
    adc_cali_handle_t adc_cali;
    TaskHandle_t task;
    SemaphoreHandle_t lock;
    power_service_event_cb_t cb;
    void *cb_user_ctx;
    bool adc_ready;
    bool charge_gpio_ready;
    bool running;
} power_service_ctx_t;
```

核心函数建议一眼能看出主干：

```text
power_service_task()
  -> power_sample_once()
  -> delay interval

power_sample_once()
  -> read battery voltage
  -> read charge state
  -> update snapshot
  -> notify if changed
```

辅助函数只封装具体动作：

```text
power_read_battery_mv():
  - adc_oneshot_read()
  - adc_cali_raw_to_voltage()
  - multiply divider ratio

power_read_charge_state():
  - if GPIO not configured, charge_valid=false
  - else read GPIO and compare active level

power_update_snapshot():
  - clamp voltage
  - calculate percent
  - compare old/new snapshot
```

不要把业务主线藏进多层 helper。读者打开 `power_sample_once()` 时，应该立刻能看到“采样电池 -> 读取充电 -> 更新 snapshot -> 通知上层”。

## 5.1 初始化失败如何收口

PowerService v1 应该遵循“硬件缺失不拖垮主 App”的原则：

```text
ADC 初始化失败：
  - init 可以返回错误，或以 valid=false 继续运行，取决于 App 是否把电池显示视为必需能力。
  - 推荐 v1：记录 warning，snapshot.valid=false，App 继续启动。

ADC 校准初始化失败：
  - 优先记录 warning。
  - 如果没有可靠 raw->mV 转换，不建议直接用 raw 猜电量。
  - 推荐 v1：snapshot.valid=false。

CHG GPIO 未配置：
  - charge_valid=false。
  - 不是错误。

CHG GPIO 配置但初始化失败：
  - charge_valid=false。
  - 不影响电池电压采样。
```

这样设计的原因是：电源显示属于状态栏增强信息，不应该因为 ADC/CHG 某个环节失败而导致 UI、网络或 AI 主链路不可用。

## 6. 电量估算

v1 使用线性映射：

```text
percent = clamp((voltage_mv - SERVICE_POWER_EMPTY_MV)
                * 100
                / (SERVICE_POWER_FULL_MV - SERVICE_POWER_EMPTY_MV),
                0,
                100)
```

默认：

```text
3000mV -> 0%
4120mV -> 100%
```

这是状态栏显示用的粗略估算，默认先对齐官方 ADC demo，不代表精密电池计量。后续如果实机显示偏差明显，可以调整 `SERVICE_POWER_EMPTY_MV` / `SERVICE_POWER_FULL_MV`，或替换为锂电池分段曲线，但不改变 snapshot 和 UI 数据流。

为什么 v1 不直接上复杂电量曲线：

```text
1. 当前目标只是状态栏图标，不是精密电量计。
2. 锂电池电压和容量关系受负载、电池型号、温度、老化影响。
3. 没有实机放电曲线前，复杂曲线可能看起来更专业，但并不一定更准确。
4. 线性映射足够暴露“低电/中电/满电”这类 UI 状态，且便于校准。
```

如果后续要升级，可以先不改 UI 和 AppModel，只替换 PowerService 内部的 `voltage_mv -> percent` 映射函数：

```text
v1: linear map
v2: piecewise lithium curve
v3: fuel-gauge/PMIC reported SOC
```

## 7. Type-C 充电与充电状态检测

当前板卡通过 Type-C 口输入电源，并由 `ETA6098` 这类充电芯片完成电池充电。需要先把“真正的充电路径”和“充电指示 LED 支路”区分开：

```text
真正充电路径:
  Type-C VBUS
    -> ETA6098 VIN
    -> ETA6098 开关充电电路
    -> L1 电感
    -> B+ / 电池

充电指示 LED 支路:
  B+ / 电源侧
    -> 限流电阻
    -> CHG LED
    -> ETA6098 STAT
    -> 芯片内部下拉到 GND
```

`CHG` LED 支路只是一个很小电流的状态显示回路，不参与大电流充电路径。`ETA6098 STAT` 是充电芯片自己的状态指示脚，典型行为是：

```text
正在充电:
  STAT = low
  电流流过 限流电阻 -> CHG LED -> STAT -> GND
  LED 亮

充电完成 / 不在充电:
  STAT = high-Z
  LED 回路断开
  LED 灭
```

因此当前硬件事实应写清楚：

```text
CHG LED 亮灭:
  人眼可见，由 ETA6098 STAT 自己驱动。

ESP32 charging 状态:
  只有 STAT 或等价充电状态信号接到 ESP32 GPIO 后，固件才能读取。

当前结论:
  现有资料只确认板载 CHG LED 和充电电路。
  尚未确认 STAT 线接到 ESP32 GPIO。
  所以固件默认读不到 CHG LED 是否点亮。
```

PowerService v1 只支持硬件信号检测，不用电压趋势猜测充电：

```text
SERVICE_POWER_CHG_GPIO == GPIO_NUM_NC:
  charge_valid=false
  charging=false

SERVICE_POWER_CHG_GPIO != GPIO_NUM_NC:
  charge_valid=true
  charging = (gpio_level == SERVICE_POWER_CHG_ACTIVE_LEVEL)
```

因此默认配置应保持：

```text
SERVICE_POWER_CHG_GPIO = GPIO_NUM_NC
```

默认 snapshot 应保持：

```text
charge_valid=false
charging=false
```

UI 也应保持：

```text
charging icon:
  不显示 LV_SYMBOL_CHARGE
```

如果未来硬件希望 ESP32 也读取充电状态，需要把 `STAT` 或等价节点额外接到 GPIO，并注意：

```text
1. STAT 是开漏/高阻输出，需要明确上拉。
2. 如果并联读取现有 CHG LED/STAT 节点，需要确认电平范围。
3. 需要评估上拉来源和关机反灌电风险。
4. 软件上通常按低电平表示 charging，高电平表示 not charging 或 done。
5. 最终有效电平必须以原理图和实机测量为准。
```

换句话说，`CHG LED 亮` 和 `PowerService charging=true` 是两件事。前者是硬件 LED 指示，后者必须有 ESP32 可读取的 GPIO 依据。

## 8. UI 联动

PowerService 不直接调用 UI。状态栏联动通过 AppModel 完成：

```text
PowerService snapshot
  -> app_model_build()
  -> app_status_model_t
  -> app_ui_render_status()
  -> right status bar
```

`app_status_model_t` 建议增加：

```c
bool battery_valid;
uint8_t battery_percent;
bool charging;
```

电池图标映射建议：

| 状态 | 图标 |
| --- | --- |
| `battery_valid=false` | `LV_SYMBOL_BATTERY_EMPTY` |
| `0-19%` | `LV_SYMBOL_BATTERY_EMPTY` |
| `20-39%` | `LV_SYMBOL_BATTERY_1` |
| `40-59%` | `LV_SYMBOL_BATTERY_2` |
| `60-79%` | `LV_SYMBOL_BATTERY_3` |
| `80-100%` | `LV_SYMBOL_BATTERY_FULL` |

充电图标映射建议：

| 状态 | 图标 |
| --- | --- |
| `charging=true` | `LV_SYMBOL_CHARGE` |
| `charging=false` | 空字符串 |
| `charge_valid=false` | 空字符串 |

右上角布局建议：

```text
Wi-Fi icon | charge icon | battery icon
```

未充电时 charge icon 为空，不影响现有 Wi-Fi 和 battery 两个图标。

推荐 AppModel 字段：

```c
typedef struct {
    bool battery_valid;
    uint8_t battery_percent;
    bool charge_valid;
    bool charging;
} app_power_model_t;
```

推荐 UI 决策：

```text
PowerService:
  输出事实：valid/percent/charge_valid/charging。

AppModel:
  把 service snapshot 合并进页面状态模型。

UI:
  根据模型选图标。
  不读取 ADC。
  不知道 CHG GPIO。
  不知道分压比例。
```

这样后续如果 PowerService 从 ADC 换成 PMIC，UI 不需要改。

## 8.1 模块完成后的样子

最终落地后，调用关系应该像这样：

```text
app_core_start()
  -> power_service_init()
  -> power_service_set_event_callback(on_power_update)
  -> power_service_start()

on_power_update()
  -> app_event_post(APP_EVENT_POWER_UPDATED)

AppEvent loop
  -> power_service_get_snapshot()
  -> app_model_build(...)
  -> app_ui_render_status(...)
```

状态栏最终只关心：

```text
Wi-Fi 图标：来自 NetworkService snapshot。
充电图标：来自 PowerService charging。
电池图标：来自 PowerService percent。
```

PowerService 不应该直接接触 `lv_label_set_text()` 或 `LV_SYMBOL_BATTERY_*`。

## 9. 暂不做事项

v1 明确不做：

```text
不做充电电流检测。
不做充满状态检测。
不做低电量自动关机。
不做系统休眠策略。
不做动态降频。
不做电压趋势推断充电。
不做电池健康度估算。
不在 Info 页新增复杂电源信息。
```

这些能力如果后续需要，应作为 PowerService v2 或 PowerPolicy 模块单独设计。

## 10. 待确认问题

进入代码实现前需要确认：

```text
1. BAT_ADC 的分压比例是否确认为 3.0，还是需要按原理图/实测修正。
2. 是否需要对 ADC 采样做多次平均或中值滤波。
3. CHG/STAT 是否接到 ESP32 GPIO；当前结论是未确认，默认不可读。
4. 如果 CHG/STAT 已接入，充电时是高电平有效还是低电平有效。
5. 是否允许并联读取现有 CHG LED/STAT 节点，是否存在反灌电风险。
6. 状态栏是否有足够宽度同时容纳 Wi-Fi、charge、battery 三个图标。
7. 百分比默认区间是否继续沿用官方 demo 的 3000mV-4120mV，还是按实机体验重新校准。
```

如果第 3 点无法确认，v1 仍可先实现电量显示，充电图标保持配置预留和默认隐藏。
