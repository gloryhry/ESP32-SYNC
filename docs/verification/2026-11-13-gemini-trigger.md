# Gemini 2L 10 Hz 同步触发验证（1.2.0）

日期：2026-11-13。目标板：ESP32-C3 SuperMini，4 MB Flash；固定 ESP-IDF v5.5.5。

> 2026-11-23 接线说明更新：项目默认改为 ESP32 稳压 3V3 接相机 1 脚 VCC、GPIO10 直接接 6 脚 VSYNC_IN、GND 接 8 脚，依据为用户提供的 V1.7（2024-03-16）规格书。详见 [当前同步说明](../GEMINI_2L_SYNC.md)。下文保留 2026-11-13 的原方案及验证结果；当时未连接相机验证，旧记录不代表本次网页已烧录或 3.3V 接法已通过实测。

## 输出与接线

- GPIO10 固定启用，空闲为低；每个 PPS 周期在计划起点的 0、100、200…900 ms 输出上升沿，目标高电平 1,000 µs。
- GPIO4、GPIO6、GPIO10 的整秒上升沿由一次 `W1TS 0x450` 产生。PPS 在计划沿后 100 ms 用 `W1TC 0x50` 拉低；Gemini 各脉冲在拉高后读取实际计数，再于该计数 +1,000 µs 使用 `W1TC 0x400` 拉低。
- 同一个 1 MHz GPTimer 选择 PPS、Gemini 和蓝灯的最早截止时间；相机独立事件不推进主状态机。后续上升沿始终使用本秒计划起点，避免逐次相加导致漂移。
- 原计划接线（已由上述 3.3V 默认接法替代）：GPIO10 经 3.3V → 1.8V 电平适配接相机 8-pin 的 **6 脚 VSYNC_IN**，GND 接 **8 脚**，相机使用 USB 独立供电。相机同步口默认 1.8V，1 脚 VCC 作为 I/O 电平参考，7 脚时间戳清零输入不接。实际编号按 V1.7 图 4-14-4 的观察方向核对。

