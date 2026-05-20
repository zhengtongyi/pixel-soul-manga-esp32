# TimeService 模块说明

## 1. 模块定位

TimeService 负责把系统时间、SNTP 网络校时、PCF85063 RTC 后备时钟包装成一个稳定的时间能力。

它不要求 App 或 UI 直接理解 SNTP、RTC I2C 寄存器、BCD 编码、系统时区、定时刷新等细节。上层只需要：

```text
1. 初始化 TimeService。
2. 启动周期 tick。
3. 网络连接后通知 TimeService 尝试 SNTP 校时。
4. 通过 snapshot 读取当前日期、时间、同步来源和 RTC 状态。
5. 通过 update callback 知道分钟变化或校时完成。
```

当前链路是：

```text
AppCore
  -> time_service_init()
  -> try_restore_time_from_rtc()
  -> PCF85063 backend
  -> BSP I2C resource
  -> PCF85063 chip

NetworkService connected
  -> time_service_on_network_connected()
  -> SNTP
  -> sntp_sync_cb()
  -> sync RTC if needed
```

TimeService 的边界：

```text
TimeService 负责：
  - 设置时区。
  - 从 RTC 恢复系统时间。
  - 网络可用后启动 SNTP。
  - SNTP 成功后按需写回 RTC。
  - 维护 time_snapshot_t。
  - 提供 UI 可直接展示的日期/时间文本。

TimeService 不负责：
  - 创建共享 I2C bus。
  - 决定网络何时连接。
  - 页面显示布局。
  - 闹钟、日程、业务提醒。
```

## 2. 文件结构

```text
components/service/include/time_service.h
components/service/src/time/time_service.c
components/service/src/time/time_types.c
components/service/src/time/pcf85063.h
components/service/src/time/pcf85063.c
```

职责划分：

| 文件 | 作用 |
| --- | --- |
| `time_service.h` | 对外公开 TimeService API、同步来源枚举和 snapshot 结构。 |
| `time_service.c` | TimeService 主逻辑：初始化、RTC 恢复、SNTP、tick timer、snapshot 更新。 |
| `time_types.c` | 时间同步来源枚举转字符串。 |
| `pcf85063.h` | PCF85063 backend 的内部接口。 |
| `pcf85063.c` | PCF85063 I2C 驱动逻辑：初始化、读写寄存器、BCD 转换、时间有效性判断。 |

## 2.1 配置来源

TimeService 当前同时使用 BSP board config 和 Service config：

```text
BSP board config：
  - I2C bus speed
  - I2C timeout

Service config：
  - SERVICE_TIME_TIMEZONE
  - SERVICE_TIME_SNTP_SERVER
  - SERVICE_TIME_PCF85063_I2C_ADDR
  - SERVICE_TIME_VALID_MIN_YEAR
  - SERVICE_TIME_TICK_INTERVAL_MS
  - SERVICE_TIME_RTC_SYNC_THRESHOLD_SEC
  - SERVICE_TIME_RTC_WRITE_MIN_INTERVAL_MS
```

也就是说：

```text
BSP 只提供板级 I2C resource 和基础 bus 参数。
RTC 地址、有效年份、SNTP server、tick 周期、RTC 写回策略属于 TimeService 配置。
```

## 3. 对外接口

### 3.1 `time_sync_source_to_str()`

```c
const char *time_sync_source_to_str(time_sync_source_t source);
```

作用：

```text
把 time_sync_source_t 转成可读字符串。
```

常见返回：

```text
NONE
RTC
SNTP
UNKNOWN
```

主要用途：

```text
日志、Info 页面、snapshot.source_text。
```

### 3.2 `time_service_init()`

```c
esp_err_t time_service_init(time_service_update_cb_t update_cb, void *ctx);
```

作用：

```text
初始化 TimeService，设置时区，并尝试从 PCF85063 RTC 恢复系统时间。
```

入参：

| 参数 | 作用 |
| --- | --- |
| `update_cb` | 时间更新后的回调函数，可以为 NULL。 |
| `ctx` | 回调上下文，TimeService 不解释，只原样传回。 |

内部主要步骤：

