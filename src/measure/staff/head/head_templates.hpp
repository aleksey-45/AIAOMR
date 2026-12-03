#pragma once

// measure/staff 内部共享：符头椭圆模板的生成与复用缓存。只允许 src/measure/staff/ 内 include。

#include <array>
#include <map>
#include <vector>

#include <opencv2/core.hpp>

namespace aiaomr::measure::detail::headscan {

constexpr double kPi = 3.14159265358979323846;

enum class TemplateGroup { kSolid, kHollowSmall, kHollowLarge };

struct HeadTemplate {
    cv::Mat image;   // 实心族=实心椭圆；空心族=椭圆环（内/外半轴比 0.55–0.58）
    float width_deg{1.0f};
    float height_deg{1.0f};
    float angle_deg{0.0f};
    bool hollow_family{false};   // true=全/二分（空心）族，匹配后要求椭圆内有孤立白洞
    TemplateGroup group{TemplateGroup::kSolid};   // 计时分组，不影响判定
    // 加权 ZNCC 权重图（CV_32F，与 image 同尺寸）：模板墨 1.0、1px 过渡 0.6、外环 2–4px 软带
    // 0.2、更外围 0；空心族的洞内 0.5。复核时再乘谱线降权。
    cv::Mat weight;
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
        if (rows != other.rows) return rows < other.rows;
        if (cols != other.cols) return cols < other.cols;
        if (cx != other.cx) return cx < other.cx;
        if (cy != other.cy) return cy < other.cy;
        if (a != other.a) return a < other.a;
        if (b != other.b) return b < other.b;
        return angle_milli < other.angle_milli;
    }
};

// 单格扫描的复用缓冲。由调用方（read_staff_symbols）持有并向下传递，不用文件级 static，
// 以便将来按 cell 拆线程；同格内椭圆 mask 的几何参数重复率极高（每个尺度 24 个模板）。
struct HeadScanScratch {
    std::map<EllipseMaskKey, cv::Mat> ellipse_masks;
    // 同格/同页已确认（raw NCC 过门）符头的 WZNCC 样本，按模板族累积；救援复核用其相对
    // 分数（族内中位 × 比例）作主门，绝对门只在样本不足时 fallback（M4）。
    std::array<std::vector<float>, 3> confirmed_wz;
};

// 按谱距 deg 返回该尺度的模板族；deg 按 0.001° 取整后缓存，同尺度只生成一次。
// compact=true 时返回 M4 聚类后的 ≤8 模板（去重/降低匹配成本；A/B 有轻微召回损失，
// 默认 false 保持完整 16 模板，作为回滚开关）。
const std::vector<HeadTemplate>& templates_for_deg(double deg, bool compact = false);

// 复用椭圆 mask：同格内 (画布, 圆心, 轴, 角度) 完全相同的 mask 只画一次。
// 返回的引用在下一次向同一 scratch 插入新 mask 前有效。
const cv::Mat& cached_ellipse_mask(HeadScanScratch& scratch, int cols, int rows, double cx,
                                   double cy, double a_px, double b_px, float angle_deg);

// 最大白洞的形状统计：用于区分“真空心符头的椭圆洞”与“梁间/梁端白隙”。
struct HollowHoleStats {
    int count{0};           // 落进扫描椭圆的白洞数
    double area{0.0};       // 最大洞面积
    int width{0};           // 最大洞 bbox 宽
    int height{0};          // 最大洞 bbox 高
    double aspect{0.0};     // 最大洞 bbox 长宽比（长/短）
    double circularity{0.0};// 最大洞的 4πA/P²（1=圆）
    double centroid_offset{0.0};  // 最大洞质心到椭圆中心距离（px）
};

// 椭圆内孤立白洞：取最多两块最大的“被墨围住的白区”，填成墨后返回面积和；
// patch_bin 只读，filled_patch 非空时写入填洞结果（调用方缓冲，不 clone）。
// stats 非空时写入最大白洞的形状统计（用于空心验收的形状闸）。
double enclosed_whites_in_ellipse(const cv::Mat& patch_bin, const cv::Mat& ellipse_mask,
                                  cv::Mat* filled_patch, HollowHoleStats* stats = nullptr);

}  // namespace aiaomr::measure::detail::headscan
