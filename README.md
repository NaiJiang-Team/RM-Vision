# robomaster_vision_panel（最终版 2026-11-25）

8×8 点阵号码牌（1/2/3）+ 隧道红绿灯识别，纯 C++/OpenCV。

---

## 0. 这一版和上一版的区别（4 处，都是真 Bug / 真改进）

| # | 改动 | 为什么必须改 |
|---|---|---|
| 1 | `loadGlyphs()` 同时认 `digit_N` 和 `glyph_N` 两种键名 | 旧 `config/glyphs.yml` 写的是 `glyph_1/2/3`，代码只读 `digit_1/2/3` → 字模永远加载不到 → `N` 恒为 0 |
| 2 | “点亮”判据增加“白心”分支：`S≤45 && V≥250`（与彩色判据 `S≥150 && V≥180` 并存） | 近距离红色 LED 中心过曝成纯白（S 掉到 10~60），旧判据 `S≥150` 把它判成“没亮”，暗红焊盘反被判“亮”，整块黑白颠倒 |
| 3 | `config/glyphs.yml` 换成**真实板子读出来的** 1/2/3 字模 | 原来的全 0 占位等于没有字模 |
| 4 | 四角定义改为“取 4 颗角灯中心，`inset=0`”；若点外框/塑料框，`inset` 要按实测改到 0.08~0.18 | 点 PCB 外框 / 白色塑料边框都会差半格，样本落到焊盘缝里，数字全乱 |

---

## 1. 五分钟跑通

```bash
cd ~/code/C++/robomaster_vision_panel
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
./build/vision_selftest          # 合成自测，必须 12/12 通过
./build/vision_test samples/frame_num_ref_1.jpg -v
```

`frame_num_ref_1.jpg` 是真实号码牌视频第 20 秒那一帧（正对、未过曝，显示 **1**）。
这一帧的四角是**白色塑料边框**，所以：

```yaml
inset: 0.125
quad_num: [ 203., 324., 533., 319., 536., 602., 207., 606. ]
```

跑出来应该是：

```
[FRM] 1 num=1 lit=22 dist=441mm 2.50ms
[OUT] N=1
```

> 你自己标定时按第 2 节点“角灯中心”，`inset` 填 **0**，不要和上面这组混用。

---

## 2. 标定（只做一次，长期复用）

四角顺序固定：**左上 → 右上 → 右下 → 左下**。

推荐：点 **最外圈 4 颗灯珠的圆心**（四个角上的灯），不要点 PCB 黑边，也不要点塑料白框。
这样 `inset = 0`，网格正好落在 64 个灯心上。

```bash
./build/calibrate_glyph quad --source 照片.jpg --config config/panels.yml
```

按 TL→TR→BR→BL 点 4 下，回车保存（写进 `quad_lgt` 或 `quad_num`）。

距离标定（可选）：

```bash
./build/vision_test 照片.jpg --focal --dist 800     # 拍照时板子离镜头 800mm
```

---

## 3. 采字模（换板子/换字体才需要）

```bash
./build/calibrate_glyph digit 1 --source 照片1.jpg
./build/calibrate_glyph digit 2 --source 照片2.jpg
./build/calibrate_glyph digit 3 --source 照片3.jpg
```

采完必须反查：`./build/vision_test 照片1.jpg -v` 要输出 `N=1`。

本版自带字模（从你的真实板子读出，8×8，1=亮）：

```
1              2              3
...##...       ..####..       ..####..
..###...       .##..##.       .##..##.
...##...       .....##.       .....##.
...##...       ....##..       ...###..
...##...       ...##...       .....##.
...##...       ..##....       .##..##.
.######.       .######.       ..####..
........       ........       ........
```

三者两两汉明距离 11 / 15 / 24，远大于 `hamming_max=3`。

---

## 4. 跑视频 / 跑相机

```bash
./build/vision_test 视频.mp4 -v
./build/vision_test 0 -v            # Linux 相机；WSL 没有 /dev/video*
```

| 参数 | 作用 |
|---|---|
| `--auto-light` | 灯板四角自动定位（整盘亮时可用） |
| `--auto-num` | 号码牌+灯板自动定位（亮点聚类 → 失败再用“最亮连通块”兜底，背景干净时可用） |
| `-v` | 打印每帧 `lit`（点亮格数）与耗时 |
| `--show` | 弹窗看矫正后的板面（需要桌面） |

