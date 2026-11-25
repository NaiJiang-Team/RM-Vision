// 合成场景自测 + 视频回归（原 tools/selftest.py、tools/regress.py 的 C++ 版）
//
// 用法：
//   vision_selftest                                  # 合成场景自测（默认）
//   vision_selftest --save                           # 同时把用例图/配置写到 build/synth/
//   vision_selftest --light a.mp4 --digit b.mp4      # 再跑视频回归
//   vision_selftest --config x.yml --glyphs y.yml    # 视频回归用真实标定（缺省用合成标定）
//
// 退出码 = 失败用例数（0 表示全过）。

#include "panel.hpp"

#include <opencv2/opencv.hpp>

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

using namespace rmv;

namespace {

// ---------------- 合成素材（与实拍结构一致：66.6mm 板、8x8 点阵、点距 8.3mm） ----------------

const char* kGlyph1[8] = {
    "........", "..##....", "..##....", "..##....", "..##....", "..##....", "........", "........"};
const char* kGlyph2[8] = {
    "........", ".####...", "#....#..", ".....#..", "....#...", "...#....", "..#.....", ".####..."};
const char* kGlyph3[8] = {
    "........", ".####...", "#....#..", ".....#..", "..###...", ".....#..", "#....#..", ".####..."};
const char* kDisk[8] = {
    "..####..", ".######.", "########", "########", "########", "########", ".######.", "..####.."};

constexpr double kInset = 0.065;

std::array<std::string, 8> toRows(const char* const art[8]) {
    std::array<std::string, 8> rows;
    for (int i = 0; i < 8; ++i) rows[static_cast<size_t>(i)] = art[i];
    return rows;
}

cv::Scalar hsvBgr(int h, int s = 235, int v = 250) {
    cv::Mat px(1, 1, CV_8UC3, cv::Scalar(h, s, v));
    cv::Mat bgr;
    cv::cvtColor(px, bgr, cv::COLOR_HSV2BGR);
    const cv::Vec3b p = bgr.at<cv::Vec3b>(0, 0);
    return cv::Scalar(p[0], p[1], p[2]);
}

cv::Mat renderBoard(const std::array<std::string, 8>& rows, const cv::Scalar& color, int outPx = 480) {
    cv::Mat img(outPx, outPx, CV_8UC3, cv::Scalar(16, 14, 16));

    const double pitch = (1.0 - 2.0 * kInset) * outPx / 7.0;
    const int radius = std::max(2, static_cast<int>(pitch * 0.34));

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            const double u = kInset + (1.0 - 2.0 * kInset) * c / 7.0;
            const double v = kInset + (1.0 - 2.0 * kInset) * r / 7.0;
            const cv::Point center(cvRound(u * outPx), cvRound(v * outPx));

            cv::circle(img, center, radius + 2, cv::Scalar(140, 140, 138), 1, cv::LINE_AA);  // 焊盘/丝印
            const bool on = rows[static_cast<size_t>(r)][static_cast<size_t>(c)] == '#';
            if (on) {
                cv::circle(img, center, radius, color, -1, cv::LINE_AA);
                cv::circle(img, center, std::max(1, radius / 3), cv::Scalar(255, 255, 255), -1,
                           cv::LINE_AA);
            } else {
                cv::circle(img, center, radius, cv::Scalar(88, 86, 88), -1, cv::LINE_AA);
            }
        }
    }

    cv::Mat glow, out;
    cv::GaussianBlur(img, glow, cv::Size(0, 0), 6);
    cv::addWeighted(img, 1.0, glow, 0.35, 0, out);
    return out;
}

// 把板子按四角透视贴到场景图里
cv::Mat placeInScene(const cv::Mat& board, const cv::Point2f quad[4], cv::Size canvas) {
    cv::Mat scene(canvas, CV_8UC3, cv::Scalar(118, 112, 108));
    cv::rectangle(scene, cv::Rect(0, 0, canvas.width, canvas.height), cv::Scalar(118, 112, 108), -1);
    cv::line(scene, {0, canvas.height - 1}, {canvas.width, canvas.height - 1}, cv::Scalar(70, 70, 70), 3);

    cv::Point2f src[4] = {{0.f, 0.f},
                          {static_cast<float>(board.cols), 0.f},
                          {static_cast<float>(board.cols), static_cast<float>(board.rows)},
                          {0.f, static_cast<float>(board.rows)}};

    cv::Mat m = cv::getPerspectiveTransform(src, quad);
    cv::Mat warped, mask, maskWarped;
    cv::warpPerspective(board, warped, m, canvas, cv::INTER_LINEAR, cv::BORDER_CONSTANT,
                        cv::Scalar(0, 0, 0));

    mask = cv::Mat(board.size(), CV_8UC1, cv::Scalar(255));
    cv::warpPerspective(mask, maskWarped, m, canvas, cv::INTER_NEAREST, cv::BORDER_CONSTANT,
                        cv::Scalar(0));
    warped.copyTo(scene, maskWarped);
    return scene;
}

