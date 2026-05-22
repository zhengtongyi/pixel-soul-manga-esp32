# SdService 模块说明

## 1. 模块定位

SdService 负责把板载 Micro SD 卡包装成一个稳定的 Service 状态能力。当前 v1 只在启动期同步挂载一次 SD 卡，给上层提供 `sd_service_snapshot_t`，用于 Info 页显示 `Ready / N/A / Error`。

SdService 负责：

- 按厂家 ESP32-S3-RLCD-4.2 示例使用 SDMMC 1-bit 初始化 SD 卡。
- 挂载 FAT 文件系统到 `/sdcard`。
- 记录 SD 卡是否可用、最近错误和容量。
- 在无卡或挂载失败时不阻塞主 App 启动。

SdService 不负责：

- 热插拔检测。
- 后台文件读写队列。
- SR 模型加载策略。
- 自动格式化用户 SD 卡。

## 2. 硬件与挂载参数

当前引脚来自厂家 `06_SD_Card` 示例：

| 信号 | GPIO |
| --- | --- |
| CLK | GPIO38 |
| CMD | GPIO21 |
| D0 | GPIO39 |
| width | 1-bit |

挂载策略：

```text
mount point: /sdcard
format_if_mount_failed: false
max_files: 5
```

`format_if_mount_failed=false` 是有意设计：固件不自动格式化用户卡，异常卡只进入 `Error` 状态。

## 3. 对外接口

### `sd_service_init()`

```c
esp_err_t sd_service_init(void);
```

初始化并尝试挂载 SD 卡。

重要逻辑：

```text
无卡或挂载失败不是致命错误。
```

也就是说：

```text
- 无卡：snapshot = NOT_FOUND / N/A，返回 ESP_OK。
- 挂载失败：snapshot = ERROR / Error，返回 ESP_OK。
- 挂载成功：snapshot = READY / Ready，返回 ESP_OK。
```

### `sd_service_get_snapshot()`

```c
void sd_service_get_snapshot(sd_service_snapshot_t *out);
```

读取当前 SD 状态快照。当前 v1 没有后台任务，snapshot 只会在 `sd_service_init()` 时更新。

### `sd_service_is_ready()`

```c
bool sd_service_is_ready(void);
```

快速判断 SD 卡是否已挂载可用。

## 4. App 使用方式

App 启动阶段调用：

```text
app_core_start()
  -> sd_service_init()
```

Info 页数据流：

```text
sd_service_get_snapshot()
  -> app_data_flow project_service_snapshots()
  -> app_info_model_t.sd_text
  -> Info: SD Card
```

当前不新增 `APP_EVENT_SD_UPDATED`，因为 v1 不做热插拔和后台轮询。

## 5. 后续 SR 模型放 SD 的边界

ESP-SR 支持从 SD 卡加载展开后的模型目录，但本模块本次不改 SR 加载策略。

后续如果启用 SD 模型，应使用类似目录：

```text
/sdcard/srmodels/wn9s_nihaoxiaozhi/_MODEL_INFO_
/sdcard/srmodels/wn9s_nihaoxiaozhi/wn9_data
/sdcard/srmodels/wn9s_nihaoxiaozhi/wn9_index
```

注意：SD 模式需要展开目录，不是 `srmodels.bin`。flash `model` 分区仍应保留为稳定回退路径。
