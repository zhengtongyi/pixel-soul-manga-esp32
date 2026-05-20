# NetworkService 模块说明

## 1. 模块定位

NetworkService 负责把 Wi-Fi STA、AP 配网、NVS 凭据存储、Captive Portal、DNS 劫持这些网络能力包装成一个稳定的网络 Service。

它不要求 App 或 UI 直接理解 esp_wifi、esp_netif、NVS、HTTP portal、DNS server、Wi-Fi event/IP event 等底层细节。上层只需要：

```text
1. 初始化 NetworkService。
2. 启动异步网络任务。
3. 通过 snapshot 读取当前网络状态。
4. 在网络状态更新 callback 中刷新 UI 或通知其他 Service。
5. 在需要时调用 start_provisioning/connect/reset_credentials。
```

当前链路是：

```text
AppCore
  -> network_service_init()
  -> network_service_start_async()
  -> network_service_task
  -> Wi-Fi STA auto connect or AP provisioning
  -> network_storage / network_portal / network_dns
  -> esp_wifi / esp_netif / NVS / HTTP server
```

NetworkService 的边界：

```text
NetworkService 负责：
  - 初始化 Wi-Fi/NVS 相关网络能力。
  - 加载和保存 Wi-Fi 凭据。
  - 自动连接已保存 Wi-Fi。
  - 无凭据或连接失败时启动 AP 配网。
  - 维护 network_snapshot_t。
  - 通过 callback 通知上层状态变化。

NetworkService 不负责：
  - SNTP 校时本身。
  - AI cloud 连接本身。
  - 页面渲染。
  - 产品层决定何时进入配网。
```

## 2. 文件结构

```text
components/service/include/network_service.h
components/service/src/network/network_service.c
components/service/src/network/network_types.c
components/service/src/network/network_storage.h
components/service/src/network/network_storage.c
components/service/src/network/network_portal.h
components/service/src/network/network_portal.c
components/service/src/network/network_portal_page.h
components/service/src/network/network_portal_page.c
components/service/src/network/network_dns.h
components/service/src/network/network_dns.c
```

职责划分：

| 文件 | 作用 |
| --- | --- |
| `network_service.h` | 对外公开 NetworkService API、状态枚举和 snapshot 结构。 |
| `network_service.c` | NetworkService 主逻辑：任务、命令队列、Wi-Fi event、状态更新、配网流程。 |
| `network_types.c` | network 状态枚举转字符串。 |
| `network_storage.*` | NVS Wi-Fi 凭据存储 helper。 |
| `network_portal.*` | HTTP 配网页面和提交接口 helper。 |
| `network_portal_page.*` | Captive Portal 页面内容。 |
| `network_dns.*` | Captive DNS helper，把访问引导到设备 AP IP。 |

## 2.1 配置来源

NetworkService 当前使用 Service config：

```text
SERVICE_NETWORK_AP_SSID_PREFIX
SERVICE_NETWORK_AP_PASSWORD
SERVICE_NETWORK_AP_CHANNEL
SERVICE_NETWORK_AP_MAX_CONN
SERVICE_NETWORK_CONNECT_TIMEOUT_MS
```

这些配置决定：

```text
1. 配网 AP 的 SSID 前缀。
2. 配网 AP 密码。
3. AP channel 和最大连接数。
4. STA 连接等待超时时间。
```

## 3. 对外接口

### 3.1 `network_status_to_str()`

```c
const char *network_status_to_str(network_status_t status);
```

作用：

```text
把 network_status_t 转成可读字符串。
```

常见返回：

```text
INIT
CONNECTING
CONNECTED
DISCONNECTED
PROVISIONING
CONFIG_REQUIRED
ERROR
UNKNOWN
```

主要用途：

```text
日志、Info 页面、网络状态显示。
```

### 3.2 `network_service_init()`

```c
esp_err_t network_service_init(network_service_update_cb_t update_cb, void *ctx);
```

作用：

```text
初始化 NetworkService 的状态、锁、命令队列、底层 Wi-Fi/NVS/netif 能力。
```

入参：

| 参数 | 作用 |
| --- | --- |
| `update_cb` | 网络状态更新后的回调函数，可以为 NULL。 |
| `ctx` | 回调上下文，NetworkService 不解释，只原样传回。 |

