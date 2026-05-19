# 设备接入--BSP层测试计划

## 1. 目标

本文用于明确当前项目中 BSP 层如何验证“逻辑正确”，避免把简单的 host 文本检查误认为真实硬件验证。

当前 BSP 的长期定位是：

```text
BSP = Board Resource Provider
```

只负责：

```text
1. board config / pin map。
2. I2C bus resource。
3. I2S bus resource。
4. GPIO resource。
5. 外接芯片地址、基础 board 参数。
```

不负责：

```text
1. SHTC3 温湿度业务能力。
2. PCF85063 RTC 业务能力。
3. ES7210 / ES8311 codec 业务能力。
4. LCD 页面显示业务。
5. Button 产品语义。
```

因此 BSP 测试也应围绕“资源提供是否正确”而不是“上层业务是否正确”。

## 2. 当前 BSP 范围

当前 BSP 文件主要包括：

```text
components/bsp/include/bsp_board.h
components/bsp/include/bsp_config.h
components/bsp/include/bsp_gpio.h
components/bsp/include/bsp_i2c.h
components/bsp/include/bsp_i2s.h
components/bsp/include/bsp_pins.h
components/bsp/src/bsp_board.c
components/bsp/src/bsp_gpio.c
components/bsp/src/bsp_i2c.c
components/bsp/src/bsp_i2s.c
```

当前仍存在的迁移/兼容文件：

```text
components/bsp/include/i2c_bus.h
components/bsp/src/i2c_bus.c
components/bsp/include/audio_i2s.h
components/bsp/src/audio/audio_i2s.c
components/bsp/include/audio_board.h
components/bsp/src/audio/audio_board.c
```

其中 `audio_board.*` 当前仍包含 ES7210 / ES8311 codec 初始化能力，属于架构 Review 中已经指出的边界残留。BSP 测试计划需要覆盖它的现状，但最终整改目标仍是把 codec init 迁出 BSP。

## 3. BSP 不能只靠 host_test 验证

### 3.1 当前 host_tests 的真实作用

当前 `tools/host_tests` 主要是 Python 源码文本检查：

```text
读取 .c/.h/.cmake 文件。
检查某些字符串存在或不存在。
验证目录结构、include 边界、API 是否暴露。
```

它适合验证：

```text
1. BSP 是否暴露了不该暴露的外接芯片 driver header。
2. app_application 是否直接 include BSP bus header。
3. Service 是否依赖了 legacy i2c_bus.h。
4. CMake 是否还把旧文件编进去。
5. BSP public API 命名是否收敛到 bsp_*。
```

它不能验证：

```text
1. I2C 物理引脚是否接对。
2. I2C bus 是否真的初始化成功。
3. I2S TX/RX handle 是否真的可用。
4. GPIO 电平是否真的输出到对应 pin。
5. ES7210 / ES8311 / SHTC3 / PCF85063 是否真的能被探测。
6. 总线重复初始化是否会在真实 ESP-IDF driver 上出问题。
```

所以 BSP 的正确性必须通过：

```text
静态架构检查 + target build + 板端 BSP smoke + Service 间接 smoke
```

四类验证共同判断。

## 4. 测试分层模型

推荐分为四层：

```text
Layer 0: Static architecture checks
  不上板，不编译 C，只检查源码结构和边界。

Layer 1: Target build checks
  使用 ESP-IDF 编译目标固件，验证 BSP API、组件依赖、目标平台类型正确。

Layer 2: BSP board smoke
  烧录专用 BSP smoke 固件，在真实板子上验证 I2C/I2S/GPIO/resource API。

Layer 3: Service integration smoke
  通过 SensorService / TimeService / AudioService / DisplayService 间接验证 BSP resource 可被上层稳定使用。
```

四层关系：

```text
Static checks
  |
  v
idf.py build
  |
  v
BSP board smoke
  |
  v
Service integration smoke
```

不能跳过 Layer 2 就声称 BSP 正确；Layer 3 通过也只能说明“BSP 被当前 Service 用法覆盖到的部分可用”。

## 5. Layer 0：静态架构检查计划

### 5.1 目标

验证 BSP 的代码边界符合 Board Resource Provider 方向。

### 5.2 建议新增或整理测试文件

建议新增：

