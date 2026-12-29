# ESP32 SYNC 编译与部署完整教程

本教程将当前项目编译为固件，通过 USB 烧录到 **合宙 CORE ESP32-C3 经典版或 ESP32-C3 SuperMini（4 MB Flash）**，再完成网页配置、双路 PPS、Seeker/MID360 串口和 Gemini 2L 10 Hz 触发输出检查。主流程以 **Ubuntu 24.04 LTS + Docker + ESP-IDF v5.5.5** 为例，无需在电脑上单独安装 ESP-IDF。文末提供原生 ESP-IDF 构建方法。

项目目录以 `/home/glory/ESP32SYNC` 为例；在其他电脑上操作时，替换为实际路径。所有命令在电脑终端执行，除非另有说明，工作目录均为项目根目录。同一节内定义的变量需在同一终端使用。

**1.4.0 双板流程**（2026-12-28）。下文以 `core` 为例，SuperMini 请将命令、配置和目录中的 `core` 换成 `supermini`。每次显式选择目标。CORE 仅适用于外置 Flash 且 D4 接 GPIO12 的经典款，内置 Flash 变体不能据此使用 GPIO12。用 PCB 丝印确认引脚。参考[板型记录](verification/2026-12-28-core.md)和[GPZDA 实机联调](verification/2026-12-28-seeker-gpzda.md)。

早期教程核对日期：2026-11-13；Gemini 2L 同步说明按用户提供的 V1.7 规格书于 2026-11-23 更新。当前固件包的 `hardware_acceptance` 为 `NOT_RUN`；已有软件验证记录见 [验收文档](ACCEPTANCE.md)。完成烧录后仍需按本文检查实机，不能将编译通过等同于物理同步达标。

历史版本 **1.2.0 Gemini 2L 触发版**：GPIO10 固定输出 PPS 对齐的 10 Hz、1 ms 高脉冲；GPIO4/6/10 整秒首沿同时拉高，保留 Seeker 下降沿后时间包和 MID360 沿后 20 ms GPRMC。校时先取消后续相机触发并完整结束当前输出，再停发至少 10 秒统一恢复。本版本已通过 `/dev/ttyACM0` 分段烧录，设备 Web/HTTP 状态及配置保留验证通过，物理波形和相机接收仍需实测。软件验证和固件摘要见 [Gemini 触发验证记录](verification/2026-11-13-gemini-trigger.md) 与 [验收记录](ACCEPTANCE.md)；历史 1.1.6 刷写证据见 [旧版记录](verification/2026-10-27-fall-tx-idle.md)。更新源码后先运行 `build.sh` 并核对 manifest 与镜像摘要；诊断步骤见 [Wi-Fi 故障诊断](WIFI_DIAGNOSIS.md)。

