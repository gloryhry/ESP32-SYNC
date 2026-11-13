# ESP32-C3 与 Jetson Orin Nano GPIO/PPS 硬件兼容性核查

核查日期：2026-10-27。对象为当前 ESP32SYNC v1.1.6 源码、`fast_livo2/src/seeker1/pps` 参考代码，以及 NVIDIA 官方 P3768 载板的 J12 排针。其他载板应另查原理图。本文没有执行烧录、示波器测量或接收端同步验收。

本轮核查的 `dist/manifest.json` 标记 version `1.1.6`、target `esp32c3`、production，`hardware_acceptance=NOT_RUN`；这些是磁盘产物元数据，不证明当前接收端已同步。`fast_livo2/src/seeker1/pps` 与 `seeker1/pps` 两目录的对应参考文件哈希一致：`pps_s.c` 为 `f04054ff83b645711a7813a30bec83de55fad632076e708fec12a9cfbdc42b3a`，`pps_s_main.c` 为 `5cfd2c10982a6ed0d4507f9421e08c3dc217c527b9e0ff7cb851e2b5bb21f01a`。[固件产物元数据](../../dist/manifest.json)

## 结论

**现有资料没有显示这两个平台存在必然导致 PPS 同步失败的 GPIO 电平冲突。** 官方 Orin Nano 开发板 J12 信号为 3.3 V；ESP32-C3 在 3.3 V 供电时也输出 3.3 V 逻辑。不能把 Orin 芯片/模组的部分 1.8 V 电压域直接当作 J12 的对外电平。NVIDIA 明确说明本次使用的 J12 pin 7 GPIO 和 pin 8 UART 经过 TXB0108 电平转换器。[NVIDIA 载板规范 §3.3、表 3-3、注 3/6，印刷页 21–23](https://developer.nvidia.com/downloads/assets/embedded/secure/jetson/orin_nano/docs/jetson_orin_nano_devkit_carrier_board_specification_sp.pdf)

**确实存在硬件差异，但主要是输出驱动、上电状态、复用和接收端负载条件。** ESP32 是直接推挽输出，Orin J12 是经自动方向转换器输出；不能把两者当成完全相同的电路。是否在当前接线、线缆和相机上形成失效，仍须检查相机端电压与波形。厂家同步说明未提供相机 PPS/RX 的 VIH、VIL、输入电流、允许负载或最小脉宽，暂时无法完成最坏条件的电气保证。[ESP32-C3 数据表 §5.4](https://documentation.espressif.com/esp32-c3_datasheet_en.html)、[厂家同步说明](</home/glory/Code/seeker1/doc/Seeker Omni Depth同步功能.pdf>)

## 1. 引脚映射：GPIO492 是 J12 物理 7 脚

| 功能 | 参考 Orin Nano 官方 J12 | 当前 ESP32SYNC |
|---|---|---|
| Seeker PPS | 物理 pin 7，GPIO09，SoC `PAC.06`，GPIO 控制器内 offset 144 | GPIO4 |
| Seeker 时间串口 TX | 物理 pin 8，UART1_TXD；参考程序打开 `/dev/ttyTHS0` | GPIO5，UART0 TX |
| 地 | 如物理 pin 6/9 等 GND | 开发板 GND，须与相机共地 |
| MID360 通道 | 该参考代码没有本项目第二路输出 | GPIO6 PPS、GPIO7 UART1 TX |

映射来源：[NVIDIA 表 3-3，第 22 页](https://developer.nvidia.com/downloads/assets/embedded/secure/jetson/orin_nano/docs/jetson_orin_nano_devkit_carrier_board_specification_sp.pdf)、[NVIDIA 官方 `gpio_pin_data.py` 的 `JETSON_ORIN_NX_PIN_DEFS`](https://github.com/NVIDIA/jetson-gpio/blob/master/lib/python/Jetson/GPIO/gpio_pin_data.py)、[相机厂家同步说明第 1–2 页](</home/glory/Code/seeker1/doc/Seeker Omni Depth同步功能.pdf>)、[本项目引脚初始化](../../main/sync_output.c#L346)。官方 GPIO 库的 Orin Nano 使用该 NX 引脚表。

NVIDIA R35.3.1 文档给出的 `tegra234-gpio` 示例 base 为 348，`PORT_AC` 起始 offset 为 138，因此 `PAC.06` 的编号为 `348 + 138 + 6 = 492`。**全局 GPIO 编号依赖运行内核分配的 base**；在其他版本上应查询 gpiochip/line name，不能无条件照搬 492。[NVIDIA GPIO 编号计算](https://docs.nvidia.com/jetson/archives/r35.3.1/DeveloperGuide/text/HR/JetsonModuleAdaptationAndBringUp/JetsonOrinNxNanoSeries.html#identifying-the-gpio-number)

参考文件的 `PPS_GPIO=492` 和 `gpio_request(..., "PAC.06")` 与此一致；其“GPIO18”注释不能作为实际接线依据。**J12 物理 pin 18 是 SPI1_CS0，不是该参考 PPS 引脚。**[参考源码](</home/glory/Code/fast_livo2/src/seeker1/pps/pps_s.c:16>)、[NVIDIA J12 引脚图，第 21 页](https://developer.nvidia.com/downloads/assets/embedded/secure/jetson/orin_nano/docs/jetson_orin_nano_devkit_carrier_board_specification_sp.pdf)

## 2. 电平和驱动方式

| 项目 | ESP32-C3 | Orin Nano 官方 P3768 J12 | 对 PPS 的含义 |
|---|---|---|---|
| 对外信号电平 | 对应 GPIO 电源域为 3.3 V 时采用 3.3 V 逻辑 | 所有接口信号为 3.3 V；电源脚另有 3.3/5 V | 没有“ESP32 是 3.3 V、参考排针是 1.8 V”的固有冲突 |
| 输出电路 | 本项目 `GPIO_MODE_OUTPUT`，非开漏；GPIO4/5/6/7 均设 `GPIO_DRIVE_CAP_2` | pin 7 PPS 和 pin 8 UART 经 TXB0108；自动方向、非反相，弱直流驱动 | 不需要为了模拟参考输出而改成开漏，也不能默认需要额外上拉 |
| 负载 | 芯片提供 mA 级驱动选项；当前固件未设置最强档 | 载板表对上述脚标注 ±20 µA，非 I2C 外部上拉/下拉应大于 50 kΩ | “Orin 能用而 ESP32 因驱动更弱而失败”缺少资料支持；实际负载仍需测量 |
| 高/低电平规格 | VOH ≥ 0.8×VDD；VOL ≤ 0.1×VDD（数据表标注高阻负载测量） | TXB0108 的 3.3 V B 侧在 ±20 µA 测试条件下，VOHB ≥ VCCB−0.4 V、VOLB ≤ 0.4 V | 数值不能脱离各自测试条件直接排序，也不能替代相机输入规格 |
| 长线/电容 | 直驱与线缆形成的反射、过冲和边沿由实际电路决定 | TXB0108 对负载电容、反射和外部上下拉敏感 | 短线能通不等于长线能通；1 Hz 周期不能消除快速边沿的信号完整性问题 |

依据：[ESP32-C3 数据表表 2-1 注 4、表 5-4](https://documentation.espressif.com/esp32-c3_datasheet_en.html)、[ESP-IDF v5.5.5 GPIO 模式及驱动配置](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32c3/api-reference/peripherals/gpio.html)、[本项目 `sync_output_start()`](../../main/sync_output.c#L346)、[NVIDIA 表 3-3 注 3](https://developer.nvidia.com/downloads/assets/embedded/secure/jetson/orin_nano/docs/jetson_orin_nano_devkit_carrier_board_specification_sp.pdf)、[TI TXB0108 Rev. L §5.5/5.6、§7.3.3/7.3.5](https://www.ti.com/lit/ds/symlink/txb0108.pdf)。

TI 对 TXB0108 给出最高 70 pF 负载的设计说明，并要求外部上下拉大于 50 kΩ；这不是“任何线缆在 70 pF 内就保证可用”。器件采用约 10 ns 的边沿加速 one-shot，反射、连接器和负载电容都影响输出。**Orin 排针并非更强的 GPIO 输出。**[TI §7.3.3–7.3.5，印刷页 17](https://www.ti.com/lit/ds/symlink/txb0108.pdf)

ESP32-C3 在 3.3 V 下的自身输入门限为 VIH ≥ 2.475 V、VIL ≤ 0.825 V。这是 **ESP32 的输入门限**，不是 Seeker 相机的输入门限，不能据此宣称相机一定接受 ESP32 的输出。数据表 40 mA/28 mA 是最强 PAD_DRIVER=3 条件下的典型源/灌电流，也不能拿来宣称当前 CAP_2 已实现该数值。[ESP32-C3 表 5-4 及脚注](https://documentation.espressif.com/esp32-c3_datasheet_en.html)

本项目通过 ESP-IDF 的 `gpio_set_drive_capability()` 设置 CAP_2，不能只从通用枚举值推断裸寄存器编码：ESP32-C3 的 GPIO2/3/4/5/18/19 对 DRV=1/2 有位交换特例，v5.5.5 的底层 HAL 已做修正。因此没有证据显示本项目因 GPIO4/5 这项编码差异误选了驱动档位；名义驱动档位也不是恒流源或负载可供电保证。[ESP-IDF v5.5.5 `gpio_ll_set_drive_capability()`](https://github.com/espressif/esp-idf/blob/v5.5.5/components/hal/esp32c3/include/hal/gpio_ll.h#L338)

## 3. 上电、复用与 UART

- ESP32-C3 GPIO4/5/6/7 分别复用 MTMS/MTDI/MTCK/MTDO，可由应用配置为 GPIO 或 UART。它们不是启动 strap；strap 是 GPIO2/8/9。外接传统 JTAG、其他代码重新配置或板上附加电路占用仍可能干扰。本项目已明确配置输出和 UART matrix，不能仅因“支持 JTAG”认定这些脚不能用。[ESP32-C3 表 2-4、§2.3.3/2.3.4、第 3 章](https://documentation.espressif.com/esp32-c3_datasheet_en.html)
- ESP32-C3 数据表表 2-2 列出 MTCK/MTDO 即 GPIO6/7 的约 5 ns 典型低电平上电毛刺。该项描述上电瞬态，仅据此不能认定持续不锁的原因；是否被具体接收端采到、是否留下持续错误状态，取决于其供电时序、输入滤波及固件恢复行为。本项目的 Seeker PPS 用 GPIO4，不能把 GPIO6 的毛刺直接套到 GPIO4。[ESP32-C3 表 2-2](https://documentation.espressif.com/esp32-c3_datasheet_en.html)
- Orin J12 pin 7、pin 8 的载板表列出 power-on default `pd`；可用功能还依赖 pinmux。只调用 `gpio_direction_output()` 不能自动证明外部针脚已正确复用。[NVIDIA 表 3-3](https://developer.nvidia.com/downloads/assets/embedded/secure/jetson/orin_nano/docs/jetson_orin_nano_devkit_carrier_board_specification_sp.pdf)、[NVIDIA Pinmux/GPIO 配置说明](https://docs.nvidia.com/jetson/archives/r35.3.1/DeveloperGuide/text/HR/JetsonModuleAdaptationAndBringUp/JetsonOrinNxNanoSeries.html)
- 当前 ESP32SYNC 启动时先将 PPS 数据寄存器置低，再启用输出；GPIO5/7 先预置 UART 空闲高，再配置输出和 UART，最后接通非反相 TX matrix，控制台使用 USB Serial/JTAG。以上是源码行为，不是从上电第一瞬间起的实测保证。[初始化实现](../../main/sync_output.c#L346)
- 两边讨论的都是 GPIO/UART 逻辑接口，不是带正负电压的 RS-232 物理接口。参考 `/dev/ttyTHS0` 和 ESP32 UART0 只是软件设备编号不同；接收端观察的是实际线电平、波特率、极性和数据。不可在没有相应收发器的情况下用 RS-232 输出替代这些信号。[NVIDIA J12 UART 定义](https://developer.nvidia.com/downloads/assets/embedded/secure/jetson/orin_nano/docs/jetson_orin_nano_devkit_carrier_board_specification_sp.pdf)、[相机接线说明](</home/glory/Code/seeker1/doc/Seeker Omni Depth同步功能.pdf>)

厂家说明的相机 GH1.25 同步接口，从接口端看左至右是 `GND RX PPS VCC`；其中 VCC 内部接 USB 5 V，厂家不建议连接外部电源。**VCC 是 5 V 不等于 PPS/RX 是 5 V 逻辑。**与信号兼容性有关的是 PPS/RX 输入规格和参考 3.3 V 输出接法。[厂家同步说明第 1 页](</home/glory/Code/seeker1/doc/Seeker Omni Depth同步功能.pdf>)

## 4. GPIO 硬件与当前 PPS/UART 时序分开判断

当前工程版本为 v1.1.6，`CONFIG_SYNC_SEEKER_TIME_PACKET=y`。GPIO4/6 的名义周期为 1 s、高电平 100 ms，使用 1 MHz GPTimer；Seeker 在共同下降沿之后入队发送 115200 8N1 的 24 字节时间包。这个版本已恢复下降沿后发送，不能按上升沿 ISR 发包实验版本描述。[版本](../../CMakeLists.txt#L3)、[参数](../../main/sync_core.h#L12)、[下降沿发送事件](../../main/sync_output.c#L198)、[当前输出说明](../../README.md#L5)

参考代码同样在 PPS 上升后等待约 100 ms，由工作队列拉低，再唤醒用户态读时间并发送 UART。它的 Linux hrtimer、工作队列和用户态调度与 ESP32 GPTimer/FreeRTOS 不同，**时序实现不同不等于 GPIO 电气不兼容**。[参考内核代码](</home/glory/Code/fast_livo2/src/seeker1/pps/pps_s.c:30>)、[参考用户态程序](</home/glory/Code/fast_livo2/src/seeker1/pps/pps_s_main.c:162>)

启动顺序也可能不同：参考在用户打开 `/dev/pps_s` 后启动定时器，ESP32 当前在输出初始化完成后自动开始；相机 USB 上电、内部接收器就绪与首个 PPS/UART 的先后关系尚未测量。相机是否能从丢失首个脉冲或半包中自动恢复，也未提供规格。另需区分脉冲同步与绝对 UTC：参考取主机 `CLOCK_REALTIME`，ESP32 未校时时从固定 `2026-01-01 00:00:00 UTC` 起算；日期不正确不能直接归因于 GPIO 硬件。[参考启动与时间采样](</home/glory/Code/fast_livo2/src/seeker1/pps/pps_s.c:37>)、[ESP32 启动](../../main/sync_output.c#L346)、[初始 UTC](../../main/sync_core.h#L24)

1 MHz 是定时器计数分辨率，不能自动推导出物理边沿误差 ≤1 µs；GPIO 寄存器写入、ISR 延迟、振荡器频偏、线缆传播和接收阈值都需要独立证据。当前资料也没有给出 Seeker 对 PPS 与首个 UART bit 的允许时间窗口，不能仅以名义时序相似完成验收。

## 5. 哪些差异可能形成失败，怎样判定

| 条件 | 是否可能导致同步失败 | 能确认/排除它的证据 |
|---|---|---|
| 按参考陈旧注释接物理 pin 18，而实际代码驱动 pin 7 | 会使 PPS 接错针 | 厂家/NVIDIA 引脚映射已明确；按实际针脚核对 |
| 相机实际采用 1.8 V 且不容忍 3.3 V，或为 5 V/光耦电流输入 | 可能；但现有厂家参考接法不能支持这样的默认假设 | 相机该接口的 VIH/VIL、最大输入电压、电流规格，或厂家确认 |
| 长线、额外上下拉、低阻负载、边沿振铃/多次过阈值 | 可能；两平台输出电路差异会改变结果 | 在相机 PPS 输入脚测高/低电压、边沿和振铃，保持同一线缆做 A/B |
| 外接 JTAG/板载电路占用、应用 pinmux 配置不符 | 可能 | 实际 IO 配置和 GPIO4/5 接收端波形；ESP32 GPIO dump 或 Orin pinmux 核查 |
| 上电毛刺或接收端先后上电问题 | 可能影响启动阶段，尚未证实 | 捕获从上电到首次有效 PPS/UART 的全过程 |
| 仅平台 CPU/操作系统、GPIO 名称或 UART 设备编号不同 | 不足以直接解释失败 | 接收端波形和实际协议一致时不应仅按平台名称归因 |
| UART 数据有效但 PPS 未送达/未被相机接受 | 会失去完整同步条件 | 在相机连接器同时采 PPS 和 RX；单独抓到 TX 字节不足以证明 |

最有区分力的验收是：**同一台相机、同一线缆、同一输入位置，分别接已确认可用的 Orin 和 ESP32，至少同时采 PPS/RX 两路**。记录接收点高低电压、1 s 周期、100 ms 高宽、每沿是否单次过阈值、UART 空闲高、115200 8N1 解码和 PPS 到首 bit 的间隔。若这些在接收点符合相机规格且相同，再检查相机固件解析/时间应用和 SDK 输出；不要把串口成功、烧录成功或网页计数增长直接当作 PPS 已锁定。

当前未完成的关键证据：相机 PPS/RX 电气门限、实际开发板原理图/附加负载、接收连接器处双通道波形，以及相机接受/应用时间的直接状态。本文结论限于资料与源码支持的兼容性判断。
