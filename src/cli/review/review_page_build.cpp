#include "review_internal.hpp"

#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli::review_detail {

namespace {

std::string clef_label(skeleton::Clef clef) {
    switch (clef) {
    case skeleton::Clef::kBass:
        return "B";
    case skeleton::Clef::kTreble:
        return "T";
    case skeleton::Clef::kUnknown:
        return "?";
    }
    return "?";
}

common::Rect staff_frame_of(const skeleton::MeasureCrop& crop) {
    // A4：staff 帧原点单源在 skeleton（单行=staff_local_box；多 staff 行同样按目标行
    // local_box 判；像素在窗口 MeasureCropImages 里），与 measure/writers 的页面 x 口径一致。
    const skeleton::StaffFrame frame = skeleton::staff_frame_offset(crop);
    return common::Rect{crop.box.x + frame.x, crop.box.y + frame.y, 0, 0};
}

// 结构化 reason：原因码优先（evidence.kind）；通用 abstain/failure kind 从可读 label 去前缀。
std::string evidence_reason(const std::string& kind, const std::string& label) {
    if (kind == "abstain" && label.rfind("abstain ", 0) == 0) {
        return label.substr(std::string("abstain ").size());
    }
    if (kind == "failure" && label.rfind("failure ", 0) == 0) {
        return label.substr(std::string("failure ").size());
    }
    return kind;
}

} // namespace

std::string signature_label(const skeleton::SignatureGlyph& glyph) {
    switch (glyph.kind) {
    case skeleton::SignatureKind::kClef:
        return clef_label(glyph.clef);
    case skeleton::SignatureKind::kKey:
        return glyph.fifths == 0
                   ? "K?"
                   : std::to_string(std::abs(glyph.fifths)) + (glyph.fifths > 0 ? "#" : "b");
    case skeleton::SignatureKind::kTime:
        return glyph.beats > 0 && glyph.beat_type > 0
                   ? std::to_string(glyph.beats) + "/" + std::to_string(glyph.beat_type)
                   : "T?";
    }
    return "?";
}

// 调/谱/拍号字形按真实框画（header 与系统内变更同色系；拍号沿用浅蓝）。
// item_systems 与 review.items 一一对应记录所属 skeleton system，供行重排确定性归行。
void add_signature_items(common::ReviewPage& review, const skeleton::ScoreMeta& meta,
                         int page_index, std::vector<int>* item_systems) {
    for (const skeleton::SignatureGlyph& glyph : meta.signature_glyphs) {
        if (glyph.page != page_index + 1) {
            continue;
        }
        const bool is_time = glyph.kind == skeleton::SignatureKind::kTime;
        const char* kind = glyph.kind == skeleton::SignatureKind::kClef
                               ? "signature_clef"
                               : (is_time ? "signature_time" : "signature_key");
        review.items.push_back(common::ReviewItem{kind, glyph.box, is_time ? "#00B0FF" : "#00E5FF",
                                                  signature_label(glyph), glyph.confidence,
                                                  std::nullopt});
        item_systems->push_back(glyph.system);
    }
}

void append_staff_symbols(common::ReviewPage& review, const skeleton::MeasureCrop& crop,
                          const measure::StaffSymbols& symbols, const common::Rect& staff_frame,
                          std::vector<int>* item_systems) {
    const auto add_item = [&](common::ReviewItem item, int system) {
        review.items.push_back(std::move(item));
        item_systems->push_back(system);
    };
    for (const measure::NoteHead& head : symbols.noteheads) {
        add_item(head_review_item(head, crop.deg, staff_frame.x, staff_frame.y), crop.system);
    }
    for (const measure::Stem& stem : symbols.stems) {
        add_item(common::ReviewItem{"staff_line", offset_rect(stem.box, staff_frame), "#FF00FF", "",
                                    std::nullopt, std::nullopt},
                 crop.system);
    }
    for (const measure::BeamMark& beam : symbols.beams) {
        add_item(beam_review_item(beam, staff_frame.x, staff_frame.y,
                                  beam_review_confidence(beam, symbols.stems)),
                 crop.system);
    }
    for (const measure::FlagMark& flag : symbols.flags) {
        add_item(flag_review_item(flag, staff_frame.x, staff_frame.y,
                                  flag_review_confidence(flag, symbols.stems)),
                 crop.system);
    }
    for (const measure::Accidental& accidental : symbols.accidentals) {
        add_item(common::ReviewItem{"glyph", offset_rect(accidental.box, staff_frame), "#00FF00",
                                    "", static_cast<double>(accidental.confidence), std::nullopt},
                 crop.system);
    }
    for (const measure::DotMark& dot : symbols.dots) {
        add_item(common::ReviewItem{"glyph", offset_rect(dot.box, staff_frame), "#00FF00", "",
                                    static_cast<double>(dot.confidence), std::nullopt},
                 crop.system);
    }
    for (const measure::ConnectorMark& connector : symbols.connectors) {
        add_item(connector_review_item(connector, staff_frame.x, staff_frame.y), crop.system);
    }
    for (const measure::StaffSlide& slide : symbols.slides) {
        add_item(staff_slide_review_item(slide, staff_frame.x, staff_frame.y), crop.system);
    }
}

