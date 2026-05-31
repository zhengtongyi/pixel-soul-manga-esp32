# Display 模块说明

## 1. 模块定位

`display` 组件负责 RLCD 屏幕驱动和 LVGL 端口适配：

- `display_bsp.cpp` / `display_bsp.h`：RLCD SPI 初始化、复位、寄存器初始化、1bit 帧缓冲和整屏发送。
- `src/display_service.cpp`：DisplayService 对外初始化入口和 LVGL flush callback。
- `lvgl_bsp.cpp` / `lvgl_bsp.h`：LVGL tick、LVGL task、渲染 buffer 和 LVGL 锁。
- `include/display_service.h` / `include/display_config.h`：对外服务 API 和屏幕配置。

页面和业务层不得直接访问底层 RLCD/SPI 对象，只通过 UI/PageManager/DisplayService 路径刷新。

## 2. 刷新链路

当前刷新链路：

```text
LVGL render buffer
  -> display_lvgl_flush_cb()
  -> RLCD_SetPixel()
  -> lv_display_flush_is_last() ? RLCD_Display()
  -> esp_lcd_panel_io_tx_color()
  -> SPI DMA
```

LVGL render buffer 使用 PSRAM，承担 16bit LVGL 渲染中间结果；RLCD 自身 `DispBuffer` 是 400x300 的 1bit 发送缓冲，大小约 15000 bytes。

LVGL partial render 可能把同一帧拆成多个 flush chunk。`display_lvgl_flush_cb()` 只负责把每个 chunk 写进 1bit `DispBuffer`；只有 `lv_display_flush_is_last(display)` 为 true 时才允许调用一次 `RLCD_Display()` 做整屏发送，避免单帧多次 SPI 整屏传输造成页面切换卡顿和拖屏。

## 3. RLCD DMA Buffer 规则

`RLCD_Display()` 会把 `DispBuffer` 直接传给：

```c
esp_lcd_panel_io_tx_color(io_handle, -1, Data, len)
```

因此 `DispBuffer` 必须使用内部 DMA-capable 内存：

```c
heap_caps_malloc(DisplayLen, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)
```

不要把该发送缓冲放在 PSRAM。PSRAM 指针交给 SPI LCD 发送时，SPI driver 可能会在每次刷屏时临时申请内部 DMA bounce buffer。AI/SR/Wi-Fi 并发时内部内存紧张，临时申请可能失败并触发 panic。

`spi_bus_config_t.max_transfer_sz` 应按真实发送大小配置为 `DisplayLen`，也就是 `width * height / 8`，不要用 16bit LVGL buffer 大小或像素总数。

## 4. 已记录问题：刷屏 DMA 临时缓冲失败

### 现象

在音频流上传场景中，设备在第二轮语音上传期间崩溃重启。

关键日志：

```text
E spi_master: setup_dma_priv_buffer(...): Failed to allocate priv TX buffer
E lcd_panel.io.spi: panel_io_spi_tx_color(...): spi transmit (queue) color failed
ESP_ERROR_CHECK failed: ESP_ERR_NO_MEM
DisplayPort::RLCD_Sendbuffera()
display_lvgl_flush_cb()
Lvgl_port_task()
```

崩溃发生时，音频上传、SR 和 Wi-Fi 正在同时工作。

### 根因

旧实现将 RLCD 1bit 发送缓冲 `DispBuffer` 分配在 PSRAM：

```c
heap_caps_malloc(DisplayLen, MALLOC_CAP_SPIRAM)
```

随后 `esp_lcd_panel_io_tx_color()` 发送 PSRAM buffer 时，SPI driver 需要临时申请内部 DMA bounce buffer。高负载时内部 DMA 内存不足，`esp_lcd_panel_io_tx_color()` 返回 `ESP_ERR_NO_MEM`，而 `RLCD_Sendbuffera()` 使用 `ESP_ERROR_CHECK()`，导致立即 abort。

### 修复措施

当前修复：

- `DispBuffer` 改为 `MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL`，保证直接 DMA 发送。
- `max_transfer_sz` 从像素总数收紧到实际 1bit 发送长度 `DisplayLen`。

这样刷屏路径不再依赖运行时临时 DMA buffer，AI/SR/Wi-Fi 内存高峰期也不应因该路径 panic。

## 5. 后续维护规则

- RLCD 发送给 `esp_lcd_panel_io_tx_color()` 的 buffer 必须是 DMA-capable 内部内存。
- LVGL render buffer 可以继续放 PSRAM，因为 flush callback 会转换到 RLCD 1bit `DispBuffer` 后再发送。
- LVGL partial render 的非最后 flush chunk 不得调用 `RLCD_Display()`；整屏发送必须收口到 `lv_display_flush_is_last(display)`。
- 显示发送失败不能轻易用 `ESP_ERROR_CHECK()` 扩散到业务场景；如后续仍遇到显示 no-mem，应优先降级为日志和跳帧，而不是让 AI 会话导致整机重启。
- 修改 LVGL buffer、RLCD buffer、SPI queue depth 或显示刷新频率后，必须复测 AI/SR/Wi-Fi 并发场景。

## 6. 验证场景

基础验证：

```powershell
python -m unittest discover -s tools\host_tests -v
. 'C:\Espressif\tools\Microsoft.v5.5.3.PowerShell_profile.ps1'; idf.py build
```

实机回归：

- 上电进入 Home，页面正常刷新。
- BOOT 长按激活 AI，唤醒后完成 greeting。
- 说“讲个笑话吧，用5句话”，观察语音上传、回复播放和页面刷新。
- 复测过程中不应出现：

```text
Failed to allocate priv TX buffer
panel_io_spi_tx_color ... failed
DisplayPort::RLCD_Sendbuffera
ESP_ERR_NO_MEM
```

