#include "printed_chain.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

// S4：单系统内印刷小节号 + 多小节休止计数字形。
// 判据与常量复用旧 Python v0（archive/aiaomr-python-v0/src/aiaomr/score/locate/staff/
// numbers.py、numbers_chain.py、locate/skeleton_const.py、locate/skeleton_printed.py），
// 按新页实测复核：P 页 8192 长边、deg≈20–36px 时印刷号高 0.93–0.94deg、底边离谱线上线
// 0.45–0.51deg；计数字形高 2.4–2.6deg、底边离谱线上线 0.68–0.74deg。
// 所有单位都是 deg=谱线间距。video_scale=true 时按旧 _NUMBER_VIDEO_* 尺度（V 类视频截图）。
// 计数字形额外补了 P 页实测的粗衬线字体软模板（旧 16x24 模板是细字，3/4/5 会互相误读），
// 旧模板仍作为回退；这是「旧模板覆盖不足时补新样本」的落地，样本来源见 kCountSoft 注释。

namespace aiaomr::skeleton::detail {
namespace {

// ---- 印刷小节号判据（来源 numbers.py::_NUMBER_*；V 见下方 VideoNumberScale）------
constexpr double kNumberBandMinGapDeg = 0.35;    // 位置带下界（号底边到谱线上线）
constexpr double kNumberBandMaxGapDeg = 3.00;    // 位置带上界
constexpr double kNumberSearchMinGapDeg = 0.20;  // 宽搜带：用于记录位置带外原因
constexpr double kNumberSearchMaxGapDeg = 3.60;
constexpr double kNumberAnchorTolDeg = 0.50;     // 号中心到小节线的最大水平距离
constexpr double kNumberGlyphMinHDeg = 0.60;     // 印刷号字高带
constexpr double kNumberGlyphMaxHDeg = 1.00;
constexpr double kNumberGlyphSearchMinHDeg = 0.35;  // 宽搜字号带（记录字号带外原因）
constexpr double kNumberGlyphSearchMaxHDeg = 2.60;
constexpr double kNumberGlyphMinAspect = 0.12;      // 宽/高
constexpr double kNumberGlyphMaxAspect = 0.90;
constexpr double kNumberGlyphMinAreaDeg2 = 0.008;   // 墨迹面积下限（deg^2）
constexpr double kNumberMergeGapDeg = 0.60;         // 多位数合并：水平间隙
constexpr double kNumberMergeDyDeg = 0.15;          // 多位数合并：底边差
constexpr double kNumberMergeDhRatio = 0.10;        // 多位数合并：字高差比例
constexpr int kNumberMaxDigits = 4;
constexpr double kNumberDigitAccept = 0.75;         // 模板分下限
constexpr double kNumberDigitMargin = 0.05;         // 第一名与第二名分差下限（抗误读）
constexpr double kNumberFirstCellInsetDeg = 0.50;   // 首格左界内缩，避免把格首线当候选

// ---- V 类视频尺度（来源 numbers.py::_NUMBER_VIDEO_*；deg≈13–17px）---------------
constexpr double kVideoBandMinGapDeg = 0.30;
constexpr double kVideoGlyphMinHDeg = 0.95;   // 视频帧数字高 1.12–1.24deg（clean ≈0.93）
constexpr double kVideoGlyphMaxHDeg = 1.45;
constexpr double kVideoDigitAccept = 0.62;
constexpr double kVideoMergeGapDeg = 0.80;
constexpr double kVideoMergeDyDeg = 0.25;
constexpr double kVideoMergeDhRatio = 0.25;
constexpr double kVideoAnchorTolDeg = 0.65;

// ---- 多小节休止计数大字判据（来源 skeleton_const.py::COUNT_*）-------------------
constexpr double kCountBandUpDeg = 3.30;      // 计数带：谱线上线以上
constexpr double kCountBandBottomDeg = 0.05;   // 计数带下界（贴谱线上线）
constexpr double kCountDigitMinHDeg = 1.40;
constexpr double kCountDigitMaxHDeg = 3.20;
constexpr double kCountDigitMinAspect = 0.35;
constexpr double kCountDigitMaxAspect = 1.05;
constexpr double kCountDigitAccept = 0.45;     // 旧细模板对衬线粗体分偏低（旧口径 0.45）
constexpr double kCountHoleCentroidTol = 0.18;  // 最大内孔纵向重心容差
constexpr int kCountBottomClearPx = 2;          // 字形底边离搜索带底边的最小距离（px）
constexpr double kCountMergeGapDeg = 0.60;      // 两位数计数（如 16/12）的合并间隙
constexpr double kCountMergeDyDeg = 0.15;
constexpr double kCountMergeDhRatio = 0.10;
constexpr int kCountMaxDigits = 2;
// V 视频尺度：帧内 UI/高亮边/播放头是冷色浅线（luma≈160–190），谱面正文墨迹≤130；
// 计数字形分段用更严的阈值把浅色覆盖线当"无证据"，否则播放头会与数字粘连（花火「16」）。
constexpr double kVideoCountCutRatio = 0.70;
constexpr double kVideoCountMergeGapDeg = 0.80;
constexpr double kVideoCountMergeDyDeg = 0.25;
constexpr double kVideoCountMergeDhRatio = 0.25;

// ---- 多小节休止粗条（实测：三曲计数格粗条覆盖率 0.61–0.87、厚 0.54–0.67deg）---
constexpr double kBarMinCoverage = 0.50;      // 行墨迹覆盖率下限
constexpr double kBarMinRunRatio = 0.50;      // 行内最长连续墨迹/格宽下限
constexpr double kBarMinThicknessDeg = 0.20;  // 连续行数（粗条厚度）下限
constexpr int kBarRowPadPx = 2;               // 谱线行 ±2px 不计入粗条
// V 视频尺度：多小节休止条更短（格内含 header/播放头遮挡）且可能与谱线重叠被切成两段，
// 实测覆盖率 0.40–0.79、单段厚 0.15–0.4deg，因此单独放宽三闸；P 页仍用上面的严判据。
constexpr double kVideoBarMinCoverage = 0.40;
constexpr double kVideoBarMinRunRatio = 0.40;
constexpr double kVideoBarMinThicknessDeg = 0.15;

constexpr int kLineRowPadPx = 1;              // 擦谱线行时上下各扩 1px
constexpr int kCanvasWidth = 16;
constexpr int kCanvasHeight = 24;
constexpr int kCanvasPixels = kCanvasWidth * kCanvasHeight;
constexpr double kTemplateBlurSigma = 0.8;    // 旧 tab/glyphs.py::_BLUR_SIGMA

// 旧模板 16x24 掩码按行打包的 hex（skeleton_const.py::_TEXT_DIGITS_HEX）。
constexpr std::array<std::string_view, 10> kTextDigitsHex = {
    "0ff01ff83e7c3c3c781ef81ff81ff81ff80ff00ff00ff00ff00ff00ff00ff01ff81ff81ff81f781e3c3c3e7c1ff80ff0",
    "07800f801f8007800780038003800380038003800380038003800380038003800380038003800380038007c007c00fe0",
    "1ff01ff83ffc7cfef07ee03e001e001e001e001c003c00380038007000e000c00180030006000c011c077fffffffffff",
    "0ff01ff83ff8707c603c003c003c00380078007001f003fc03fc00fe003f001f001f000f000e001e001cfc38fff0ffe0",
    "007c007c00fc00fc01fc03fc03fc077c0e7c1c7c1c7c387c707cf07cffffffffffff007c007c007c007c007c00380038",
    "07fe07fe0ffc0e001c003c003f007fc03ff00ff801fc007c003e001e001f001f000e000e001c003cf078fff0ffe0ffc0",
    "00fc01f003c00f801f001e003c003c007de0fff8fffcf83ef03ff01ff01ff01ff00ff00ff81ff81e781c3c381e701ff0",
    "7fff7ffffffef03cc01c801c00380038003800700070007000f000e000e001c001c001c003c003800380078007000700",
    "1ff03c78783cf01ef01ef01ef81cfc3c7e783ff01fe00fe00ff03ff878fcf87ef03ef01ff01ff00ff01e781c3c381ff0",
    "1ff01ff03c78f83cf03cf03ef01ff01ff01ff01ff01ff81ffc3f3ffe1ffe077c007c007800f001f003e007801f007e00",
};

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

struct NumberScale {
    double band_min_gap_deg{0.0};
    double glyph_min_h_deg{0.0};
    double glyph_max_h_deg{0.0};
    double digit_accept{0.0};
    double merge_gap_deg{0.0};
    double merge_dy_deg{0.0};
    double merge_dh_ratio{0.0};
    double anchor_tol_deg{0.0};
};

NumberScale number_scale(bool video_scale) {
    NumberScale scale;
    if (video_scale) {
        scale.band_min_gap_deg = kVideoBandMinGapDeg;
        scale.glyph_min_h_deg = kVideoGlyphMinHDeg;
        scale.glyph_max_h_deg = kVideoGlyphMaxHDeg;
        scale.digit_accept = kVideoDigitAccept;
        scale.merge_gap_deg = kVideoMergeGapDeg;
        scale.merge_dy_deg = kVideoMergeDyDeg;
        scale.merge_dh_ratio = kVideoMergeDhRatio;
        scale.anchor_tol_deg = kVideoAnchorTolDeg;
        return scale;
    }
    scale.band_min_gap_deg = kNumberBandMinGapDeg;
    scale.glyph_min_h_deg = kNumberGlyphMinHDeg;
    scale.glyph_max_h_deg = kNumberGlyphMaxHDeg;
    scale.digit_accept = kNumberDigitAccept;
    scale.merge_gap_deg = kNumberMergeGapDeg;
    scale.merge_dy_deg = kNumberMergeDyDeg;
    scale.merge_dh_ratio = kNumberMergeDhRatio;
    scale.anchor_tol_deg = kNumberAnchorTolDeg;
    return scale;
}

struct DigitTemplate {
    std::array<float, kCanvasPixels> raw{};
    std::array<float, kCanvasPixels> dilate1{};
    std::array<float, kCanvasPixels> dilate2{};
    float norm_raw{0.0f};
    float norm_dilate1{0.0f};
    float norm_dilate2{0.0f};
};

struct DigitSet {
    std::array<DigitTemplate, 10> digits{};
};

struct CountSoftTemplate {
    int digit{-1};
    std::array<float, kCanvasPixels> soft{};
    float norm{0.0f};
    int holes{0};
    float hole_centroid{-1.0f};
};

using Canvas = std::array<float, kCanvasPixels>;

float l2_norm(const Canvas& values) {
    float sum = 0.0f;
    for (const float value : values) {
        sum += value * value;
    }
    return std::sqrt(sum);
}

Canvas dilate_once(const Canvas& values) {
    Canvas out{};
    for (int y = 0; y < kCanvasHeight; ++y) {
        for (int x = 0; x < kCanvasWidth; ++x) {
            float ink = 0.0f;
            for (int dy = -1; dy <= 1 && ink == 0.0f; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= kCanvasHeight) {
                    continue;
                }
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= kCanvasWidth) {
                        continue;
                    }
                    if (values[static_cast<std::size_t>(ny) * kCanvasWidth + nx] > 0.5f) {
                        ink = 1.0f;
                        break;
                    }
                }
            }
            out[static_cast<std::size_t>(y) * kCanvasWidth + x] = ink;
        }
    }
    return out;
}

