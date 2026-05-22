# SensorService 模块说明

## 1. 模块定位

SensorService 负责把板上的 SHTC3 温湿度传感器包装成一个稳定的 Service 能力。

它不要求 App 或 UI 直接理解 I2C、SHTC3 命令、CRC、温湿度换算公式。上层只需要：

```text
1. 初始化 SensorService。
2. 启动后台读取任务。
3. 通过 snapshot 读取当前温湿度状态。
4. 通过 update callback 知道数据有更新。
```

当前链路是：

```text
AppCore
  -> sensor_service_init()
  -> sensor_service_start()
  -> SensorService task
  -> SHTC3 backend
  -> BSP I2C resource
  -> SHTC3 chip
```

SensorService 的边界：

```text
SensorService 负责：
  - 获取 BSP I2C bus。
  - 初始化 SHTC3 backend。
  - 周期读取温湿度。
  - 维护 sensor_snapshot_t。
  - 通知上层数据更新。

SensorService 不负责：
  - 页面显示。
  - 产品业务判断。
  - I2C bus 的底层创建细节。
  - 多种传感器的业务组合。
```

## 2. 文件结构

```text
components/service/include/sensor_service.h
components/service/src/sensor/sensor_service.c
components/service/src/sensor/sensor_types.c
components/service/src/sensor/shtc3.h
components/service/src/sensor/shtc3.c
```

职责划分：

| 文件 | 作用 |
| --- | --- |
| `sensor_service.h` | 对外公开 SensorService API、状态枚举和 snapshot 结构。 |
| `sensor_service.c` | SensorService 主逻辑：初始化、启动任务、周期读取、snapshot 更新。 |
| `sensor_types.c` | sensor 状态枚举转字符串。 |
| `shtc3.h` | SHTC3 backend 的内部接口。 |
| `shtc3.c` | SHTC3 I2C 驱动逻辑：初始化、读 ID、读取温湿度、CRC 校验。 |

## 2.1 配置来源

SensorService 当前同时使用 BSP board config 和 Service config：

```text
BSP board config：
  - I2C bus speed
  - I2C timeout

Service config：
  - SERVICE_SENSOR_SHTC3_I2C_ADDR
  - SERVICE_SENSOR_SHTC3_TEMP_OFFSET_C
  - SERVICE_SHTC3_READ_INTERVAL_MS
```

也就是说：

```text
BSP 继续只提供板级 I2C resource 和基础 bus 参数。
SHTC3 具体地址、温度校准 offset、读取周期属于 SensorService 配置。
```

## 3. 对外接口

### 3.1 `sensor_status_to_str()`

```c
const char *sensor_status_to_str(sensor_status_t status);
```

作用：

```text
把 sensor_status_t 转成可读字符串。
```

常见返回：

```text
INIT
OK
NOT_FOUND
ERROR
UNKNOWN
```

主要用途：

```text
日志、Home 页面、调试输出。
```

### 3.2 `sensor_service_init()`

```c
esp_err_t sensor_service_init(sensor_service_update_cb_t update_cb, void *ctx);
```

作用：

```text
初始化 SensorService，并尝试初始化 SHTC3。
```

入参：

| 参数 | 作用 |
| --- | --- |
| `update_cb` | 数据更新后的回调函数，可以为 NULL。 |
| `ctx` | 回调上下文，SensorService 不解释，只原样传回。 |

内部主要步骤：

```text
1. 保存 update callback 和 ctx。
2. 如果已经初始化过，直接返回 ESP_OK。
3. 清空 snapshot，把状态设为 INIT。
4. 创建互斥锁。
5. 读取 BSP board config。
6. 通过 `bsp_i2c_bus_get()` 获取已经初始化好的 I2C bus handle。
7. 用 service_config 里的 SHTC3 地址、温度 offset，以及 board_config 里的 I2C 频率、超时，组装 `shtc3_config_t`。
8. 调用 shtc3_init() 初始化 SHTC3。
9. 初始化成功则记录 device_id，标记 Service 已初始化。
10. 初始化失败则把 sensor 标记为 NOT_FOUND，但仍返回 ESP_OK。
```