namespace {

// 休止符（rest/hook/dot 框）在整格裁片帧（窗口 MeasureCropImages.image；目标 MeasureResult 与
// T17 StaffRowSymbols.rests 同帧）：review 只加 crop.box 偏移，不能再加行帧。include_abstain
// 仅目标链使用，避免非目标行重复画整格 abstain。
void append_rest_items(common::ReviewPage& review, const skeleton::MeasureCrop& crop,
                       const measure::RestData& rest, bool include_abstain,
                       std::vector<int>* item_systems) {
    const auto add_item = [&](common::ReviewItem item, int system) {
        review.items.push_back(std::move(item));
        item_systems->push_back(system);
    };
    if (include_abstain && rest.abstain.has_value()) {
        add_item(common::ReviewItem{"abstain", crop.box, "#FF3B30",
                                    "abstain " + rest.abstain->reason, std::nullopt,
                                    rest.abstain->reason},
                 crop.system);
    }
    const common::Rect crop_frame{crop.box.x, crop.box.y, 0, 0};
    for (const measure::StaffRest& staff_rest : rest.rests) {
        add_item(common::ReviewItem{"rest", padded_rect(staff_rest.box, crop_frame, crop.deg),
                                    "#00FFFF", label_for_rest(staff_rest), staff_rest.confidence,
                                    std::nullopt},
                 crop.system);
        for (const common::Rect& hook : staff_rest.hook_boxes) {
            add_item(common::ReviewItem{"rest_hook", padded_rect(hook, crop_frame, crop.deg),
                                        "#00C4D6", "", std::nullopt, std::nullopt},
                     crop.system);
        }
        for (const common::Rect& dot : staff_rest.dot_boxes) {
            add_item(common::ReviewItem{"glyph", padded_rect(dot, crop_frame, crop.deg), "#00FF00",
                                        "", std::nullopt, std::nullopt},
                     crop.system);
        }
    }
}

} // namespace

void append_measure_items(common::ReviewPage& review, const skeleton::MeasureCrop& crop,
                          const measure::MeasureData* data, const measure::RestData* rest,
                          std::vector<int>* item_systems) {
    const auto add_item = [&](common::ReviewItem item, int system) {
        review.items.push_back(std::move(item));
        item_systems->push_back(system);
    };
    if (data != nullptr) {
        // TAB 证据在 tab 读取帧（A4 单源：tab_image → tab_local_box → 整格裁片）。
        const common::Rect tab_frame = skeleton::tab_page_frame(crop);
        for (const measure::Evidence& evidence : data->evidence) {
            if (evidence.kind == "tab_slide") {
                // 滑音斜线：沿检测墨迹画橙色折线（有折线时不用 bbox 框）。
                add_item(slide_review_item(evidence, tab_frame), crop.system);
                continue;
            }
            const bool digit = evidence.kind == "tab_digit";
            const bool tie = evidence.kind == "tab_tie";
            const bool mute = evidence.kind == "tab_mute";
            std::string kind = "failure";
            const char* color = "#FF3B30";
            std::string label =
                evidence.label.empty() ? "failure " + evidence.kind : evidence.label;
            std::optional<std::string> reason;
            std::optional<double> confidence;
            if (digit) {
                kind = "tab_digit";
                color = "#F28C28";
                label = evidence.label;
                confidence = evidence.confidence;
            } else if (tie) {
                kind = "tie";
                color = "#FFD400";
                label = evidence.label;
                confidence = evidence.confidence;
            } else if (mute) {
                kind = "tab_mute";
                color = "#8E24AA";
                label = "X";
                confidence = evidence.confidence;
            } else if (evidence.kind == "abstain" || evidence.kind.rfind("abstain", 0) == 0 ||
                       !evidence.label.empty()) {
                // 不可读块：红框 + X + 原因（label 由 measure 层给）。
                kind = "abstain";
                label = evidence.label.empty() ? evidence.kind : evidence.label;
                reason = evidence_reason(kind, label);
            } else {
                reason = evidence_reason(kind, label);
            }
            add_item(common::ReviewItem{kind, padded_rect(evidence.box, tab_frame, crop.deg), color,
                                        label, confidence, reason},
                     crop.system);
        }
        if (data->abstain.has_value()) {
            add_item(common::ReviewItem{"abstain", crop.box, "#FF3B30",
                                        "abstain " + data->abstain->reason, std::nullopt,
                                        data->abstain->reason},
                     crop.system);
        }
    }
    // review 只画检测证据（purify/skeleton/staff/measure）；audit 数据仅离线生成，不引用。
    if (rest != nullptr) {
        append_rest_items(review, crop, *rest, true, item_systems);
    }
}

