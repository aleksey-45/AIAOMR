#pragma once

// review 页面实现的内部共享声明（只允许 src/cli/ 内部 include）。
// 对外入口仍是 review_page.hpp 的 write_review_window / write_page_review /
// write_single_measure_review；拆成多 TU 只为控制文件规模，这里的结构/函数不构成稳定接口，
// 可随实现调整。
// 归属：item 构造与坐标工具在 review_items.cpp，V 行重排在 review_relayout.cpp，
// purified 页 -> ReviewPage 的构建在 review_page_build.cpp。

#include "review_page.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli::review_detail {

// ---- ReviewItem 构造与坐标工具（review_items.cpp）----

std::string label_for_rest(const measure::StaffRest& rest);
common::Rect offset_rect(const common::Rect& box, const common::Rect& frame);
int count_staff_rows(const skeleton::MeasureCrop& crop);
common::ReviewItem head_review_item(const measure::NoteHead& head, double deg, int dx, int dy);
common::ReviewItem flag_review_item(const measure::FlagMark& flag, int dx, int dy,
                                    std::optional<double> confidence = std::nullopt);
common::ReviewItem beam_review_item(const measure::BeamMark& beam, int dx, int dy,
                                    std::optional<double> confidence = std::nullopt);
// beam 取组成 stems 的最小置信；flag 取所属 stem 的置信；索引缺失/越界返回 nullopt。
std::optional<double> beam_review_confidence(const measure::BeamMark& beam,
                                             std::span<const measure::Stem> stems);
std::optional<double> flag_review_confidence(const measure::FlagMark& flag,
                                             std::span<const measure::Stem> stems);
common::Rect padded_rect(const common::Rect& box, const common::Rect& frame, float deg);
common::ReviewItem slide_review_item(const measure::Evidence& evidence, const common::Rect& frame);
common::ReviewItem connector_review_item(const measure::ConnectorMark& connector, int dx, int dy);
common::ReviewItem staff_slide_review_item(const measure::StaffSlide& slide, int dx, int dy);
// 行重排后的坐标平移：bbox 与全部几何折线/多边形一起平移。
void translate_review_item(common::ReviewItem& item, int dx, int dy);
void clamp_item_to_band(common::ReviewItem& item, const common::Rect& band);

// ---- V 行重排（review_relayout.cpp）----

// V 的 purify 页是逐行截图拼出来的长条：review 一律按行拆开重新分页，
// 页高上限 = 页宽 × 该比例（上限不是目标高度；行不拆分，单行超高自成一页）。
// 高度上限按宽度的比例给，避免 review 图变成超长卷轴、也不写死绝对 px。
inline constexpr double kReviewPageHeightRatio = 1.5;

// V 行模式：purify 页内系统行顺序 = 拼接顺序（任意），skeleton 把 systems 按印刷小节号排好序；
// review 也必须按同一顺序重新分页，否则看图时页序/行序与 measure 结果不一致。
// 行重排只在整批入口启用：pages 是全部 purified 页时 SystemLayout.page 即 pages 下标。
struct ReviewRow {
    int system{0};      // skeleton meta.systems 的 index
    int source_page{0}; // purified.pages 下标
    common::Rect rect;  // 行裁剪矩形（band ∪ 本行 measure/签名字形框，裁到页内）
    int dest_page{0};   // 重排后的 review 页下标（0 起）
    int dest_y0{0};     // 该行在重排页内的顶部 y
};

// 一个来源 purified 页的 review items 及其归属（item_systems[i] = 该 item 所属 skeleton
// system index；-1 = 页级标注如 content/seam）。重排时按归属确定性映射，不看坐标重叠。
struct SourceReview {
    common::ReviewPage page;
    std::vector<int> item_systems;
};

bool review_needs_row_relayout(const skeleton::ScoreMeta& meta);
// 单系统行矩形 = band ∪ 本系统全部 crop / 签名字形 / 拍号事件框（整批与增量 writer 共用）。
common::Rect review_system_row_rect(const skeleton::SystemLayout& layout,
                                    std::span<const skeleton::MeasureCrop> measures,
                                    const skeleton::ScoreMeta& meta);
// V seam 归行：按 seam_y 取覆盖它的源页行矩形（band ∪ crop ∪ 签名/拍号框）；行外取纵向
// 最近行（等距取先出现者）；该页无 system 返回 -1（保持页级，由批处理/预检处理）。
int seam_system_for_y(const skeleton::ScoreMeta& meta,
                      std::span<const skeleton::MeasureCrop> measures, int page_index,
                      int page_height, int seam_y);
// 页高上限 = 页宽 × kReviewPageHeightRatio（整批与增量 writer 共用）。
int review_page_height_cap(int page_width);
bool plan_review_rows(std::span<const purify::PurifiedPage> pages, const skeleton::ScoreMeta& meta,
                      std::span<const skeleton::MeasureCrop> measures,
                      std::vector<ReviewRow>* rows);
std::vector<common::Image> compose_review_pages(std::span<const purify::PurifiedPage> pages,
                                                const std::vector<ReviewRow>& rows, int page_count);
std::vector<common::ReviewPage> relayout_review_pages(const std::vector<SourceReview>& source_pages,
                                                      const std::vector<ReviewRow>& rows,
                                                      std::vector<common::Image> images,
                                                      const char* stage_name);

// ---- purified 页构建（review_page_build.cpp）----

std::string signature_label(const skeleton::SignatureGlyph& glyph);
void add_signature_items(common::ReviewPage& review, const skeleton::ScoreMeta& meta,
                         int page_index, std::vector<int>* item_systems);
void append_staff_symbols(common::ReviewPage& review, const skeleton::MeasureCrop& crop,
                          const measure::StaffSymbols& symbols, const common::Rect& staff_frame,
                          std::vector<int>* item_systems);
void append_measure_items(common::ReviewPage& review, const skeleton::MeasureCrop& crop,
                          const measure::MeasureData* data, const measure::RestData* rest,
                          std::vector<int>* item_systems);
// 按窗口切片构建每页 ReviewPage：pages 是本次要写的页（page.index 全局；page_limit>0 时跳过
// page.index >= page_limit 的页）；V 行重排判定在 write_review_window。
std::pair<std::vector<SourceReview>, std::vector<uint8_t>>
build_source_pages(std::span<const purify::PurifiedPage> pages, const skeleton::ScoreMeta* meta,
                   std::span<const skeleton::MeasureCrop> measures,
                   std::span<const measure::MeasureCell> cells,
                   std::span<const measure::StaffSymbols> symbols,
                   std::span<const measure::StaffRowSymbols> staff_rows, ReviewStage stage,
                   const char* stage_name, std::size_t page_limit);

// ---- annotations 发布（review_page.cpp）----

// 把本次写出的 dir/annotations.json 发布为 json/annotations.<stage>.review.json：
// append=false 覆盖 target（旧行为：删旧+改名）；true 读已有 target、把本次 items 追加到尾部后
// 按原键序写回并删除 tmp annotations.json（target 不存在时等价覆盖）。
common::Result<void> publish_review_annotations(const std::filesystem::path& dir,
                                                const char* stage_name, bool append);

} // namespace aiaomr::cli::review_detail
