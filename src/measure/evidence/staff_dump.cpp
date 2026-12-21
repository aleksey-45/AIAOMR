#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"
#include "trace_json.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

// staff 符号导出：只读中间产物，供逐字节回归与人工排查“某个符头为什么被拒”。
// 不写 timings/counts：它们每次运行都会变，写进去会让逐字节比对失效（那些走 staff.done）。

namespace aiaomr::measure {
namespace {

const char* accidental_kind_name(AccidentalKind kind) {
    switch (kind) {
    case AccidentalKind::kSharp:
        return "sharp";
    case AccidentalKind::kFlat:
        return "flat";
    case AccidentalKind::kNatural:
        return "natural";
    }
    return "sharp";
}

const char* position_name(NoteHeadPosition position) {
    return position == NoteHeadPosition::kInSpace ? "in_space" : "on_line";
}

const char* fill_name(NoteHeadFill fill) {
    return fill == NoteHeadFill::kHollow ? "hollow" : "filled";
}

// B6：head 检查/placement trace 文件（只观测）；cells 按 index 升序，只列非空 trace。
// B6-2：顶层 rule_budgets 声明保留规则的观测预算（enforced=false）。
common::Json head_trace_json(const std::vector<StaffSymbols>& symbols) {
    std::vector<const StaffSymbols*> ordered;
    ordered.reserve(symbols.size());
    for (const StaffSymbols& cell : symbols) {
        ordered.push_back(&cell);
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const StaffSymbols* left, const StaffSymbols* right) {
                  return left->index < right->index;
              });
    std::vector<int> indexes;
    std::vector<const std::vector<DecisionTrace>*> traces;
    indexes.reserve(ordered.size());
    traces.reserve(ordered.size());
    for (const StaffSymbols* cell : ordered) {
        indexes.push_back(cell->index);
        traces.push_back(&cell->decision_trace);
    }
    return detail::decision_trace_file_json("head", indexes, traces);
}

} // namespace

