# ESP32 SYNC — ESP32-C3 CORE / SuperMini 三路同步输出

原生 ESP-IDF **v5.5.5** 固件，应用版本 **1.4.0**。第一路 Seeker 输出 GPIO4 PPS 与 GPIO5 GPZDA，第二路 MID360 输出 GPIO6 PPS 与 GPIO7 GPRMC，第三路 GPIO10 为 Gemini 2L 输出 PPS 对齐的 10 Hz 上升沿触发。三路共用 GPTimer，每秒首沿用一次 GPIO 寄存器写入同时拉高 GPIO4、GPIO6、GPIO10。

**板型必选。** 合宙 CORE ESP32-C3 经典版（外置 Flash、板载 USB 转串口）使用 `core`，ESP32-C3 SuperMini 使用 `supermini`。以下以 CORE 为例。切换开发板时同时替换命令和目录中的 `core`。两块板的 GPIO 编号相同，排针位置不同，按丝印接线。不要给内置 Flash 占用 GPIO12 的板卡烧录 CORE 版。详见[双板适配与实测](docs/verification/2026-12-28-core.md)。

**1.4.0 授时变更（2026-12-28）**：Seeker 改为 1 Hz PPS（高电平约 5 ms）与 9600 8N1 GPZDA。已移除旧的 115200 二进制协议。MID360 保持约 100 ms 的 PPS 与沿后 20 ms 的 GPRMC，Gemini 2L 保持 10 Hz、1 ms 高脉冲。[烧录及 Seeker 联调结果](docs/verification/2026-12-28-seeker-gpzda.md)。

**上电即授时。** ESP32 每次重启从 2026-01-01 00:00:00 UTC 起算。需要真实日期时，建议先给 ESP32 网页校时，确认 GPZDA 已恢复并显示正确日期，再给 Seeker 上电。若相机仍在旧日期，保持 ESP32 供电，单独断电重启 Seeker 并重新打开驱动。采集前核对图像和 IMU 时间戳。需要仅 PPS 时，在 `menuconfig` → `ESP32 SYNC outputs` 关闭 `CONFIG_SYNC_SEEKER_TIME_PACKET` 后重新编译烧录。

历史版本 **1.1.1** 已重新编译并通过 `/dev/ttyACM0` 分段烧录。启动等待 10 秒；网页校时完整结束当前输出后停发至少 10 秒，再于新 UTC 整秒恢复。真实 HTTP 已验证启动静默、两种校时来源的停发/恢复和重复请求 409，异常为 0，原蓝灯 200 ms 设置保留，见 [本次烧录与 10 秒等待验证](docs/verification/2026-10-26-wait-10s-flash.md)。历史双协议烧录见 [1.1.0 记录](docs/verification/2026-10-26-dual-protocol-flash.md)，Wi-Fi 故障背景见 [诊断说明](docs/WIFI_DIAGNOSIS.md)。物理波形与 Seeker/MID360 接收端仍需验收；先前 Seeker 原始 Header 未采用 ESP32 UTC 的现象见 [Header 记录](docs/verification/2026-10-26-seeker-header-sync.md)，本次未复测接收端。

历史版本 **1.1.2** 已重新编译并通过 `/dev/ttyACM0` 分段烧录，启动版本和 ELF 匹配；串口观测中 PPS/MID360 持续输出、Seeker 时间包计数始终为 0，异常为 0，原蓝灯 200 ms 设置保留。见 [本次烧录记录](docs/verification/2026-10-27-seeker-pps-only-flash.md) 和 [验收记录](docs/ACCEPTANCE.md)。物理波形和接收端仍待验收。

历史版本 **1.1.3** 已取消上电后的 10 秒等待，初始化完成即开始 PPS 和已启用的数据输出；网页校时后的至少 10 秒停发保持不变。已完成回归、编译、分段烧录和真实串口/HTTP 检查，启动约 5 秒时 PPS/MID360 已各发送 5 次，Seeker 时间包仍关闭、异常为 0。见 [立即启动版本烧录记录](docs/verification/2026-10-27-immediate-start-flash.md)。

