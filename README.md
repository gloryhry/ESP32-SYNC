# ESP32 SYNC — ESP32-C3 SuperMini 双路同步输出

原生 ESP-IDF **v5.5.5** 固件，应用版本 **1.1.6**。两路 PPS 使用同一 GPTimer 和一次 GPIO 寄存器写入；第一路 Seeker 默认输出 GPIO4 PPS 与 GPIO5 二进制时间包，第二路 GPIO7 使用 UART1 发送 MID360 GPRMC。

**默认输出（2026-10-27）：Seeker 使用 1.1.4 的 PPS + 时间包发送方案，GPIO5 在 PPS 下降沿后以 115200 8N1 发送 24 字节二进制时间包；MID360 保持 PPS + 9600 8N1 GPRMC，目标上升沿后 20 ms 开始发送。初始化完成后立即开始输出。`CONFIG_SYNC_SEEKER_TIME_PACKET=y` 默认启用；需要仅 PPS 时，可在 ESP-IDF `menuconfig` → `ESP32 SYNC outputs` 关闭该选项，重新编译并烧录后生效；它不属于网页或 NVS 设置。**

历史版本 **1.1.1** 已重新编译并通过 `/dev/ttyACM0` 分段烧录。启动等待 10 秒；网页校时完整结束当前输出后停发至少 10 秒，再于新 UTC 整秒恢复。真实 HTTP 已验证启动静默、两种校时来源的停发/恢复和重复请求 409，异常为 0，原蓝灯 200 ms 设置保留，见 [本次烧录与 10 秒等待验证](docs/verification/2026-10-26-wait-10s-flash.md)。历史双协议烧录见 [1.1.0 记录](docs/verification/2026-10-26-dual-protocol-flash.md)，Wi-Fi 故障背景见 [诊断说明](docs/WIFI_DIAGNOSIS.md)。物理波形与 Seeker/MID360 接收端仍需验收；先前 Seeker 原始 Header 未采用 ESP32 UTC 的现象见 [Header 记录](docs/verification/2026-10-26-seeker-header-sync.md)，本次未复测接收端。

历史版本 **1.1.2** 已重新编译并通过 `/dev/ttyACM0` 分段烧录，启动版本和 ELF 匹配；串口观测中 PPS/MID360 持续输出、Seeker 时间包计数始终为 0，异常为 0，原蓝灯 200 ms 设置保留。见 [本次烧录记录](docs/verification/2026-10-27-seeker-pps-only-flash.md) 和 [验收记录](docs/ACCEPTANCE.md)。物理波形和接收端仍待验收。

历史版本 **1.1.3** 已取消上电后的 10 秒等待，初始化完成即开始 PPS 和已启用的数据输出；网页校时后的至少 10 秒停发保持不变。已完成回归、编译、分段烧录和真实串口/HTTP 检查，启动约 5 秒时 PPS/MID360 已各发送 5 次，Seeker 时间包仍关闭、异常为 0。见 [立即启动版本烧录记录](docs/verification/2026-10-27-immediate-start-flash.md)。

历史版本 **1.1.4** 已恢复 Seeker 时间包默认发布，保留上电立即输出；已完成回归、构建和分段烧录，真实 HTTP 确认 enabled=true、发送计数增长，3 份在线时间包的 CRC 与时间字段匹配。MID360 记录 1 次丢弃且后续未增加，烧录前也有 1 次；详情见 [Seeker 恢复发布记录](docs/verification/2026-10-27-seeker-restore-flash.md)。

历史版本 **1.1.5** 将 Seeker 发送提前至共同上升沿回调内，已重新编译并通过 `/dev/ttyACM0` 分段烧录；启动版本/ELF、在线时间包 CRC 和 Wi-Fi/蓝灯设置回读通过。16 份健康快照记录 Seeker 软件提交延迟 13 µs，Seeker 无丢弃；MID360 启动阶段累计丢弃 1 帧、观察至 80 秒未增加。详见 [烧录记录](docs/verification/2026-10-27-seeker-rise-flash.md)；实现、回退包和物理/接收端待测项目见 [软件验证记录](docs/verification/2026-10-27-seeker-rise-isr.md)。本地 `fast_livo2` 参考在下降沿后唤醒用户态发送；本版是已选择的提前发送策略，接收端兼容性仍需实测。