内部主要步骤：

```text
1. 保存 update callback 和 ctx。
2. 如果已经初始化过，直接返回 ESP_OK。
3. 创建 snapshot mutex。
4. 创建 command queue。
5. 初始化 NVS / network storage。
6. 初始化 esp_netif / event loop / Wi-Fi。
7. 注册 Wi-Fi event 和 IP event handler。
8. 初始化 snapshot 为 INIT。
9. 标记 initialized=true。
```

重要逻辑：

```text
NetworkService 的耗时操作不在 public API 中直接执行，而是通过命令队列交给 network task。
```

### 3.3 `network_service_start_async()`

```c
esp_err_t network_service_start_async(void);
```

作用：

```text
启动 NetworkService 后台任务，并投递 START 命令。
```

内部主要步骤：

```text
1. 如果还没有 init，返回 ESP_ERR_INVALID_STATE。
2. 如果 network task 还没有创建，则创建 network_service task。
3. 向 command queue 投递 NETWORK_CMD_START。
4. 立即返回，不阻塞等待联网完成。
```

重要逻辑：

```text
这是异步启动接口。
是否连接成功要看后续 snapshot / update callback。
```

### 3.4 `network_service_stop()`

```c
void network_service_stop(void);
```

作用：

```text
请求停止网络能力。
```

当前行为：

```text
向 command queue 投递 NETWORK_CMD_STOP。
```

停止逻辑由 network task 串行执行。

### 3.5 `network_service_start_provisioning()`

```c
esp_err_t network_service_start_provisioning(void);
```

作用：

```text
请求进入 AP 配网模式。
```

内部主要步骤：

```text
1. 检查 initialized。
2. 向 command queue 投递 NETWORK_CMD_START_PROVISIONING。
3. 由 network task 执行真正的 AP/portal/DNS 启动。
```

典型触发来源：

```text
1. 首次启动无 Wi-Fi 凭据。
2. 保存的凭据连接失败。
3. 用户长按 KEY 主动进入配网。
```

### 3.6 `network_service_stop_provisioning()`

```c
esp_err_t network_service_stop_provisioning(void);
```

作用：

```text
请求退出 AP 配网模式。
```

内部主要步骤：

```text
向 command queue 投递 NETWORK_CMD_STOP_PROVISIONING。
```

### 3.7 `network_service_reset_credentials()`

```c
esp_err_t network_service_reset_credentials(void);
```

作用：

```text
请求清除已保存的 Wi-Fi 凭据。
```

内部主要步骤：

```text
1. 向 command queue 投递 NETWORK_CMD_RESET_CREDENTIALS。
2. network task 清理 NVS 中的 Wi-Fi 凭据。
3. 通常随后进入配网模式。
```

### 3.8 `network_service_connect()`

```c
esp_err_t network_service_connect(const char *ssid, const char *password);
```

作用：

```text
请求连接指定 Wi-Fi，并在成功后保存凭据。
```

入参：

| 参数 | 作用 |
| --- | --- |
| `ssid` | 目标 Wi-Fi SSID，不能为空。 |
| `password` | 目标 Wi-Fi 密码，可按 Wi-Fi 类型为空。 |

内部主要步骤：

```text
1. 校验 ssid/password 长度。
2. 组装 NETWORK_CMD_CONNECT。
3. 向 command queue 投递命令。
4. 由 network task 串行执行 STA 连接。
```

典型触发来源：

```text
配网页面提交 Wi-Fi SSID/password。
```

### 3.9 `network_service_get_snapshot()`

```c
const network_snapshot_t *network_service_get_snapshot(void);
```

作用：

```text
返回当前网络 snapshot 指针。
```

注意：

```text
当前接口返回内部静态 snapshot 指针，不是拷贝。
调用方应只读，不应保存后长期依赖，也不应修改内容。
```

### 3.10 `network_service_is_connected()`

```c
bool network_service_is_connected(void);
```

作用：

```text
快速判断当前网络是否已经 STA connected 且拿到 IP。
```

返回 true 的条件：

```text
snapshot.wifi_connected == true && snapshot.has_ip == true
```

主要用途：

```text
AIService activate 前判断网络是否可用。
TimeService 判断是否可以启动 SNTP。
```