```text
tools/host_tests/test_bsp_static_architecture.py
```

如果继续沿用已有 `test_bsp_resource_api.py`，需要明确命名和文档说明：它是 static architecture check，不是硬件逻辑测试。

### 5.3 检查项

#### 5.3.1 BSP resource header 存在

检查：

```text
components/bsp/include/bsp_board.h
components/bsp/include/bsp_config.h
components/bsp/include/bsp_gpio.h
components/bsp/include/bsp_i2c.h
components/bsp/include/bsp_i2s.h
components/bsp/include/bsp_pins.h
```

验收：

```text
文件存在。
BSP public API 入口清晰。
```

#### 5.3.2 BSP public API 不暴露外接芯片 driver

最终目标检查：

```text
components/bsp/include 不应出现：
  shtc3.h
  pcf85063.h
  audio_codec.h
  audio_board.h  或至少不暴露 codec init 能力
```

当前过渡期判断：

```text
SHTC3 / PCF85063 / audio_codec 已迁出 BSP，可判定通过。
audio_board 仍存在，判定为已知不符合项。
```

#### 5.3.3 BSP 源码不 include 外接芯片 driver header

最终目标检查：

```text
components/bsp/**/*.c / *.h 不应 include：
  es7210_adc.h
  es8311_codec.h
  shtc3.h
  pcf85063.h
  audio_codec.h
```

当前预期：

```text
audio_board.c 仍 include es7210_adc.h / es8311_codec.h，因此该项当前应失败或标记 expected fail。
```

建议：

```text
如果测试用于当前 CI，不要把该项写成必过；可以先写入 Review 文档或 allowlist。
等 audio_board 边界整改完成后，再改成强制检查。
```

#### 5.3.4 app_application 不直接依赖 BSP bus API

检查：

```text
components/app_application/**/*.c / *.h 不应 include：
  bsp_i2c.h
  bsp_i2s.h
  audio_board.h
  i2c_bus.h
```

当前状态：

```text
app_core.c 仍 include bsp_i2c.h 并调用 bsp_i2c_bus_init()。
```

该项当前应作为不符合项记录，整改后改为必过。

#### 5.3.5 Service 使用 BSP resource API，不使用 legacy i2c_bus

检查：

```text
components/service/**/*.c / *.h 不应 include i2c_bus.h。
SensorService / TimeService 应通过 bsp_i2c_bus_get() 获取 bus。
```

验收：

```text
SHTC3 / PCF85063 backend 不直接创建 I2C master bus。
Service init 通过 BSP 获取 shared bus handle。
```

#### 5.3.6 BSP CMake 不再长期依赖 codec 组件

最终目标检查：

```text
components/bsp/CMakeLists.txt 不应 REQUIRES espressif__esp_codec_dev。
components/bsp/CMakeLists.txt 不应编译 audio_board.c。
```

当前状态：

```text
当前 BSP CMake 仍编译 audio_board.c，且 REQUIRES espressif__esp_codec_dev。
```

该项当前应标记为已知不符合项。

### 5.4 命令

```powershell
python -m unittest discover -s tools\host_tests -v
```

### 5.5 Layer 0 验收标准

短期验收：

```text
1. static checks 能清楚区分“已达标项”和“已知不符合项”。
2. 不把已知不符合项伪装成通过。
3. 测试名或输出能说明它只是源码结构检查。
```

最终验收：

```text
1. BSP 不再暴露外接芯片业务 header。
2. BSP 不再 include ES7210 / ES8311 / SHTC3 / PCF85063 driver header。
3. app_application 不再 include BSP bus header。
4. Service 不再使用 legacy i2c_bus.h。
5. BSP CMake 不再依赖 codec 组件。
```

## 6. Layer 1：Target build 检查计划

### 6.1 目标

验证 BSP API 在 ESP-IDF 目标环境下可以编译、链接，组件依赖正确。

host Python 文本检查不能发现：

```text
1. ESP-IDF driver type 不匹配。
2. header include 顺序或组件依赖缺失。
3. i2c_master_bus_handle_t / i2s_chan_handle_t 等目标类型错误。
4. CMake REQUIRES / PRIV_REQUIRES 错误。
5. 条件编译宏缺失。
```

这些必须用 `idf.py build` 验证。