int hex_nibble(char value) {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return 0;
}

std::array<uint8_t, kCanvasPixels> decode_hex_bitmap(std::string_view hex) {
    std::array<uint8_t, kCanvasPixels> bits{};
    const std::size_t byte_count = hex.size() / 2;
    for (std::size_t index = 0; index < bits.size(); ++index) {
        const std::size_t byte_index = index / 8;
        if (byte_index >= byte_count) {
            break;
        }
        const int high = hex_nibble(hex[byte_index * 2]);
        const int low = hex_nibble(hex[byte_index * 2 + 1]);
        const int byte = (high << 4) | low;
        // np.unpackbits：每个字节高位在前。
        bits[index] = static_cast<uint8_t>((byte >> (7 - static_cast<int>(index % 8))) & 1);
    }
    return bits;
}

Canvas decode_hex_soft(std::string_view hex) {
    Canvas soft{};
    for (std::size_t index = 0; index < soft.size() && index < hex.size(); ++index) {
        soft[index] = static_cast<float>(hex_nibble(hex[index])) / 15.0f;
    }
    return soft;
}

const DigitSet& digit_templates() {
    static const DigitSet set = [] {
        DigitSet built;
        for (std::size_t digit = 0; digit < built.digits.size(); ++digit) {
            const auto bits = decode_hex_bitmap(kTextDigitsHex[digit]);
            DigitTemplate& tmpl = built.digits[digit];
            for (std::size_t index = 0; index < bits.size(); ++index) {
                tmpl.raw[index] = static_cast<float>(bits[index]);
            }
            tmpl.dilate1 = dilate_once(tmpl.raw);
            tmpl.dilate2 = dilate_once(tmpl.dilate1);
            tmpl.norm_raw = l2_norm(tmpl.raw);
            tmpl.norm_dilate1 = l2_norm(tmpl.dilate1);
            tmpl.norm_dilate2 = l2_norm(tmpl.dilate2);
        }
        return built;
    }();
    return set;
}

