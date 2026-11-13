# 2026-10-27 固件 1.1.4：恢复 Seeker 时间包发布

## 改动与软件验证

- `CONFIG_SYNC_SEEKER_TIME_PACKET=y`：当前 sdkconfig、sdkconfig.defaults 和 Kconfig 默认值均恢复启用。GPIO4 输出 PPS，GPIO5 使用 UART0、115200 8N1，在 PPS 下降沿后发送原 24 字节小端时间包，协议和 CRC 不变。
- 上电初始化完成后立即启动输出，`SYNC_BOOT_ALARM_US=1` 保持；网页校时后的至少 10 秒停发、MID360 沿后目标 20 ms 的 GPRMC、Wi-Fi 和蓝灯设置保持原有逻辑。
- 网页说明、接线提示与版本同步更新为 1.1.4，仍支持将编译选项关闭后仅输出 PPS。
- `./scripts/test.sh`、`./scripts/test-http.sh` 均通过，覆盖启用/关闭两种配置、Seeker 固定样本和 CRC、10,000 周期、立即启动、双 UART/FIFO/窗口/旧帧/校时屏障、LED、HTTP 和页面状态。

## 构建与烧录

固定 ESP-IDF v5.5.5 镜像构建、IRAM/PPS/LED 单次 GPIO store 检查和固件包摘要检查通过。实际 `dist/sdkconfig.json` 中 `SYNC_SEEKER_TIME_PACKET=true`。

| 产物 | 结果 |
|---|---|
| 应用字节数 | 947,888 |
| 应用 SHA-256 | `9085949077efe0a39f205e533c7bf2e270d21f1ce8eafe672c3019f904f0d149` |
| ELF SHA-256 | `a161349ab034cf847a764000d2e79e2e84cecde2a4c20485a4b7c605493e8e1f` |

执行 `./scripts/flash.sh /dev/ttyACM0 flash` 成功，bootloader、应用、分区表三段均通过哈希校验；设备 MAC 为 `9c:96:d5:b0:97:b8`。NVS 未擦除，烧录前后的 SSID、密码是否已设置和蓝灯时长回读一致（ESP32_SYNC、开放网络、200 ms）。原 1.1.3 完整固件包、ELF、配置保存在 `dist/baseline-v1.1.3-before-seeker-restore-20261027/`。

## 实机发送端检查

| 检查 | 实际观察 |
|---|---|
| 启动版本 | App version=1.1.4，ELF 前缀 a161349ab 匹配；设置、同步输出、AP 和 HTTP 启动均为 ESP_OK |
| 立即启动 | 首条健康日志 uptime=5008 ms，PPS=5、Seeker 完整发送=5，无 10 秒启动等待 |
| Seeker 运行计数 | uptime=70021 ms 时 PPS=71，Seeker 完整发送=70；Seeker 丢弃、队列丢弃、TX 错误全程为 0 |
| 发送时序的软件记录 | 末条日志 Seeker 提交延迟 100050 µs、MID360 20344 µs；不能代替物理首位测量 |
| 真实 HTTP | 三份快照的 PPS/MID360/Seeker 完整发送计数依次为 120/119/120, 124/123/124, 126/125/126；Seeker enabled=true、115200、pins=[5]，计数持续增长 |
| 时间包校验 | 3 份实际在线 24 字节包的 0xAA 头、秒/纳秒、小端编码及独立 zlib CRC32 全部匹配；报文序号/时间与对应 PPS 一致 |
| MID360 与页面 | GPRMC XOR 校验通过，实际首页包含 v1.1.4 与 Seeker PPS + 时间包说明 |
| 计数限制 | MID360 在首条约 5 秒日志中已累计丢弃 1 帧，后续约 70 秒串口观测及 HTTP 采样中未增加。烧录前的 1.1.3 也记录 MID360 dropped=1；未定位本轮丢弃的具体时刻/原因，不声称“全局零丢弃” |
| 其他异常 | 全局定时器故障、TX 错误、队列丢弃均为 0；没有修改校准时间，校时次数保持 0 |

本轮通过 monitor 读取重启日志后已正常退出，串口释放。未变更 UART 协议或放宽过期帧/发送窗口保护，也未另外调整 MID360 的启动调度。

## 原始证据与边界

- [主机回归](../../build-host/seeker-restore-tests-20261027.log)、[HTTP 回归](../../build-host/seeker-restore-http-tests-20261027.log)
- [构建日志](../../build-host/seeker-restore-build-20261027.log)、[烧录日志](../../build-host/flash-20261027-v1.1.4.log)
- [原始串口日志](../../build-host/boot-20261027-v1.1.4.log)、[去色日志](../../build-host/boot-20261027-v1.1.4.clean.log)
- [在线包、状态与校验结果](../../build-host/seeker-restore-live-20261027.json)
- [烧录前状态](../../build-host/seeker-restore-before-status-20261027.json)、[烧录前配置](../../build-host/seeker-restore-before-config-20261027.json)

验证覆盖发送端软件状态与报文内容；未采集 GPIO5 或 PPS 的物理波形、长期压力数据或 Seeker 接收端锁定/UTC 采用证据。`hardware_acceptance: NOT_RUN` 保持。
