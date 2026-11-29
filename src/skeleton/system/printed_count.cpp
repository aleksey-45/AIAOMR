#include "printed_chain.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::skeleton::detail::printed {

namespace {

// 旧模板的孔洞数/最大孔纵向重心（skeleton_templates.py::TEMPLATE_HOLES/_HOLE_CENTROIDS 的
// 离线计算结果）。重心 -1 表示没有内孔。
constexpr std::array<int, 10> kTemplateHoles = {1, 0, 0, 0, 1, 0, 1, 0, 2, 1};
constexpr std::array<float, 10> kTemplateHoleCentroid = {
    0.4792f, -1.0f, -1.0f, -1.0f, 0.4506f, -1.0f, 0.6663f, -1.0f, 0.7597f, 0.3005f};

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
            const float template_centroid =
                kTemplateHoleCentroid[static_cast<std::size_t>(digit)];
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
    match.accepted = (match.digit >= 2 || (video_scale && match.digit == 1)) &&
                     match.score >= c.digit_accept;
    return match;
}

// 实测谱线光栅厚度（deg）：沿 box 横向均匀取样，对每条 staff line 取覆盖其中心的竖向暗
// run 长度中位数，再除以谱线间距。粗条厚度门用它归一化（P/V 共用），避免把 3–4px 的
// 视频谱线光栅当成粗条、也避免固定 deg 门在不同成像厚度下改变含义。
double measured_staff_line_thickness_deg(const Gray& gray, double cut, const SystemCore& system,
                                         const common::Rect& box) {
    if (gray.empty() || system.staff_lines.empty() || !(system.deg > 0.0)) {
        return 0.0;
    }
    const int x0 = std::max(box.x, 0);
    const int x1 = std::min(box.x1(), gray.width);
    if (x1 <= x0 + 4) {
        return 0.0;
    }
    constexpr int kSamples = 16;
    std::vector<int> thickness_px;
    thickness_px.reserve(system.staff_lines.size() * kSamples);
    for (const float line : system.staff_lines) {
        const int center = static_cast<int>(std::lround(line));
        if (center < 0 || center >= gray.height) {
            continue;
        }
        for (int sample = 0; sample < kSamples; ++sample) {
            const int x = x0 + (x1 - x0) * (sample + 1) / (kSamples + 1);
            if (x < 0 || x >= gray.width || gray.at(x, center) >= cut) {
                continue;
            }
            int top = center;
            while (top > 0 && gray.at(x, top - 1) < cut) {
                --top;
            }
            int bottom = center;
            while (bottom + 1 < gray.height && gray.at(x, bottom + 1) < cut) {
                ++bottom;
            }
            thickness_px.push_back(bottom - top + 1);
        }
    }
    if (thickness_px.empty()) {
        return 0.0;
    }
    std::sort(thickness_px.begin(), thickness_px.end());
    return static_cast<double>(thickness_px[thickness_px.size() / 2]) / system.deg;
}

}  // namespace