本版 **1.1.6** 恢复 1.1.4 的下降沿入队、双通道队列和任务发送逻辑，并在 GPIO5/7 配成输出之前预置串口空闲高电平，覆盖两个 UART 初始化至信号接管的窗口。原协议、校时、立即启动和 HTTP/NVS 接口保持；回归、构建、烧录及物理验收状态见 [本次回退与 TX 初始化修复记录](docs/verification/2026-10-27-fall-tx-idle.md)。

首次部署请阅读 [ESP32-C3 编译与部署完整教程](docs/BUILD_AND_DEPLOY.md)，包含环境安装、编译、USB 烧录、后台配置、Seeker/MID360 接线、升级恢复和故障排查。

## 接线

| 功能 | SuperMini 引脚 | 接收端 |
|---|---|---|
| 第一路 PPS | GPIO4 | Seeker PPS 输入 |
| 第一路二进制 TX | GPIO5 | 默认启用，接 Seeker 时间同步串口 RX，115200 8N1 |
| 第二路 PPS | GPIO6 | MID360 第 8 脚（PPS） |
| 第二路 GPRMC TX | GPIO7 | MID360 第 10 脚（GPS 输入） |
| 板载蓝灯 | GPIO8（低电平点亮） | PPS 上升沿指示，无需外接 |
| 信号地 | GND | 两台设备分别连接 GND |

```text
                   ESP32-C3 SuperMini
                   ┌─────────────────┐
       USB 供电 ────┤ USB             │
                   │ GPIO4 ──────────┼── PPS   Seeker
                   │ GPIO5 ──────────┼── RX    Seeker（115200）
                   │ GPIO6 ──────────┼── PPS   MID360（8）
                   │ GPIO7 ──────────┼── GPS   MID360（10）
                   │ GND ────────────┼── GND   A、B 共地
                   └─────────────────┘
```

所有输出为 **3.3V TTL**。接收设备需要各自合规的独立电源；不要由开发板 3V3 引脚给接收设备供电。不要连接 RS-232 或 5V 电平。采用短线、可靠共地、尽量一致的两路长度和负载。开发板输出引脚处的对齐指标不包含线缆传播和雷达内部处理延迟。

