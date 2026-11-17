// M3c 真实页诊断（默认跳过）：AIAOMR_ASSESSMENT_DIR 设置时跑 P 三曲的 skeleton 裁片，
// 逐小节调 detect_rhythm，记录事件数/状态/原因分布，并把前若干小节的检测框画成 overlay
// 供人工对照。产物只写 AIAOMR_DIAG_OUT（未设置则不写文件），保证默认 ctest 离线不落盘。
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../../rhythm.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;
namespace fs = std::filesystem;

namespace {

fs::path env_path(const char* name) {
    const char* value = std::getenv(name);
    return value == nullptr ? fs::path{} : fs::path(value);
}

std::vector<fs::path> list_pages(const fs::path& images_dir) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(images_dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".png") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

int beats_per_measure(const skeleton::SkeletonResult& result, int measure_index) {
    int beats = 4;
    for (const skeleton::TimeSignature& signature : result.meta.time_signatures) {
        if (signature.measure <= measure_index && signature.beats > 0) {
            beats = signature.beats;
        }
    }
    return beats;
}

void draw_box(common::Image& image, const common::Rect& box, int r, int g, int b) {
    for (int y = box.y; y < box.y1(); ++y) {
        for (int x = box.x; x < box.x1(); ++x) {
            if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
                continue;
            }
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = static_cast<uint8_t>((pixel[0] + r) / 2);
            pixel[1] = static_cast<uint8_t>((pixel[1] + g) / 2);
            pixel[2] = static_cast<uint8_t>((pixel[2] + b) / 2);
        }
    }
}

void draw_overlay(const skeleton::MeasureCrop& crop, const measure::RhythmReport& report,
                  const fs::path& path) {
    common::Image image = crop.image;
    for (const measure::Evidence& evidence : report.evidence) {
        int r = 255;
        int g = 0;
        int b = 0;
        if (evidence.kind == "stem") {
            r = 30;
            g = 136;
            b = 229;
        } else if (evidence.kind == "beam") {
            r = 142;
            g = 36;
            b = 170;
        } else if (evidence.kind == "flag") {
            r = 216;
            g = 27;
            b = 96;
        } else if (evidence.kind == "rest") {
            r = 67;
            g = 160;
            b = 71;
        } else if (evidence.kind == "dot") {
            r = 253;
            g = 216;
            b = 53;
        } else if (evidence.kind == "tie") {
            r = 0;
            g = 172;
            b = 193;
        } else if (evidence.kind == "slur") {
            r = 0;
            g = 172;
            b = 193;
        }
        draw_box(image, evidence.box, r, g, b);
    }
    for (const measure::RhythmEvent& event : report.events) {
        const int r = event.rest ? 67 : 255;
        const int g = event.rest ? 160 : 0;
        const int b = event.rest ? 71 : 0;
        draw_box(image, event.head_box, r, g, b);
    }
    (void)common::encode_png(image, path);
}

std::string event_line(const measure::RhythmEvent& event) {
    std::string line;
    line += "x=" + std::to_string(event.x_center) + " tick=" + std::to_string(event.onset_tick) +
            " dur=" + std::to_string(event.duration_ticks);
    if (event.rest) {
        line += " rest";
    }
    if (event.dotted) {
        line += " dot";
    }
    if (event.beamed) {
        line += " beam";
    }
    line += " flags=" + std::to_string(event.flags);
    if (event.tie_in) {
        line += " tie_in";
    }
    if (event.tie_out) {
        line += " tie_out";
    }
    if (event.head_clipped) {
        line += " clipped_head";
    }
    return line;
}

struct UnitStats {
    std::string unit;
    int measures{0};
    int ok{0};
    int abstained{0};
    int unsupported{0};
    int events{0};
    int rests{0};
    int dotted{0};
    int beamed{0};
    int ties{0};
    int clipped_heads{0};
    std::map<std::string, int> reasons;
};

common::Json stats_json(const UnitStats& stats) {
    common::Json json;
    json["unit"] = stats.unit;
    json["measures"] = stats.measures;
    json["ok"] = stats.ok;
    json["abstained"] = stats.abstained;
    json["unsupported"] = stats.unsupported;
    json["events"] = stats.events;
    json["rests"] = stats.rests;
    json["dotted"] = stats.dotted;
    json["beamed"] = stats.beamed;
    json["ties"] = stats.ties;
    json["clipped_heads"] = stats.clipped_heads;
    common::Json reasons = common::Json::object();
    for (const auto& [reason, count] : stats.reasons) {
        reasons[reason] = count;
    }
    json["reasons"] = std::move(reasons);
    return json;
}