## 4. Snapshot 数据模型

`network_snapshot_t` 是 NetworkService 给上层看的完整状态。

```c
typedef struct {
    network_status_t status;

    bool wifi_connected;
    bool has_ip;
    bool provisioning_active;

    char sta_ssid[33];
    char sta_ip[16];

    char ap_ssid[33];
    char ap_ip[16];
    char portal_url[48];

    char reason[48];
} network_snapshot_t;
```

字段说明：

| 字段 | 说明 |
| --- | --- |
| `status` | 当前网络状态。 |
| `wifi_connected` | STA 是否已关联 Wi-Fi。 |
| `has_ip` | STA 是否已获取 IP。 |
| `provisioning_active` | AP 配网是否开启。 |
| `sta_ssid` | 当前或目标 STA SSID。 |
| `sta_ip` | STA IP。 |
| `ap_ssid` | 配网 AP SSID。 |
| `ap_ip` | 配网 AP IP。 |
| `portal_url` | 配网页面 URL。 |
| `reason` | 状态原因或错误简述。 |

Snapshot 的意义：

```text
Service 把 Wi-Fi / AP / Portal 状态整理成 App/UI 可直接使用的数据。
App/UI 不需要直接读 esp_wifi 或 esp_netif。
```

## 5. 状态模型

当前网络状态枚举：

```c
typedef enum {
    NETWORK_STATUS_UNKNOWN = 0,
    NETWORK_STATUS_INIT,
    NETWORK_STATUS_CONNECTING,
    NETWORK_STATUS_CONNECTED,
    NETWORK_STATUS_DISCONNECTED,
    NETWORK_STATUS_PROVISIONING,
    NETWORK_STATUS_CONFIG_REQUIRED,
    NETWORK_STATUS_ERROR,
} network_status_t;
```

状态含义：

| 状态 | 含义 |
| --- | --- |
| `UNKNOWN` | 未知状态，通常是默认兜底。 |
| `INIT` | Service 已初始化。 |
| `CONNECTING` | 正在连接 STA Wi-Fi。 |
| `CONNECTED` | STA 已连接并拿到 IP。 |
| `DISCONNECTED` | Wi-Fi 断开或连接失败。 |
| `PROVISIONING` | AP 配网模式正在运行。 |
| `CONFIG_REQUIRED` | 缺少 Wi-Fi 凭据，需要配网。 |
| `ERROR` | 网络模块内部错误。 |

典型状态流：

```text
有保存凭据且连接成功：

INIT
  -> CONNECTING
  -> CONNECTED
```

```text
无保存凭据：

INIT
  -> CONFIG_REQUIRED
  -> PROVISIONING
```

```text
保存凭据连接失败：

INIT
  -> CONNECTING
  -> DISCONNECTED
  -> PROVISIONING
```

```text
配网页面提交新凭据：

PROVISIONING
  -> CONNECTING
  -> CONNECTED
```

## 6. 任务和队列模型

NetworkService 包含一个 FreeRTOS 后台任务和一个命令队列。

```text
任务名：network_service
入口函数：network_service_task()
队列：s_cmd_queue
队列元素：network_cmd_t
```

命令类型：

```c
typedef enum {
    NETWORK_CMD_START = 0,
    NETWORK_CMD_CONNECT,
    NETWORK_CMD_START_PROVISIONING,
    NETWORK_CMD_STOP_PROVISIONING,
    NETWORK_CMD_RESET_CREDENTIALS,
    NETWORK_CMD_STOP,
} network_cmd_type_t;
```

队列模型：

```text
Public API
  -> 组装 network_cmd_t
  -> xQueueSend(s_cmd_queue)
  -> network_service_task 串行处理
```

任务循环：

```text
network_service_task()
  while true:
    1. 等待 command queue。
    2. 收到 START -> handle_start()。
    3. 收到 CONNECT -> handle_connect(ssid, password)。
    4. 收到 START_PROVISIONING -> handle_start_provisioning()。
    5. 收到 STOP_PROVISIONING -> handle_stop_provisioning()。
    6. 收到 RESET_CREDENTIALS -> handle_reset_credentials()。
    7. 收到 STOP -> handle_stop()。
```

ASCII 流程：

