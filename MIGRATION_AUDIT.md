# RoboCupVision v0.9.0 迁移审查

## 源码基线

`dev-v090-maixcam-native` 从 `v0.8.0-tricolor` 的 `8c3aed2` 创建，该提交包含数字与三色板的全画面路径。`v0.8.0-motion` 的 `26419d7` 是从 `v0.7.0` 分出的另一条开发线，运动质量门控、预测及投票需要单独整合和复测。现有两个分支及 `v0.7.0` 标签均保留。

| 部位 | 实际代码及依赖 |
| --- | --- |
| Ubuntu 入口与配置 | `CMakeLists.txt`、`mvp/CMakeLists.txt`、`mvp/main.cpp`，C++17、OpenCV `FileStorage` YAML、`Threads::Threads`。 |
| 输入 | `mvp/feed.cpp` 使用 `InputFrame`，通过最新帧槽交给处理线程。`lesson08_capture.cpp` 用 OpenCV VideoIO 的 FFmpeg 后端接收 RTSP，MJPEG/文件另有读入路径。板端直接取帧后应继续传递 BGR `cv::Mat`、时间和流重建标志。 |
| 数字牌 | `mvp/board_detector.cpp`、`mvp/auto_plate.cpp`、`board_tracker.cpp`、`mvp/route.cpp`。几何、四角、透视变换、追踪和重捕获在实际应用路径；`lesson02_preprocess.cpp`、`lesson04_perspective.cpp`、`lesson05_led_state.cpp` 是教学入口。`digit_recognition.cpp` 内置数字模板，包含 blue_core、gray、Otsu 和模板距离，无需把 `data/` 历史图片打进部署包。 |
| 三色板 | `mvp/light_full_frame.cpp`、`mvp/light.cpp`、`mvp/light_tracking.cpp`。使用 HSV/Lab、连通域、轮廓和单独状态机；`mvp/dual.cpp` 整合两套输出。 |
| UART | `mvp/serial_status.cpp` 管理唯一串口发送线程、数字重发和颜色周期同步。`uart_client/src/uart_client.cpp` 通过 Linux termios，设备路径由配置指定。保留 115200 8N1 和原消息。 |
| 原生 OpenCV 范围 | 核心路径需要 core、imgproc、calib3d、video（光流）。`dual.cpp` 的调试截图涉及 imgcodecs，桌面界面涉及 highgui，旧输入涉及 videoio。WSL Ubuntu 的 OpenCV 实测为 4.6.0；`pkg-config` 读到 libavformat 60.16.100，具体运行时链接需对目标 ELF 单独核验。 |

## USB NCM 板端实测

通过 `10.203.33.1` 的 SSH 查询。测试未安装应用或修改启动设置。

| 项目 | 板端结果 |
| --- | --- |
| 系统 | Linux 5.10.4-tag-，Buildroot 2023.11.2，系统版本标识 `-gd4003f15b` |
| 架构 | `uname -m` 为 `riscv64`，`/proc/cpuinfo` 报告 `rv64imafdvcsu`、`sv39` |
| device_id | `/boot/board` 与 `maix.sys.device_id()` 均为 `maixcam` |
| 内存 | 127.8 MiB，总体约 68.8 MiB 可用，无 swap（采样时） |
| 存储 | 根分区约 29.1 GiB，约 26.3 GiB 可用 |
| 摄像头 | 没有 `/dev/video*`；使用官方 MaixCDK Camera API 验证板载采集 |
| UART | `/dev/ttyS0` 至 `/dev/ttyS4`。一次 Maix 运行时初始化明确打开 UART0（A16/A17、`ttyS0`）。设备存在不代表引脚已经映射或空闲。 |
| 软件与目标 | 板上 `maix.sys.runtime_version()` 返回 `1.24.0`，属于运行时版本。交叉目标候选 `maixcam`，产出还需验证 RISC-V ELF 与驱动 ABI。 |

后续 SSH 查到 `/dev/cvi-vi`、`/dev/cvi-vpss`、`/dev/cvi-mipi-rx` 和多种 RISC-V musl 加载器。系统 OpenCV 为 4.9.0（SONAME 409），包括 core、imgproc、video、calib3d 和 imgcodecs。官方 MaixCDK 源码修订 `2bfcbdb27c5ab87e35111b2f28bdd72f641bdc2e` 的 `maixcam` 工具链为 RISC-V T-Head musl，官方预编译 OpenCV 也是 4.9.0。采样时原 MaixVision RTSP 示例仍在板上运行，原生测试须先释放摄像头。

UART1 已实测无用户态打开者。Maix pinmux 支持并成功回读 A19/UART1_TX、A18/UART1_RX，`/dev/ttyS1` 的 termios 回读为 115200 8N1，无软硬流控。测试后恢复 A19/UART1_RTS、A18/GPIOA18 及原 termios。该检查未发送线路数据。

原生业务输入没有 VideoIO。完整 Release ELF 的 `NEEDED` 仍包含 SDK 的 FFmpeg 库，例如 `libavcodec.so.58`、`libavformat.so.58`。ELF 检查为 64 位 RISC-V、双精度浮点 ABI，解释器为 `/lib/ld-musl-riscv64v0p7_xthead.so.1`，与板端提供的加载器一致。

SDK 预编译 OpenCV 实际缺少 `calib3d` 头文件和库。数字跟踪使用 `findHomography` 与 `estimateAffinePartial2D`，需要保留两者。构建补充 OpenCV 官方 4.9.0 声明及从本机 MaixCAM-Lite 读取的 `calib3d`、`features2d`、`flann` RISC-V 目标库；运行时继续由板端系统提供。详见 [交叉编译说明](BUILD_GUIDE.md)。

按更新后的迁移策略，正式程序直接复用双板运行循环。摄像头适配与两套算法在同一应用中编译，摄像头内部测试在集成应用上执行。

官方参考 [MaixCDK 快速入门](https://wiki.sipeed.com/maixcdk/doc/) · [Camera API](https://wiki.sipeed.com/maixcdk/api/maix/camera.html) · [设备信息 API](https://wiki.sipeed.com/maixcdk/api/maix/sys.html)