从零开始按第 1–8 节操作；日常维护可直接查看 [升级与恢复](#9-升级固件与恢复设置)、[故障排查](#10-常见问题排查)或 [原生 ESP-IDF 构建](#11-可选的原生-esp-idf-构建方法)。

## 1 先确认硬件与工程

### 准备材料

| 材料 | 要求与用途 |
|---|---|
| CORE ESP32-C3 经典版 | 4 MB 外置 Flash，板载 Type-C 经 USB 转串口，应用通过 GPIO21 输出日志 |
| ESP32-C3 SuperMini | ESP32-C3 芯片、4 MB Flash，板载 USB 接口支持原生 USB Serial/JTAG |
| USB 数据线 | 能传数据；仅充电线无法烧录 |
| Ubuntu 电脑 | 可联网下载软件包和 Docker 镜像；下载完成后可进行本地构建 |
| 手机或带 Wi-Fi 的电脑 | 连接开发板热点并打开配置网页 |
| 接线与独立电源 | 接入 Seeker/MID360 时使用；两台设备分别按其规格供电 |
| 逻辑分析仪或示波器 | 测量 PPS、串口和双路边沿差；完整验收建议至少 6 通道、采样率不低于 20 MHz |

本项目使用原生 ESP-IDF，目标是 `esp32c3`。不要将普通 ESP32、ESP32-S3 等芯片直接套用本固件。第一次部署先只连接开发板与电脑 USB，完成烧录和网页检查后再接雷达。

进入工程并检查文件：

```bash
cd /home/glory/ESP32SYNC
ls CMakeLists.txt sdkconfig.defaults boards/*.defaults partitions.csv
ls main scripts
```

需要分清以下目录：

| 目录或文件 | 用途 |
|---|---|
| `main/` | 当前同步固件源码 |
| `main/web/` | 离线中文网页；编译时直接嵌入应用固件 |
| `scripts/build.sh` | Docker 构建、IRAM 检查、固件打包 |
| `scripts/flash.sh` | Linux USB 分段烧录、日志和配置恢复 |
| `build-core/production/` | ESP-IDF 生成的中间文件、ELF 和烧录参数 |
| `dist/core/production/` | 可交付的固件包及校验信息 |
| `ESP32-C3/` | 板卡参考资料、旧 AT/MicroPython 固件，**不是本项目的部署产物** |

复制工程到另一台电脑时，应保留源码、配置、`scripts/` 和 `tests/`。如果只交付已编译固件，复制完整的 `dist/core/production/` 即可，按第 9 节烧录。

### 本项目固定配置

| 项目 | 当前值 |
|---|---|
| SDK | ESP-IDF v5.5.5 |
| 编译目标 | `esp32c3` |
| Flash | 4 MB，DIO，80 MHz |
| CPU | 160 MHz |
| 调试接口 | CORE 板载 USB 转串口 115200 8N1，SuperMini 原生 USB Serial/JTAG |
| 应用分区 | `factory`，2 MB；没有 OTA 分区 |
| PPS | 周期 1 秒，共同上升沿，GPIO4 高约 5 ms、GPIO6 高约 100 ms |
| 第一路 Seeker | 默认 GPIO4 PPS + GPIO5 UART0 TX，9600 baud、8N1，38 字节 GPZDA |
| 第二路 GPRMC | GPIO7，UART1 TX，9600 baud、8N1，沿后目标 20 ms |
| 第三路 Gemini 2L | GPIO10，10 Hz、1 ms 高脉冲，0、100…900 ms |
| 板载指示灯 | CORE GPIO12 高有效，SuperMini GPIO8 低有效，默认每次 PPS 亮 300 ms |

Seeker 时间包默认启用（`CONFIG_SYNC_SEEKER_TIME_PACKET=y`）；需要仅 PPS 时，在 ESP-IDF `menuconfig` 的 `ESP32 SYNC outputs` 中关闭 `Send Seeker timestamp packets on GPIO5`，重新编译并烧录。它是编译设置，不在网页或 NVS 中保存。

保留 `sdkconfig.defaults`、`boards/`、`bootloader_components/` 和 `partitions.csv`。配置生成在各自的构建目录，旧版根目录的 `sdkconfig` 不再生效。普通编译不需要执行 `idf.py set-target`，也不需要重新配置 `menuconfig`。输出模块使用了固定 SDK 的底层接口，升级 SDK 或更换板型需要重新验证。

## 2 安装电脑上的工具

### 安装 Docker

先检查 Docker 是否已可用：

```bash
docker version
```

如果能同时看到 Client 和 Server 信息，跳过 Docker 安装。下面使用 Ubuntu 仓库的 `docker.io`；已有 Docker CE 或其他 Docker 安装时，不要混装。该安装路径见 [Ubuntu 官方 Docker 文档](https://ubuntu.com/server/docs/how-to/containers/docker-for-system-admins/)。

仅在尚未安装 Docker 的 Ubuntu 电脑上执行：

```bash
sudo apt update
sudo apt install -y docker.io
sudo systemctl enable --now docker
sudo groupadd -f docker
sudo usermod -aG docker "$USER"
```

随后**完整退出桌面或 SSH 登录，再重新登录**，使组权限生效。`docker` 组具有主机管理级权限，应只向受信任的开发账户开放；权限说明见 [Docker 官方安装后配置](https://docs.docker.com/engine/install/linux-postinstall/)。

重新登录后检查：

```bash
docker version
docker run --rm hello-world
```

后续用普通用户执行项目脚本。脚本会将当前用户的 UID/GID 传入容器；使用 `sudo ./scripts/build.sh` 容易生成属于 root 的构建文件。

### 安装主机测试和诊断工具

```bash
sudo apt update
sudo apt install -y build-essential nodejs python3 python3-venv curl
cc --version
node --version
python3 --version
```

`build-essential` 和 Node.js 用于 `scripts/test.sh`；Python 用于校验文件、格式化接口输出等操作。编译固件所需的交叉编译器、CMake、Ninja 和 esptool 都在 Docker 镜像中。

### 下载固定版本的 ESP-IDF 镜像

```bash
esp_idf_image='espressif/idf:v5.5.5@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2'
docker pull "$esp_idf_image"
docker run --rm "$esp_idf_image" idf.py --version
```

最后应显示 `ESP-IDF v5.5.5`。项目脚本已经写入同一个版本和摘要，日常运行脚本时无需设置这个变量。固定镜像包含所需工具，原理见 [Espressif Docker 镜像说明](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c3/api-guides/tools/idf-docker-image.html)；该页面可能展示更新版本，实际操作仍以本项目 v5.5.5 为准。

首次拉取需要联网且可能耗时较长。先完成下载，再切换到开发板的无互联网热点。

## 3 测试并编译固件

### 执行软件检查

```bash
cd /home/glory/ESP32SYNC
./scripts/test.sh
./scripts/test-http.sh
```

两个脚本应正常结束，不出现断言失败、AddressSanitizer 或 UndefinedBehaviorSanitizer 错误。

- `test.sh` 在主机验证时间状态机、输出回调、NVS 设置、网络功率/回退、独立 AP、打包逻辑和网页 JavaScript。无线、NVS 和 RTOS 为替身，不验证射频。
- `test-http.sh` 在固定 Docker 镜像内编译并运行 HTTP 处理器测试，使用 SDK 自带的 cJSON。

这些测试不需要开发板。首次构建和修改代码后建议执行；仅烧录已核验的现成固件时可直接转到第 9 节。

### 构建和打包

```bash
./scripts/build.sh core
```

脚本依次执行：

1. `idf.py build size`：编译 bootloader、分区表和应用，输出体积信息。
2. `python scripts/check_iram.py build-core/production`：检查关键函数位于 IRAM，并检查 PPS/Gemini/LED 的 GPIO 写入指令。
3. `python scripts/package_firmware.py --board core`：生成分段镜像、合并镜像、烧录参数和 SHA-256 清单。

成功时，输出中应包含下面的检查与打包提示：

```text
IRAM placement, 20 project ISR functions, 5 SDK entrypoints and single-store PPS/Gemini/LED mask checks passed; TX idle preload before enable verified.
Firmware packaged in /project/dist/core/production (physical acceptance not yet run).
```

首次编译较慢，后续会复用 `build-core/production/` 中的缓存。构建不需要插开发板，也不会烧录开发板。

### 认识生成的文件

| 文件 | 用途或烧录地址 |
|---|---|
| `build-core/production/esp32_sync.elf` | 带符号的调试文件，日志解码时保留 |
| `dist/core/production/bootloader.bin` | 引导程序，`0x0` |
| `dist/core/production/partition-table.bin` | 分区表，`0x8000` |
| `dist/core/production/esp32_sync.bin` | 应用固件，`0x10000` |
| `dist/core/production/esp32-sync-merged.bin` | 合并固件，`0x0`，会覆盖 NVS 配置区域 |
| `dist/core/production/manifest.json` | SDK、芯片、文件偏移、SHA-256 与硬件验收状态 |
| `dist/core/production/sdkconfig.json` | 编译使用的配置快照，含 `SYNC_WIFI_TX_POWER_QDBM` |
| `dist/core/production/flasher_args.json`、`dist/core/production/flash_args` | 独立文件的烧录参数 |
| `dist/core/production/pps-disassembly.txt` | PPS/LED GPIO 函数的反汇编记录 |

当前分区布局如下，地址以 `partitions.csv` 和本次生成的烧录参数为准：

| 区域 | 起始地址 | 大小 | 内容 |
|---|---|---|---|
| bootloader | `0x0` | 由构建决定 | 启动代码 |
| 分区表 | `0x8000` | 所在扇区 4 KB | 分区定义 |
| NVS | `0x9000` | `0x6000`，24 KB | Wi-Fi、指示灯等持久化配置 |
| PHY 数据分区 | `0xf000` | `0x1000`，4 KB | 无线 PHY 数据区域 |
| factory app | `0x10000` | `0x200000`，2 MB | 当前应用与嵌入网页 |

**不要把 `esp32_sync.bin` 写到 `0x0`，也不要把合并固件写到 `0x10000`。** 两者用途不同。

交付或复制固件后，在项目根目录执行以下校验：

```bash
python3 - <<'PY'
import hashlib
import json
from pathlib import Path

root = Path('dist/core/production')
manifest = json.loads((root / 'manifest.json').read_text())
assert manifest['target'] == 'esp32c3' and manifest['board'] == 'core'
for item in manifest['files']:
    path = root / item['file']
    actual = hashlib.sha256(path.read_bytes()).hexdigest()
    if actual != item['sha256']:
        raise SystemExit(f'SHA-256 不匹配：{path}')
    print(f"OK  {path}  offset={item['offset']}")
print('硬件验收状态：', manifest['hardware_acceptance'])
PY
```

应逐项输出 `OK`。清单能发现文件不一致，但 `hardware_acceptance` 字段由打包脚本写入，不会自动探测硬件；实测结果需要另行记录。

## 4 连接开发板并确认串口

### 找到 USB 设备

用数据线连接电脑与开发板，查看设备：

```bash
ls -l /dev/serial/by-id/
ls -l /dev/ttyACM* /dev/ttyUSB* 2>/dev/null
```

可以在插拔前后各执行一次，找出新增的端口。原生 USB Serial/JTAG 在 Linux 上通常显示为 `/dev/ttyACM0`，实际编号可能不同；官方说明见 [ESP32-C3 USB Serial/JTAG 控制台](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32c3/api-guides/usb-serial-jtag-console.html)。某个目录或通配符没有匹配项，不表示另一种端口也不存在。

以下示例假设已确认端口为 `/dev/ttyACM0`：

```bash
esp_port=/dev/ttyACM0
test -c "$esp_port" && ls -l "$esp_port"
```

如果使用 `/dev/serial/by-id/` 下的符号链接，先用 `readlink -f` 解析为实际设备节点，再赋给 `esp_port`。每次进入下载模式、重插 USB 或重启后，都应留意端口编号是否改变。

### 核对芯片与 Flash 容量

关闭占用该端口的串口监视器，在同一终端执行：

```bash
esp_idf_image='espressif/idf:v5.5.5@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2'
docker run --rm --user "$(id -u):$(id -g)" \
  --group-add "$(stat -Lc '%g' "$esp_port")" \
  --device "$esp_port:$esp_port" \
  "$esp_idf_image" \
  python -m esptool --chip esp32c3 --port "$esp_port" flash_id
```

检查输出中的芯片为 ESP32-C3，检测到的 Flash 容量为 4 MB。该命令会与下载器交互，可能使板上程序复位。容量或芯片不符合时，先确认板型，不要强行烧录。

项目的烧录脚本采用相同的串口映射方式，并将串口设备所属组加入容器，不需要使用 `--privileged`。

### 无法连接时手动进入下载模式

如果停在连接阶段或提示无法连接：

1. 按住开发板的 **BOOT** 键。
2. 按一下 **RESET/RST**，然后松开 RESET。
3. 松开 BOOT。
4. 重新查看串口编号，更新 `esp_port`，再次执行命令。

没有 RESET 键的板卡可按住 BOOT 后重新插入 USB，待设备枚举后松开 BOOT。按键功能应以板卡丝印和原理图为准。下载完成后，若仍停在下载模式，松开 BOOT 再按 RESET，或断电重插。

## 5 烧录并查看启动日志

### 使用项目脚本分段烧录

在已经成功执行 `build.sh` 的项目根目录中运行：

```bash
./scripts/flash.sh core "$esp_port" flash
```

脚本核验清单、编译板型及分段摘要，再调用 `esptool write_flash`，按生成的参数分别写入 bootloader、分区表和应用。**在分区布局保持一致且 NVS 有效的情况下，此方式保留已有 Wi-Fi 和指示灯配置。** 如果板上原来是其他固件，旧 NVS 不一定兼容，首次部署可根据第 9 节选择恢复配置。

等待写入和校验全部成功、命令正常退出。出现错误时先处理错误，不要仅凭进度条达到 100% 判断部署完成。烧录后通常会自动复位运行应用。

### 打开日志

```bash
./scripts/flash.sh core "$esp_port" monitor
```

监视器以 115200 8N1 只读打开串口，不单独切换 DTR/RTS。某些第三方工具逐根修改控制线会使经典版复位。若要观察启动，从打开监视器后主动按 RESET 开始。ROM 是否输出取决于芯片配置，CORE 的二级引导与应用日志之间可能有残缺字符。程序接管后由 GPIO21 使用 RMT 输出，GPIO5/7 专供同步。日志阻塞时优先保障同步，关注 `log_drops`。

退出监视器使用 **Ctrl+]**。下一次烧录前先退出监视器，避免串口被占用。`flash.sh` 的动作参数一次只能传入 `flash`、`monitor` 或 `reset-network` 中的一个。

网络正常初始化时，应用应打印包含下列内容的日志：

```text
network: AP ready at http://192.168.0.1/ (DHCP .100-.150)
```

日志前缀中的等级和时间戳可不同。如果进入监视器时启动日志已经结束，可保持监视器运行并按 RESET 观察下一次启动；复位会重新开始模拟时间。

注意区分两类串口：CORE 板载 USB 转串口和 SuperMini 原生 USB Serial/JTAG 用于各自的烧录和日志；GPIO5 默认发送 Seeker 时间包，GPIO7 用于发送 MID360 GPRMC。不要把 GPIO5/7 当作调试控制台。固件不会把每秒 GPRMC 都打印到 USB 日志，查看报文应使用网页或采集输出引脚。

## 6 连接热点并配置网页

### 打开管理页面

1. 手机或电脑搜索 Wi-Fi，连接 **ESP32_SYNC**，默认无密码。如果保留了旧配置，连接之前设置的名称。
2. 系统提示“无互联网”时选择保持连接。
3. 浏览器地址栏输入 **http://192.168.0.1/**，使用 HTTP。

| 网络项 | 默认值 |
|---|---|
| AP 名称 | `ESP32_SYNC` |
| 密码 | 空，开放热点 |
| 地址与网关 | `192.168.0.1` |
| 子网掩码 | `255.255.255.0` |
| DHCP 地址池 | `192.168.0.100` 至 `192.168.0.150` |
| 最大连接数 | 4 个客户端 |

热点只提供本地管理，不提供互联网转发。网页资源随应用固件存储，运行时不需要外部网络，也不需要另外烧录网页文件系统。修改 `main/web/` 后需重新编译并烧录应用。

首页显示时钟、共同 PPS 序号、两路最近报文、第三路 Gemini 触发状态与独立计数。上电初始化完成后立即启动 PPS 与已启用的数据，不再额外等待 10 秒，也无需等待网页连接；未校时的首个 PPS 标识 `2026-01-01 00:00:00 UTC`。随后每秒输出；网页校时的停发倒计时仍保留。板载指示灯默认每次 PPS 上升沿亮约 300 ms。

![后台界面示例，数据来自主机模拟接口](web-preview.png)

### 设置时间

打开“设置”，在“统一校准三路输出”中选择一种方式：

- **采用浏览器当前时间**：先确认手机或电脑系统时间正确，再点击按钮。
- **应用手动时间**：按页面标注输入 **UTC+8** 日期时间；设备内部与两种报文均使用 UTC。例如输入 `2026-10-24 12:00:00`，对应 UTC `2026-10-24 04:00:00`。

等待页面确认，再回首页检查时间来源和校时次数。请求被接收后，固件会取消后续 Gemini 触发，完整结束当前高脉冲及已启用的报文输出，再停止 PPS、Gemini 和同步报文至少 10 秒，于新 UTC 整秒统一恢复（静默约 10–11 秒）。等待期间新时间持续推进，首页显示校时停发倒计时；首次新时间 PPS 后校时次数增加，按钮重新可用。首个 PPS 前收到校时请求时，同样遵循校时停发至少 10 秒的规则。需要连续采集雷达数据时，先完成校时再开始采集。

**每次重启或断电都会恢复固定模拟起点，校准后的时间不写入 Flash。** Wi-Fi 和指示灯设置会保留。该设备不含 GNSS/NTP 授时或掉电保持时钟，双路相互对齐与绝对 UTC 准确是两个不同指标。

### 修改 Wi-Fi 和指示灯

Wi-Fi 设置支持 1–32 **字节**的 SSID，中文字符通常占多个字节。密码可以保持原值、替换或清空；替换时要求 8–63 个可打印 ASCII 字符。设置密码后使用 WPA2。页面不会回传已保存的密码。

保存 Wi-Fi 后约 1.2 秒 AP 会重启，客户端短暂断连；重新连接新的热点，再访问同一个地址。固件在 AP 重启期间继续调度同步输出。热点内没有额外的管理员登录；需要限制配置访问时应设置 Wi-Fi 密码。

指示灯时长支持 **0–999 整数毫秒**，0 表示关闭，默认 300。点击“保存指示灯设置”后无需重连 Wi-Fi，新时长从发布后的下一次 PPS 生效；正在亮起的一次仍按旧时长结束。保存结果未确认时，恢复连接后回读设置，不能仅凭超时判断未保存。

## 7 检查设备是否正常工作

### 先检查软件状态

电脑连接开发板热点后，可读取两个接口：

```bash
curl --noproxy '*' --fail --max-time 5 http://192.168.0.1/api/status | python3 -m json.tool
curl --noproxy '*' --fail --max-time 5 http://192.168.0.1/api/config | python3 -m json.tool
```

间隔几秒重复读取，检查以下项目：

| 字段 | 正常运行时的检查方法 |
|---|---|
| `running` | 为 `true` |
| `pps.sequence` | 持续增加，通常每秒增加 1 |
| `gemini_trigger` | `enabled=true`、`pin=10`、`period_us=100000`、`high_us=1000`；`count` 正常每秒约增加 10，`pulse_index` 为最近触发的 0–9 槽位 |
| `uart.count`、`seeker_uart.count` | MID360 与 Seeker 完整发送计数持续增加；关闭 Seeker 时间包时其计数才保持 0 |
| `seeker_uart.enabled` | 默认 `true`，第一路 PPS + GPZDA；关闭后为 `false`、仅 PPS |
| `uart.last_sentence` | 第二路以 `$GPRMC,` 开头，`uart.baud=9600`、`uart.pins=[7]` |
| `seeker_uart.last_sentence` | 以 `$GPZDA,` 开头，38 字节含 CRLF，`baud=9600`、`pins=[5]` |
| `seeker_uart.pps_high_us`、`uart.pps_high_us` | 分别为 5,000 和 100,000。两路的 `pps_high` 分别表示当前高低电平 |
| `seeker_uart.sec`、`seeker_uart.nsec` | 对应最近提交的 PPS 整秒，纳秒字段固定为 0 |
| `uart.tx_delay_us` | 正常接近 20,000；提交窗口 10,000–49,900 µs |
| `seeker_uart.tx_delay_us` | 正常接近 5,000，GPIO4 下降沿后提交 |
| 两路的 `dropped`、`queue_drops`、`tx_errors` | 分别检查；全局 counters 为两路合计，timer_faults 为共享引擎计数 |
| `counters.timer_faults`、`counters.tx_errors` | 正常运行应为 0，不应持续增加 |
| `counters.dropped`、`counters.queue_drops` | 正常负载下不应持续增加 |
| `time_pending` | 校时完成后回到 `false` |
| `wait_reason`、`resume_in_ms` | `boot` 短暂输出初始化、`drain` 当前输出结束中、`time` 校时停发、`none` 无等待；剩余毫秒只在 boot/time 有效 |
| `time_pending` | 校时接收后保持 true，直到首次新时间 PPS；期间重复校时返回 409 |
| `time_source` | 启动为 `boot`，校时后为 `browser` 或 `manual` |
| `time_error`、`ap_error` | 正常完成后为 `ESP_OK` |
| `led.duration_ms` | 与保存的指示灯时长一致 |

Seeker 关闭时其序号及计数保持 0。对已启用的通道，本周期对应报文尚未提交时，`uart.sequence` 或 `seeker_uart.sequence` 可以落后 `pps.sequence` 一个周期；沿后约 5–20 ms 两路序号不同属于正常情况。`uart.tx_delay_us` 是软件提交延迟，不能代替引脚上的实际起始位测量。若输出进入故障状态，先记录接口和日志，排查后重启；保存网页设置不会自动恢复故障输出。

### 再检查引脚波形

在开发板 GPIO4、GPIO6、GPIO5、GPIO7、GPIO10 和 GND 上接逻辑分析仪；需要验证指示灯时增加 CORE GPIO12 或 SuperMini GPIO8 通道。GPIO5 和 GPIO7 均解码为 **9600 baud、8N1、ASCII**。两路均无流控。

| 信号 | 预期行为 |
|---|---|
| GPIO4、GPIO6 | 共同上升沿，每秒一次，高电平分别约 5 ms 和 100 ms |
| GPIO5 | 默认每秒一条 GPZDA，GPIO4 下降沿后开始，约在上升沿后 5 ms，XOR 校验、CRLF 结尾 |
| GPIO7 | 每秒一条 GPRMC，校验正确、CRLF 结尾，目标沿后 20 ms 开始，物理起始位应在 10–50 ms |
| 时间与 PPS | GPZDA 和 GPRMC 标识同一次上升沿的 UTC 整秒 |
| 发完时间 | 70 字节 GPRMC 约需 73 ms，正常沿后约 93 ms 完成；38 字节 GPZDA 约需 39.58 ms，正常沿后约 45 ms 完成 |
| GPIO10 | 每秒 10 个上升沿，槽位为 PPS 计划起点的 0、100…900 ms，目标脉宽 1 ms；首沿与 GPIO4/6 同时产生 |
| CORE GPIO12 / SuperMini GPIO8 | 分别高 / 低电平点亮，默认约 300 ms；这是指示灯时长，不是 PPS 脉宽 |

双路边沿差目标是开发板输出引脚处不超过 1 µs，需要仪器测量。指示灯闪烁和 HTTP 状态只能帮助判断程序状态，不能证明该指标。完整验收要求连续采集至少 30 分钟，并覆盖网页访问、设置保存和重连等场景；步骤和记录表见 [ACCEPTANCE.md](ACCEPTANCE.md)。

## 8 连接 Seeker 与 MID360 并验收

先断开设备电源，确认接头和输入电平后接线：

| ESP32-C3 | Seeker | MID360 |
|---|---|---|
| GPIO4 | PPS 输入，具体接头编号按相机资料核对 | — |
| GPIO5 | 默认连接时间同步串口 RX，9600 8N1 | — |
| GPIO6 | — | 第 8 脚，PPS |
| GPIO7 | — | 第 10 脚，GPS 输入，9600 8N1 |
| GND | 信号地 | 信号地 |

同步输出为 **3.3V TTL**。两台设备分别按其规格独立供电并与开发板共地。不要将 RS-232 或 5V 信号直接接入。GPIO5 默认发送 GPZDA，不能作为 MID360 GPRMC 输入。

1. 用逻辑分析仪先验证两个 PPS、GPIO5 Seeker 时间包和 GPIO7 MID360 串口数据。GPZDA 字段、异或校验和固定示例见 [README 协议说明](../README.md#seeker-时间包)。
2. ESP32 上电后从默认日期起算。先用网页校时，等至少 10 秒的停发结束，确认 `wait_reason=none` 且 `seeker_uart.last_sentence` 显示正确 UTC 并逐秒更新，再给 Seeker 上电。ROS1 用 `roslaunch seeker 1seeker_nodelet.launch time_sync:=false` 关闭主机软件授时，读回 `/seeker_node/time_sync`。若相机仍在旧日期，保持 ESP32 供电，单独断电重启 Seeker，等 USB 重新枚举后重启驱动。采集前核实 SDK 与 ROS 图像、IMU 时间戳，留意开流初期的旧数据和重复时间戳，见[实机记录](verification/2026-12-28-seeker-gpzda.md)。设备端可访问时核实 UART 接收日志和 chronyd 的 PPS 锁定状态。仅凭时间跟随无法判定物理相位精度。
3. MID360 接口观察方向按 [官方手册下载页](https://www.livoxtech.com/mid-360/downloads)核对，线缆插头和焊接面可能镜像。设备通过网口连接采集电脑；ESP32 热点仅用于配置。
4. 排除网络内 PTP 主时钟影响，检查 Livox Viewer 的 GPS 同步状态，或点云包头 `timestamp_type=2`。记录设备序列号、固件版本、固件包摘要和原始点云时间戳。
5. 校时后记录两台设备重新同步的过程，不能将相机/点云内部采样时刻差解释为 PPS 引脚边沿差。

MID360 同步方法和优先级见 [Livox 官方说明](https://livox-wiki-en.readthedocs.io/en/latest/tutorials/new_product/common/time_sync.html)。GPRMC 的固定模拟位置和状态 `A` 不表示真实 GNSS 定位，浏览器时钟与晶振也不构成高精度 UTC 基准。完整检查和待填记录见 [验收记录](ACCEPTANCE.md)。

### Gemini 2L 接线与接收验证

默认采用 **3.3V 直接触发**，按以下三根线连接相机 8-pin 同步口：

| CORE ESP32-C3 经典版 | 4 MB 外置 Flash，板载 Type-C 经 USB 转串口，应用通过 GPIO21 输出日志 |
| ESP32-C3 SuperMini | Gemini 2L 同步口 |
|---|---|
| **3V3 稳压电源脚** | **1 脚 VCC**，将 I/O 电平设为 3.3V |
| **GPIO10** | **6 脚 VSYNC_IN**，直接触发，无需电平转换 |
| **GND** | **8 脚 GND** |

相机仍通过 USB 独立供电。1 脚不能用普通 GPIO 供电；按规格书的 VCC 输入电流 ≥100mA、电源纹波 ≤50mV/AC 核对开发板 3V3 供电余量。按规格书图 4-14-4 的接口观察方向核对引脚，7 脚硬件时间戳清零输入不接。仅在另行采用 VCC 悬空、同步口保持默认 1.8V 的接法时，GPIO10 才需经 3.3V → 1.8V 电平转换。完整引脚、电气参数和 V1.7 规格书页码见 [Gemini 2L 同步说明](GEMINI_2L_SYNC.md)。

在 Viewer 或 [官方同步示例](https://github.com/orbbec/Multi-Device-Synchronization-Example/blob/v2-main/docs/Gemini2Series.md) 设置 `OB_MULTI_DEVICE_SYNC_MODE_HARDWARE_TRIGGERING`、`framesPerTrigger=1`、`trigger2ImageDelayUs=0`，关闭触发输出 `triggerOutEnable=false`。启用的 IR、深度和彩色流统一使用相机支持的 **30 fps** 配置；V1.7 表 4-13-2 对应最小触发间隔 **80 ms**、最高 **12 Hz**，可接收当前 **10 Hz / 100 ms** 输入。不要将固定流帧率设为 10 fps，该档位的被动触发间隔须 ≥250 ms，最高仅 4 Hz。记录实际约 10 fps 的帧数、设备序号、固件版本和帧间隔。

先核对 1 脚 VCC 的 3.3V 电压与纹波，在开发板与相机 6、8 脚处分别测量高低电平、边沿速度、10 Hz、1 ms 脉冲及整秒对齐，再验证 30 分钟采集中约 100 ms 的帧间隔，覆盖网页访问、Wi-Fi/LED 设置保存、校时停发和恢复。校时取消后续触发、结束当前脉冲；进入 `wait_reason=time` 后触发计数冻结，至少 10 秒后新 PPS 与槽位 0 一起恢复。触发同步不代表相机获得 UTC，物理抖动与相机接收结果须单独记录。

## 9 升级固件与恢复设置

### 选择正确的操作

| 目的 | 操作 | 对配置的影响 |
|---|---|---|
| 日常升级当前工程 | `build.sh` 后执行 `flash.sh BOARD PORT flash` | 分区与数据兼容时保留 NVS |
| 仅烧录别人交付的 `dist/core/production/` | 用 esptool 写三个分段文件 | 同上，无需源码与 ESP-IDF 构建环境 |
| 首次部署并清除旧配置 | 烧录合并镜像，或分段烧录后执行 `reset-network` | 恢复默认 Wi-Fi 和指示灯时长 |
| 忘记热点密码 | `flash.sh BOARD PORT reset-network`，随后重启 | 清除整个项目 NVS 分区，包括指示灯设置 |

每次升级都会重启应用，时间从固定起点开始，之后需要重新校时。本项目没有 OTA 更新入口。

### 常规升级

```bash
cd /home/glory/ESP32SYNC
./scripts/test.sh
./scripts/test-http.sh
./scripts/build.sh core
./scripts/flash.sh core /dev/ttyACM0 flash
```

将最后一行的端口替换为实际值。升级后按第 6、7 节重新连接、校时并检查状态。若需要回退，使用此前保存的**同一版本完整分段固件包**；不要将不同版本的 bootloader、分区表和应用混在一起。

### 仅有固件包时使用 esptool

此方法直接烧录 `dist/core/production/`，不会编译源码。在 Linux 主机上准备独立 Python 环境，固定为与项目 Docker 镜像一致的 [esptool 4.12.0](https://pypi.org/project/esptool/4.12.0/)：

```bash
python3 -m venv /tmp/esp32sync-esptool
/tmp/esp32sync-esptool/bin/python -m pip install 'esptool==4.12.0'
```

主机直接访问串口需要相应权限。Ubuntu 的串口设备通常属于 `dialout` 组，先用 `ls -l /dev/ttyACM0` 确认；需要时执行 `sudo usermod -aG dialout "$USER"` 并完整退出登录后重新登录。项目 Docker 烧录脚本已通过 `--group-add` 单独处理设备组权限，不要为此把串口改成全局可写。

以下命令使用 esptool 4.x 的下划线形式参数。从包含 `dist/core/production/` 的目录执行，烧录分段固件：

```bash
/tmp/esp32sync-esptool/bin/python -m esptool \
  --chip esp32c3 --port /dev/ttyACM0 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 dist/core/production/bootloader.bin \
  0x8000 dist/core/production/partition-table.bin \
  0x10000 dist/core/production/esp32_sync.bin
```

先执行第 3 节的 SHA-256 校验，且以固件包附带的 `manifest.json` 为准。不要从不同构建批次拼接文件。

如果明确要恢复默认配置，可改为烧录合并镜像。**下面这条命令从 `0x0` 连续写入，包含 NVS 所在区域，会清除 Wi-Fi 名称、密码和指示灯时长等设置。** 它不是“保留设置升级”的替代命令：

```bash
/tmp/esp32sync-esptool/bin/python -m esptool \
  --chip esp32c3 --port /dev/ttyACM0 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 dist/core/production/esp32-sync-merged.bin
```

合并文件只覆盖其文件跨度，不等同于擦除整个 4 MB Flash。无需额外执行整片擦除。

Windows 或 macOS 可以在主机安装相同版本 esptool 后使用相同文件和偏移，串口分别换成实际 `COM` 端口或 `/dev/cu...` 端口。上面的 Bash 路径、反斜线换行和 `flash.sh` 面向 Linux，不应直接粘贴到 Windows PowerShell；使用本机 Python 可执行程序，并将烧录命令合为一行。Docker Desktop 的 USB 透传也不能直接照搬 Linux `--device` 用法。

### 忘记热点密码或需要恢复默认设置

连接 USB，退出串口监视器，在工程根目录执行：

```bash
./scripts/flash.sh core /dev/ttyACM0 reset-network
```

此动作擦除 NVS 的 `0x9000` 起始、`0x6000` 长度区域。虽然动作名称是 `reset-network`，实际清除的是该分区全部内容，指示灯设置也会一起清除。之后断电重启开发板：

- 热点名称恢复为 `ESP32_SYNC`，密码为空。
- 指示灯时长恢复为 300 ms。
- 模拟时间恢复固定起点。

不要在正常升级前例行执行恢复操作。如果已修改 `partitions.csv`，必须重新核对脚本中的擦除地址，本节只适用于当前分区布局。

## 10 常见问题排查

| 现象 | 检查和处理 |
|---|---|
| `docker: command not found` | 完成 Docker 安装，确认命令在 PATH 中 |
| 无法连接 Docker daemon | 检查 `systemctl status docker` 和 `docker context show`；使用本机运行中的 Docker 服务 |
| Docker socket `permission denied` | 检查 `id -nG` 是否包含 docker；添加组后完整退出登录再进入 |
| 拉取镜像超时 | 检查电脑的互联网、Docker daemon 的代理和 DNS；不要随意换成 `latest` |
| `./scripts/...: Permission denied` | 源码复制可能丢失执行位；可用 `bash scripts/build.sh` 或 `bash scripts/flash.sh BOARD PORT flash` 执行，也可恢复相应脚本的执行位 |
| `cc` 或 `node` 找不到 | 安装主机测试依赖；这些错误发生在固件编译前的主机检查阶段 |
| Node.js 报缺少 API 或语法错误 | 检查版本是否过旧，使用支持当前测试脚本的较新 Node.js；当前工作区核验环境为 Node.js 24 |
| CMake 报原路径或工具链不一致 | 可能复用了另一台电脑或原生 SDK 的 `build-core/production/`，按下文保留旧目录后重新构建 |
| IRAM 或 single-store 检查失败 | 停止交付，核对 SDK/配置/源码变更；不要删除检查来绕过失败 |
| `Not a serial device` | 参数不是当前字符设备；重新枚举串口，检查 USB 数据线与端口编号 |
| 找不到任何 USB 串口 | 换已知可传数据的线和 USB 口；检查 `lsusb`，必要时手动进入下载模式；虚拟机需将设备接入该虚拟机 |
| 连接超时或下载模式错误 | 退出占用串口的程序，按 BOOT/RESET 顺序进入下载模式，再核对端口 |
| 烧录途中端口消失 | 检查供电、线缆和 USB 连接；原生 USB 重新枚举后，退出旧容器并重新运行脚本 |
| 原生 esptool 串口权限不足 | 核对设备属组及当前登录组；Docker 脚本与主机直接烧录的权限路径不同 |
| 烧录后无热点 | 松开 BOOT 后复位，核对日志中的实际 SSID/BSSID/信道/功率；按 [Wi-Fi 诊断流程](WIFI_DIAGNOSIS.md) 比较低功率生产固件与独立热点 |
| 出现 `Web/AP unavailable` | 查看后面的错误码，排查 NVS/AP/HTTP 初始化；输出模块可能仍在运行 |
| 手机连接后自动切到其他 Wi-Fi | 选择保持无互联网连接；必要时暂停自动切网，再访问完整 HTTP 地址 |
| 网页无法打开或打开路由器页面 | 核对连接的是开发板 AP、地址在 `.100–.150`；电脑其他网卡、VPN 或路由器可能占用同一个 `192.168.0.0/24` 网段 |
| 网页加载了旧界面 | 强制刷新或清除该地址的缓存，确认已烧录新应用；网页是应用内嵌资源 |
| 指示灯不亮 | 先读 `led.duration_ms` 是否为 0，再确认板型、led.pin 和有效电平；以接口与波形共同判断运行状态 |
| 时间总是回到 2026-01-01 | 属于当前设计，重启后重新校时；Wi-Fi/指示灯持久化不等于时钟持久化 |
| `running=false` 或异常计数增加 | 保存接口与日志，检查定时器迟到、供电与运行负载，再重启并测量波形 |
| 雷达仍未 GPS 同步 | 逐项核对共地、接口方向、3.3V 电平、9600 8N1、GPRMC 与 PPS 对应关系，并排除 PTP 优先级影响 |

排查路由时可以使用只读命令：

```bash
ip -br addr
ip route get 192.168.0.1
curl --noproxy '*' --verbose --max-time 5 http://192.168.0.1/api/status
```

`ip route get` 应指向连接开发板的 Wi-Fi 接口。修改网络前先确认当前连接，尤其不要中断依赖其他接口的远程会话。

如果需要舍弃不兼容的构建缓存，先保留旧目录：

```bash
cd /home/glory/ESP32SYNC
if [ -d build-core/production ]; then
  mv build-core/production "build-core/production.backup.$(date +%Y%m%d-%H%M%S)"
fi
./scripts/build.sh core
```

`build.sh` 会重新生成并覆盖 `dist/core/production/` 中的同名产物。需要保留上一版以便回退时，在重新构建前将整个 `dist/core/production/` 另存。

## 11 可选的原生 ESP-IDF 构建方法

已完成 Docker 主流程的用户可以跳过本节。以下方法适用于希望在 Ubuntu 主机直接使用 ESP-IDF 的开发者，仍固定 **v5.5.5**。工具安装步骤依据 [Espressif v5.5.5 Linux 安装说明](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32c3/get-started/linux-macos-setup.html)。

先安装依赖：

```bash
sudo apt update
sudo apt install -y git wget flex bison gperf python3 python3-pip python3-venv \
  cmake ninja-build ccache libffi-dev libssl-dev dfu-util libusb-1.0-0 build-essential
```

首次安装 SDK；如果该目录已存在，先核对它，不要覆盖现有安装：

```bash
mkdir -p "$HOME/esp"
git clone --branch v5.5.5 --recursive \
  https://github.com/espressif/esp-idf.git "$HOME/esp/esp-idf-v5.5.5"
cd "$HOME/esp/esp-idf-v5.5.5"
./install.sh esp32c3
. ./export.sh
idf.py --version
```

每次新开终端都需要执行 `. "$HOME/esp/esp-idf-v5.5.5/export.sh"`，并确认版本为 v5.5.5。

原生构建使用独立目录，保持 Docker 缓存和产物不变。下面命令显式指定 CORE 及其配置，板型与配置不一致时构建失败。

```bash
cd /home/glory/ESP32SYNC
mkdir -p build-core/native
IDF_TARGET=esp32c3 idf.py -B build-core/native -D SYNC_BOARD=core \
  -D SDKCONFIG="$PWD/build-core/native/sdkconfig" \
  -D SDKCONFIG_DEFAULTS="$PWD/sdkconfig.defaults;$PWD/boards/core.defaults" build size
python scripts/check_iram.py build-core/native
python scripts/package_firmware.py --board core --build-dir build-core/native --output-dir dist/core/native
python scripts/verify_package.py dist/core/native core production
```

原生构建的清单中 Docker 摘要仅指固定的参考环境，需另记实际 SDK 和工具链版本。按第 9 节使用原生 esptool 烧录时，将文件路径改成 `dist/core/native/`。

## 12 部署完成检查表

- [ ] 芯片确认为 ESP32-C3，Flash 容量为 4 MB。
- [ ] 使用固定 ESP-IDF v5.5.5，编译与 IRAM 检查通过，固件 SHA-256 匹配。
- [ ] 已选择合适的分段或合并烧录方式，并了解是否清除配置。
- [ ] USB 写入与校验成功，开发板复位后进入应用。
- [ ] 可连接设备热点并打开 `http://192.168.0.1/`。
- [ ] 已重新校时，时间来源和校时次数符合预期。
- [ ] PPS、MID360 与 Seeker 发送计数持续增加；Seeker 默认 enabled=true，关闭时间包时其发送计数才为 0；异常计数正常。
- [ ] 已检查 Wi-Fi、指示灯设置保存及断电恢复。
- [ ] 如需接收设备，已测量板端波形，分别确认 Seeker 与 MID360 同步状态。
- [ ] 已保存固件包、板卡信息和 [硬件验收记录](ACCEPTANCE.md)。