重要逻辑：

```text
SHTC3 不存在不是致命错误。
```

也就是说：

```text
- I2C bus 未提前初始化或不可用：SensorService 标记 NOT_FOUND，init 返回 ESP_OK。
- SHTC3 初始化失败：SensorService 标记 NOT_FOUND，init 返回 ESP_OK。
- 只有 mutex 创建失败这类 Service 自身资源问题，才返回错误。
```

这样设计的好处是：

```text
温湿度传感器缺失时，不阻塞整个 App 启动。
```

### 3.3 `sensor_service_start()`

```c
esp_err_t sensor_service_start(void);
```

作用：

```text
启动 SensorService 后台读取任务。
```

内部主要步骤：

```text
1. 如果还没有 init，返回 ESP_ERR_INVALID_STATE。
2. 如果 SHTC3 backend 没 ready，通知一次上层更新，然后返回 ESP_OK。
3. 如果任务已经创建过，直接返回 ESP_OK。
4. 创建 FreeRTOS task：sensor_service。
```

重要逻辑：

```text
如果传感器不存在，不会创建后台读取任务。
```

也就是说：

```text
NOT_FOUND 状态下：
  sensor_service_start()
    -> notify_sensor_updated()
    -> return ESP_OK
```

这样上层 UI 仍能收到一次更新，用 snapshot 显示 N/A。

### 3.4 `sensor_service_get_snapshot()`

```c
void sensor_service_get_snapshot(sensor_snapshot_t *out);
```

作用：

```text
读取当前传感器快照。
```

特点：

```text
1. 线程安全：内部用 mutex 保护 snapshot。
2. 只拷贝当前状态，不触发新的硬件读取。
3. out 为 NULL 时直接返回。
```

上层推荐用法：

```text
Home/UI 收到 update callback 后，调用 sensor_service_get_snapshot() 获取最新温湿度和状态文本。
```

### 3.5 `sensor_service_is_ok()`

```c
bool sensor_service_is_ok(void);
```

作用：

```text
快速判断当前 SensorService 是否处于可用状态。
```

返回 true 的条件：

```text
snapshot.status == SENSOR_STATUS_OK && snapshot.valid == true
```

注意：

```text
它不代表传感器永远正常，只代表最近一次 snapshot 是有效温湿度数据。
```

## 4. Snapshot 数据模型

`sensor_snapshot_t` 是 SensorService 给上层看的完整状态。

```c
typedef struct {
    sensor_status_t status;
    bool valid;

    float temperature_c;
    float humidity_percent;

    uint16_t device_id;
    int fail_count;
    int64_t updated_at_ms;

    char temp_text[16];
    char humidity_text[16];
    char env_text[32];
    char status_text[16];
} sensor_snapshot_t;
```

字段说明：

| 字段 | 说明 |
| --- | --- |
| `status` | 当前状态：INIT、OK、NOT_FOUND、ERROR 等。 |
| `valid` | 当前温湿度数值是否有效。 |
| `temperature_c` | 摄氏温度。 |
| `humidity_percent` | 湿度百分比。 |
| `device_id` | SHTC3 device id。 |
| `fail_count` | 连续/累计读取失败计数，当前代码成功读取后清零，失败后递增。 |
| `updated_at_ms` | 最近一次状态更新时间，单位 ms。 |
| `temp_text` | 格式化温度文本，例如 `25.3C`。 |
| `humidity_text` | 格式化湿度文本，例如 `60%`。 |
| `env_text` | 组合文本，例如 `25.3C / 60%`。 |
| `status_text` | UI 友好的状态文本，例如 `OK`、`N/A`、`Error`。 |

Snapshot 的意义：

```text
Service 把硬件状态整理成 App/UI 可直接使用的数据。
App/UI 不需要知道 SHTC3 的读取细节，也不需要自己格式化温湿度文本。
```

## 5. 状态模型

当前状态枚举：