common::Json to_json(const StaffSymbols& symbols) {
    common::Json cell;
    cell["index"] = symbols.index;

    common::Json noteheads = common::Json::array();
    for (const NoteHead& head : symbols.noteheads) {
        common::Json node;
        node["box"] = common::rect_size_to_json(head.box);
        node["cx"] = common::json_number(head.cx);
        node["cy"] = common::json_number(head.cy);
        node["line_index"] = head.line_index;
        node["space_index"] = head.space_index;
        node["position"] = position_name(head.position);
        node["fill"] = fill_name(head.fill);
        node["width_deg"] = common::json_number(head.width_deg);
        node["height_deg"] = common::json_number(head.height_deg);
        node["angle_deg"] = common::json_number(head.angle_deg);
        node["ellipse_width_deg"] = common::json_number(head.ellipse_width_deg);
        node["ellipse_height_deg"] = common::json_number(head.ellipse_height_deg);
        node["ellipse_angle_deg"] = common::json_number(head.ellipse_angle_deg);
        node["aspect"] = common::json_number(head.aspect);
        node["confidence"] = common::json_number(head.confidence);
        node["dotted"] = head.dotted;
        node["dot_count"] = head.dot_count;
        if (head.accidental.has_value()) {
            node["accidental"] = accidental_kind_name(head.accidental.value());
        }
        noteheads.push_back(std::move(node));
    }
    cell["noteheads"] = std::move(noteheads);

    common::Json stems = common::Json::array();
    for (const Stem& stem : symbols.stems) {
        common::Json node;
        node["box"] = common::rect_size_to_json(stem.box);
        node["x"] = common::json_number(stem.x);
        node["y_top"] = common::json_number(stem.y_top);
        node["y_bottom"] = common::json_number(stem.y_bottom);
        node["up"] = stem.up;
        node["length_deg"] = common::json_number(stem.length_deg);
        node["notehead_indices"] = stem.notehead_indices;
        node["beam_layers"] = stem.beam_layers;
        node["flag_hooks"] = stem.flag_hooks;
        node["confidence"] = common::json_number(stem.confidence);
        stems.push_back(std::move(node));
    }
    cell["stems"] = std::move(stems);

    common::Json beams = common::Json::array();
    for (const BeamMark& beam : symbols.beams) {
        common::Json node;
        common::Json quad = common::Json::array();
        for (const common::PointF& point : beam.quad) {
            quad.push_back(
                common::Json::array({common::json_number(point.x), common::json_number(point.y)}));
        }
        node["quad"] = std::move(quad);
        node["layer"] = beam.layer;
        node["stems"] = beam.stems;
        beams.push_back(std::move(node));
    }
    cell["beams"] = std::move(beams);

    common::Json flags = common::Json::array();
    for (const FlagMark& flag : symbols.flags) {
        common::Json node;
        node["stem_index"] = flag.stem_index;
        node["hook_index"] = flag.hook_index;
        node["box"] = common::rect_size_to_json(flag.box);
        common::Json centerline = common::Json::array();
        for (const common::PointF& point : flag.centerline) {
            centerline.push_back(
                common::Json::array({common::json_number(point.x), common::json_number(point.y)}));
        }
        node["centerline"] = std::move(centerline);
        flags.push_back(std::move(node));
    }
    cell["flags"] = std::move(flags);

    common::Json connectors = common::Json::array();
    for (const ConnectorMark& connector : symbols.connectors) {
        common::Json node;
        node["kind"] = connector.kind;
        node["from_head"] = connector.from_head;
        node["to_head"] = connector.to_head;
        node["box"] = common::rect_size_to_json(connector.box);
        common::Json points = common::Json::array();
        for (const common::PointF& point : connector.points) {
            points.push_back(
                common::Json::array({common::json_number(point.x), common::json_number(point.y)}));
        }
        node["points"] = std::move(points);
        connectors.push_back(std::move(node));
    }
    cell["connectors"] = std::move(connectors);

    common::Json slides = common::Json::array();
    for (const StaffSlide& slide : symbols.slides) {
        common::Json node;
        node["from_head"] = slide.from_head;
        node["to_head"] = slide.to_head;
        node["box"] = common::rect_size_to_json(slide.box);
        common::Json points = common::Json::array();
        for (const common::PointF& point : slide.points) {
            points.push_back(
                common::Json::array({common::json_number(point.x), common::json_number(point.y)}));
        }
        node["points"] = std::move(points);
        slides.push_back(std::move(node));
    }
    cell["slides"] = std::move(slides);

    common::Json slide_pairs = common::Json::array();
    for (const StaffSlidePair& pair : symbols.slide_pairs) {
        common::Json node;
        node["kind"] =
            pair.kind == StaffSlidePairKind::kLegatoSlide ? "legato_slide" : "shift_slide";
        node["from_head"] = pair.from_head;
        node["to_head"] = pair.to_head;
        common::Json slide;
        slide["box"] = common::rect_size_to_json(pair.slide_box);
        common::Json slide_points = common::Json::array();
        for (const common::PointF& point : pair.slide_points) {
            slide_points.push_back(
                common::Json::array({common::json_number(point.x), common::json_number(point.y)}));
        }
        slide["points"] = std::move(slide_points);
        node["slide"] = std::move(slide);
        if (pair.arc_box.has_value()) {
            common::Json arc;
            arc["box"] = common::rect_size_to_json(pair.arc_box.value());
            common::Json arc_points = common::Json::array();
            for (const common::PointF& point : pair.arc_points) {
                arc_points.push_back(common::Json::array(
                    {common::json_number(point.x), common::json_number(point.y)}));
            }
            arc["points"] = std::move(arc_points);
            node["arc"] = std::move(arc);
        }
        slide_pairs.push_back(std::move(node));
    }
    cell["slide_pairs"] = std::move(slide_pairs);

    common::Json accidentals = common::Json::array();
    for (const Accidental& accidental : symbols.accidentals) {
        common::Json node;
        node["box"] = common::rect_size_to_json(accidental.box);
        node["kind"] = accidental_kind_name(accidental.kind);
        node["notehead_index"] = accidental.notehead_index;
        node["center_x"] = common::json_number(accidental.center_x);
        node["center_y"] = common::json_number(accidental.center_y);
        node["confidence"] = common::json_number(accidental.confidence);
        accidentals.push_back(std::move(node));
    }
    cell["accidentals"] = std::move(accidentals);

    common::Json dots = common::Json::array();
    for (const DotMark& dot : symbols.dots) {
        common::Json node;
        node["box"] = common::rect_size_to_json(dot.box);
        node["notehead_index"] = dot.notehead_index;
        node["center_x"] = common::json_number(dot.center_x);
        node["center_y"] = common::json_number(dot.center_y);
        node["confidence"] = common::json_number(dot.confidence);
        dots.push_back(std::move(node));
    }
    cell["dots"] = std::move(dots);

    common::Json evidence = common::Json::array();
    for (const Evidence& item : symbols.evidence) {
        common::Json node;
        node["kind"] = item.kind;
        node["box"] = common::rect_size_to_json(item.box);
        node["confidence"] = common::json_number(item.confidence);
        node["label"] = item.label;
        evidence.push_back(std::move(node));
    }
    cell["evidence"] = std::move(evidence);

    common::Json warnings = common::Json::array();
    for (const Warning& warning : symbols.warnings) {
        common::Json node;
        node["code"] = warning.code;
        node["message"] = warning.message;
        node["where"] = warning.where.has_value() ? common::rect_size_to_json(warning.where.value())
                                                  : common::Json(nullptr);
        warnings.push_back(std::move(node));
    }
    cell["warnings"] = std::move(warnings);
    return cell;
}

