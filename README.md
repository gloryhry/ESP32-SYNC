# ESP32 SYNC

**用一块 ESP32-C3 为 Seeker、Livox MID360 和 Orbbec Gemini 2L 提供共同的整秒基准。** 固件用一个硬件定时器产生两路秒脉冲（PPS）和一路 10 Hz 相机触发，并通过两个独立串口发送 UTC 日期和时间。手机或电脑连上开发板热点，即可在离线中文网页上查看状态、校时和修改设置。

[下载固件](https://github.com/gloryhry/ESP32-SYNC/releases) · [构建状态](https://github.com/gloryhry/ESP32-SYNC/actions/workflows/firmware.yml) · [完整部署教程](docs/BUILD_AND_DEPLOY.md) · [硬件验收记录](docs/ACCEPTANCE.md) · [AGPL-3.0](LICENSE)

| 接收设备 | 硬件信号 | 串口报文 | 接收端得到的信息 |
|---|---|---|---|
| Seeker | GPIO4，1 Hz，上升沿有效，高约 5 ms | GPIO5，GPZDA，默认开启 | 整秒边沿和对应的 UTC 日期、时间 |
| Livox MID360 | GPIO6，1 Hz，上升沿有效，高约 100 ms | GPIO7，GPRMC | 整秒边沿和模拟 GPS 授时数据 |
| Orbbec Gemini 2L | GPIO10，10 Hz，上升沿有效，高约 1 ms | 无 | 每 100 ms 一次采集触发，每秒首沿与两路 PPS 对齐 |

> **先确定时间来源。** 每次重启后，首个 PPS 都从 `2026-01-01 00:00:00 UTC` 起算。设备无需联网即可持续输出，但不会自动获取真实日期，也不会保存上一次校时结果。需要真实 UTC 时，请先校准 ESP32，再启动接收设备。Gemini 的触发线只传递采集时刻，不传递 UTC。

## 阅读导航

| 我想做什么 | 从这里开始 |
|---|---|
| 第一次使用开发板 | [选板与接线](#选板与接线) → [快速开始](#快速开始) → [首次校时与采集](#首次校时与采集) |
| 弄清一个整秒内发生了什么 | [输出时序与报文](#输出时序与报文) · [校时与故障处理](#校时与故障处理) |
| 调整热点、指示灯，接入采集程序 | [网页与持久化设置](#网页与持久化设置) · [HTTP 接口](#http-接口) |
| 自行编译或修改固件 | [源码构建与配置](#源码构建与配置) · [工程结构与测试](#工程结构与测试) · [自动构建与版本发布](#自动构建与版本发布) |
| 验证同步效果或恢复设备 | [验收方法与实测结果](#验收方法与实测结果) · [故障排查与恢复](#故障排查与恢复) · [版本记录](#版本记录) |

## 选板与接线

### 选择固件

项目提供两款 **4 MB Flash 的 ESP32-C3** 生产固件。两板共用同步信号的 GPIO 编号，排针位置、板载灯和日志输出方式不同。先看 PCB 丝印、Flash 和原理图，再选择固件。仅凭 esptool 识别出的 `ESP32-C3` 无法区分板型。

| 项目 | 合宙 CORE ESP32-C3 经典版 | ESP32-C3 SuperMini |
|---|---|---|
| 脚本参数 | `core` | `supermini` |
| v0.0.1 固件 | [esp32-sync-core.zip](https://github.com/gloryhry/ESP32-SYNC/releases/download/v0.0.1/esp32-sync-core.zip) | [esp32-sync-supermini.zip](https://github.com/gloryhry/ESP32-SYNC/releases/download/v0.0.1/esp32-sync-supermini.zip) |
| 板载 PPS 指示灯 | D4，GPIO12，高电平点亮 | GPIO8，低电平点亮 |
| USB 与应用日志 | 板载 USB 转串口，GPIO21 通过 RMT 输出 115200 8N1 日志 | 原生 USB Serial/JTAG |
| 核对重点 | 外置 Flash，DIO 接线允许使用 GPIO12 | 确认板载灯接 GPIO8，使用支持数据传输的 USB 线 |

**不要把 CORE 固件烧到 GPIO12 已被 Flash 占用的板卡上。** 参见[合宙硬件资料](https://wiki.luatos.com/chips/esp32c3/board.html)及[双板适配记录](docs/verification/2026-12-28-core.md)。GPIO4–7 已用于同步输出，不能同时作为外接 JTAG。GPIO5 和 GPIO7 都是授时串口 TX，请用 USB 查看调试日志。

### 接线图

断电后接线，按连接器编号和手册中的观察方向核对，插头正面与焊接面可能镜像。各设备使用各自规定的电源，信号地相连。ESP32 输出为 **3.3 V TTL**，不可直接连接 RS-232 或 5 V 电平。

```text
ESP32-C3                         接收设备
GPIO4  ── 1 Hz PPS ────────────► Seeker  PPS
GPIO5  ── UART0 TX / GPZDA ────► Seeker  时间同步串口 RX
GND    ───────────────────────── Seeker  GND

GPIO6  ── 1 Hz PPS ────────────► MID360  第 8 脚 PPS
GPIO7  ── UART1 TX / GPRMC ────► MID360  第 10 脚 GPS 输入
GND    ───────────────────────── MID360  信号地

3V3    ── 稳压电源 ────────────► Gemini 2L  第 1 脚 VCC
GPIO10 ── 10 Hz 触发 ──────────► Gemini 2L  第 6 脚 VSYNC_IN
GND    ───────────────────────── Gemini 2L  第 8 脚 GND
```

- **Seeker** 按相机资料确认 PPS、RX 和 GND。启用串口时使用 `9600 8N1`。若只接 PPS，接收端还需另行确定日期和整秒编号。
- **MID360** 按 [Livox Mid-360 手册](https://www.livoxtech.com/mid-360/downloads)核对机身接口。网络连接负责点云传输，GPIO6 和 GPIO7 负责授时。接收端同步设置参见 [Livox 时间同步说明](https://livox-wiki-en.readthedocs.io/en/latest/tutorials/new_product/common/time_sync.html)。
- **Gemini 2L** 默认将同步口第 1 脚接稳压 3V3，使第 6 脚使用 3.3 V 电平。按规格书核对供电余量（输入电流 ≥100 mA，纹波 ≤50 mV/AC），不要用普通 GPIO 供电。相机本体仍由 USB Type-C 供电和传输数据。若第 1 脚悬空，同步口默认使用 1.8 V，GPIO10 **必须先做 3.3 V → 1.8 V 电平转换**。第 7 脚 `TIMER_SYNC_IN` 用于硬件时间戳清零，本项目不接。详见 [Gemini 2L 电气参数与接口方向](docs/GEMINI_2L_SYNC.md)。

## 快速开始

已发布的 [v0.0.1](https://github.com/gloryhry/ESP32-SYNC/releases/tag/v0.0.1) 对应**固件应用版本 1.4.0**。前者是 Git 标签，后者显示在设备网页、`/api/status` 和固件清单中。下例在 Linux 上下载并烧录这个版本，无需本地编译固件。若手动下载，请同时获取该版本的 [SHA256SUMS](https://github.com/gloryhry/ESP32-SYNC/releases/download/v0.0.1/SHA256SUMS)。

### 1. 获取脚本和固件包

准备 Git、curl、unzip、Python 3 和可由当前用户运行的 Docker。首次烧录时 Docker 会拉取固定版本的 ESP-IDF 镜像。请在仍可访问互联网时完成下载。只有固件包、希望直接使用 esptool 的用户可参考[部署教程第 9 节](docs/BUILD_AND_DEPLOY.md#9-升级固件与恢复设置)。

在新目录中执行。SuperMini 用户将第一行改为 `board=supermini`，后续命令在同一 Bash 终端中运行。

```bash
board=core
tag=v0.0.1
repo=https://github.com/gloryhry/ESP32-SYNC
git clone --branch "$tag" --depth 1 "$repo.git" ESP32-SYNC
cd ESP32-SYNC

archive="esp32-sync-$board.zip"
curl -fL "$repo/releases/download/$tag/$archive" -o "$archive"
curl -fL "$repo/releases/download/$tag/SHA256SUMS" -o SHA256SUMS
sha256sum --check --ignore-missing SHA256SUMS &&
  unzip -q "$archive" "dist/$board/production/*" &&
  python3 scripts/verify_package.py "dist/$board/production" "$board" production
```

仅下载一个板型时，`--ignore-missing` 允许跳过另一份 ZIP。确认所选文件显示 `OK` 且校验脚本正常退出，再继续。ZIP 内另附 `LICENSE`，示例只解压固件目录。已有源码时也可以[从源码构建](#源码构建与配置)，两种方式生成相同的目录结构。

### 2. 确认串口并分段烧录

先后在拔出和插入开发板时查看设备列表，确认新增端口。示例使用 `/dev/ttyACM0`，实际也可能是 `/dev/ttyUSB0`。关闭占用目标串口的其他程序。

```bash
ls -l /dev/serial/by-id/
port=/dev/ttyACM0
./scripts/flash.sh "$board" "$port" flash
```

`flash` 只写入现有固件包，不会自动编译。脚本核对目标芯片、板型、生产或诊断配置、分段偏移和 SHA-256，再以 460800 波特率写入引导程序、分区表和应用。常规升级保留原分区布局下的 NVS 设置。**从 `0x0` 写入合并镜像会覆盖 NVS，清除热点和指示灯设置。**

<details>
<summary>仅有固件包时，使用 esptool 直接分段烧录</summary>

先校验 ZIP 并解压，在包含 `dist/` 的目录执行。以下命令适用于已安装 esptool 4.12.0 的 Python 环境。请核对板型、串口及 `manifest.json` 中的偏移，选择这一方式后无需再执行上面的 `flash.sh`。

```bash
board=core
port=/dev/ttyACM0
fw="dist/$board/production"
python3 -m esptool --chip esp32c3 --port "$port" \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 "$fw/bootloader.bin" \
  0x8000 "$fw/partition-table.bin" \
  0x10000 "$fw/esp32_sync.bin"
```

只有明确要恢复默认配置时，才将最后三组地址和文件替换成 `0x0 "$fw/esp32-sync-merged.bin"`。不要将合并镜像和三个分段一起写入。

</details>

### 3. 检查启动

```bash
./scripts/flash.sh "$board" "$port" monitor
```

监视器只读打开串口，不主动切换 DTR/RTS，按 `Ctrl+]` 退出。启动日志中检查 `sync_output_start`、`network_start` 和 `web_server_start`。若错过启动阶段，可观察每 5 秒一次的 `health` 日志。稳定运行时，两个相隔约 5 秒的快照中，`pps`、`tx`、`seeker_tx` 通常各增加约 5，`gemini_count` 增加约 50。仅 PPS 模式下 `seeker_tx` 保持 0。

## 首次校时与采集

1. **先启动 ESP32。** 初始化完成后立即输出，无需等待热点、浏览器或接收设备。若 Seeker 需要真实日期，暂缓给它上电。
2. **连接热点。** 首次启动时连接 `ESP32_SYNC`，默认无密码。终端提示“无互联网”时保持连接，用浏览器打开 [http://192.168.0.1/](http://192.168.0.1/)。升级后若保留了 NVS，请使用此前保存的热点名称和密码。
3. **设置时间。** 进入“设置 → 统一校准三路输出”，选择“采用浏览器当前时间”，或按 **UTC+8** 手动输入。先确认手机或电脑的系统时钟正确。设备内部和串口报文始终使用 UTC。
4. **等待输出恢复。** 校时会中断三路输出至少 10 秒，建议在采集前完成。待首页恢复运行，确认 `time_pending=false`、`wait_reason=none`、`time_error=ESP_OK`，且 `calibration_count` 增加。检查 GPZDA 的 UTC 日期和秒数连续更新。
5. **启动接收设备并检查原始数据。** 先确认设备采用了预期时间基准，再开始录制。网页上能看到发送计数，只说明 ESP32 端的运行情况。

| 接收端 | 配置与检查 |
|---|---|
| Seeker | 在本项目记录的 ROS1 环境中，用 `roslaunch seeker 1seeker_nodelet.launch time_sync:=false` 关闭主机软件授时，并用 `rosparam get /seeker_node/time_sync` 回读。分别核对 SDK 图像、IMU 和 ROS Header 的日期、递增性及重复时间戳。若仍沿用旧日期，保持已校时的 ESP32 供电，单独重启相机，等待 USB 重新枚举后重开驱动。 |
| MID360 | 排除同一网络上 PTP 主时钟的影响。在 Livox Viewer 中检查 GPS 同步状态，或检查点云包头 `timestamp_type=2`，同时保存原始时间戳。 |
| Gemini 2L | 按下节设置硬件触发。检查实际帧间隔约 100 ms，校时停发时停止触发，恢复后重新出帧。时间戳使用哪个时钟仍需在采集端确认。 |

### Gemini 2L 外部触发

在 Viewer 或采集程序中使用 [Orbbec 硬件触发模式](https://github.com/orbbec/Multi-Device-Synchronization-Example/blob/v2-main/docs/Gemini2Series.md#33-hardware_triggering-mode)，配置如下。

| 参数 | 设置 | 含义 |
|---|---|---|
| 同步模式 | `OB_MULTI_DEVICE_SYNC_MODE_HARDWARE_TRIGGERING` | 等待外部上升沿 |
| `framesPerTrigger` | `1` | 每次触发采集一帧 |
| `trigger2ImageDelayUs` | `0` | 不附加触发延迟 |
| `triggerOutEnable` | `false` | 关闭向下游设备输出触发 |
| 启用的 IR、深度、彩色流 | 统一选支持的 **30 fps** 档位 | 外部输入为 10 Hz，目标实际采集约 10 fps |

为什么不选 10 fps 档位？按 [Gemini 2L 规格书 V1.7 的触发间隔表](docs/GEMINI_2L_SYNC.md#相机配置与-10-hz-触发间隔)，30 fps 档位允许的最小间隔为 80 ms，最高 12 Hz，能接收本项目间隔 100 ms 的触发。10 fps 档位要求至少 250 ms，最高只有 4 Hz。

## 输出时序与报文

### 一个整秒内发生了什么

PPS 负责标记“这一秒从何时开始”，串口报文负责说明“这是 UTC 的哪一秒”。两条报文即使在不同时间发出，也引用同一个 PPS 快照。下表以正常运行、两路串口均启用为例，时间为设计目标，实际延迟需在引脚处测量。

| 相对整秒 | GPIO 与串口事件 |
|---|---|
| 0 ms | 一次写入 `GPIO_OUT_W1TS_REG`，同时拉高 GPIO4、GPIO6、GPIO10。记录本秒序号、UTC 和时间版本，按设置点亮指示灯。 |
| 约 1 ms | GPIO10 拉低，结束相机第 0 个触发脉冲。 |
| 约 5 ms | GPIO4 拉低，通知发送任务将 GPZDA 写入 UART0。 |
| 约 20 ms | 将 GPRMC 写入 UART1。此时 UART0 通常仍在发送，两路硬件可并行工作。 |
| 约 45 / 93 ms | 正常情况下，GPZDA / GPRMC 分别发完。 |
| 100 ms | GPIO6 拉低，GPIO10 发出本秒第 1 个触发。 |
| 200–900 ms | GPIO10 每隔 100 ms 再触发一次，至第 9 个。默认指示灯在约 300 ms 熄灭。 |
| 1,000 ms | 下一秒开始，PPS 序号增加，Gemini 槽位回到 0。 |

[输出驱动](main/sync_output.c)使用 1 MHz 向上计数的 GPTimer，优先级为 3。首次报警设在计数值 1，避开零点。主状态机、Gemini 触发和 LED 共用定时器，每次选择最早的截止时间。相机和 LED 的独立事件不会推进 PPS 序号。

- **按计划整秒排程**。下一次 PPS、GPIO6 的下降沿以及本秒后续相机上升沿都以计划整秒为基准。某次回调的延迟不会直接加到后续每个周期。
- **按拉高后的计数控制短脉冲**。写高后立即读取定时器，GPIO4 和 GPIO10 分别以该读数加 5,000 µs、1,000 µs 安排下降沿。GPIO6 在计划整秒后 100,000 µs 拉低，两种脉宽的计算基准不同。
- **在任务中编码和发送**。中断只传递通道与时间快照，长度为 2 的静态队列还承载校时唤醒。`sync_tx` 任务检查序号、时间版本、发送窗口和硬件 FIFO 空间，再一次写入整条报文。有发送在途时，任务最多等待约 1 ms 就再次检查完成状态。

### Seeker 时间包

应用 1.4.0 默认在 GPIO5 发送 **GPZDA，9600 8N1，无流控**。旧版 115200 二进制时间包已移除，接收程序和解析脚本需要同步更新。以下是未校时首秒的实际编码，末尾的 `\r\n` 表示两个字节 `0D 0A`。

```text
$GPZDA,000000.00,01,01,2026,00,00*60\r\n
```

字段依次为 UTC 时间 `hhmmss.00`、日、月、四位年份和两个固定为 `00` 的本地时区字段。包含 CRLF 共 38 字节，按每字节 10 位计算，传输时间约 39.58 ms。关闭 `CONFIG_SYNC_SEEKER_TIME_PACKET` 后，GPIO4 仍输出 5 ms PPS，GPIO5 保持空闲高电平，`seeker_uart.enabled=false`，最近报文为空，发送计数为 0。

### MID360 时间包

GPIO7 使用 **GPRMC，9600 8N1，无流控**。以下示例与上面的 GPZDA 对应同一个整秒。

```text
$GPRMC,000000.000,A,0000.0000,N,00000.0000,E,0.00,0.00,010126,,,A*6A\r\n
```

UTC 时间格式为 `hhmmss.000`，日期为 `ddmmyy`。包含 CRLF 共 70 字节，传输时间约 72.92 ms。状态 `A`、零坐标、零速度和零航向仅用于生成模拟授时报文，不能作为真实定位数据。

两种报文都按 NMEA 格式校验。取 `$` 和 `*` 之间的所有 ASCII 字节（含逗号、不含两个分隔符）逐字节异或，将结果写成两位大写十六进制数。实现见 [sync_core.c](main/sync_core.c) 中的 `sync_format_zda()` 和 `sync_format_rmc()`。

### 发送窗口与丢弃条件

| 通道 | 提交条件 | 引脚测量重点 |
|---|---|---|
| Seeker | GPIO4 已拉低，沿后至少 5,000 µs，且相对**计划整秒**偏移小于 99,900 µs | GPIO5 首个起始位在 GPIO4 下降沿之后，报文标识刚过去的整秒 |
| MID360 | 相对**拉高后读取的计数**延迟 10,000–49,900 µs，目标 20,000 µs | GPIO7 首个起始位相对 GPIO6 上升沿在 10–50 ms 内 |

两路都预留 100 µs 给检查和写入。已过期、序号或时间版本不匹配、队列已满、串口忙或 FIFO 空间不足时，固件丢弃相应报文，不在后续周期补发。`tx_delay_us` 记录软件提交时刻与共沿后计数的差，无法替代引脚首位测量。

## 校时与故障处理

### 校时期间为什么会停发

如果直接在高脉冲或串口报文中途切换日期，接收端可能把旧边沿与新时间对应起来。固件先结束当前周期中必须完成的输出，再切换时基。改变 Wi-Fi 或 LED 设置不会触发这段停发。

| 阶段 | `wait_reason` | 输出和状态变化 |
|---|---|---|
| 启动 | `boot` | 等待首次报警。正常启动没有额外 10 秒等待。 |
| 正常输出 | `none` | `running=true`，每秒形成新的 PPS 快照。 |
| 收到校时请求 | `drain` | `time_pending=true`。取消尚未开始的相机触发，保留当前高脉冲，等待 PPS、相机脉冲结束及本周期报文完成或丢弃。输出已空闲时可直接进入下一阶段。 |
| 等待新整秒 | `time` | 两个串口已空闲，安装新时间基准，`generation` 增加。静默至少 10 秒，向上对齐新的 UTC 整秒。 |
| 恢复 | `none` | 新时间的第一个 PPS 与相机槽位 0 同时开始，`time_pending=false`，`calibration_count` 增加。 |

设备记录收到请求时的定时器值，计入排队、等待当前输出结束和静默期间经过的时间。静默通常为 10 到不足 11 秒，请求到恢复的总时长还包含前面的等待。网页显示的时钟在此期间继续推进。浏览器时钟、请求到达前的网络延迟和板载晶振漂移都会影响绝对 UTC 精度。

校时未结束时重复提交将收到 `409`。若等待后的目标整秒超过 2099 年末，`time_error` 会报告错误，时基切换失败。读取 `running`、`time_pending`、`time_error` 和计数变化共同判断结果，不要只看 HTTP `202` 或倒计时。

### 何时需要重启

PPS 主状态机或 Gemini 定时事件迟到超过 5 ms、关键计数读取或重新设置报警失败、在途 UART 超过 150 ms 仍未完成，均可使输出引擎停机。固件拉低 GPIO4、GPIO6、GPIO10，熄灭指示灯，停止调度，`running=false`。LED 单独延迟熄灭不会触发这项保护。

故障时先保存 `/api/status` 和串口日志，再排查并重启。保存 LED 设置不会重新启动输出。热点或网页初始化失败则可能出现相反情况，即网页不可用，PPS 仍然运行。

## 网页与持久化设置

网页资源编译进固件，无需外部网络。**首页**显示 UTC、UTC+8、PPS 序号、两路报文、相机触发和异常计数。**设置**提供 Wi-Fi、时间和板载灯控制。**帮助**提供接线和排查说明。页面在每次状态请求结束约 250 ms 后再次轮询，毫秒时钟由快照插值，断连后停止推算。短至 1 ms 的脉冲通常无法靠网页轮询直接看到。

| 项目 | 默认值与范围 | 何时生效 |
|---|---|---|
| 热点名称 | `ESP32_SYNC`，有效 UTF-8，1–32 **字节**，不含 ASCII 控制字符 | 保存约 1.2 秒后重启热点，按新配置重连 |
| 密码 | 默认开放，启用 WPA2 时为 8–63 个可打印 ASCII 字符 | 可保留、替换或清空，接口不返回明文 |
| 网络 | 2.4 GHz，信道 1，地址及网关 `192.168.0.1`，掩码 `255.255.255.0` | DHCP 地址池 `192.168.0.100–150`，最多 4 个客户端，不转发互联网流量 |
| PPS 指示灯 | 默认 300 ms，可设 0–999 整数毫秒，0 关闭 | 保存成功后的下一次 PPS 生效，当前亮灯仍按原时长结束 |
| 设备时间 | UTC 2000–2099 年，网页手动输入按 UTC+8 解析 | 校时后统一恢复，重启后回到固定起点 |

热点没有独立的管理员账号，接入热点的客户端可调用配置接口。建议首次设置时为热点添加密码。修改 Wi-Fi 失败时，固件尝试恢复上一份无线配置和存储记录，可查看 `ap_error` 及串口回退日志。只修改 LED 不会断开热点，接近 1 秒的亮灯时长也不保证固定的灭灯间隙。

NVS 的 `sync` 命名空间分别用 `wifi_v1` 和 `led_ms_v1` 保存网络与亮灯时长。LED 先写入并提交 NVS，再更新运行配置。若保存请求超时，请重新连接并回读配置。启动时若 NVS 空间耗尽或版本不兼容，固件会记录日志并重置该分区。若存储仍不可用，固件尝试用默认亮灯时长启动同步输出，跳过热点和网页初始化。

<details>
<summary>查看历史网页截图和本机预览方式</summary>

当前界面可用 Python 3 在本机预览。运行后打开 [http://127.0.0.1:18765/](http://127.0.0.1:18765/)，按 `Ctrl+C` 退出。预览服务使用模拟 API，不连接开发板，不复现硬件时序或真实校时停发。

```bash
python3 tests/preview_server.py
```

以下为早期模拟页面，旧版协议字段与当前版本有差异。

![历史双协议状态页模拟界面](docs/dual-protocol-preview.png)

[移动端预览](docs/dual-protocol-mobile-preview.png) · [历史双 GPRMC 页面](docs/web-preview.png) · [指示灯设置示意](docs/led-settings-preview.png)

</details>

## HTTP 接口

基地址为 `http://192.168.0.1`，端口 80。以下示例在已连接开发板热点的终端运行，`--noproxy '*'` 避免把设备请求发往系统代理。网页与脚本使用同一组[HTTP 处理器](main/web_server.c)。

### 读取状态和配置

```bash
base=http://192.168.0.1
curl --noproxy '*' -fsS "$base/api/status" | python3 -m json.tool
curl --noproxy '*' -fsS "$base/api/config" | python3 -m json.tool
```

`GET /api/config` 返回 `ssid`、`password_set`、`applying` 和 `led_duration_ms`。`GET /api/status` 返回完整快照，字段按以下方式解读。

| 字段或对象 | 如何使用 |
|---|---|
| `board`、`version` | 应用报告的编译板型 `CORE` 或 `SuperMini` 和应用版本。不能用它自动识别 PCB。 |
| `utc_ms`、`uptime_ms`、`time_source` | 当前 Unix 毫秒时间、定时器运行毫秒数、时间来源（`boot` / `browser` / `manual`）。校时可使 UTC 前跳或后跳，观察连续运行时间用 `uptime_ms`。 |
| `running`、`wait_reason`、`resume_in_ms` | 引擎健康状态、等待阶段和距预定 PPS 的剩余毫秒数。仅 `boot`、`time` 阶段显示向上取整的剩余时间。`running=true` 也可能正在正常停发等待。 |
| `time_pending`、`time_error`、`generation`、`calibration_count` | 请求是否仍在处理、错误名、时基版本、已在新整秒恢复的校时次数。 |
| `pps` | `sequence` 为共同上升沿序号，`utc_ms` 为该沿标识的 UTC 整秒，`pins=[4,6]`。兼容字段 `high`、`high_us` 只描述 GPIO6。 |
| `seeker_uart` | GPIO5 的 GPZDA。`enabled` 表示是否发送，`packet_size=38`，`sec` 为 UTC 整秒，`nsec=0`。`last_sentence` 取代了旧版的 `last_packet_hex`。 |
| `uart` | 保留历史对象名，专指 GPIO7 的 MID360 GPRMC。`utc_ms` 是最近提交报文对应的整秒。 |
| `gemini_trigger` | `enabled`、`pin`、`period_us`、`high_us`、`high` 描述配置和驱动状态。`count` 累计上升沿，`pps_sequence`、`pulse_index`（0–9）、`generation` 标识最近触发。首次触发前先看 `count`。 |
| `led` | `pin`、`on`、`duration_ms` 分别为引脚、驱动状态和下一次亮灯采用的时长。 |
| `counters` | `dropped`、`queue_drops`、`tx_errors` 为两路串口合计。队列丢弃已计入 `dropped`。`timer_faults` 记录引擎故障，`max_alarm_late_us` 记录定时事件最大响应迟到量。 |
| `ap_applying`、`ap_error` | 热点是否正在应用配置、最近一次应用或保存的错误名。 |

两个串口对象均提供 `protocol`、`pins`、`baud`、`pps_pin`、`pps_high`、`pps_high_us`、`target_delay_us` 和 `tx_delay_us`，以及独立的 `dropped`、`queue_drops`、`tx_errors`。`high` 和 `pps_high` 都是软件驱动快照，不能用来判定物理引脚电压或接收端锁定状态。

**读数示例**。假设正在输出第 101 秒，距离共沿约 10 ms。此时 `pps.sequence` 已是 101，`seeker_uart.sequence` 可能已是 101，`uart.sequence` 仍是 100。两路 `count` 也可能都只有 100。原因是 `sequence`、`generation` 和 `last_sentence` 在写入 FIFO 时更新，`count` 要等硬件发送完才增加。持续观察多个周期，并检查丢弃和错误计数是否增长。

### 提交设置

POST 正文为 1–1,024 字节的 JSON 对象。`Content-Type` 接受 `application/json` 或 `application/json; charset=utf-8`。若带 `Origin`，须为 `http://192.168.0.1` 或 `http://192.168.0.1:80`。禁止重复键、额外字段、空字符和超过 4 层的嵌套。

| 请求 | 必需字段 | 成功响应 |
|---|---|---|
| `POST /api/time` | `utc_ms` 为 946684800000–4102444799999 的整数，`source` 为 `browser` 或 `manual`。两种来源都传 UTC 毫秒。 | `202`，等待校时完成 |
| `POST /api/config` | `ssid` 和 `password_action`。`keep` 保留密码，`clear` 清空密码，仅 `replace` 要求另传 `password`。 | `202`，等待热点重启并重连 |
| `POST /api/led` | 唯一字段 `led_duration_ms`，0–999 的整数 | `200`，返回保存的时长和消息 |

下面三条操作按需单独执行。校时会使输出暂时中断，修改热点会断开当前网络。校时示例从当前主机读取时间，请先核对主机时钟。

```bash
base=http://192.168.0.1

# 使用主机当前 UTC 毫秒校时
utc_ms=$(python3 -c 'import time; print(time.time_ns() // 1000000)')
curl --noproxy '*' -i -H 'Content-Type: application/json' \
  -d "{\"utc_ms\":$utc_ms,\"source\":\"manual\"}" "$base/api/time"

# 设置下一次 PPS 的亮灯时长
curl --noproxy '*' -i -H 'Content-Type: application/json' \
  -d '{"led_duration_ms":300}' "$base/api/led"

# 修改热点名称，保持原密码
curl --noproxy '*' -i -H 'Content-Type: application/json' \
  -d '{"ssid":"ESP32_SYNC","password_action":"keep"}' "$base/api/config"
```

| 响应码 | 检查项 |
|---|---|
| `400` | JSON 格式、字段名、类型、日期范围、SSID 字节数和密码规则 |
| `403` / `415` | 请求来源 / 媒体类型不匹配 |
| `408` / `413` | 正文接收不完整 / 为空或超出长度限制 |
| `409` | 已有校时请求、输出引擎停止，或上一份 Wi-Fi 配置仍在应用。先读状态再决定是否重试。 |
| `500` | 存储或服务端错误。查看返回的 `message` 和日志，LED 保存失败时运行配置保持不变。 |

## 源码构建与配置

### 使用仓库脚本

建议使用 Linux、Docker、Git 和 Python 3。主机测试还需要支持 ASan/UBSan 的 C 编译器和 Node.js（CI 使用 24）。[构建脚本](scripts/build.sh)通过 [board.sh](scripts/board.sh) 固定 `espressif/idf:v5.5.5` 的镜像摘要，指定 `IDF_TARGET=esp32c3`，以当前用户的 UID/GID 运行。编译缓存位于临时容器的 `/tmp/esp32-sync-ccache`，项目构建目录保留在主机。

从默认分支开始开发时，在空目录执行以下命令。已有本地仓库时，从项目根目录直接执行测试与构建即可。

```bash
git clone https://github.com/gloryhry/ESP32-SYNC.git
cd ESP32-SYNC
./scripts/test.sh
./scripts/test-http.sh
./scripts/build.sh core
./scripts/build.sh supermini
```

两种板型可以单独构建。脚本执行 `idf.py build size`、检查链接产物、调用 esptool 合并镜像并写入清单。更改网页资源也需要重新编译和烧录。脚本会更新同板型同用途的打包文件，若需回退，请先保存原来的完整目录。

### 编译选项

[通用默认配置](sdkconfig.defaults)与[板型默认配置](boards/)共同生成 `build-<板型>/production/sdkconfig`。已有的构建目录会保留其配置。根目录的旧 `sdkconfig` 不控制脚本构建，最终值应以包内 `sdkconfig.json` 为准。

| 配置 | 默认值 | 用途 |
|---|---|---|
| `CONFIG_SYNC_BOARD_CORE` / `CONFIG_SYNC_BOARD_SUPERMINI` | 由 `core` 或 `supermini` 选择 | 决定指示灯、日志和部分 Wi-Fi 启动策略。板型与配置不符时 [CMake 校验](boards/validate.cmake)会阻止构建。 |
| `CONFIG_SYNC_SEEKER_TIME_PACKET` | `y` | 在 `ESP32 SYNC outputs` 中关闭 `Send Seeker GPZDA sentences on GPIO5`，即可使用仅 PPS 模式。 |
| `CONFIG_SYNC_WIFI_TX_POWER_QDBM` | `34`，可设 8–80 | 每单位 0.25 dBm，默认请求上限 8.5 dBm。驱动可进一步限制，查看串口 `AP TX power` 的实际回读值。 |
| `CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG` / `CONFIG_ESP_CONSOLE_SECONDARY_NONE` | 均为 `y` | 保留 USB 控制台，避免应用日志占用 Seeker 的 UART0。 |

要在 Docker 中调整某块板的配置，先按上节完成该板构建，再在仓库根目录的 Bash 终端运行以下命令。保存并退出 `menuconfig` 后重新构建。选项定义见 [Kconfig.projbuild](main/Kconfig.projbuild)。

```bash
board=core
source scripts/board.sh "$board"
docker run --rm -it --user "$(id -u):$(id -g)" \
  -e IDF_TARGET=esp32c3 -e CCACHE_DIR=/tmp/esp32-sync-ccache \
  -v "$PWD:/project" -w /project "$idf_image" \
  idf.py -B "/project/build-$board/production" \
  -D SYNC_BOARD="$board" -D SDKCONFIG="/project/build-$board/production/sdkconfig" \
  -D SDKCONFIG_DEFAULTS="/project/sdkconfig.defaults;/project/boards/$board.defaults" menuconfig
./scripts/build.sh "$board"
```

直接使用原生 ESP-IDF 的步骤见[部署教程第 11 节](docs/BUILD_AND_DEPLOY.md#11-可选的原生-esp-idf-构建方法)。定时器和串口代码依赖 C3 寄存器、UART LL 接口和特定编译器生成的指令，升级 SDK 后要重新验证反汇编与实物时序。

### 构建产物与 Flash 布局

以 CORE 为例，`build-core/production/` 保留 ELF、编译配置及构建缓存，`dist/core/production/` 是可交付的固件包。两块板均使用 DIO、80 MHz、4 MB Flash，[分区表](partitions.csv)只有一个 2 MiB 的 factory 应用分区，没有 OTA 分区。

| 起始地址 | 文件或分区 | 用途 |
|---|---|---|
| `0x0000` | `bootloader.bin` | 二级引导程序 |
| `0x8000` | `partition-table.bin` | 分区表 |
| `0x9000` | `nvs`，大小 `0x6000` | 保存网络、指示灯等设置，常规分段升级跳过 |
| `0xF000` | `phy_init`，大小 `0x1000` | PHY 初始化分区 |
| `0x10000` | `esp32_sync.bin` | 生产应用，分区大小 `0x200000` |

- `manifest.json` 记录目标、板型、用途、应用版本、SDK 镜像摘要、Flash 参数、各镜像偏移与 SHA-256。`sdkconfig.json` 保存实际编译配置，`flash_args` 与 `flasher_args.json` 保存烧录参数。
- `pps-disassembly.txt` 保存关键函数反汇编与静态检查结果。`esp32-sync-merged.bin` 从 `0x0` 连续写入，跨过 NVS 区域，但不会擦除整片 4 MB Flash。
- 生产包与独立热点诊断包分别存放在 `production/` 和 `ap-probe/`。回退时选择同一板型、同一次构建产生的完整分段包，避免混用 bootloader、分区表和应用。

## 工程结构与测试

### 从上电到输出

[app_main.c](main/app_main.c) 先初始化设置，再启动同步引擎和健康日志，随后启动网络与 HTTP 服务。CORE 在同步定时器启动后额外等待 150 ms 才初始化 Wi-Fi，尽量避开首秒两个串口的提交窗口。CORE 优先使用 20 MHz 带宽，仅在开机时对 `esp_wifi_start()` 失败最多重试两次，每次间隔 500 ms。功率设置失败会停止热点并记录错误。

| 源码入口 | 职责 |
|---|---|
| [sync_core.h](main/sync_core.h) / [sync_core.c](main/sync_core.c) | 时序常量、主状态机、UTC 换算、重新对齐整秒、LED 截止时间、NMEA 编码与参数校验 |
| [sync_output.c](main/sync_output.c) | GPTimer 中断、GPIO 原子写入、相机槽位、双串口提交、校时等待与故障停机 |
| [core_log.c](main/core_log.c) / [引导日志钩子](bootloader_components/core_console/hooks.c) | CORE 的应用与引导日志。应用通过 GPIO21 异步输出，队列拥塞时丢弃日志，查看 `log_drops`。 |
| [settings.c](main/settings.c) / [network.c](main/network.c) | NVS 初始化与恢复、LED 保存、热点与 DHCP、Wi-Fi 异步切换和失败回退 |
| [web_server.c](main/web_server.c) / [main/web](main/web/) | 五个 API 操作及首页、CSS、JavaScript、时间转换脚本四个静态资源 |
| [package_firmware.py](scripts/package_firmware.py) / [verify_package.py](scripts/verify_package.py) | 生成独立固件包，检查实际编译板型、用途、芯片、分段偏移与摘要 |
| [diagnostics/softap](diagnostics/softap/) | 独立热点诊断应用，隔离生产固件的输出、网页及保存的 Wi-Fi 配置 |

### 测试覆盖

| 执行入口 | 覆盖范围 |
|---|---|
| [test.sh](scripts/test.sh) 的 C 测试 | [核心时序](tests/test_core.c)、[实际中断和发送逻辑](tests/test_output.c)、[设置](tests/test_settings.c)、[网络](tests/test_network.c)及[热点诊断](tests/test_ap_probe.c)。覆盖双板、Seeker 开关、10,000 个 PPS 周期与 100,000 个相机脉冲、队列积压、超时和校时恢复。硬件及部分 SDK 调用由主机替身提供。 |
| [test.sh](scripts/test.sh) 的网页与打包测试 | [时间转换](tests/test_time.cjs)、[页面交互](tests/test_led_ui.cjs)、[固件包](tests/test_package_firmware.py)。检查跨日与闰日、保存竞态、通信恢复、板型错配、合并失败时保留旧包等。 |
| [test-http.sh](scripts/test-http.sh) | 在固定 SDK 镜像内使用真实 cJSON 和 [HTTP 测试](tests/test_http.c)，覆盖双板的路由、分段接收、参数边界、密码保护和错误响应。 |
| [build.sh](scripts/build.sh) → [check_iram.py](scripts/check_iram.py) | 从 ELF 检查项目中断路径的直接引用、IRAM/ROM 入口、共沿及 LED 寄存器写入、串口使能前的空闲高电平预置。检查范围不含全部 SDK 内部路径或间接调用。 |

## 自动构建与版本发布

[GitHub Actions 工作流](.github/workflows/firmware.yml) 使用 Ubuntu 24.04 运行器。测试任务和两块板的构建任务并行执行，各板分别校验烧录分段及合并镜像的摘要。

| 触发方式 | 产物 |
|---|---|
| 推送到 `master` 或 `main` | 在[运行记录](https://github.com/gloryhry/ESP32-SYNC/actions/workflows/firmware.yml)的 Artifacts 中保存两份生产固件及许可证 |
| 推送 Git 标签 | 重新运行测试和双板构建。全部成功后下载本次产物，核对标签提交及两板版本，发布两个 ZIP 和对应版本的 `SHA256SUMS` |

[发布脚本](scripts/prepare_release.sh)将附注标签的标题和正文写入中文说明，保留最近可达的上一标签以来最多 50 条提交标题，并链接到完整差异、对应源码和烧录教程。首次发布列出最近提交。Git 标签不会自动修改 [CMakeLists.txt](CMakeLists.txt) 中的应用版本。

首版可核对 [master 构建](https://github.com/gloryhry/ESP32-SYNC/actions/runs/52431450180)、[标签构建与发布](https://github.com/gloryhry/ESP32-SYNC/actions/runs/52431842979)和 [v0.0.1 发布说明](https://github.com/gloryhry/ESP32-SYNC/releases/tag/v0.0.1)。自动打包的 `hardware_acceptance` 为 `NOT_RUN`，实板结果以对应硬件、固件摘要和测试记录为准。


## 验收方法与实测结果

### 如何判断三路同步是否生效

| 检查层级 | 建议操作 | 能判断什么 |
|---|---|---|
| 固件包 | 核对 ZIP、`manifest.json`、板型和各镜像 SHA-256 | 文件是否完整、目标配置是否一致 |
| 发送端软件 | 连续读取健康日志和 `/api/status`，对比计数增量、校时阶段及异常 | 固件是否调度、提交并完成发送，是否发生丢弃或停机 |
| 物理波形 | 同时采集 GPIO4、5、6、7、10，解码两个 UART。记录测量点、阈值、通道偏差、最小值与最大值 | 共沿差、周期、脉宽、起始位偏移和实际报文内容 |
| 接收端 | 对照设备锁定状态、SDK 原始时间、ROS Header、雷达包头和相机实际帧间隔 | 设备是否采纳时间、是否丢帧、重复或回退，以及锁定状态是否符合要求 |

按[验收计划](docs/ACCEPTANCE.md#稳定输出测量)，建议以至少 20 MHz 采样率连续采集 30 分钟，覆盖空闲、网页并发访问、修改设置和热点重连。目标包括开发板端 GPIO4 与 GPIO6 对应上升沿差 **≤1 µs**、两路周期 **1,000 ms ±1 ms**，以及 GPIO7 首位位于沿后 **10–50 ms**。把主动校时的停发区间单独标注。上述数值是验收目标，不能从定时器分辨率或一次寄存器写入直接推算出达标结论。

### 已有证据与待验项目

- **CORE 与 Seeker，应用 1.4.0**。[2026-12-28 联调记录](docs/verification/2026-12-28-seeker-gpzda.md)中，运行时跨月校时约 210 秒后，相机仍沿用旧日期。保持 ESP32 已校时，单独断电重启 Seeker 后，SDK 图像、IMU 和 ROS 四路鱼眼及 IMU 均采用新 UTC。
- **时间戳质量仍需检查**。同轮 ROS 采集持续 45.15 秒，四路鱼眼各出现 169 次相邻时间戳重复，8,833 条 IMU 样本无重复或回退，前向视差没有样本。没有相机内部 chronyd 锁定状态或同步口波形，无法据此确认 PPS 锁定和相位精度。
- **板型与版本要对应**。[CORE 1.3.0 记录](docs/verification/2026-12-28-core.md)验证了当时的启动、热点、指示灯和发送端运行，使用的是旧版 Seeker 报文。SuperMini 的本版实板、MID360 和 Gemini 2L 接收端、完整波形压力测试仍待验收。历史烧录记录中的应用摘要只标识各次被测镜像。

## 故障排查与恢复

建议先保留板型、版本、固件包摘要、串口日志、`/api/status` 和接收端原始数据，再决定是否改配置或重新烧录。

| 现象 | 优先检查 |
|---|---|
| 烧录脚本拒绝固件包 | 检查 `core` / `supermini`、`production` / `ap-probe`、清单与实际文件。重新下载或构建完整包，不要手工改清单绕过检查。 |
| 无法连接串口 | 确认 USB 线支持数据、端口未占用且权限正确。必要时按住 BOOT，按下并松开 RESET，再松开 BOOT，等待重新枚举并核对端口。 |
| 打开日志后设备似乎重启 | 使用项目的 `monitor`，查看 `uptime_ms` 是否归零和是否出现启动日志。部分工具打开串口时会改变 DTR/RTS。 |
| 看不到热点 | 检查是否使用了已保存的 SSID，再看 `settings_init`、`network_start`、`AP_START`、BSSID 和功率回读。一次漏扫无法确定故障原因。 |
| 已连热点但网页打不开 | 确认地址在 `192.168.0.0/24`，保持无互联网连接，使用 HTTP，排除代理、VPN 和同网段路由冲突。检查 DHCP、`web_server_start` 与 `/api/status`。 |
| 校时后没有脉冲或返回 `409` | 先看 `running` 与 `wait_reason`。`drain`、`time` 期间等待恢复，若 `running=false` 则保存故障计数和日志后重启。 |
| GPIO4 有 PPS 但没有串口报文 | 查看 `seeker_uart.enabled`。开启时核对 GPIO5 → RX、共地、9600 8N1、GPZDA 格式及该通道的丢弃计数。 |
| 相机时间不正确或触发数不足 | Seeker 检查 UTC 日期、开机顺序和软件授时设置。Gemini 核对同步口电平、硬件触发模式、30 fps 档位和实际接收帧率。 |
| 发送或队列丢弃计数增长 | 分别检查 `seeker_uart` 与 `uart` 的 `tx_delay_us`、`queue_drops`、`tx_errors`。将异常时刻与启动、无线重连和波形记录对照。 |

### 忘记热点密码

**以下操作会擦除整个 NVS 分区，同时重置热点和指示灯时长。** 仅在需要恢复默认配置时使用。示例以 CORE 和 `/dev/ttyACM0` 为例，执行前核对实际设备。

```bash
./scripts/flash.sh core /dev/ttyACM0 reset-network
```

脚本从 `0x9000` 擦除 `0x6000` 字节。断电重启开发板后，连接默认开放热点 `ESP32_SYNC`，重新设置密码、指示灯并校时。

### 使用独立热点诊断固件

生产固件的无线问题可按 [Wi-Fi 诊断指南](docs/WIFI_DIAGNOSIS.md)逐步排查。下列诊断流程会**替换生产应用并中断三路同步**。先确认手头有可恢复的同板型生产包。若只需要构建诊断包，执行第一条即可。

```bash
./scripts/build-ap-probe.sh core
./scripts/flash-ap-probe.sh core /dev/ttyACM0 flash
./scripts/flash-ap-probe.sh core /dev/ttyACM0 monitor
```

诊断应用使用独立的开放热点 `ESP32_SYNC_DIAG`，不运行生产同步输出或 HTTP 服务，不读取生产热点配置，也不会在 NVS 初始化失败时自动擦除分区。通过串口回读 IP、连接和 DHCP 事件。诊断结束后退出监视器，用 `./scripts/flash.sh core /dev/ttyACM0 flash` 恢复生产包，再检查版本、配置和 UTC。

## 版本记录

以下使用固件应用版本。历史记录保留当时的接线、协议、实测条件与结论，部署当前版本时请以本文前面的参数为准。

| 应用版本 | 主要变化与验证记录 |
|---|---|
| **1.4.0** | [Seeker 改用 9600 8N1 GPZDA，GPIO4 高电平缩短至约 5 ms，补充 SDK 和 ROS 实机联调](docs/verification/2026-12-28-seeker-gpzda.md) |
| **1.3.0** | [适配 CORE 与 SuperMini，区分板载灯、日志通道、启动策略和固件包](docs/verification/2026-12-28-core.md) |
| **1.2.0** | [新增 Gemini 2L 10 Hz 触发](docs/verification/2026-11-13-gemini-trigger.md)，[更新接线及网页帮助并回读验证](docs/verification/2026-11-23-gemini-sync-flash.md) |
| **1.1.6** | [恢复下降沿入队和双 UART 任务发送，修复 GPIO5/7 接管前的空闲电平](docs/verification/2026-10-27-fall-tx-idle.md) · [硬件输出方案比较](docs/verification/2026-10-27-gpio-hardware-comparison.md) |
| **1.1.5** | [试验在共同上升沿回调中提交 Seeker 报文](docs/verification/2026-10-27-seeker-rise-isr.md) · [当时的烧录与验证](docs/verification/2026-10-27-seeker-rise-flash.md) |
| **1.1.4** | [恢复默认发送 Seeker 时间包](docs/verification/2026-10-27-seeker-restore-flash.md) |
| **1.1.3** | [取消上电后额外 10 秒等待，保留校时停发](docs/verification/2026-10-27-immediate-start-flash.md) |
| **1.1.2** | [Seeker 默认仅 PPS 的历史版本](docs/verification/2026-10-27-seeker-pps-only-flash.md) |
| **1.1.1** | [启动及校时等待机制验证](docs/verification/2026-10-26-wait-10s-flash.md) |
| **1.1.0 及早期记录** | [双协议烧录](docs/verification/2026-10-26-dual-protocol-flash.md) · [旧协议核对](docs/verification/2026-10-26-seeker-protocol-audit.md) · [Seeker Header 观测](docs/verification/2026-10-26-seeker-header-sync.md) · [热点恢复](docs/verification/2026-10-24-wifi-recovery.md) |

## 许可证

本项目采用 [GNU Affero General Public License 第 3 版](LICENSE)（`AGPL-3.0-only`）。第三方组件沿用各自的许可证。
