set(SERVICE_REQUIRES
        bsp
        esp_common
        esp_event
        esp_http_server
        esp_netif
        esp_timer
        esp_wifi
        espressif__button
        json
        log
        lwip
        nvs_flash
        freertos
        tcp_transport
        espressif__esp-sr
)

idf_component_register(
    SRCS
        "src/button_service.c"
        "src/network_service.c"
        "src/network_types.c"
        "src/sensor_service.c"
        "src/sensor_types.c"
        "src/time_service.c"
        "src/time_types.c"
        "src/audio_service.c"
        "src/ai_service.c"
        "src/sr_service.c"
        "src/cloud_protocol.c"
        "src/cloud_transport.c"
        "src/ws_client.c"
        "src/network/network_storage.c"
        "src/network/network_dns.c"
        "src/network/network_portal.c"
        "src/network/network_portal_page.c"
    INCLUDE_DIRS
        "include"
        "src/network"
    REQUIRES
        ${SERVICE_REQUIRES}
)

# 第二阶段普通固件默认接入 ESP-SR 后端，旧 CMakeCache 不再影响 SR 主链路。
target_compile_definitions(${COMPONENT_LIB} PRIVATE SR_SERVICE_ESP_SR_ENABLED=1)
