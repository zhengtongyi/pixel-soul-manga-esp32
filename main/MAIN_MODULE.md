# Main 模块说明

## 模块定位

`main` 是 ESP-IDF 应用入口。它只负责选择启动正常应用还是测试入口，不承载产品业务。

## 文件边界

```text
main/app_main.c
main/CMakeLists.txt
main/idf_component.yml
```

## 启动语义

正常固件：

```text
app_main()
  -> app_application_start()
```

测试固件：

```text
app_main()
  -> 根据测试宏选择 components/test 或模块测试入口
  -> 测试完成后返回或保持 monitor 可观测状态
```

## 边界

`main` 不负责：

- 页面、按键或 Footer 业务。
- WebSocket 协议解析。
- 音频资源管理。
- Wi-Fi、传感器、时间、SD 等 Service 细节。

这些职责分别由 `AppApplication` 和 `Service` 模块承担。

