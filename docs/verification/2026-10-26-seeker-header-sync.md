# 2026-10-26 Seeker 原始 header 同步检查

## 结论

**四路鱼眼 ROS header 的时间戳一致，但没有完成到 ESP32 Unix UTC 时间基准的授时。** 这次检查未修改驱动或 ESP32 固件，驱动在 orbvi 容器中保持运行。

- 按要求执行 `roslaunch seeker 1seeker_nodelet.launch time_sync:=false`。
- ROS 节点 `/seeker_node` 存活，主动读取 `/seeker_node/time_sync=false`，`/use_sim_time=false`。
- 检查实际加载路径 `/catkin_ws/devel/lib/libseeker_nodelet.so` 和 `/catkin_ws/src/seeker1/libs/x86/libseeker.so`；源代码按 SDK `sec/nsec` 填充 `header.stamp`，没有启用主机时间回调。
- 四路图像使用同一 SDK 图像帧的 header，因此相同 stamp 只能证明发布内容一致，不能单独证明独立相机曝光或外部 PPS 电气边沿锁定。

## 连续采样结果

采样 **25.025 秒**，只保存序号、秒/纳秒、frame_id 与接收时刻，没有保存图像像素。共获得 48 次真实 ESP32 HTTP 状态快照，采样和 Header 解码错误为 0。

| 话题 | 消息数 | 首个原始 stamp | 最后原始 stamp | 相邻 stamp 中位间隔 / ms |
|---|---:|---|---|---:|
| `/fisheye/left/image_raw` | 250 | `305.000005812` | `329.900006490` | 100.000000 |
| `/fisheye/right/image_raw` | 250 | `305.000005812` | `329.900006490` | 100.000000 |
| `/fisheye/bright/image_raw` | 250 | `305.000005812` | `329.900006490` | 100.000000 |
| `/fisheye/bleft/image_raw` | 250 | `305.000005812` | `329.900006490` | 100.000000 |
| `/front/disparity/image_raw` | 126 | `304.707743000` | `329.707745000` | 200.000000 |
| `/imu_data_raw` | 5008 | `305.098012062` | `330.114833032` | 4.979333 |

四路鱼眼共有 **250 组完全相同的完整 stamp**；各流均未观察到时间戳回退或重复。这不等同于完整采样链路无丢帧；探针使用小队列，未对每个传感器序号做硬件丢帧验收。

ESP32 同期时间为 **2026-01-01 00:05:05.276 → 00:05:29.921 UTC**，即 Unix 秒在 `1767225905–1767225929` 范围；相机、深度、IMU 的 ROS 秒字段仍在 `304–330` 范围。相比 ESP32，四路图像 Header 到达时刻的差值约为 `-1767225600.35 s`；其中 1767225600 秒是历元差，约 0.35 秒的余量混有 USB/解码/发布及 HTTP 观测延迟，不能解释为 PPS 相位误差。

ESP32 采样期间时间来源保持 `boot`、generation=0，没有校时切换；Seeker 发送完成计数 **306 → 330**，发送端丢弃、队列丢弃、定时器故障、TX 错误均为 0。发送端计数正常不能证明相机接收了有效授时包。

## 复现与证据

当前相机驱动由 orbvi 内的 roslaunch 与 nodelet 持续运行，日志位于容器 `/tmp/seeker-sync-false-20261026-verify.log`。

原始记录与探针：

- [汇总 JSON](../../build-host/seeker-sync-20261026/summary.json)
- [ESP32 对照快照](../../build-host/seeker-sync-20261026/esp32.json)
- [左目原始 Header CSV](../../build-host/seeker-sync-20261026/fisheye_left_image_raw.csv)
- [IMU 原始 Header CSV](../../build-host/seeker-sync-20261026/imu_data_raw.csv)
- [探针源码](../../build-host/seeker-sync-20261026/probe.py)
- [驱动日志](../../build-host/seeker-sync-20261026/driver.log)

已运行的自动对照命令：

```bash
docker exec orbvi bash -lc 'source /opt/ros/noetic/setup.bash
source /catkin_ws/devel/setup.bash
python3 /tmp/esp32sync-seeker-probe-20261026.py'
```

结果 `utc_epoch_match=false`、退出码 **2**；该退出码表示原始 Header 未匹配 ESP32 时间基准，不是相机驱动退出。原始程序仍在运行，临时订阅探针已退出。

## 判断边界与后续定位

现有证据不能区分 GPIO5 到相机 RX 的接线、UART 波形/解析、设备固件授时功能或 SDK 内部时间处理。相机同步手册要求外部 PPS 与串口 RX 同时接入，并使用 `time_sync:=false`；当前启动参数符合该要求。下一步应核验 GPIO5 到 Seeker RX 的 115200 8N1 实际 24 字节、共地与 GPIO4 PPS 波形，再检查接收端是否应用了秒字段。未测量 PPS 相位差，未获得接收端锁定状态；未改用主机软件校时掩盖此次结果。
