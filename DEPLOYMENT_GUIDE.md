# v0.9.0 部署与串口

通过 USB NCM 上传通过完整性检查的 APP ZIP。先停止占用摄像头的 MaixVision RTSP 脚本。当前板端 APP 安装器位于 `/maixapp/apps/app_store/app_store`，官方安装参数形式为 `install /tmp/robocup_vision_maix_v0.9.0.zip`。安装后检查 `/maixapp/apps/robocup_vision_maix/`、`main.sh` 执行权限、配置和动态加载结果。手动运行可先在目录内执行 `sh ./main.sh`，日志在 `/maixapp/share/robocup_vision_maix/run.log`。测试完成可向测试进程发送 SIGTERM。

初始配置为 `640×480`、`30 FPS`、全画面双板，UART 目标为 `STM32_UART4`。以兼容的 3.3 V TTL 电平断电接线，测试前保持底盘电机输出禁用。板端已通过 pinmux 和 termios 实测确认下列 UART1 映射。`ttyS0` 由 Maix 运行时使用。

```text
MaixCAM-Lite UART1                         STM32 UART4
A19  (TX)  ──────────────────────────────> PC11 (RX)   必接
GND        ─────────────────────────────── GND         必接
A18  (RX)  <────────────────────────────── PC10 (TX)   可选
```

```yaml
uart:
  enabled: true
  target: STM32_UART4
  device: /dev/ttyS1
  baudrate: 115200
  data_bits: 8
  stop_bits: 1
  parity: none
  flow_control: none
  tx_pin: A19
  rx_pin: A18
```

应用通过 MaixCDK 配置并回读 A19/UART1_TX、A18/UART1_RX。单线程 `SerialStatus` 使用 Linux termios 以 115200 8N1 打开同一个 `/dev/ttyS1`，配置成功时记录 `SERIAL OPEN`。仅做视觉检查时可把 `enabled` 设为 `false`。

逻辑分析仪或 USB-TTL 接收端设为 115200 8N1、无流控，观察以 LF（`0x0A`）结束的 `1`、`2`、`3`、`RED`、`YELLOW` 和 `GREEN`。数字稳定后连续发两条相同行，再约每 100 ms 重发。颜色确认后立即发送，并约每 100 ms 同步一次。UNKNOWN 或失效只停止发送该板结果，电控颜色按其 300 ms 超时处理。

依次让 1/GREEN、2/YELLOW、3/RED 同框稳定显示，记录 STM32 接收端实际字节、连续数字对、颜色更新间隔和遮挡后最后一个有效颜色的时间。再断开 A19 → PC11，确认接收端颜色超时，然后恢复接线并核对重新收到的新鲜结果。仅拔下 TTL 信号线时 Maix 端的 `ttyS1` 节点仍存在；Linux 无法据此判断远端是否收到了消息。对本机设备打开或写失败，发送线程记录故障并每 500 ms 重试。

[MaixCDK 应用框架](https://wiki.sipeed.com/maixcdk/doc/convention/app.html) · [Sipeed UART 映射](https://wiki.sipeed.com/maixpy/doc/en/peripheral/uart.html) · [Sipeed IO 电平](https://wiki.sipeed.com/maixpy/doc/en/peripheral/pinmap.html)
