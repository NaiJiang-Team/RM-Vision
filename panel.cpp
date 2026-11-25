#include "panel.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace rmv {

namespace {

float medianF(std::vector<float>& v) {
    if (v.empty()) return -1.f;
    const size_t n = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<long>(n), v.end());
    return v[n];
}

bool readQuad(const cv::FileStorage& fs, const char* key, cv::Point2f quad[4]) {
    const cv::FileNode n = fs[key];
    if (n.empty() || !n.isSeq() || static_cast<int>(n.size()) != 8) return false;

    std::vector<float> v;
    v.reserve(8);
    for (const auto& it : n) v.push_back(static_cast<float>(it.real()));
    if (v.size() != 8) return false;

    for (int i = 0; i < 4; ++i) quad[i] = cv::Point2f(v[static_cast<size_t>(2 * i)],
                                                       v[static_cast<size_t>(2 * i + 1)]);
    return true;
}

void writeQuad(cv::FileStorage& fs, const char* key, const cv::Point2f quad[4]) {
    fs << key << "[";
    for (int i = 0; i < 4; ++i) fs << quad[i].x << quad[i].y;
    fs << "]";
}

float readF(const cv::FileStorage& fs, const char* key, float def) {
    const cv::FileNode n = fs[key];
    return n.empty() ? def : static_cast<float>(n.real());
}

int readI(const cv::FileStorage& fs, const char* key, int def) {
    const cv::FileNode n = fs[key];
    return n.empty() ? def : static_cast<int>(n.real());
}

}  // namespace

cv::Point2f cellCenter(int r, int c, int size, float inset) {
    const float pitch = (1.f - 2.f * inset) * static_cast<float>(size) / static_cast<float>(kGrid - 1);
    return cv::Point2f(inset * size + c * pitch, inset * size + r * pitch);
}

cv::Mat warpToGrid(const cv::Mat& src, const cv::Point2f quad[4], float inset, int outPx) {
    if (src.empty()) return cv::Mat();
    (void)inset;

    // 把 PCB 外框四角拉成整块 outPx×outPx；灯心位置由 cellCenter() 按 inset 算
    const float s = static_cast<float>(outPx - 1);
    cv::Point2f dst[4] = {{0.f, 0.f}, {s, 0.f}, {s, s}, {0.f, s}};

    cv::Mat m = cv::getPerspectiveTransform(quad, dst);
    cv::Mat warped;
    cv::warpPerspective(src, warped, m, cv::Size(outPx, outPx), cv::INTER_LINEAR,
                        cv::BORDER_REPLICATE);
    return warped;
}

