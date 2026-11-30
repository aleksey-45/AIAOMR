#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

#include "internal.hpp"
#include "tab/tab_digits.hpp"
#include "tab/tab_slides.hpp"

// M3-TAB：TAB 线位校验 → 数字块扫描/分类（tab_digits + tab_glyphs）→ 滑音斜线检测
// （tab_slides）→ 按 x 分组为 TabColumn → 证据。节奏/时值/对齐不在本层；判不准给
// Abstain/原因码，不猜品位。

namespace aiaomr::measure {
namespace detail {

const common::Image& staff_input(const skeleton::MeasureCrop& crop, common::Image& scratch) {
    if (!crop.staff_image.empty()) {
        return crop.staff_image;
    }
    if (!crop.staff_local_box.empty()) {
        scratch = common::crop_region(crop.image, crop.staff_local_box);
        return scratch;
    }
    return crop.image;
}

const common::Image& tab_input(const skeleton::MeasureCrop& crop, common::Image& scratch) {
    if (!crop.tab_image.empty()) {
        return crop.tab_image;
    }
    if (!crop.tab_local_box.empty()) {
        scratch = common::crop_region(crop.image, crop.tab_local_box);
        return scratch;
    }
    return crop.image;
}

const common::Image& row_input(const skeleton::MeasureCrop& crop,
                               const skeleton::MeasureRow& row, common::Image& scratch) {
    if (!row.image.empty()) {
        return row.image;
    }
    scratch = common::crop_region(crop.image, row.local_box);
    return scratch;
}

// M-79：把 cell 的 TAB 图与左右邻域条横向拼接，只给 slide 检测用（跨小节线斜线）。
// 返回拼接图；left_width 为左侧条宽度（无邻域时为 0，调用方仍用原图）。
common::Image extended_slide_image(const common::Image& image, const common::Image& left,
                                   const common::Image& right, int* left_width) {
    *left_width = left.empty() ? 0 : left.width;
    const int right_width = right.empty() ? 0 : right.width;
    if (*left_width <= 0 && right_width <= 0) {
        return {};
    }
    common::Image extended;
    extended.width = image.width + *left_width + right_width;
    extended.height = image.height;
    extended.channels = image.channels;
    extended.pixels.assign(static_cast<std::size_t>(extended.width) *
                               static_cast<std::size_t>(extended.height) *
                               static_cast<std::size_t>(extended.channels),
                           255);
    const auto row_bytes = [](const common::Image& img) {
        return static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.channels);
    };
    const std::size_t out_stride = row_bytes(extended);
    const std::size_t img_stride = row_bytes(image);
    const std::size_t left_stride = left.empty() ? 0 : row_bytes(left);
    const std::size_t right_stride = right.empty() ? 0 : row_bytes(right);
    for (int y = 0; y < image.height; ++y) {
        uint8_t* dst = extended.pixels.data() + static_cast<std::size_t>(y) * out_stride;
        if (!left.empty() && y < left.height) {
            std::memcpy(dst, left.pixels.data() + static_cast<std::size_t>(y) * left_stride,
                        left_stride);
        }
        std::memcpy(dst + static_cast<std::size_t>(*left_width) * image.channels,
                    image.pixels.data() + static_cast<std::size_t>(y) * img_stride, img_stride);
        if (!right.empty() && y < right.height) {
            std::memcpy(dst + (static_cast<std::size_t>(*left_width) + image.width) *
                                 image.channels,
                        right.pixels.data() + static_cast<std::size_t>(y) * right_stride,
                        right_stride);
        }
    }
    return extended;
}

}  // namespace detail