### 6.2 默认固件构建

命令：

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py build
```

验收：

```text
1. 默认固件 build 通过。
2. 不开启任何 BSP smoke 宏时，普通 App 仍可构建。
3. BSP public header 可被 Service 正常 include。
4. 不因 BSP CMake 依赖调整导致链接失败。
```

### 6.3 BSP smoke 固件构建

建议新增 BSP 专用入口宏：

```text
TEST_BSP_SMOKE_ENABLED
```

在 `main/app_main.c` 中增加：

```c
#if TEST_BSP_SMOKE_ENABLED
    test_run_bsp_smoke();
    return;
#endif
```

在顶层 `CMakeLists.txt` 增加：

```cmake
if(TEST_BSP_SMOKE_ENABLED)
    add_compile_definitions(TEST_BSP_SMOKE_ENABLED=1)
endif()
```

建议新增文件：

```text
components/test/src/test_bsp.c
components/test/include/test.h
```

构建命令：

```powershell
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'
idf.py -DTEST_BSP_SMOKE_ENABLED=1 build
```

验收：

```text
1. BSP smoke 固件 build 通过。
2. test_bsp.c 可以 include bsp_board/bsp_i2c/bsp_i2s/bsp_gpio。
3. test_bsp.c 不 include Service header。
4. BSP smoke 不依赖 SensorService / TimeService / AudioService。
```

## 7. Layer 2：BSP board smoke 计划

### 7.1 目标

在真实 ESP32-S3 板子上验证 BSP resource API 的运行时行为。

BSP smoke 只验证板级资源，不验证上层业务。

### 7.2 建议新增脚本

建议新增：

```text
tools/run_bsp_smoke.ps1
```

职责：

```text
1. 激活 ESP-IDF PowerShell 环境。
2. 使用 -DTEST_BSP_SMOKE_ENABLED=1 构建。
3. flash 到指定串口。
4. monitor 一段时间。
5. 捕获日志。
6. 根据 PASS / FAIL marker 返回 exit code。
7. 可选：结束后烧回默认固件。
```

建议参数：

```powershell
-Port COM6
-MonitorTimeoutSec 120
-RestoreDefaultFirmware
```

日志文件：

```text
bsp_smoke.log
```

### 7.3 建议新增 BSP smoke 测试入口

建议函数：

```c
void test_run_bsp_smoke(void);
```

只依赖：

```text
bsp_board.h
bsp_i2c.h
bsp_i2s.h
bsp_gpio.h
esp_log.h
esp_timer.h
```

不依赖：

```text
sensor_service.h
time_service.h
audio_service.h
ai_service.h
sr_service.h
app_ui.h
```

### 7.4 BSP smoke 总体流程

推荐流程：

```text
test_run_bsp_smoke()
  |
  +-- board config sanity
  |
  +-- I2C bus init idempotency
  |
  +-- I2C bus get and optional probe known addresses
  |
  +-- I2S bus init idempotency
  |
  +-- I2S bus get and enable/disable cycle
  |
  +-- GPIO basic PA_EN set-level cycle
  |
  +-- legacy compatibility check, only during transition
  |
  +-- print TEST_BSP_SMOKE: PASS or FAIL
```

ASCII 分支：

```text
start
  |
  v
board_config_valid?
  |-- no --> FAIL
  v
bsp_i2c_bus_init twice
  |-- any fail --> FAIL
  v
bsp_i2c_bus_get handle
  |-- fail --> FAIL
  v
probe optional known I2C addresses
  |-- all absent --> WARN, not necessarily FAIL
  v
bsp_i2s_bus_init twice
  |-- any fail --> FAIL
  v
bsp_i2s_bus_get tx/rx handle
  |-- fail --> FAIL
  v
bsp_i2s_bus_set_enabled true/false/true
  |-- fail --> FAIL
  v
bsp_gpio_set_level(PA_EN, 0/1/0)
  |-- fail --> FAIL if PA_EN exists
  v
