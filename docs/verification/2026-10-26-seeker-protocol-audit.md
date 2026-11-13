# 2026-10-26 Seeker 串口协议与参考程序差分核查

## 结论

**发送端二进制编码、主要串口配置及发送顺序与给定参考代码一致，未发现包格式差异。** 本轮不修改驱动、固件、设备时间或启动参数；用户已确认外部接线正常，本轮按此条件检查。

原始 ROS Header 仍未采用 ESP32 Unix 秒，因此协议编码检查通过不等于端到端授时通过。

## 核对范围

参考程序为 `/home/glory/Code/fast_livo2/src/seeker1/pps/pps_s_main.c` 与 `pps_s.c`。宿主机和 orbvi 中两份参考源码 SHA-256 完全相同：

- `pps_s_main.c`：`5cfd2c10982a6ed0d4507f9421e08c3dc217c527b9e0ff7cb851e2b5bb21f01a`
- `pps_s.c`：`f04054ff83b645711a7813a30bec83de55fad632076e708fec12a9cfbdc42b3a`

当前应用 `build/esp32_sync.bin` 和 `dist/esp32_sync.bin` 与此前烧录记录相符，SHA-256 均为 `f0c358bc9b38e5a88b0656cb6cf652c5680ec3b66b1d497941f2d946bffba801`；ELF SHA-256 为 `d6c673e531a9c4ef7e4f1e14b8656c302acb6b526ea418493c72eac479e0f76e`。

## 数据与串口逐项对照

| 项目 | 参考程序 | 当前 Seeker 第一路 | 结果 |
|---|---|---|---|
| 帧长度 | packed struct，24 字节 | 固定 24 字节 | 一致 |
| 偏移 0–3 | uint32 header=0xAA | `AA 00 00 00` | 一致 |
| 偏移 4–11 | uint64 sec | uint64 Unix UTC 秒 | 一致 |
| 偏移 12–19 | uint64 nsec | 8 字节纳秒字段；有效值小于 1e9 | 一致 |
| 偏移 20–23 | uint32 CRC32 | uint32 CRC32 | 一致 |
| 字节序 | 参考 Linux 小端目标的原生字节序 | 显式小端序列化 | 一致 |
| CRC 覆盖 | 仅 sec+nsec 的 16 字节 | 偏移 4–19 | 一致 |
| CRC 算法 | 初值 FFFFFFFF、反射多项式 EDB88320、最终取反 | 同算法 | 一致 |
| 波特率 | configure_uart(...,115200,8,'N',1) | UART0 115200、8N1 | 一致 |
| 发送内容 | write(packet,24)，无文字或换行 | 24 字节 bytes 一次填入 FIFO | 一致 |
| PPS | 1 Hz、约 100 ms 高电平 | 共用 GPIO4/6，1 Hz、约 100 ms 高电平 | 标称一致 |
| 取时与发送关系 | 上升沿记录时间，下降沿后完成 read 再发送 | 上升沿后采集计数，下降沿后通知 UART0 | 顺序一致 |

当前 `last_packet_hex` 只是状态接口的可读展示；`main/sync_output.c` 实际交给 FIFO 的是原始 bytes，不是 ASCII 十六进制字符串。参考代码不显式清除既有 CRTSCTS，当前固件明确禁用硬件流控；两者主要串口帧参数均为 115200 8N1。

## 直接调用参考源码的差分测试

直接编译原参考文件并调用它的 `prepare_packet()`，没有手工重写参考算法。只重命名 main/CRC 符号以便在测试库中调用，未改变打包代码。

- C 编译器实测布局：size=24，header/sec/nsec/CRC 偏移为 **0/4/12/20**。
- 对照 **100,040** 组时间戳，覆盖 2000–2099 年、2038 边界及纳秒边界/随机值，**0 字节差异**。
- 同时以独立 zlib CRC32 对照全部样本，全部通过。
- 从真实 ESP32 HTTP 接口读取 **18** 份快照、覆盖 **5** 个不同 PPS 序号；每个 `last_packet_hex` 均与相同 sec/nsec 的参考 `prepare_packet()` 输出完全一致。