历史版本 **1.1.4** 已恢复 Seeker 时间包默认发布，保留上电立即输出；已完成回归、构建和分段烧录，真实 HTTP 确认 enabled=true、发送计数增长，3 份在线时间包的 CRC 与时间字段匹配。MID360 记录 1 次丢弃且后续未增加，烧录前也有 1 次；详情见 [Seeker 恢复发布记录](docs/verification/2026-10-27-seeker-restore-flash.md)。

历史版本 **1.1.5** 将 Seeker 发送提前至共同上升沿回调内，已重新编译并通过 `/dev/ttyACM0` 分段烧录；启动版本/ELF、在线时间包 CRC 和 Wi-Fi/蓝灯设置回读通过。16 份健康快照记录 Seeker 软件提交延迟 13 µs，Seeker 无丢弃；MID360 启动阶段累计丢弃 1 帧、观察至 80 秒未增加。详见 [烧录记录](docs/verification/2026-10-27-seeker-rise-flash.md)；实现、回退包和物理/接收端待测项目见 [软件验证记录](docs/verification/2026-10-27-seeker-rise-isr.md)。本地 `fast_livo2` 参考在下降沿后唤醒用户态发送；本版是已选择的提前发送策略，接收端兼容性仍需实测。

历史版本 **1.1.6** 恢复 1.1.4 的下降沿入队、双通道队列和任务发送逻辑，并在 GPIO5/7 配成输出之前预置串口空闲高电平，覆盖两个 UART 初始化至信号接管的窗口。原协议、校时、立即启动和 HTTP/NVS 接口保持；回归、构建、烧录及物理验收状态见 [本次回退与 TX 初始化修复记录](docs/verification/2026-10-27-fall-tx-idle.md)。

历史版本 **1.2.0** 新增 Gemini 2L 触发：每秒相位为 0、100…900 ms，脉冲下降沿在实际拉高后计数 1,000 µs。校时取消剩余触发、保留当前完整脉冲，并与 PPS/串口统一停发和恢复。网页及 `/api/status` 增加第三路状态。软件验证与硬件待验项目见 [Gemini 触发验证记录](docs/verification/2026-11-13-gemini-trigger.md)。本版已通过 `/dev/ttyACM0` 分段烧录，设备端首页与状态接口验证通过，Wi-Fi 及蓝灯 200 ms 设置保留；物理波形和相机接收仍待实测。

首次部署请阅读 [ESP32-C3 编译与部署完整教程](docs/BUILD_AND_DEPLOY.md)，包含环境安装、编译、USB 烧录、后台配置、Seeker/MID360/Gemini 2L 接线、升级恢复和故障排查。

## 接线

| 功能 | 两板引脚 | 接收端 |
|---|---|---|
| 第一路 PPS | GPIO4 | Seeker PPS 输入 |
| 第一路 GPZDA TX | GPIO5 | 默认启用，接 Seeker 时间同步串口 RX，9600 8N1 |
| 第二路 PPS | GPIO6 | MID360 第 8 脚（PPS） |
| 第二路 GPRMC TX | GPIO7 | MID360 第 10 脚（GPS 输入） |
| 第三路触发 | GPIO10 | 直接接 Gemini 2L 第 6 脚（VSYNC_IN），相机 1 脚 VCC 接下列 3V3 |
| 第三路 I/O 电源 | 3V3 稳压电源脚 | 接 Gemini 2L 第 1 脚（VCC），将同步口电平设为 3.3V |
| 板载指示灯 | CORE D4 为 GPIO12 高有效，SuperMini 为 GPIO8 低有效 | PPS 上升沿指示，无需外接 |
| 信号地 | GND | 各设备分别共地；Gemini 2L 接第 8 脚 |

```text
                   ESP32-C3
                   ┌─────────────────┐
       USB 供电 ────┤ USB             │
                   │ GPIO4 ──────────┼── PPS   Seeker
                   │ GPIO5 ──────────┼── RX    Seeker（9600）
                   │ GPIO6 ──────────┼── PPS   MID360（8）
                   │ GPIO7 ──────────┼── GPS   MID360（10）
                   │ GPIO10 ─────────┼── VSYNC_IN  Gemini 2L（6）
                   │ 3V3 ────────────┼── VCC       Gemini 2L（1）
                   │ GND ────────────┼── GND   三台设备共地
                   └─────────────────┘
```