```text
1. 保存 update callback 和 ctx。
2. 如果已经初始化过，直接返回 ESP_OK。
3. 清空 snapshot。
4. 创建互斥锁。
5. 设置 TZ 环境变量并调用 tzset()。
6. 调用 try_restore_time_from_rtc() 尝试从 RTC 恢复系统时间。
7. 标记 TimeService 已初始化。
```

重要逻辑：

```text
RTC 不存在或 RTC 时间无效不是致命错误。
```

也就是说：

```text
- I2C bus 不可用：记录 RTC unavailable，snapshot 使用当前系统时间，init 返回 ESP_OK。
- RTC 初始化失败：snapshot 使用当前系统时间，init 返回 ESP_OK。
- RTC 时间无效：记录 rtc_present=true / rtc_valid=false，snapshot 使用当前系统时间，init 返回 ESP_OK。
- 只有 mutex 创建失败这类 Service 自身资源问题，才返回错误。
```

这样设计的好处是：

```text
RTC 缺失或没电不会阻塞整个 App 启动。
```

### 3.3 `time_service_start()`

```c
esp_err_t time_service_start(void);
```

作用：

```text
启动 TimeService 的周期 tick timer。
```

内部主要步骤：

```text
1. 如果还没有 init，返回 ESP_ERR_INVALID_STATE。
2. 如果 tick timer 已经创建，直接返回 ESP_OK。
3. 创建 esp_timer：time_tick。
4. 按 SERVICE_TIME_TICK_INTERVAL_MS 启动 periodic timer。
```

重要逻辑：

```text
TimeService 不创建 FreeRTOS task，而是使用 esp_timer 周期回调。
```

### 3.4 `time_service_on_network_connected()`

```c
esp_err_t time_service_on_network_connected(void);
```

作用：

```text
网络连接后通知 TimeService 启动或重启 SNTP 校时。
```

内部主要步骤：

```text
1. 如果还没有 init，返回 ESP_ERR_INVALID_STATE。
2. 如果 SNTP 已经启动过，调用 esp_netif_sntp_start() 主动请求重新同步。
3. 如果 SNTP 未启动，创建 SNTP config。
4. 设置 SNTP server 和 sync callback。
5. 调用 esp_netif_sntp_init()。
6. 标记 s_sntp_started=true。
```

重要逻辑：

```text
Wi-Fi 重连后不会重新 init SNTP，而是 restart SNTP，请求尽快重新同步时间。
```

### 3.5 `time_service_on_network_disconnected()`

```c
void time_service_on_network_disconnected(void);
```

作用：

```text
网络断开时的通知入口。
```

当前行为：

```text
不清除系统时间。
不读取 RTC。
不 deinit SNTP。
```

也就是说：

```text
网络断开不会让 UI 时间变成无效。
只要系统时间已经有效，仍继续用本地系统时间 tick。
```

### 3.6 `time_service_refresh_snapshot()`

```c
void time_service_refresh_snapshot(void);
```

作用：

```text
手动按当前系统时间刷新 snapshot。
```

特点：

```text
1. 不触发 RTC 读取。
2. 不触发 SNTP。
3. 保留当前 sync_source。
4. 适合 App/UI 需要立即刷新显示时使用。
```

### 3.7 `time_service_get_snapshot()`

```c
void time_service_get_snapshot(time_snapshot_t *out);
```

作用：

```text
读取当前时间快照。
```

特点：

```text
1. 线程安全：内部用 mutex 保护 snapshot。
2. 只拷贝当前状态，不触发新的 RTC/SNTP 操作。
3. out 为 NULL 时直接返回。
```

### 3.8 `time_service_is_valid()`

```c
bool time_service_is_valid(void);
```

作用：

```text
快速判断当前系统时间是否有效。
```

返回 true 的条件：

```text
snapshot.valid == true
```

当前有效性判断：

```text
本地时间年份 >= SERVICE_TIME_VALID_MIN_YEAR
```

## 4. Snapshot 数据模型

`time_snapshot_t` 是 TimeService 给上层看的完整状态。

```c
typedef struct {
    bool valid;

    time_sync_source_t sync_source;

    bool rtc_present;
    bool rtc_valid;
    bool sntp_synced;

    int year;
    int month;
    int day;
    int weekday;
    int hour;
    int minute;
    int second;

    int64_t updated_at_ms;
    int64_t last_sync_ms;

    char date_text[16];
    char time_text[8];
    char hour_text[4];
    char minute_text[4];
    char source_text[16];
} time_snapshot_t;
```

