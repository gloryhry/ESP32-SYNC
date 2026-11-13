# 2026-10-27 固件 1.1.2：Seeker 默认仅 PPS，编译与烧录验证

执行 `./scripts/build.sh` 重新构建，再执行 `./scripts/flash.sh /dev/ttyACM0 flash` 分段烧录；两个命令均退出为 0。通过固定 ESP-IDF v5.5.5 镜像完成，IRAM、PPS/LED 单次寄存器写入与固件包摘要检查通过。

## 固件与烧录

- 实际构建配置：`SYNC_SEEKER_TIME_PACKET=false`，Seeker 默认仅输出 GPIO4 PPS，GPIO5 不发送时间包；MID360 继续使用 GPIO6 PPS 和 GPIO7 GPRMC。
- 应用 947,840 字节，SHA-256：`f1426bb00b0d1c3953c7807884ba61d8f42355fd63f462d1d66ac8ebd4f28399`。
- ELF SHA-256：`bcdb4cb8b38e25d05101fb9b130cfff09bc499cef3be08424cf876bcc45c0ff1`。
- 设备：ESP32-C3 QFN32 revision v0.4，4 MB Flash，USB Serial/JTAG，串口 `/dev/ttyACM0`。
- bootloader `0x0`、应用 `0x10000`、分区表 `0x8000` 三段均报告 `Hash of data verified`。
- 擦除范围为 `0x00000000–0x00005fff`、`0x00010000–0x000f7fff`、`0x00008000–0x00008fff`，未涉及 NVS `0x9000–0xefff`。

## 重启和串口检查

使用项目 monitor 命令读取重启日志，随后通过 Ctrl+] 正常退出，退出码为 0，串口已释放。

| 检查 | 实际证据 |
|---|---|
| 运行版本 | `App version: 1.1.2`，ELF SHA 前缀 `bcdb4cb8b` 与本次构建一致 |
| 设置和输出启动 | `settings_init: ESP_OK; LED=200 ms`，`sync_output_start: ESP_OK` |
| AP 和 HTTP 启动 | `network_start: ESP_OK`、`web_server_start: ESP_OK`；AP 名称 ESP32_SYNC，IP 192.168.0.1，请求/读回功率均为 34 qdBm |
| 启动等待 | uptime 5008 ms 时 PPS/MID360/Seeker 计数均为 0；uptime 10009 ms 时 PPS 序号为 1 |
| 运行计数 | uptime 30013 ms 时 PPS 为 21，MID360 完整发送为 20，Seeker 发送和报文序号均为 0 |
| 发送延迟 | 末次 MID360 软件提交延迟 20199 µs；不能代替引脚起始位测量 |
| 异常 | 所有采集的健康日志中，Seeker 发送/丢弃/队列丢弃/错误均为 0，全局丢弃、队列丢弃、定时器故障、TX 错误均为 0 |

保留 NVS 分区，启动加载的蓝灯时长为 200 ms。未修改 Wi-Fi、蓝灯或校准时间。

## 证据与边界

- [重新编译日志](../../build-host/pps-only-rebuild-20261027.log)
- [分段烧录日志](../../build-host/flash-20261027-v1.1.2.log)
- [原始串口日志](../../build-host/boot-20261027-v1.1.2.log)
- [去除终端颜色的串口日志](../../build-host/boot-20261027-v1.1.2.clean.log)
- [结构化结果与健康计数](../../build-host/pps-only-flash-verification-20261027.json)

本次完成编译、烧录和串口软件状态检查。主机到 192.168.0.1 的路由经 Mihomo，直接 HTTP 请求超时，未修改主机网络，未验证真实网页或 DHCP 客户端连接。未采集 GPIO5 静默、双路 PPS/LED 的物理波形，未做长期压力或 Seeker/MID360 接收端验收；`hardware_acceptance: NOT_RUN` 保持。
