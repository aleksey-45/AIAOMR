#include "head_templates.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <utility>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {
namespace {
// 在给定画布上生成一个以 (cx,cy) 为中心、指定长短轴的实心椭圆 mask。
cv::Mat ellipse_mask_at(int cols, int rows, double cx, double cy, double a_px, double b_px,
                        float angle_deg) {
    cv::Mat mask = cv::Mat::zeros(rows, cols, CV_8U);
    cv::ellipse(mask, cv::Point(static_cast<int>(std::lround(cx)),
                                static_cast<int>(std::lround(cy))),
                cv::Size(std::max(1, static_cast<int>(std::lround(a_px))),
                         std::max(1, static_cast<int>(std::lround(b_px)))),
                angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED, cv::LINE_AA);
    return mask;
}

// 实心椭圆模板图：实心符头族用。
cv::Mat ellipse_template_image(float width_deg, float height_deg, float angle_deg,
                               double deg) {
    const double a = 0.5 * width_deg * deg;
    const double b = 0.5 * height_deg * deg;
    const double theta = angle_deg * kPi / 180.0;
    const double c = std::abs(std::cos(theta));
    const double s = std::abs(std::sin(theta));
    const int canvas_w = std::max(3, static_cast<int>(std::ceil(2.0 * std::sqrt(
                                             (a * c) * (a * c) + (b * s) * (b * s)))) + 2);
    const int canvas_h = std::max(3, static_cast<int>(std::ceil(2.0 * std::sqrt(
                                             (a * s) * (a * s) + (b * c) * (b * c)))) + 2);
    cv::Mat canvas = cv::Mat::zeros(canvas_h, canvas_w, CV_32F);
    cv::ellipse(canvas, cv::Point(canvas_w / 2, canvas_h / 2),
                cv::Size(std::max(1, static_cast<int>(std::lround(a))),
                         std::max(1, static_cast<int>(std::lround(b)))),
                angle_deg, 0.0, 360.0, cv::Scalar(1.0), cv::FILLED, cv::LINE_AA);
    return canvas;
}

// 椭圆环模板图：空心（二分/全音符）族用。真空心头是闭合墨环，直接拿实心椭圆去匹配
// NCC 只有 ~0.55–0.59；按实测内/外半轴比 inner_ratio≈0.55–0.58 画环，NCC 可到 ~0.72–0.76。
cv::Mat ellipse_ring_template_image(float width_deg, float height_deg, float angle_deg,
                                    double deg, double inner_ratio) {
    const double a = 0.5 * width_deg * deg;
    const double b = 0.5 * height_deg * deg;
    const double theta = angle_deg * kPi / 180.0;
    const double c = std::abs(std::cos(theta));
    const double s = std::abs(std::sin(theta));
    const int canvas_w = std::max(3, static_cast<int>(std::ceil(2.0 * std::sqrt(
                                             (a * c) * (a * c) + (b * s) * (b * s)))) + 2);
    const int canvas_h = std::max(3, static_cast<int>(std::ceil(2.0 * std::sqrt(
                                             (a * s) * (a * s) + (b * c) * (b * c)))) + 2);
    cv::Mat canvas = cv::Mat::zeros(canvas_h, canvas_w, CV_32F);
    const cv::Point center(canvas_w / 2, canvas_h / 2);
    cv::ellipse(canvas, center,
                cv::Size(std::max(1, static_cast<int>(std::lround(a))),
                         std::max(1, static_cast<int>(std::lround(b)))),
                angle_deg, 0.0, 360.0, cv::Scalar(1.0), cv::FILLED, cv::LINE_AA);
    const double k = std::clamp(inner_ratio, 0.3, 0.9);
    cv::ellipse(canvas, center,
                cv::Size(std::max(1, static_cast<int>(std::lround(a * k))),
                         std::max(1, static_cast<int>(std::lround(b * k)))),
                angle_deg, 0.0, 360.0, cv::Scalar(0.0), cv::FILLED, cv::LINE_AA);
    return canvas;
}

// 加权 ZNCC 的权重图：模板墨 1.0；1px 过渡带 0.6；外环 2–4px 软带 0.2（必须非零，用来
// 惩罚梁端/黑块把外圈也填满的假阳）；更外围 0。空心族把环内白洞记 0.5（洞要参与，但
// 不能像墨一样强），并让洞外环带仍有软权重。
cv::Mat make_template_weight(const cv::Mat& image, bool hollow) {
    cv::Mat weight = cv::Mat::zeros(image.size(), CV_32F);
    cv::Mat ink;
    cv::compare(image, 0.5, ink, cv::CMP_GT);
    const cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(3, 3));
    cv::Mat near1;
    cv::Mat near3;
    cv::dilate(ink, near1, kernel, cv::Point(-1, -1), 1);
    cv::dilate(ink, near3, kernel, cv::Point(-1, -1), 3);
    weight.setTo(0.20f, near3);
    weight.setTo(0.60f, near1);
    weight.setTo(1.0f, ink);
    if (hollow) {
        cv::Mat paper;
        cv::compare(ink, 0, paper, cv::CMP_EQ);
        cv::Mat flood = paper.clone();
        cv::floodFill(flood, cv::Point(0, 0), cv::Scalar(128));
        cv::Mat hole;
        cv::compare(flood, 255, hole, cv::CMP_EQ);
        weight.setTo(0.50f, hole);
    }
    return weight;
}
}  // namespace

