#include "head_templates.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "aiaomr/common/glyph_template.hpp"

// BLSME head 原型资产（6 原型 tight 4-bit 位图、tight 物理尺寸、proposal 标记、按类 frame）。
#include "head_prototype_data.inc"

namespace aiaomr::measure::detail::headscan {
namespace {
// 类 frame 取资产 blsme::kHeadClassFrames（产品值 solid 1.32×0.84@-35 / half 1.32×0.96@-35 /
// whole 1.624×1.072@0；fit_frame_* 仅诊断）：solid 压低高度使附着符干/符尾的实心候选
// interior ≥0.85；half 收紧后真实页 half 覆盖率实测 .72–.87（原 1.419×.985 为 .74–.78）。

// 几何测量帧 mask（hole/ring/interior 用；不是匹配模板）。
cv::Mat ellipse_mask_at(int cols, int rows, double cx, double cy, double a_px, double b_px,
                        float angle_deg) {
    cv::Mat mask = cv::Mat::zeros(rows, cols, CV_8U);
    cv::ellipse(mask,
                cv::Point(static_cast<int>(std::lround(cx)), static_cast<int>(std::lround(cy))),
                cv::Size(std::max(1, static_cast<int>(std::lround(a_px))),
                         std::max(1, static_cast<int>(std::lround(b_px)))),
                angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED, cv::LINE_AA);
    return mask;
}

// 匹配图：去资产 1px 零边，tight 内区按原型自身物理尺寸重采样（保留 Leland whole 1.49 宽 /
// Engraver half 1.44 宽的尺度差），再补 1px 零边；画布与导出器 canvas_*_deg 一致。
cv::Mat prototype_image(const blsme::HeadPrototypeRecord& prototype, double deg) {
    const common::GlyphTemplate& glyph = prototype.glyph;
    const std::vector<float> values = common::decode_glyph_template(glyph);
    const cv::Mat alpha(glyph.height, glyph.width, CV_32F, const_cast<float*>(values.data()));
    const cv::Rect inner(1, 1, std::max(1, glyph.width - 2), std::max(1, glyph.height - 2));
    const int width =
        std::max(3, static_cast<int>(std::lround(static_cast<double>(prototype.width_deg) * deg)));
    const int height =
        std::max(3, static_cast<int>(std::lround(static_cast<double>(prototype.height_deg) * deg)));
    const bool upscale = width > inner.width || height > inner.height;
    cv::Mat resized;
    cv::resize(alpha(inner), resized, cv::Size(width, height), 0.0, 0.0,
               upscale ? cv::INTER_LINEAR : cv::INTER_AREA);
    cv::Mat bordered;
    cv::copyMakeBorder(resized, bordered, 1, 1, 1, 1, cv::BORDER_CONSTANT, cv::Scalar(0.0));
    return bordered;
}

// 加权 ZNCC 权重图：墨 1.0、1px 过渡 0.6、外环 2–4px 软带 0.2、更外围 0；空心族洞内 0.5。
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
} // namespace

// 椭圆内孤立白洞：findContours 层级里的“洞”（有父轮廓的子轮廓）= 被黑色围住的白区。
// 取最多两块最大，填成墨后返回（用于按实心模板验收）。
double enclosed_whites_in_ellipse(const cv::Mat& patch_bin, const cv::Mat& ellipse_mask,
                                  cv::Mat* filled_patch, HollowHoleStats* stats) {
    if (patch_bin.empty() || ellipse_mask.empty()) {
        return 0.0;
    }
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(patch_bin, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);
    struct Pocket {
        int index{0};
        double area{0};
    };
    std::vector<Pocket> pockets;
    for (std::size_t index = 0; index < contours.size(); ++index) {
        if (hierarchy[index][3] < 0) {
            continue; // 外轮廓，不是洞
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
            continue; // 洞中心不在扫描椭圆内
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
        const cv::Moments mask_moments = cv::moments(ellipse_mask, true);
        const double mask_cx = mask_moments.m00 > 0.0 ? mask_moments.m10 / mask_moments.m00 : 0.0;
        const double mask_cy = mask_moments.m00 > 0.0 ? mask_moments.m01 / mask_moments.m00 : 0.0;
        if (!pockets.empty()) {
            const std::vector<cv::Point>& main = contours[pockets.front().index];
            const cv::Rect bbox = cv::boundingRect(main);
            const double perimeter = cv::arcLength(main, true);
            const cv::Moments moments = cv::moments(main);
            if (moments.m00 > 0.0) {
                stats->centroid_offset = std::hypot(moments.m10 / moments.m00 - mask_cx,
                                                    moments.m01 / moments.m00 - mask_cy);
            }
            stats->aspect = static_cast<double>(std::max(bbox.width, bbox.height)) /
                            std::max(1, std::min(bbox.width, bbox.height));
            if (perimeter > 0.0) {
                stats->circularity = 4.0 * kPi * pockets.front().area / (perimeter * perimeter);
            }
        }
    }
    if (filled_patch != nullptr) {
        patch_bin.copyTo(*filled_patch); // 写入调用方缓冲，不再每次 clone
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

// 复用椭圆 mask：同格内 (画布, 圆心, 轴, 角度) 相同的 mask 只画一次。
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

const std::vector<HeadTemplate>& templates_for_deg(double deg) {
    static std::map<int, std::vector<HeadTemplate>> cache;
    // 逐格并行时锁只保护构建与插入；map 节点地址稳定，返回引用在函数外有效。
    static std::mutex cache_mutex;
    std::lock_guard<std::mutex> lock(cache_mutex);
    const int key = static_cast<int>(std::lround(deg * 1000.0));
    const auto found = cache.find(key);
    if (found != cache.end()) {
        return found->second;
    }
    static_assert(blsme::kHeadPrototypes.size() == 6);
    static_assert(blsme::kHeadClassFrames.size() == 3);
    std::vector<HeadTemplate> templates;
    templates.reserve(blsme::kHeadPrototypes.size());
    for (const blsme::HeadPrototypeRecord& prototype : blsme::kHeadPrototypes) {
        const int label = prototype.glyph.label;
        const blsme::HeadClassFrame& frame =
            blsme::kHeadClassFrames[static_cast<std::size_t>(label)];
        HeadTemplate head_template;
        head_template.image = prototype_image(prototype, deg);
        head_template.weight = make_template_weight(head_template.image, label != 0);
        head_template.frame = HeadFrame{frame.width_deg, frame.height_deg, frame.angle_deg};
        head_template.hollow_family = label != 0;
        head_template.group = label == 0   ? TemplateGroup::kSolid
                              : label == 1 ? TemplateGroup::kHollowSmall
                                           : TemplateGroup::kHollowLarge;
        templates.push_back(std::move(head_template));
    }
    return cache.emplace(key, std::move(templates)).first->second;
}
} // namespace aiaomr::measure::detail::headscan
