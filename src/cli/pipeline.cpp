#include "pipeline.hpp"

#include <iostream>
#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "config.hpp"
#include "events.hpp"
#include "io.hpp"
#include "paths.hpp"
#include "review_index.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::DumpOptions;
using common::ErrorCode;
using common::Image;
using common::Json;

namespace {

// GP5 内部 resolution：每四分音符 480 tick（M3 计划 §4.2 只支持 x/4 拍，拍号分母非 4 时
// 本映射会偏，M3 不承诺；P 三曲实测全为 4/4）。
constexpr int kGp5TicksPerBeat = 480;
constexpr int kDefaultBeatsPerMeasure = 4;

// 显示格 index 处的拍号分子：取 <= 该格的最新 TimeSignature（M2 用显示格编号），
// 无拍号时按 M3 基线 4/4（计划 §4.2）；不改变 skeleton 输出，只影响 M3 的小节自洽校验。
int beats_per_measure_at(const skeleton::SkeletonResult& skeleton, int measure_index) {
    int beats = kDefaultBeatsPerMeasure;
    for (const skeleton::TimeSignature& signature : skeleton.meta.time_signatures) {
        if (signature.measure > 0 && signature.measure <= measure_index &&
            signature.beats > 0) {
            beats = signature.beats;
        }
    }
    return beats;
}

// measure 层逐格结果的汇总计数；口径与 measure.json 的 summary 一致（事件/退出码用）。
struct MeasureCounts {
    int beats{0};
    int notes{0};
    int abstained{0};
};

MeasureCounts count_measures(const measure::MeasureResult& result) {
    MeasureCounts counts;
    for (const measure::MeasureData& data : result.measures) {
        counts.beats += static_cast<int>(data.beats.size());
        for (const measure::Beat& beat : data.beats) {
            counts.notes += static_cast<int>(beat.notes.size());
        }
        if (data.abstain.has_value()) {
            ++counts.abstained;
        }
    }
    return counts;
}

}  // namespace