// 椭圆内孤立白洞：findContours 层级里的“洞”（有父轮廓的子轮廓）= 被黑色围住的白区。
// 取最多两块最大，填成墨后返回（用于按实心模板验收）。
double enclosed_whites_in_ellipse(const cv::Mat& patch_bin, const cv::Mat& ellipse_mask,
                                  cv::Mat* filled_patch, HollowHoleStats* stats) {
    if (patch_bin.empty() || ellipse_mask.empty()) {
        return 0.0;
    }
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(patch_bin, contours, hierarchy, cv::RETR_CCOMP,
                     cv::CHAIN_APPROX_SIMPLE);
    struct Pocket {
        int index{0};
        double area{0};
    };
    std::vector<Pocket> pockets;
    for (std::size_t index = 0; index < contours.size(); ++index) {
        if (hierarchy[index][3] < 0) {
            continue;   // 外轮廓，不是洞
        }
        const cv::Moments moments = cv::moments(contours[index]);
        if (moments.m00 <= 0.0) {
            continue;
        }
        const int cx = static_cast<int>(std::lround(moments.m10 / moments.m00));
        const int cy = static_cast<int>(std::lround(moments.m01 / moments.m00));
        if (cx < 0 || cy < 0 || cx >= ellipse_mask.cols || cy >= ellipse_mask.rows) {
            continue;
        }
        if (ellipse_mask.at<uint8_t>(cy, cx) == 0) {
            continue;   // 洞中心不在扫描椭圆内
        }
        const double area = cv::contourArea(contours[index]);
        if (area >= 2.0) {
            pockets.push_back(Pocket{static_cast<int>(index), area});
        }
    }
    std::sort(pockets.begin(), pockets.end(),
              [](const Pocket& left, const Pocket& right) { return left.area > right.area; });
    if (stats != nullptr) {
        *stats = HollowHoleStats{};
        stats->count = static_cast<int>(pockets.size());
        const cv::Moments mask_moments = cv::moments(ellipse_mask, true);
        const double mask_cx =
            mask_moments.m00 > 0.0 ? mask_moments.m10 / mask_moments.m00 : 0.0;
        const double mask_cy =
            mask_moments.m00 > 0.0 ? mask_moments.m01 / mask_moments.m00 : 0.0;
        if (!pockets.empty()) {
            const std::vector<cv::Point>& main = contours[pockets.front().index];
            const cv::Rect bbox = cv::boundingRect(main);
            const double perimeter = cv::arcLength(main, true);
            const cv::Moments moments = cv::moments(main);
            if (moments.m00 > 0.0) {
                stats->centroid_offset =
                    std::hypot(moments.m10 / moments.m00 - mask_cx,
                               moments.m01 / moments.m00 - mask_cy);
            }
            stats->area = pockets.front().area;
            stats->width = bbox.width;
            stats->height = bbox.height;
            stats->aspect = static_cast<double>(std::max(bbox.width, bbox.height)) /
                            std::max(1, std::min(bbox.width, bbox.height));
            if (perimeter > 0.0) {
                stats->circularity =
                    4.0 * kPi * pockets.front().area / (perimeter * perimeter);
            }
        }
    }
    if (filled_patch != nullptr) {
        patch_bin.copyTo(*filled_patch);   // 写入调用方缓冲，不再每次 clone
    }
    double sum = 0.0;
    for (std::size_t index = 0; index < pockets.size() && index < 2; ++index) {
        sum += pockets[index].area;
        if (filled_patch != nullptr) {
            cv::drawContours(*filled_patch, contours, pockets[index].index, cv::Scalar(255),
                             cv::FILLED);
        }
    }
    return sum;
}

// 复用椭圆 mask：同格内 (画布, 圆心, 轴, 角度) 完全相同的 mask 只画一次。每个尺度 24 个
// 模板，最多几十个条目，常驻远小于 1 MB。
const cv::Mat& cached_ellipse_mask(HeadScanScratch& scratch, int cols, int rows, double cx,
                                   double cy, double a_px, double b_px, float angle_deg) {
    const EllipseMaskKey key{
        rows,
        cols,
        static_cast<int>(std::lround(cx)),
        static_cast<int>(std::lround(cy)),
        std::max(1, static_cast<int>(std::lround(a_px))),
        std::max(1, static_cast<int>(std::lround(b_px))),
        static_cast<int>(std::lround(angle_deg * 1000.0f)),
    };
    const auto found = scratch.ellipse_masks.find(key);
    if (found != scratch.ellipse_masks.end()) {
        return found->second;
    }
    cv::Mat mask = ellipse_mask_at(cols, rows, cx, cy, a_px, b_px, angle_deg);
    return scratch.ellipse_masks.emplace(key, std::move(mask)).first->second;
}