namespace {

// 同一列内同弦出现两个品数：不猜哪个是弹响，丢弃后出现者并留原因码。
constexpr const char* kDuplicateString = "duplicate_string";

std::string string_letter(int number) {
    // 4 弦贝斯按用户约定：4=G, 3=D, 2=A, 1=E。
    switch (number) {
        case 4: return "G";
        case 3: return "D";
        case 2: return "A";
        case 1: return "E";
        default: return "s" + std::to_string(number);
    }
}

common::Error measure_failed(std::string message) {
    return common::make_error(common::ErrorCode::kMeasureFailed, "measure: " + std::move(message));
}

common::Json warning_json(const Warning& warning) {
    common::Json item;
    item["code"] = warning.code;
    item["message"] = warning.message;
    if (warning.where.has_value()) {
        item["where"] = common::rect_to_json(*warning.where);
    } else {
        item["where"] = nullptr;
    }
    return item;
}

int block_center_x2(const detail::TabBlock& block) {
    return block.box.x * 2 + block.box.width;
}

// 一个数字块左右两侧的滑音（同侧最多一条）。group_columns 填进对应 TabNote 并 push 证据。
struct BlockSlides {
    std::optional<SlideKind> in;
    std::optional<SlideKind> out;
    const detail::TabSlide* mark_in{nullptr};
    const detail::TabSlide* mark_out{nullptr};
};

std::string slide_value(const detail::TabBlock& block) {
    return block.mute ? "X" : std::to_string(block.value);
}

// 可读块 → TabColumn 分组：按块中心 x 升序，中心差 <= columns.chord_gap_deg x 弦距视为同列；
// 列内按弦号升序（GP5 和弦顺序）；同列同弦重复丢后出现者并进 evidence（原因码，不猜）。
// 滑音按块关联填进 TabNote.slide_in/slide_out，并 push tab_slide 证据（box=斜线框、points=墨迹）。
// x_ratio = 列中心 x / 裁片宽（0..1，见 api.hpp 归一化口径）。
std::vector<TabColumn> group_columns(const std::vector<detail::TabBlock>& blocks, double spacing,
                                     int image_width, const MeasureThresholds& thresholds,
                                     const std::vector<BlockSlides>& block_slides,
                                     std::vector<Evidence>& evidence) {
    std::vector<std::size_t> readable;
    readable.reserve(blocks.size());
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        if (blocks[index].readable) {
            readable.push_back(index);
        }
    }
    std::sort(readable.begin(), readable.end(),
              [&blocks](std::size_t left, std::size_t right) {
                  const detail::TabBlock& left_block = blocks[left];
                  const detail::TabBlock& right_block = blocks[right];
                  if (block_center_x2(left_block) != block_center_x2(right_block)) {
                      return block_center_x2(left_block) < block_center_x2(right_block);
                  }
                  return left_block.string < right_block.string;
              });

    struct Group {
        double center_sum{0.0};
        int count{0};
        std::vector<TabNote> notes;
        double confidence{1.0};
    };
    const double max_gap = std::max(0.0, thresholds.columns.chord_gap_deg) * spacing;
    std::vector<Group> groups;
    for (const std::size_t index : readable) {
        const detail::TabBlock& block = blocks[index];
        const double center_x = block.box.x + block.box.width / 2.0;
        const bool same_column =
            !groups.empty() && center_x - groups.back().center_sum / groups.back().count <= max_gap;
        if (!same_column) {
            groups.push_back(Group{});
        }
        Group& group = groups.back();
        const bool duplicate = std::any_of(
            group.notes.begin(), group.notes.end(),
            [&block](const TabNote& note) { return note.string == block.string; });
        if (duplicate) {
            evidence.push_back({kDuplicateString, block.box, 0.0,
                                "abstain " + std::string(kDuplicateString)});
            continue;
        }
        const BlockSlides& sides = block_slides[index];
        TabNote note{block.string, block.value, block.tied, block.mute};
        note.slide_in = sides.in;
        note.slide_out = sides.out;
        group.notes.push_back(std::move(note));
        group.center_sum += center_x;
        ++group.count;
        group.confidence = std::min(group.confidence, block.confidence);
        // 同块左/右各最多一条；label 形如 "slide intoFromBelow A:2"（弦字母 + 品数）。
        const auto push_slide = [&](const std::optional<SlideKind>& kind,
                                    const detail::TabSlide* mark) {
            if (!kind.has_value() || mark == nullptr) {
                return;
            }
            evidence.push_back({"tab_slide", mark->box, 0.0,
                                "slide " + std::string(slide_kind_name(*kind)) + " " +
                                    string_letter(block.string) + ":" + slide_value(block),
                                mark->ink});
        };
        push_slide(sides.in, sides.mark_in);
        push_slide(sides.out, sides.mark_out);
    }

