#pragma once

// measure 层公共 API（M3-TAB）：机械读 TAB 谱（弦号/品位/连音/闷音/列顺序）。
//
// 范围：
// - 本层**只做 TAB 读谱**，不输出时值/Beat/小节自洽；节奏层将另行重新设计，不在此层。
// - 输入只消费小节级信息：crop.image / crop.tab_lines / crop.deg / crop.index +
//   MeasureContext。crop.staff_lines 不再使用；crop.box / crop.page / crop.system /
//   crop.printed / crop.multi_rest_count / crop.header_clipped 等页面/全局字段一律不读
//   （由 tools/check_layers.py 与 src/measure/tests/api/layer_contract_test.cpp 强制）。
// - 输出按"列"组织：TabColumn 是同一 x 位置上的所有 TAB 数字；同列多音 = 和弦。
//   本层不推断列与五线谱事件的对齐，也不推断音符时值。
//
// 归一化口径（与 tab_digits.cpp / tab_glyphs.cpp 的注释一一对应）：
// - 坐标：所有几何长度阈值以 TAB 弦距 tab_spacing 为单位（相邻 TAB 弦线中位间距，裁片像素），
//   不用 px、也不用五线谱 deg；x_ratio = 列中心 x / 裁片宽（0..1，列中心 = 该列各数字块
//   外接框中心 x 的算术平均）。
// - 字形归一：块 bbox 内二值 mask（裁片墨/纸中点阈值切分，1=墨）→ 保持长宽比 area-average
//   缩放到 16x24 画布（letterbox，非字形区域 padding 0）→ 居中 → 对整张 16x24 做 5 抽头
//   高斯 σ≈0.8（左右/上下可分离，边缘复制）→ L2 归一 → 与模板做 cosine；accept_min /
//   margin_min 双闸（第一名模板分下限 + 第一名与第二名分差下限）。
// - 模板数据格式：16x24 行优先。旧印刷号二值模板：每 8 像素打包 1 字节、高位在前
//   （96 字节/数字，hex 字面量在 internal/tab_glyph_templates.cpp）；P 实测软模板：每像素
//   2 个 hex 字符、6bit 量化 0x00–0x3f（768 字符/张，每数字最多 3 个 k-means 变体）。
//   旧模板在分类器构造时额外生成膨胀 1/2 次的两个变体（旧 hex 模板本身来自旧项目、
//   曾做 dilate×2，这里保留原图与 1/2 次膨胀共 3 个粗细变体以兼容粗印刷体）。

#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure {

using common::Result;

// 一个 TAB 音：string 1 = 最低音弦（GP5 编号，1..strings）；fret 0..99。
// tied = 被括号 `(n)` 夹住（连音/幽灵音记号，不重新弹）；mute = 闷音 x。
struct TabNote {
    int string{0};
    int fret{0};
    bool tied{false};
    bool mute{false};  // 闷音 X（M3b：SVG x.svg 模板识别，fret=0，不参与音高）
};

// 同一 x 位置的一组 TAB 数字（和弦/单音）；x_ratio 见文件头归一化口径。
struct TabColumn {
    float x_ratio{0.0f};
    std::vector<TabNote> notes;
    double confidence{0.0};  // 列内各数字块模板分的最小值（0..1）
};

// 可解释性证据：检测到的数字块/括号/原因码原始框，供 dump/review 复核，不参与评分。
struct Evidence {
    std::string kind;      // tab_digit / tab_tie / 原因码（如 glyph_unreadable）
    common::Rect box;      // 裁片像素坐标
    double confidence{0.0};
    std::string label;     // 可直接画在图上的短标签（"s=2 f=5" / "abstain reason"）
};

// 弃权原因：判不准时给原因码，不补音、不猜品位（不是错误）。
struct Abstain {
    std::string reason;
};

// 本层 warning（不依赖 skeleton 类型）：降级/无把握记录，不阻断。
struct Warning {
    std::string code;
    std::string message;
    std::optional<common::Rect> where;
};

// 单个显示格的 TAB 读取结果。
// columns 为空 + abstain 无值 = 可扫但本格没有数字（休止/多小节格，正常情况，不算弃权）。
struct MeasureData {
    int index{0};  // 显示格 index（跨页连续，1 起）
    std::vector<TabColumn> columns;
    std::vector<Evidence> evidence;
    std::optional<Abstain> abstain;
    std::vector<Warning> warnings;
};

// 逐格读取上下文：由 CLI 从 skeleton meta 构造。
struct MeasureContext {
    int strings{0};          // 弦数（= skeleton meta.string_count）
    bool video_scale{false}; // V 类视频尺度标记（留给阈值分支；M3-TAB 默认同一套阈值）
};