std::pair<std::vector<SourceReview>, std::vector<uint8_t>> build_source_pages(
    std::span<const purify::PurifiedPage> pages, const skeleton::ScoreMeta* meta,
    std::span<const skeleton::MeasureCrop> measures, std::span<const measure::MeasureCell> cells,
    std::span<const measure::StaffSymbols> symbols,
    std::span<const measure::StaffRowSymbols> staff_rows, ReviewStage stage, const char* stage_name,
    std::size_t page_limit, std::span<purify::PurifiedPage> movable_pages) {
    std::map<int, const measure::MeasureData*> data_by_index;
    std::map<int, const measure::RestData*> rests_by_index;
    std::map<int, const measure::StaffSymbols*> symbols_by_index;
    std::map<int, std::vector<const measure::StaffRowSymbols*>> rows_by_index;
    for (const measure::StaffSymbols& item : symbols) {
        symbols_by_index[item.index] = &item;
    }
    for (const measure::StaffRowSymbols& row : staff_rows) {
        rows_by_index[row.index].push_back(&row);
    }
    // 单一 cells 容器：逐格取有对应子结果的数据建索引；旧的“两个独立 vector 同下标”
    // 不再存在，这里按子结果自身的 index 建 map，口径与旧遍历一致。
    for (const measure::MeasureCell& cell : cells) {
        if (cell.measure.has_value()) {
            data_by_index[cell.measure->index] = &*cell.measure;
        }
        if (cell.rests.has_value()) {
            rests_by_index[cell.rests->index] = &*cell.rests;
        }
    }

    std::map<int, std::vector<const skeleton::MeasureCrop*>> crops_by_page;
    for (const skeleton::MeasureCrop& crop : measures) {
        crops_by_page[crop.page].push_back(&crop);
    }

    std::vector<SourceReview> source_pages(pages.size());
    std::vector<uint8_t> source_ready(pages.size(), false);
    for (std::size_t page_pos = 0; page_pos < pages.size(); ++page_pos) {
        const purify::PurifiedPage& page = pages[page_pos];
        if (page.image.empty()) {
            continue;
        }
        // review-level=minimal：只写整曲前 page_limit 页（page.index 全局 0 起，窗口间不重复）。
        if (page_limit > 0 && page.index >= static_cast<int>(page_limit)) {
            continue;
        }
        common::ReviewPage review;
        std::vector<int> item_systems;
        const auto add_item = [&review, &item_systems](common::ReviewItem item, int system) {
            review.items.push_back(std::move(item));
            item_systems.push_back(system);
        };
        char name[80];
        std::snprintf(name, sizeof(name), "page_%03d.%s.review.png", page.index + 1, stage_name);
        review.file = name;
        // 调用方允许消费且两切片指向同一页时 move 页图（投影页不再复制）；moved-from 的
        // width/height 保持（seam/bbox 仍需），像素归 ReviewPage 所有。
        if (page_pos < movable_pages.size() && &movable_pages[page_pos] == &page) {
            review.image = std::move(movable_pages[page_pos].image);
        } else {
            review.image = page.image;
        }
        review.draw_legend = false;
        review.footer.clear();
        const auto found = crops_by_page.find(page.index);
        if (stage == ReviewStage::kStaff ||
            (stage == ReviewStage::kMeasure &&
             (!symbols_by_index.empty() || !rows_by_index.empty()))) {
            if (found != crops_by_page.end()) {
                for (const skeleton::MeasureCrop* crop : found->second) {
                    const auto symbol_it = symbols_by_index.find(crop->index);
                    const auto rows_it = rows_by_index.find(crop->index);
                    const bool has_rows =
                        rows_it != rows_by_index.end() && !rows_it->second.empty();
                    if (!has_rows) {
                        if (symbol_it == symbols_by_index.end()) {
                            continue;
                        }
                        append_staff_symbols(review, *crop, *symbol_it->second,
                                             staff_frame_of(*crop), &item_systems);
                        continue;
                    }
                    // 多行：目标行沿用既有目标符号与目标子图帧；非目标行用各自 StaffRowSymbols
                    // （row-local 帧）与 skeleton MeasureRow.box（页面帧）画全部 staff 符号。
                    bool target_drawn = false;
                    for (const skeleton::MeasureRow& row : crop->rows) {
                        if (row.kind != skeleton::RowKind::kStaff || row.lines.size() < 2) {
                            continue;
                        }
                        const measure::StaffRowSymbols* match = nullptr;
                        for (const measure::StaffRowSymbols* entry : rows_it->second) {
                            if (entry->row_index == row.row_index && entry->staff == row.staff) {
                                match = entry;
                                break;
                            }
                        }
                        if (match == nullptr) {
                            continue;
                        }
                        if (match->target && symbol_it != symbols_by_index.end()) {
                            append_staff_symbols(review, *crop, *symbol_it->second,
                                                 staff_frame_of(*crop), &item_systems);
                            target_drawn = true;
                            continue;
                        }
                        append_staff_symbols(review, *crop, match->symbols, row.box, &item_systems);
                        target_drawn = target_drawn || match->target;
                    }
                    if (!target_drawn && symbol_it != symbols_by_index.end()) {
                        // 行元数据缺失时的保守回退：目标符号仍按目标子图帧画一次。
                        append_staff_symbols(review, *crop, *symbol_it->second,
                                             staff_frame_of(*crop), &item_systems);
                    }
                }
            }
        }
        if (stage == ReviewStage::kStaff) {
            source_pages[page_pos].page = std::move(review);
            source_pages[page_pos].item_systems = std::move(item_systems);
            source_ready[page_pos] = true;
            continue;
        }
        // purify 阶段：system band/core/rows 行线（与 purify dump 证据同 kind/颜色/标签）。
        if (stage == ReviewStage::kPurify) {
            for (const purify::ScoreSystem& system : page.systems) {
                add_item(common::ReviewItem{"system", system.band, "#1E88E5",
                                            "system " + std::to_string(system.index), std::nullopt,
                                            std::nullopt},
                         -1);
                add_item(common::ReviewItem{"crop", system.core, "#F28C28",
                                            "core " + std::to_string(system.index), std::nullopt,
                                            std::nullopt},
                         -1);
                for (const purify::RowLine& row : system.rows) {
                    for (const float line : row.lines) {
                        add_item(
                            common::ReviewItem{"staff_box",
                                               common::Rect{system.band.x,
                                                            static_cast<int>(std::lround(line)),
                                                            system.band.width, 1},
                                               "#9E9E9E", "", std::nullopt, std::nullopt},
                            -1);
                    }
                }
            }
        }
        // 白边已由净化层裁掉，页面即内容区，不再画 content 框；只保留接缝。
        for (int seam_y : page.seams) {
            const int system = meta == nullptr ? -1
                                               : seam_system_for_y(*meta, measures, page.index,
                                                                   page.image.height, seam_y);
            add_item(common::ReviewItem{"seam", common::Rect{0, seam_y, page.image.width, 1},
                                        "#FFD400", "S", std::nullopt, std::nullopt},
                     system);
        }
        if (meta != nullptr && stage != ReviewStage::kPurify) {
            add_signature_items(review, *meta, page.index, &item_systems);
            if (stage == ReviewStage::kSkeleton) {
                // skeleton 阶段：system band / rows 行线 / crop 框（measure 框随后绘制在最上层）。
                for (const skeleton::SystemLayout& layout : meta->systems) {
                    if (layout.page != page.index) {
                        continue;
                    }
                    add_item(common::ReviewItem{"system", layout.band, "#00A6D6", "", std::nullopt,
                                                std::nullopt},
                             layout.index);
                    for (const skeleton::SystemRow& row : layout.rows) {
                        for (const float line : row.lines) {
                            add_item(
                                common::ReviewItem{"staff_box",
                                                   common::Rect{layout.band.x,
                                                                static_cast<int>(std::lround(line)),
                                                                layout.band.width, 1},
                                                   "#9E9E9E", "", std::nullopt, std::nullopt},
                                layout.index);
                        }
                    }
                }
                if (found != crops_by_page.end()) {
                    for (const skeleton::MeasureCrop* crop : found->second) {
                        add_item(common::ReviewItem{"crop", crop->box, "#00FF66", "", std::nullopt,
                                                    std::nullopt},
                                 crop->system);
                    }
                }
            }
            if (found != crops_by_page.end()) {
                for (const skeleton::MeasureCrop* crop : found->second) {
                    // M<cell> 是显示格序号（下游按 cell 定位）；印刷号与多小节休止范围直接写在同一
                    // 标签里，避免把 M4 误读成印刷第 4 小节。
                    std::string label = "M" + std::to_string(crop->index);
                    if (crop->printed > 0 && crop->printed != crop->index) {
                        label += " p" + std::to_string(crop->printed);
                    }
                    if (crop->multi_rest_count > 1) {
                        label += " x" + std::to_string(crop->multi_rest_count);
                    }
                    const char* color = (crop->index % 2 == 1) ? "#FF4D4F" : "#40A9FF";
                    add_item(common::ReviewItem{"measure", crop->box, color, label, std::nullopt,
                                                std::nullopt},
                             crop->system);
                }
            }
            // 行末 courtesy 拍号（浅蓝框）；系统内换拍拍号由 signature_glyphs 画，避免双框。
            for (const skeleton::TimeSigEvent& event : meta->time_sig_events) {
                if (event.page != page.index + 1 ||
                    event.source != skeleton::TimeSigSource::kCourtesy) {
                    continue;
                }
                const std::string label =
                    event.beats > 0 && event.beat_type > 0
                        ? std::to_string(event.beats) + "/" + std::to_string(event.beat_type)
                        : "time?";
                add_item(common::ReviewItem{"time_signature", event.box, "#00B0FF", label,
                                            event.confidence, std::nullopt},
                         event.system);
            }
        }
        if (stage == ReviewStage::kMeasure && found != crops_by_page.end()) {
            for (const skeleton::MeasureCrop* crop : found->second) {
                const auto data_it = data_by_index.find(crop->index);
                const auto rest_it = rests_by_index.find(crop->index);
                append_measure_items(
                    review, *crop, data_it == data_by_index.end() ? nullptr : data_it->second,
                    rest_it == rests_by_index.end() ? nullptr : rest_it->second, &item_systems);
                // 多行：只补非目标行的 rests（目标行已由 MeasureResult 画过，避免重复）；
                // StaffRowSymbols.rests 是整格裁片帧，与目标 rests 同一偏移口径。
                const auto rows_it = rows_by_index.find(crop->index);
                if (rows_it != rows_by_index.end()) {
                    for (const measure::StaffRowSymbols* row : rows_it->second) {
                        if (row->target || !row->rests.has_value()) {
                            continue;
                        }
                        append_rest_items(review, *crop, *row->rests, false, &item_systems);
                        if (!row->rests->abstain.has_value()) {
                            continue;
                        }
                        // D7：非目标行的 rest abstain 不能静默隐藏；画行级框（skeleton 行框，页面
                        // 帧）并带行标签，避免与目标链的整格 abstain 重复。
                        for (const skeleton::MeasureRow& crop_row : crop->rows) {
                            if (crop_row.row_index != row->row_index) {
                                continue;
                            }
                            add_item(common::ReviewItem{"abstain", crop_row.box, "#FF3B30",
                                                        "abstain row" +
                                                            std::to_string(row->row_index) + ":" +
                                                            row->rests->abstain->reason,
                                                        std::nullopt, row->rests->abstain->reason},
                                     crop->system);
                            break;
                        }
                    }
                }
            }
        }
        source_pages[page_pos].page = std::move(review);
        source_pages[page_pos].item_systems = std::move(item_systems);
        source_ready[page_pos] = true;
    }
    return {std::move(source_pages), std::move(source_ready)};
}

} // namespace aiaomr::cli::review_detail
