#include <iostream>
#include <vector>
#include <string>
#include "maix_basic.hpp"
#include "maix_image.hpp"
#include "maix_camera.hpp"
#include "maix_display.hpp"
#include "opencv2/opencv.hpp"

using namespace maix;

// 基于 4x4 网格特征的数字识别 (无需模板)
int recognize_led_digit(const cv::Mat& roi) {
    if (roi.empty()) return -1;
    
    // 统一缩放到固定大小
    cv::Mat resized;
    cv::resize(roi, resized, cv::Size(40, 60)); 

    // 划分 4x4 网格，计算每个格子的白色像素占比
    int grid_w = resized.cols / 4;
    int grid_h = resized.rows / 4;
    float features[4][4] = {0};
    int total_pixels = grid_w * grid_h;

    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            cv::Rect grid_rect(c * grid_w, r * grid_h, grid_w, grid_h);
            cv::Mat grid = resized(grid_rect);
            int white_count = cv::countNonZero(grid);
            features[r][c] = (float)white_count / total_pixels;
        }
    }

    // 打印特征，方便你实际测试时微调（在终端查看）
    // std::cout << "特征矩阵:\n";
    // for(int i=0; i<4; i++){ for(int j=0; j<4; j++) std::cout << features[i][j] << " "; std::cout << "\n"; }

    // ====== 规则判断 (针对 LED 点阵特征) ======
    // 注意：这里是根据你图片中 "2" 的特征写的，其他数字可以根据实际测试补充
    // 阈值 0.15 代表格子里有 15% 以上是亮的
    
    // 检测 2：第一行全亮，第二行右侧亮，第三行左侧亮，第四行全亮
    if (features[0][1] > 0.2 && features[0][2] > 0.2 && // 顶部
        features[1][3] > 0.2 &&                         // 右上
        features[2][0] > 0.2 &&                         // 左下
        features[3][1] > 0.2 && features[3][2] > 0.2) { // 底部
        return 2;
    }

    // 检测 1：中间两列亮，两侧暗
    if (features[0][1] > 0.1 && features[1][1] > 0.1 && 
        features[2][1] > 0.1 && features[3][1] > 0.1 &&
        features[0][0] < 0.1 && features[1][3] < 0.1) {
        return 1;
    }

    // 检测 3：第一行、中间行、最后一行全亮，右侧亮
    if (features[0][1] > 0.2 && features[1][3] > 0.2 && 
        features[2][1] > 0.1 && features[2][2] > 0.1 && 
        features[3][1] > 0.2 && features[3][2] > 0.2) {
        return 3;
    }

    // 其他数字的规则可以后续根据测试慢慢补充...
    
    return -1; // 未知
}


int main(int argc, char **argv)
{
    camera::Camera cam(0); 
    display::Display disp;
    cam.set_resolution(640, 480); 
    cam.open();

    while (!app::need_exit()) {
        auto img = cam.read();
        if (!img.is_valid()) continue;

        cv::Mat cv_img = image::image2cv(img);
        cv::Mat hsv_img;
        cv::cvtColor(cv_img, hsv_img, cv::COLOR_BGR2HSV);

        // 1. 提取红色区域 (针对高亮红光，可适当提高 S 和 V 的阈值)
        cv::Scalar lower1(0, 120, 100), upper1(10, 255, 255);
        cv::Scalar lower2(170, 120, 100), upper2(180, 255, 255);
        cv::Mat mask1, mask2, mask_red;
        cv::inRange(hsv_img, lower1, upper1, mask1);
        cv::inRange(hsv_img, lower2, upper2, mask2);
        cv::bitwise_or(mask1, mask2, mask_red);

        // 2. 二值化与去光晕
        cv::Mat binary;
        // 直接对红色掩膜转灰度图处理，不用之前的 CLAHE 那么复杂
        cv::cvtColor(mask_red, binary, cv::COLOR_GRAY2BGR); 
        cv::cvtColor(binary, binary, cv::COLOR_BGR2GRAY);

        // 针对 LED 点阵：先闭运算（把断开的点连成线），再开运算（消除外围散光）
        cv::Mat kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
        cv::morphologyEx(binary, binary, cv::MORPH_CLOSE, kernel); // 连接数字笔画
        cv::morphologyEx(binary, binary, cv::MORPH_OPEN, kernel);  // 去除噪点光晕

        // 3. 找轮廓
        std::vector<std::vector<cv::Point>> contours;
        cv::findContours(binary, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

        std::vector<cv::Rect> digit_rects;
        for (const auto& contour : contours) {
            double area = cv::contourArea(contour);
            cv::Rect rect = cv::boundingRect(contour);
            
            // === 关键过滤条件 ===
            // 1. 面积过滤噪点 (200~15000)
            // 2. 长宽比过滤左边那个长条灯牌 (高度 > 宽度的 1.2 倍)
            if (area > 200 && area < 15000 && rect.height > rect.width * 1.2) { 
                digit_rects.push_back(rect);
            }
        }

        // 从左到右排序
        std::sort(digit_rects.begin(), digit_rects.end(), 
            [](const cv::Rect& a, const cv::Rect& b) { return a.x < b.x; });

        std::string result_str = "";
        for (const auto& rect : digit_rects) {
            cv::Mat roi = binary(rect);
            
            int digit = recognize_led_digit(roi); 
            
            if (digit != -1) {
                result_str += std::to_string(digit);
                cv::rectangle(cv_img, rect, cv::Scalar(0, 255, 0), 2);
                cv::putText(cv_img, std::to_string(digit), cv::Point(rect.x, rect.y - 5), 
                            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(0, 255, 0), 2);
            } else {
                // 如果没认出来，画个红框，方便调试
                cv::rectangle(cv_img, rect, cv::Scalar(0, 0, 255), 1);
            }
        }

        // 在画面左上角显示结果
        if (!result_str.empty()) {
            cv::putText(cv_img, "Result: " + result_str, cv::Point(20, 50), 
                        cv::FONT_HERSHEY_SIMPLEX, 1.0, cv::Scalar(255, 0, 0), 2);
        }

        // 4. 把二值化后的黑白图推流 (强烈建议打开看效果，调试神器)
        // 注意：这里我们显示画了框的彩色图，如果你要看二值化图，把 cv_img 换成 binary 即可
        auto out_img = image::cv2image(cv_img);
        disp.show(out_img);
    }

    return 0;
}