common::Json to_json_staff(const std::vector<StaffSymbols>& symbols) {
    // 按 index 升序，不依赖调用方传入顺序。
    std::vector<const StaffSymbols*> ordered;
    ordered.reserve(symbols.size());
    for (const StaffSymbols& cell : symbols) {
        ordered.push_back(&cell);
    }
    std::sort(ordered.begin(), ordered.end(),
              [](const StaffSymbols* left, const StaffSymbols* right) {
                  return left->index < right->index;
              });

    common::Json json;
    json["schema_version"] = 6;
    json["layer"] = "staff";
    common::Json cells = common::Json::array();
    int noteheads = 0;
    int stems = 0;
    int beams = 0;
    int flags = 0;
    int connectors = 0;
    int slides = 0;
    int slide_pairs = 0;
    int legato_slide_to = 0;
    int shift_slide_to = 0;
    int accidentals = 0;
    int dots = 0;
    for (const StaffSymbols* cell : ordered) {
        noteheads += static_cast<int>(cell->noteheads.size());
        stems += static_cast<int>(cell->stems.size());
        beams += static_cast<int>(cell->beams.size());
        flags += static_cast<int>(cell->flags.size());
        connectors += static_cast<int>(cell->connectors.size());
        slides += static_cast<int>(cell->slides.size());
        slide_pairs += static_cast<int>(cell->slide_pairs.size());
        for (const StaffSlidePair& pair : cell->slide_pairs) {
            if (pair.kind == StaffSlidePairKind::kLegatoSlide) {
                ++legato_slide_to;
            } else {
                ++shift_slide_to;
            }
        }
        accidentals += static_cast<int>(cell->accidentals.size());
        dots += static_cast<int>(cell->dots.size());
        cells.push_back(to_json(*cell));
    }
    json["summary"] = common::Json{{"cells", static_cast<int>(ordered.size())},
                                   {"noteheads", noteheads},
                                   {"stems", stems},
                                   {"beams", beams},
                                   {"flags", flags},
                                   {"connectors", connectors},
                                   {"slides", slides},
                                   {"slide_pairs", slide_pairs},
                                   {"legato_slide_to", legato_slide_to},
                                   {"shift_slide_to", shift_slide_to},
                                   {"accidentals", accidentals},
                                   {"dots", dots}};
    json["cells"] = std::move(cells);
    return json;
}

common::Result<void> dump_staff(const std::vector<StaffSymbols>& symbols,
                                const common::DumpOptions& options) {
    if (!options.json) {
        return {};
    }
    if (auto written = common::write_json_file(options.dir / "staff.json", to_json_staff(symbols));
        !written) {
        return written;
    }
    return common::write_json_file(options.dir / "head_decision_trace.json",
                                   head_trace_json(symbols));
}

} // namespace aiaomr::measure