字段说明：

| 字段 | 说明 |
| --- | --- |
| `valid` | 当前系统时间是否有效。 |
| `sync_source` | 最近一次明确同步来源：NONE / RTC / SNTP。 |
| `rtc_present` | RTC 芯片是否存在并成功初始化过。 |
| `rtc_valid` | RTC 内部时间是否有效。 |
| `sntp_synced` | SNTP 是否曾经同步成功。 |
| `year/month/day/weekday/hour/minute/second` | 拆分后的本地时间。 |
| `updated_at_ms` | snapshot 更新时间，单位 ms。 |
| `last_sync_ms` | 最近一次 RTC/SNTP 同步成功时间，单位 ms。 |
| `date_text` | UI 日期文本，例如 `MON 05/18`。 |
| `time_text` | UI 时间文本，例如 `09:30`。 |
| `hour_text` | UI 小时文本。 |
| `minute_text` | UI 分钟文本。 |
| `source_text` | UI 同步来源文本。 |

Snapshot 的意义：

```text
Service 把系统时间和同步状态整理成 App/UI 可直接使用的数据。
UI 不需要自己格式化日期，也不需要直接判断 RTC/SNTP 状态。
```

## 5. 状态模型

当前同步来源枚举：

```c
typedef enum {
    TIME_SYNC_SOURCE_NONE = 0,
    TIME_SYNC_SOURCE_RTC,
    TIME_SYNC_SOURCE_SNTP,
} time_sync_source_t;
```

来源含义：

| 来源 | 含义 |
| --- | --- |
| `NONE` | 尚未从 RTC 或 SNTP 获得有效同步，使用当前系统时间状态。 |
| `RTC` | 系统时间从 PCF85063 RTC 恢复。 |
| `SNTP` | 系统时间通过 SNTP 同步。 |

典型状态流：

```text
无 RTC / 无网络：

NONE
```

```text
RTC 有效，后续无网络：

NONE
  -> RTC
```

```text
RTC 无效，网络后 SNTP 成功：

NONE
  -> SNTP
```

```text
RTC 有效，网络后 SNTP 成功：

NONE
  -> RTC
  -> SNTP
```

注意：

```text
sync_source 表示最近一次明确同步来源，不等同于网络当前是否在线。
网络断开不会把 sync_source 清成 NONE。
```

## 6. Timer / 回调模型

TimeService 当前不创建 FreeRTOS task。

```text
任务：无
队列：无
周期机制：esp_timer periodic callback
SNTP：esp_netif_sntp sync callback
```

### 6.1 `time_tick_cb()`

周期：

```text
SERVICE_TIME_TICK_INTERVAL_MS
```

当前配置：

```text
1000 ms
```

任务循环等价逻辑：

```text
time_tick_cb()
  1. 读取当前系统时间。
  2. 读取当前 snapshot.sync_source。
  3. build_snapshot_from_system_time(source)。
  4. 如果分钟发生变化，调用 update callback。
```

重要逻辑：

```text
TimeService 每秒刷新 snapshot，但只在分钟变化时通知上层。
```

这样可以避免 UI 每秒重绘，同时保证 Info 页主动读取 snapshot 时能看到秒级字段更新。

### 6.2 `sntp_sync_cb()`

SNTP 同步成功后：

```text
1. 标记 sntp_synced=true。
2. 更新 last_sync_ms。
3. 用 SNTP 来源重建 snapshot。
4. 如果 RTC 存在，按需写回 RTC。
5. 通知上层 update callback。
```

ASCII 流程：

```text
NetworkService connected
  |
  v
time_service_on_network_connected()
  |
  v
SNTP init / restart
  |
  v
sntp_sync_cb()
  |
  v
snapshot source = SNTP
  |
  v
sync_rtc_if_needed()
  |
  v
notify update callback
```

## 7. 初始化逻辑顺序

完整初始化流程：

```text
time_service_init(update_cb, ctx)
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
清空 snapshot
  |
  v
创建 mutex
  |-- fail --> return ESP_ERR_NO_MEM
  |
  v
设置 TZ + tzset()
  |
  v
try_restore_time_from_rtc()
  |
  v
标记 initialized=true
  |
  v
return ESP_OK
```

