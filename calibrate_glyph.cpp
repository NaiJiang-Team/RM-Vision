#include "panel.hpp"

#include <opencv2/opencv.hpp>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

struct PickState {
    std::vector<cv::Point2f> pts;
    cv::Mat canvas;
};

void onMouse(int event, int x, int y, int, void* userdata) {
    if (event != cv::EVENT_LBUTTONDOWN) return;
    auto* st = static_cast<PickState*>(userdata);
    if (st->pts.size() >= 4) return;
    st->pts.emplace_back(static_cast<float>(x), static_cast<float>(y));
    cv::circle(st->canvas, cv::Point(x, y), 5, cv::Scalar(0, 255, 0), -1);
    cv::putText(st->canvas, std::to_string(st->pts.size()), cv::Point(x + 8, y - 8),
                cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(0, 255, 0), 2);
    cv::imshow("pick-quad", st->canvas);
}

void usage() {
    std::cout
        << "用法:\n"
        << "  calibrate_glyph quad num|light --image <图片> [--config path]\n"
        << "      交互点选 PCB 外框四角（左上→右上→右下→左下），存入标定文件\n"
        << "  calibrate_glyph focal --dist <mm> [--config path]\n"
        << "      用已保存的四角宽度反算焦距 focal_px（板放在已知距离拍一张）\n"
        << "  calibrate_glyph digit <1|2|3> --source <图片|视频|摄像头序号> [--config] [--glyphs] [--yes]\n"
        << "      采集 8x8 字模并写入 glyphs.yml\n";
}