Seeker 默认连接 GPIO4 PPS、GPIO5 时间同步串口 RX 与 GND，接头编号按相机资料核对。MID360 引脚号以 [Livox Mid-360 官方手册](https://www.livoxtech.com/mid-360/downloads) 中机身接口图的观察方向为准，面对线缆插头和焊接面可能互为镜像；按连接器编号核对，不按线色猜测。同步参数见 [Livox 官方同步说明](https://livox-wiki-en.readthedocs.io/en/latest/tutorials/new_product/common/time_sync.html)。GPIO4–7 用于本项目输出，不再用作外接 JTAG；USB Serial/JTAG 保留用于烧录和日志。

## 构建与烧录

主机需 Docker；主机测试还需 C 编译器、Node.js 和 Python 3。构建脚本固定镜像版本及摘要，无需在主机安装 ESP-IDF：

```bash
cd /home/glory/Code/ESP32SYNC
./scripts/test.sh
./scripts/test-http.sh
./scripts/build.sh
```

构建会生成：

- `build/esp32_sync.elf`、`build/esp32_sync.bin`：可调试 ELF 和应用程序。
- `dist/esp32-sync-merged.bin`：从地址 **0x0** 烧录的合并固件。
- `dist/bootloader.bin`、`dist/partition-table.bin`、`dist/esp32_sync.bin`：独立镜像，偏移与 SHA-256 见 `dist/manifest.json`。
- `dist/pps-disassembly.txt`：两个 PPS 边沿函数的反汇编证据。
- `dist/sdkconfig.json`、`dist/manifest.json`：本次实际构建的配置及请求的 Wi-Fi 功率上限。

Linux USB 烧录与日志（先用 `ls /dev/serial/by-id/` 或 `ls /dev/ttyACM*` 确定设备）：

```bash
./scripts/flash.sh /dev/ttyACM0 flash
./scripts/flash.sh /dev/ttyACM0 monitor
```

监视器通过 `Ctrl+]` 退出。无法进入下载模式时，按住 BOOT，按下并松开 RESET，然后松开 BOOT；重新确认串口再烧录。容器仅映射指定串口，不使用 `--privileged`。

也可在已安装 esptool 的主机烧录合并镜像。**合并镜像从 0x0 连续写入，会覆盖 NVS 区域，恢复默认 Wi-Fi 设置和蓝灯 300 ms 时长**：

```bash
python -m esptool --chip esp32c3 --port /dev/ttyACM0 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 dist/esp32-sync-merged.bin
```

本项目按所提供 ESP32C3FN4 板卡资料配置 **4 MB Flash**，分配 2 MB factory app，无 OTA 分区。烧录前核对实际芯片与 Flash 容量。原有 `ESP32-C3/` 资料及 `引脚图.png` 未修改。

## 使用后台

1. 上电初始化完成后立即启动第一组 PPS 和已启用的数据输出，不再额外等待 10 秒，也无需等待 Wi-Fi 或网页连接。
2. 连接 **ESP32_SYNC**，默认无密码。终端提示“无互联网”时保持连接。
3. 打开 **http://192.168.0.1/**。
4. 首页显示 UTC、UTC+8、共同 PPS 序号、对应报文和异常计数。设置页可修改 Wi-Fi、板载蓝灯时长、采用浏览器时间或手动输入 UTC+8 日期时间。帮助页包含双路接线图。

板载蓝灯在每次 PPS 上升沿点亮，默认持续 **300 ms（0.3 秒）**。设置页支持 **0–999 整数毫秒**，0 表示关闭。保存后无需重启 AP，新时长从发布后的下一次 PPS 生效，当前亮灯仍按原截止时间结束；保存 0 也遵循此规则。配置断电保留。保存超时或断连时，页面会提示结果未确认，并在恢复连接后回读设备设置。

AP 地址和网关均为 `192.168.0.1`，子网掩码 `255.255.255.0`。DHCP 分配 `.100–.150`，最多 4 个客户端。AP 只提供本地配置服务，不提供互联网转发。

Wi-Fi 固定使用 2.4 GHz 信道 1，默认 `CONFIG_SYNC_WIFI_TX_POWER_QDBM=34`，即请求约 8.5 dBm 上限。每次 AP 启动、修改配置和失败回退都会重新设置；实际值见串口 `AP TX power` 回读。该值可通过 `menuconfig` 调整，降低功率是待实机验证的兼容性措施。串口每 5 秒输出运行状态，热点及 DHCP 事件也会记录；日志不包含密码。

SSID 支持有效 UTF-8，长度 1–32 字节，不含控制字符。密码为空时为开放 AP；设置密码时使用 WPA2，要求 8–63 个可打印 ASCII 字符。修改时选择保持原密码、修改密码或清空密码；接口不回传已保存密码。保存完成约 1.2 秒后 AP 重启，两路同步输出持续。应用失败时尝试恢复先前无线与持久化配置，并在状态接口报告错误。

忘记 Wi-Fi 密码时执行下列**恢复操作**。这会清除本项目 NVS 分区内保存的配置，恢复 SSID `ESP32_SYNC`、空密码和蓝灯时长 300 ms：

```bash
./scripts/flash.sh /dev/ttyACM0 reset-network
# 随后断电重启开发板
```

`scripts/flash.sh PORT flash` 使用分段烧录，保留已有有效配置；合并镜像烧录会覆盖 NVS。启动发现 NVS 分区版本不兼容或无法初始化为空间不足时，会记录日志并重置该 NVS 分区。

## 时间与输出契约

- 每次启动初始化完成后立即输出，未校时的首个 PPS 标识 `2026-01-01 00:00:00 UTC`，校时结果不写入 Flash，断电不保持时钟。
- PPS 周期 1,000,000 µs，高电平约 100,000 µs。GPTimer 为 1 MHz，采用绝对排程；两路每个边沿只执行一次 `BIT(4) | BIT(6)` 的 W1TS/W1TC 写入。物理脉宽与 ≤1 µs 边沿差需测量。
- 第一路默认启用 `CONFIG_SYNC_SEEKER_TIME_PACKET`：GPIO4 PPS，UART0 → GPIO5，115200 8N1，无流控；共同下降沿后发送 24 字节 Seeker 时间包，正常沿后约 100 ms 开始、传输约 2.1 ms。关闭该选项时仅 PPS，时间包内容与发送计数保持为空/0。
- 第二路 UART1 → GPIO7，9600 8N1，无流控；在实际沿后计数加 20 ms 通知发送原有 GPRMC。70 字节传输约 72.917 ms，正常约在沿后 93 ms 完成。
- 第二路提交允许沿后 10,000–49,900 µs，预留 100 µs 给检查至首字节写入；物理首字节验收窗口为 10–50 ms。启用第一路时间包时保留 429,900 µs 提交上限及 100 µs 裕量。超窗、旧版本、旧序号或 FIFO 忙的帧直接丢弃，不补发。
- 容量为 2 的事件队列携带通道和 PPS 快照。唯一发送任务直接填写已启用通道的硬件 FIFO，不使用 UART 软件发送环；有发送在途时每次最多等待 1 ms，分别检查已启用 UART 的完成和 150 ms 超时。
- 启用 Seeker 时间包时，时间取自 PPS 拉高后采集的单调计数与共同 UTC 映射，`sec` 为 Unix 秒，`nsec` 为实际计数相对预定整秒的偏差乘 1000。纳秒是协议单位，计数分辨率为 1 µs，不代表纳秒授时精度。GPRMC 仍标识本次 PPS 的 UTC 整秒。
- 蓝灯使用实际 PPS 上升沿后的独立熄灯截止时间，熄灯事件不推进主状态机。校时保留当前亮灯截止时间；接近 1 秒的设置可能被下一 PPS 延长，不保证固定灭灯间隙。
- ISR、控制函数及其数据保持 IRAM/cache-safe 配置。UART0 专用于 Seeker，编译时要求日志仅使用 USB Serial/JTAG。
- 校时补偿请求排队和停发的全部耗时。先等当前 PPS 拉低、本周期已启用报文均完成或丢弃、对应 UART 均空闲，再停发至少 10 秒，于新 UTC 整秒统一恢复（静默约 10–11 秒）。期间不会产生后续旧时间 PPS。若在首个 PPS 前收到校时请求，同样遵循校时停发至少 10 秒的规则。`time_pending` 保持到首次新时间 PPS，期间重复请求返回 409；`calibration_count` 在该上升沿增加。
- 主时序中断迟到超过 5 ms、排程失败或已启用 UART 超过 150 ms 未完成时，两路 PPS 停在低电平、蓝灯熄灭；保存设置不会恢复故障输出。单独熄灯事件迟到时立即熄灯，不计入主时序迟到统计。

### Seeker 时间包

本节适用于默认启用 `CONFIG_SYNC_SEEKER_TIME_PACKET` 的固件；关闭该选项时不发送以下报文。

与参考 `seeker1/pps/pps_s_main.c` 的 `prepare_packet()` 匹配，所有整数使用小端序，无换行或额外帧尾：

| 偏移 | 长度 | 内容 |
|---|---|---|
| 0 | 4 | `uint32 header = 0xAA`，字节 `AA 00 00 00` |
| 4 | 8 | `uint64 sec`，PPS 上升沿的 Unix UTC 秒 |
| 12 | 8 | `uint64 nsec`，纳秒部分，小于 1,000,000,000 |
| 20 | 4 | `uint32 CRC32`，仅覆盖偏移 4–19 的 16 字节 |

CRC 初值 `0xFFFFFFFF`，反射多项式 `0xEDB88320`，最终取反。固定测试样本 `sec=1767225600, nsec=3000`：

```text
AA 00 00 00 00 B9 55 69 00 00 00 00 B8 0B 00 00 00 00 00 00 FE E1 33 35
```

`GPRMC` 状态 `A`、零坐标及零速度是为了生成有效的模拟同步输入，不代表真实定位。浏览器系统时钟、Wi-Fi 延迟和晶振漂移会影响绝对 UTC 精度。

首页默认显示 Seeker 时间包，`seeker_uart.enabled=true`，发送计数持续增加；关闭时间包时才显示“仅 PPS”、内容为空且计数为 0。启用时间包时，PPS、Seeker 时间包与 GPRMC 分别带自己的序号；在本周期报文尚未发送前，最近报文仍可属于前一周期。毫秒显示是根据设备快照插值得到，断连后停止推算并标记失效。软件提交延迟不等于物理 TX 首位测量；发送成功不代表接收设备已锁定。

## HTTP 接口

所有接口仅用于本地 AP，无管理员账号。POST 要求 `Content-Type: application/json`，正文 1–1024 字节；拒绝重复字段、空字符、额外字段、错误类型和过度嵌套。若带 Origin，必须为设备的 `http://192.168.0.1` 或 `http://192.168.0.1:80`。

| 接口 | 行为 |
|---|---|
| `GET /api/status` | UTC/单调时间、时间来源、运行状态、`wait_reason`、`resume_in_ms`、校时版本、共同 PPS、`uart`（第二路 MID360）、`seeker_uart`（第一路可选二进制，`enabled` 表示是否启用）及独立计数、异常计数、AP 应用状态、`led: {pin, on, duration_ms}` |
| `GET /api/config` | `ssid`、`password_set`、`applying`、`led_duration_ms`，不包含密码 |
| `POST /api/config` | `ssid` 与 `password_action`（`keep` / `replace` / `clear`）；仅 replace 时提供 `password` |
| `POST /api/time` | 整数 `utc_ms` 与 `source`（`browser` / `manual`），作用于两路 |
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
- `main/sync_output.*`：GPTimer ISR、双引脚寄存器写、蓝灯指示、双 UART 非阻塞 TX、同步校时。使用固定 IDF 版本的芯片寄存器与 UART LL；升级 SDK 需重新核对 HAL 和生成指令。
- `main/settings.*`：共享 NVS 初始化/恢复、蓝灯设置加载和提交后发布。
- `main/network.*`：AP、DHCP、NVS、异步配置应用及回退。
- `main/web_server.c`、`main/web/`：HTTP 接口和离线中文网页，静态资源直接嵌入固件。
- `tests/test_core.c`：10,000 个绝对周期、时间快照、截止时间、前后校时、跨日/月/年/闰日、NMEA 校验和、配置边界。
- `tests/test_output.c`：实际输出 ISR 与发送任务的默认双协议/可选仅 PPS 两种配置、双 UART 路由、窗口/FIFO/积压/旧帧、统一校时屏障、LED/PPS 交错和故障；硬件和 SDK 通过主机替身驱动。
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

板载蓝灯设置示意（历史模拟截图，300 ms 保存成功）：

![板载蓝灯设置预览，数据来自模拟接口](docs/led-settings-preview.png)

硬件验收步骤、记录项目和目前完成状态见 [docs/ACCEPTANCE.md](docs/ACCEPTANCE.md)。
