# BSP 模块说明

## 模块定位

`bsp` 负责板级硬件资源初始化和引脚差异屏蔽。它是设备侧最底层的项目自有模块，上层通过 Service 或 Driver 使用硬件能力，不直接依赖 ESP-IDF 外设细节。

## 文件边界

```text
components/bsp/include/
components/bsp/src/
```

| 文件 | 职责 |
|---|---|
| `bsp_board.*` | 板级统一初始化入口。 |
| `bsp_gpio.*` | GPIO 初始化和公共 GPIO 访问。 |
| `bsp_i2c.*` | I2C bus 初始化和句柄提供。 |
| `bsp_i2s.*` | I2S / audio bus 初始化。 |
| `bsp_pins.h` | 板级引脚定义。 |
| `bsp_config.h` | BSP 配置常量。 |

## 依赖规则

允许：

```text
Driver / Service -> BSP
BSP -> ESP-IDF
```

禁止：

```text
BSP -> Application
BSP -> Service
BSP -> UI
```

## 维护原则

- BSP 只表达硬件事实和板级初始化，不写产品语义。
- 引脚变更集中在 `bsp_pins.h` / `bsp_config.h`。
- Service 层不要绕过 BSP 直接重复初始化同一总线。
- BSP 不负责错误恢复策略；上层决定失败后是否降级、重试或只展示 `N/A`。

