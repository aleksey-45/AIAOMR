#pragma once

// skeleton 内部系统 header 与签名（S4b）：谱号/调号/拍号的逐行检测结果、header 切线、
// 逐小节拍号传播与系统内换调/换谱号/换拍号的签名字形。
// 依赖 system_detect.hpp（SystemCore/Gray）与 skeleton public 结果类型；不依赖印刷号/结构记号。
// 坐标均为 purified page 坐标；不跨层暴露。

#include <span>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "system_detect.hpp"

namespace aiaomr::skeleton::detail {

// 单行 header：谱号+调号属于该 staff 行自身（多行系统各行可以不对齐），拍号单独识别。
struct RowHeader {
    RowKind kind{RowKind::kStaff};
    int row_index{0}; // SystemCore::rows 下标
    Clef clef{Clef::kUnknown};
    bool clef_explicit{false};
    int key_fifths{0}; // -7..7；key_explicit=false 时无意义
    bool key_major{true};
    bool key_explicit{false};
    int clef_key_right{0}; // 该行谱号+调号右缘 x（页面坐标）；0=未定位
    int beats{0};          // 0=未检出
    int beat_type{0};
    bool time_explicit{false};
    int time_right{0};          // 该行拍号右缘 x；0=未定位
    int header_right{0};        // 该行建议 header 切线（页面坐标）
    int header_string_right{0}; // 左侧 header 字形串右缘（页坐标，含 end_pad；0=未定位）
                                // 角色识别（谱号/调号/拍号）失败时用它兜住调号/拍号字形
    // 字形外接框（页面坐标；空=未检出）。review 按真实框画签名，不再按三等分猜位置。
    common::Rect clef_box;
    common::Rect key_box;
    common::Rect time_box;
};

struct SystemHeader {
    // 检测真相：逐 staff 行结果，自上而下；聚合查询用下面的方法，不再复制首行字段。
    std::vector<RowHeader> rows;
    std::vector<SkeletonWarning> warnings;

    // 首个 staff 行 header；没有行时返回全默认 RowHeader。
    const RowHeader& first_staff_row() const;
    // 各 staff 行建议 header 切线的最大值（页面坐标）；0=未定位。
    int max_header_right() const;
};

inline const RowHeader& SystemHeader::first_staff_row() const {
    static const RowHeader kEmpty{};
    return rows.empty() ? kEmpty : rows.front();
}

inline int SystemHeader::max_header_right() const {
    int right = 0;
    for (const RowHeader& row : rows) {
        if (row.header_right > right) {
            right = row.header_right;
        }
    }
    return right;
}

// V 视频尺度：拍号区域右缘（header 搜索窗内，竖向穿过多条线间空隙的宽墨列）。
int detect_timesig_region_right(const Gray& gray, double cut, int clef_x, double staff_top,
                                double staff_bottom, const std::vector<float>& staff_lines,
                                double window_px, double deg);

SystemHeader detect_system_header(const Gray& gray, const SystemCore& system, double cut,
                                  const SkeletonThresholds& thresholds = {});

// 系统 header 结果 + 该系统首格显示格号；逐小节拍号传播的输入。
struct HeaderRef {
    int measure{0};
    SystemHeader header;
};

// 逐小节传播拍号：header（系统首格）> 变更事件（同格最高置信）> 继承上一格。
// 写 measures[].time 并重建 meta.time_signatures；courtesy 事件只作提示（header 优先）。
void propagate_time_signatures(SkeletonResult& result, const std::vector<HeaderRef>& headers);

// 系统内拍号变更检测：每个 staff 行、每个小节起点窗口 + 系统末 courtesy 窗口。
// first_measure = 该系统第一个 box 的显示格号（1 起）。只产出事件，不改 meta.time_signatures。
std::vector<TimeSigEvent> detect_time_signature_events(
    const Gray& gray, const SystemCore& system, const std::vector<common::Rect>& boxes,
    int first_measure, double cut, const SkeletonThresholds& thresholds = {},
    std::vector<SkeletonWarning>* warnings = nullptr, const SystemHeader* header = nullptr);

// --- 签名字形（调/谱/拍号）：header 与系统内每个小节左缘的位置 ---

// header 检测结果 → 签名字形；measure 字段由 api 层回填。
std::vector<SignatureGlyph> header_signature_glyphs(const SystemHeader& header);

// 逐小节左缘签名检测（系统内换调/换谱号/换拍号）：返回与 boxes 等长的分组。
// 只认严格几何 + 读数闸都过的字形；判不准不出字形（宁可不裁也不切内容）。
std::vector<std::vector<SignatureGlyph>>
detect_measure_signature_glyphs(const Gray& gray, const SystemCore& system,
                                const std::vector<common::Rect>& boxes, double cut,
                                const SkeletonThresholds& thresholds = {});

// 用系统内显式读到的换调/换谱号补 meta.clef_changes/key_changes（header 已由 finalize 处理）。
void apply_signature_meta_changes(SkeletonResult& result,
                                  std::span<const SignatureGlyph> measure_glyphs);

} // namespace aiaomr::skeleton::detail
