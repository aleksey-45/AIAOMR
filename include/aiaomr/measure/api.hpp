#pragma once

// measure 层公共 API（M3）：机械读 TAB 小节。
// M3a 只冻结契约与兜底：合法裁片返回 Abstain{not_implemented}，不造假 beats；
// 数字/节奏检测在 M3b–M3e 落地。输入由调用方持有，输出按值返回；同一输入重复运行结果确定。

#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure {

using common::Result;

// 一个音：tick 从 0 起、单位 tick；duration_ticks 为实际时长；
// string 1 = 最低音弦（GP5 编号）；同 onset 同弦只应有一个音。
struct Note {
    int tick{0};
    int duration_ticks{0};
    int string{0};
    int fret{0};
    bool tie_in{false};
    bool tie_out{false};
};

// 一个拍点：同 onset 多 Note = 和弦；rest=true 时 notes 必须为空。
struct Beat {
    int tick{0};
    int duration_ticks{0};
    bool rest{false};
    std::vector<Note> notes;
};

// 可解释性证据：检测到的字形/符头等原始框，供 dump/review 复核，不参与评分。
struct Evidence {
    std::string kind;      // tab_digit / tab_tie / 原因码
    common::Rect box;      // 裁片像素坐标
    double confidence{0.0};
    std::string label;     // 可直接画在图上的短标签（"s=2 f=5" / "abstain reason"）
};

// 弃权原因：判不准时给原因码，不补音、不猜时值（不是错误）。
struct Abstain {
    std::string reason;
};

// 本层 warning（不依赖 skeleton 类型）：降级/无把握记录，不阻断。
struct Warning {
    std::string code;
    std::string message;
    std::optional<common::Rect> where;
};

// 单格读取结果；beats 为空 + abstain 有值 = 本格弃权。
struct MeasureData {
    int index{0};           // 显示格 index（跨页连续，1 起）
    int expanded_index{0};  // 展开后小节序号；M3 与 index 相同，multi_rest 由 M4 展开
    std::vector<Beat> beats;
    std::vector<Evidence> evidence;
    std::optional<Abstain> abstain;
    std::vector<Warning> warnings;
};

// 导出/复核用的单格输入：只含小节图与相对附加信息（与 read_measure 契约一致）。
// measure 层不接收整页图、页面坐标或全局结构（skeleton::SkeletonResult）。
struct MeasureFrame {
    int index{0};
    common::Image image;  // 小节裁片（已裁 header）；导出只需底图与编号
};

// 逐格读取上下文：由 CLI 从 skeleton meta 构造。M3 只支持 x/4 拍；
// 非法上下文（strings/ticks_per_beat/beats_per_measure <= 0）返回 E_MEASURE_FAILED。
struct MeasureContext {
    int strings{0};            // 弦数（= skeleton meta.string_count）
    int ticks_per_beat{0};     // 每四分音符 tick（GP5 标准 480）
    int beats_per_measure{0};  // 每小节拍数（4/4 -> 4）
    bool video_scale{false};   // V 类视频尺度：阈值按 deg 归一化
    // 谱线间距 deg 不属于 context：它已经是裁片附加信息（skeleton::MeasureCrop.deg）。
};

// 算法阈值：分组对应计划 §5 的模块，configs/measure.toml 的键与字段一一映射。
// 默认值 = 计划 §4 给出的口径；M3b–M3e 的检测模块从 ReadOptions.thresholds 读取。
// 单位约定：deg = 谱线间距（裁片像素）；px = 裁片像素；ratio = 无量纲。
struct MeasureThresholds {
    // tab_digits.cpp（计划 §4.1）：TAB 数字块扫描与弦号分配。
    struct TabDigits {
        double band_pad_deg{0.5};          // tab_lines 带上下各放宽（deg）
        double block_width_min_deg{0.15};  // 数字块宽带下限（deg）
        double block_width_max_deg{0.80};  // 数字块宽带上限（deg）
        double block_height_min_deg{0.45}; // 数字块高带下限（deg）
        double block_height_max_deg{1.00}; // 数字块高带上限（deg）
        double block_min_area_deg2{0.03};  // 数字块面积下限（deg^2）
        double glyph_gap_deg{0.35};        // 同块多字形合并的最大间隙（deg）
        int max_glyphs{2};                 // 一个数字块最多字形数（两位品味数）
        double string_center_max_deg{0.5}; // 块中心离最近弦线超过该值不判弦号（deg）
        double slide_height_ratio{0.82};   // 滑弦斜线剔除：高 < 同弦中位高 x 该比例
        double slide_width_ratio{0.90};    // 滑弦斜线剔除：宽 < 同弦中位宽 x 该比例
        bool operator==(const TabDigits&) const = default;
    } tab_digits;

