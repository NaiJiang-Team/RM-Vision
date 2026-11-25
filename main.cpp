#include "panel.hpp"

#include <opencv2/opencv.hpp>

#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>

using namespace rmv;

namespace {

struct Options {
    std::string source;
    std::string config = "config/panels.yml";
    std::string glyphs = "config/glyphs.yml";
    bool show = false;
    bool verbose = false;
    bool autoNum = false;
};

void usage() {
    std::cout << "用法: vision_test <视频|图片|相机号> [选项]\n"
              << "  --config  <path>  标定文件，默认 config/panels.yml\n"
              << "  --glyphs  <path>  字模文件，默认 config/glyphs.yml\n"
              << "  --show            实时显示画面（按 q 退出）\n"
              << "  --auto-num        号码牌未标定时用亮点聚类自动定位\n"
              << "  -v, --verbose     每帧打印细节\n";
}

bool isIndex(const std::string& s) {
    if (s.empty() || s.size() > 3) return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
}

int run(const Options& opt) {
    Calib calib;
    if (!loadCalib(opt.config, calib)) {
        std::cerr << "[ERROR] 读不到配置: " << opt.config << '\n';
        return 1;
    }

    Glyphs glyphs{};
    if (!loadGlyphs(opt.glyphs, glyphs)) {
        std::cerr << "[WARN] 读不到字模: " << opt.glyphs
                  << "，数字只会输出 0（先跑 calibrate_glyph digit）\n";
    }

    cv::VideoCapture cap;
    if (isIndex(opt.source)) {
        cap.open(std::stoi(opt.source));
    } else {
        cap.open(opt.source);
    }
    if (!cap.isOpened()) {
        std::cerr << "[ERROR] 打不开输入: " << opt.source << '\n';
        return 1;
    }

    const double total = cap.get(cv::CAP_PROP_FRAME_COUNT);
    const bool stillImage = total <= 1.0;

    cv::Mat frame;
    if (!cap.read(frame) || frame.empty()) {
        std::cerr << "[ERROR] 读不到第一帧\n";
        return 1;
    }

    bool hasNum = quadUsable(calib.quadNum, frame.cols, frame.rows);
    bool hasLgt = quadUsable(calib.quadLgt, frame.cols, frame.rows);

    if (!hasNum && opt.autoNum) {
        cv::Point2f q[4];
        if (locatePanelByDots(frame, calib, q) || locatePanelByBox(frame, q)) {
            for (int i = 0; i < 4; ++i) calib.quadNum[i] = q[i];
            hasNum = true;
            std::cout << "[INFO] 号码牌四角自动定位成功\n";
        } else {
            std::cout << "[WARN] 自动定位失败，改用固定 ROI 不可用，数字将输出 0\n";
        }
    }

    if (!hasLgt && opt.autoNum) {
        cv::Point2f q[4];
        if (locatePanelByDots(frame, calib, q) || locatePanelByBox(frame, q)) {
            for (int i = 0; i < 4; ++i) calib.quadLgt[i] = q[i];
            hasLgt = true;
            std::cout << "[INFO] 灯板四角自动定位成功\n";
        }
    }

    if (!hasNum && !hasLgt) {
        std::cerr << "[ERROR] 配置里号码牌和灯板四角都没标定，先跑 calibrate_glyph quad\n";
        return 1;
    }

    Debouncer numDeb(calib.stableFrames);
    Debouncer lgtDeb(calib.stableFrames);

    long frameIdx = 0;
    long counted = 0;
    double totalMs = 0.0;

    while (!frame.empty()) {
        ++frameIdx;

        const int64 t0 = cv::getTickCount();
        const FrameResult r = analyzeFrame(frame, calib, glyphs, calib.quadNum, hasNum,
                                           calib.quadLgt, hasLgt);
        const double ms = static_cast<double>(cv::getTickCount() - t0) * 1000.0 /
                          static_cast<double>(cv::getTickFrequency());
        totalMs += ms;
        ++counted;

        const int numStable = numDeb.update(r.digit);
        const int lgtStable = lgtDeb.update(static_cast<int>(r.light));

        if (opt.verbose) {
            std::cout << "[FRM] " << frameIdx;
            if (hasNum) {
                std::cout << " num=" << r.digit << " lit=" << r.litNum
                      << " (w=" << r.pfNum.litWhiteCount << ",c=" << r.pfNum.litColorCount << ")";
                if (r.distMm > 0.f) std::cout << " dist=" << cvRound(r.distMm) << "mm";
            }
            if (hasLgt) {
                std::cout << " lgt=" << lightName(r.light) << " lit=" << r.litLgt
                          << " H=" << cvRound(r.medianHLgt);
            }
            std::cout << " " << cv::format("%.2f", ms) << "ms\n";
        }

        if (numStable >= 0 && numDeb.changed()) {
            std::cout << "[OUT] N=" << numStable << '\n' << std::flush;
        }
        if (lgtStable >= 0 && lgtDeb.changed()) {
            std::cout << "[OUT] L=" << lightName(static_cast<Light>(lgtStable)) << '\n' << std::flush;
        }

        if (opt.show) {
            cv::imshow("vision_test", frame);
            const int k = cv::waitKey(stillImage ? 0 : 1);
            if (k == 'q' || k == 27) break;
        }

        if (stillImage) {
            // 单张图片：同一帧重复送够 stableFrames + 2 次，让去抖能确认
            if (frameIdx >= calib.stableFrames + 2) break;
        } else if (!cap.read(frame)) {
            break;
        }
    }

    std::cout << "[SUM] frames=" << counted
              << " avg=" << cv::format("%.2f", counted > 0 ? totalMs / counted : 0.0) << "ms"
              << " finalN=" << numDeb.stable()
              << " finalL=" << (lgtDeb.stable() >= 0 ? lightName(static_cast<Light>(lgtDeb.stable())) : "UNKNOWN")
              << '\n';

    if (opt.show) cv::destroyAllWindows();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        usage();
        return 1;
    }

    Options opt;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--config" && i + 1 < argc) {
            opt.config = argv[++i];
        } else if (a == "--glyphs" && i + 1 < argc) {
            opt.glyphs = argv[++i];
        } else if (a == "--show") {
            opt.show = true;
        } else if (a == "--auto-num") {
            opt.autoNum = true;
        } else if (a == "-v" || a == "--verbose") {
            opt.verbose = true;
        } else if (a == "-h" || a == "--help") {
            usage();
            return 0;
        } else if (!a.empty() && a[0] != '-') {
            opt.source = a;
        } else {
            std::cerr << "[WARN] 忽略未知参数: " << a << '\n';
        }
    }

    if (opt.source.empty()) {
        std::cerr << "[ERROR] 缺少输入（视频/图片路径或相机号）\n";
        usage();
        return 1;
    }

    return run(opt);
}