PASS
```

## 8. BSP board smoke 详细用例

### 8.1 Board config sanity

目标：验证 `bsp_board_get_config()` 返回值和关键字段合理。

检查：

```text
1. bsp_board_get_config() != NULL。
2. i2c_scl_io / i2c_sda_io 不是 GPIO_NUM_NC。
3. i2c_freq_hz > 0。
4. i2c_timeout_ms > 0。
5. i2s_bclk_io / i2s_ws_io / i2s_dout_io / i2s_din_io 合理。
6. audio_sample_rate_hz > 0。
7. audio_channels > 0。
8. audio_bits_per_sample 为 16 或已支持值。
9. SHTC3 / PCF85063 / ES7210 / ES8311 address 在 7-bit I2C 合理范围内。
10. BOOT / KEY GPIO 合理。
11. display GPIO 合理。
```

注意：

```text
这里验证的是 config 合理性，不证明硬件接线一定正确。
```

PASS 标志建议：

```text
TEST_BSP_BOARD_CONFIG: PASS
```

### 8.2 I2C init 幂等性

目标：验证 `bsp_i2c_bus_init()` 可重复调用且不会重复创建物理 bus。

步骤：

```text
1. 调用 bsp_i2c_bus_is_ready()，记录初始状态。
2. 调用 bsp_i2c_bus_init()，期望 ESP_OK。
3. 调用 bsp_i2c_bus_get(&bus1)，期望 ESP_OK 且 bus1 != NULL。
4. 再次调用 bsp_i2c_bus_init()，期望 ESP_OK。
5. 再次调用 bsp_i2c_bus_get(&bus2)，期望 ESP_OK 且 bus2 == bus1。
6. 调用 bsp_i2c_bus_is_ready()，期望 true。
```

失败说明：

```text
1. 第一次 init 失败：I2C driver/pin/config 有问题。
2. 第二次 init 失败：幂等性有问题。
3. bus2 != bus1：可能重复创建 bus，不符合单 owner / 单 bus resource。
```

PASS 标志建议：

```text
TEST_BSP_I2C_IDEMPOTENT: PASS
```

### 8.3 I2C known device probe

目标：验证共享 I2C bus 真的能访问板上预期外接芯片。

建议 probe 地址：

```text
SHTC3 address
PCF85063 address
ES7210 address
ES8311 address
```

步骤：

```text
1. bsp_i2c_bus_init()。
2. bsp_i2c_bus_get(&bus)。
3. 使用 i2c_master_probe(bus, addr, timeout) 探测 board_config 中的地址。
4. 对每个地址输出 OK / MISSING。
```

判定建议：

```text
如果是 BSP 纯 resource smoke：
  至少 I2C bus init/get 必须 PASS。
  具体芯片 probe 可按板子当前焊接/供电情况设为 WARN 或 FAIL。

如果是当前硬件整板验收：
  SHTC3 / PCF85063 / ES7210 / ES8311 都应 probe OK，否则 FAIL。
