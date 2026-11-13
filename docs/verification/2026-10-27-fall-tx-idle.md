# 2026-10-27 固件 1.1.6：恢复 1.1.4 发送方案与 TX 初始化修复

## 回退与修复

以已保存的 1.1.4 源码快照恢复运行逻辑：Seeker 在 `SYNC_FALL` 下降沿后入队，由原双通道队列和发送任务提交；正常沿后约 100 ms，提交上限 429,900 µs。MID360 保持沿后目标 20 ms、原 10,000–49,900 µs 提交窗口。1.1.5 的 Seeker ISR 编码/提交、任务通知及整包在高电平内的截止保护已撤销，状态报文缓存和校时屏障恢复原实现。

`main/sync_output.c` 相对 1.1.4 的生产代码差分仅为统一 `TX_MASK = BIT(5) | BIT(7)`，在 TX `gpio_config()` 前增加说明和预置：

```c
pins.pin_bit_mask = TX_MASK;
REG_WRITE(GPIO_OUT_W1TS_REG, TX_MASK);
ESP_RETURN_ON_ERROR(gpio_config(&pins), "sync", "TX GPIO");
```

这使 GPIO5/7 在输出使能前锁存为 UART 空闲高电平，跨过两次 UART 初始化直至信号接管；关闭 Seeker 时间包时也执行。24 字节包、小端/CRC、115200/9600 8N1、引脚、立即启动、LED、校时至少 10 秒停发及 HTTP/NVS 格式保持。

页面和 Kconfig 帮助已恢复下降沿发送说明，发布版本为 **1.1.6**。`main/sync_core.c`、`main/sync_core.h`、Kconfig 及输出测试 SDK 头与原 1.1.4 快照一致；sdkconfig、sdkconfig.defaults 与回退前一致。既有独立历史验证文件未改写。

## 回退前归档

- 原 1.1.5 清单内所有镜像摘要核对通过，完整包、ELF、配置和工程描述保存在 [1.1.5 基线](../../dist/baseline-v1.1.5-before-fall-tx-idle-20261027/manifest.json)。
- 修改前全部源码、测试、脚本和文档保存在 [1.1.5 源码快照](../../build-host/fall-tx-idle-source-before-20261027.tar.gz)。
- 原 1.1.4 基线与源码快照继续保留；可核对 [输出模块相对 1.1.4 的差分](../../build-host/fall-tx-idle-vs-1.1.4-20261027.diff)。

## 软件与二进制检查

| 检查 | 结果 |
|---|---|
| 主机回归 | `./scripts/test.sh` 通过，ASan/UBSan；Seeker 启用/关闭两种配置，原核心 10,000 周期、协议固定样本/独立 CRC、发送窗口、旧帧、双 UART、超时、校时屏障及 LED |
| 初始化高电平 | 两种配置均通过：替身初始 TX 锁存值为 0，在输出使能、两个 UART 的安装/参数设置/RX 中断关闭及信号接管时确认两根线已预置高电平 |
| 初始化失败 | UART0/1 的安装、参数设置、关闭 RX 中断共六种失败场景均保持 TX GPIO 高电平，未启动定时器或发送字节 |
| 发送顺序 | 上升沿和沿后 20 ms 均不写 Seeker UART，下降沿后按原窗口提交；关闭配置不发送 UART0 时间包 |
| HTTP 与页面 | `./scripts/test-http.sh` 和页面回归通过，接口字段、独立计数、配置保存及校时行为保留 |
| 构建 | `./scripts/build.sh` 通过，固定 ESP-IDF v5.5.5 镜像、版本 1.1.6，编译配置 `SYNC_SEEKER_TIME_PACKET=true` |
| IRAM | 保留通用检查，调整为回退后的调用链；15 个项目 ISR 函数直接代码/数据引用及 5 个 SDK 入口位置检查通过，PPS/LED 单次 store 检查通过 |
| TX 反汇编顺序 | 自动核查 `0xA0` 至 GPIO_OUT_W1TS `0x60004008` 的 32 位写入，发生在第二个 GPIO 配置调用之前；报告随固件包保存 |

本次 ELF 的关键指令为 `0x420096e0: li a4,160`、`0x420096ea: lui a5,0x60004`、`0x420096ee: sw a4,8(a5)`，随后 `0x420096f2` 调用 TX `gpio_config()`。这些地址仅用于本次摘要对应的 ELF。

通用 IRAM 检查递归覆盖项目 ISR 的直接引用，检查 SDK 入口位于 IRAM/ROM；SDK 内部间接分派及异常断言路径继续依赖固定 SDK 契约，不视为全部异常路径的 cache-off 验证。