接口与脉宽依据 [Gemini 2L 官方规格书](https://www.orbbec.com/wp-content/uploads/2023/04/ORBBEC_Datasheet_Gemini-2-L.pdf)。相机按 [官方同步示例](https://github.com/orbbec/Multi-Device-Synchronization-Example/blob/v2-main/docs/Gemini2Series.md) 设置 `OB_MULTI_DEVICE_SYNC_MODE_HARDWARE_TRIGGERING`、`framesPerTrigger=1`、`trigger2ImageDelayUs=0`，`triggerOutEnable=false`；深度及启用的彩色流采用支持的 30 fps 档位，验收外部 10 Hz 对应实际约 10 fps。触发信号本身不携带 UTC。

## 校时与异常语义

接受校时请求后取消剩余相机上升沿，保留已经拉高的完整脉冲；等待 PPS/Gemini 均低、已启用 UART 报文完成或丢弃且硬件空闲后，停发至少 10 秒，于新 UTC 整秒统一恢复。触发计数累计，恢复时槽位回到 0，所属 PPS 序号与时间版本更新。

若校时期间最后一个高脉冲是唯一未完成的输出，其下降沿通过内部控制事件唤醒发送任务检查校时屏障。该事件不提交 UART，不满足报文完成屏障，也不增加 UART 队列丢弃统计；队列满时已有事件保证唤醒。日期越界导致校时失败后，放弃本秒剩余槽位，从原时基下一次 PPS 恢复。

PPS 与 Gemini 截止时间在任何 GPIO 写入前检查，迟到超过 5 ms、计数读取失败、重排失败或原 UART 超时都会使三路输出变低并停止引擎。延迟事件不集中补发。1 ms 是目标脉宽，软件仿真与 1 µs 计数分辨率不能证明物理脉宽或抖动。

## 已执行检查

| 命令或检查 | 结果 |
|---|---|
| `./scripts/test.sh` | PASS；ASan/UBSan，Seeker 时间包关闭/启用各验证 10,000 个输出周期和 100,000 个相机脉冲 |
| 初始化与时序 | PASS；预置低电平、首沿同次写入、每周期恰好 10 个上升沿、实际计数后 1 ms 下降、无累积偏移、PPS/相机/LED 重合 |
| 校时与故障注入 | PASS；多个高/低电平槽位、当前脉冲完整、取消后续触发、空/满队列休眠唤醒、静默与版本恢复、越界回退、5 ms 边界、逾期上周期事件、沿后读取和重排失败 |
| 原功能回归 | PASS；立即启动、双 UART 协议/窗口/FIFO/旧帧/超时、PPS-only、时间/日期/CRC、LED 设置、NVS、Wi-Fi 和固件打包 |
| `./scripts/test-http.sh` | PASS；新增 Gemini 全部状态字段、保留原 PPS/UART 格式及设置/校时验证 |
| 浏览器模拟 API 预览 | PASS；三路首页、Gemini 计数/槽位与脉宽、接线及相机配置说明可见；不验证真实硬件或网络 |
| `./scripts/build.sh` | PASS；版本 1.2.0；20 个项目 ISR 函数、5 个 SDK 入口、PPS/Gemini/LED 单次 store 及 UART idle 预置检查通过 |
| 固件一致性 | PASS；manifest 全部 SHA-256、build/dist 应用、合并镜像分段字节和 IRAM/cache-safe 配置一致 |

日志位于 `build-host/gemini-v1.2.0-tests.log`、`build-host/gemini-v1.2.0-http-tests.log`、`build-host/gemini-v1.2.0-build.log`，产物复核结果为 `build-host/gemini-v1.2.0-artifacts.json`。这些文件是本地生成产物。反汇编记录随固件打包为 `dist/pps-disassembly.txt`。检查覆盖项目 ISR 的直接引用闭包；SDK 内部的间接分派与异常断言路径仍遵循固定 SDK 的契约。

## 固件产物

| 文件 | 烧录偏移 | 字节数 | SHA-256 |
|---|---|---|---|
| `dist/esp32_sync.bin` | `0x10000` | 952,000 | `e294e14d6e6136788fc3be8467a82f370ffead09d7dae82bde9faaaaf440ef05` |
| `dist/esp32-sync-merged.bin` | `0x0` | 1,017,536 | `8f6cfa82b74f2a7b97af153cd526187b665ea4769d5606d1ab2cc6d657978917` |

完整分段偏移和摘要见 `dist/manifest.json`。优先使用工程分段烧录脚本保留 NVS；合并镜像会覆盖 NVS。当前 `CONFIG_SYNC_SEEKER_TIME_PACKET=y`，蓝灯默认时长和 Wi-Fi 存储格式不变。

## USB 烧录与设备 Web 验证

用户报告设备首页未更新后，直接读取 `http://192.168.0.1/` 连续两次均为 v1.1.6 双路页面，`/api/status` 均无 `gemini_trigger`。先前新版仅在本地完成构建，尚未写入开发板。

现已执行 `./scripts/flash.sh /dev/ttyACM0 flash`。检测芯片为 ESP32-C3 QFN32 revision v0.4、4 MB Flash；bootloader、应用和分区表写入均显示 `Hash of data verified`，最后自动复位。擦写范围为 `0x00000000–0x00005fff`、`0x00010000–0x000f8fff`、`0x00008000–0x00008fff`，没有擦写 NVS。刷写后的 build 应用摘要仍与上表固件一致。

| 板端检查 | 实测结果 |
|---|---|
| 配置保留 | 烧录前后 SSID=`ESP32_SYNC`，`password_set=false`，蓝灯 `led_duration_ms=200`，AP 不处于应用中 |
| 实际页面与 JS | 设备响应分别与 `main/web/index.html`、`main/web/app.js` 逐字节一致；首页包含三路输出、Gemini 2L 及 v1.2.0 |
| 真实浏览器 | 已打开 `http://192.168.0.1/`，显示在线、GPIO10、10 Hz、1 ms 以及递增触发计数；[页面截图](2026-11-13-gemini-device-web.jpg) |
| 连续状态采样 | 11 份 HTTP 快照，设备 uptime 从 96,792 ms 至 117,374 ms，跨度 20,582 ms |
| Gemini | `count` 从 968 至 1174，增加 206，软件计数平均约 10.01 Hz；每份快照的 PPS 序号与 0–9 槽位对应关系正确 |
| 原两路输出 | PPS 序号、MID360 与 Seeker 完整发送计数均从 97 至 118，UART 参数保持 9600 与 115200，Seeker 时间包启用 |
| 异常计数 | 每份快照的 dropped、queue_drops、timer_faults、tx_errors 均为 0；最长定时器响应延迟 6 µs |

刷写日志为 `build-host/gemini-v1.2.0-flash.log`。设备返回的首页、JS、配置、11 份状态快照和 `summary.json` 保存于 `build-host/gemini-v1.2.0-device/`。本次没有执行网页校时或保存 Wi-Fi/LED 设置；配置保留结论来自烧录前后回读。

## 物理波形与相机待验：NOT_RUN

已完成 USB 烧录、设备端 HTTP 和真实浏览器验证；尚未采集物理波形、未连接 Gemini 2L 接收验证。`dist/manifest.json` 的 `hardware_acceptance` 保持 `NOT_RUN`。

后续按当前 3.3V 直接触发接法检查 VCC 电压与纹波，在开发板 GPIO4/6/10 及相机 6、8 脚处测量 VSYNC_IN 电平、边沿速度、首沿差、周期、脉宽与抖动；在正常及网页访问、Wi-Fi/LED 设置保存负载下连续采集至少 30 分钟。记录相机型号/固件、接线与电平、实际帧数和帧间隔，覆盖校时取消剩余槽位、当前脉冲完整、至少 10 秒停止采集和整秒恢复。波形与相机实测结果应另行追加，不以软件发送计数替代。
