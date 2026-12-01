#pragma once

// skeleton 内部：检测用灰度、横线 run、五线/TAB 组、小节框、结构记号、印刷号、review 渲染。
// 坐标均为 purified page 坐标；不跨层暴露。

#include <array>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::skeleton::detail {

struct Gray {
    int width{0};
    int height{0};
    std::vector<uint8_t> pixels;
    bool empty() const {
        return width <= 0 || height <= 0 ||
               pixels.size() != static_cast<std::size_t>(width) * height;
    }
    uint8_t at(int x, int y) const {
        return pixels[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)];
    }
};

struct LineRun {
    float center{0.0f};
    int top{0};
    int bottom{0};
    int extent{0};
    int row() const { return static_cast<int>(center + 0.5f); }
};

Gray to_gray(const common::Image& image);
common::Image crop_image(const common::Image& image, const common::Rect& rect);
double adaptive_cut(const Gray& gray);
std::vector<LineRun> line_runs(const Gray& gray, double cut);
std::vector<int> ink_extents(const Gray& gray, double cut);


// 五线组与 TAB 组配对后的系统核心；白边/裁片在 api 层加。
struct SystemCore {
    int page{0};
    int top{0};
    int bottom{0};
    float deg{0.0f};
    std::vector<float> staff_lines;
    std::vector<float> tab_lines;
    std::vector<SystemRow> rows;   // 垂直结构，自上而下；staff 可多行
};

// thresholds 默认值 = 默认配置；生产路径由 api.cpp 从 SkeletonOptions 传入。
// 小节裁片左右边界装饰（小节线/反复圆点）宽度：从 edge_x 向 direction(+1=向右/-1=向左) 搜索
// max_trim_deg 内的墨迹；只有"装饰墨迹 + 明显空白间隔"才返回需裁掉的像素数（含 2px 线宽余量），
// 否则返回 0（内容紧贴边界，宁可不裁也不切内容）。
// crop/crop.cpp：小节裁片框（横向裁边界装饰、纵向外扩）与 header 裁除。
int safe_header_cut(const Gray& gray, int x, int x_min, int y0, int y1, double cut,
                    const std::vector<float>& line_ys, int max_back_px);
// TAB 谱号 "TAB"（竖排三字母）检测：返回 tab 行应左裁到的页面 x（0=未检出；用于系统首格裁片）。
int tab_clef_cut_x(const Gray& gray, double cut, const common::Rect& box,
                   const std::vector<float>& tab_lines);
common::Rect expand_box_to_ink(const Gray& gray, const common::Rect& box,
                               double max_extend_deg, float deg, int page_height, double cut,
                               int y_min, int y_max);
common::Rect expand_box_vertical(const common::Rect& box, double margin_deg, float deg,
                                 int page_height);
bool clip_header(std::vector<common::Rect>& boxes, int header_right, float deg);
int decoration_trim_px(const Gray& gray, double cut, const SystemCore& system, int edge_x,
                       int direction, double max_trim_deg);
std::vector<SystemCore> find_systems(const Gray& gray, int page_index,
                                     std::vector<SkeletonWarning>& warnings,
                                     const SkeletonThresholds& thresholds = {},
                                     const std::vector<RowKind>& layout_rows = {});

// 小节切分：只返回系统内的切分边界（不含 header 裁除/crop，那在 api 层做）。
std::vector<common::Rect> find_measure_boxes(const Gray& gray, const SystemCore& system,
                                             const common::Rect& content, double cut,
                                             std::vector<SkeletonWarning>& warnings,
                                             const SkeletonThresholds& thresholds = {});