    // tab_glyphs.cpp（计划 §4.1）：0-9 模板分类双闸；归一化画布与旧版一致（16x24）。
    struct Glyphs {
        int template_width{16};   // 归一化模板宽（px）
        int template_height{24};  // 归一化模板高（px）
        double accept_min{0.75};  // 模板分下限（0..1）；沿用 M2 印刷号模板闸
        double margin_min{0.05};  // 第一名与第二名分差下限（0..1）；同上
        bool operator==(const Glyphs&) const = default;
    } glyphs;

    // rhythm.cpp（计划 §4.2）：五线谱带节奏几何。附点倍率是乐理常量，不进配置。
    struct Rhythm {
        double staff_band_pad_deg{0.5};  // staff_lines 带上下各放宽（deg）
        bool operator==(const Rhythm&) const = default;
    } rhythm;

    // align.cpp（计划 §4.3）：TAB 数字块 x 对齐五线谱事件。
    struct Align {
        double tolerance_deg{0.6};  // 块中心到事件 x 的最大容差（deg）
        bool operator==(const Align&) const = default;
    } align;

    // assemble.cpp（计划 §4.4）：逐拍装配与自洽校验。
    struct Assemble {
        int max_fret{24};  // 品位上限；越界的音 abstain（不猜）
        bool operator==(const Assemble&) const = default;
    } assemble;

    bool operator==(const MeasureThresholds&) const = default;
};

struct ReadOptions {
    bool enable_ai_review{false};  // M3 恒 false；为 true 时 read_measure 加 warning，不调 AI
    MeasureThresholds thresholds;
};

// 从合并后的 config JSON 读取 [measure] 段（缺键/坏类型回退默认值；未知键忽略）。
// 与 configs/measure.toml 的键一一对应，语义见 docs/plan/20261117measure_plan.md §4。
Result<ReadOptions> load_options(const common::Json& config);

// 读一个显示格。输入非法（空图/deg<=0/上下文非法/线位非法）-> E_MEASURE_FAILED；
// 判不准（弦数与 tab_lines 不匹配等）-> MeasureData.abstain，不造假 beats。
//
// 层间输入契约（重要）：read_measure 只允许消费小节级信息——
//   crop.image（小节裁片段，非整页/非带 mask 的图）、crop.staff_lines/tab_lines
//   （相对裁片左上角）、crop.deg、crop.index（报告用），以及 MeasureContext；
// 不得读取 crop.box / crop.page / crop.system / crop.printed / crop.multi_rest_count /
// crop.header_clipped —— 页面坐标与全局语义归 skeleton（结构）与 M4（多小节展开）。
// 该契约由 src/measure/tests/api/layer_contract_test.cpp（不可见字段不影响输出）
// 与 tools/check_layers.py（静态扫描）双重强制。
Result<MeasureData> read_measure(const skeleton::MeasureCrop& crop,
                                 const MeasureContext& context,
                                 const ReadOptions& options);

// 整曲结果容器：CLI 聚合逐格 read_measure；dump/review 共用。
// frames 为逐格小节图+相对线位（与 measures 同 index），dump/review 只读它，不接触 skeleton。
struct MeasureResult {
    std::vector<MeasureData> measures;
    std::vector<MeasureFrame> frames;
};

// 序列化：measure.json 带 schema_version=1；字段稳定、可排序、同输入两跑逐字节一致。
// 单格版只返回该格对象（无 schema_version），供测试/嵌套使用。
common::Json to_json(const MeasureData& data);
common::Json to_json(const MeasureResult& result);

// 中间导出：<dir>/measure.json + <dir>/measure_XXX.overlay.png。
// 只消费 MeasureResult（含 frames）；文件必须可 decode 且可复现。
void dump(const MeasureResult& result, const common::DumpOptions& options);

// 人工审核导出（平铺）：overlay 图 + annotations.measure.json（弃权/证据记录；
// 颜色与 kind 见 docs/spec/manual_review_spec.md §1.5/§5）。
void review_dump(const MeasureResult& result, const common::DumpOptions& options);

}  // namespace aiaomr::measure