```

建议提供两种模式：

```text
TEST_BSP_SMOKE_STRICT_I2C_DEVICES=0 默认：probe missing 为 WARN。
TEST_BSP_SMOKE_STRICT_I2C_DEVICES=1 整板验收：probe missing 为 FAIL。
```

PASS/WARN 标志建议：

```text
TEST_BSP_I2C_PROBE: PASS
TEST_BSP_I2C_PROBE: WARN missing ES7210 addr=0x..
TEST_BSP_I2C_PROBE: FAIL missing SHTC3 addr=0x..
```

### 8.4 I2S init 幂等性

目标：验证 `bsp_i2s_bus_init()` 可重复调用，且 TX/RX handle 可获取。

步骤：

```text
1. 调用 bsp_i2s_bus_is_ready()，记录初始状态。
2. 调用 bsp_i2s_bus_init()，期望 ESP_OK。
3. 调用 bsp_i2s_bus_get(&bus1)，期望 ESP_OK。
4. 检查 bus1.tx_handle != NULL。
5. 检查 bus1.rx_handle != NULL。
6. 再次调用 bsp_i2s_bus_init()，期望 ESP_OK。
7. 再次调用 bsp_i2s_bus_get(&bus2)，期望 ESP_OK。
8. 检查 bus2.tx_handle == bus1.tx_handle。
9. 检查 bus2.rx_handle == bus1.rx_handle。
10. 调用 bsp_i2s_bus_is_ready()，期望 true。
```

失败说明：

```text
1. init 失败：I2S pin/config/driver 创建失败。
2. 第二次 init 失败：幂等性有问题。
3. handle 变化：可能重复创建 I2S channel。
```

PASS 标志建议：

```text
TEST_BSP_I2S_IDEMPOTENT: PASS
```

### 8.5 I2S enable/disable cycle

目标：验证 `bsp_i2s_bus_set_enabled()` 可以稳定 enable/disable TX/RX channel。

步骤：

```text
1. bsp_i2s_bus_init()。
2. bsp_i2s_bus_set_enabled(true)，期望 ESP_OK。
3. 延时 100ms。
4. bsp_i2s_bus_set_enabled(false)，期望 ESP_OK。
5. 延时 100ms。
6. bsp_i2s_bus_set_enabled(true)，期望 ESP_OK。
7. bsp_i2s_bus_set_enabled(false)，期望 ESP_OK。
```

注意：

```text
该测试验证 I2S channel enable/disable API 可调用，不验证真实音频数据质量。
真实音频输入输出应由 AudioService smoke 验证。
```

PASS 标志建议：

```text
TEST_BSP_I2S_ENABLE_CYCLE: PASS
```

### 8.6 GPIO set-level 基础测试

目标：验证 BSP GPIO helper 可对有效 GPIO 设置电平，对 GPIO_NUM_NC 安全返回。

步骤：

```text
1. 调用 bsp_gpio_set_level(GPIO_NUM_NC, 0)，期望 ESP_OK。
2. 如果 board_config.pa_en_io != GPIO_NUM_NC：
   - 先 gpio_config 输出模式，或由当前 PA init 责任方完成。
   - bsp_gpio_set_level(pa_en_io, 0)，期望 ESP_OK。
   - bsp_gpio_set_level(pa_en_io, 1)，期望 ESP_OK。
   - bsp_gpio_set_level(pa_en_io, 0)，期望 ESP_OK。
```

注意：

```text
bsp_gpio_set_level() 当前只是薄 wrapper，不负责 gpio_config。
因此测试中必须明确：GPIO mode 配置由测试入口或资源 owner 负责。
```

PASS 标志建议：

```text
TEST_BSP_GPIO_SET_LEVEL: PASS
```

### 8.7 legacy compatibility 检查

当前仍有：

```text
i2c_bus.h / i2c_bus.c
audio_i2s.h / audio_i2s.c
audio_board.h / audio_board.c
```

短期 smoke 可以检查：

```text
i2c_bus_init() 是否委托到 bsp_i2c_bus_init()。
i2c_bus_get() 是否返回同一个 BSP I2C handle。
```

但不建议继续扩大 legacy API 的测试覆盖，因为最终要清理。

对 `audio_board` 的处理：

```text
1. 当前可由 AudioService smoke 间接覆盖。
2. 不建议新增更多 audio_board 直接测试，避免强化错误边界。
3. audio_board 迁出 BSP 后，再把测试迁移到 Service audio backend smoke。
```

## 9. Layer 3：Service integration smoke 计划

Layer 2 只证明 BSP resource API 可用；还需要 Service 间接验证 BSP 是否能支撑真实外设能力。

### 9.1 SensorService smoke

目标：验证 SHTC3 backend 能通过 BSP I2C resource 读取温湿度。

覆盖链路：

```text
SensorService
  -> bsp_board_get_config()
  -> bsp_i2c_bus_init/get()
  -> SHTC3 driver
  -> sensor snapshot
```

验收：

```text
1. sensor_service_init() 成功。
2. sensor_service_start() 成功或优雅降级。
3. 真实板上 sensor_snapshot.valid=true。
4. temp/humidity 文本合理。
5. 多次读取 fail_count 不持续增加。
```

### 9.2 TimeService smoke

目标：验证 PCF85063 backend 能通过 BSP I2C resource 读取/同步时间。

覆盖链路：

```text
TimeService
  -> bsp_board_get_config()
  -> bsp_i2c_bus_init/get()
  -> PCF85063 driver
  -> time snapshot
```

验收：

```text
1. time_service_init() 成功。
2. RTC present 状态正确。
3. 如果 RTC 时间有效，系统时间可 restore。
4. 网络连接后 SNTP sync 能写回 RTC。
5. time snapshot 文本正确刷新。
```

### 9.3 AudioService smoke

目标：验证 AudioService 能基于 BSP I2S/I2C/GPIO resource 完成真实输入输出。

覆盖链路：

```text
AudioService
  -> audio_codec backend
  -> BSP I2C / I2S / PA_EN resource
  -> ES7210 / ES8311