开发板所有输出为 **3.3V TTL**。Gemini 2L 默认采用 **3V3 电源脚 → 1 脚 VCC、GPIO10 → 6 脚 VSYNC_IN、GND → 8 脚**，同步口设为 3.3V 后直接触发，无需电平转换。VCC 使用稳压电源，按规格书的输入电流 ≥100mA、电源纹波 ≤50mV/AC 核对 3V3 供电余量，不能用普通 GPIO 供电。相机本体仍由 USB 供电；Seeker/MID360 使用各自合规的独立电源。若 VCC 悬空，同步口为默认 1.8V，GPIO10 必须经 3.3V → 1.8V 转换后接入。接头按规格书图 4-14-4 的观察方向核对。不要连接 RS-232 或 5V 电平信号。采用短线、可靠共地、尽量一致的两路长度和负载。开发板输出引脚处的对齐指标不包含线缆传播和雷达内部处理延迟。

Seeker 默认连接 GPIO4 PPS、GPIO5 时间同步串口 RX 与 GND，接头编号按相机资料核对。MID360 引脚号以 [Livox Mid-360 官方手册](https://www.livoxtech.com/mid-360/downloads) 中机身接口图的观察方向为准，面对线缆插头和焊接面可能互为镜像；按连接器编号核对，不按线色猜测。同步参数见 [Livox 官方同步说明](https://livox-wiki-en.readthedocs.io/en/latest/tutorials/new_product/common/time_sync.html)。GPIO4–7 用于本项目输出，不再用作外接 JTAG；CORE 用板载 Type-C 调试，SuperMini 使用原生 USB Serial/JTAG。

## 自动构建与版本发布

推送到 `master` 或 `main` 时，[GitHub Actions](https://github.com/gloryhry/ESP32-SYNC/actions/workflows/firmware.yml) 运行主机、网页、打包和 HTTP 测试，并行编译 CORE 与 SuperMini 的生产固件。两份固件均经过 IRAM 检查、板型与烧录偏移核对和镜像 SHA-256 校验，可在该次运行的 Artifacts 中下载。

推送任意 Git 标签时，全部测试和双板构建通过后，工作流会在 [Releases](https://github.com/gloryhry/ESP32-SYNC/releases) 发布 `esp32-sync-core.zip`、`esp32-sync-supermini.zip` 和 `SHA256SUMS`。中文说明列出应用版本、板型、烧录注意事项及上一个可达标签以来的提交摘要，首次发布列出最近提交。摘要保留提交标题原文，最多 50 条。使用附注标签时，标签的标题和正文也会写入 Release。

首次 GitHub 发布标签为 `v0.0.1`，对应固件应用版本 `1.4.0`。固件内的版本号由 [CMakeLists.txt](CMakeLists.txt) 指定，打标签不会改写它。

按实物板型下载 ZIP，解压后保留 `dist/<板型>/production/` 目录结构，可配合对应版本源码中的 `scripts/flash.sh` 使用。升级时优先分段烧录，**写入合并镜像会覆盖 NVS 配置**。自动构建不包含实物验收。

## 构建与烧录

使用 `./scripts/build.sh core` 或 `./scripts/build.sh supermini`。每次均需指定板型。烧录脚本只写入已打包并通过清单校验的三个分段，不会自动重编译。更改源码后需先构建。板型核验覆盖所选参数、构建配置与清单，不能靠同为 ESP32-C3 的芯片型号识别实物。

构建需 Docker，烧录前校验需主机 Python 3，主机测试还需 C 编译器和 Node.js。构建脚本固定镜像版本及摘要，无需在主机安装 ESP-IDF：

```bash
cd /home/glory/Code/ESP32SYNC
./scripts/test.sh
./scripts/test-http.sh
./scripts/build.sh core
```

构建会生成：

- `build-core/production/esp32_sync.elf`、`build-core/production/esp32_sync.bin`：可调试 ELF 和应用程序。
- `dist/core/production/esp32-sync-merged.bin`：从地址 **0x0** 烧录的合并固件。
- `dist/core/production/bootloader.bin`、`dist/core/production/partition-table.bin`、`dist/core/production/esp32_sync.bin`：独立镜像，偏移与 SHA-256 见 `dist/core/production/manifest.json`。
- `dist/core/production/pps-disassembly.txt`：PPS/Gemini/LED 单次寄存器写入与 IRAM 引用检查证据。
- `dist/core/production/sdkconfig.json`、`dist/core/production/manifest.json`：本次实际构建的配置及请求的 Wi-Fi 功率上限。

Linux USB 烧录与日志（先用 `ls /dev/serial/by-id/` 或 `ls /dev/ttyACM*` 确定设备）：

```bash
./scripts/flash.sh core /dev/ttyACM0 flash
./scripts/flash.sh core /dev/ttyACM0 monitor
```

CORE 监视器以 115200 8N1 只读打开串口，不单独切换 DTR/RTS。部分串口工具会在打开时意外复位设备。监视器通过 `Ctrl+]` 退出。无法进入下载模式时，按住 BOOT，按下并松开 RESET，然后松开 BOOT；重新确认串口再烧录。容器仅映射指定串口，不使用 `--privileged`。

也可在已安装 esptool 的主机烧录合并镜像。**合并镜像从 0x0 连续写入，会覆盖 NVS 区域，恢复默认 Wi-Fi 设置和指示灯 300 ms 时长**：

```bash
python -m esptool --chip esp32c3 --port /dev/ttyACM0 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 dist/core/production/esp32-sync-merged.bin
```

两款板的固件均按 **4 MB Flash** 配置，分配 2 MB factory app，无 OTA 分区。烧录前核对实际芯片与 Flash 容量。原有 `ESP32-C3/` 资料及 `引脚图.png` 未修改。

## 使用后台

1. 上电初始化完成后立即启动第一组 PPS 和已启用的数据输出，不再额外等待 10 秒，也无需等待 Wi-Fi 或网页连接。
2. 连接 **ESP32_SYNC**，默认无密码。终端提示“无互联网”时保持连接。
3. 打开 **http://192.168.0.1/**。
4. 首页显示 UTC、UTC+8、共同 PPS 序号、对应报文、Gemini 累计触发数和异常计数。设置页可修改 Wi-Fi、板载指示灯时长、采用浏览器时间或手动输入 UTC+8 日期时间。帮助页包含三路接线图及 Gemini 电平与模式配置。

板载指示灯在每次 PPS 上升沿点亮，默认持续 **300 ms（0.3 秒）**。设置页支持 **0–999 整数毫秒**，0 表示关闭。保存后无需重启 AP，新时长从发布后的下一次 PPS 生效，当前亮灯仍按原截止时间结束；保存 0 也遵循此规则。配置断电保留。保存超时或断连时，页面会提示结果未确认，并在恢复连接后回读设备设置。

AP 地址和网关均为 `192.168.0.1`，子网掩码 `255.255.255.0`。DHCP 分配 `.100–.150`，最多 4 个客户端。AP 只提供本地配置服务，不提供互联网转发。

CORE 在同步启动后等待 150 ms 再初始化无线网络，优先使用 20 MHz 带宽。仅在开机时对 `esp_wifi_start()` 的失败最多重试两次，每次间隔 500 ms，功率设置失败仍停 AP 并报错。Wi-Fi 固定使用 2.4 GHz 信道 1，默认 `CONFIG_SYNC_WIFI_TX_POWER_QDBM=34`，即请求约 8.5 dBm 上限。每次 AP 启动、修改配置和失败回退都会重新设置；实际值见串口 `AP TX power` 回读。该值可通过 `menuconfig` 调整，降低功率是待实机验证的兼容性措施。串口每 5 秒输出运行状态，热点及 DHCP 事件也会记录；日志不包含密码。

SSID 支持有效 UTF-8，长度 1–32 字节，不含控制字符。密码为空时为开放 AP；设置密码时使用 WPA2，要求 8–63 个可打印 ASCII 字符。修改时选择保持原密码、修改密码或清空密码；接口不回传已保存密码。保存完成约 1.2 秒后 AP 重启，三路同步输出持续。应用失败时尝试恢复先前无线与持久化配置，并在状态接口报告错误。

忘记 Wi-Fi 密码时执行下列**恢复操作**。这会清除本项目 NVS 分区内保存的配置，恢复 SSID `ESP32_SYNC`、空密码和指示灯时长 300 ms：

```bash
./scripts/flash.sh core /dev/ttyACM0 reset-network
# 随后断电重启开发板
```

`scripts/flash.sh BOARD PORT flash` 使用分段烧录，保留已有有效配置；合并镜像烧录会覆盖 NVS。启动发现 NVS 分区版本不兼容或无法初始化为空间不足时，会记录日志并重置该 NVS 分区。

## 时间与输出契约

- 每次启动初始化完成后立即输出，未校时的首个 PPS 标识 `2026-01-01 00:00:00 UTC`，校时结果不写入 Flash，断电不保持时钟。
- 两路 PPS 周期均为 1,000,000 µs。1 MHz GPTimer 按绝对整秒排程。一次 W1TS 写入同时拉高 GPIO4、GPIO6、GPIO10。GPIO4 以实际拉高后的计数为起点，5,000 µs 后单独拉低。GPIO6 在计划整秒后 100,000 µs 单独拉低。物理脉宽与 ≤1 µs 边沿差需测量。
- 第三路 GPIO10 固定启用，周期 100,000 µs，目标高电平 1,000 µs，每个 PPS 周期在计划起点的 0、100…900 ms 触发。后续槽位采用绝对排程，下降沿基于拉高后的实际计数；ISR 延迟会影响物理波形，目标脉宽与抖动须实测。相机独立事件不推进 PPS 状态机。
- 第一路默认启用 `CONFIG_SYNC_SEEKER_TIME_PACKET`。UART0 → GPIO5，9600 8N1，无流控。GPIO4 下降沿后立即入队，38 字节 GPZDA 传输约 39.58 ms。关闭时保留 5 ms PPS，GPIO5 空闲高电平，报文为空、发送计数为 0。
- 第二路 UART1 → GPIO7，9600 8N1，无流控；在实际沿后计数加 20 ms 通知发送原有 GPRMC。70 字节传输约 72.917 ms，正常约在沿后 93 ms 完成。
- 第二路提交允许沿后 10,000–49,900 µs，预留 100 µs 给检查至首字节写入；物理首字节验收窗口为 10–50 ms。第一路从计划整秒计算，在 100 ms 截止前也预留 100 µs，仅允许偏移小于 99,900 µs 时提交。超窗、旧版本、旧序号或 FIFO 忙的帧直接丢弃，不补发。
- 容量为 2 的事件队列携带通道和 PPS 快照，也承载校时控制唤醒；控制事件不计入串口计数或丢弃统计，队列已满时现有事件保证唤醒。唯一发送任务直接填写已启用通道的硬件 FIFO，不使用 UART 软件发送环；有发送在途时每次最多等待 1 ms，分别检查已启用 UART 的完成和 150 ms 超时。
- GPZDA 和 GPRMC 都标识本次上升沿的 UTC 整秒。两路 UART 使用各自的硬件 FIFO，第二路无需等第一路发完。校时请求到达时，即使两路 UART 已空闲，GPIO6 的最后一次下降沿也会唤醒发送任务检查能否开始停发。
- 指示灯使用实际 PPS 上升沿后的独立熄灯截止时间，熄灯事件不推进主状态机。校时保留当前亮灯截止时间；接近 1 秒的设置可能被下一 PPS 延长，不保证固定灭灯间隙。
- ISR、控制函数及其数据保持 IRAM/cache-safe 配置。UART0 专用于 Seeker，应用保留 USB Serial/JTAG 控制台。CORE 通过 RMT 在 GPIO21 向板载 USB 转串口芯片异步输出日志，队列拥塞时丢弃日志并记录 log_drops。
- 校时补偿请求排队和停发的全部耗时。接受请求后取消剩余 Gemini 上升沿，保持当前高脉冲完整。先等 PPS 与 Gemini 均拉低、本周期已启用报文均完成或丢弃、对应 UART 均空闲，再停发至少 10 秒，于新 UTC 整秒统一恢复（静默约 10–11 秒）。期间不会产生后续旧时间 PPS。若在首个 PPS 前收到校时请求，同样遵循校时停发至少 10 秒的规则。`time_pending` 保持到首次新时间 PPS，期间重复请求返回 409；`calibration_count` 在该上升沿增加。
- PPS 或 Gemini 事件迟到超过 5 ms、排程失败或已启用 UART 超过 150 ms 未完成时，两路 PPS 与 GPIO10 停在低电平、指示灯熄灭；保存设置不会恢复故障输出。单独熄灯事件迟到时立即熄灯，不计入主时序迟到统计。Gemini 不补发旧槽位；校时因日期越界失败后，从原时基下一次 PPS 的槽位 0 恢复。

### Gemini 2L 外部触发

依据用户提供的《Orbbec Gemini 2 系列产品规格书》V1.7（2024-03-16），默认将 **ESP32 稳压 3V3 接第 1 脚 VCC，GPIO10 直接接第 6 脚 `VSYNC_IN`，GND 接第 8 脚**。VSYNC_IN 上升沿有效，持续 1 ms 即可，与当前固件目标脉宽一致。第 7 脚 `TIMER_SYNC_IN` 用于硬件时间戳清零，本方案不连接；触发与清零信号均不携带 UTC 日期时间。完整电气参数、引脚定义和规格书页码见 [Gemini 2L 同步说明](docs/GEMINI_2L_SYNC.md)。

使用 [奥比官方同步示例](https://github.com/orbbec/Multi-Device-Synchronization-Example/blob/v2-main/docs/Gemini2Series.md) 或 Viewer 设置：

- 模式 `OB_MULTI_DEVICE_SYNC_MODE_HARDWARE_TRIGGERING`；`framesPerTrigger=1`，`trigger2ImageDelayUs=0`，`triggerOutEnable=false`。
- 启用的 IR、深度和彩色流统一采用设备支持的 **30 fps** 档位。规格书表 4-13-2 对应最小触发间隔 **80 ms**、最高 **12 Hz**；本项目 **10 Hz / 100 ms** 满足要求，接收端应验证实际采集约 **10 fps**，以及校时停发期间停止采集、恢复后继续。不要将固定流帧率设为 10 fps 来匹配 10 Hz 触发：该档位的被动触发间隔须 ≥250 ms，最高仅 4 Hz。
- `/api/status.gemini_trigger` 包含 `enabled=true`、`pin=10`、`period_us=100000`、`high_us=1000`、`high`、累计上升沿 `count`、最近触发所属 `pps_sequence`、0–9 的 `pulse_index` 与 `generation`。首次触发前 `count=0`，其余关联字段尚无有效触发含义。
- `enabled` 表示固定配置已启用，校时/故障期间仍为 true；结合 `running`、`wait_reason` 判断是否停发。`high` 是 GPIO 的软件驱动快照，计数不证明相机实际收到触发；HTTP 轮询无需也无法展示每个 1 ms 脉冲。

接线与网页帮助说明于 2026-11-23 更新，已重新编译并通过 `/dev/ttyACM0` 分段烧录；设备 Flash 回读的新版帮助与源码一致，Wi-Fi 和指示灯设置保留，详见 [本次编译与烧录记录](docs/verification/2026-11-23-gemini-sync-flash.md)。物理波形和相机接收仍待实测。后续修改网页仍需重新构建并烧录应用。

### Seeker 时间包

本节适用于默认启用 `CONFIG_SYNC_SEEKER_TIME_PACKET` 的固件；关闭该选项时不发送以下报文。

实现与 Seeker 外部参考源码 `usb/uart.c` 的 UART 模式对应。首秒报文如下，末尾的 `\r\n` 表示两个实际字节 0D 0A。

```text
$GPZDA,000000.00,01,01,2026,00,00*60\r\n
```

时间字段为 UTC `hhmmss.00`，随后为日、月、四位年份和固定的 `00,00`。校验值是 `$` 与 `*` 之间正文各字节的异或，输出两位大写十六进制。接收程序解析日期和秒数，chronyd 使用 PPS 上升沿校时。参考主机以目标整秒后 100 ms 为启动发送的过期界限，接收解析器没有这个检查。

`/api/status` 的 `seeker_uart.last_sentence` 取代 `last_packet_hex`。保留 `sec`（本次整秒）和 `nsec`（固定 0），`packet_size=38`。分别读取 `seeker_uart` 与 `uart` 下的 `pps_high_us` 和 `pps_high`。旧字段 `pps.high_us` 与 `pps.high` 对应持续时间较长的 GPIO6。

`GPRMC` 状态 `A`、零坐标及零速度是为了生成有效的模拟同步输入，不代表真实定位。浏览器系统时钟、Wi-Fi 延迟和晶振漂移会影响绝对 UTC 精度。

首页默认显示 Seeker 时间包，`seeker_uart.enabled=true`，发送计数持续增加；关闭时间包时才显示“仅 PPS”、内容为空且计数为 0。启用时间包时，PPS、Seeker 时间包与 GPRMC 分别带自己的序号；在本周期报文尚未发送前，最近报文仍可属于前一周期。毫秒显示是根据设备快照插值得到，断连后停止推算并标记失效。软件提交延迟不等于物理 TX 首位测量；发送成功不代表接收设备已锁定。

## HTTP 接口

所有接口仅用于本地 AP，无管理员账号。POST 要求 `Content-Type: application/json`，正文 1–1024 字节；拒绝重复字段、空字符、额外字段、错误类型和过度嵌套。若带 Origin，必须为设备的 `http://192.168.0.1` 或 `http://192.168.0.1:80`。

| 接口 | 行为 |
|---|---|
| `GET /api/status` | UTC/单调时间、时间来源、运行状态、`wait_reason`、`resume_in_ms`、校时版本、共同 PPS、`gemini_trigger`（第三路触发）、`uart`（第二路 MID360）、`seeker_uart`（第一路可选 GPZDA，`enabled` 表示是否启用）及独立计数、异常计数、AP 应用状态、`led: {pin, on, duration_ms}` |
| `GET /api/config` | `ssid`、`password_set`、`applying`、`led_duration_ms`，不包含密码 |
| `POST /api/config` | `ssid` 与 `password_action`（`keep` / `replace` / `clear`）；仅 replace 时提供 `password` |
| `POST /api/time` | 整数 `utc_ms` 与 `source`（`browser` / `manual`），作用于三路 |
| `POST /api/led` | 唯一字段 `led_duration_ms`，整数 0–999；保存成功后发布运行配置，不重启 AP |

示例：

```bash
curl http://192.168.0.1/api/status
curl -H 'Content-Type: application/json' -d '{"ssid":"ESP32_SYNC","password_action":"keep"}' \
  http://192.168.0.1/api/config
curl -H 'Content-Type: application/json' -d '{"utc_ms":1767225600000,"source":"manual"}' \
  http://192.168.0.1/api/time
curl -H 'Content-Type: application/json' -d '{"led_duration_ms":300}' \
  http://192.168.0.1/api/led
```

Wi-Fi/校时 POST 成功返回 `202 Accepted`；LED POST 成功返回 `200 OK` 和接受的 `led_duration_ms`。校时或网络变更繁忙返回 409；输入错误 400、来源错误 403、长度错误 413、媒体类型错误 415；Flash 保存失败 500。LED 保存失败时运行配置不变；响应丢失时应 GET 回读，同值重试幂等。`202` 表示已接收，实际恢复以状态接口为准；`running=true` 表示引擎健康，包含正常等待。`wait_reason` 为 `boot`（短暂输出初始化）、`drain`（等待当前输出完整结束）、`time`（校时停发）或 `none`；初始化/校时等待的 `resume_in_ms` 是距预定下一 PPS 的剩余毫秒，向上取整，其余为 0。等待时设备时钟继续推进；若校时请求在等待期间越过 2099 年末或输出停止，`time_error` 报告失败。

两个 GET 的 LED 时长均表示供后续 PPS 使用的已发布配置；当前亮灯仍可能沿用上一个时长。`led.on` 是 GPIO 的软件驱动状态，不是光学反馈。LED 与 Wi-Fi 分别保存为 NVS `sync` 命名空间的 `led_ms_v1` 和 `wifi_v1`，网络回退只恢复 Wi-Fi 配置。

## 验证与工程结构

- `main/sync_core.*`：可在主机测试的时间状态机、GPRMC、Seeker 编码和配置校验。
- `main/sync_output.*`：GPTimer ISR、三路整秒首沿及 Gemini 独立触发、指示灯指示、双 UART 非阻塞 TX、同步校时。使用固定 IDF 版本的芯片寄存器与 UART LL；升级 SDK 需重新核对 HAL 和生成指令。
- `main/settings.*`：共享 NVS 初始化/恢复、指示灯设置加载和提交后发布。
- `main/network.*`：AP、DHCP、NVS、异步配置应用及回退。
- `main/web_server.c`、`main/web/`：HTTP 接口和离线中文网页，静态资源直接嵌入固件。
- `tests/test_core.c`：10,000 个绝对周期、时间快照、截止时间、前后校时、跨日/月/年/闰日、NMEA 校验和、配置边界。
- `tests/test_output.c`：实际输出 ISR 与发送任务的默认双协议/可选仅 PPS 两种配置、双 UART 路由、窗口/FIFO/积压/旧帧、统一校时屏障、LED/PPS/Gemini 交错和故障，以及每种 Seeker 配置下 10,000 周期/100,000 个相机脉冲、校时取消/唤醒/恢复；硬件和 SDK 通过主机替身驱动。
- `tests/test_settings.c`：实际设置模块的默认值、恢复、存储失败和提交顺序；NVS 使用主机替身。
- `tests/test_network.c`：实际网络模块在 34/60 qdBm 下的启动、更新、失败回退、配置存储和事件日志；无线与 NVS 使用替身。
- `diagnostics/softap/`、`tests/test_ap_probe.c`：独立开放热点 `ESP32_SYNC_DIAG`，用于隔离输出、网页和保存的 Wi-Fi 配置；测试包含不自动擦除 NVS 的失败路径。
- `tests/test_package_firmware.py`：旧构建拒绝打包、生产/诊断包区分、构建参数与摘要、合并失败保留原包。
- `tests/test_http.c`：使用实际 HTTP 处理器和固定 SDK 的 cJSON，替换运输层及硬件；验证分段请求、错误类型、重复键、长度/深度限制、密码不回传、保存失败及繁忙响应。
- `tests/test_time.cjs`：浏览器 UTC+8 转换及日期边界。
- `tests/test_led_ui.cjs`：实际网页代码的双路报文/计数展示、DOM ID、配置加载、编辑/保存竞态、错误与未知结果回读、边界及 AP 隔离。
- `scripts/check_iram.py`：检查 ELF 中关键函数的 IRAM 位置、PPS/LED 掩码和各 GPIO 函数恰好一次 store。

网页可在主机通过模拟接口预览，**不会控制真实设备，也不验证硬件时序**：

```bash
python3 tests/preview_server.py
# 浏览器打开 http://127.0.0.1:18765/；Ctrl+C 退出
```

界面预览（模拟接口）：

![双协议后台预览，数据来自模拟接口](docs/dual-protocol-preview.png)

[390 像素移动端预览](docs/dual-protocol-mobile-preview.png) · [历史双 GPRMC 页面](docs/web-preview.png)

板载指示灯设置示意（历史模拟截图，300 ms 保存成功）：

![板载指示灯设置预览，数据来自模拟接口](docs/led-settings-preview.png)

硬件验收步骤、记录项目和目前完成状态见 [docs/ACCEPTANCE.md](docs/ACCEPTANCE.md)。

## 许可证

本项目采用 [GNU Affero General Public License 第 3 版](LICENSE)（`AGPL-3.0-only`）。第三方组件沿用各自的许可证。