RTC 恢复流程：

```text
try_restore_time_from_rtc()
  |
  v
获取 BSP board config
  |
  v
bsp_i2c_bus_get(&i2c_bus)
  |
  v
I2C/board_config 可用?
  |-- no --> snapshot from system time(NONE) -> return
  |
  yes
  |
  v
组装 pcf85063_config_t
  |
  v
pcf85063_init()
  |-- fail --> snapshot from system time(NONE) -> return
  |
  success
  |
  v
pcf85063_read_time()
  |-- fail/invalid --> rtc_present=true, rtc_valid=false, snapshot NONE -> return
  |
  valid
  |
  v
settimeofday(rtc_time)
  |
  v
rtc_present=true, rtc_valid=true, last_sync_ms=now
  |
  v
snapshot source=RTC
  |
  v
notify update callback
```

关键分支说明：

```text
1. mutex 创建失败：这是 Service 自身资源失败，返回错误。
2. I2C bus 不可用：RTC 能力不可用，但不阻塞 App。
3. RTC 初始化失败：RTC 能力不可用，但不阻塞 App。
4. RTC 时间无效：记录 RTC 存在但无效，等待后续 SNTP 修正。
5. RTC 时间有效：写入系统时间，并通知上层。
```

## 8. PCF85063 backend 逻辑

PCF85063 backend 是 TimeService 的内部 RTC 驱动，不直接给 App/UI 使用。

内部接口：

```c
esp_err_t pcf85063_init(pcf85063_t *ctx, const pcf85063_config_t *config);
esp_err_t pcf85063_read_time(pcf85063_t *ctx, struct tm *out_tm, bool *out_valid);
esp_err_t pcf85063_write_time(pcf85063_t *ctx, const struct tm *tm_time);
bool pcf85063_is_present(const pcf85063_t *ctx);
```

### 8.1 `pcf85063_init()`

作用：

```text
把 PCF85063 加入 I2C bus，并确认 RTC 可通信。
```

主要步骤：

```text
1. 检查 ctx/config/bus/address/speed 参数。
2. 清空 pcf85063_t 上下文。
3. i2c_master_bus_add_device() 注册 I2C 设备。
4. 读取控制寄存器确认芯片可通信。
5. ready/present 标记为 true。
```

### 8.2 `pcf85063_read_time()`

作用：

```text
读取 RTC 当前时间，并判断这个时间是否有效。
```

主要步骤：

```text
1. 检查 ctx present 和输出参数。
2. 从 RTC 时间寄存器读取秒、分、时、日、星期、月、年。
3. BCD 转整数。
4. 转成 struct tm。
5. 根据 valid_min_year 和 RTC 状态位判断 out_valid。
```

### 8.3 `pcf85063_write_time()`

作用：

```text
把当前系统时间写回 RTC。
```

主要步骤：

```text
1. 检查 ctx present 和输入时间。
2. 把 struct tm 转为 RTC 需要的 BCD 格式。
3. 写入 RTC 时间寄存器。
```

## 9. RTC 写回策略

SNTP 成功后会调用：

```text
sync_rtc_if_needed()
```

写回条件：

```text
1. RTC 必须 present。
2. 距离上次 RTC 写入必须超过 SERVICE_TIME_RTC_WRITE_MIN_INTERVAL_MS。
3. 如果 RTC 当前无效，直接写回 SNTP 时间。
4. 如果 RTC 有效但和系统时间差超过 SERVICE_TIME_RTC_SYNC_THRESHOLD_SEC，写回。
```

当前配置含义：

```text
SERVICE_TIME_RTC_SYNC_THRESHOLD_SEC = 2
SERVICE_TIME_RTC_WRITE_MIN_INTERVAL_MS = 10 分钟
```

这样可以：

```text
1. 避免每次 SNTP callback 都频繁写 RTC。
2. 让 RTC 在网络校时后保持相对准确。
3. RTC 无效时尽快修复。
```

## 10. 上层使用顺序

典型使用方式：

```text
app_core_start()
  |
  v
time_service_init(on_time_updated, ctx)
  |
  v
time_service_start()
  |
  v
NetworkService connected event
  |
  v
time_service_on_network_connected()
  |
  v
等待 RTC restore / SNTP sync / minute tick callback
  |
  v
time_service_get_snapshot(&snapshot)
  |
  v
把 snapshot 转给 App/UI 展示
```