PanelFrame samplePanel(const cv::Mat& warped, const Calib& calib) {
    PanelFrame pf;
    if (warped.empty() || warped.cols < 8 || warped.rows < 8) return pf;

    pf.ok = true;
    pf.warped = warped.clone();

    cv::Mat hsv;
    cv::cvtColor(warped, hsv, cv::COLOR_BGR2HSV);

    // 格子大小约半个点距；取该格内"最亮 25%"像素，抗 inset 标定偏差
    const float pitch = (1.f - 2.f * calib.inset) * warped.cols / static_cast<float>(kGrid - 1);
    const int radius = std::max(2, cvRound(pitch * 0.45f));

    std::vector<float> hs;
    hs.reserve(kGrid * kGrid);

    struct Px {
        float v, h, s;
        uchar b, g, r;
    };

    for (int r = 0; r < kGrid; ++r) {
        for (int c = 0; c < kGrid; ++c) {
            const cv::Point2f cc = cellCenter(r, c, warped.cols, calib.inset);
            cv::Rect box(cvRound(cc.x) - radius, cvRound(cc.y) - radius, radius * 2 + 1,
                         radius * 2 + 1);
            box &= cv::Rect(0, 0, warped.cols, warped.rows);
            if (box.width < 3 || box.height < 3) continue;

            std::vector<Px> px;
            px.reserve(static_cast<size_t>(box.area()));
            for (int y = box.y; y < box.y + box.height; ++y) {
                for (int x = box.x; x < box.x + box.width; ++x) {
                    const cv::Vec3b h = hsv.at<cv::Vec3b>(y, x);
                    const cv::Vec3b b = warped.at<cv::Vec3b>(y, x);
                    px.push_back(Px{static_cast<float>(h[2]), static_cast<float>(h[0]),
                                    static_cast<float>(h[1]), b[0], b[1], b[2]});
                }
            }
            if (px.empty()) continue;

            // 最亮的一部分像素才是灯珠本体，其余是间隙/焊盘
            const size_t keep = std::max<size_t>(1, px.size() / 4);
            std::partial_sort(px.begin(), px.begin() + static_cast<long>(keep), px.end(),
                              [](const Px& a, const Px& b) { return a.v > b.v; });

            std::vector<float> bh, bs, bv;
            std::vector<uchar> bb, bg, br;
            bh.reserve(keep);
            bs.reserve(keep);
            bv.reserve(keep);
            for (size_t i = 0; i < keep; ++i) {
                bh.push_back(px[i].h);
                bs.push_back(px[i].s);
                bv.push_back(px[i].v);
                bb.push_back(px[i].b);
                bg.push_back(px[i].g);
                br.push_back(px[i].r);
            }

            CellSample& cs = pf.cells[static_cast<size_t>(r * kGrid + c)];
            cs.h = medianF(bh);
            cs.s = medianF(bs);
            cs.v = medianF(bv);
            std::vector<uchar> tb = bb, tg = bg, tr = br;
            cs.bgr = cv::Vec3b(tb[tb.size() / 2], tg[tg.size() / 2], tr[tr.size() / 2]);
            // 判“点亮”两条路都要走：
            //  ① 彩色灯（灯板/远距离号码牌）：高饱和 + 够亮
            //  ② 过曝白心（近距离红色号码牌）：中心被打成纯白，饱和度掉到 30~100，只有亮度还高
            //    旧判据只认 ①，近距离时整块板会“一格都不亮”，数字恒为 0
            cs.litColor = (cs.s >= calib.threshS && cs.v >= calib.threshV);
            cs.litWhite = (cs.s <= 45.f && cs.v >= 250.f);
            cs.lit      = cs.litColor || cs.litWhite;
            if (cs.litColor) ++pf.litColorCount;
            if (cs.litWhite) ++pf.litWhiteCount;
            if (cs.lit) {
                ++pf.litCount;
                hs.push_back(cs.h);
            }
        }
    }

    pf.medianH = medianF(hs);
    pf.ledSpanWarpPx = static_cast<float>(warped.cols) * (1.f - 2.f * calib.inset);
    return pf;
}

Light classifyLight(const PanelFrame& pf) {
    if (!pf.ok || pf.litCount < 40) return Light::kUnknown;  // 整块灯板点亮 ~52 格

    if (pf.medianH < 12.f || pf.medianH > 165.f) return Light::kRed;
    if (pf.medianH < 35.f) return Light::kYellow;
    if (pf.medianH < 90.f) return Light::kGreen;
    return Light::kUnknown;
}

int classifyDigit(const PanelFrame& pf, const Calib& calib, const Glyphs& glyphs) {
    if (!pf.ok) return 0;

    // 近景会过曝成白心、中景是彩色灯珠，两种判据各出一套 8×8 位图，
    // 取“更像某个字模”的那一套，避免单一阈值在两种曝光下失效。
    struct Try { bool useWhite; int count; const char* tag; } tries[2] = {
        {true,  pf.litWhiteCount, "white"},
        {false, pf.litColorCount, "color"},
    };

    int bestDigit = 0;
    int bestDist  = 999;
    for (const Try& t : tries) {
        if (t.count < 8 || t.count > 40) continue;

        Glyph bits{};
        for (size_t i = 0; i < bits.size(); ++i) {
            const CellSample& cs = pf.cells[i];
            bits[i] = (t.useWhite ? cs.litWhite : cs.litColor) ? 1 : 0;
        }

        for (int k = 0; k < 3; ++k) {
            int dist = 0;
            for (size_t i = 0; i < bits.size(); ++i) {
                const int g = glyphs[static_cast<size_t>(k)][i] ? 1 : 0;
                if (g != bits[i]) ++dist;
            }
            if (dist < bestDist) {
                bestDist = dist;
                bestDigit = k + 1;
            }
        }
        if (bestDist <= calib.hammingMax) break;   // 已经够像了，不再试另一套
    }

    if (bestDist > calib.hammingMax) return 0;
    return bestDigit;
}