实际软件提交样本：

```text
sec=1767226534, nsec=5000
AA 00 00 00 A6 BC 55 69 00 00 00 00 88 13 00 00 00 00 00 00 CC 21 1B CF
```

该样本软件提交延迟 100055 µs，发送/队列错误为 0。未采集 GPIO5 物理串口波形，HTTP 快照验证的是发送端提交内容。

## 编译固件与 SDK 核查

对实际 ELF 的 `sync_output_start` 反汇编确认 UART0 的 baud=0x1C200（115200），8 数据位、无校验、1 停止位、无流控；GPIO5 接 signal 6（U0TXD），GPIO7 接 signal 9（U1TXD），两处 invert 参数均为 0。USB Serial/JTAG 是唯一控制台，源码中没有其他 UART0 重配置或额外 TX 写入者。

SDK 反汇编表明图像、深度和 IMU 的时间会经过 `TimeSyncModule::adjustTimestamp()`。该模块的 filtered_offset_ns 构造初值为 0，当前 SDK 中 updateReferenceTime 的唯一调用位于主机 timer callback 非空的分支。time_sync=false 时 ROS 驱动没有注册该 callback。

离线直接调用同一 SDK 的 adjustTimestamp，在 filtered_offset_ns=0 的测试状态下，`305.000005812` 与 `1767226534.000005000` 等样本均原样返回，没有固定减去 1767225600 秒的逻辑。此测试不读取在线对象的实时内存，也不证明接收端是否接受 UART 数据。

## 保留的实现差异与结论边界

- 参考取主机 CLOCK_REALTIME；当前为 ESP32 的可校准模拟 UTC，重启起点为 2026-01-01。时间值与主机当前真实时间不同，但不改变上述二进制线协议。
- 参考使用 Linux 纳秒时间戳；当前定时器分辨率 1 µs，转换为协议要求的纳秒单位。该精度差异不改变字段宽度。
- 参考下降沿在工作队列 sleep 至少 100 ms 后发生；当前下降沿按预定沿+100 ms 绝对排程，因此实际高电平可能有微秒级差异。未做波形测量，不能声称两个实现的电气时序完全相同。
- 重新运行 3 秒原始 Header 对照仍返回 `utc_epoch_match=false`、退出码 2；图像为 `1210.300006243 → 1213.300006995`，ESP32 同期为 Unix 秒 `1767226813.xxx`。驱动仍存活且 time_sync=false。

因此本轮排除了已核对的字段、CRC、字节序和主要串口配置差异，尚未定位授时失败的根因。进一步定位应观察 Seeker RX 实际收到的字节或接收/解析状态，不能继续把发送端计数作为接收成功证明。

## 证据与复现

- [差分测试与在线样本汇总](../../build-host/protocol-audit-20261026/reference-differential.json)
- [在线 ESP32 完整快照](../../build-host/protocol-audit-20261026/esp32-live-packets.json)
- [可复现差分探针](../../build-host/protocol-audit-20261026/differential_probe.py)
- [参考源码调用包装](../../build-host/protocol-audit-20261026/reference_wrapper.c)
- [实际 ELF 反汇编](../../build-host/protocol-audit-20261026/firmware-output-start.txt)
- [SDK 事件与图像路径](../../build-host/protocol-audit-20261026/seeker-sdk-loops.txt)
- [SDK 时间调整函数](../../build-host/protocol-audit-20261026/seeker-sdk-time-adjust.txt)
- [SDK 零偏移离线测试](../../build-host/protocol-audit-20261026/sdk-zero-offset.json)
- [当前 Header 复测](../../build-host/protocol-audit-20261026/current-header-check.json)

```bash
python3 build-host/protocol-audit-20261026/differential_probe.py
```