// 行模式合并行兜底（api.cpp）：在 [gap_top,gap_bottom) 的横线 run 里找一条完整系统行
// （staff 5 连 + TAB 4–6 连）。允许线组窗口里混入 1–2 条杂线：页缝处残留的视频 UI 横条
// 会插进等距线组，把连续窗口版 find_systems 的 5 连窗口全部破坏、整条系统漏掉。
// 成功返回页面坐标的 SystemCore（rows=staff+tab），否则 nullopt。
std::optional<SystemCore> detect_spurious_tolerant_row(const Gray& gray,
                                                       const std::vector<LineRun>& runs,
                                                       int page_index, int gap_top,
                                                       int gap_bottom, double cut,
                                                       const SkeletonThresholds& thresholds);

// --- S3 结构记号（每个系统的局部 box 索引 0 起；全局编号映射在 api 层） ---

struct BarlineHit {
    int box{0};
    BarlineKind kind{BarlineKind::kSingle};
    // true=记号在本格左缘（反复段起始 |:，含被 measure_split 当装饰丢掉的系统首 |:），
    // false=本格右缘。api 层映射为 BarlineSide，并据此决定 review 画左边界还是右边界。
    bool left_edge{false};
};

// times=0：看到了 xN 记号但次数不可读。
struct RepeatHit {
    int box{0};
    int times{0};
};

struct EndingHit {
    int from_box{0};
    int to_box{0};
    int pass{0};
};

struct NavigationHit {
    int box{0};
    NavigationKind kind{NavigationKind::kSegno};
};

struct StructureMarks {
    std::vector<BarlineHit> barlines;
    std::vector<RepeatHit> repeats;
    std::vector<EndingHit> endings;
    std::vector<NavigationHit> navigations;
    std::vector<SkeletonWarning> warnings;
};

// 检出即记录；无把握只 warning，不硬猜。boxes 为本系统内显示格框（已按切分顺序）。
StructureMarks detect_structure_marks(const Gray& gray, const SystemCore& system,
                                      const std::vector<common::Rect>& boxes, double cut,
                                      const SkeletonThresholds& thresholds = {});

// --- api 层结构记号落表规则（声明在内部头，便于单测直接注入脏数据验证） ---

// 系统局部 BarlineHit → 全曲 BarlineMark：left_edge=true→side=start、measure=该格；
// false→side=end、measure=该格。repeat_counts/endings/navigations 映射保持旧语义。
void map_system_marks(SkeletonResult& result, const StructureMarks& marks,
                      const std::vector<int>& box_global);

// 全曲 barline 收尾：按 (measure, side, kind) 稳定排序 + 去重；反复 start/end 配对（栈），
// 不配对给 repeat_unclosed warning（只告警不失败；页面/视频范围截断时会剩 start）。
void normalize_barlines(SkeletonResult& result);

// --- V 视频行顺序不可靠：按行首印刷小节号排序 system 行（api.cpp 调用；内部头便于单测）---

// 一行（system）的排序输入：该行检测到的第一个 >0 印刷小节号；0=该行缺号。
struct SystemPlanKey {
    int first_printed{0};   // 行首第一个可读印刷号；0=缺号
    int sort_key{0};        // 计算出的排序键（调用方只读，由 sort_system_plans 填）
    int original_index{0};  // 收集顺序（跨页 0 起）；平局按它 stable
};

// 给缺号行插值补 sort_key，再按 sort_key 升序 stable 排序全部行；返回排序后的
// original_index 序列（每个元素是 plans 下标）。规则：
// - 有号行 sort_key = first_printed；
// - 两个有号行之间的缺号行按位置线性插值（整数、非递减/非递增，平局 stable）；
// - 开头缺号 = 最近有号行的号 - 距离；结尾缺号 = 最近有号行的号 + 距离；
// - 全缺号保持原顺序（sort_key = original_index）。纯数值，不依赖图像。
std::vector<int> sort_system_plans(std::vector<SystemPlanKey>& plans);

// V 行排序 key 过滤的 warning（api 层转成 SkeletonWarning，code 稳定供文档/测试引用）。
struct PlanKeyWarning {
    std::string code;
    std::string message;
};