// 算法阈值：configs/measure.toml 的键与字段一一映射；单位注释里的“弦距”= TAB tab_spacing。
struct MeasureThresholds {
    // tab_digits.cpp：TAB 数字块扫描与弦号分配。
    struct TabDigits {
        double band_pad_deg{0.5};          // tab_lines 带上下各放宽（弦距）
        double block_width_min_deg{0.15};  // 数字块宽带下限（弦距）
        double block_width_max_deg{0.80};  // 数字块宽带上限（弦距）
        double block_height_min_deg{0.45}; // 数字块高带下限（弦距）
        double block_height_max_deg{1.00}; // 数字块高带上限（弦距）
        double block_min_area_deg2{0.03};  // 数字块面积下限（弦距^2）
        double glyph_gap_deg{0.35};        // 同块多字形合并的最大间隙（弦距）
        int max_glyphs{2};                 // 一个数字块最多字形数（两位品味数）
        double string_center_max_deg{0.5}; // 块中心离最近弦线超过该值不判弦号（弦距）
        double slide_height_ratio{0.82};   // 滑弦斜线剔除：高 < 同弦中位高 x 该比例
        double slide_width_ratio{0.90};    // 滑弦斜线剔除：宽 < 同弦中位宽 x 该比例
        bool operator==(const TabDigits&) const = default;
    } tab_digits;

    // tab_glyphs.cpp：0-9 模板分类双闸；归一化画布 16x24（见文件头口径）。
    struct Glyphs {
        int template_width{16};   // 归一化模板宽（px）
        int template_height{24};  // 归一化模板高（px）
        double accept_min{0.75};  // 模板分下限（0..1）
        double margin_min{0.02};  // 第一名与第二名分差下限（0..1；沿用旧 v0 口径 0.02）
        bool operator==(const Glyphs&) const = default;
    } glyphs;

    // columns（装配）：同列判定与列内去重。
    struct Columns {
        double chord_gap_deg{0.5};  // 相邻数字块中心 x 差 <= 该值（弦距）视为同一列/和弦
        bool operator==(const Columns&) const = default;
    } columns;

    // video_scale（V 视频截图）：覆盖 P 口径的字号带/括号带（单位 TAB 弦距；实测来源见 tab_digits.cpp）。
    // 只有 MeasureContext.video_scale=true 时才使用；P/S 保持上面的默认值。
    struct VideoScale {
        double block_width_min_deg{0.25};   // V 数字宽下限（P 下界 0.15；同时剔除播放头细碎残片）
        double block_height_min_deg{0.68};  // V 数字高下限（P 下界 0.45）
        double paren_min_height_deg{0.80};  // V 括号高下限（须低于 yuai/stay 的 0.90）
        double paren_max_width_deg{0.32};   // V 括号宽上限（V 数字 "1" 宽约 0.35，仍排除）
        double paren_max_height_deg{1.45};  // V 括号高上限
        bool operator==(const VideoScale&) const = default;
    } video_scale;

    bool operator==(const MeasureThresholds&) const = default;
};

struct ReadOptions {
    bool enable_ai_review{false};  // M3 恒 false；为 true 时 read_measure 加 warning，不调 AI
    MeasureThresholds thresholds;
};

// 从合并后的 config JSON 读取 [measure] 段（缺键/坏类型回退默认值；未知键忽略）。
// 与 configs/measure.toml 的键一一对应。
Result<ReadOptions> load_options(const common::Json& config);

// 读一个显示格的 TAB。输入非法（空图/deg<=0/上下文非法/tab_lines 非法）-> E_MEASURE_FAILED；
// tab_lines 弦数与 context.strings 不匹配 -> abstain；整格不可扫 -> abstain（带原因码）；
// 单个数字块判不准只进 evidence（原因码），不猜品位。
//
// 层间输入契约（重要）：read_measure 只允许消费小节级信息——
//   crop.image（小节裁片段）、crop.tab_lines（相对裁片左上角）、crop.deg、crop.index；
//   crop.staff_lines 不再使用（节奏层移出本层）。不得读取 crop.box / crop.page /
//   crop.system / crop.printed / crop.multi_rest_count / crop.header_clipped。
Result<MeasureData> read_measure(const skeleton::MeasureCrop& crop,
                                 const MeasureContext& context,
                                 const ReadOptions& options);

// 导出用的单格输入：只含小节图与相对弦位（与 read_measure 契约一致，不含页面坐标）。
struct MeasureFrame {
    int index{0};
    common::Image image;              // 小节裁片（已裁 header）
    std::vector<float> tab_lines;     // 相对裁片左上角，overlay 画列中心线用
    int printed{0};                   // 印刷小节号（0=不可读/无），contact 标题用
    int multi_rest_count{1};          // >1：该格代表 N 个实际小节
    bool header_clipped{false};       // 裁片是否裁掉了系统 header 区
};

// 整曲结果容器：CLI 聚合逐格 read_measure；dump/review 共用。
// frames 为逐格小节图+弦位（与 measures 同 index），dump/review 只读它，不接触 skeleton。
struct MeasureResult {
    std::vector<MeasureData> measures;
    std::vector<MeasureFrame> frames;
};

// 序列化：measure.json 带 schema_version=1；字段稳定、可排序、同输入两跑逐字节一致。
// 单格版只返回该格对象（无 schema_version），供测试/嵌套使用。
common::Json to_json(const MeasureData& data);
common::Json to_json(const MeasureResult& result);

// 中间导出：<dir>/measure.json + <dir>/measure_XXX.overlay.png。
// overlay 画数字块框 + 证据 label + 列中心线；文件必须可 decode 且可复现。
void dump(const MeasureResult& result, const common::DumpOptions& options);

// 人工审核导出（平铺）：overlay 图 + annotations.measure.json（证据/弃权记录；
// 颜色与 kind 见 docs/spec/manual_review_spec.md §1.5/§5）。
void review_dump(const MeasureResult& result, const common::DumpOptions& options);

}  // namespace aiaomr::measure