    std::vector<TabColumn> columns;
    columns.reserve(groups.size());
    for (Group& group : groups) {
        if (group.notes.empty()) {
            continue;
        }
        std::sort(group.notes.begin(), group.notes.end(),
                  [](const TabNote& left, const TabNote& right) {
                      return left.string < right.string;
                  });
        TabColumn column;
        const double center_x = group.center_sum / group.count;
        column.x_ratio = image_width > 0
                             ? static_cast<float>(std::clamp(center_x / image_width, 0.0, 1.0))
                             : 0.0f;
        column.notes = std::move(group.notes);
        column.confidence = group.confidence;
        columns.push_back(std::move(column));
    }
    std::stable_sort(columns.begin(), columns.end(),
                     [](const TabColumn& left, const TabColumn& right) {
                         return left.x_ratio < right.x_ratio;
                     });
    return columns;
}

}  // namespace

std::string_view slide_kind_name(SlideKind kind) {
    switch (kind) {
        case SlideKind::kIntoFromAbove: return "intoFromAbove";
        case SlideKind::kIntoFromBelow: return "intoFromBelow";
        case SlideKind::kOutUpwards: return "outUpwards";
        case SlideKind::kOutDownwards: return "outDownwards";
        case SlideKind::kShiftSlideTo: return "shiftSlideTo";
        case SlideKind::kLegatoSlideTo: return "legatoSlideTo";
    }
    return {};
}