// 过滤 V 行排序 key（阈值在 SkeletonThresholds::Printed）：
// - 行首号 > 已知号中位数 sort_key_median_ratio 倍 → 判误读、丢弃 key（回退插值）并 warning；
// - 同一号出现在多行 → 保留（stable 排序），记 printed_key_duplicate warning 供解释；
// - 排序后相邻已知号跳变 > 中位跳变 sort_key_chain_jump_ratio 倍 → 只记 printed_key_chain_jump
//   warning，不硬丢 key：行序本来不可知，两个已知号之间可能隔着缺号行（已插值补位），
//   硬丢合法大号会把整段排错；离群误读号由中位数闸处理。
void filter_system_plan_keys(std::vector<SystemPlanKey>& plans,
                             const SkeletonThresholds::Printed& printed,
                             std::vector<PlanKeyWarning>& warnings);

// --- S4 印刷号链 + 多小节休止计数（每个系统的局部 box 索引 0 起） ---

struct BoxPrinted {
    int printed{0};        // 印刷小节号；0=不可读/无
    int count_digit{0};    // 该格上方多小节休止计数字形读数；0=没有/不可读
    float confidence{0.0f};
    std::string reason;    // 空=正常；否则原因码，如 printed_chain_broken
};

struct PrintedChain {
    std::vector<BoxPrinted> boxes;
    std::vector<SkeletonWarning> warnings;
};

// 只读单系统局部证据；跨系统号链与 multi_rest_count 拼装在 api 层。
PrintedChain detect_printed_chain(const Gray& gray, const SystemCore& system,
                                  const std::vector<common::Rect>& boxes, double cut,
                                  const SkeletonThresholds& thresholds = {});

// 旧项目 16x24 归一化数字模板（1=墨），供诊断 dump 与合成单测复用。
// 轻量声明放这里，避免测试为了取模板去 include 带 OpenCV 的 printed_chain.hpp。
namespace printed {
const std::array<uint8_t, 16 * 24>& digit_bitmap(int digit);
}


// --- S4b 系统 header（谱号/调号/拍号及 header 右缘） ---

// 单行 header：谱号+调号属于该 staff 行自身（多行系统各行可以不对齐），拍号单独识别。
struct RowHeader {
    RowKind kind{RowKind::kStaff};
    int row_index{0};              // SystemCore::rows 下标
    Clef clef{Clef::kUnknown};
    bool clef_explicit{false};
    int key_fifths{0};             // -7..7；key_explicit=false 时无意义
    bool key_major{true};
    bool key_explicit{false};
    int clef_key_right{0};         // 该行谱号+调号右缘 x（页面坐标）；0=未定位
    int beats{0};                  // 0=未检出
    int beat_type{0};
    bool time_explicit{false};
    int time_right{0};             // 该行拍号右缘 x；0=未定位
    int header_right{0};           // 该行建议 header 切线（页面坐标）
    int header_string_right{0};    // 左侧 header 字形串右缘（页坐标，含 end_pad；0=未定位）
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
    std::vector<SkeletonWarning>* warnings = nullptr,
    const SystemHeader* header = nullptr);

// --- 签名字形（调/谱/拍号）：header 与系统内每个小节左缘的位置 ---

// header 检测结果 → 签名字形；measure 字段由 api 层回填。
std::vector<SignatureGlyph> header_signature_glyphs(const SystemHeader& header);

// 逐小节左缘签名检测（系统内换调/换谱号/换拍号）：返回与 boxes 等长的分组。
// 只认严格几何 + 读数闸都过的字形；判不准不出字形（宁可不裁也不切内容）。
std::vector<std::vector<SignatureGlyph>> detect_measure_signature_glyphs(
    const Gray& gray, const SystemCore& system, const std::vector<common::Rect>& boxes,
    double cut, const SkeletonThresholds& thresholds = {});

// 用系统内显式读到的换调/换谱号补 meta.clef_changes/key_changes（header 已由 finalize 处理）。
void apply_signature_meta_changes(SkeletonResult& result,
                                  std::span<const SignatureGlyph> measure_glyphs);

}  // namespace aiaomr::skeleton::detail