bool saveGlyphInto(const std::string& path, int digitIdx, const rmv::Glyph& bits, rmv::Glyphs& glyphs) {
    glyphs[static_cast<size_t>(digitIdx)] = bits;
    if (!rmv::saveGlyphs(path, glyphs)) return false;
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }

    const std::string mode = argv[1];
    std::string configPath = "config/panels.yml";
    std::string glyphsPath = "config/glyphs.yml";
    std::string imagePath, sourcePath;
    float distMm = 0.f;
    bool  yes = false;
    std::string quadKey = "num";
    std::string digitArg;

    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--config" && i + 1 < argc)      configPath = argv[++i];
        else if (a == "--glyphs" && i + 1 < argc) glyphsPath = argv[++i];
        else if (a == "--image" && i + 1 < argc)  imagePath = argv[++i];
        else if (a == "--source" && i + 1 < argc) sourcePath = argv[++i];
        else if (a == "--dist" && i + 1 < argc)   distMm = static_cast<float>(std::atof(argv[++i]));
        else if (a == "--yes")                    yes = true;
        else if (a == "num" || a == "light")      quadKey = a;
        else if (a == "1" || a == "2" || a == "3") digitArg = a;
    }

    // ---------- 模式 1：点选四角 ----------
    if (mode == "quad") {
        if (imagePath.empty()) { std::cerr << "[ERROR] quad 模式需要 --image\n"; return 1; }
        cv::Mat img = cv::imread(imagePath, cv::IMREAD_COLOR);
        if (img.empty()) { std::cerr << "[ERROR] 读不到 " << imagePath << "\n"; return 1; }

        PickState st;
        st.canvas = img.clone();
        cv::namedWindow("pick-quad", cv::WINDOW_NORMAL);
        cv::setMouseCallback("pick-quad", onMouse, &st);
        cv::putText(st.canvas, "click 4 corners: LT -> RT -> RB -> LB", cv::Point(10, 24),
                    cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(0, 0, 255), 2);
        cv::imshow("pick-quad", st.canvas);

        while (st.pts.size() < 4) {
            const int key = cv::waitKey(20);
            if (key == 27) { std::cout << "[INFO] 取消\n"; return 0; }
        }
        cv::destroyWindow("pick-quad");

        rmv::Calib calib;
        rmv::loadCalib(configPath, calib);
        cv::Point2f* target = (quadKey == "num") ? calib.quadNum : calib.quadLgt;
        for (int i = 0; i < 4; ++i) target[i] = st.pts[static_cast<size_t>(i)];
        if (quadKey == "num") calib.hasQuadNum = true; else calib.hasQuadLgt = true;

        const float w = rmv::quadWidthPx(target);
        std::cout << "[INFO] 板框宽度 = " << static_cast<int>(w) << " px\n";
        std::cout << "[INFO] 若板距相机 500mm，则 focal_px = " << static_cast<int>(w * 500.f / rmv::kPanelMm) << "\n";
        if (!rmv::saveCalib(configPath, calib)) {
            std::cerr << "[ERROR] 写不了 " << configPath << "\n";
            return 1;
        }
        std::cout << "[OK] 四角已写入 " << configPath << " (" << quadKey << ")\n";
        return 0;
    }

    // ---------- 模式 2：算焦距 ----------
    if (mode == "focal") {
        if (distMm <= 0.f) { std::cerr << "[ERROR] 需要 --dist <毫米>\n"; return 1; }
        rmv::Calib calib;
        if (!rmv::loadCalib(configPath, calib)) { std::cerr << "[ERROR] 读不到 " << configPath << "\n"; return 1; }

        const cv::Point2f* q = calib.hasQuadLgt ? calib.quadLgt : calib.quadNum;
        if (!calib.hasQuadLgt && !calib.hasQuadNum) { std::cerr << "[ERROR] 先点选四角\n"; return 1; }

        const float w = rmv::quadWidthPx(q);
        calib.focalPx = w * distMm / rmv::kPanelMm;
        std::cout << "[INFO] 板宽 " << static_cast<int>(w) << "px @ " << static_cast<int>(distMm)
                  << "mm  ->  focal_px = " << static_cast<int>(calib.focalPx) << "\n";
        if (!rmv::saveCalib(configPath, calib)) { std::cerr << "[ERROR] 写不了配置\n"; return 1; }
        std::cout << "[OK] 已写入 " << configPath << "\n";
        return 0;
    }

    // ---------- 模式 3：采字模 ----------
    if (mode == "digit") {
        if (digitArg.empty()) { std::cerr << "[ERROR] 需要数字 1/2/3\n"; return 1; }
        if (sourcePath.empty()) { std::cerr << "[ERROR] 需要 --source\n"; return 1; }
        const int digit = std::stoi(digitArg);

        rmv::Calib calib;
        rmv::loadCalib(configPath, calib);
        if (!calib.hasQuadNum) { std::cerr << "[ERROR] 号码牌四角未标定（先跑 quad num）\n"; return 1; }

        cv::VideoCapture cap;
        cv::Mat frame;
        bool isVideo = false;
        if (sourcePath.size() <= 3 &&
            std::all_of(sourcePath.begin(), sourcePath.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
            cap.open(std::stoi(sourcePath));
        } else {
            cap.open(sourcePath);
            if (cap.isOpened()) { isVideo = true; cap >> frame; }
            if (frame.empty()) frame = cv::imread(sourcePath, cv::IMREAD_COLOR);
        }
        if (frame.empty()) { std::cerr << "[ERROR] 读不到源 " << sourcePath << "\n"; return 1; }

        std::array<int, rmv::kGrid * rmv::kGrid> hits{};
        int used = 0;
        const int maxFrames = 120;
        long idx = 0;

        while (!frame.empty() && idx < maxFrames) {
            const cv::Mat w = rmv::warpToGrid(frame, calib.quadNum, calib.inset);
            const rmv::PanelFrame pf = rmv::samplePanel(w, calib);
            const bool inRange = pf.litCount >= 8 && pf.litCount <= 40;
            if (inRange) {
                for (int i = 0; i < rmv::kGrid * rmv::kGrid; ++i) {
                    if (pf.cells[static_cast<size_t>(i)].lit) ++hits[static_cast<size_t>(i)];
                }
                ++used;
            }
            ++idx;
            if (isVideo) cap >> frame;
            else break;
        }

        if (used < 3) {
            std::cerr << "[ERROR] 有效帧太少（" << used << "），检查四角标定或换素材\n";
            return 1;
        }

        rmv::Glyph bits{};
        for (int i = 0; i < rmv::kGrid * rmv::kGrid; ++i) {
            bits[static_cast<size_t>(i)] = (hits[static_cast<size_t>(i)] * 2 >= used) ? 1 : 0;
        }

        std::cout << "[INFO] 数字 " << digit << "：用 " << used << " 帧合成字模\n";
        rmv::printBitmap(bits, std::cout);

        bool doSave = yes;
        if (!doSave) {
            std::cout << "确认字模与肉眼一致？输入 y 保存，其它键放弃: ";
            std::string line;
            std::getline(std::cin, line);
            doSave = (!line.empty() && (line[0] == 'y' || line[0] == 'Y'));
        }
        if (!doSave) { std::cout << "[INFO] 未保存\n"; return 0; }

        rmv::Glyphs glyphs{};
        rmv::loadGlyphs(glyphsPath, glyphs);
        if (!saveGlyphInto(glyphsPath, digit - 1, bits, glyphs)) {
            std::cerr << "[ERROR] 写不了 " << glyphsPath << "\n";
            return 1;
        }
        std::cout << "[OK] 数字 " << digit << " 字模已写入 " << glyphsPath << "\n";
        return 0;
    }

    usage();
    return 1;
}