```text
network_service_start_async()
  |
  v
create network_service_task if needed
  |
  v
post NETWORK_CMD_START
  |
  v
network_service_task
  |
  v
handle_start()
  |
  v
saved credentials?
  |-- yes --> handle_connect()
  |             |-- success --> CONNECTED
  |             '-- fail    --> start provisioning
  |
  '-- no  --> CONFIG_REQUIRED -> start provisioning
```

## 7. Wi-Fi / IP event 模型

NetworkService 会注册 Wi-Fi event 和 IP event handler。

典型事件：

```text
WIFI_EVENT_STA_DISCONNECTED
IP_EVENT_STA_GOT_IP
```

事件作用：

```text
1. STA 获取 IP 后更新 snapshot：wifi_connected=true, has_ip=true, status=CONNECTED。
2. STA 断开后更新 snapshot：wifi_connected=false, has_ip=false, status=DISCONNECTED。
3. 通知上层 update callback。
```

注意：

```text
Wi-Fi/IP event 是底层异步事件。
Network task 处理命令；event handler 处理真实连接状态变化。
```

## 8. 核心流程

### 8.1 启动流程 `handle_start()`

作用：

```text
启动网络，优先使用已保存 Wi-Fi 凭据自动连接；没有凭据或连接失败则进入配网。
```

逻辑：

```text
handle_start()
  |
  v
network_storage_has_creds() ?
  |-- yes
  |     |
  |     v
  |   load ssid/password
  |     |
  |     v
  |   handle_connect(ssid, password)
  |     |-- success -> return
  |     '-- fail    -> start provisioning
  |
  '-- no
        |
        v
      start provisioning
```

### 8.2 连接流程 `handle_connect()`

作用：

```text
执行 STA Wi-Fi 连接，并根据结果更新 snapshot / 保存凭据。
```

主要步骤：

```text
1. 停止配网 portal/DNS/AP（如有需要）。
2. 设置 STA config。
3. 启动 Wi-Fi STA 连接。
4. 等待连接完成或超时。
5. 成功后保存凭据，更新 CONNECTED。
6. 失败后更新 DISCONNECTED/ERROR，并按上层流程可能进入配网。
```

重要分支：

```text
连接成功 -> 保存凭据
连接失败 -> 不覆盖已有有效凭据，按启动流程进入 provisioning
```

### 8.3 配网流程 `handle_start_provisioning()`

作用：

```text
启动 AP + DNS + HTTP Portal，让用户提交 Wi-Fi 凭据。
```

主要步骤：

```text
1. 创建或启用 AP netif。
2. 配置 AP 静态 IP，通常是 192.168.4.1。
3. 设置 AP SSID/password/channel/max_conn。
4. 启动 Wi-Fi AP/APSTA 模式。
5. 启动 captive DNS。
6. 启动 HTTP portal。
7. 更新 snapshot：PROVISIONING、ap_ssid、ap_ip、portal_url。
8. 通知上层 update callback。
```

### 8.4 Portal 提交流程

```text
用户手机连接 PixelSoul-AP
  |
  v
打开 captive portal
  |
  v
提交 ssid/password
  |
  v
network_portal callback
  |
  v
network_service_connect(ssid, password)
  |
  v
NETWORK_CMD_CONNECT
  |
  v
handle_connect()
```

### 8.5 reset credentials 流程

```text
network_service_reset_credentials()
  |
  v
NETWORK_CMD_RESET_CREDENTIALS
  |
  v
network_storage_clear()
  |
  v
snapshot CONFIG_REQUIRED / PROVISIONING
```

## 9. helper/backend 简述

### 9.1 `network_storage`

职责：

```text
封装 NVS 中 Wi-Fi SSID/password 的读取、保存、清除、存在性判断。
```

上层不应该直接调用 NVS 读写 Wi-Fi 凭据，而应通过 NetworkService。

### 9.2 `network_portal`

职责：

```text
启动 HTTP server，提供配网页面和提交接口。
```

提交成功后把 SSID/password 交给 NetworkService 的 connect 入口。

### 9.3 `network_dns`

职责：

```text
在配网 AP 模式下提供 captive DNS，把用户访问引导到设备 AP IP。
```

### 9.4 `network_types`

职责：