```c
typedef enum {
    SENSOR_STATUS_UNKNOWN = 0,
    SENSOR_STATUS_INIT,
    SENSOR_STATUS_OK,
    SENSOR_STATUS_NOT_FOUND,
    SENSOR_STATUS_ERROR,
} sensor_status_t;
```

状态含义：

| 状态 | 含义 |
| --- | --- |
| `UNKNOWN` | 未知状态，通常是默认兜底。 |
| `INIT` | Service 已进入初始化流程，或传感器已找到但还未读到第一帧有效数据。 |
| `OK` | 最近一次读取温湿度成功，snapshot 有效。 |
| `NOT_FOUND` | I2C bus 不可用或 SHTC3 初始化失败。 |
| `ERROR` | SHTC3 已初始化，但运行中读取失败。 |

状态流：

```text
启动成功路径：

UNKNOWN
  -> INIT
  -> OK
  -> OK
  -> ...
```

```text
传感器缺失路径：

UNKNOWN
  -> INIT
  -> NOT_FOUND
```

```text
运行中读取失败路径：

UNKNOWN
  -> INIT
  -> OK
  -> ERROR
  -> OK
```

注意：

```text
ERROR 不一定是永久错误。
下一次读取成功后会重新回到 OK，并清零 fail_count。
```

## 6. 任务模型

SensorService 当前包含一个 FreeRTOS 后台任务：

```text
任务名：sensor_service
栈大小：3072
优先级：4
入口函数：sensor_task()
```

任务启动条件：

```text
1. sensor_service_init() 已经成功调用。
2. SHTC3 backend ready。
3. s_task 为空，避免重复创建。
```

任务循环：

```text
sensor_task()
  while true:
    1. 调用 shtc3_read() 读取温湿度。
    2. 如果读取成功：
       - 更新 snapshot 为 OK。
       - 写入 temperature / humidity / 文本字段。
       - fail_count 清零。
       - 打印 SHTC3 温湿度日志。
    3. 如果读取失败：
       - 更新 snapshot 为 ERROR。
       - valid=false。
       - fail_count++。
       - 文本字段改为 Error。
       - 打印 warning 日志。
    4. 调用 update callback 通知上层。
    5. delay SERVICE_SHTC3_READ_INTERVAL_MS。
```

ASCII 流程：

```text
sensor_service_start()
  |
  v
SHTC3 ready?
  |-- no --> notify once -> return ESP_OK
  |
  yes
  |
  v
s_task exists?
  |-- yes --> return ESP_OK
  |
  no
  |
  v
create sensor_service task
  |
  v
sensor_task loop
  |
  v
shtc3_read()
  |-- ESP_OK --> snapshot=OK, valid=true, fail_count=0
  |
  '-- error  --> snapshot=ERROR, valid=false, fail_count++
  |
  v
notify update callback
  |
  v
delay interval
  |
  '-- loop
```

## 7. 初始化逻辑顺序

完整初始化流程：

```text
sensor_service_init(update_cb, ctx)
  |
  v
保存 callback
  |
  v
已经初始化?
  |-- yes --> return ESP_OK
  |
  no
  |
  v
初始化 snapshot=INIT
  |
  v
创建 mutex
  |-- fail --> return ESP_ERR_NO_MEM
  |
  v
获取 board_config
  |
  v
bsp_i2c_bus_get(&i2c_bus)
  |
  v
I2C/board_config 可用?
  |-- no --> snapshot=NOT_FOUND -> initialized=true -> return ESP_OK
  |
  yes
  |
  v
组装 shtc3_config_t
  |
  v
shtc3_init()
  |-- fail --> snapshot=NOT_FOUND -> initialized=true -> return ESP_OK
  |
  success
  |
  v
snapshot=INIT, device_id=芯片ID
  |
  v
initialized=true
  |
  v
return ESP_OK
```

关键分支说明：