```

验收：

```text
1. audio_service_init() 成功。
2. audio_service_start_input(&config, &input_token) 成功，input_token != 0。
3. audio_service_read_input(input_token, ...) 返回 PCM bytes > 0。
4. input_rms / input_peak 随环境声音变化。
5. audio_service_start_output(&config, &output_token) 成功，output_token != 0。
6. audio_service_write_output(output_token, ...) 写入完整 PCM。
7. audio_service_stop_output(&output_token) 成功，output_token 归 0。
8. input/output 可按预期 full-duplex 或明确不支持。
```

### 9.4 DisplayService smoke

目标：验证 display resource / pin config 能支撑 UI 初始化。

覆盖链路：

```text
DisplayService
  -> display config / BSP pin config
  -> LCD panel / LVGL
  -> Home page visible
```

验收：

```text
1. display_service_init() 成功。
2. app_ui_init() 成功。
3. Home 页面正常显示。
4. 页面刷新无异常。
```

## 10. BSP smoke 日志和判定规范

### 10.1 日志 marker

每个测试项应输出固定 marker：

```text
TEST_BSP_BOARD_CONFIG: PASS
TEST_BSP_I2C_IDEMPOTENT: PASS
TEST_BSP_I2C_PROBE: PASS/WARN/FAIL
TEST_BSP_I2S_IDEMPOTENT: PASS
TEST_BSP_I2S_ENABLE_CYCLE: PASS
TEST_BSP_GPIO_SET_LEVEL: PASS
TEST_BSP_SMOKE: PASS
```

失败时输出：

```text
TEST_BSP_SMOKE: FAIL reason=<reason>
```

### 10.2 脚本判定

`tools/run_bsp_smoke.ps1` 应：

```text
1. 监控串口日志。
2. 如果出现 TEST_BSP_SMOKE: PASS，exit 0。
3. 如果出现 TEST_BSP_SMOKE: FAIL，exit 1。
4. 如果 timeout 未出现 PASS/FAIL，exit 1。
5. 保存完整日志到 bsp_smoke.log。
```

### 10.3 记录规范

每次 BSP smoke 后建议记录：

```text
日期
git commit / branch
串口号
idf.py build 是否通过
flash 是否通过
monitor 是否看到 PASS
I2C probe 结果
I2S enable cycle 结果
GPIO 测试结果
是否烧回默认固件
```

可记录到：

```text
docs/PROGRESS.md
```

或单独：

```text
docs/设备接入--BSP测试记录.md
```

## 11. 推荐新增文件清单

### 11.1 测试源码

```text
components/test/src/test_bsp.c
```

职责：

```text
运行 BSP board smoke。
只依赖 BSP API，不依赖 Service/App/UI。
```

### 11.2 测试声明

```text
components/test/include/test.h
```

新增：

```c
#ifndef TEST_BSP_SMOKE_ENABLED
#define TEST_BSP_SMOKE_ENABLED 0
#endif

#if TEST_BSP_SMOKE_ENABLED
void test_run_bsp_smoke(void);
#endif
```

### 11.3 main 入口

```text
main/app_main.c
```

新增：

```c
#if TEST_BSP_SMOKE_ENABLED
    test_run_bsp_smoke();
    return;
#endif
```

### 11.4 顶层 CMake

```text
CMakeLists.txt
```

新增：

```cmake
if(TEST_BSP_SMOKE_ENABLED)
    add_compile_definitions(TEST_BSP_SMOKE_ENABLED=1)
endif()

if(TEST_BSP_SMOKE_STRICT_I2C_DEVICES)
    add_compile_definitions(TEST_BSP_SMOKE_STRICT_I2C_DEVICES=1)