const std::array<uint8_t, kCanvasPixels>& digit_bitmap(int digit) {
    static const std::array<std::array<uint8_t, kCanvasPixels>, 10> bitmaps = [] {
        std::array<std::array<uint8_t, kCanvasPixels>, 10> built{};
        for (std::size_t index = 0; index < built.size(); ++index) {
            built[index] = decode_hex_bitmap(kTextDigitsHex[index]);
        }
        return built;
    }();
    return bitmaps[static_cast<std::size_t>(std::clamp(digit, 0, 9))];
}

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

// 等比 letterbox 到 16x24 + 高斯模糊（旧 tab/glyphs.py::normalize），输入 0/255 二值掩码。
Canvas normalize_glyph(const cv::Mat& mask) {
    Canvas out{};
    if (mask.empty()) {
        return out;
    }
    cv::Mat source;
    mask.convertTo(source, CV_32F, 1.0 / 255.0);
    const double scale = std::min(static_cast<double>(kCanvasWidth) / mask.cols,
                                  static_cast<double>(kCanvasHeight) / mask.rows);
    const int new_width = std::max(1, static_cast<int>(std::lround(mask.cols * scale)));
    const int new_height = std::max(1, static_cast<int>(std::lround(mask.rows * scale)));
    cv::Mat resized;
    cv::resize(source, resized, cv::Size(new_width, new_height), 0.0, 0.0, cv::INTER_AREA);
    cv::Mat canvas = cv::Mat::zeros(kCanvasHeight, kCanvasWidth, CV_32F);
    resized.copyTo(canvas(cv::Rect((kCanvasWidth - new_width) / 2,
                                   (kCanvasHeight - new_height) / 2, new_width, new_height)));
    cv::Mat blurred;
    cv::GaussianBlur(canvas, blurred, cv::Size(0, 0), kTemplateBlurSigma);
    for (int y = 0; y < kCanvasHeight; ++y) {
        for (int x = 0; x < kCanvasWidth; ++x) {
            out[static_cast<std::size_t>(y) * kCanvasWidth + x] = blurred.at<float>(y, x);
        }
    }
    return out;
}

// 等比 letterbox 到 16x24 的软灰度（0=纸、1=墨），不做二值/模糊，保留抗锯齿权重。
Canvas normalize_soft(const cv::Mat& gray_patch) {
    Canvas out{};
    if (gray_patch.empty()) {
        return out;
    }
    cv::Mat source;
    gray_patch.convertTo(source, CV_32F, 1.0 / 255.0);
    cv::Mat ink = 1.0f - source;
    const double scale = std::min(static_cast<double>(kCanvasWidth) / ink.cols,
                                  static_cast<double>(kCanvasHeight) / ink.rows);
    const int new_width = std::max(1, static_cast<int>(std::lround(ink.cols * scale)));
    const int new_height = std::max(1, static_cast<int>(std::lround(ink.rows * scale)));
    cv::Mat resized;
    cv::resize(ink, resized, cv::Size(new_width, new_height), 0.0, 0.0, cv::INTER_AREA);
    cv::Mat canvas = cv::Mat::zeros(kCanvasHeight, kCanvasWidth, CV_32F);
    resized.copyTo(canvas(cv::Rect((kCanvasWidth - new_width) / 2,
                                   (kCanvasHeight - new_height) / 2, new_width, new_height)));
    for (int y = 0; y < kCanvasHeight; ++y) {
        for (int x = 0; x < kCanvasWidth; ++x) {
            out[static_cast<std::size_t>(y) * kCanvasWidth + x] = canvas.at<float>(y, x);
        }
    }
    return out;
}