```text
1. mutex 创建失败：这是 Service 自身资源失败，返回错误。
2. I2C bus 未提前初始化或不可用：这是外设资源不可用，记录 NOT_FOUND，但不阻塞 App。
3. SHTC3 初始化失败：也是外设不可用，记录 NOT_FOUND，但不阻塞 App。
4. 初始化成功后仍是 INIT，直到后台任务第一次读取成功才变成 OK。
```

## 8. SHTC3 backend 逻辑

SHTC3 backend 是 SensorService 的内部驱动，不直接给 App/UI 使用。

内部接口：

```c
esp_err_t shtc3_init(shtc3_t *ctx, const shtc3_config_t *config);
esp_err_t shtc3_read(shtc3_t *ctx, float *temperature_c, float *humidity_percent);
bool shtc3_is_ready(const shtc3_t *ctx);
```

### 8.1 `shtc3_init()`

作用：

```text
把 SHTC3 加入 I2C bus，并确认芯片可通信。
```

主要步骤：

```text
1. 检查 ctx/config/bus/address/speed 参数。
2. 清空 shtc3_t 上下文。
3. 设置 timeout 和 temperature offset。
4. i2c_master_bus_add_device() 注册 I2C 设备。
5. 发送 WAKEUP 命令。
6. 延时 50ms。
7. 发送 SOFT_RESET 命令。
8. 延时 20ms。
9. 读取 device id。
10. 校验 ID 数据 CRC。
11. 发送 SLEEP 命令。
12. ready=true。
```

失败分支：

```text
add device 失败 -> 返回错误。
wakeup 失败 -> 返回错误。
soft reset 失败 -> 返回错误。
read id 失败或 CRC 错误 -> 返回错误。
```

### 8.2 `shtc3_read()`

作用：

```text
读取一次温湿度。
```

主要步骤：

```text
1. 检查 ctx ready、输出指针有效。
2. 发送 WAKEUP。
3. 延时 2ms。
4. 发送测量命令 MEAS_T_RH_POLLING。
5. 延时 20ms 等待测量完成。
6. 读取 6 字节数据。
7. 无论读取是否成功，都尝试让芯片回到 SLEEP。
8. 校验温度数据 CRC。
9. 校验湿度数据 CRC。
10. 原始值转换为摄氏温度和湿度百分比。
11. 写入输出参数。
```

数据格式：

```text
rx[0..1] = raw temperature
rx[2]    = temperature CRC
rx[3..4] = raw humidity
rx[5]    = humidity CRC
```

换算公式：

```text
temperature_c = -45 + 175 * raw_t / 65536 + temperature_offset_c
humidity_percent = 100 * raw_h / 65536
```

重要分支：

```text
1. 参数无效或 ctx 未 ready：返回 ESP_ERR_INVALID_ARG。
2. WAKEUP 失败：直接返回错误。
3. 测量命令失败：尝试 SLEEP 后返回错误。
4. receive 失败：尝试 SLEEP 后返回错误。
5. CRC 错误：返回 ESP_ERR_INVALID_CRC。
6. 成功：输出温湿度。
```

## 9. 上层使用顺序

典型使用方式：

```text
app_core_start()
  |
  v
sensor_service_init(on_sensor_updated, ctx)
  |
  v
sensor_service_start()
  |
  v
等待 update callback
  |
  v
sensor_service_get_snapshot(&snapshot)
  |
  v
把 snapshot 转给 App/UI 展示
```

上层不应该：

```text
1. 直接 include shtc3.h。
2. 直接调用 shtc3_read()。
3. 直接操作 BSP I2C bus 来读取温湿度。
4. 在 UI 层做传感器业务判断。
```

## 10. 重要设计取舍

### 10.1 传感器缺失不阻塞 App

当前代码把 SHTC3 缺失视为可降级能力：

```text
SHTC3 初始化失败 -> snapshot=NOT_FOUND -> sensor_service_init() 返回 ESP_OK
```

这适合当前产品：

```text
温湿度不是 App 启动的硬依赖。
传感器坏了或没焊，屏幕/网络/AI 仍应继续工作。
```

### 10.2 Snapshot 是 UI 读取入口

SensorService 已经把数值和文本都放进 snapshot：

