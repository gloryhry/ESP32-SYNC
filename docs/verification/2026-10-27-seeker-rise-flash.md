# 2026-10-27 固件 1.1.5 编译、烧录与在线检查

## 编译与刷写

执行 `./scripts/build.sh` 成功，固定 ESP-IDF v5.5.5 镜像；20 个项目 ISR 函数直接引用、6 个 SDK 入口位置及 PPS/LED 单次寄存器写入检查均通过。应用为 948,480 字节，SHA-256 为 `1722787e1f0b54654d87a771c1f06fae145f0e1592a30e412cc9745e80cbc412`；ELF SHA-256 为 `35e7e806471d3f42aeb0343e25f00320175de28645325ea2bab29d262930b528`，与此前实现验证产物一致。

通过主机访问 `/dev/ttyACM0`，执行 `./scripts/flash.sh /dev/ttyACM0 flash` 成功。设备为 ESP32-C3 v0.4、4 MB Flash、USB Serial/JTAG，MAC 为 `9c:96:d5:b0:97:b8`。bootloader `0x0`、应用 `0x10000`、分区表 `0x8000` 三段全部通过写入哈希校验。

本轮擦除范围为 `0x00000000–0x00005fff`、`0x00010000–0x000f7fff`、`0x00008000–0x00008fff`，未覆盖 NVS 的 `0x9000–0xefff`。烧录前后实际 `/api/config` 完全一致：SSID 为 `ESP32_SYNC`、开放网络、蓝灯时长为 200 ms。

此前实现阶段只检查了普通沙箱中的设备节点；本次主机访问已确认设备存在并完成烧录。

## 启动与运行结果

| 检查 | 观察结果 |
|---|---|
| 运行版本 | 启动日志为 `App version: 1.1.5`，ELF 前缀 `35e7e8064` 匹配 |
| 初始化 | `settings_init`、`sync_output_start`、`network_start`、`web_server_start` 均为 `ESP_OK`；蓝灯加载 200 ms |
| 立即输出 | 首条健康日志 uptime=5008 ms，PPS=5，Seeker 完整发送=5 |
| 串口观察 | 16 份健康快照，从 uptime=5008 ms 至 80031 ms；末条 PPS=81、Seeker 完整发送=81、MID360 完整发送=79（该快照的 MID360 当前帧仍在途） |
| Seeker 软件延迟 | 16 份健康快照均为 13 µs，代表沿后计数采样到 FIFO 提交的程序记录，不能替代逻辑分析仪首位延迟 |
| Seeker 异常 | 丢弃、队列丢弃、TX 错误均为 0 |
| MID360 限制 | 首条 5 秒快照已累计丢弃 1 帧，至 80 秒快照及 HTTP 采样未增加；未定位具体丢弃时刻与原因，不能声称全局零丢弃 |
| 其他异常 | 定时器故障、全局 TX 错误、队列丢弃均为 0；最大定时器响应延迟记录为 4 µs |
| 校时 | 本轮未主动校时；generation=0、calibrations=0、time_pending=false |
| 真实 HTTP | 3 份快照的 PPS/Seeker/MID360 完整发送数分别为 65/65/64、67/67/66、69/69/68；Seeker enabled=true，115200 8N1、pins=[5] |
| 在线报文 | 3 份实际时间包的长度、0xAA 头、小端秒/纳秒、与对应 PPS 的时间关系及独立 zlib CRC32 均匹配；GPRMC XOR 校验通过 |
| 页面与设置 | 实际页面为 v1.1.5，包含“PPS 上升沿后立即发送”；Wi-Fi 和蓝灯配置与烧录前一致 |
| 串口释放 | monitor 通过 Ctrl+] 正常退出，退出码 0；随后 `fuser /dev/ttyACM0` 未发现占用者 |

## 验证边界

本轮完成编译、真实设备刷写、启动、基本 AP/HTTP 访问及发送端软件状态检查。未采集 PPS/GPIO5 的物理波形、每包首位延迟分布、完整时间包在高电平内结束的波形证据、30 分钟压力或 Seeker/MID360 接收端授时证据。这些项目保持 **NOT_RUN**，`dist/manifest.json` 的 `hardware_acceptance=NOT_RUN` 保留。

## 原始证据

- [构建与 IRAM 日志](../../build-host/seeker-rise-flash-build-20261027.log)
- [分段烧录日志](../../build-host/seeker-rise-flash-20261027.log)
- [原始串口日志](../../build-host/seeker-rise-boot-20261027.log)、[去色日志](../../build-host/seeker-rise-boot-20261027.clean.log)
- [烧录前配置](../../build-host/seeker-rise-flash-before-config-20261027.json)、[烧录前状态](../../build-host/seeker-rise-flash-before-status-20261027.json)
- [真实 HTTP、报文和校验结果](../../build-host/seeker-rise-live-20261027.json)、[烧录与运行汇总](../../build-host/seeker-rise-flash-summary-20261027.json)
- [固件清单](../../dist/manifest.json)、[实现与软件验证记录](2026-10-27-seeker-rise-isr.md)