Calib synthCalib(const cv::Point2f quadNum[4], const cv::Point2f quadLgt[4]) {
    Calib calib;
    calib.inset = static_cast<float>(kInset);
    calib.ledSpanMm = 58.0f;
    for (int i = 0; i < 4; ++i) {
        calib.quadNum[i] = quadNum[i];
        calib.quadLgt[i] = quadLgt[i];
    }
    calib.hasQuadNum = true;
    calib.hasQuadLgt = true;
    calib.stableFrames = 3;
    calib.hammingMax = 3;
    // 让合成场景的测距刚好等于 500mm
    calib.focalPx = 500.f * quadWidthPx(quadNum) / kPanelMm;
    return calib;
}

Glyphs synthGlyphs() {
    Glyphs g{};
    const std::array<std::string, 8> arts[3] = {toRows(kGlyph1), toRows(kGlyph2), toRows(kGlyph3)};
    for (int k = 0; k < 3; ++k) {
        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                g[static_cast<size_t>(k)][static_cast<size_t>(r * 8 + c)] =
                    (arts[k][static_cast<size_t>(r)][static_cast<size_t>(c)] == '#') ? 1 : 0;
            }
        }
    }
    return g;
}

// ---------------- 断言与计分 ----------------

struct Tally {
    int total = 0;
    int failed = 0;

    void check(bool ok, const std::string& name, const std::string& detail) {
        ++total;
        if (!ok) ++failed;
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << std::left << std::setw(26) << name << detail
                  << '\n';
    }
};

// ---------------- 合成场景自测 ----------------

cv::Point2f* quadArray(cv::Point2f q[4], float x0, float y0, float x1, float y1, float skew) {
    q[0] = cv::Point2f(x0 + skew, y0);
    q[1] = cv::Point2f(x1, y0 + skew * 0.5f);
    q[2] = cv::Point2f(x1 - skew * 0.8f, y1);
    q[3] = cv::Point2f(x0, y1 - skew * 0.3f);
    return q;
}

