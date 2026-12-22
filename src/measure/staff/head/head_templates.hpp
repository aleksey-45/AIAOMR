#pragma once

// measure/staff 内部共享：BLSME 原型匹配图（image/weight）与几何测量帧（frame）的构建/缓存。

#include <map>
#include <vector>

#include <opencv2/core.hpp>

namespace aiaomr::measure::detail::headscan {

constexpr double kPi = 3.14159265358979323846;

enum class TemplateGroup { kSolid, kHollowSmall, kHollowLarge };

// 几何测量帧：hole/ring/interior、audit/review 椭圆与 stem 锚点用；按类共享、与匹配图解耦。
struct HeadFrame {
    float width_deg{1.0f}; // 全轴长（deg=谱线间距）
    float height_deg{1.0f};
    float angle_deg{0.0f};
};

struct HeadTemplate {
    cv::Mat image;  // 匹配图：BLSME mean 原型按 deg 重采样（自然字形，不旋转）
    cv::Mat weight; // 加权 ZNCC 权重图（CV_32F，与 image 同尺寸；复核时再乘谱线降权）
    HeadFrame frame;
    bool hollow_family{false}; // true=全/二分（空心）族
    TemplateGroup group{TemplateGroup::kSolid};
};

// 椭圆 mask 的缓存键：画布尺寸 + 圆心 + 长短轴 + 角度（角度按 0.001° 取整）。
struct EllipseMaskKey {
    int rows{0};
    int cols{0};
    int cx{0};
    int cy{0};
    int a{0};
    int b{0};
    int angle_milli{0};

    bool operator<(const EllipseMaskKey& other) const {
        if (rows != other.rows)
            return rows < other.rows;
        if (cols != other.cols)
            return cols < other.cols;
        if (cx != other.cx)
            return cx < other.cx;
        if (cy != other.cy)
            return cy < other.cy;
        if (a != other.a)
            return a < other.a;
        if (b != other.b)
            return b < other.b;
        return angle_milli < other.angle_milli;
    }
};

// 单格扫描的复用缓冲。由调用方（read_staff_symbols）持有并向下传递，不用文件级 static，
// 以便将来按 cell 拆线程；几何 frame 按类固定，同格内 mask 几何参数重复率仍高。
struct HeadScanScratch {
    std::map<EllipseMaskKey, cv::Mat> ellipse_masks;
};

// 按谱距 deg 返回 6 个 BLSME 原型：[solid0, solid1, half0, half1, whole0, whole1]；
// 偶数下标=proposal（初筛只扫 3 个），每类相邻两个=verifier（复核取 max NCC）；按 deg 缓存。
const std::vector<HeadTemplate>& templates_for_deg(double deg);

// 复用椭圆 mask：同格内 (画布, 圆心, 轴, 角度) 完全相同的 mask 只画一次。
// 返回的引用在下一次向同一 scratch 插入新 mask 前有效。
const cv::Mat& cached_ellipse_mask(HeadScanScratch& scratch, int cols, int rows, double cx,
                                   double cy, double a_px, double b_px, float angle_deg);

// 最大白洞的形状统计：用于区分“真空心符头的椭圆洞”与“梁间/梁端白隙”。
struct HollowHoleStats {
    double aspect{0.0};          // 最大洞 bbox 长宽比（长/短）
    double circularity{0.0};     // 最大洞的 4πA/P²（1=圆）
    double centroid_offset{0.0}; // 最大洞质心到椭圆中心距离（px）
};

// 椭圆内孤立白洞：取最多两块最大的“被墨围住的白区”，填成墨后返回面积和；
// patch_bin 只读，filled_patch 非空时写入填洞结果（调用方缓冲，不 clone）。
// stats 非空时写入最大白洞的形状统计（用于空心验收的形状闸）。
double enclosed_whites_in_ellipse(const cv::Mat& patch_bin, const cv::Mat& ellipse_mask,
                                  cv::Mat* filled_patch, HollowHoleStats* stats = nullptr);

} // namespace aiaomr::measure::detail::headscan
