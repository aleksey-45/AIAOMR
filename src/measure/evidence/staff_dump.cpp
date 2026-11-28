#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

// staff 符号导出：只读中间产物，供逐字节回归与人工排查“某个符头为什么被拒”。
// 不写 timings/counts：它们每次运行都会变，写进去会让逐字节比对失效（那些走 staff.done）。

namespace aiaomr::measure {
namespace {

// 固定 4 位小数：float 直接转 double 会打出 0.10000000149 这类尾巴。
double round4(double value) { return std::lround(value * 10000.0) / 10000.0; }

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.width, rect.height});
}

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

}  // namespace

common::Json to_json(const StaffSymbols& symbols) {
    common::Json cell;
    cell["index"] = symbols.index;

    common::Json noteheads = common::Json::array();
    for (const NoteHead& head : symbols.noteheads) {
        common::Json node;
        node["box"] = rect_json(head.box);
        node["cx"] = round4(head.cx);
        node["cy"] = round4(head.cy);
        node["line_index"] = head.line_index;
        node["space_index"] = head.space_index;
        node["position"] = position_name(head.position);
        node["fill"] = fill_name(head.fill);
        node["width_deg"] = round4(head.width_deg);
        node["height_deg"] = round4(head.height_deg);
        node["angle_deg"] = round4(head.angle_deg);
        node["ellipse_width_deg"] = round4(head.ellipse_width_deg);
        node["ellipse_height_deg"] = round4(head.ellipse_height_deg);
        node["ellipse_angle_deg"] = round4(head.ellipse_angle_deg);
        node["aspect"] = round4(head.aspect);
        node["confidence"] = round4(head.confidence);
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
        node["box"] = rect_json(stem.box);
        node["x"] = round4(stem.x);
        node["y_top"] = round4(stem.y_top);
        node["y_bottom"] = round4(stem.y_bottom);
        node["up"] = stem.up;
        node["length_deg"] = round4(stem.length_deg);
        node["notehead_indices"] = stem.notehead_indices;
        node["beam_layers"] = stem.beam_layers;
        node["flag_hooks"] = stem.flag_hooks;
        node["confidence"] = round4(stem.confidence);
        stems.push_back(std::move(node));
    }
    cell["stems"] = std::move(stems);

    common::Json beams = common::Json::array();
    for (const BeamMark& beam : symbols.beams) {
        common::Json node;
        common::Json quad = common::Json::array();
        for (const common::PointF& point : beam.quad) {
            quad.push_back(common::Json::array({round4(point.x), round4(point.y)}));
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
        node["box"] = rect_json(flag.box);
        common::Json centerline = common::Json::array();
        for (const common::PointF& point : flag.centerline) {
            centerline.push_back(common::Json::array({round4(point.x), round4(point.y)}));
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
        node["box"] = rect_json(connector.box);
        common::Json points = common::Json::array();
        for (const common::PointF& point : connector.points) {
            points.push_back(common::Json::array({round4(point.x), round4(point.y)}));
        }
        node["points"] = std::move(points);
        connectors.push_back(std::move(node));
    }
    cell["connectors"] = std::move(connectors);

    common::Json accidentals = common::Json::array();
    for (const Accidental& accidental : symbols.accidentals) {
        common::Json node;
        node["box"] = rect_json(accidental.box);
        node["kind"] = accidental_kind_name(accidental.kind);
        node["notehead_index"] = accidental.notehead_index;
        node["center_x"] = round4(accidental.center_x);
        node["center_y"] = round4(accidental.center_y);
        node["confidence"] = round4(accidental.confidence);
        accidentals.push_back(std::move(node));
    }
    cell["accidentals"] = std::move(accidentals);

    common::Json dots = common::Json::array();
    for (const DotMark& dot : symbols.dots) {
        common::Json node;
        node["box"] = rect_json(dot.box);
        node["notehead_index"] = dot.notehead_index;
        node["center_x"] = round4(dot.center_x);
        node["center_y"] = round4(dot.center_y);
        node["confidence"] = round4(dot.confidence);
        dots.push_back(std::move(node));
    }
    cell["dots"] = std::move(dots);

    common::Json evidence = common::Json::array();
    for (const Evidence& item : symbols.evidence) {
        common::Json node;
        node["kind"] = item.kind;
        node["box"] = rect_json(item.box);
        node["confidence"] = round4(item.confidence);
        node["label"] = item.label;
        evidence.push_back(std::move(node));
    }
    cell["evidence"] = std::move(evidence);

    common::Json warnings = common::Json::array();
    for (const Warning& warning : symbols.warnings) {
        common::Json node;
        node["code"] = warning.code;
        node["message"] = warning.message;
        node["where"] = warning.where.has_value() ? rect_json(warning.where.value())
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
    json["schema_version"] = 4;
    json["layer"] = "staff";
    common::Json cells = common::Json::array();
    int noteheads = 0;
    int stems = 0;
    int beams = 0;
    int flags = 0;
    int connectors = 0;
    int accidentals = 0;
    int dots = 0;
    for (const StaffSymbols* cell : ordered) {
        noteheads += static_cast<int>(cell->noteheads.size());
        stems += static_cast<int>(cell->stems.size());
        beams += static_cast<int>(cell->beams.size());
        flags += static_cast<int>(cell->flags.size());
        connectors += static_cast<int>(cell->connectors.size());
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
                                   {"accidentals", accidentals},
                                   {"dots", dots}};
    json["cells"] = std::move(cells);
    return json;
}

void dump_staff(const std::vector<StaffSymbols>& symbols, const common::DumpOptions& options) {
    if (!options.json) {
        return;
    }
    std::error_code ignored;
    std::filesystem::create_directories(options.dir, ignored);
    std::ofstream stream(options.dir / "staff.json", std::ios::binary);
    if (!stream) {
        return;
    }
    stream << common::write_json_string(to_json_staff(symbols)) << "\n";
}

}  // namespace aiaomr::measure
