# Gemini 2L 同步说明更新的编译与 USB 烧录

日期：2026-11-23。目标板：ESP32-C3 SuperMini，4 MB Flash；USB 串口 `/dev/ttyACM0`，设备 MAC `9c:96:d5:b0:97:b8`，芯片 revision v0.4。固定 ESP-IDF v5.5.5，应用版本保持 1.2.0。

本次将当前工作区的固件编译并分段烧录到 USB 连接的 ESP32。嵌入的网页帮助默认接法为 **ESP32 稳压 3V3 → 相机 1 脚 VCC、GPIO10 → 6 脚 VSYNC_IN、GND → 8 脚**，直接触发；相机配置说明补充了 30 fps 档位的最小触发间隔 80 ms、最高 12 Hz，与本项目 10 Hz / 100 ms 输入的关系。详细说明见 [Gemini 2L 同步说明](../GEMINI_2L_SYNC.md)。

## 构建与烧录

依次运行 `./scripts/test.sh`、`./scripts/test-http.sh`、`./scripts/build.sh` 和 `./scripts/flash.sh /dev/ttyACM0 flash`，均成功完成。

| 检查 | 结果 |
|---|---|
| 主机测试 | PASS；两种 Seeker 配置的输出仿真、Gemini 触发与校时、设置、网络、网页和固件打包测试 |
| HTTP 测试 | PASS；Gemini 状态字段、原接口兼容及配置/校时处理 |
| 构建与 IRAM | PASS；20 个项目 ISR 函数、5 个 SDK 入口、GPIO 单次写入及 UART idle 预置检查 |
| 固件包 | PASS；manifest 全部 SHA-256、build/dist 应用一致，应用内嵌完整新版 HTML |
| 分段写入 | PASS；bootloader、应用和分区表均显示 `Hash of data verified` |

| 产物 | 字节数 | SHA-256 |
|---|---|---|
| `dist/esp32_sync.bin` | 952,992 | `ed5b4a3e867aaad3afa511c177cd838e81b4365ed1293275c6c732a1fab32973` |
| `dist/esp32-sync-merged.bin` | 1,018,528 | `6a0bff82ab862db637814c9a1cecdccd132fbf4cf7573b95daf674c8dfcbdf59` |

本次实际使用分段烧录，未使用合并镜像。擦写范围为 `0x00000000–0x00005fff`、`0x00010000–0x000f8fff`、`0x00008000–0x00008fff`，未擦除 NVS 所在的 `0x9000–0xefff`。升级前固件包和 NVS 备份保存在本地 `build-host/gemini-sync-2026-11-23/`，不纳入版本控制。

## 设备回读与启动

| 检查 | 实测结果 |
|---|---|
| 新版帮助内容 | 从设备 Flash 地址 `0x236f0` 回读 14,336 字节，与 `main/web/index.html` 加结尾 NUL 逐字节一致 |
| 固件身份 | 启动版本 1.2.0，ELF SHA-256 日志前缀 `43120b7be` 与本次 `build/esp32_sync.elf` 匹配 |
| 初始化 | `settings_init`、`sync_output_start`、`network_start`、`web_server_start` 均为 `ESP_OK` |
| 配置保留 | 烧录前后 NVS 的项目 `sync` 命名空间记录一致，包括 `wifi_v1` 与 `led_ms_v1`；启动回读 SSID=`ESP32_SYNC`、开放网络、蓝灯 200 ms |
| NVS 整区差异 | 变化仅涉及 `phy/cal_data`；整区并非逐字节一致，不能用整区摘要变化判断项目设置丢失 |
| 运行观察 | 5 份串口健康快照，uptime 5,008→25,012 ms；`running=1`，PPS 5→26，Gemini 计数 50→251 |
| 异常与边界 | 定时器故障、发送错误、队列丢弃均为 0，软件记录的最长定时器响应延迟 4 µs；MID360 首份快照已有 1 次丢弃，后续保持 1；Seeker 丢弃为 0 |

日志与回读结果位于本地 `build-host/gemini-sync-2026-11-23/`：`tests.log`、`http-tests.log`、`build.log`、`flash.log`、`startup.log`、`verification-pass.log` 和 `summary.json`。设备启动日志仅打印 ELF 摘要前缀，身份核对使用该实际输出前缀。

## 验证边界

主机未连接 ESP32 热点，本次没有通过实际 HTTP 请求或浏览器访问设备页面；已通过物理 Flash 回读确认新版帮助写入，并通过启动日志确认 HTTP 服务正常启动。

本次未测量 GPIO10/相机端电平、脉宽、抖动或实际相机帧率，未验证 3.3V 接线下的相机接收。`dist/manifest.json` 的 `hardware_acceptance` 保持 **NOT_RUN**。串口发送计数与软件定时器延迟不替代物理波形和相机验收。
