# ESP32-C3 热点不可见：证据与执行步骤

记录日期：2026-10-24，目标板 `/dev/ttyACM0`，ESP-IDF v5.5.5。

**最新结果：用户已编译、烧录 34 qdBm 生产固件，确认能搜索热点并正常打开首页；连接、DHCP 与约 6 分钟运行日志均有实机证据。** 见 [实机复测记录](verification/2026-10-24-wifi-recovery.md)。以下对照流程保留用于复发或其他板卡排查；当前可继续使用已验证的生产版本。

## 已确认和仍待确认

此前使用 `./scripts/flash.sh /dev/ttyACM0 flash`。保存的烧录日志显示 bootloader `0x0`、分区表 `0x8000`、应用 `0x10000` 均写入并通过哈希校验；芯片识别为 ESP32-C3 v0.4、4 MB Flash。用户启动日志显示 `esp32_sync`、ELF SHA 前缀 `314b5e8b6`、`wifi:mode : softAP`、BSSID `9c:96:d5:b0:97:b9`，并成功启动 `192.168.0.1` 的 DHCP 服务。

这些证据说明旧应用已被执行，AP 初始化接口返回成功；不能据此证明空中存在可接收的 Beacon。`ESP_ERR_NVS_NOT_FOUND; using 300 ms` 只表示首次缺少蓝灯设置，不是 NVS 初始化失败；PHY 重新校准提示也不能单独证明 Flash 损坏。日志末尾的一次 USB 断开及 `USB_UART_CHIP_RESET` 不能确定应用持续复位，应观察连续日志与 uptime。

用户此前反馈正常复位和独立 USB 电源近距离测试仍无热点；此次低功率生产版本已恢复连接和首页访问。结果支持发射功率与板卡兼容性的方向，**尚不能进一步定位稳压、天线或驱动因素**。两路 PPS/GPRMC、蓝灯、网页、配置持久化等有实现和软件测试；实机日志也显示 UART 任务持续完成发送，物理波形、长期压力与雷达锁定仍待全链路验收。