int runSynth(Tally& tally, bool save, const std::string& outDir) {
    cv::Point2f qNum[4], qLgt[4];
    quadArray(qNum, 60.f, 90.f, 340.f, 330.f, 6.f);    // 轻微透视，模拟真实安装角度
    quadArray(qLgt, 380.f, 120.f, 600.f, 300.f, -4.f);

    Calib calib = synthCalib(qNum, qLgt);
    Glyphs glyphs = synthGlyphs();

    if (save) {
        std::filesystem::create_directories(outDir);
    }

    // 1) 数字牌 1 / 2 / 3
    const std::array<std::string, 8> arts[3] = {toRows(kGlyph1), toRows(kGlyph2), toRows(kGlyph3)};
    const cv::Scalar red = hsvBgr(5);
    for (int k = 0; k < 3; ++k) {
        const cv::Mat board = renderBoard(arts[k], red);
        const cv::Mat scene = placeInScene(board, qNum, {640, 480});
        const FrameResult r = analyzeFrame(scene, calib, glyphs, calib.quadNum, true, calib.quadLgt, false);

        char buf[160];
        std::snprintf(buf, sizeof(buf), "digit=%d (期望 %d) lit=%d dist=%.0fmm", r.digit, k + 1,
                      r.litNum, r.distMm);
        tally.check(r.digit == k + 1, "数字牌 " + std::to_string(k + 1), buf);

        if (k == 0) {
            char dbuf[128];
            std::snprintf(dbuf, sizeof(dbuf), "dist=%.0fmm (期望 500±30)", r.distMm);
            tally.check(std::fabs(r.distMm - 500.f) <= 30.f, "500mm 测距", dbuf);
        }
        if (save) cv::imwrite(outDir + "/digit_" + std::to_string(k + 1) + ".jpg", scene);
    }

    // 2) 隧道灯板 绿 / 黄 / 红
    struct LightCase {
        const char* name;
        int h;
        Light expect;
    };
    const LightCase lightCases[3] = {
        {"灯板 GREEN", 78, Light::kGreen},
        {"灯板 YELLOW", 30, Light::kYellow},
        {"灯板 RED", 5, Light::kRed},
    };

    const cv::Mat diskBoard = renderBoard(toRows(kDisk), hsvBgr(78));
    (void)diskBoard;

    for (const auto& lc : lightCases) {
        const cv::Mat board = renderBoard(toRows(kDisk), hsvBgr(lc.h));
        const cv::Mat scene = placeInScene(board, qLgt, {640, 480});
        const FrameResult r = analyzeFrame(scene, calib, glyphs, calib.quadNum, false, calib.quadLgt, true);

        char buf[160];
        std::snprintf(buf, sizeof(buf), "%s (期望 %s) lit=%d H=%.0f", lightName(r.light),
                      lightName(lc.expect), r.litLgt, r.medianHLgt);
        tally.check(r.light == lc.expect, lc.name, buf);

        if (save) cv::imwrite(outDir + "/light_" + lightName(lc.expect) + ".jpg", scene);
    }

    // 3) inset 容差（现场公差通常在 ±0.01 内）
    {
        cv::Mat scene = placeInScene(renderBoard(toRows(kDisk), hsvBgr(78)), qLgt, {640, 480});
        for (float inset : {0.04f, 0.05f, 0.08f}) {
            Calib c = calib;
            c.inset = inset;
            const FrameResult r = analyzeFrame(scene, c, glyphs, c.quadNum, false, c.quadLgt, true);
            char buf[128];
            std::snprintf(buf, sizeof(buf), "inset=%.2f -> %s (lit=%d)", inset, lightName(r.light),
                          r.litLgt);
            tally.check(r.light == Light::kGreen, "灯板 inset " + std::to_string(inset).substr(0, 4),
                        buf);
        }
        for (float inset : {0.03f, 0.10f}) {
            Calib c = calib;
            c.inset = inset;
            const FrameResult r = analyzeFrame(scene, c, glyphs, c.quadNum, false, c.quadLgt, true);
            std::cout << "[INFO] 极端 inset=" << inset << " -> " << lightName(r.light)
                      << " (lit=" << r.litLgt << ")，不判通过，仅提示\n";
        }
    }

    // 4) 数字对 inset 偏差的鲁棒性（数字比灯板更吃采样准度）
    {
        cv::Mat scene = placeInScene(renderBoard(toRows(kGlyph3), hsvBgr(5)), qNum, {640, 480});
        for (float inset : {0.05f, 0.08f}) {
            Calib c = calib;
            c.inset = inset;
            const FrameResult r = analyzeFrame(scene, c, glyphs, c.quadNum, true, c.quadLgt, false);
            char buf[128];
            std::snprintf(buf, sizeof(buf), "inset=%.2f digit=%d (期望 3) lit=%d", inset, r.digit,
                          r.litNum);
            tally.check(r.digit == 3, "数字3 inset " + std::to_string(inset).substr(0, 4), buf);
        }
    }

    if (save) {
        saveCalib(outDir + "/panels.yml", calib);
        saveGlyphs(outDir + "/glyphs.yml", glyphs);
        std::cout << "[INFO] 用例图与配置已写入 " << outDir << "（可直接给 vision_test 用）\n";
    }
    return 0;
}

// ---------------- 演示视频生成（纯 C++，替代原来用 Python 造的回归素材） ----------------

bool writeVideo(const std::string& path, const std::vector<cv::Mat>& frames, double fps) {
    if (frames.empty()) return false;
    cv::VideoWriter w(path, cv::VideoWriter::fourcc('m', 'p', '4', 'v'), fps, frames[0].size());
    if (!w.isOpened()) return false;
    for (const auto& f : frames) w.write(f);
    return true;
}

// 生成 light_loop.mp4（绿→黄→红→绿）和 num_loop.mp4（1→2→3→1）
bool makeDemoVideos(const std::string& dir, std::string& lightOut, std::string& digitOut) {
    std::filesystem::create_directories(dir);

    cv::Point2f qNum[4], qLgt[4];
    quadArray(qNum, 60.f, 90.f, 340.f, 330.f, 6.f);
    quadArray(qLgt, 380.f, 120.f, 600.f, 300.f, -4.f);

    {
        std::vector<cv::Mat> frames;
        auto add = [&](int h, int count) {
            const cv::Mat scene = placeInScene(renderBoard(toRows(kDisk), hsvBgr(h)), qLgt, {640, 480});
            for (int i = 0; i < count; ++i) frames.push_back(scene);
        };
        add(78, 30);   // GREEN 1.0s
        add(30, 15);   // YELLOW 0.5s
        add(5, 20);    // RED 0.67s
        add(78, 20);   // 再回 GREEN

        lightOut = dir + "/light_loop.mp4";
        if (!writeVideo(lightOut, frames, 30.0)) return false;
    }

    {
        const std::array<std::string, 8> arts[3] = {toRows(kGlyph1), toRows(kGlyph2), toRows(kGlyph3)};
        const cv::Scalar red = hsvBgr(5);
        std::vector<cv::Mat> frames;
        for (int i = 0; i < 4; ++i) {
            const int k = i % 3;
            const cv::Mat scene = placeInScene(renderBoard(arts[k], red), qNum, {640, 480});
            for (int f = 0; f < 18; ++f) frames.push_back(scene);
        }

        digitOut = dir + "/num_loop.mp4";
        if (!writeVideo(digitOut, frames, 30.0)) return false;
    }

    return true;
}