// 多小节休止格：五线带内有一条连续粗横条。四道证据同时成立才认：
// ① 行覆盖率/最长连续段 → 横向跨度像粗条；
// ② 厚度明显大于谱线光栅（V 视频谱线常有 3–4px 光栅，旧的 0.15deg 门槛会把谱线本身当粗条，
//    实测 da_shi M18 的 staff line 4 行 = 0.20deg 就骗过了旧闸）；
// ③ 位置/跨度：粗条实心覆盖的列范围内；
// ④ 跨度内除谱线行/粗条行外几乎没有其他墨迹（音符/符干/beam 会落在跨度里）。
bool has_multirest_bar(const Gray& gray, double cut, const SystemCore& system,
                       const common::Rect& box, bool video_scale,
                       const SkeletonThresholds& thresholds) {
    if (system.staff_lines.size() < 2 || system.deg <= 0.0) {
        return false;
    }
    const SkeletonThresholds::Count& c = thresholds.count;
    const double deg = system.deg;
    const int top = static_cast<int>(std::lround(system.staff_lines.front()));
    const int bottom = static_cast<int>(std::lround(system.staff_lines.back()));
    const int x0 = static_cast<int>(std::lround(box.x + 0.25 * deg));
    const int x1 = static_cast<int>(std::lround(box.x1() - 0.25 * deg));
    if (x1 - x0 < 4 || bottom - top < 4) {
        return false;
    }
    const double min_coverage = video_scale ? c.video_bar_min_coverage : c.bar_min_coverage;
    const double min_run = video_scale ? c.video_bar_min_run_ratio : c.bar_min_run_ratio;
    // 粗条厚度门 P/V 共用：≥3× 实测谱线光栅厚度（deg），并夹在合理区间内——
    // 下限防 1px 淡线把粗条门降到噪声级，上限防极糊成像把真实多小节休止条整类拒掉。
    constexpr double kBarMinThicknessLineMultiple = 3.0;
    constexpr double kBarMinThicknessFloorDeg = 0.15;
    constexpr double kBarMinThicknessCapDeg = 0.50;
    const double line_thickness_deg =
        measured_staff_line_thickness_deg(gray, cut, system, box);
    const double min_thickness =
        line_thickness_deg > 0.0
            ? std::clamp(kBarMinThicknessLineMultiple * line_thickness_deg,
                         kBarMinThicknessFloorDeg, kBarMinThicknessCapDeg)
            : c.bar_min_thickness_deg;
    const int width = x1 - x0;
    struct RowInfo {
        bool bar{false};
        int run_first{0};   // 该行最长连续墨迹段的起止（粗条跨度用它，避免把左侧谱号/调号并进跨度）
        int run_last{-1};
        int dark{0};
    };
    std::vector<RowInfo> rows;
    rows.reserve(static_cast<std::size_t>(bottom - top + 1));
    for (int y = top; y <= bottom; ++y) {
        RowInfo info;
        info.run_first = x1;
        info.run_last = x0 - 1;
        if (y < 0 || y >= gray.height) {
            rows.push_back(info);
            continue;
        }
        int longest = 0;
        int current = 0;
        int current_start = x0;
        int best_start = x1;
        for (int x = x0; x < x1; ++x) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++info.dark;
                if (current == 0) {
                    current_start = x;
                }
                ++current;
                if (current > longest) {
                    longest = current;
                    best_start = current_start;
                }
            } else {
                current = 0;
            }
        }
        if (longest > 0) {
            info.run_first = best_start;
            info.run_last = best_start + longest - 1;
        }
        const double coverage = static_cast<double>(info.dark) / width;
        const double run_ratio = static_cast<double>(longest) / width;
        info.bar = coverage >= min_coverage && run_ratio >= min_run;
        rows.push_back(info);
    }
    std::vector<std::pair<int, int>> groups;   // 行下标（含）
    int run_start = -1;
    for (int index = 0; index < static_cast<int>(rows.size()); ++index) {
        if (rows[static_cast<std::size_t>(index)].bar) {
            if (run_start < 0) {
                run_start = index;
            }
        } else if (run_start >= 0) {
            groups.emplace_back(run_start, index - 1);
            run_start = -1;
        }
    }
    if (run_start >= 0) {
        groups.emplace_back(run_start, static_cast<int>(rows.size()) - 1);
    }
    const auto near_staff_line = [&system, &c](int y) {
        for (const float line : system.staff_lines) {
            if (std::abs(static_cast<double>(y) - line) <= c.bar_row_pad_px) {
                return true;
            }
        }
        return false;
    };
    const auto median = [](std::vector<int> values) {
        std::sort(values.begin(), values.end());
        return values[values.size() / 2];
    };
    for (const auto& [group_start, group_end] : groups) {
        if (group_end - group_start + 1 < 2) {
            continue;
        }
        const double thickness = static_cast<double>(group_end - group_start + 1) / deg;
        if (thickness < min_thickness) {
            continue;
        }
        // 很厚的实心粗条（≥0.6deg，约 12px）自带排他性：音符/符干/beam 不可能形成横跨整格、
        // 实心 12px+ 的黑条，所以这类粗条只看跨度/填充率，不再做字形墨检查（真实多小节休止条
        // 实测 0.65–0.85deg，落在这一档）。0.35–0.6deg 的窄粗条才需要“跨度内无字形墨”兜底，
        // 防止视频 beam/音符簇冒充。
        constexpr double kUnambiguousBarThicknessDeg = 0.60;
        std::vector<int> firsts;
        std::vector<int> lasts;
        firsts.reserve(static_cast<std::size_t>(group_end - group_start + 1));
        lasts.reserve(firsts.capacity());
        for (int index = group_start; index <= group_end; ++index) {
            firsts.push_back(rows[static_cast<std::size_t>(index)].run_first);
            lasts.push_back(rows[static_cast<std::size_t>(index)].run_last);
        }
        const int span_first = median(firsts);
        const int span_last = median(lasts);
        const int span = span_last - span_first + 1;
        if (span <= 0 || static_cast<double>(span) < min_run * width) {
            continue;
        }
        // 粗条是实心黑条：行内墨迹应基本填满跨度（beam/音符行的连续段窄得多）。
        long long filled = 0;
        for (int index = group_start; index <= group_end; ++index) {
            filled += rows[static_cast<std::size_t>(index)].dark;
        }
        const double fill_ratio =
            static_cast<double>(filled) / (static_cast<double>(span) * (group_end - group_start + 1));
        if (fill_ratio < 0.85) {
            continue;
        }
        if (thickness >= kUnambiguousBarThicknessDeg) {
            return true;
        }
        // 跨度内除谱线行/粗条行外的墨 = 音符/符干/beam 等字形证据；有就否定粗条。
        long long extra_ink = 0;
        long long total = 0;
        for (int y = top; y <= bottom; ++y) {
            if (y < 0 || y >= gray.height || near_staff_line(y) ||
                (y - top >= group_start && y - top <= group_end)) {
                continue;
            }
            for (int x = span_first; x <= span_last; ++x) {
                ++total;
                if (static_cast<double>(gray.at(x, y)) < cut) {
                    ++extra_ink;
                }
            }
        }
        const double glyph_ratio =
            total > 0 ? static_cast<double>(extra_ink) / static_cast<double>(total) : 0.0;
        if (glyph_ratio <= c.bar_max_glyph_ratio) {
            return true;
        }
    }
    return false;
}