## 构建产物与真实烧录

| 产物 | 结果 |
|---|---|
| 应用字节数 | 947,904 |
| 应用 SHA-256 | `8ea619df2229325c7e324442390fed5dc30e50c35091c6ff6fdd32a1f9382603` |
| ELF SHA-256 | `342325bb0d32a01a1566bd92b59b9ccd339d6165a2adb740db7d0ad0a344e299` |
| 固件包 | [dist/manifest.json](../../dist/manifest.json)，各镜像摘要已核对 |

用户重新连接 USB 后，通过主机执行 `./scripts/flash.sh /dev/ttyACM0 flash` 成功。设备为 ESP32-C3 v0.4、4 MB Flash，MAC `9c:96:d5:b0:97:b8`。bootloader `0x0`、应用 `0x10000`、分区表 `0x8000` 三段均通过写入哈希校验；擦除区间未覆盖 NVS `0x9000–0xefff`。

## 启动与在线结果

| 检查 | 实际观察 |
|---|---|
| 启动版本 | App version=1.1.6、ELF 前缀 `342325bb0` 与本次构建匹配 |
| 初始化 | settings、同步输出、AP 与 HTTP 初始化均为 ESP_OK，蓝灯加载 200 ms |
| 原设置保留 | 刷写前后 `/api/config` 完全一致：SSID=ESP32_SYNC、开放网络、LED=200 ms |
| 串口观测 | 16 份健康快照，uptime=5008–80023 ms；末条 PPS=81、Seeker 完整发送=80、MID360 完整发送=79，当前周期未提交/完成时计数允许落后 PPS |
| Seeker 软件提交 | 16 份健康快照记录 100,050–100,064 µs，符合恢复后的约 100 ms 发送时机；不是物理首位延迟 |
| Seeker 异常 | 丢弃、队列丢弃及 TX 错误均为 0 |
| MID360 限制 | 首条 5 秒日志已累计丢弃 1 帧，观察至约 80 秒未增加；本次未定位该帧原因，不能声称全局零丢弃 |
| 其他异常 | 全局定时器故障、TX 错误和队列丢弃均为 0；最大定时器响应延迟记录为 5 µs |
| 真实 HTTP | 3 份快照的 PPS/Seeker/MID360 完整发送数为 63/63/62、65/65/64、68/68/67；报文长度、0xAA、秒/纳秒、对应 PPS 及独立 zlib CRC32 全部匹配，GPRMC XOR 通过 |
| 页面 | 实际页面含 v1.1.6 和“PPS 下降沿后发送” |
| 串口释放 | monitor 通过 Ctrl+] 正常退出，退出码 0；随后 fuser 未发现 /dev/ttyACM0 占用者 |

本轮未主动校时，generation=0、calibrations=0、time_pending=false；校时屏障和 10 秒停发由本轮主机回归覆盖，未重新进行实机校时试验。

## 物理验收边界

初始化顺序与编译后指令已核查，**物理毛刺消除尚未实测**。未获得逻辑分析仪/示波器波形，冷启动、复位、UART 信号接管、PPS/TX 相位、长期压力及接收端授时继续为 **NOT_RUN**；`hardware_acceptance=NOT_RUN` 保留。

后续按 [验收步骤](../ACCEPTANCE.md#稳定输出测量) 同时采集 GPIO5/7 与电源/复位相关时序，区分应用输出使能至 UART 接管窗口，以及此前的 ROM/bootloader 阶段。此预置修复的保证范围从应用执行该写入开始；不将复位前后的高阻、电源行为或外部负载解释为已被软件完全覆盖。保存原始波形并单独记录每个阶段，再更新物理验收结果。

## 原始证据

- [主机回归](../../build-host/fall-tx-idle-tests-20261027.log)、[HTTP 回归](../../build-host/fall-tx-idle-http-tests-20261027.log)
- [构建和反汇编检查](../../build-host/fall-tx-idle-build-20261027.log)、[打包反汇编报告](../../dist/pps-disassembly.txt)
- [烧录日志](../../build-host/fall-tx-idle-flash-20261027.log)、[原始启动日志](../../build-host/fall-tx-idle-boot-20261027.log)、[去色启动日志](../../build-host/fall-tx-idle-boot-20261027.clean.log)
- [烧录前配置](../../build-host/fall-tx-idle-before-config-20261027.json)、[烧录前状态](../../build-host/fall-tx-idle-before-status-20261027.json)
- [真实在线报文与校验](../../build-host/fall-tx-idle-live-20261027.json)、[运行和回退审计汇总](../../build-host/fall-tx-idle-summary-20261027.json)
