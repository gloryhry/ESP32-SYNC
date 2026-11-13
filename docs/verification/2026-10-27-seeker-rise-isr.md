# 2026-10-27 固件 1.1.5：Seeker 在 PPS 上升沿内直接提交

## 实现与兼容性

- GPIO4/6 仍通过一次 W1TS/W1TC 寄存器写入共同更新，上升沿后立即采集 `edge_us`，在同一回调内编码 24 字节 Seeker 包并直接写 UART0 FIFO；不等待串口发完，不通过任务或队列补发。
- Seeker 保持 115200 8N1、小端布局和原 CRC32。秒字段及纳秒偏差来自本次 PPS 沿，软件提交延迟不参与时间字段计算。编码函数及新增中断辅助函数放入 IRAM，状态、任务句柄及队列存储放入 DRAM，临时包位于中断栈。
- 写入前核对当前帧、PPS 高电平、UART 空闲、软件通道状态和 FIFO 空间，并检查 `submitted_us + 2084 + 100 <= scheduled_us + 100000`。2,084 µs 为 24 字节、8N1、115200 波特率的向上取整传输时间；100 µs 为现有检查到 FIFO 写入裕量。计划下降沿基于 `scheduled_us`，不能误用 `edge_us + 100000`。失败只丢弃本周期包。
- 数据队列只保存 MID360 帧；上升沿、20 ms 发送事件、下降沿通过任务通知唤醒 worker。队列非阻塞读取，任一 UART 在途时每 1 ms 轮询两路完成状态，空闲时等待通知。下降沿通知可以唤醒已在高电平期间完成两路发送的 worker，释放校时屏障。
- Seeker 关闭时在上升沿直接标记该通道已处理，无 UART0 字节或 Seeker 丢弃计数。MID360 原 20 ms 目标、10,000–49,900 µs 提交窗口、双 UART 独立进度和 150 ms 超时逻辑保留。
- 上电立即输出；校时仍等待 PPS 落低、两路当前帧完成或丢弃且 UART 空闲，再停发至少 10 秒并按新 UTC 整秒恢复。HTTP 字段与 NVS 格式兼容；十六进制包在状态快照复制及解锁后，由同一快照的秒/纳秒重建，页面按 µs 显示软件提交延迟。

本地 `fast_livo2/src/seeker1/pps/pps_s.c` 在工作项中等待约 100 ms、拉低 GPIO 后才 `complete()`，用户态 `read()` 返回后才写串口。本版按已确认的提前发送目标实施，不能据此声称复刻了该参考的发送时机，也未确认 Seeker 接收端的配对规则。

## 软件验证

| 检查 | 结果 |
|---|---|
| `./scripts/test.sh` | 通过，ASan/UBSan；启用/关闭两种配置各运行 10,000 个完整输出周期，另有原核心 10,000 周期、协议固定样本和独立 CRC 检查 |
| ISR 提交与保护 | 通过：上升沿回调返回前已写 UART0；20/100 ms 无重复发送；0/5,000 µs 迟到上升沿的完整传输截止边界与超出 1 µs 丢弃；UART 忙、FIFO 仅 23 字节、旧软件通道在途和提交计数读取失败 |
| 通知和校时竞态 | 通过：上升沿、MID360 入队、下降沿分别发生在 worker 检查空闲和等待之间；队列唤醒结果与任务唤醒结果累积；队列失败后下降沿仍唤醒；校时前/在途/高电平末尾/落低后的屏障、两路最后完成顺序、10 秒停发和恢复 |
| 状态快照 | 通过：复制状态后立即注入下一 PPS，返回十六进制包仍与旧快照的序号、秒/纳秒完全一致；关闭配置返回空内容 |
| `./scripts/test-http.sh` | 通过，保留 `uart`/`seeker_uart` 字段及独立计数、校时校验和 HTTP 409 等既有接口行为 |
| 页面、设置与网络 | 通过：µs 显示、仅 PPS 模式、校时倒计时、配置保存、AP 更新与原有异常回归 |
| `./scripts/build.sh` | 通过，固定 ESP-IDF v5.5.5 镜像，版本 1.1.5，实际编译配置 `SYNC_SEEKER_TIME_PACKET=true` |
| IRAM 与反汇编 | 通过：递归核对 20 个项目 ISR 函数的直接函数/数据引用，核对 6 个 SDK 入口的 IRAM/ROM 位置；双 PPS 及 LED 单次 GPIO store 检查通过 |

