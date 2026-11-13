# 2026-10-26 双协议固件烧录与基本实机验证

用户指定端口 `/dev/ttyACM0`，使用 `./scripts/flash.sh /dev/ttyACM0 flash` 完成分段烧录，命令退出码为 0。初始隔离环境未映射设备节点；经设备访问权限后使用同一脚本与固定 ESP-IDF v5.5.5 镜像执行，没有改用合并镜像或擦除 NVS。

## 执行镜像

- 芯片识别：ESP32-C3 QFN32，revision v0.4，内置 4 MB Flash，USB Serial/JTAG。
- 应用版本：`esp32_sync` **1.1.0**；应用 945664 字节。
- 应用 SHA-256：`f0c358bc9b38e5a88b0656cb6cf652c5680ec3b66b1d497941f2d946bffba801`。
- 本地 ELF SHA-256：`d6c673e531a9c4ef7e4f1e14b8656c302acb6b526ea418493c72eac479e0f76e`，启动日志前缀 `d6c673e53` 匹配。
- 写入 bootloader `0x0`、分区表 `0x8000`、应用 `0x10000`，三段均报告 `Hash of data verified`。
- 实际擦除范围为 `0x0–0x5fff`、`0x8000–0x8fff`、`0x10000–0xf6fff`，不包含 NVS `0x9000–0xefff`；启动和 HTTP 均读回原蓝灯 **200 ms**。

## 启动与 HTTP 证据

通过 `./scripts/flash.sh /dev/ttyACM0 monitor` 读取启动和健康日志，随后以 Ctrl+] 正常退出并释放串口。

- `settings_init`、`sync_output_start`、`network_start`、`web_server_start` 均为 `ESP_OK`。
- AP `ESP32_SYNC` 启动，请求和读回功率均为 34 qdBm；日志记录客户端连接及 DHCP 分配 `192.168.0.100`。
- 直接访问真实开发板 `http://192.168.0.1/api/status` 成功，未使用预览服务器。
- 两次状态快照的 uptime 为 **50974 → 53010 ms**，PPS、MID360 完整发送、Seeker 完整发送计数均为 **51 → 53**。
- MID360 软件提交延迟 **20343 / 20348 µs**；Seeker 为 **100052 / 100053 µs**。两路独立 pins/baud 与计划匹配。
- 两次 HTTP 快照的 Seeker 24 字节头、秒/纳秒和独立 CRC32 校验通过，GPRMC 校验和及 CRLF 通过。
- 丢弃、队列丢弃、定时器故障和发送错误均为 **0**。日志累计 `max_alarm_late_us=5`，这是软件回调迟到统计。

原始证据：

- [烧录日志](../../build-host/flash-20261026-v1.1.0.log)
- [启动与约 50 秒健康日志](../../build-host/boot-20261026-v1.1.0.log)
- [真实 HTTP 快照 1](../../build-host/flash-20261026-status-1.json)
- [真实 HTTP 快照 2](../../build-host/flash-20261026-status-2.json)

## 尚未完成的硬件验收

以上完成了烧录、启动、基本 AP/DHCP/HTTP 及发送端软件运行验证。没有采集 GPIO 波形或接收端数据，不能据此确认 ≤1 µs 两路边沿差、真实 10–50 ms TX 首位窗口、30 分钟压力或 Seeker/MID360 同步成功。完整物理验收仍按 [ACCEPTANCE.md](../ACCEPTANCE.md) 执行，固件清单的整体 `hardware_acceptance: NOT_RUN` 保留。
