#include "aiaomr/measure/api.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "../staff/rest_internal.hpp"

// 休止导出：rests.json + annotations.rests.json（颜色 #00FFFF，只描述字形，不画图）。

namespace aiaomr::measure {
namespace {

namespace fs = std::filesystem;

std::string label_of(const StaffRest& rest) {
    std::string label = "rest " + detail::rest::kind_name(rest.kind);
    if (rest.line_index >= 0) {
        label += " @L" + std::to_string(rest.line_index);
    }
    if (rest.full_bar) {
        label += " full";
    }
    if (rest.dotted) {
        label += " dotted";
    }
    return label;
}

}  // namespace

void dump_rests(const MeasureResult& result, const common::DumpOptions& options,
                std::string_view variant) {
    if (!options.json) {
        return;
    }
    std::error_code ignored;
    fs::create_directories(options.dir, ignored);
    const auto write_text = [&options](const fs::path& path, const std::string& text) {
        std::FILE* file = std::fopen(path.string().c_str(), "wb");
        if (file != nullptr) {
            std::fwrite(text.data(), 1, text.size(), file);
            std::fclose(file);
        }
    };
    write_text(options.dir / "rests.json",
               common::write_json_string(to_json_rests(result)) + "\n");

    common::Json annotations;
    annotations["schema_version"] = 1;
    annotations["layer"] = "measure";
    annotations["variant"] = std::string(variant);
    common::Json items = common::Json::array();
    int serial = 0;
    for (const RestData& data : result.rests) {
        for (const StaffRest& rest : data.rests) {
            ++serial;
            common::Json hooks = common::Json::array();
            for (const common::Rect& hook : rest.hook_boxes) {
                hooks.push_back(common::Json::array({hook.x, hook.y, hook.x1(), hook.y1()}));
            }
            common::Json dot_boxes = common::Json::array();
            for (const common::Rect& dot : rest.dot_boxes) {
                dot_boxes.push_back(common::Json::array({dot.x, dot.y, dot.x1(), dot.y1()}));
            }
            items.push_back(common::Json{
                {"id", "r" + std::to_string(serial)},
                {"kind", "rest"},
                {"measure", data.index},
                {"bbox", common::Json::array({rest.box.x, rest.box.y, rest.box.x1(), rest.box.y1()})},
                {"color", "#00FFFF"},
                {"label", label_of(rest)},
                {"confidence", rest.confidence},
                {"variant", std::string(variant)},
                {"hook_bboxes", std::move(hooks)},
                {"dot_bboxes", std::move(dot_boxes)},
                {"dotted", rest.dotted}});
        }
    }
    annotations["items"] = std::move(items);
    write_text(options.dir / "annotations.rests.json",
               common::write_json_string(annotations) + "\n");
}

}  // namespace aiaomr::measure