上层不应该：

```text
1. 直接 include pcf85063.h。
2. 直接调用 pcf85063_read_time() / pcf85063_write_time()。
3. 直接操作 BSP I2C bus 读取 RTC。
4. 在 UI 层做 SNTP/RTC 同步判断。
```

## 11. 重要设计取舍

### 11.1 RTC 缺失不阻塞 App

当前代码把 RTC 缺失视为可降级能力：

```text
RTC 初始化失败 -> snapshot 使用系统时间 -> time_service_init() 返回 ESP_OK
```

这适合当前产品：

```text
RTC 是时间增强能力，不是 App 启动硬依赖。
网络 SNTP 后仍可以获得准确时间。
```

### 11.2 系统时间是唯一运行时基准

TimeService 从 RTC 或 SNTP 获得时间后，都会写入系统时间。

```text
RTC/SNTP -> settimeofday / 系统时间 -> snapshot
```

UI 和业务读取的是 snapshot，不直接读取 RTC。

### 11.3 分钟变化才通知 UI

虽然 tick 每秒刷新一次 snapshot，但 callback 只在分钟变化时通知。

```text
Home/Footer 显示 HH:MM 时不需要每秒刷新。
```

如果某个页面需要秒级刷新，可以主动调用 `time_service_refresh_snapshot()` 和 `time_service_get_snapshot()`。

## 12. 当前可验证点

没有示波器/逻辑分析器时，TimeService 层可以直接验证真实功能：

```text
1. time_service_init() 返回 ESP_OK。
2. time_service_start() 返回 ESP_OK。
3. 如果 RTC 存在且有有效时间，snapshot.sync_source 最终为 RTC。
4. 如果网络连接且 SNTP 成功，snapshot.sync_source 最终为 SNTP。
5. snapshot.valid == true。
6. date_text / time_text / hour_text / minute_text 正常。
7. 断网后时间仍继续 tick，不被清空。
8. SNTP 成功后 RTC 能按策略写回。
```

建议 smoke marker：

```text
TEST_TIME_SERVICE_INIT: PASS
TEST_TIME_SERVICE_START: PASS
TEST_TIME_SERVICE_RTC: PASS source=RTC
TEST_TIME_SERVICE_SNTP: PASS source=SNTP
TEST_TIME_SERVICE_SNAPSHOT: PASS time=.. source=..
TEST_TIME_SERVICE: PASS
```

如果 RTC 不是必装件，可允许：

```text
TEST_TIME_SERVICE_RTC: WARN unavailable
```

如果当前硬件验收要求 RTC 必须存在，则：

```text
RTC unavailable 应判定为 FAIL。
```

## 13. 当前代码下的注意点

1. `time_service_init()` 只调用 `bsp_i2c_bus_get()`，不主动创建共享 I2C bus；调用前必须已有统一启动流程完成 BSP I2C bus 初始化。
2. RTC 地址和 SNTP 配置来自 `service_config.h`。
3. TimeService 没有 FreeRTOS task，使用 `esp_timer`。
4. Tick 每秒刷新 snapshot，但只在分钟变化时通知 update callback。
5. 网络断开不会清空系统时间，也不会 deinit SNTP。
6. `s_snapshot.rtc_valid = s_snapshot.rtc_valid` 是保留当前 RTC 有效性状态的写法，读起来不直观。
7. 当前没有 stop/deinit 接口，也没有停止 tick timer 的对外 API。
8. PCF85063 backend 是 TimeService 私有实现，不应被 App/UI 直接依赖。

## 14. 推荐后续补充

短期建议：

```text
1. 增加 TimeService smoke 测试入口。
2. smoke 中打印 valid、source、rtc_present、rtc_valid、sntp_synced、time_text。
3. Info 页面展示 source、RTC present/valid、SNTP synced、last_sync_ms。
```

如果要进一步增强健壮性：

```text
1. 明确 RTC 必装/选装验收模式。
2. 如未来需要低功耗或动态关闭，再增加 stop/deinit。
3. 如果 SNTP 重连行为在实机上不稳定，再补充更明确的 stop/start 状态管理。
```