bool locatePanelByBox(const cv::Mat& bgr, cv::Point2f quad[4]) {
    // 兜底自动定位：整块板是画面里最亮的连通块（白色边框 / 全盘点亮的灯板）
    if (bgr.empty()) return false;

    std::vector<cv::Mat> ch;
    cv::split(bgr, ch);
    cv::Mat V = cv::max(ch[0], cv::max(ch[1], ch[2]));

    cv::Mat mask;
    cv::threshold(V, mask, 210, 255, cv::THRESH_BINARY);
    cv::morphologyEx(mask, mask, cv::MORPH_CLOSE, cv::Mat::ones(9, 9, CV_8U));
    cv::morphologyEx(mask, mask, cv::MORPH_OPEN, cv::Mat::ones(3, 3, CV_8U));

    std::vector<std::vector<cv::Point>> cs;
    cv::findContours(mask, cs, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    if (cs.empty()) return false;

    const double imgArea = static_cast<double>(bgr.cols) * bgr.rows;
    const std::vector<cv::Point>* best = nullptr;
    double bestArea = 0;
    for (const auto& c : cs) {
        const double a = cv::contourArea(c);
        if (a < 0.02 * imgArea || a > 0.95 * imgArea) continue;
        cv::Rect r = cv::boundingRect(c);
        const double asp = static_cast<double>(r.width) / std::max(1, r.height);
        if (asp < 0.65 || asp > 1.55) continue;
        if (a > bestArea) { bestArea = a; best = &c; }
    }
    if (!best) return false;

    std::vector<cv::Point> hull;
    cv::convexHull(*best, hull);
    std::vector<cv::Point> ap;
    cv::approxPolyDP(hull, ap, 0.02 * cv::arcLength(hull, true), true);
    std::vector<cv::Point2f> pts;
    if (ap.size() == 4) {
        for (const auto& p : ap) pts.emplace_back(static_cast<float>(p.x), static_cast<float>(p.y));
    } else {
        cv::RotatedRect rr = cv::minAreaRect(*best);
        cv::Point2f bp[4];
        rr.points(bp);
        pts.assign(bp, bp + 4);
    }

    std::vector<cv::Point2f> tl = pts, tr = pts, br = pts, bl = pts;
    auto argmin = [&](auto proj) {
        size_t k = 0;
        float v = proj(pts[0]);
        for (size_t i = 1; i < pts.size(); ++i) { const float t = proj(pts[i]); if (t < v) { v = t; k = i; } }
        return k;
    };
    auto argmax = [&](auto proj) {
        size_t k = 0;
        float v = proj(pts[0]);
        for (size_t i = 1; i < pts.size(); ++i) { const float t = proj(pts[i]); if (t > v) { v = t; k = i; } }
        return k;
    };
    quad[0] = pts[argmin([](const cv::Point2f& p) { return p.x + p.y; })];
    quad[1] = pts[argmax([](const cv::Point2f& p) { return p.x - p.y; })];
    quad[2] = pts[argmax([](const cv::Point2f& p) { return p.x + p.y; })];
    quad[3] = pts[argmin([](const cv::Point2f& p) { return p.x - p.y; })];

    const float w = 0.5f * (cv::norm(quad[1] - quad[0]) + cv::norm(quad[2] - quad[3]));
    const float h = 0.5f * (cv::norm(quad[3] - quad[0]) + cv::norm(quad[2] - quad[1]));
    return (w >= 40.f && h >= 40.f);
}

bool quadUsable(const cv::Point2f quad[4], int cols, int rows) {
    // 配置里未标定时四角全是 (0,0)，不能当成"有效"
    for (int i = 0; i < 4; ++i) {
        if (quad[i].x < 0.f || quad[i].y < 0.f ||
            quad[i].x >= static_cast<float>(cols) || quad[i].y >= static_cast<float>(rows)) {
            return false;
        }
    }
    const float w = 0.5f * (cv::norm(quad[1] - quad[0]) + cv::norm(quad[2] - quad[3]));
    const float h = 0.5f * (cv::norm(quad[3] - quad[0]) + cv::norm(quad[2] - quad[1]));
    return (w >= 24.f && h >= 24.f);
}

FrameResult analyzeFrame(const cv::Mat& frame, const Calib& calib, const Glyphs& glyphs,
                         const cv::Point2f quadNum[4], bool hasNum,
                         const cv::Point2f quadLgt[4], bool hasLgt) {
    FrameResult r;
    if (frame.empty()) return r;

    if (hasNum) {
        const cv::Mat w = warpToGrid(frame, quadNum, calib.inset);
        r.pfNum = samplePanel(w, calib);
        r.litNum = r.pfNum.litCount;
        r.medianHNum = r.pfNum.medianH;
        r.digit = classifyDigit(r.pfNum, calib, glyphs);
        r.distMm = distanceFromBoard(quadWidthPx(quadNum), calib);
    }

    if (hasLgt) {
        const cv::Mat w = warpToGrid(frame, quadLgt, calib.inset);
        r.pfLgt = samplePanel(w, calib);
        r.litLgt = r.pfLgt.litCount;
        r.medianHLgt = r.pfLgt.medianH;
        r.light = classifyLight(r.pfLgt);
    }
    return r;
}

float quadWidthPx(const cv::Point2f quad[4]) {
    return 0.5f * (cv::norm(quad[1] - quad[0]) + cv::norm(quad[2] - quad[3]));
}

float distanceFromBoard(float boardWidthPx, const Calib& calib) {
    if (boardWidthPx <= 0.f) return -1.f;
    const float f = (calib.focalPx > 0.f) ? calib.focalPx : 2180.f;  // 640x480 约 70° FOV 的经验值
    return f * kPanelMm / boardWidthPx;
}

bool locatePanelByDots(const cv::Mat& bgr, const Calib& calib, cv::Point2f quad[4],
                       float* ledSpanPx) {
    cv::Mat hsv;
    cv::cvtColor(bgr, hsv, cv::COLOR_BGR2HSV);

    cv::Mat mask;
    cv::inRange(hsv, cv::Scalar(0, static_cast<int>(calib.threshS), static_cast<int>(calib.threshV)),
                cv::Scalar(180, 255, 255), mask);
    cv::morphologyEx(mask, mask, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_ELLIPSE, {3, 3}));

    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8);
    if (n <= 1) return false;

    std::vector<cv::Point2f> pts;
    pts.reserve(static_cast<size_t>(n));
    for (int i = 1; i < n; ++i) {
        const int area = stats.at<int>(i, cv::CC_STAT_AREA);
        if (area < 12 || area > 4000) continue;
        // 关键：centroids 是 CV_64F，必须用 at<double>
        pts.emplace_back(static_cast<float>(centroids.at<double>(i, 0)),
                         static_cast<float>(centroids.at<double>(i, 1)));
    }
    if (pts.size() < 16) return false;

    const cv::Rect bb = cv::boundingRect(pts);
    if (bb.width < 40 || bb.height < 40) return false;

    quad[0] = cv::Point2f(static_cast<float>(bb.x), static_cast<float>(bb.y));
    quad[1] = cv::Point2f(static_cast<float>(bb.x + bb.width - 1), static_cast<float>(bb.y));
    quad[2] = cv::Point2f(static_cast<float>(bb.x + bb.width - 1), static_cast<float>(bb.y + bb.height - 1));
    quad[3] = cv::Point2f(static_cast<float>(bb.x), static_cast<float>(bb.y + bb.height - 1));

    if (ledSpanPx) {
        *ledSpanPx = static_cast<float>(std::min(bb.width, bb.height)) / (1.f - 2.f * calib.inset);
    }
    return true;
}

