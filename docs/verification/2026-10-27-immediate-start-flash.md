# 2026-10-27 固件 1.1.3：取消上电等待、编译烧录与实机检查

## 行为与软件验证

- 取消上电后的 10 秒等待；GPIO/UART、发送任务与同步定时器初始化完成后，在定时器的第一个 1 µs 计数点安排首个 PPS，不等待 Wi-Fi 或网页连接。使用正数报警值避免计数 0 的比较触发被错过；它不是上电至物理引脚的实测时延。
- 两路 PPS 继续共用时基，周期 1 秒、高电平约 100 ms；MID360 GPRMC 继续在实际上升沿后目标 20 ms 提交。
- Seeker 时间包仍默认关闭，第一路只输出 GPIO4 PPS；可选时间包启用后仍在下降沿后发送。
- `SYNC_CALIBRATION_WAIT_US` 保持 10,000,000，仅用于校时：完整结束当前输出，再停发至少 10 秒，于新 UTC 整秒恢复。
- 网页不再显示 10 秒启动等待；保留校时停发倒计时，版本为 1.1.3。
- `./scripts/test.sh` 与 `./scripts/test-http.sh` 均通过：默认仅 PPS/启用时间包两种配置、首次计数点 PPS/首帧数据、10,000 周期、FIFO/旧帧/队列、LED、故障及校时至少 10 秒的回归通过；网页初始化状态与校时倒计时检查通过。

## 构建与分段烧录

固定 ESP-IDF v5.5.5 镜像执行 `./scripts/build.sh` 成功，IRAM 和 PPS/LED 单次 GPIO store 检查通过。实际配置 `SYNC_SEEKER_TIME_PACKET=false`；build/dist 应用相同，manifest 的镜像摘要逐项匹配。

| 产物 | 字节数 / SHA-256 |
|---|---|
| esp32_sync.bin | 947,888 字节；`4061272c2f4f89c4adec5397b16cd79736c5f1b2858474308aa464d873c9fd00` |
| esp32_sync.elf | `04640eaab44eade51096e4fb367b64757c4aea0880feaa8a3665172a332759bf` |

开发板重新连接后执行 `./scripts/flash.sh /dev/ttyACM0 flash`，退出为 0。设备为 ESP32-C3 QFN32 revision v0.4，MAC `9c:96:d5:b0:97:b8`；bootloader、应用和分区表三段均通过 `Hash of data verified`。分段写入未涉及 NVS，蓝灯仍加载 200 ms，AP 配置保持 ESP32_SYNC、开放网络。

通过 monitor 命令读取重启日志，随后 Ctrl+] 正常退出，串口已释放。

## 实机软件状态

| 检查 | 观察结果 |
|---|---|
| 版本与启动 | `App version: 1.1.3`，ELF 前缀 `04640eaab` 与构建一致；设置、同步输出、AP/HTTP 启动均为 ESP_OK |
| 取消上电等待 | 首条健康日志 uptime=5008 ms 时 PPS=5、MID360 完整发送=5，已开始连续输出，wait_reason=0；旧版本此时仍为 0 |
| 连续运行 | uptime=40019 ms 时 PPS=41、MID360 完整发送=40，Seeker 发送/序号仍为 0；所有健康日志异常计数均为 0 |
| 实际 HTTP | 直接读取设备 `/api/status`、`/api/config` 与 `/` 成功；uptime=92091 ms，PPS=93、MID360 完整发送=92，running=true、wait_reason=none；校时次数为 0 |
| Seeker 默认状态 | enabled=false，时间包为空，序号/发送/丢弃/队列丢弃/发送异常均为 0 |
| 数据与页面 | GPRMC XOR 校验通过，提交报文 UTC 对应当前 PPS；实际页面包含 v1.1.3 和“上电初始化完成后立即输出 PPS” |
| 配置与异常 | 蓝灯 200 ms，SSID ESP32_SYNC，无密码；HTTP 全局丢弃、队列丢弃、定时器故障、TX 错误均为 0 |

MID360 完整发送计数可暂时落后 PPS 一个周期，因为快照可能处于该周期的发送过程中。本次未通过 HTTP 修改配置或校准时间；校时等待保持不变由源码和主机回归确认，未在本轮重新执行实机校时。

## 证据与边界

- [主机回归](../../build-host/immediate-start-tests-20261027.log)、[HTTP 回归](../../build-host/immediate-start-http-tests-20261027.log)
- [构建日志](../../build-host/immediate-start-build-20261027.log)、[烧录日志](../../build-host/flash-20261027-v1.1.3.log)
- [原始启动日志](../../build-host/boot-20261027-v1.1.3.log)、[去除终端颜色的日志](../../build-host/boot-20261027-v1.1.3.clean.log)
- [结构化结果及 HTTP 快照](../../build-host/immediate-start-live-20261027.json)

原 1.1.2 固件包、ELF 和配置保存在 `dist/baseline-v1.1.2-before-immediate-start-20261027/`。

本轮通过 USB 复位检查启动及软件状态；未测量真实断电再上电至第一物理边沿的时延、PPS/TX/LED 波形、长期压力或接收端同步。固件包的 `hardware_acceptance: NOT_RUN` 保持。