**判断标定是否正确只看 `-v` 的 `lit`：**

- 号码牌：15~26（1→19，2→22，3→23）
- 灯板：52 或 64
- 如果 `lit` 跑到 40~60 且 `N=0`，就是四角/inset 错了半格，重标。

---

## 5. 输出协议

```
[OUT] N=1        # 号码牌：0=未识别，1/2/3
[OUT] L=RED      # 灯板：RED / YELLOW / GREEN / UNKNOWN
```

去抖：连续 `stable_frames`（默认 3）帧一致才输出。
安全默认：字模全 0 或汉明距离 > `hamming_max` 时输出 `N=0` / `L=UNKNOWN`，绝不瞎猜。

---

## 6. 现场调参建议

| 现象 | 改法 |
|---|---|
| 灯光偏黄，红色被读成黄色 | `classifyLight` 用 RGB 主导关系；必要时调 `thresh_s/thresh_v` |
| 远处小目标不稳 | 每格 ≥ 6~8 px：640×480 ≤1.0m，720p ≤1.5m |
| 数字偶尔跳变 | `stable_frames` 加到 4~5 |
| 板子倾斜大 | 相机装正（倾角 <25°），或重标四角 |

---

## 7. 排错表（按顺序查）

1. `N=0` 且 `lit` 在 15~26 → 字模没采或采错，重跑 `calibrate_glyph digit N`。
2. `N=0` 且 `lit` 是 0 或 60+ → 四角/inset 错，重标；或过曝（关补光/降曝光）。
3. `L=UNKNOWN` 且 `lit<40` → 灯板没全亮或标定偏。
4. 编译报 `find_package(OpenCV)` 失败 → `sudo apt install libopencv-dev`。
5. `vision_test 0` 打不开 → WSL 没有 `/dev/video*`，换 Windows 侧或树莓派。

---

## 8. 素材说明

- `frame_num_ref_1.jpg`：号码牌 **1**（第 20 秒，可当标定练习图）
- `frame_num_ref_2.jpg`：号码牌 **2**（第 160 秒）
- `frame_num_ref_3.jpg`：号码牌 **3**（第 80 秒）
- 视频 55~145s 是贴脸拍的，LED 全部过曝成白片，**不能标定**，只证明“白心判据”必需。

---

## 9. 文件清单

```
CMakeLists.txt          vision_test / calibrate_glyph / vision_selftest
include/panel.hpp       Calib / PanelFrame / FrameResult
src/panel.cpp           定位 / 透视 / 采样 / 分类 / 去抖（本版改过）
src/main.cpp            命令行入口
src/calibrate_glyph.cpp 四角标定 + 采字模
src/selftest.cpp        合成自测 12 项
config/panels.yml       四角、inset、阈值、去抖
config/glyphs.yml       1/2/3 字模（真实板子读出）
```

## 10. 本版实测结果（2026-11-25，云主机 Ubuntu + OpenCV 4.5.4）

| 用例 | 输入 | 结果 |
|---|---|---|
| 合成自测 | `vision_selftest` | **12/12 通过** |
| 号码 3（近距白框） | `frame_num_ref_3.jpg` + 手标四角 | digit=3，inset 0.05/0.08 均过 |
| 号码 1（旧视频 t=20s） | `frame_num_ref_1.jpg` + quad `[203,324,533,319,536,602,207,606]` + inset 0.125 | `N=1`，`w=19` |
| 号码 1（新视频 2s） | `samples/v2/v0_2.jpg` + `--auto-num` | `N=1`，`w=19`，无手标配置即可 |
| 绿灯 | `samples/v2/v3_2.jpg` + `--auto-num` | `L=GREEN` |
| 红灯 | `samples/v2/v0_2.jpg` | `L=RED` |
| 单帧耗时 | 720×1280 | 约 2.8 ms |

`w=` 是白心位图的亮点数：号码 1 应约 19 格。w 明显大于 19 说明四角偏大或 inset 偏小（网格落到焊盘/辉光上）。