// 前若干小节写人工复核 overlay；只写有事件的 kOk 小节，最多 limit 个。
constexpr int kOverlayLimit = 16;

}  // namespace

TEST_CASE("rhythm assessment: P 三曲逐小节事件诊断", "[measure][rhythm][assessment]") {
    const fs::path assessment = env_path("AIAOMR_ASSESSMENT_DIR");
    const fs::path output = env_path("AIAOMR_DIAG_OUT");
    if (assessment.empty()) {
        SUCCEED("AIAOMR_ASSESSMENT_DIR 未设置，跳过真实页诊断");
        return;
    }
    for (const char* unit : {"night_dancer", "old_man_and_sea", "kletka"}) {
        CAPTURE(unit);
        const fs::path images_dir = assessment / "P" / unit / "images";
        REQUIRE(fs::is_directory(images_dir));
        const std::vector<fs::path> files = list_pages(images_dir);
        REQUIRE_FALSE(files.empty());

        std::vector<common::Image> frames;
        purify::PurifyOptions purify_options;
        purify_options.max_side_px = 8192;
        purify_options.enable_denoise = false;
        purify_options.min_deskew_deg = 2.0;
        for (const fs::path& file : files) {
            auto decoded = common::decode_image(file);
            REQUIRE(decoded.ok());
            frames.push_back(decoded.take());
            purify_options.source_ids.push_back(file.filename().string());
        }
        recognition::ImageProfile profile;
        profile.cls = recognition::InputClass::kP;
        const auto purified =
            purify::purify(std::span<const common::Image>(frames.data(), frames.size()), profile,
                           purify_options);
        REQUIRE(purified.ok());
        const auto built = skeleton::build_skeleton(purified.value(), skeleton::SkeletonOptions{});
        REQUIRE(built.ok());

        UnitStats stats;
        stats.unit = unit;
        common::Json measures = common::Json::array();
        std::string table;
        for (const skeleton::MeasureCrop& crop : built.value().measures) {
            ++stats.measures;
            measure::MeasureContext context;
            context.strings = built.value().meta.string_count > 0
                                  ? built.value().meta.string_count
                                  : static_cast<int>(crop.tab_lines.size());
            context.ticks_per_beat = 480;
            context.beats_per_measure = beats_per_measure(built.value(), crop.index);
            context.video_scale = false;
            const auto result = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg,
                                                       context, measure::ReadOptions{});
            if (!result.ok()) {
                // 真实裁片不该走到错误路径：记下来并让测试失败。
                UNSCOPED_INFO("unit=" << unit << " measure=" << crop.index
                                      << " error=" << result.error().message);
                FAIL("detect_rhythm returned error on real crop");
                continue;
            }
            const measure::RhythmReport& report = result.value();
            common::Json item;
            item["index"] = crop.index;
            item["printed"] = crop.printed;
            item["page"] = crop.page;
            item["multi_rest_count"] = crop.multi_rest_count;
            item["status"] = measure::to_json(report)["status"];
            item["reason"] = report.reason;
            item["duration_ticks_sum"] = report.duration_ticks_sum;
            item["bar_ticks"] = report.bar_ticks;
            common::Json events = common::Json::array();
            for (const measure::RhythmEvent& event : report.events) {
                events.push_back(measure::to_json(event));
            }
            item["events"] = std::move(events);
            common::Json evidence = common::Json::array();
            for (const measure::Evidence& entry : report.evidence) {
                evidence.push_back(common::Json{{"kind", entry.kind},
                                                {"box", common::Json::array({entry.box.x,
                                                                            entry.box.y,
                                                                            entry.box.x1(),
                                                                            entry.box.y1()})},
                                                {"confidence", entry.confidence}});
            }
            item["evidence"] = std::move(evidence);
            measures.push_back(std::move(item));

            table += "m" + std::to_string(crop.index) + " printed=" +
                     std::to_string(crop.printed) + " page=" + std::to_string(crop.page) +
                     " status=" + measure::to_json(report)["status"].get<std::string>();
            if (!report.reason.empty()) {
                table += " reason=" + report.reason;
            }
            table += " sum=" + std::to_string(report.duration_ticks_sum) + "/" +
                     std::to_string(report.bar_ticks) + " events=" +
                     std::to_string(report.events.size());
            for (const measure::RhythmEvent& event : report.events) {
                table += " [" + event_line(event) + "]";
            }
            table += "\n";

            if (report.status != measure::RhythmStatus::kOk) {
                ++(report.status == measure::RhythmStatus::kAbstain ? stats.abstained
                                                                   : stats.unsupported);
                stats.reasons[report.reason] += 1;
                continue;
            }
            ++stats.ok;
            stats.events += static_cast<int>(report.events.size());
            for (const measure::RhythmEvent& event : report.events) {
                stats.rests += event.rest ? 1 : 0;
                stats.dotted += event.dotted ? 1 : 0;
                stats.beamed += event.beamed ? 1 : 0;
                stats.ties += event.tie_in ? 1 : 0;
                stats.clipped_heads += event.head_clipped ? 1 : 0;
            }
        }
        // 一次单独重跑第一格，验证真实裁片上的确定性。
        if (!built.value().measures.empty()) {
            const skeleton::MeasureCrop& crop = built.value().measures.front();
            measure::MeasureContext context;
            context.strings = built.value().meta.string_count > 0
                                  ? built.value().meta.string_count
                                  : static_cast<int>(crop.tab_lines.size());
            context.ticks_per_beat = 480;
            context.beats_per_measure = beats_per_measure(built.value(), crop.index);
            const auto first = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg,
                                                      context, measure::ReadOptions{});
            const auto second = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg,
                                                       context, measure::ReadOptions{});
            REQUIRE(first.ok());
            REQUIRE(second.ok());
            CHECK(common::write_json_string(measure::to_json(first.value())) ==
                  common::write_json_string(measure::to_json(second.value())));
        }

        std::fprintf(stderr,
                     "[rhythm-assessment] unit=%s measures=%d ok=%d abstain=%d unsupported=%d "
                     "events=%d rests=%d dotted=%d beamed=%d ties=%d clipped=%d\n",
                     unit, stats.measures, stats.ok, stats.abstained, stats.unsupported,
                     stats.events, stats.rests, stats.dotted, stats.beamed, stats.ties,
                     stats.clipped_heads);
        std::string reasons;
        for (const auto& [reason, count] : stats.reasons) {
            reasons += reason + "=" + std::to_string(count) + " ";
        }
        std::fprintf(stderr, "[rhythm-assessment] reasons: %s\n", reasons.c_str());

        // 诊断只要求：P 三曲每曲都有可读小节（真实页不是空图/全弃权）。
        CHECK(stats.measures > 0);
        CHECK(stats.ok > 0);

        if (!output.empty()) {
            std::error_code ignored;
            fs::create_directories(output, ignored);
            std::ofstream summary(output / (std::string(unit) + ".rhythm_summary.json"),
                                  std::ios::binary);
            common::Json root;
            root["unit"] = unit;
            root["stats"] = stats_json(stats);
            root["measures"] = std::move(measures);
            summary << common::write_json_string(root) << "\n";
            std::ofstream table_stream(output / (std::string(unit) + ".rhythm_table.txt"),
                                       std::ios::binary);
            table_stream << table;
            // overlay 覆盖前若干显示格（含 abstain），供人工逐小节对照。
            int written = 0;
            for (const skeleton::MeasureCrop& crop : built.value().measures) {
                if (written >= kOverlayLimit) {
                    break;
                }
                measure::MeasureContext context;
                context.strings = built.value().meta.string_count > 0
                                      ? built.value().meta.string_count
                                      : static_cast<int>(crop.tab_lines.size());
                context.ticks_per_beat = 480;
                context.beats_per_measure = beats_per_measure(built.value(), crop.index);
                const auto result = measure::detect_rhythm(crop.image, crop.staff_lines, crop.deg,
                                                           context, measure::ReadOptions{});
                if (!result.ok()) {
                    continue;
                }
                char name[64];
                std::snprintf(name, sizeof(name), "rhythm_%03d.overlay.png", crop.index);
                draw_overlay(crop, result.value(), output / (std::string(unit) + "_" + name));
                ++written;
            }
        }
    }
}