```text
temperature_c / humidity_percent 给业务逻辑用。
temp_text / humidity_text / env_text / status_text 给 UI 展示用。
```

这可以减少 UI 对 Service 内部细节的依赖。

### 10.3 SHTC3 driver 是 Service 私有 backend

`shtc3.h` 位于：

```text
components/service/src/sensor/shtc3.h
```

它不在 public include 目录里，说明它是 SensorService 内部实现细节。

这符合当前架构方向：

```text
BSP 提供 I2C resource。
Service 拥有外接芯片能力。
App/UI 只看 Service API。
```

### 10.4 I2C bus 由上层启动顺序保证

当前 `sensor_service_init()` 只调用：

```text
bsp_i2c_bus_get(&i2c_bus)
```

它不再主动调用：

```text
bsp_i2c_bus_init()
```

这意味着：

```text
共享 I2C bus 的创建责任不在 SensorService 内部。
AppCore 或统一的 Service 启动流程需要先完成 BSP I2C bus 初始化，然后再初始化 SensorService / TimeService / AudioService 等 I2C 外设能力。
```

这样可以避免每个 Service 都尝试初始化共享 bus，边界更清楚。

## 11. 当前可验证点

没有示波器/逻辑分析器时，SensorService 层可以直接验证真实功能：

```text
1. sensor_service_init() 返回 ESP_OK。
2. sensor_service_start() 返回 ESP_OK。
3. 如果板上 SHTC3 存在，snapshot 最终进入 OK。
4. snapshot.valid == true。
5. temperature_c / humidity_percent 在合理范围。
6. temp_text / humidity_text / env_text 正常。
7. fail_count 不持续增加。
8. 手靠近或吹气时，温湿度有变化趋势。
```

建议 smoke marker：

```text
TEST_SENSOR_SERVICE_INIT: PASS
TEST_SENSOR_SERVICE_START: PASS
TEST_SENSOR_SERVICE_SNAPSHOT: PASS temp=.. humi=..
TEST_SENSOR_SERVICE: PASS
```

如果 SHTC3 不是必装件，可允许：

```text
TEST_SENSOR_SERVICE: WARN not_found
```

如果当前硬件验收要求 SHTC3 必须存在，则：

```text
NOT_FOUND 应判定为 FAIL。
```

## 12. 当前代码下的注意点

1. `sensor_service_init()` 只调用 `bsp_i2c_bus_get()`，不再调用 `bsp_i2c_bus_init()`；因此调用它之前必须已有统一启动流程完成 BSP I2C bus 初始化。
2. SHTC3 地址和温度 offset 当前来自 `service_config.h`，不是直接来自 BSP board config。
3. `sensor_service_start()` 在 SHTC3 不存在时不会创建任务，只通知一次上层，这个行为合理。
4. `sensor_task()` 是无限循环任务，没有 stop 接口；当前产品如果不需要动态关闭传感器，这是可以接受的。
5. `fail_count` 在读取成功后清零，所以它更像“连续失败计数”，不是生命周期累计失败次数。
6. `sensor_set_unavailable()` 不会更新 `device_id`，只有 SHTC3 初始化成功后才记录 device id。
7. `shtc3_init()` 如果中途失败，已经 add 到 I2C bus 的 device 当前没有 remove；如果未来支持重复重试初始化，需要补充清理逻辑。

## 13. 推荐后续补充

短期建议：

```text
1. 增加 SensorService smoke 测试入口。
2. smoke 中等待若干次 update callback 或轮询 snapshot。
3. 对 OK / NOT_FOUND 按硬件验收模式分别判定 PASS/WARN/FAIL。
4. 在 Home 页面继续展示 temp、humidity；Info 页面不再展示 SensorService 明细。
```

如果要进一步增强健壮性：

```text
1. 明确 fail_count 是连续失败还是累计失败。
2. 给 SensorService 增加可选 stop/deinit，只有产品确实需要低功耗或动态卸载时再做。
3. SHTC3 初始化中途失败时，考虑 remove I2C device，避免未来重试时残留。
```