```text
提供 network_status_to_str()。
```

## 10. 上层使用顺序

典型使用方式：

```text
app_core_start()
  |
  v
network_service_init(on_network_updated, ctx)
  |
  v
network_service_start_async()
  |
  v
等待 update callback
  |
  v
network_service_get_snapshot()
  |
  v
UI 显示网络状态 / AP 配网信息
```

网络连上后，AppCore 可以通知其他 Service：

```text
Network CONNECTED
  |
  v
time_service_on_network_connected()
  |
  v
AIService 允许 activate
```

上层不应该：

```text
1. 直接调用 esp_wifi 做业务连接。
2. 直接读写 Wi-Fi NVS 凭据。
3. 在 UI 层启动 AP/Portal/DNS。
4. 让 AIService 自己处理 Wi-Fi 配网。
```

## 11. 重要设计取舍

### 11.1 Public API 异步化

NetworkService 的 start/connect/provisioning/reset 多数通过队列异步执行。

这样做的好处：

```text
1. 避免 AppCore 被 Wi-Fi 连接阻塞。
2. 保证 Wi-Fi/AP/Portal 状态变化串行处理。
3. 减少多个上层入口同时操作 Wi-Fi 的竞态。
```

### 11.2 有凭据优先自动连接

启动时先尝试保存凭据，失败再进入配网。

```text
这符合普通产品体验：用户配置过 Wi-Fi 后，下次上电应自动联网。
```

### 11.3 配网是 NetworkService 能力，不是 UI 能力

UI 只展示 AP SSID、portal URL、连接状态。

```text
AP、DNS、HTTP portal 都属于 NetworkService 内部实现。
```

## 12. 当前可验证点

没有专业网络抓包设备时，NetworkService 层可以直接验证真实功能：

```text
1. network_service_init() 返回 ESP_OK。
2. network_service_start_async() 返回 ESP_OK。
3. 无凭据时进入 PROVISIONING。
4. 手机能搜到 AP SSID。
5. 手机连接 AP 后能打开 portal_url。
6. 提交正确 Wi-Fi 后设备进入 CONNECTING -> CONNECTED。
7. snapshot.sta_ip 有有效 IP。
8. 重启后能使用保存凭据自动连接。
9. reset_credentials 后重新进入配网。
10. 断开路由器后 snapshot 进入 DISCONNECTED。
```

建议 smoke marker：

```text
TEST_NETWORK_SERVICE_INIT: PASS
TEST_NETWORK_SERVICE_START: PASS
TEST_NETWORK_PROVISIONING: PASS ap=.. url=..
TEST_NETWORK_CONNECT: PASS ssid=.. ip=..
TEST_NETWORK_RESET_CREDENTIALS: PASS
TEST_NETWORK_SERVICE: PASS
```

## 13. 当前代码下的注意点

1. NetworkService 是 command queue + task 模型，public API 返回成功通常只代表命令投递成功，不代表 Wi-Fi 已连接成功。
2. `network_service_get_snapshot()` 返回内部静态 snapshot 指针，调用方应只读。
3. 配网 AP/Portal/DNS 是 NetworkService 私有 helper，不应被 App/UI 直接调用。
4. 网络断开后的重连策略需要结合当前代码实际行为和产品要求继续确认。
5. 如果 `network_service_init()` 中底层 Wi-Fi/NVS 初始化失败，会影响整个网络能力，应作为真实错误处理。
6. Wi-Fi event 和 network task 都会影响 snapshot，修改时要注意锁保护和通知顺序。
7. 凭据属于敏感信息，日志中不应打印 password。

## 14. 推荐后续补充

短期建议：

```text
1. 增加 NetworkService smoke 测试入口，覆盖无凭据配网、有凭据自动连接、reset credentials。
2. Info 页面展示 status、sta_ssid、sta_ip、ap_ssid、portal_url、reason。
3. 明确 Wi-Fi 断线后的自动重连策略和 UI 展示策略。
```

如果要进一步增强健壮性：

```text
1. 给 snapshot 改成拷贝式 get_snapshot(out)，避免外部持有内部指针。
2. 给 command queue 满、重复命令、配网/连接并发切换补充更明确的状态规则。
3. 增加 portal 提交参数长度和字符集的验收测试。
```
