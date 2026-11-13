# 低功率生产固件的实机复测

来源：用户提供的启动及约 365 秒连续运行日志，以及随后确认“能搜索到热点，并正常打开 http://192.168.0.1/ 首页”。日志为用户在宿主机运行 `./scripts/flash.sh /dev/ttyACM0 monitor` 后采集；本文是证据摘录和判读，不是完整原始日志。

## 已确认的结果

| 项目 | 证据与结论 |
|---|---|
| 新版本已运行 | `esp32_sync`、ESP-IDF v5.5.5、编译时间 `Oct 24 2026 14:11:18`、ELF SHA 前缀 `e54e61214` |
| 芯片和启动分区 | ESP32-C3 v0.4、DIO 80 MHz、4 MB、factory 应用偏移 `0x10000` |
| 设置和输出启动 | `settings_init: ESP_OK`、默认 LED 300 ms、`sync_output_start: ESP_OK` |
| AP 参数 | `ESP32_SYNC`、非隐藏、开放认证、主信道 1、BSSID `9c:96:d5:b0:97:b9` |
| 功率策略生效 | `requested=34 actual=34 qdBm`，即请求/回读上限均为 8.5 dBm |
| 无线连接和 DHCP | 约 146 秒时出现客户端加入，随后向其分配 `192.168.0.100` |
| 网页 | `web_server_start: ESP_OK`，用户确认首页可以正常打开 |
| 软件运行状态 | uptime 增加至 `365010 ms`，`running=1`、PPS=365、TX 完成计数=364；dropped、timer_faults、tx_errors 始终为 0 |
| 定时器响应统计 | `max_alarm_late_us` 最大为 5；这是软件报警处理迟到统计，不能解释为双路物理边沿差 |

关键原始行摘录：

```text
I (194) app_init: Compile time:     Oct 24 2026 14:11:18
I (195) app_init: ELF file SHA256:  e54e61214...
I (203) app: settings_init: ESP_OK; LED=300 ms
I (204) app: sync_output_start: ESP_OK
I (254) network: AP config: SSID="ESP32_SYNC" bytes=10 hidden=0 channel=1 auth=0
I (255) network: AP TX power: requested=34 actual=34 qdBm (0.25 dBm units)
I (257) app: web_server_start: ESP_OK
I (146464) network: event: station connected 3a:e9:f3:f9:eb:66 aid=1
I (146828) network: event: DHCP assigned 192.168.0.100 to 3a:e9:f3:f9:eb:66
I (365207) app: health uptime_ms=365010 running=1 pps=365 tx=364 dropped=0 timer_faults=0 tx_errors=0 max_alarm_late_us=5
```

当前 `build/esp32_sync.elf` 的完整 SHA-256 为 `e54e6121408291cec40328775cf02006d0bb9fadaaec43563e8dffe6d1540f7a`，与启动日志前缀一致。已逐项复核 `dist/manifest.json` 的文件摘要，并确认 build/dist 应用镜像逐字节一致：

| 镜像 | 字节数 | SHA-256 |
|---|---|---|
| `dist/esp32_sync.bin` | 940608 | `666ee1a496fa8cc94ebde77cc9c89654d7fab34c31e5e86c6397e7bab48b95fa` |
| `dist/esp32-sync-merged.bin` | 1006144 | `3a43b01d15847f226f40af9ade94d4b8b749032b8bdc902f14edf253faee8933` |

这次复测证明低功率版本在该板上可以提供热点、分配地址并打开首页，原先“应用启动但热点不可用”的现象已经恢复。降功率与恢复之间支持板卡/射频/供电兼容性的判断；尚无保持所有条件一致的高低功率重复 A/B 或电源测量，不能进一步断定是稳压、天线或驱动中的哪一项，也不能给出硬件故障定论。

## 日志中的其他现象

- `LED configuration unavailable: ESP_ERR_NVS_NOT_FOUND`：没有保存过蓝灯配置，采用默认 300 ms；随后的 `settings_init: ESP_OK` 已证明设置初始化成功。
- 开头 `USB_UART_CHIP_RESET` / `esp_reset_reason=11`：记录 USB 引起的本次复位。后续约 365 秒 uptime 连续递增，没有持续复位的证据。
- `/favicon.ico` 404：浏览器请求的网站图标没有对应资源，不影响首页及配置接口。
- `recv:104`：表示连接被对端重置，见 [Espressif Socket 错误说明](https://docs.espressif.com/projects/esp-techpedia/zh_CN/latest/esp-friends/advanced-development/protocol/socket-troubleshooting.html)。仅这两条警告不足以断定 HTTP 服务异常；结合用户确认首页正常，当前没有服务故障证据。
- `pps=N, tx=N-1`：PPS 序号在上升沿增加，TX 完成计数在沿后约 200 ms 提交并发完报文后增加。周期内采样可能相差 1；校时也会改变日志相对输出周期的相位。此日志每 5 秒采样，持续观察到差 1 本身不能证明丢帧或完整无丢帧，需要结合最新 TX 序号、时间、计数和波形判断。

可在连接开发板的终端读取已有状态接口，不需要先换诊断固件：

```bash
curl --noproxy '*' --max-time 5 http://192.168.0.1/api/status
```

核对 `pps.sequence`、`uart.sequence`、`uart.count`、`uart.tx_delay_us`、`generation`、`calibration_count` 和 `counters`。在一个周期内取两次样本可看到 UART 序号跟随 PPS；若差值持续扩大或 dropped/tx_errors 增加，再排查发送路径。30 分钟连续运行及物理波形验收仍按 [ACCEPTANCE.md](../ACCEPTANCE.md) 执行。

## 本次追加的诊断日志修正

原日志出现 `AP actual channel=1 secondary=1070178817`，十六进制为 `0x3fc9a201`。这不是合法的副信道枚举值；[v5.5.5 的公开定义](https://github.com/espressif/esp-idf/blob/v5.5.5/components/esp_wifi/include/esp_wifi_types_generic.h) 仅有 NONE、ABOVE、BELOW（0、1、2）。

已检查与用户日志匹配的 ELF：`esp_wifi_get_channel` 分派到 `wifi_get_channel_process`，后者在 `0x4203f96a` 和 `0x4203f974` 对两个输出指针使用单字节 `sb` 写入。调用方原来声明了未初始化的 `wifi_second_chan_t secondary`，留下了枚举高位的栈数据。低字节 `01` 与日志中的客户端 `40U` 模式相符，不能把完整垃圾值理解为实际配置了异常信道。

已将整个枚举初始化为 NONE，同时校验返回范围；主机无线替身也改为单字节写回，并覆盖 0/1/2 和异常值，34/60 qdBm 测试均通过。此修正仅影响读回日志。健康日志追加 `tx_seq`、`queue_drops`、`generation`、`calibrations` 和 `tx_delay_us`，方便后续解释计数与校时关系。

**上述实机成功记录属于 14:11:18 编译的版本。追加的信道/健康日志修正已通过主机测试，但当前执行环境仍无法访问 Docker 或串口，尚未重新交叉编译、烧录；现有 dist 二进制未被修改。** 全量硬件验收未完成，manifest 的 `hardware_acceptance: NOT_RUN` 继续保留。