Result<MeasureData> read_measure(const skeleton::MeasureCrop& crop,
                                 const MeasureContext& context, const ReadOptions& options) {
    common::Image tab_scratch;
    const common::Image& image = detail::tab_input(crop, tab_scratch);
    if (image.empty()) {
        return measure_failed("empty crop image");
    }
    if (const auto valid = common::validate_image(image); !valid) {
        return measure_failed("invalid crop image: " + valid.error().message);
    }
    // !(x > 0) 同时抓住 0、负数和 NaN。deg 是裁片附加信息，context 不重复带。
    if (!(crop.deg > 0.0f)) {
        return measure_failed("invalid deg: " + std::to_string(crop.deg));
    }
    if (context.strings <= 0) {
        return measure_failed("invalid context: strings=" + std::to_string(context.strings));
    }

    MeasureData data;
    data.index = crop.index;
    data.time_beats = context.time_beats;
    data.time_beat_type = context.time_beat_type;
    if (options.enable_ai_review) {
        // AI 审核不在 measure 层接线（M3 恒 false）；显式记录而不是静默忽略。
        data.warnings.push_back(
            {"ai_review_unsupported", "AI review is not wired in M3", std::nullopt});
    }

    const detail::LineGeometry geometry =
        detail::check_line_geometry(image, crop.tab_lines, context);
    if (geometry.status == detail::LineCheck::kFatal) {
        return measure_failed(geometry.reason);
    }
    if (geometry.status == detail::LineCheck::kAbstain) {
        // 弦数不一致（裁片 tab_lines vs skeleton meta）：保持 abstain 语义，同时显式告警，
        // 便于在 dump 里区分“真读不出”和“上游弦数不对”。
        data.warnings.push_back(
            {"tab_strings_mismatch",
             "crop.tab_lines=" + std::to_string(crop.tab_lines.size()) + " context.strings=" +
                 std::to_string(context.strings),
             std::nullopt});
        data.abstain = Abstain{geometry.reason};
        return data;
    }

    // TAB 数字块扫描 + 0-9 分类（tab_digits 内部调用 tab_glyphs）。
    const detail::TabScan scan =
        detail::scan_tab_digits(image, crop.tab_lines, context, options);
    if (!scan.reason.empty()) {
        // 整格不可扫（空白/弦距非法/带太小等）-> abstain，原因码透传。
        data.abstain = Abstain{scan.reason};
        data.warnings.push_back(
            {"tab_scan_unavailable", "tab_digits: " + scan.reason, std::nullopt});
        return data;
    }

    // TAB 滑音斜线检测（tab_slides）：纯几何，必须在数字块确定之后、分组之前跑。
    // 结果按数字块左右侧填进 TabNote；同块同侧检测器已保证最多一条。
    // M-79：若 skeleton 给了左右邻域条（各 0.5×TAB spacing），把邻域拼进来只在检测时用，
    // slots/Hough 在扩展图内找跨边界斜线，随后坐标映射回本格；blocks/输出坐标不变。
    std::vector<detail::TabSlide> slides;
    {
        // 先跑本格原图（保持既有输出/行为），再用邻域扩展图补“跨 cell 边界”的滑线；
        // 扩展图结果只接受映射回本格后仍贴着本格左/右缘的（截断斜线），避免邻格内部
        // 滑线被误绑到本格 block（bar20 回归的防护）。
        slides = detail::detect_tab_slides(image, crop.tab_lines, scan.blocks, scan.spacing,
                                           options.thresholds);
        int left_width = 0;
        const common::Image extended = detail::extended_slide_image(
            image, crop.slide_margin_left, crop.slide_margin_right, &left_width);
        if (!extended.empty()) {
            std::vector<float> lines = crop.tab_lines;
            for (float& line : lines) {
                line += static_cast<float>(left_width);
            }
            std::vector<detail::TabBlock> shifted_blocks = scan.blocks;
            for (detail::TabBlock& block : shifted_blocks) {
                block.box.x += left_width;
                for (common::Rect& glyph : block.glyph_boxes) {
                    glyph.x += left_width;
                }
            }
            std::vector<detail::TabSlide> extra = detail::detect_tab_slides(
                extended, lines, shifted_blocks, scan.spacing, options.thresholds);
            for (detail::TabSlide& slide : extra) {
                slide.box.x -= left_width;
                for (common::PointF& point : slide.ink) {
                    point.x -= static_cast<float>(left_width);
                }
                const bool touches_edge = slide.box.x <= 2 ||
                                          slide.box.x + slide.box.width >= image.width - 2;
                if (!touches_edge) {
                    continue;
                }
                bool replaced = false;
                for (detail::TabSlide& existing : slides) {
                    if (existing.block_index == slide.block_index &&
                        existing.side_left == slide.side_left) {
                        if (slide.length_deg > existing.length_deg) {
                            existing = slide;
                        }
                        replaced = true;
                        break;
                    }
                }
                if (!replaced) {
                    slides.push_back(std::move(slide));
                }
            }
        }
    }
    std::vector<BlockSlides> block_slides(scan.blocks.size());
    for (const detail::TabSlide& slide : slides) {
        if (slide.block_index < 0 ||
            slide.block_index >= static_cast<int>(block_slides.size())) {
            continue;
        }
        const std::optional<SlideKind> kind = detail::slide_kind_for(slide.side_left, slide.up);
        if (!kind.has_value()) {
            continue;
        }
        // 括号连音块 `(3)` 的括号本身是斜弧，会被 Hough 当滑线：括号块上的“斜线”不算滑音。
        if (scan.blocks[static_cast<std::size_t>(slide.block_index)].tied) {
            continue;
        }
        BlockSlides& sides = block_slides[static_cast<std::size_t>(slide.block_index)];
        if (slide.side_left) {
            if (!sides.in.has_value()) {
                sides.in = kind;
                sides.mark_in = &slide;
            }
        } else if (!sides.out.has_value()) {
            sides.out = kind;
            sides.mark_out = &slide;
        }
    }

    // 证据：每个数字块都留框（可读的带弦号/品数标签，不可读的带原因码），dump/review 直接复用。
    data.evidence.reserve(scan.blocks.size());
    for (const detail::TabBlock& block : scan.blocks) {
        if (block.readable) {
            if (block.mute) {
                data.evidence.push_back({"tab_mute", block.box, block.confidence, "X"});
                continue;
            }
            std::string label = string_letter(block.string);
            if (block.tied) {
                label += ":(" + std::to_string(block.value) + ")";
            } else {
                label += ":" + std::to_string(block.value);
            }
            data.evidence.push_back(
                {block.tied ? "tab_tie" : "tab_digit", block.box, block.confidence, std::move(label)});
        } else if (!block.reason.empty()) {
            data.evidence.push_back({block.reason, block.box, 0.0, "abstain " + block.reason});
        }
    }

    // 空列（休止/多小节格）不是弃权：扫描可用但本格没有数字时 columns 为空、abstain 为空。
    data.columns = group_columns(scan.blocks, scan.spacing, image.width, options.thresholds,
                                 block_slides, data.evidence);
    return data;
}