float cosine(const Canvas& values, const Canvas& tmpl, float tmpl_norm) {
    float dot = 0.0f;
    for (std::size_t index = 0; index < values.size(); ++index) {
        dot += values[index] * tmpl[index];
    }
    const float values_norm = l2_norm(values);
    if (values_norm <= 0.0f || tmpl_norm <= 0.0f) {
        return 0.0f;
    }
    return dot / (values_norm * tmpl_norm);
}

struct DigitMatch {
    int digit{-1};
    float score{0.0f};
    float runner_up{0.0f};
    bool accepted{false};
};

// 在候选标签集合里取 0–9 模板分最高者；模板用 3 个粗细变体（原二值/膨胀 1/膨胀 2），
// 以兼容真实印刷体比旧模板粗的情况（实测粗体 1/3/5 用单模板只有 0.61–0.78）。
DigitMatch match_digit(const Canvas& normalized, const std::array<bool, 10>& allowed,
                       double accept, double margin) {
    const DigitSet& set = digit_templates();
    DigitMatch match;
    for (int digit = 0; digit < 10; ++digit) {
        if (!allowed[static_cast<std::size_t>(digit)]) {
            continue;
        }
        const DigitTemplate& tmpl = set.digits[static_cast<std::size_t>(digit)];
        const float score = std::max({cosine(normalized, tmpl.raw, tmpl.norm_raw),
                                      cosine(normalized, tmpl.dilate1, tmpl.norm_dilate1),
                                      cosine(normalized, tmpl.dilate2, tmpl.norm_dilate2)});
        if (score > match.score) {
            match.runner_up = match.score;
            match.digit = digit;
            match.score = score;
        } else if (score > match.runner_up) {
            match.runner_up = score;
        }
    }
    match.accepted = match.digit >= 0 && match.score >= accept &&
                     (match.score - match.runner_up) >= margin;
    return match;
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

struct Glyph {
    common::Rect rect;  // 页面坐标
    cv::Mat mask;       // CV_8U，0/255（二值）
    cv::Mat gray;       // CV_8U，同 rect 的原始灰度（计数软模板用）
};

// 在 [y0,y1) x [x0,x1) 内做墨迹 8 连通域；抹掉谱线行 ±1px。
std::vector<Glyph> component_glyphs(const Gray& gray, double cut, int y0, int y1, int x0, int x1,
                                    const std::vector<float>& staff_lines) {
    std::vector<Glyph> glyphs;
    y0 = std::clamp(y0, 0, gray.height);
    y1 = std::clamp(y1, 0, gray.height);
    x0 = std::clamp(x0, 0, gray.width);
    x1 = std::clamp(x1, 0, gray.width);
    if (y1 - y0 < 2 || x1 - x0 < 2) {
        return glyphs;
    }
    cv::Mat mask(y1 - y0, x1 - x0, CV_8UC1);
    for (int y = 0; y < mask.rows; ++y) {
        for (int x = 0; x < mask.cols; ++x) {
            mask.at<uchar>(y, x) = static_cast<double>(gray.at(x0 + x, y0 + y)) < cut ? 255 : 0;
        }
    }
    for (const float line : staff_lines) {
        const int row = static_cast<int>(std::lround(line)) - y0;
        for (int delta = -kLineRowPadPx; delta <= kLineRowPadPx; ++delta) {
            const int target = row + delta;
            if (target >= 0 && target < mask.rows) {
                mask.row(target).setTo(0);
            }
        }
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8, CV_32S);
    for (int index = 1; index < count; ++index) {
        const int x = stats.at<int>(index, cv::CC_STAT_LEFT);
        const int y = stats.at<int>(index, cv::CC_STAT_TOP);
        const int width = stats.at<int>(index, cv::CC_STAT_WIDTH);
        const int height = stats.at<int>(index, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (width < 1 || height < 2 || area < 2) {
            continue;
        }
        Glyph glyph;
        glyph.rect = common::Rect{x + x0, y + y0, width, height};
        glyph.mask = cv::Mat::zeros(height, width, CV_8UC1);
        glyph.gray = cv::Mat::zeros(height, width, CV_8UC1);
        for (int py = 0; py < height; ++py) {
            for (int px = 0; px < width; ++px) {
                if (labels.at<int>(y + py, x + px) == index) {
                    glyph.mask.at<uchar>(py, px) = 255;
                }
                glyph.gray.at<uchar>(py, px) = gray.at(x0 + x + px, y0 + y + py);
            }
        }
        glyphs.push_back(std::move(glyph));
    }
    std::sort(glyphs.begin(), glyphs.end(), [](const Glyph& first, const Glyph& second) {
        return first.rect.x < second.rect.x;
    });
    return glyphs;
}

struct Token {
    std::vector<Glyph> glyphs;
    double center_x{0.0};
    double gap_deg{0.0};
    bool size_ok{false};
    std::vector<int> digits;  // -1=未读
    double min_score{0.0};
    int value{0};  // 0=不可读
};

std::vector<Token> number_tokens(const Gray& gray, double cut, const SystemCore& system,
                                 const std::vector<common::Rect>& boxes, bool video_scale) {
    std::vector<Token> tokens;
    if (boxes.empty() || system.staff_lines.empty()) {
        return tokens;
    }
    const NumberScale scale = number_scale(video_scale);
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const int y0 = static_cast<int>(std::lround(staff_top - kNumberSearchMaxGapDeg * deg));
    const int y1 = static_cast<int>(std::lround(staff_top - kNumberSearchMinGapDeg * deg));
    const int x0 =
        static_cast<int>(std::lround(static_cast<double>(boxes.front().x) - 1.0 * deg));
    const int x1 = boxes.back().x1() + 1;
    std::vector<Glyph> candidates = component_glyphs(gray, cut, y0, y1, x0, x1,
                                                     system.staff_lines);
    std::vector<Glyph> filtered;
    filtered.reserve(candidates.size());
    for (Glyph& glyph : candidates) {
        const double height_deg = glyph.rect.height / deg;
        const double aspect = static_cast<double>(glyph.rect.width) / glyph.rect.height;
        const double area_deg2 =
            static_cast<double>(glyph.rect.width) * glyph.rect.height / (deg * deg);
        if (height_deg < kNumberGlyphSearchMinHDeg || height_deg > kNumberGlyphSearchMaxHDeg) {
            continue;
        }
        if (aspect < kNumberGlyphMinAspect || aspect > kNumberGlyphMaxAspect) {
            continue;
        }
        if (area_deg2 < kNumberGlyphMinAreaDeg2) {
            continue;
        }
        // V 尺度旧实现先按字号带预滤：1×6px 斑点并进 token 会毁掉整号（花火 72）。
        if (video_scale &&
            (height_deg < scale.glyph_min_h_deg || height_deg > scale.glyph_max_h_deg)) {
            continue;
        }
        filtered.push_back(std::move(glyph));
    }
    // 多位数合并：只把底边/字高一致的相邻字形归一组；不兼容的字形另起一组，
    // 避免谱面上方其它文字把真号整组毁掉（旧实现先按 x 合并再整组拒收）。
    for (Glyph& glyph : filtered) {
        if (!tokens.empty()) {
            const Token& last = tokens.back();
            const Glyph& anchor = last.glyphs.front();
            const bool near = static_cast<double>(glyph.rect.x - last.glyphs.back().rect.x1()) <=
                              scale.merge_gap_deg * deg;
            const bool same_bottom =
                std::abs((glyph.rect.y + glyph.rect.height) -
                         (anchor.rect.y + anchor.rect.height)) <= scale.merge_dy_deg * deg;
            const bool same_height =
                std::abs(glyph.rect.height - anchor.rect.height) <=
                scale.merge_dh_ratio * anchor.rect.height;
            if (near && same_bottom && same_height) {
                tokens.back().glyphs.push_back(std::move(glyph));
                continue;
            }
        }
        Token token;
        token.glyphs.push_back(std::move(glyph));
        tokens.push_back(std::move(token));
    }
    for (Token& token : tokens) {
        const Glyph& first = token.glyphs.front();
        const Glyph& last = token.glyphs.back();
        token.center_x = (first.rect.x + last.rect.x1()) / 2.0;
        const int bottom = first.rect.y + first.rect.height;
        token.gap_deg = (staff_top - bottom) / deg;
        token.size_ok = static_cast<int>(token.glyphs.size()) <= kNumberMaxDigits;
        bool all_read = true;
        std::string text;
        token.min_score = 1.0;
        for (const Glyph& glyph : token.glyphs) {
            const double height_deg = glyph.rect.height / deg;
            if (height_deg < scale.glyph_min_h_deg || height_deg > scale.glyph_max_h_deg) {
                token.size_ok = false;
            }
            const Canvas normalized = normalize_glyph(glyph.mask);
            std::array<bool, 10> allowed{};
            allowed.fill(true);
            const DigitMatch match = match_digit(
                normalized, allowed, scale.digit_accept,
                video_scale ? 0.0 : kNumberDigitMargin);
            token.digits.push_back(match.accepted ? match.digit : -1);
            if (!match.accepted) {
                all_read = false;
                token.min_score = 0.0;
                continue;
            }
            token.min_score = std::min(token.min_score, static_cast<double>(match.score));
            text.push_back(static_cast<char>('0' + match.digit));
        }
        if (all_read && !text.empty() && !(text.size() > 1 && text.front() == '0')) {
            token.value = std::stoi(text);
        }
    }
    return tokens;
}

std::optional<int> anchor_box(const std::vector<common::Rect>& boxes, double center_x, double deg,
                              double tol_deg) {
    int best_index = -1;
    double best_distance = 0.0;
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        const double distance = std::abs(center_x - boxes[index].x);
        if (best_index < 0 || distance < best_distance) {
            best_index = static_cast<int>(index);
            best_distance = distance;
        }
    }
    if (best_index < 0 || best_distance > tol_deg * deg) {
        return std::nullopt;
    }
    return best_index;
}

// 多小节休止格：五线带内有一条连续粗横条（覆盖率/连续长度/厚度三闸）。
bool has_multirest_bar(const Gray& gray, double cut, const SystemCore& system,
                       const common::Rect& box, bool video_scale) {
    if (system.staff_lines.size() < 2 || system.deg <= 0.0) {
        return false;
    }
    const double deg = system.deg;
    const int top = static_cast<int>(std::lround(system.staff_lines.front()));
    const int bottom = static_cast<int>(std::lround(system.staff_lines.back()));
    const int x0 = static_cast<int>(std::lround(box.x + 0.25 * deg));
    const int x1 = static_cast<int>(std::lround(box.x1() - 0.25 * deg));
    if (x1 - x0 < 4 || bottom - top < 4) {
        return false;
    }
    const int width = x1 - x0;
    int run_start = -1;
    int run_rows = 0;
    bool light = true;
    for (int y = top; y <= bottom; ++y) {
        if (y < 0 || y >= gray.height) {
            continue;
        }
        bool on_line = false;
        for (const float line : system.staff_lines) {
            if (std::abs(y - static_cast<int>(std::lround(line))) <= kBarRowPadPx) {
                on_line = true;
                break;
            }
        }
        bool bar_row = false;
        if (!on_line) {
            int dark = 0;
            int longest = 0;
            int current = 0;
            for (int x = x0; x < x1; ++x) {
                if (static_cast<double>(gray.at(x, y)) < cut) {
                    ++dark;
                    ++current;
                    longest = std::max(longest, current);
                } else {
                    current = 0;
                }
            }
            const double coverage = static_cast<double>(dark) / width;
            const double run_ratio = static_cast<double>(longest) / width;
            const double min_coverage = video_scale ? kVideoBarMinCoverage : kBarMinCoverage;
            const double min_run = video_scale ? kVideoBarMinRunRatio : kBarMinRunRatio;
            bar_row = coverage >= min_coverage && run_ratio >= min_run;
        }
        if (bar_row) {
            if (light) {
                light = false;
                run_start = y;
                run_rows = 0;
            }
            ++run_rows;
        } else if (!light) {
            light = true;
            const double thickness_deg = static_cast<double>(run_rows) / deg;
            const double min_thickness =
                video_scale ? kVideoBarMinThicknessDeg : kBarMinThicknessDeg;
            if (run_rows >= 2 && thickness_deg >= min_thickness) {
                return true;
            }
        }
    }
    if (!light) {
        const double thickness_deg = static_cast<double>(run_rows) / deg;
        const double min_thickness = video_scale ? kVideoBarMinThicknessDeg : kBarMinThicknessDeg;
        if (run_rows >= 2 && thickness_deg >= min_thickness) {
            return true;
        }
    }
    (void)run_start;
    return false;
}

struct CountReading {
    int count{0};
    float score{0.0f};
    bool shape_seen{false};
    std::vector<common::Rect> candidate_rects;
};

// 单个计数大字字形的读数：先按孔洞数（旧模板或实测软模板）收窄候选，再用「旧细模板
// 二值变体 + 实测粗体软模板」取最高分。
DigitMatch match_count_glyph(const Glyph& glyph, bool video_scale) {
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
                             std::abs(template_centroid - centroid) <= kCountHoleCentroidTol;
        }
        const CountSoftTemplate* soft = find_count_soft_template(digit, video_scale);
        if (soft != nullptr) {
        }
        bool soft_compatible = false;
        if (soft != nullptr && soft->holes == holes) {
            soft_compatible = centroid < 0.0f ||
                              (soft->hole_centroid >= 0.0f &&
                               std::abs(soft->hole_centroid - centroid) <= kCountHoleCentroidTol);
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
                     match.score >= kCountDigitAccept;
    return match;
}

CountReading read_count_digit(const Gray& gray, double cut, const SystemCore& system,
                              const common::Rect& box, bool video_scale) {
    CountReading reading;
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const int y0 = static_cast<int>(std::lround(staff_top - kCountBandUpDeg * deg));
    const int y1 = static_cast<int>(std::lround(staff_top - kCountBandBottomDeg * deg));
    // V：用更严的分段阈值把浅色播放头/高亮边当"无证据"（见 kVideoCountCutRatio）。
    const double segment_cut = video_scale ? cut * kVideoCountCutRatio : cut;
    std::vector<Glyph> glyphs =
        component_glyphs(gray, segment_cut, y0, y1, box.x, box.x1(), system.staff_lines);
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
        if (height_deg < kCountDigitMinHDeg || height_deg > kCountDigitMaxHDeg) {
            continue;
        }
        if (aspect < kCountDigitMinAspect || aspect > kCountDigitMaxAspect) {
            continue;
        }
        // 底边贴搜索带下边=字形连着谱线（高音/符干/加线），不是孤立计数大字。
        if (glyph.rect.y + glyph.rect.height >= band_bottom - kCountBottomClearPx) {
            continue;
        }
        CountGlyph item;
        item.glyph = &glyph;
        item.match = match_count_glyph(glyph, video_scale);
        if (item.match.digit >= 0) {
            reading.shape_seen = true;
            reading.candidate_rects.push_back(glyph.rect);
        }
        marked.push_back(item);
    }
    // 两位计数（如 16/12）按底边/字高一致合并；P 页计数都是单字，不受影响。
    const double merge_gap_deg = video_scale ? kVideoCountMergeGapDeg : kCountMergeGapDeg;
    const double merge_dy_deg = video_scale ? kVideoCountMergeDyDeg : kCountMergeDyDeg;
    const double merge_dh_ratio =
        video_scale ? kVideoCountMergeDhRatio : kCountMergeDhRatio;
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
        if (static_cast<int>(token.size()) > kCountMaxDigits) {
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
    if (best_value > 0 && best_score >= static_cast<float>(kCountDigitAccept)) {
        reading.count = best_value;
        reading.score = best_score;
    }
    return reading;
}

std::string describe_box_reason(const Token& token, const NumberScale& scale) {
    if (token.gap_deg < scale.band_min_gap_deg || token.gap_deg > kNumberBandMaxGapDeg) {
        return "number_off_staff";
    }
    if (!token.size_ok) {
        return "number_size_out_of_band";
    }
    if (token.value <= 0) {
        return "number_unreadable";
    }
    return std::string();
}

struct SystemAnalysis {
    PrintedChain chain;
    std::vector<PrintedGlyphEvidence> evidence;
};

SystemAnalysis analyze_system(const Gray& gray, const SystemCore& system,
                              const std::vector<common::Rect>& boxes, double cut,
                              bool video_scale) {
    SystemAnalysis analysis;
    PrintedChain& chain = analysis.chain;
    chain.boxes.resize(boxes.size());
    if (gray.empty() || boxes.empty() || system.staff_lines.empty() || system.deg <= 0.0) {
        return analysis;
    }
    const NumberScale scale = number_scale(video_scale);
    const double deg = system.deg;
    const std::vector<Token> tokens = number_tokens(gray, cut, system, boxes, video_scale);

    // ① 小节线锚定：号中心落在某条切分线 ±tol deg 内。先按锚点分配，剩下的候选留给首格。
    std::vector<std::vector<const Token*>> anchored(boxes.size());
    std::vector<const Token*> leftovers;
    for (const Token& token : tokens) {
        const std::optional<int> index =
            anchor_box(boxes, token.center_x, deg, scale.anchor_tol_deg);
        if (index) {
            anchored[static_cast<std::size_t>(*index)].push_back(&token);
        } else {
            leftovers.push_back(&token);
        }
    }
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        const Token* chosen = nullptr;
        const Token* fallback = nullptr;
        for (const Token* token : anchored[box_index]) {
            if (!fallback || token->min_score > fallback->min_score) {
                fallback = token;
            }
            if (token->gap_deg < scale.band_min_gap_deg ||
                token->gap_deg > kNumberBandMaxGapDeg || !token->size_ok ||
                token->value <= 0) {
                continue;
            }
            if (!chosen || token->min_score > chosen->min_score) {
                chosen = token;
            }
        }
        BoxPrinted& printed = chain.boxes[box_index];
        if (chosen) {
            printed.printed = chosen->value;
            printed.confidence = static_cast<float>(chosen->min_score);
        } else if (fallback) {
            printed.reason = describe_box_reason(*fallback, scale);
        }
    }

    // ② 首格：号印在 header 右缘而非小节线上（SystemCore 无 header 右缘证据），
    // 用"该格内最可信的合法号"作弱锚定；无法区分时保持 0（不硬猜）。
    if (!chain.boxes.empty() && chain.boxes.front().printed == 0) {
        const double cell_end =
            boxes.size() > 1 ? static_cast<double>(boxes[1].x)
                             : static_cast<double>(boxes[0].x1());
        const Token* chosen = nullptr;
        for (const Token* token : leftovers) {
            if (token->center_x < boxes[0].x + kNumberFirstCellInsetDeg * deg ||
                token->center_x >= cell_end) {
                continue;
            }
            if (token->gap_deg < scale.band_min_gap_deg ||
                token->gap_deg > kNumberBandMaxGapDeg || !token->size_ok ||
                token->value <= 0) {
                continue;
            }
            if (!chosen || token->min_score > chosen->min_score) {
                chosen = token;
            }
        }
        if (chosen) {
            chain.boxes.front().printed = chosen->value;
            chain.boxes.front().confidence = static_cast<float>(chosen->min_score);
        }
    }

    // ③ 多小节休止计数大字：只有粗条证据成立时才读（普通音乐格上方的高音符干
    // 会形成同尺寸墨团，粗条闸与"底边不贴搜索带底边"闸共同排除）。
    std::vector<CountReading> count_readings(boxes.size());
    std::vector<bool> has_bar(boxes.size(), false);
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        has_bar[box_index] = has_multirest_bar(gray, cut, system, boxes[box_index], video_scale);
        if (!has_bar[box_index]) {
            continue;
        }
        count_readings[box_index] = read_count_digit(gray, cut, system, boxes[box_index],
                                                     video_scale);
        const CountReading& reading = count_readings[box_index];
        BoxPrinted& printed = chain.boxes[box_index];
        if (reading.count > 1) {
            printed.count_digit = reading.count;
            printed.confidence = std::max(printed.confidence, reading.score);
        } else if (reading.shape_seen && printed.reason.empty()) {
            printed.reason = "count_unreadable";
        }
    }

    // ④ 链校验：同系统内严格递增；孤立大跳变回退（号链断不级联丢整段）。
    std::vector<int> kept;
    for (std::size_t box_index = 0; box_index < chain.boxes.size(); ++box_index) {
        if (chain.boxes[box_index].printed <= 0) {
            continue;
        }
        if (!kept.empty() &&
            chain.boxes[box_index].printed <= chain.boxes[kept.back()].printed) {
            bool dropped_previous = false;
            if (kept.size() >= 2) {
                const int previous = chain.boxes[kept.back()].printed;
                const int before_previous = chain.boxes[kept[kept.size() - 2]].printed;
                if (previous > before_previous + 1 &&
                    chain.boxes[box_index].printed > before_previous) {
                    const int dropped = kept.back();
                    kept.pop_back();
                    chain.boxes[static_cast<std::size_t>(dropped)].printed = 0;
                    chain.boxes[static_cast<std::size_t>(dropped)].reason =
                        "number_chain_broken";
                    dropped_previous = true;
                }
            }
            if (!dropped_previous) {
                chain.boxes[box_index].printed = 0;
                chain.boxes[box_index].reason = "number_chain_broken";
                chain.warnings.push_back(
                    {"printed_chain_broken",
                     "printed measure number out of order at box " +
                         std::to_string(box_index) + " (page " +
                         std::to_string(system.page) + ")",
                     boxes[box_index]});
                continue;
            }
        }
        kept.push_back(static_cast<int>(box_index));
    }
    // ④b 计数字形 + 印刷号差对账（plan §5 S6）：只在有休止粗条证据时，用相邻格号差补全/纠正
    // 计数字形读数（V 视频里两位数常被播放头/高亮边破坏；号差是同格的独立证据）。
    for (std::size_t index = 1; index < kept.size(); ++index) {
        const int previous = kept[index - 1];
        const int current = kept[index];
        if (current != previous + 1 || !has_bar[static_cast<std::size_t>(previous)]) {
            continue;
        }
        const int delta = chain.boxes[static_cast<std::size_t>(current)].printed -
                          chain.boxes[static_cast<std::size_t>(previous)].printed;
        if (delta <= 1) {
            continue;
        }
        BoxPrinted& box_printed = chain.boxes[static_cast<std::size_t>(previous)];
        if (box_printed.count_digit == 0) {
            box_printed.count_digit = delta;
            box_printed.confidence = std::min(box_printed.confidence, 0.30f);
            box_printed.reason = "count_from_printed_delta";
        } else if (box_printed.count_digit != delta && delta >= 10 &&
                   box_printed.count_digit == delta % 10) {
            // 两位数丢前导位（如 16 读成 6）：号差是更可靠的独立证据。
            box_printed.count_digit = delta;
            box_printed.confidence = std::min(box_printed.confidence, 0.50f);
            if (box_printed.reason == "count_unreadable") {
                box_printed.reason.clear();
            }
        }
    }

    for (std::size_t index = 1; index < kept.size(); ++index) {
        const int previous = kept[index - 1];
        const int current = kept[index];
        const int delta = chain.boxes[static_cast<std::size_t>(current)].printed -
                          chain.boxes[static_cast<std::size_t>(previous)].printed;
        if (delta <= 1 || current != previous + 1) {
            continue;
        }
        const int count = chain.boxes[static_cast<std::size_t>(previous)].count_digit;
        if (count == 0) {
            // 号差 >1 但没有计数证据：可能是计数大字未读；保留号值，只记录原因。
            chain.boxes[static_cast<std::size_t>(previous)].reason =
                chain.boxes[static_cast<std::size_t>(previous)].reason.empty()
                    ? "number_chain_jump"
                    : chain.boxes[static_cast<std::size_t>(previous)].reason;
            chain.warnings.push_back(
                {"printed_jump_unexplained",
                 "printed number jump " + std::to_string(delta) + " at box " +
                     std::to_string(previous) + " without multirest count (page " +
                     std::to_string(system.page) + ")",
                 boxes[static_cast<std::size_t>(previous)]});
        } else if (count != delta) {
            chain.boxes[static_cast<std::size_t>(previous)].reason =
                "number_vs_count_mismatch";
            chain.warnings.push_back(
                {"printed_count_mismatch",
                 "multirest count " + std::to_string(count) + " != printed delta " +
                     std::to_string(delta) + " at box " + std::to_string(previous) +
                     " (page " + std::to_string(system.page) + ")",
                 boxes[static_cast<std::size_t>(previous)]});
        }
    }

    // ⑤ 诊断证据（不参与判定）。
    for (const Token& token : tokens) {
        for (const Glyph& glyph : token.glyphs) {
            PrintedGlyphEvidence evidence;
            evidence.rect = glyph.rect;
            evidence.gap_deg = static_cast<float>(token.gap_deg);
            evidence.count_candidate = false;
            const std::size_t position =
                static_cast<std::size_t>(&glyph - token.glyphs.data());
            evidence.digit = position < token.digits.size() ? token.digits[position] : -1;
            evidence.score = static_cast<float>(token.min_score);
            evidence.accepted =
                token.gap_deg >= scale.band_min_gap_deg &&
                token.gap_deg <= kNumberBandMaxGapDeg && token.size_ok && token.value > 0;
            const std::optional<int> anchor =
                anchor_box(boxes, token.center_x, deg, scale.anchor_tol_deg);
            if (!anchor) {
                const double cell_end = boxes.size() > 1 ? boxes[1].x : boxes[0].x1();
                evidence.accepted = evidence.accepted && token.center_x >= boxes[0].x &&
                                    token.center_x < cell_end;
            }
            analysis.evidence.push_back(evidence);
        }
    }
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        const CountReading& reading = count_readings[box_index];
        for (const common::Rect& rect : reading.candidate_rects) {
            PrintedGlyphEvidence evidence;
            evidence.rect = rect;
            evidence.digit = reading.count > 0 ? reading.count : -1;
            evidence.score = reading.score;
            evidence.gap_deg = 0.0f;
            evidence.count_candidate = true;
            evidence.accepted = reading.count > 1;
            analysis.evidence.push_back(evidence);
        }
    }
    return analysis;
}

}  // namespace

std::array<uint8_t, kCanvasPixels> text_digit_bitmap(int digit) { return digit_bitmap(digit); }

PrintedChain detect_printed_chain(const Gray& gray, const SystemCore& system,
                                  const std::vector<common::Rect>& boxes, double cut,
                                  bool video_scale) {
    return analyze_system(gray, system, boxes, cut, video_scale).chain;
}

std::vector<PrintedGlyphEvidence> printed_glyph_evidence(
    const Gray& gray, const SystemCore& system, const std::vector<common::Rect>& boxes,
    double cut, bool video_scale) {
    return analyze_system(gray, system, boxes, cut, video_scale).evidence;
}

}  // namespace aiaomr::skeleton::detail