CountReading read_count_digit(const Gray& gray, double cut, const SystemCore& system,
                              const common::Rect& box, bool video_scale,
                              const SkeletonThresholds& thresholds) {
    CountReading reading;
    const SkeletonThresholds::Count& c = thresholds.count;
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const int y0 = static_cast<int>(std::lround(staff_top - c.band_up_deg * deg));
    const int y1 = static_cast<int>(std::lround(staff_top - c.band_bottom_deg * deg));
    // V：用更严的分段阈值把浅色播放头/高亮边当"无证据"（见 video_cut_ratio）。
    const double segment_cut = video_scale ? cut * c.video_cut_ratio : cut;
    std::vector<Glyph> glyphs = component_glyphs(gray, segment_cut, y0, y1, box.x, box.x1(),
                                                 system.staff_lines, thresholds);
    if (glyphs.empty()) {
        return reading;
    }
    const int band_bottom = std::clamp(y1, 0, gray.height);
    struct CountGlyph {
        const Glyph* glyph{nullptr};
        DigitMatch match;
    };
    std::vector<CountGlyph> marked;
    for (const Glyph& glyph : glyphs) {
        const double height_deg = glyph.rect.height / deg;
        const double aspect = static_cast<double>(glyph.rect.width) / glyph.rect.height;
        if (height_deg < c.digit_min_height_deg || height_deg > c.digit_max_height_deg) {
            continue;
        }
        if (aspect < c.digit_min_aspect || aspect > c.digit_max_aspect) {
            continue;
        }
        // 底边贴搜索带下边=字形连着谱线（高音/符干/加线），不是孤立计数大字。
        if (glyph.rect.y + glyph.rect.height >= band_bottom - c.bottom_clear_px) {
            continue;
        }
        CountGlyph item;
        item.glyph = &glyph;
        item.match = match_count_glyph(glyph, video_scale, thresholds);
        if (item.match.digit >= 0) {
            reading.shape_seen = true;
            reading.candidate_rects.push_back(glyph.rect);
        }
        marked.push_back(item);
    }
    // 两位计数（如 16/12）按底边/字高一致合并；P 页计数都是单字，不受影响。
    const double merge_gap_deg = video_scale ? c.video_merge_gap_deg : c.merge_gap_deg;
    const double merge_dy_deg = video_scale ? c.video_merge_dy_deg : c.merge_dy_deg;
    const double merge_dh_ratio = video_scale ? c.video_merge_dh_ratio : c.merge_dh_ratio;
    std::vector<std::vector<const CountGlyph*>> tokens;
    for (const CountGlyph& item : marked) {
        if (!tokens.empty()) {
            const CountGlyph* last = tokens.back().back();
            const CountGlyph* first = tokens.back().front();
            const bool near =
                static_cast<double>(item.glyph->rect.x - last->glyph->rect.x1()) <=
                merge_gap_deg * deg;
            const bool same_bottom =
                std::abs((item.glyph->rect.y + item.glyph->rect.height) -
                         (first->glyph->rect.y + first->glyph->rect.height)) <=
                merge_dy_deg * deg;
            const bool same_height =
                std::abs(item.glyph->rect.height - first->glyph->rect.height) <=
                merge_dh_ratio * first->glyph->rect.height;
            if (near && same_bottom && same_height) {
                tokens.back().push_back(&item);
                continue;
            }
        }
        tokens.push_back({&item});
    }
    int best_value = 0;
    float best_score = 0.0f;
    for (const auto& token : tokens) {
        if (static_cast<int>(token.size()) > c.max_digits) {
            continue;
        }
        bool all_read = true;
        std::string text;
        float min_score = 1.0f;
        for (const CountGlyph* item : token) {
            if (!item->match.accepted) {
                all_read = false;
                break;
            }
            text.push_back(static_cast<char>('0' + item->match.digit));
            min_score = std::min(min_score, item->match.score);
        }
        if (!all_read || text.empty() || (text.size() > 1 && text.front() == '0')) {
            continue;
        }
        const int value = std::stoi(text);
        if (value >= 2 && value > best_value) {
            best_value = value;
            best_score = min_score;
        }
    }
    if (best_value > 0 && best_score >= static_cast<float>(c.digit_accept)) {
        reading.count = best_value;
        reading.score = best_score;
    }
    return reading;
}

}  // namespace aiaomr::skeleton::detail::printed