实现依据：[Espressif v5.5.5 Wi-Fi API](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32c3/api-reference/network/esp_wifi.html#_CPPv425esp_wifi_set_max_tx_power6int8_t) 要求在 Wi-Fi 启动后设置最大功率，单位为 0.25 dBm。默认改为 `34`（请求 8.5 dBm）；驱动、PHY 与地区限制可能影响实际值，启动日志会回读。该设置每次初始启动、修改 Wi-Fi 和失败回退均执行。

## CORE 1.3.0 补充

先查看[当前实机结果](verification/2026-12-28-core.md)。以下操作使用 CORE，SuperMini 需将命令与路径中的 `core` 换为 `supermini`。原有 2026-10 的故障记录只作历史对照。CORE 的原生 USB 控制台与板载 Type-C 接线不同，使用 `./scripts/flash.sh core /dev/ttyACM0 monitor` 查看应用日志。发生异常时先核对 uptime、复位原因和 AP_START，再看同一 BSSID 是否可见、DHCP 是否成功以及网页能否连接。扫描不到时隔几秒重复扫描。打开第三方串口工具若使 uptime 归零，检查 DTR/RTS。

## 1 构建并核对生产固件

在能访问 Docker 和开发板的宿主机执行。先退出占用串口的监视器，工作目录为项目根目录：

```bash
cd /home/glory/ESP32SYNC
./scripts/test.sh
./scripts/test-http.sh
./scripts/build.sh core
```

若测试提示 LeakSanitizer 不能在 ptrace 下运行，可在相同受限环境用 `ASAN_OPTIONS=detect_leaks=0 ./scripts/test.sh` 验证 ASan/UBSan；这不包含内存泄漏检查。构建必须正常结束；不能将上次的 bin 当作新结果。

检查实际编译功率和所有发布镜像的摘要：

```bash
python3 - <<'PY'
import hashlib, json, pathlib
d = pathlib.Path('dist/core/production')
m = json.loads((d / 'manifest.json').read_text())
c = json.loads((d / 'sdkconfig.json').read_text())
assert m['project'] == 'esp32_sync' and m['target'] == 'esp32c3'
assert m['profile'] == 'production'
assert m['wifi_tx_power_requested_qdbm'] == c['SYNC_WIFI_TX_POWER_QDBM'] == 34
for f in m['files']:
    assert hashlib.sha256((d / f['file']).read_bytes()).hexdigest() == f['sha256'], f['file']
print('Production package verified: 34 qdBm; hardware acceptance still pending')
PY
```

打包器读取 `build-core/production/config/sdkconfig.json`。旧构建缺少功率字段时会拒绝打包，且不改动原发布文件。生产构建仍必须通过 PPS/IRAM 检查。生产固件与诊断固件的项目名、输出目录和合并镜像名称均不同。

修改 `sdkconfig.defaults` 不会覆盖已生成的 `sdkconfig`。本次两者均已设置 34；若需 A/B 功率测试，使用下面的固定镜像打开 `menuconfig`，在 `ESP32 SYNC Wi-Fi → Maximum AP TX power` 中修改，然后重建、重新烧录并核对回读值：

```bash
esp_idf_image='espressif/idf:v5.5.5@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2'
docker run --rm -it --user "$(id -u):$(id -g)" \
  -e IDF_TARGET=esp32c3 -v "$PWD:/project" -w /project "$esp_idf_image" \
  idf.py -B build-core/production -D SYNC_BOARD=core -D SDKCONFIG=/project/build-core/production/sdkconfig menuconfig
```

可以比较 34 与 60（请求 15 dBm）；必要时再试 8（请求 2 dBm）。每次只改功率，保持板卡、电源、终端、距离和信道一致，记录实际回读值，测试后恢复 34。单次恢复可见只能支持兼容性假设，不能单独区分供电、板上天线或驱动因素。

## 2 分段烧录与运行检查

```bash
./scripts/flash.sh core /dev/ttyACM0 flash
./scripts/flash.sh core /dev/ttyACM0 monitor
```

松开 BOOT 后按一次 RESET，观察至少 30 秒。预期包含（事件与参数日志的先后可能不同）：

```text
app: Boot esp_reset_reason=...
app: settings_init: ESP_OK; LED=300 ms
app: sync_output_start: ESP_OK
network: event: AP_START
network: AP config: SSID="ESP32_SYNC" bytes=10 hidden=0 channel=1 auth=0
network: AP BSSID=9c:96:d5:b0:97:b9
network: AP actual channel=1 secondary=0
network: AP TX power: requested=34 actual=34 qdBm (0.25 dBm units)
network: AP ready at http://192.168.0.1/ (DHCP .100-.150)
app: network_start: ESP_OK
app: web_server_start: ESP_OK
app: health uptime_ms=... running=1 pps=... tx=... dropped=0 timer_faults=0 tx_errors=0 ...
```

SSID、密码模式、蓝灯时长和 BSSID 以实际日志为准；分段烧录保留已有有效配置。不要仅搜索默认名称。每 5 秒 health 的 uptime/PPS/TX 应持续增加；若 uptime 反复归零，保存完整 panic、复位原因或供电相关日志。`running=0` 表示输出异常，不代表 Wi-Fi 也一定停止。

用支持 2.4 GHz 的手机和另一台电脑在约 0.3–1 米处扫描。Linux NetworkManager 可先查接口，再执行（将接口名替换为实际值）：

```bash
nmcli device status
nmcli device wifi list ifname wlp0s20f3 --rescan yes
```

按 BSSID、信道 1、频率 2412 MHz 和 SSID 核对结果。重新扫描几次并记录信号强度。若不使用 NetworkManager，可用 `sudo iw dev wlp0s20f3 scan freq 2412` 查看扫描结果。

发现热点后连接，保持“无互联网”连接。设备应分配 `192.168.0.100–150`，串口出现 `station connected` 和 `DHCP assigned`。随后执行：

```bash
curl --noproxy '*' --max-time 5 http://192.168.0.1/api/status
curl --noproxy '*' --max-time 5 http://192.168.0.1/api/config
```

修改 Wi-Fi 后重连，确认每次重新出现功率设置日志；保存蓝灯不应重启 AP。网页成功后继续按 [验收文档](ACCEPTANCE.md) 测量输出与雷达同步。

## 3 仍不可见时烧录独立热点

独立工程采用 [Espressif v5.5.5 SoftAP 示例](https://github.com/espressif/esp-idf/tree/v5.5.5/examples/wifi/getting_started/softAP) 的初始化流程，仅运行 Wi-Fi、默认 DHCP 与健康日志，不链接生产应用的网络、设置、输出或网页模块。烧录它会暂时停止 PPS/GPRMC 及蓝灯服务。

默认参数为：开放 SSID **ESP32_SYNC_DIAG**、2.4 GHz 信道 1、功率请求 34、默认 DHCP 网段 **192.168.4.0/24**、网关 **192.168.4.1**。它不提供 HTTP 服务，浏览器打不开网页不能作为失败标准。

```bash
./scripts/build-ap-probe.sh core
```

成功后生成 `build-core/ap-probe/esp32_sync_ap_probe.elf` 和 `dist/core/ap-probe/`，不会覆盖生产 bin。核对诊断包：

```bash
python3 - <<'PY'
import hashlib, json, pathlib
d = pathlib.Path('dist/core/ap-probe')
m = json.loads((d / 'manifest.json').read_text())
assert m['project'] == 'esp32_sync_ap_probe' and m['profile'] == 'ap-probe'
assert m['wifi_tx_power_requested_qdbm'] == 34
for f in m['files']:
    assert hashlib.sha256((d / f['file']).read_bytes()).hexdigest() == f['sha256'], f['file']
print('Probe package verified')
PY
./scripts/flash-ap-probe.sh core /dev/ttyACM0 flash
./scripts/flash-ap-probe.sh core /dev/ttyACM0 monitor
```

观察 `probe_start: ESP_OK`、`requested=34 actual=...`、`AP ready: SSID=ESP32_SYNC_DIAG`，以及每 5 秒递增的 uptime。在相同位置和终端上重新扫描，连接并确认获得 `192.168.4.x` 地址、串口有 DHCP 分配事件。

该脚本分段烧录，沿用相同分区表。诊断程序使用 `WIFI_STORAGE_RAM`，不读取/写入生产 `sync` 命名空间，也不自动擦除 NVS。PHY/驱动仍可能使用自己的校准存储。NVS 初始化失败时保留数据并打印错误，应先保存日志再决定恢复操作。**不要用诊断合并镜像做保留配置测试**：从 0x0 连续烧录的合并镜像会覆盖 NVS。

诊断工程也可在独立配置中改功率（不会改变生产 sdkconfig）：

```bash
docker run --rm -it --user "$(id -u):$(id -g)" \
  -e IDF_TARGET=esp32c3 -v "$PWD:/project" -w /project "$esp_idf_image" \
  idf.py -C diagnostics/softap -B /project/build-core/ap-probe -D SYNC_BOARD=core -D SDKCONFIG=/project/build-core/ap-probe/sdkconfig menuconfig
./scripts/build-ap-probe.sh core
```

## 4 判定和下一步

| 对照结果 | 解释与下一步 |
|---|---|
| 低功率生产固件可见，旧基线不可见 | 支持功率/板卡兼容性方向；保持相同条件重复验证，并检查重启、更新、连接、DHCP 和输出压力场景 |
| 独立热点可见，生产固件不可见 | 射频链路至少能运行；比较 SSID、hidden、信道、功率、复位和输出异常日志，继续隔离生产任务/配置；保存配置需清除时先明确备份和恢复影响 |
| 两者可见但生产网页打不开 | 转入 DHCP、路由与 HTTP 排查；确认 `.0.x` 和 `.4.x` 网段差异以及其他网卡/VPN 路由冲突 |
| 两者持续运行但两个终端都不可见 | 在同一 USB 线/电源/位置烧录另一块已知正常 C3 比较；检查天线及匹配元件、3.3V 稳定性，再考虑换板或驱动/PHY 对比，不能仅凭初始化成功判定硬件正常 |
| 只有一个终端不可见 | 检查该终端 2.4 GHz 扫描、监管域与扫描缓存；另一个终端按 BSSID 成功扫描可证明空口存在 |
| uptime 反复重置、panic、brownout 或电源掉线 | 优先处理完整日志指向的复位/电源问题；更换电源仍失败不等于排除板上稳压与射频硬件 |

需要保留的记录：构建 manifest、芯片/板型、实际 SSID/BSSID/信道/功率、至少 30 秒日志、两个终端扫描结果、电源和距离、诊断与生产对照结果。未见热点时，反复整片擦除不能代替这些证据。

## 5 恢复生产固件与旧基线

结束诊断后退出监视器（`Ctrl+]`），恢复生产应用：

```bash
./scripts/build.sh core
./scripts/flash.sh core /dev/ttyACM0 flash
./scripts/flash.sh core /dev/ttyACM0 monitor
```

核对项目名 `esp32_sync`、生产 SSID 和功率日志、PPS/TX 增长及已保存蓝灯设置，然后重新校时。

改动前完整固件与烧录日志保存在 `dist/baseline-20261024T135327Z/`。旧应用 SHA-256 为 `888279119f06c2d6076b033185f50fdf1d95b6ec45a6978f9aef77352cd7acee`，旧合并镜像为 `c4688766aa047002d50aff416e4df2a028ba6827123efbd6fa881440632bc59b`。这是成功启动但热点不可见的基线，不能作为已修复版本交付。

若要回到该基线进行同板 A/B，可在已安装本项目规定版本 esptool 的宿主机执行以下分段写入；不要混用其他批次文件：

```bash
python -m esptool --chip esp32c3 --port /dev/ttyACM0 \
  write_flash --flash_mode dio --flash_freq 80m --flash_size 4MB \
  0x0 dist/baseline-20261024T135327Z/bootloader.bin \
  0x8000 dist/baseline-20261024T135327Z/partition-table.bin \
  0x10000 dist/baseline-20261024T135327Z/esp32_sync.bin
```

## 本次执行边界

初次实现时，本执行环境运行构建和 HTTP 测试受 Docker socket `connect: operation not permitted` 限制，串口及原生工具链也不可用。用户随后在宿主机完成了低功率版本编译与烧录，并确认热点和首页恢复；当前 build/dist 的 ELF/应用摘要已与该日志核对一致，旧基线保存在独立备份目录。

本次根据实机日志追加了副信道枚举初始化/读回校验，并扩展健康日志，主机 C/JavaScript/Python 测试均通过（ASan/UBSan，关闭受限环境不支持的泄漏检测）。追加修正的构建及 HTTP 测试仍被同一 Docker 限制阻止，未修改用户已验证的 dist bin。`hardware_acceptance` 保留 `NOT_RUN`，表示全量物理波形、长期压力及双雷达验收尚未完成；基本热点/连接/DHCP/首页的成功记录单独保存在复测文档中。
