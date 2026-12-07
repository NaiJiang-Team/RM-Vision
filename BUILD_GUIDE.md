# v0.9.0 交叉编译

在 x86_64 Linux 或 WSL Linux 文件系统中保留完整仓库。`robocup_vision_maix` 编译时直接引用仓库中的共享 C++ 源码，包括数字模板；APP 不随包携带历史录像、图片或 Ubuntu 动态库。

```sh
git clone https://github.com/sipeed/MaixCDK.git
git -C MaixCDK checkout 2bfcbdb27c5ab87e35111b2f28bdd72f641bdc2e
export MAIXCDK_PATH="$PWD/MaixCDK"
python3 -m venv ~/.venvs/robocup-maix
. ~/.venvs/robocup-maix/bin/activate
python -m pip install -r "$MAIXCDK_PATH/requirements.txt"
cd /path/to/RoboCupVision/robocup_vision_maix
chmod +x main.sh
mkdir -p target-opencv/include/opencv2 target-opencv/lib
for module in calib3d features2d; do
  curl -fL "https://raw.githubusercontent.com/opencv/opencv/4.9.0/modules/$module/include/opencv2/$module.hpp" \
    -o "target-opencv/include/opencv2/$module.hpp"
done
for module in calib3d features2d flann; do
  scp "root@${MAIXCAM_IP:?set board IP}:/usr/lib/libopencv_$module.so.4.9.0" target-opencv/lib/
  readelf -h -d "target-opencv/lib/libopencv_$module.so.4.9.0" | grep -E 'RISC-V|SONAME'
done
maixcdk build -p maixcam --toolchain-id default
maixcdk release -p maixcam --toolchain-id default
find dist -maxdepth 3 -type f \( -name '*.zip' -o -name robocup_vision_maix \)
```

在 `dist` 的 Release 目录对实际可执行文件运行 `file`、`readelf -h -l -d`，逐项核对 RISC-V、musl 解释器和 `NEEDED`。对 ZIP 运行 `unzip -t`，确认含程序、`app.yaml`、`field.yml`、`main.sh` 和 SDK 提供的运行库。板端再执行 `ldd` 或用实际 ELF 解释器的 `--list` 核对依赖。调试路径定义在仓库的 YAML 中，数字模板编译进程序。

SDK 的 OpenCV 4.9.0 预编译档不含 `calib3d`。上述三个 RISC-V 库用于链接，运行时使用设备系统中的相同版本。`target-opencv` 是本地构建输入，APP 包依赖设备已有对应的 `.so.409`。使用不同镜像时先查板端版本及 ABI。

[官方 MaixCDK 构建与打包](https://wiki.sipeed.com/maixcdk/doc/)