endif()
```

### 11.5 脚本

```text
tools/run_bsp_smoke.ps1
```

职责：

```text
build / flash / monitor / parse PASS marker / optional restore default firmware。
```

### 11.6 静态检查

```text
tools/host_tests/test_bsp_static_architecture.py
```

职责：

```text
只做源码结构和边界检查，不宣称硬件逻辑正确。
```

## 12. test_bsp.c 建议伪代码

```c
void test_run_bsp_smoke(void)
{
    bool ok = true;

    ok = test_board_config() && ok;
    ok = test_i2c_idempotent() && ok;
    ok = test_i2c_probe_known_devices() && ok_or_warn;
    ok = test_i2s_idempotent() && ok;
    ok = test_i2s_enable_cycle() && ok;
    ok = test_gpio_set_level() && ok;

    if (ok) {
        ESP_LOGW(TAG, "TEST_BSP_SMOKE: PASS");
    } else {
        ESP_LOGE(TAG, "TEST_BSP_SMOKE: FAIL");
    }

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
```

关键原则：

```text
1. 每个子项独立输出 PASS/FAIL。
2. 不因为一个可选 I2C device 缺失就掩盖 bus init 结果。
3. 不调用 Service API，避免把 Service 成功误认为 BSP 成功。
4. 对 GPIO_NUM_NC 明确跳过或判定 ESP_OK。
5. 所有失败都输出 esp_err_to_name(ret)。
```

## 13. BSP 测试验收矩阵

| 测试层 | 验证内容 | 能证明什么 | 不能证明什么 |
| --- | --- | --- | --- |
| Static architecture checks | 文件、include、API、CMake 边界 | BSP 边界没有明显回退 | 硬件是否工作 |
| idf.py build | 目标平台编译链接 | API 类型和组件依赖正确 | 运行时硬件是否工作 |
| BSP board smoke | board config、I2C/I2S/GPIO resource API | BSP 在真实板上可初始化和提供资源 | 上层业务一定正确 |
| Service smoke | Sensor/Time/Audio/Display 使用 BSP resource | BSP 能支撑当前 Service 用法 | 未覆盖的 BSP API 一定正确 |
| Full App smoke | App 完整运行 | BSP 不阻塞产品主链路 | BSP 边界一定清晰 |

## 14. 当前代码下的预期判定

基于当前代码现状，测试计划实施后预期：

```text
1. BSP board config sanity：应通过。
2. I2C init 幂等：应通过，需上板确认。
3. I2C probe：取决于硬件外设和供电，需上板确认。
4. I2S init 幂等：应通过，需上板确认。
5. I2S enable cycle：需上板确认。
6. GPIO PA_EN set-level：应通过，需确认 GPIO mode 配置。
7. Static check: SHTC3 / PCF85063 / audio_codec 不在 BSP：应通过。
8. Static check: audio_board 不在 BSP：当前应失败或标记已知不符合。
9. Static check: app_application 不直接 include BSP bus：当前应失败，因为 app_core.c 仍 include bsp_i2c.h。
10. Service integration smoke：需要后续专门脚本或实机 checklist。
```

所以当前不能只跑 `python -m unittest discover -s tools\host_tests -v` 就说 BSP 正确。

当前合理表述应是：

```text
host static checks 只能说明部分架构边界未回退。
BSP resource 运行时正确性必须由 TEST_BSP_SMOKE_ENABLED 上板验证。
外接芯片可用性必须由 Service smoke 进一步验证。
```

## 15. 最终完成定义

BSP 层测试体系完成需要满足：

```text
1. 有明确命名的 static architecture checks。
2. 有 TEST_BSP_SMOKE_ENABLED 专用板端测试固件入口。
3. 有 run_bsp_smoke.ps1 自动化 build/flash/monitor/判定脚本。
4. BSP smoke 覆盖 board config、I2C 幂等、I2C get、I2C probe、I2S 幂等、I2S get、I2S enable cycle、GPIO set-level。
5. BSP smoke 不依赖 Service/App/UI。
6. Service smoke 覆盖 Sensor/Time/Audio/Display 对 BSP resource 的真实使用。
7. 默认固件 idf.py build 通过。
8. BSP smoke 固件 idf.py -DTEST_BSP_SMOKE_ENABLED=1 build 通过。
9. 实机 BSP smoke 看到 TEST_BSP_SMOKE: PASS。
10. 如果开启 strict I2C devices，所有板载 I2C 外设 probe 通过。
11. audio_board codec init 从 BSP 迁走后，static checks 改为强制通过。
12. app_application 不再直接 include / 调用 BSP bus API。
```
