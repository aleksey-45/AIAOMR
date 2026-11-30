#include "internal.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

// 计数大字字库：实测粗衬线软模板（P/V 两套）+ 旧模板孔洞先验 + 单字读数。

namespace aiaomr::skeleton::detail::printed {
namespace {

// 旧模板的孔洞数/最大孔纵向重心（skeleton_templates.py::TEMPLATE_HOLES/_HOLE_CENTROIDS 的
// 离线计算结果）。重心 -1 表示没有内孔。
constexpr std::array<int, 10> kTemplateHoles = {1, 0, 0, 0, 1, 0, 1, 0, 2, 1};
constexpr std::array<float, 10> kTemplateHoleCentroid = {0.4792f, -1.0f,   -1.0f, -1.0f,   0.4506f,
                                                         -1.0f,   0.6663f, -1.0f, 0.7597f, 0.3005f};

// P 页实测计数大字的粗衬线字体软模板（16x24 灰度，4bit 量化 hex）。旧模板是细字，
// 3/4/5/2 在粗体上会互相误读（3→5、4→5、2→4），用实测样本补字库；旧模板仍是回退。
// 样本：2=night p3 sys27 m81，3=night p2 sys23 m68，4=old_man p0 sys6 m18，
// 5=night p0 sys1 m1，6=old_man p0 sys18 m58，8=night p0 sys4 m10，9=old_man p0 sys13 m41。
struct CountSoftHex {
    int digit{0};
    std::string_view hex;
    int holes{0};
    float hole_centroid{-1.0f};
};

// 计数大字软模板：灰度画布 + 预算范数 + 孔洞先验（旧模板是细字，3/4/5/2 会互相误读）。
struct CountSoftTemplate {
    int digit{-1};
    Canvas soft{};
    float norm{0.0f};
    int holes{0};
    float hole_centroid{-1.0f};
};
// 字库是逐位 hex 数据表，换行会改变可读性；跳过 clang-format 的行宽/字符串拆分。
// clang-format off
constexpr std::array<CountSoftHex, 7> kCountSoftHex = {{
    {2, "0000000000000000000000000000000000038bcddc951000019f83226effe7001cfb000004ffff908fffa20000dffff6dffffd1000bffffcffffff4000cffffedfffff4001effffe6ffffe1005fffffb07efe5001dfffff400131000afffff6000000008fffd9200000001afe830000000004de7100000000008fe643000003b00affffffea510ba07ffffffffffedf72efffffffffffff28ffdacffffffffa0dfa1006efffffc109b1000016aba610000000000000000000000000000000000", 0, -1.0f},
    {3, "000000000000000000016acdc9510000006efa8aeffe810009ff70002cfffc106fffd81003ffff90bfffff7000ffffe0afffff9001fffff14fffff5003ffffd005dfe8000bffff6000011002afffe700000069cffff6100000019bcffffc8200000000029ffffe500024100009ffffe319ffe60001fffff98fffff3000dffffdefffff5000effffdffffff3001fffffadffffb0006fffff46ffff7002effff7007effeaaefffd5000027bdefec94000000000000000000000000000000000000", 0, -1.0f},
    {4, "0000000000000000000000000000000000000addcdd7000000000efffff3000000001fffff80000000004ffffc02200000008fffe21d90000000dfff60bf90000004fffa09ff9000000bffd16fff9000004ffe32ffff900000cff506ffff900006ff7006ffff90002ef80006ffff9000afe9999bffffd997accccccdffffecc900000006ffff900000000006ffff900000000007ffffa0000000038efffff930000009ffffffff70000000000000000000000000000000000000000000000000", 0, -1.0f},
    {5, "000000000000000007dca987789abc200bffffffffffff300cfffffffffffd000dfffffffffff4000efefffffffa30000ec00234420000000fb00000000000001fa00367885100002fb8effffffe80002ffb3017effffb103f9000003effffa00400000008fffff40169710002fffffa1dfffe3000effffe8fffffc000dfffffcffffff000effffedfffffe001fffffccfffff8005fffff78ffffa000cffffd11effe102affffe3002cfffefffffb20000048acccb8300000000000000000000", 0, -1.0f},
    {6, "00000000000000000000000000000000000004adeeeb50000003cff711dffb10003eff9005ffff8001dfff300effffb009fffe001effff901efffb000afffe206ffffa00017a7200affff90001000000effff817ceeb5000fffffddfeffffb10ffffffd20affffc1efffff6001effff7bfffff1000affffc8ffffd00007ffffe3ffffd00007ffffd0bfffe00008ffffa02efff2000bffff4005fff8003ffff800004eff75dffe700000017bcdca7200000000000000000000000000000000000", 1, 0.664f},
    {8, "000000000000000000027bdeed951000018ffb6336bfd5000aff70000005ef506ffe000000008fd0bffe100000004ff2cfffa00000005ff1bffffd510000bfc08ffffffe9419ff502effffffffeff60004effffffffff810003cffffffffffb1006efefffffffff70afe504afffffffd7fe300002affffffdf800000007fffffff400000000cfffdef6000000009fff8afc00000000bffe22efb2000006fff5003cfea767bffd40000048bdedc95000000000000000000000000000000000000", 2, 0.689f},
    {9, "0000000000000000000000000000000000027acddb710000007effd47ffe400007ffff3009ffe4002ffffc0003fffe208ffff80000efff90cffff70000dffff2dffff80000effff6bffffa0002fffffa5ffffe1006fffffc0bffffa02efffffd01affffefcdffffd0005beec719ffffc00000010009ffff90017a71000affff402dfffa000cfffd108ffffe101efff700affffd004fffd1006ffff500affe20000affd117ffb20000005aeeed940000000000000000000000000000000000000", 1, 0.294f},
}};

// V 视频尺度补充的计数大字软模板：旧/实测 P 模板里没有 digit 1（P 页计数不会出现 1 开头的
// 两位数），花火「16」「12」需要。样本：hanabi frame1 的「12」第一个字形（干净粗衬线 1）。
constexpr std::array<CountSoftHex, 1> kVideoCountSoftHex = {{
    {1, "0111118baaab7110011114efffffc110011119ffffffc11001113dffffffc11001108fffffffc1100112cfffffffc1100107ffffffffc110011bffffffffc110005ef9cfffffc11001afc3cfffffc11003ee61cfffffc11008fa11cfffffc11005a301cfffffc110011111cfffffc110011111cfffffc110011111cfffffc110011111cfffffc110011111cfffffc110011111cfffffc110011111cfffffc110011102dfffffd20001125afffffffa300108efffffffffd00114888888888860", 0, -1.0f},
}};
// clang-format on

const std::vector<CountSoftTemplate>& p_count_soft_templates() {
    static const std::vector<CountSoftTemplate> built = [] {
        std::vector<CountSoftTemplate> out;
        out.reserve(kCountSoftHex.size());
        for (const CountSoftHex& item : kCountSoftHex) {
            CountSoftTemplate tmpl;
            tmpl.digit = item.digit;
            tmpl.soft = decode_hex_soft(item.hex);
            tmpl.norm = l2_norm(tmpl.soft);
            tmpl.holes = item.holes;
            tmpl.hole_centroid = item.hole_centroid;
            out.push_back(std::move(tmpl));
        }
        return out;
    }();
    return built;
}

// V 模板 = P 模板 + 视频尺度补充字形（digit 1）。两者分开成独立 static，
// 避免同一函数里"初始化 video 版时再进 P 版"造成的函数局部 static 重入。
const std::vector<CountSoftTemplate>& video_count_soft_templates() {
    static const std::vector<CountSoftTemplate> built = [] {
        std::vector<CountSoftTemplate> out = p_count_soft_templates();
        for (const CountSoftHex& item : kVideoCountSoftHex) {
            CountSoftTemplate tmpl;
            tmpl.digit = item.digit;
            tmpl.soft = decode_hex_soft(item.hex);
            tmpl.norm = l2_norm(tmpl.soft);
            tmpl.holes = item.holes;
            tmpl.hole_centroid = item.hole_centroid;
            out.push_back(std::move(tmpl));
        }
        return out;
    }();
    return built;
}

const std::vector<CountSoftTemplate>& count_soft_templates(bool video_scale) {
    return video_scale ? video_count_soft_templates() : p_count_soft_templates();
}

const CountSoftTemplate* find_count_soft_template(int digit, bool video_scale) {
    for (const CountSoftTemplate& tmpl : count_soft_templates(video_scale)) {
        if (tmpl.digit == digit) {
            return &tmpl;
        }
    }
    return nullptr;
}

int mask_holes(const cv::Mat& mask) {
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(mask, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);
    int holes = 0;
    for (std::size_t index = 0; index < hierarchy.size(); ++index) {
        if (hierarchy[index][3] >= 0) {
            ++holes;
        }
    }
    return holes;
}

// 最大内孔的纵向重心（0=顶、1=底）；没有内孔返回 -1。
float largest_hole_centroid(const cv::Mat& mask) {
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(mask, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);
    double best_area = 0.0;
    float best_centroid = -1.0f;
    for (std::size_t index = 0; index < hierarchy.size(); ++index) {
        if (hierarchy[index][3] < 0) {
            continue;
        }
        const cv::Moments moments = cv::moments(contours[index]);
        if (moments.m00 <= best_area || moments.m00 <= 0.0) {
            continue;
        }
        best_area = moments.m00;
        best_centroid = static_cast<float>(moments.m01 / moments.m00 / mask.rows);
    }
    return best_centroid;
}

} // namespace

// 单个计数大字字形的读数：先按孔洞数（旧模板或实测软模板）收窄候选，再用「旧细模板
// 二值变体 + 实测粗体软模板」取最高分。
DigitMatch match_count_glyph(const Glyph& glyph, bool video_scale,
                             const SkeletonThresholds& thresholds) {
    const SkeletonThresholds::Count& c = thresholds.count;
    const Canvas binary_canvas = normalize_glyph(glyph.mask);
    const Canvas soft_canvas = normalize_soft(glyph.gray);
    const int holes = mask_holes(glyph.mask);
    const float centroid = largest_hole_centroid(glyph.mask);
    const DigitSet& old_set = digit_templates();
    DigitMatch match;
    for (int digit = 0; digit < 10; ++digit) {
        // 旧规则排除 1（细字与符干/竖线难分）；V 的两位数计数（16/12）需要 1，
        // P 页没有 1 开头的计数格，所以只在 video_scale 下放开 1。
        if (digit == 1 && !video_scale) {
            continue;
        }
        bool old_compatible = kTemplateHoles[static_cast<std::size_t>(digit)] == holes;
        if (old_compatible && centroid >= 0.0f) {
            const float template_centroid = kTemplateHoleCentroid[static_cast<std::size_t>(digit)];
            old_compatible = template_centroid >= 0.0f &&
                             std::abs(template_centroid - centroid) <= c.hole_centroid_tol;
        }
        const CountSoftTemplate* soft = find_count_soft_template(digit, video_scale);
        if (soft != nullptr) {
        }
        bool soft_compatible = false;
        if (soft != nullptr && soft->holes == holes) {
            soft_compatible = centroid < 0.0f ||
                              (soft->hole_centroid >= 0.0f &&
                               std::abs(soft->hole_centroid - centroid) <= c.hole_centroid_tol);
        }
        if (!old_compatible && !soft_compatible) {
            continue;
        }
        float score = 0.0f;
        if (old_compatible) {
            const DigitTemplate& tmpl = old_set.digits[static_cast<std::size_t>(digit)];
            score = std::max({cosine(binary_canvas, tmpl.raw, tmpl.norm_raw),
                              cosine(binary_canvas, tmpl.dilate1, tmpl.norm_dilate1),
                              cosine(binary_canvas, tmpl.dilate2, tmpl.norm_dilate2)});
        }
        if (soft_compatible) {
            score = std::max(score, cosine(soft_canvas, soft->soft, soft->norm));
        }
        if (score > match.score) {
            match.runner_up = match.score;
            match.digit = digit;
            match.score = score;
        } else if (score > match.runner_up) {
            match.runner_up = score;
        }
    }
    match.accepted =
        (match.digit >= 2 || (video_scale && match.digit == 1)) && match.score >= c.digit_accept;
    return match;
}

} // namespace aiaomr::skeleton::detail::printed