void printBitmap(const Glyph& bits, std::ostream& os) {
    for (int r = 0; r < kGrid; ++r) {
        os << "    ";
        for (int c = 0; c < kGrid; ++c) os << (bits[static_cast<size_t>(r * kGrid + c)] ? '#' : '.');
        os << '\n';
    }
}

const char* lightName(Light s) {
    switch (s) {
        case Light::kRed: return "RED";
        case Light::kGreen: return "GREEN";
        case Light::kYellow: return "YELLOW";
        default: return "UNKNOWN";
    }
}

bool loadCalib(const std::string& path, Calib& calib) {
    cv::FileStorage fs(path, cv::FileStorage::READ);
    if (!fs.isOpened()) return false;

    calib.focalPx = readF(fs, "focal_px", calib.focalPx);
    calib.inset = readF(fs, "inset", calib.inset);
    calib.ledSpanMm = readF(fs, "led_span_mm", calib.ledSpanMm);
    calib.threshS = readF(fs, "thresh_s", calib.threshS);
    calib.threshV = readF(fs, "thresh_v", calib.threshV);
    calib.stableFrames = readI(fs, "stable_frames", calib.stableFrames);
    calib.hammingMax = readI(fs, "hamming_max", calib.hammingMax);

    calib.hasQuadNum = readQuad(fs, "quad_num", calib.quadNum);
    calib.hasQuadLgt = readQuad(fs, "quad_lgt", calib.quadLgt);
    return true;
}