// ---------------- 视频回归 ----------------
struct VideoStat {
    long frames = 0;
    long zeroFrames = 0;
    double avgMs = 0.0;
    int switches = 0;
    std::vector<std::pair<long, int>> timeline;  // 帧号 -> 稳定值
};

VideoStat scanVideo(const std::string& path, bool isLight, const Calib& calib, const Glyphs& glyphs,
                    bool verbose) {
    VideoStat st;
    cv::VideoCapture cap(path);
    if (!cap.isOpened()) {
        std::cout << "[ERROR] 打不开视频: " << path << '\n';
        st.frames = -1;
        return st;
    }

    Debouncer deb(calib.stableFrames);
    double totalMs = 0.0;
    long idx = 0;
    int last = -1;
    cv::Mat frame;

    while (cap.read(frame)) {
        if (frame.empty()) break;
        ++idx;

        const int64 t0 = cv::getTickCount();
        const FrameResult r = analyzeFrame(frame, calib, glyphs, calib.quadNum, !isLight,
                                           calib.quadLgt, isLight);
        totalMs += static_cast<double>(cv::getTickCount() - t0) * 1000.0 /
                   static_cast<double>(cv::getTickFrequency());

        const int raw = isLight ? static_cast<int>(r.light) : r.digit;
        if (raw == 0) ++st.zeroFrames;

        const int stable = deb.update(raw);
        if (stable >= 0 && deb.changed()) {
            if (last >= 0) ++st.switches;
            last = stable;
            st.timeline.emplace_back(idx, stable);
            if (verbose) {
                std::cout << "[OUT] " << (isLight ? "L=" : "N=")
                          << (isLight ? lightName(static_cast<Light>(stable))
                                      : std::to_string(stable).c_str())
                          << " @frame " << idx << '\n';
            }
        }
    }

    st.frames = idx;
    st.avgMs = idx > 0 ? totalMs / static_cast<double>(idx) : 0.0;
    return st;
}

int runLightVideo(const std::string& path, const Calib& calib, const Glyphs& glyphs, Tally& tally,
                  bool verbose) {
    std::cout << "\n===== 灯板视频回归: " << path << " =====\n";
    const VideoStat st = scanVideo(path, true, calib, glyphs, verbose);
    if (st.frames < 0) {
        tally.check(false, "灯板视频", "打不开");
        return 1;
    }

    bool sawG = false, sawY = false, sawR = false;
    for (const auto& p : st.timeline) {
        if (p.second == static_cast<int>(Light::kGreen)) sawG = true;
        if (p.second == static_cast<int>(Light::kYellow)) sawY = true;
        if (p.second == static_cast<int>(Light::kRed)) sawR = true;
    }

    char buf[200];
    std::snprintf(buf, sizeof(buf), "frames=%ld switches=%d avg=%.2fms 见G/Y/R=%d/%d/%d", st.frames,
                  st.switches, st.avgMs, sawG, sawY, sawR);
    std::cout << "[INFO] " << buf << '\n';
    std::cout << "[TIME] ";
    for (const auto& p : st.timeline) {
        std::cout << p.first << ':';
        switch (static_cast<Light>(p.second)) {
            case Light::kRed: std::cout << "RED "; break;
            case Light::kGreen: std::cout << "GREEN "; break;
            case Light::kYellow: std::cout << "YELLOW "; break;
            default: std::cout << "UNKNOWN "; break;
        }
    }
    std::cout << '\n';

    tally.check(sawG && sawY, "灯态序列", std::string("绿灯、黄灯都出现过"));
    tally.check(st.switches >= 2 && st.switches <= 30, "灯态切换次数",
                "switches=" + std::to_string(st.switches));
    tally.check(st.avgMs <= 10.0, "单帧耗时", "avg=" + std::to_string(st.avgMs).substr(0, 5) + "ms (<=10)");
    return 0;
}