int run_command(const RunOptions& run) {
    const Json config = load_merged_config(run.config);
    if (run.until != "recognition" && run.until != "purify" && run.until != "skeleton" &&
        run.until != "measure" && run.until != "write") {
        const common::Error error = common::make_error(
            ErrorCode::kInputError, "--until must be recognition|purify|skeleton|measure|write");
        return fail(error, run.json);
    }
    if (run.class_arg != "auto" && !parse_input_class(run.class_arg).has_value()) {
        const common::Error error =
            common::make_error(ErrorCode::kInputError, "--class must be auto|P|V|S");
        return fail(error, run.json);
    }

    std::vector<fs::path> image_paths = collect_images(run.input);
    if (image_paths.empty()) {
        return fail(common::make_error(ErrorCode::kInputError,
                                       "no images found under " + run.input.string()),
                    run.json);
    }

    const std::string song = run.song.empty()
                                 ? ascii_song_name(image_paths.front().stem().string())
                                 : ascii_song_name(run.song);
    const fs::path out_root = run.out;
    const fs::path dump_root = run.dump_dir.empty() ? out_root / "dump" : run.dump_dir;
    std::string review_root = run.review_root.string();
    if (run.review && review_root.empty()) {
        review_root = (fs::path("assessment") / "review" / timestamp_now()).string();
    }

    emit_event(run.json, "run.started",
               Json{{"input", run.input.string()},
                    {"song", song},
                    {"class", run.class_arg},
                    {"until", run.until},
                    {"provider", run.provider}});

    std::vector<Image> images;
    images.reserve(image_paths.size());
    for (const auto& path : image_paths) {
        if (auto decoded = common::decode_image(path); decoded) {
            images.push_back(decoded.take());
        } else {
            return fail(decoded.error(), run.json);
        }
    }

    auto recognition_options = recognition::load_options(config);
    if (!recognition_options) {
        return fail(recognition_options.error(), run.json);
    }
    recognition::RecognizeOptions recognize_options = recognition_options.take();
    recognize_options.provider = run.provider;
    if (run.class_arg != "auto") {
        recognize_options.class_hint = parse_input_class(run.class_arg);
    }
    if (run.strings > 0) {
        recognize_options.string_count_hint = run.strings;
    }
    recognize_options.cache_dir = run.out / "cache" / "recognition";
    std::vector<recognition::ImageProfile> profiles;
    profiles.reserve(images.size());
    for (std::size_t index = 0; index < images.size(); ++index) {
        auto recognized = recognition::recognize(images[index], recognize_options);
        if (!recognized) {
            return fail(recognized.error(), run.json);
        }
        profiles.push_back(recognized.take());
        const recognition::ImageProfile& profile = profiles.back();
        emit_event(run.json, "recognition.done",
                   Json{{"page", static_cast<int>(index) + 1},
                        {"class", std::string(recognition::input_class_name(profile.cls))},
                        {"rows", recognition::to_json(profile)["rows"]},
                        {"provider", profile.provider},
                        {"confidence", profile.confidence}});
        if (run.dump) {
            const fs::path stage = dump_root / "recognition";
            recognition::dump(profile, static_cast<int>(index), DumpOptions{stage, true, true});
        }
        if (run.review) {
            const fs::path stage = fs::path(review_root) / run.review_group / song;
            recognition::dump(profile, static_cast<int>(index), DumpOptions{stage, false, true});
        }
    }

    if (run.until == "recognition") {
        emit_event(run.json, "run.finished",
                   Json{{"until", "recognition"}, {"pages", images.size()}});
        if (!run.json) {
            std::cout << "recognition: " << images.size() << " page(s), song=" << song << "\n";
        }
        return 0;
    }

    if (profiles.front().cls == recognition::InputClass::kUnknown) {
        return fail(common::make_error(ErrorCode::kLowConfidence,
                                       "recognition returned Unknown class; pass --class P|V|S"),
                    run.json);
    }

    auto purify_options_result = purify::load_options(config);
    if (!purify_options_result) {
        return fail(purify_options_result.error(), run.json);
    }
    purify::PurifyOptions purify_options = purify_options_result.take();
    // V 默认走系统带拼接：视频截图有 UI 叠层和部分重叠，整帧 NCC 容易把重叠段拼重。
    const bool video_default = profiles.front().cls == recognition::InputClass::kV;
    purify_options.stitch_gaps = run.stitch_gaps || video_default;
    purify_options.clean_video_ui = run.stitch_gaps || video_default;
    purify_options.system_stitch = run.stitch_gaps || video_default;
    // P 扫描页通常很长；4096 长边会把五线和印刷号压到 1–3px，骨架无法稳定检测。
    // 骨架消费的 P 页保留 8192 长边（V/S 仍用配置里的 4096，避免改变拼页尺度）。
    if (profiles.front().cls == recognition::InputClass::kP) {
        if (purify_options.max_side_px < 8192) {
            purify_options.max_side_px = 8192;
        }
        // P 扫描的谱线很淡；median denoise 会把 1–2px 线抹掉，skeleton 无法检测。
        purify_options.enable_denoise = false;
        // 旧 deskew 估角在干净扫描上会把 -0.5° 噪声当倾斜；0.5° 旋转除插值变糊外
        // 没有实际收益。P 只处理 >2° 的明显倾斜，亚度级交给 skeleton 的线级兜底。
        purify_options.min_deskew_deg =
            std::max(purify_options.min_deskew_deg, 2.0);
    }
    purify_options.source_ids.reserve(image_paths.size());
    for (const auto& path : image_paths) {
        purify_options.source_ids.push_back(path.filename().string());
    }
    auto purified_result = purify::purify(std::span<const Image>(images.data(), images.size()),
                                          profiles.front(), purify_options);
    if (!purified_result) {
        return fail(purified_result.error(), run.json);
    }
    purify::PurifiedSet purified = purified_result.take();
    purified.report.output_pages = static_cast<int>(purified.pages.size());

    emit_event(run.json, "purify.done",
               Json{{"pages", purified.pages.size()},
                    {"warnings", purified.report.warnings.size()},
                    {"class", std::string(purify::purify_class_name(purified.report.cls))}});

    if (run.dump) {
        const fs::path stage = dump_root / "purify";
        purify::dump(purified, DumpOptions{stage, true, true});
        const auto written = write_text_file(
            stage / "report.json", common::write_json_string(purify::to_json(purified)) + "\n");
        if (!written) {
            return fail(written.error(), run.json);
        }
    }
    if (run.review) {
        const fs::path stage = fs::path(review_root) / run.review_group / song;
        purify::dump(purified, DumpOptions{stage, true, true});
        update_review_index(review_root, run, song, {"recognition", "purify"});
    }

    if (run.until == "skeleton" || run.until == "measure") {
        emit_event(run.json, "skeleton.started", Json{{"pages", purified.pages.size()}});
        auto skeleton_options_result = skeleton::load_options(config);
        if (!skeleton_options_result) {
            return fail(skeleton_options_result.error(), run.json);
        }
        skeleton::SkeletonOptions skeleton_options = skeleton_options_result.take();
        // V 类按输入 class 覆盖配置里的 video_scale（字形/位置带换视频尺度）。
        skeleton_options.video_scale = profiles.front().cls == recognition::InputClass::kV;
        auto skeleton_result = skeleton::build_skeleton(purified, skeleton_options);
        if (!skeleton_result) {
            return fail(skeleton_result.error(), run.json);
        }
        const skeleton::SkeletonResult& skeleton = skeleton_result.value();
        if (run.dump) {
            const fs::path stage = dump_root / "skeleton";
            skeleton::dump(skeleton, DumpOptions{stage, true, true});
            // S7 review 图（page systems/measures overlay、contact sheet、annotations）与 dump 共用目录。
            skeleton::review_dump(purified, skeleton, DumpOptions{stage, true, true});
        }
        if (run.review) {
            const fs::path stage = fs::path(review_root) / run.review_group / song;
            skeleton::dump(skeleton, DumpOptions{stage, false, true});
            skeleton::review_dump(purified, skeleton, DumpOptions{stage, true, true});
            if (run.until == "skeleton") {
                update_review_index(review_root, run, song,
                                    {"recognition", "purify", "skeleton"});
            }
        }
        int expanded_measures = 0;
        int printed_read = 0;
        for (const skeleton::MeasureCrop& measure : skeleton.measures) {
            expanded_measures += measure.multi_rest_count > 0 ? measure.multi_rest_count : 1;
            if (measure.printed > 0) {
                ++printed_read;
            }
        }
        emit_event(run.json, "skeleton.done",
                   Json{{"systems", skeleton.meta.systems.size()},
                        {"cells", skeleton.measures.size()},
                        {"expanded_measures", expanded_measures},
                        {"printed_read", printed_read},
                        {"warnings", skeleton.warnings.size()}});
        if (run.until == "skeleton") {
            emit_event(run.json, "run.finished",
                       Json{{"song", song}, {"until", "skeleton"},
                            {"systems", skeleton.meta.systems.size()},
                            {"cells", skeleton.measures.size()},
                            {"expanded_measures", expanded_measures}});
            if (!run.json) {
                std::cout << "skeleton: systems=" << skeleton.meta.systems.size()
                          << " cells=" << skeleton.measures.size()
                          << " expanded=" << expanded_measures
                          << " warnings=" << skeleton.warnings.size() << "\n";
            }
            return 0;
        }

        // ---- measure：逐显示格读 TAB 小节（多小节休止格不调 read_measure，展开归 M4）----
        auto measure_options_result = measure::load_options(config);
        if (!measure_options_result) {
            return fail(measure_options_result.error(), run.json);
        }
        measure::ReadOptions measure_options = measure_options_result.take();
        // AI 审核不在 M3 接线（计划 §0/§3）：配置写 true 也只记 warning，不调 AI。
        measure_options.enable_ai_review = false;
        emit_event(run.json, "measure.started", Json{{"cells", skeleton.measures.size()}});
        measure::MeasureResult measure_result;
        measure_result.measures.reserve(skeleton.measures.size());
        const bool want_frames = run.dump || run.review;
        if (want_frames) {
            measure_result.frames.reserve(skeleton.measures.size());
        }
        std::vector<int> failed_cells;
        failed_cells.reserve(skeleton.measures.size());
        for (const skeleton::MeasureCrop& crop : skeleton.measures) {
            measure::MeasureData data;
            if (crop.multi_rest_count > 1) {
                // 输入契约禁读多小节字段：M3 只给空 beats（不标 abstain、不复制裁片），展开归 M4。
                data.index = crop.index;
                data.expanded_index = crop.index;
            } else {
                measure::MeasureContext context;
                context.strings = skeleton.meta.string_count;
                context.ticks_per_beat = kGp5TicksPerBeat;
                context.beats_per_measure = beats_per_measure_at(skeleton, crop.index);
                context.video_scale = profiles.front().cls == recognition::InputClass::kV;
                auto measure_data = measure::read_measure(crop, context, measure_options);
                if (!measure_data) {
                    // 单格失败不阻塞整曲（计划 §3：全部不可读才 fatal）；stderr 记录原因。
                    failed_cells.push_back(crop.index);
                    std::cerr << "aiaomr: measure: cell " << crop.index << ": "
                              << common::error_code_name(measure_data.error().code) << ": "
                              << measure_data.error().message << "\n";
                    continue;
                }
                data = measure_data.take();
            }
            measure_result.measures.push_back(std::move(data));
            if (want_frames) {
                // 导出只接收小节级信息（图 + 相对线位）；不把 skeleton 结构传给 measure 层。
                measure_result.frames.push_back(measure::MeasureFrame{crop.index, crop.image});
            }
        }
        if (measure_result.measures.empty()) {
            return fail(common::make_error(ErrorCode::kMeasureFailed,
                                           "measure: no measure could be read"),
                        run.json);
        }
        const MeasureCounts counts = count_measures(measure_result);
        if (run.dump) {
            const fs::path stage = dump_root / "measure";
            measure::dump(measure_result, DumpOptions{stage, true, true});
        }
        if (run.review) {
            const fs::path stage = fs::path(review_root) / run.review_group / song;
            measure::review_dump(measure_result, DumpOptions{stage, true, true});
            update_review_index(review_root, run, song,
                                {"recognition", "purify", "skeleton", "measure"});
        }
        emit_event(run.json, "measure.done",
                   Json{{"cells", measure_result.measures.size()},
                        {"beats", counts.beats},
                        {"notes", counts.notes},
                        {"abstained", counts.abstained},
                        {"failures", failed_cells.size()}});
        emit_event(run.json, "run.finished",
                   Json{{"song", song}, {"until", "measure"},
                        {"cells", measure_result.measures.size()},
                        {"beats", counts.beats},
                        {"notes", counts.notes},
                        {"abstained", counts.abstained},
                        {"failures", failed_cells.size()}});
        if (!run.json) {
            std::cout << "measure: cells=" << measure_result.measures.size()
                      << " beats=" << counts.beats << " notes=" << counts.notes
                      << " abstained=" << counts.abstained
                      << " failures=" << failed_cells.size() << "\n";
        }
        return 0;
    }
    if (run.until != "purify") {
        return fail(common::make_error(ErrorCode::kNotImplemented,
                                       "later layers are not implemented yet (M4)"),
                    run.json);
    }

    emit_event(run.json, "run.finished",
               Json{{"song", song}, {"pages", purified.pages.size()}, {"until", "purify"}});
    if (!run.json) {
        std::cout << "run: song=" << song << " pages=" << purified.pages.size()
                  << " warnings=" << purified.report.warnings.size() << "\n";
    }
    return 0;
}

}  // namespace aiaomr::cli