bool saveCalib(const std::string& path, const Calib& calib) {
    cv::FileStorage fs(path, cv::FileStorage::WRITE);
    if (!fs.isOpened()) return false;

    fs << "focal_px" << calib.focalPx;
    fs << "inset" << calib.inset;
    fs << "led_span_mm" << calib.ledSpanMm;
    fs << "thresh_s" << calib.threshS;
    fs << "thresh_v" << calib.threshV;
    fs << "stable_frames" << calib.stableFrames;
    fs << "hamming_max" << calib.hammingMax;
    writeQuad(fs, "quad_num", calib.quadNum);
    writeQuad(fs, "quad_lgt", calib.quadLgt);
    return true;
}

bool loadGlyphs(const std::string& path, Glyphs& glyphs) {
    cv::FileStorage fs(path, cv::FileStorage::READ);
    if (!fs.isOpened()) return false;

    for (int k = 0; k < 3; ++k) {
        const std::string key = "digit_" + std::to_string(k + 1);
        cv::FileNode n = fs[key];
        if (n.empty()) n = fs["glyph_" + std::to_string(k + 1)];   // 兼容旧键名 glyph_1/2/3
        if (n.empty() || !n.isSeq() || static_cast<int>(n.size()) != kGrid * kGrid) continue;
        int i = 0;
        for (const auto& it : n) {
            glyphs[static_cast<size_t>(k)][static_cast<size_t>(i++)] =
                static_cast<uchar>(static_cast<int>(it.real()) ? 1 : 0);
        }
    }
    return true;
}

bool saveGlyphs(const std::string& path, const Glyphs& glyphs) {
    cv::FileStorage fs(path, cv::FileStorage::WRITE);
    if (!fs.isOpened()) return false;

    for (int k = 0; k < 3; ++k) {
        fs << ("digit_" + std::to_string(k + 1)) << "[";
        const Glyph& g = glyphs[static_cast<size_t>(k)];
        for (int r = 0; r < kGrid; ++r) {
            for (int c = 0; c < kGrid; ++c) fs << static_cast<int>(g[static_cast<size_t>(r * kGrid + c)] ? 1 : 0);
        }
        fs << "]";
    }
    return true;
}

}  // namespace rmv