int runDigitVideo(const std::string& path, const Calib& calib, const Glyphs& glyphs, Tally& tally,
                  bool verbose) {
    std::cout << "\n===== 数字牌视频回归: " << path << " =====\n";
    const VideoStat st = scanVideo(path, false, calib, glyphs, verbose);
    if (st.frames < 0) {
        tally.check(false, "数字视频", "打不开");
        return 1;
    }

    std::vector<int> digits;
    for (const auto& p : st.timeline) digits.push_back(p.second);

    const double zeroRatio = st.frames > 0 ? static_cast<double>(st.zeroFrames) / st.frames : 1.0;
    char buf[200];
    std::snprintf(buf, sizeof(buf), "frames=%ld 未识别帧=%.1f%% avg=%.2fms 序列长度=%zu", st.frames,
                  zeroRatio * 100.0, st.avgMs, digits.size());
    std::cout << "[INFO] " << buf << '\n';

    std::cout << "[TIME] ";
    for (const auto& p : st.timeline) std::cout << p.first << ':' << p.second << ' ';
    std::cout << '\n';

    tally.check(!digits.empty(), "数字序列非空", "digits=" + std::to_string(digits.size()));
    tally.check(zeroRatio <= 0.5, "未识别帧占比", "ratio=" + std::to_string(zeroRatio * 100.0).substr(0, 5) + "% (<=50%)");
    tally.check(st.avgMs <= 10.0, "单帧耗时", "avg=" + std::to_string(st.avgMs).substr(0, 5) + "ms (<=10)");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::string lightVideo, digitVideo, configPath, glyphsPath, outDir = "build/synth";
    bool save = false, verbose = false, demo = false;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--light" && i + 1 < argc) {
            lightVideo = argv[++i];
        } else if (a == "--digit" && i + 1 < argc) {
            digitVideo = argv[++i];
        } else if (a == "--config" && i + 1 < argc) {
            configPath = argv[++i];
        } else if (a == "--glyphs" && i + 1 < argc) {
            glyphsPath = argv[++i];
        } else if (a == "--demo") {
            demo = true;
        } else if (a == "--save") {
            save = true;
        } else if (a == "-v" || a == "--verbose") {
            verbose = true;
        } else if (a == "-h" || a == "--help") {
            std::cout << "用法: vision_selftest [--save] [--demo] [--light x.mp4] [--digit y.mp4] "
                         "[--config p.yml] [--glyphs g.yml] [-v]\n";
            return 0;
        } else {
            std::cerr << "[WARN] 忽略未知参数: " << a << '\n';
        }
    }

    Tally tally;

    std::cout << "===== 合成场景自测 =====\n";
    runSynth(tally, save, outDir);

    if (demo) {
        std::string lp, dp;
        if (makeDemoVideos(outDir, lp, dp)) {
            std::cout << "[INFO] 演示视频已生成: " << lp << "、" << dp << '\n';
            if (lightVideo.empty()) lightVideo = lp;
            if (digitVideo.empty()) digitVideo = dp;
        } else {
            std::cerr << "[ERROR] 演示视频生成失败（检查 OpenCV 是否带 videoio 编码器）\n";
        }
    }

    // 视频回归：有 --config 就用真实标定，否则复用合成标定（适合用合成视频验工具链）
    if (!lightVideo.empty() || !digitVideo.empty()) {
        cv::Point2f qNum[4], qLgt[4];
        quadArray(qNum, 60.f, 90.f, 340.f, 330.f, 6.f);
        quadArray(qLgt, 380.f, 120.f, 600.f, 300.f, -4.f);

        Calib calib = synthCalib(qNum, qLgt);
        Glyphs glyphs = synthGlyphs();

        if (!configPath.empty()) {
            if (!loadCalib(configPath, calib)) {
                std::cerr << "[ERROR] 读不到配置: " << configPath << '\n';
                return 1;
            }
        }
        if (!glyphsPath.empty()) {
            if (!loadGlyphs(glyphsPath, glyphs)) {
                std::cerr << "[ERROR] 读不到字模: " << glyphsPath << '\n';
                return 1;
            }
        }

        if (!lightVideo.empty()) runLightVideo(lightVideo, calib, glyphs, tally, verbose);
        if (!digitVideo.empty()) runDigitVideo(digitVideo, calib, glyphs, tally, verbose);
    }

    std::cout << "\n===== 汇总: " << (tally.total - tally.failed) << "/" << tally.total
              << " 通过 =====\n";
    return tally.failed;
}
