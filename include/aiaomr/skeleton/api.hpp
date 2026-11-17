#pragma once

// skeleton 层公共 API（M2）：读全局结构、切系统/小节、产出可交付给 measure 的小节裁片。
// 本层只读件裁图与结构信息，不读音符；判不准返回 warning/空值，不猜。

#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace aiaomr::skeleton {

using common::Result;

enum class Clef { kBass, kTreble, kUnknown };

struct TimeSignature {
    int measure{0};   // 显示格/小节号，1 起
    int beats{0};
    int beat_type{0};
};

struct KeySignature {
    int measure{0};
    int fifths{0};    // -7..7
    bool major{true};
};

struct ClefChange {
    int measure{0};
    Clef clef{Clef::kUnknown};
};

enum class BarlineKind {
    kSingle,
    kDouble,
    kFinal,
    kRepeatStart,
    kRepeatEnd,
    kRepeatBoth,
};

struct BarlineMark {
    int measure{0};
    BarlineKind kind{BarlineKind::kSingle};
};

// 反复次数 xN；times=0 表示看到了记号但次数不可读。
struct RepeatMark {
    int measure{0};
    int times{0};
};

// volta/ending：from..to 为显示格范围，pass=1/2/...；0=不可读。
struct EndingMark {
    int from_measure{0};
    int to_measure{0};
    int pass{0};
};

enum class NavigationKind { kSegno, kCoda, kFine, kDc, kDs, kToCoda };

struct NavigationMark {
    int measure{0};
    NavigationKind kind{NavigationKind::kSegno};
};

struct MultiRestMark {
    // 注意语义与 BarlineMark.measure 不同：有多小节计数时这里存**印刷小节号**
    // （首个小节，如 1/14/30）；印刷号不可读时退回显示格 index。M4 展开以
    // MeasureCrop.multi_rest_count 为准，本表只作结构记录/报告。
    int first_measure{0};
    int count{1};           // 该格代表的小节数
};

struct SystemLayout {
    int index{0};            // 全曲 1 起
    int page{0};             // PurifiedSet page index（0 起）
    common::Rect band;       // 页面坐标：系统上下界
    float deg{0.0f};         // 谱线间距（页面像素）
    std::vector<float> staff_lines;   // 五线 y（页面坐标，自上而下）
    std::vector<float> tab_lines;     // TAB 各弦 y（页面坐标，自上而下）
};

struct ScoreMeta {
    int string_count{0};
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<ClefChange> clef_changes;
    std::vector<TimeSignature> time_signatures;   // 初始 + 换拍
    std::vector<KeySignature> key_changes;
    std::vector<BarlineMark> barlines;
    std::vector<RepeatMark> repeat_counts;
    std::vector<EndingMark> endings;
    std::vector<NavigationMark> navigations;
    std::vector<MultiRestMark> multi_rests;
    std::vector<SystemLayout> systems;
};

struct MeasureCrop {
    int index{0};             // 显示格序号，1 起、跨页连续
    int printed{0};           // 印刷小节号；0=不可读/无
    int page{0};
    int system{0};            // ScoreMeta.systems 的 index
    common::Rect box;         // 页面坐标的网格框
    common::Image image;      // 交给 M3 的裁片（首格已裁掉谱号/拍号区）
    float deg{0.0f};
    std::vector<float> staff_lines;  // 相对 image 左上角的 y
    std::vector<float> tab_lines;
    int multi_rest_count{1};  // >1：该显示格代表 N 个实际小节；M4 展开
    bool header_clipped{false};
};

struct SkeletonWarning {
    std::string code;
    std::string message;
    std::optional<common::Rect> where;
};

struct SkeletonResult {
    ScoreMeta meta;
    std::vector<MeasureCrop> measures;
    std::vector<SkeletonWarning> warnings;
};

struct SkeletonOptions {
    bool enable_ai_review{false};   // M2 恒 false；AI 审核不在 skeleton 内执行
    bool video_scale{false};        // V 类视频截图尺度（deg 更小、字形相对更大）；CLI 按 class 设置
    int max_pages{64};
    int max_measures{4096};
};

// 输入由调用方持有，输出按值返回；同一输入重复运行结果确定。
Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options);

// 测试/人工审核导出：skeleton.json + measure_XXX.crop.png；不输出整页 before/after。
common::Json to_json(const SkeletonResult& result);
void dump(const SkeletonResult& result, const common::DumpOptions& options);

// 人工审核导出（S7）：page_XXX.systems.png / page_XXX.measures.png / systems_contact.png /
// measures_contact.png / annotations.skeleton.json；平铺写进 options.dir，不建 stage 子目录。
void review_dump(const purify::PurifiedSet& set, const SkeletonResult& result,
                 const common::DumpOptions& options);

}  // namespace aiaomr::skeleton
