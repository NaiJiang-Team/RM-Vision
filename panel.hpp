#pragma once

#include <opencv2/opencv.hpp>

#include <array>
#include <ostream>
#include <string>

namespace rmv {

constexpr int   kGrid      = 8;      // 8x8 点阵
constexpr float kPanelMm   = 66.6f;  // PCB 外框边长（已确认是外框）
constexpr float kLedSpanMm = 58.0f;  // 7 * 8.3mm，最外圈灯心跨距，标定后按实测改

enum class Light { kUnknown = 0, kRed, kGreen, kYellow };

struct CellSample {
    cv::Vec3b bgr{0, 0, 0};
    float h = 0.f, s = 0.f, v = 0.f;
    bool  lit = false;
    bool  litWhite = false;   // 过曝白心判据（近距离）
    bool  litColor = false;   // 高饱和判据（灯板 / 中距离）
};

// 单帧一块板的采样结果
struct PanelFrame {
    bool  ok = false;
    int   litCount = 0;       // 两种判据取或
    int   litWhiteCount = 0;
    int   litColorCount = 0;
    float medianH = -1.f, medianS = 0.f, medianV = 0.f;
    float ledSpanWarpPx = 0.f;
    std::array<CellSample, kGrid * kGrid> cells{};
    cv::Mat warped;
};

// 标定参数（一次标定，长期复用）
struct Calib {
    float focalPx      = 0.f;
    float inset        = 0.065f;
    float ledSpanMm    = kLedSpanMm;
    float threshS      = 150.f;
    float threshV      = 180.f;
    int   stableFrames = 3;
    int   hammingMax   = 3;
    bool  hasQuadNum   = false;
    bool  hasQuadLgt   = false;
    cv::Point2f quadNum[4] = {};   // 左上、右上、右下、左下
    cv::Point2f quadLgt[4] = {};
};

using Glyph  = std::array<uchar, kGrid * kGrid>;
using Glyphs = std::array<Glyph, 3>;   // 1 / 2 / 3

// 单帧识别结果（主程序与自测共用，避免两份逻辑漂移）
struct FrameResult {
    int   digit = 0;
    Light light = Light::kUnknown;
    int   litNum = -1, litLgt = -1;
    float medianHNum = -1.f, medianHLgt = -1.f;
    float distMm = -1.f;
    PanelFrame pfNum, pfLgt;
};

// ---------- 核心管线 ----------

cv::Mat     warpToGrid(const cv::Mat& src, const cv::Point2f quad[4], float inset, int outPx = 240);
PanelFrame  samplePanel(const cv::Mat& warped, const Calib& calib);
Light       classifyLight(const PanelFrame& pf);
int         classifyDigit(const PanelFrame& pf, const Calib& calib, const Glyphs& glyphs);

FrameResult analyzeFrame(const cv::Mat& frame, const Calib& calib, const Glyphs& glyphs,
                         const cv::Point2f quadNum[4], bool hasNum,
                         const cv::Point2f quadLgt[4], bool hasLgt);

cv::Point2f cellCenter(int r, int c, int size, float inset);
float       quadWidthPx(const cv::Point2f quad[4]);
float       distanceFromBoard(float boardWidthPx, const Calib& calib);

// 四角是否"真的可用"（配置里全 0 会被这条挡掉）
bool quadUsable(const cv::Point2f quad[4], int cols, int rows);

// 兜底：板框不可见时，用亮点聚类反推板框（只适合灯板）
bool locatePanelByDots(const cv::Mat& bgr, const Calib& calib, cv::Point2f quad[4],
                       float* ledSpanPx = nullptr);
bool locatePanelByBox(const cv::Mat& bgr, cv::Point2f quad[4]);

void        printBitmap(const Glyph& bits, std::ostream& os);
const char* lightName(Light s);

// ---------- 配置读写 ----------
bool loadCalib(const std::string& path, Calib& calib);
bool saveCalib(const std::string& path, const Calib& calib);
bool loadGlyphs(const std::string& path, Glyphs& glyphs);
bool saveGlyphs(const std::string& path, const Glyphs& glyphs);

// ---------- 去抖 ----------
class Debouncer {
public:
    explicit Debouncer(int need = 3) : need_(need > 0 ? need : 1) {}

    int update(int value) {
        changed_ = false;
        if (value == cand_) {
            if (cnt_ < need_) ++cnt_;
        } else {
            cand_ = value;
            cnt_ = 1;
        }
        if (cnt_ >= need_ && stable_ != cand_) {
            stable_ = cand_;
            changed_ = true;
        }
        return (cnt_ >= need_) ? stable_ : -1;
    }

    int  stable() const { return stable_; }
    bool changed() const { return changed_; }
    void reset() { cnt_ = 0; cand_ = -2; stable_ = -1; changed_ = false; }

private:
    int  need_ = 3;
    int  cnt_ = 0;
    int  cand_ = -2;
    int  stable_ = -1;
    bool changed_ = false;
};

}  // namespace rmv