const std::vector<HeadTemplate>& templates_for_deg(double deg, bool compact) {
    static std::map<std::pair<int, bool>, std::vector<HeadTemplate>> cache;
    // 逐格并行时多个 worker 会同时查/建同一 deg 的模板集；map 节点地址稳定，
    // 锁只保护构建与插入，返回的引用在函数外继续有效。
    static std::mutex cache_mutex;
    std::lock_guard<std::mutex> lock(cache_mutex);
    const int key = static_cast<int>(std::lround(deg * 1000.0));
    const auto cache_key = std::make_pair(key, compact);
    auto found = cache.find(cache_key);
    if (found != cache.end()) {
        return found->second;
    }
    std::vector<HeadTemplate> templates;
    // 实心族：用 (a, e) 参数化——a=半长轴（尺寸，单位 deg=staff spacing），e=离心率（形状，
    // b=a*sqrt(1-e^2)）。实测 1702 个真实实心 head 按 matcher 同口径拟合：a 0.62/0.66/0.70deg，
    // b/a≈0.603（e≈0.797），角度中位 -35°。
    constexpr float kSolidAngle = -35.0f;
    if (compact) {
        // M4 聚类：实心 5（a0.62/0.66 保留两档 b/a，a0.70 只留一档）+ 二分 2 + 全音符 1 = 8。
        for (float a_axis : {0.62f, 0.66f, 0.70f}) {
            for (float eccentricity : {0.785f, 0.807f}) {
                if (a_axis == 0.70f && eccentricity == 0.807f) {
                    continue;
                }
                const float width = 2.0f * a_axis;
                const float height = width * std::sqrt(1.0f - eccentricity * eccentricity);
                templates.push_back(
                    HeadTemplate{ellipse_template_image(width, height, kSolidAngle, deg), width,
                                 height, kSolidAngle, false, TemplateGroup::kSolid});
            }
        }
    } else {
        for (float a_axis : {0.62f, 0.66f, 0.70f}) {
            for (float eccentricity : {0.785f, 0.807f}) {
                const float width = 2.0f * a_axis;
                const float height = width * std::sqrt(1.0f - eccentricity * eccentricity);
                templates.push_back(
                    HeadTemplate{ellipse_template_image(width, height, kSolidAngle, deg), width,
                                 height, kSolidAngle, false, TemplateGroup::kSolid});
            }
        }
    }
    // 空心族用「椭圆环」模板（不是实心椭圆）：真实空心头是闭合墨环，实心模板对它 NCC 只有
    // ~0.55–0.59；按实测内/外半轴比画环后 NCC 到 ~0.74–0.76。
    // 二分：a≈0.68–0.72deg、b/a≈0.60–0.62、angle≈-35°、环比≈0.58；
    // 全音符：a≈0.89–1.01deg、b/a≈0.50、angle≈0°、环比≈0.55。
    constexpr double kHalfRingRatio = 0.58;
    if (compact) {
        for (float a_axis : {0.68f, 0.72f}) {
            constexpr float angle = -35.0f;
            constexpr float eccentricity = 0.807f;
            const float width = 2.0f * a_axis;
            const float height = width * std::sqrt(1.0f - eccentricity * eccentricity);
            templates.push_back(HeadTemplate{
                ellipse_ring_template_image(width, height, angle, deg, kHalfRingRatio), width,
                height, angle, true, TemplateGroup::kHollowSmall});
        }
    } else {
        for (float a_axis : {0.68f, 0.72f}) {
            for (float eccentricity : {0.785f, 0.807f}) {
                constexpr float angle = -35.0f;
                const float width = 2.0f * a_axis;
                const float height = width * std::sqrt(1.0f - eccentricity * eccentricity);
                templates.push_back(HeadTemplate{
                    ellipse_ring_template_image(width, height, angle, deg, kHalfRingRatio),
                    width, height, angle, true, TemplateGroup::kHollowSmall});
            }
        }
    }
    constexpr double kWholeRingRatio = 0.55;
    if (compact) {
        constexpr float angle = 0.0f;
        constexpr float eccentricity = 0.860f;
        const float width = 2.0f * 0.95f;
        const float height = width * std::sqrt(1.0f - eccentricity * eccentricity);
        templates.push_back(HeadTemplate{
            ellipse_ring_template_image(width, height, angle, deg, kWholeRingRatio), width, height,
            angle, true, TemplateGroup::kHollowLarge});
    } else {
        for (float a_axis : {0.89f, 0.95f, 1.01f}) {
            for (float eccentricity : {0.848f, 0.872f}) {
                constexpr float angle = 0.0f;
                const float width = 2.0f * a_axis;
                const float height = width * std::sqrt(1.0f - eccentricity * eccentricity);
                templates.push_back(HeadTemplate{
                    ellipse_ring_template_image(width, height, angle, deg, kWholeRingRatio),
                    width, height, angle, true, TemplateGroup::kHollowLarge});
            }
        }
    }
    for (HeadTemplate& head_template : templates) {
        head_template.weight =
            make_template_weight(head_template.image, head_template.hollow_family);
    }
    return cache.emplace(cache_key, std::move(templates)).first->second;
}
}  // namespace aiaomr::measure::detail::headscan