common::Json to_json(const MeasureData& data) {
    common::Json json;
    json["index"] = data.index;
    if (data.time_beats > 0 && data.time_beat_type > 0) {
        json["time"] = common::Json{{"beats", data.time_beats},
                                    {"beat_type", data.time_beat_type}};
    }
    common::Json columns = common::Json::array();
    for (const TabColumn& column : data.columns) {
        common::Json column_json;
        column_json["x_ratio"] = column.x_ratio;
        column_json["confidence"] = column.confidence;
        common::Json notes = common::Json::array();
        for (const TabNote& note : column.notes) {
            common::Json note_json{{"string", note.string},
                                   {"fret", note.fret},
                                   {"tied", note.tied},
                                   {"mute", note.mute}};
            // 滑音可选输出：没有就省略键，保持 schema 稳定、可 diff。
            if (note.slide_in.has_value()) {
                note_json["slide_in"] = std::string(slide_kind_name(*note.slide_in));
            }
            if (note.slide_out.has_value()) {
                note_json["slide_out"] = std::string(slide_kind_name(*note.slide_out));
            }
            notes.push_back(std::move(note_json));
        }
        column_json["notes"] = std::move(notes);
        columns.push_back(std::move(column_json));
    }
    json["columns"] = std::move(columns);
    common::Json evidence = common::Json::array();
    for (const Evidence& item : data.evidence) {
        common::Json evidence_json{{"kind", item.kind},
                                   {"box", common::rect_to_json(item.box)},
                                   {"label", item.label},
                                   {"confidence", item.confidence}};
        // 折线点只有 tab_slide 等画线证据才非空；空数组省略，普通证据序列化不变。
        if (!item.points.empty()) {
            common::Json points = common::Json::array();
            for (const common::PointF& point : item.points) {
                points.push_back(common::Json::array({point.x, point.y}));
            }
            evidence_json["points"] = std::move(points);
        }
        evidence.push_back(std::move(evidence_json));
    }
    json["evidence"] = std::move(evidence);
    if (data.abstain.has_value()) {
        json["abstain"] = common::Json{{"reason", data.abstain->reason}};
    } else {
        json["abstain"] = nullptr;
    }
    common::Json warnings = common::Json::array();
    for (const Warning& warning : data.warnings) {
        warnings.push_back(warning_json(warning));
    }
    json["warnings"] = std::move(warnings);
    return json;
}

common::Json to_json(const MeasureResult& result) {
    common::Json json;
    json["schema_version"] = 2;
    json["layer"] = "measure";
    const detail::ResultSummary summary = detail::summarize(result);
    json["summary"] = common::Json{{"cells", summary.cells},
                                   {"columns", summary.columns},
                                   {"notes", summary.notes},
                                   {"abstained", summary.abstained}};
    // 序列化适配：cells 是唯一真源，这里只挑有 TAB 子结果的格子，按显示格 index 排序，
    // 仍按旧键 measures 写出，保证 measure.json 逐字节不变。
    std::vector<const MeasureData*> sorted;
    sorted.reserve(result.cells.size());
    for (const MeasureCell& cell : result.cells) {
        if (cell.measure.has_value()) {
            sorted.push_back(&*cell.measure);
        }
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const MeasureData* left, const MeasureData* right) {
                         return left->index < right->index;
                     });
    common::Json measures = common::Json::array();
    for (const MeasureData* data : sorted) {
        measures.push_back(to_json(*data));
    }
    json["measures"] = std::move(measures);
    return json;
}

}  // namespace aiaomr::measure