IRAM 检查的边界：SDK 入口为 `gptimer_get_raw_count`、`gptimer_set_alarm_action`、`vPortEnterCritical`、`vPortExitCritical`、`vTaskGenericNotifyGiveFromISR`、`xQueueGenericSendFromISR`。检查不递归证明 SDK 内部的间接分派和所有异常路径；ESP-IDF 5.5.5 的临界区误用断言中存在 Flash 文本引用。断言配置未改变，正常运行仍依赖该固定 SDK 及既有 cache-safe 配置的契约。链接后二进制检查及主机替身均不能证明真实串口延迟或接收端同步。

测试中注入的 `7 µs` 只是验证软件提交时间与沿时间分离的模拟值，**不是板端延迟实测值**。

## 产物与回退

| 产物 | 结果 |
|---|---|
| 应用文件字节数 | 948,480 |
| 应用 SHA-256 | `1722787e1f0b54654d87a771c1f06fae145f0e1592a30e412cc9745e80cbc412` |
| ELF SHA-256 | `35e7e806471d3f42aeb0343e25f00320175de28645325ea2bab29d262930b528` |
| 合并镜像 SHA-256 | `4a3e0069ddbcc4bb809236d242e10eed60949b7ff93065dfbf4aa1ca5507cf54` |
| 包清单 | [dist/manifest.json](../../dist/manifest.json)，所有镜像 SHA-256 已重新核对，`hardware_acceptance=NOT_RUN` |

首次构建前已核对原 1.1.4 清单内全部镜像摘要，并保存原包、ELF、sdkconfig 和工程描述到 [回退基线](../../dist/baseline-v1.1.4-before-seeker-rise-20261027/manifest.json)。基线应用 SHA-256 为 `9085949077efe0a39f205e533c7bf2e270d21f1ce8eafe672c3019f904f0d149`，修改后再次校验通过。修改前源码保存在 [源码快照](../../build-host/seeker-rise-source-before-20261027.tar.gz)，sdkconfig 与 sdkconfig.defaults 内容未变。

实现验证阶段的普通沙箱未显示 `/dev/ttyACM*` 或 `/dev/ttyUSB*`，当时未烧录；后续已通过主机访问 `/dev/ttyACM0` 完成分段烧录、启动版本/ELF 与在线状态核对，详见 [烧录记录](2026-10-27-seeker-rise-flash.md)。如需回退，按 [部署教程](../BUILD_AND_DEPLOY.md) 使用基线目录内原 bootloader、分区表、应用的原偏移进行分段烧录。合并镜像从 `0x0` 写入会覆盖 NVS，不能用它代表保留设置的回退方式。

## 板端与接收端验收

所有以下项目均为 **NOT_RUN**，不得用主机测试或 HTTP 计数代替。详细接线、压力条件与记录表见 [验收步骤](../ACCEPTANCE.md#稳定输出测量)。

1. 在 GPIO4/6、GPIO5/7 和 GND 上采集至少 30 分钟，覆盖网页访问、配置保存、AP 重连；记录仪器、采样率、固件摘要、原始波形与 UART 解码。
2. 逐包核对 Seeker 长度、CRC、时间对应及最后停止位在 PPS 下降沿之前；同时复核双 PPS 周期/脉宽/边沿差和 MID360 的 10–50 ms 物理首位窗口。
3. 统计 GPIO4 实际上升沿至 GPIO5 首个起始位的最小值、中位数、P99、最大值，按实测分布确定延迟数值门槛；同步记录最后停止位至下降沿的最小余量和所有异常计数。
4. 确认 Seeker 型号、固件及厂家/设备侧的时间包配对规则，保存 RX 字节、解析及采用 UTC 的证据，复核校时跳变后恢复。ROS Header 只能作为辅助观察；软件发送成功本身不证明接收端已锁定。

| 指标 | 本轮结果 |
|---|---|
| Seeker 首位延迟最小值 / 中位数 / P99 / 最大值 | NOT_RUN |
| 完整包在高电平内 / 最小结束余量 | NOT_RUN |
| 30 分钟 PPS/MID360/网络与保存压力 | NOT_RUN |
| Seeker 接收、配对规则与 UTC 应用 | NOT_RUN |

## 原始证据

- [主机、页面与打包回归](../../build-host/seeker-rise-tests-20261027.log)
- [HTTP 回归](../../build-host/seeker-rise-http-tests-20261027.log)
- [构建与 IRAM 检查日志](../../build-host/seeker-rise-build-20261027.log)
- [打包反汇编报告](../../dist/pps-disassembly.txt)
