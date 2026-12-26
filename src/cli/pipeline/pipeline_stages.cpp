#include "pipeline_stages.hpp"

#include <chrono>
#include <future>
#include <iostream>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../core/events.hpp"
#include "../core/io.hpp"
#include "../review/review_index.hpp"
#include "../review/review_page.hpp"
#include "../core/timing.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::DumpOptions;
using common::ErrorCode;
using common::Image;
using common::Json;

void record_review_failure(PipelineContext& context, std::string stage, std::string operation,
                           const std::string& message) {
    ReviewFailure failure{std::move(stage), std::move(operation), message};
    emit_event(context.run.json, "review.write_failed",
               Json{{"stage", failure.stage},
                    {"operation", failure.operation},
                    {"message", failure.message}});
    std::cerr << "aiaomr: review: " << failure.stage << " " << failure.operation
              << " failed: " << failure.message << "\n";
    context.review_errors.push_back(std::move(failure));
}

Json review_errors_json(const std::vector<ReviewFailure>& errors) {
    Json array = Json::array();
    for (const ReviewFailure& error : errors) {
        array.push_back(Json{
            {"stage", error.stage}, {"operation", error.operation}, {"message", error.message}});
    }
    return array;
}

int finish_event(PipelineContext& context, Json data) {
    context.timings.set_total_ms(elapsed_ms(context.run_start));
    data["timings_ms"] = context.timings.to_json();
    // review.render 只在 --review 路径汇报；统计只来自 review 路径的 write_review 结果，
    // dump 内部为写证据图触发的渲染不计入（A8：不再读 common 内部全局、不再做差值扣除）。
    const double review_ms = context.review_stats.total_ms;
    const long long review_pages = context.review_stats.pages;
    const std::optional<Json> review =
        review_render_report(context.run.review, review_ms, review_pages);
    if (review.has_value()) {
        data["review_render_ms"] = (*review)["total_ms"];
        data["review_render_pages"] = (*review)["pages"];
        emit_event(context.run.json, "review.render", *review);
    }
    // review 写/复制/索引失败逐条事件已发；收尾汇总进 run.finished，并让退出码为写/工具失败 2。
    data["review_errors"] = review_errors_json(context.review_errors);
    emit_event(context.run.json, "run.finished", data);
    if (!context.run.json) {
        std::cerr << "timings: " << context.timings.to_line();
        if (review.has_value()) {
            std::cerr << " review.render=" << review_ms << "ms";
        }
        std::cerr << "\n";
    }
    if (context.run.review && !context.review_errors.empty()) {
        return kExitCodeWriteOrTool;
    }
    return kExitCodeOk;
}

// 净化选项装配：类画像/配置由 purify::resolve_for_class 解析，这里只叠加显式 CLI flag 与
// 来源标识/落盘目录（路径属于 CLI 编排）。
common::Result<purify::PurifyOptions> prepare_purify_options(PipelineContext& context,
                                                             recognition::InputClass cls) {
    auto loaded = purify::load_options(context.config);
    if (!loaded) {
        return loaded.error();
    }
    purify::PurifyOptions options =
        purify::resolve_for_class(loaded.take(), cls, context.explicit_config);
    const RunOptions& run = context.run;
    // --stitch-domain 只在显式给出时覆盖 config（未给时用 config 的 stitch_domain）。
    if (run.stitch_domain.has_value()) {
        const std::string& domain = *run.stitch_domain;
        options.stitch_domain = domain == "scan"        ? purify::StitchDomain::kScan
                                : domain == "video_row" ? purify::StitchDomain::kVideoRow
                                                        : purify::StitchDomain::kOrderedSequence;
    }
    // 系统行识别默认开启（无关闭 flag/键）；--detect-systems 仅兼容 no-op；--restack 仍隐含。
    options.restack = options.restack || run.restack;
    // 页面级 mask 只服务 dump/review 证据（下游层不读）；默认不产，省每页 1 B/px。
    options.keep_page_mask = run.dump || run.review;
    if (run.input_max_side_px > 0)
        options.input_max_side_px = run.input_max_side_px;
    if (run.page_max_side_px > 0)
        options.page_max_side_px = run.page_max_side_px;
    // 重排前的原页只在 dump/review 时落盘（不常驻内存），路径与 page_XXX.purified.png 同目录。
    if (options.restack && (dump_page_images(run) || review_png_full(run))) {
        options.original_png_dir =
            run.dump
                ? (context.dump_root / "purify").string()
                : (std::filesystem::path(context.review_root) / run.review_group / context.song)
                      .string();
    }
    options.source_ids.reserve(context.image_paths.size());
    for (const auto& path : context.image_paths) {
        options.source_ids.push_back(path.filename().string());
    }
    return options;
}

// recognition + purify：解码、识别、净化，以及两层的 dump/review 与 --until=recognition 早退。
std::optional<int> run_recognition_purify_stage(PipelineContext& context) {
    const RunOptions& run = context.run;
    StageTimings& timings = context.timings;

    auto recognition_options = recognition::load_options(context.config);
    if (!recognition_options) {
        return fail(recognition_options.error(), run.json);
    }
    recognition::RecognizeOptions recognize_options = recognition_options.take();
    recognize_options.provider = run.provider;
    // CLI 的 --stub-path 覆盖 config [recognition] stub_path；provider=deepseek 时该字段不参与。
    if (!run.stub_path.empty()) {
        recognize_options.stub_path = run.stub_path;
    }
    if (run.class_arg != "auto") {
        recognize_options.class_hint = parse_input_class(run.class_arg);
    }
    if (run.strings > 0) {
        recognize_options.string_count_hint = run.strings;
    }
    // CLI --rows 解析出的有效计划：无条件覆盖 recognition 观察（不合并/不补齐）；缓存仍只存
    // AI 观察（recognition 层负责），CLI 计划不进缓存也不参与缓存键。
    if (run.row_plan.has_value()) {
        recognize_options.row_plan_hint = *run.row_plan;
    }
    recognize_options.cache_dir = run.out / "cache" / "recognition";

    // 流式净化只对显式 --class P 生效：auto 的分类尚未确定，V/S 需要整批帧。
    // restack 需要全部页的边界才能重排，也必须走批量入口（否则流式到一半才报错）。
    std::optional<purify::PurifyOptions> purify_options;
    if (run.class_arg == "P" && run.until != "recognition") {
        auto prepared = prepare_purify_options(context, recognition::InputClass::kP);
        if (!prepared) {
            return fail(prepared.error(), run.json);
        }
        purify_options = prepared.take();
    }
    const bool stream_purify = purify_options.has_value() && !purify_options->restack;

    // 流式时每页解码后立刻释放；批量路径仍保留原图给一次性的 purify(span)。
    std::vector<Image> images;
    if (!stream_purify) {
        images.reserve(context.image_paths.size());
    }
    std::vector<recognition::ImageProfile> profiles;
    profiles.reserve(context.image_paths.size());
    // 流式 P：下一页在 worker 里预解码，与当前页 recognition+purify 重叠。worker 只返回
    // {Image, decode_ms, Error}；计时、报错、事件都在主线程，StageTimings 仍是单线程访问。
    struct DecodedPage {
        Image image;
        common::Error error;
        double decode_ms{0.0};
        bool ok{false};
    };
    const auto decode_page = [&](std::size_t page_index) {
        const auto start = std::chrono::steady_clock::now();
        auto decoded = common::decode_image(context.image_paths[page_index]);
        DecodedPage out;
        out.decode_ms = elapsed_ms(start);
        if (!decoded) {
            out.error = decoded.error();
            return out;
        }
        out.image = decoded.take();
        out.ok = true;
        return out;
    };
    std::future<DecodedPage> next_decode;
    for (std::size_t index = 0; index < context.image_paths.size(); ++index) {
        DecodedPage decoded_page = next_decode.valid() ? next_decode.get() : decode_page(index);
        if (!decoded_page.ok) {
            return fail(decoded_page.error, run.json);
        }
        timings.add("decode", decoded_page.decode_ms);
        Image page_image = std::move(decoded_page.image);
        if (stream_purify && index + 1 < context.image_paths.size()) {
            const std::size_t next_index = index + 1;
            next_decode =
                std::async(std::launch::async, [&, next_index] { return decode_page(next_index); });
        }
        {
            ScopedTimer recognition_timer(timings, "recognition");
            const auto page_start = std::chrono::steady_clock::now();
            auto recognized = recognition::recognize(page_image, recognize_options);
            const double page_ms = elapsed_ms(page_start);
            if (!recognized) {
                return fail(recognized.error(), run.json);
            }
            profiles.push_back(recognized.take());
            const recognition::ImageProfile& profile = profiles.back();
            const common::Json profile_json = recognition::to_json(profile);
            emit_event(run.json, "recognition.done",
                       Json{{"page", static_cast<int>(index) + 1},
                            {"class", std::string(recognition::input_class_name(profile.cls))},
                            {"rows", profile_json["rows"]},
                            {"row_plan", profile_json["row_plan"]},
                            {"provider", profile.provider},
                            {"confidence", profile.confidence},
                            {"duration_ms", page_ms}});
        }
        if (stream_purify) {
            // 与批量口径一致：P 的缩放下限取首个 profile（批量入口只用 profiles.front()）。
            ScopedTimer purify_timer(timings, "purify");
            auto appended = purify::purify_append(context.purified, std::move(page_image),
                                                  profiles.front(), purify_options.value());
            if (!appended) {
                return fail(appended.error(), run.json);
            }
        } else {
            images.push_back(std::move(page_image));
        }
    }
    if (run.dump || run.review) {
        // 写出与识别分开计时：dump 是 I/O，不应掩盖识别本身的开销。
        ScopedTimer dump_timer(timings, "dump");
        for (std::size_t index = 0; index < profiles.size(); ++index) {
            if (auto written = dump_layer_both(
                    context, "recognition", dump_page_images(run),
                    [&](const DumpOptions& options, bool) -> common::Result<void> {
                        return recognition::dump(profiles[index], static_cast<int>(index), options);
                    });
                !written) {
                return fail(written.error(), run.json);
            }
        }
    }
    context.profiles = std::move(profiles);

    if (run.until == "recognition") {
        // song 是 run.finished 的统一必填字段（各 --until 早退都带）。
        const int exit_code = finish_event(context, Json{{"song", context.song},
                                                         {"until", "recognition"},
                                                         {"pages", context.profiles.size()}});
        if (!run.json) {
            std::cout << "recognition: " << context.profiles.size()
                      << " page(s), song=" << context.song << "\n";
        }
        return exit_code;
    }

    if (context.profiles.front().cls == recognition::InputClass::kUnknown) {
        return fail(common::make_error(ErrorCode::kLowConfidence,
                                       "recognition returned Unknown class; pass --class P|V|S"),
                    run.json);
    }

    if (!purify_options.has_value()) {
        auto prepared = prepare_purify_options(context, context.profiles.front().cls);
        if (!prepared) {
            return fail(prepared.error(), run.json);
        }
        purify_options = prepared.take();
    }
    if (!stream_purify) {
        ScopedTimer purify_timer(timings, "purify");
        // V 批量走占用式入口：预处理/逐帧清洗原地移走帧，原始帧只在 raw-deskew 回退时
        // 按 image_paths 惰性重解码（不再保留原图 + 预处理/清洗帧两份）。
        const bool owned_video = context.profiles.front().cls == recognition::InputClass::kV;
        auto purified_result =
            owned_video ? purify::purify_owned(std::move(images),
                                               std::span<const fs::path>(context.image_paths),
                                               context.profiles.front(), purify_options.value())
                        : purify::purify(std::span<const Image>(images.data(), images.size()),
                                         context.profiles.front(), purify_options.value());
        if (!purified_result) {
            return fail(purified_result.error(), run.json);
        }
        context.purified = purified_result.take();
    }

    emit_event(run.json, "purify.done",
               Json{{"pages", context.purified.pages.size()},
                    {"warnings", context.purified.report.warnings.size()},
                    {"class", std::string(purify::purify_class_name(context.purified.report.cls))},
                    {"input_max_side_px",
                     purify_options.has_value() ? purify_options->input_max_side_px : 0},
                    {"page_max_side_px",
                     purify_options.has_value() ? purify_options->page_max_side_px : 0}});

    if (run.dump || run.review) {
        ScopedTimer dump_timer(timings, "dump");
        if (run.dump) {
            const fs::path stage = context.dump_root / "purify";
            if (auto written =
                    purify::dump(context.purified, DumpOptions{stage, dump_page_images(run), true});
                !written) {
                return fail(written.error(), run.json);
            }
            const auto written = write_text_file(
                stage / "report.json",
                common::write_json_string(purify::to_json(context.purified)) + "\n");
            if (!written) {
                return fail(written.error(), run.json);
            }
        }
        // 只输出 --until 停下的最后一个环节的 review 图：后阶段图已叠加前阶段内容。
        if (run.review && review_stage_is_final(run, ReviewStage::kPurify)) {
            const fs::path stage = fs::path(context.review_root) / run.review_group / context.song;
            auto rendered =
                write_page_review(context.purified, nullptr, nullptr, nullptr, nullptr,
                                  ReviewStage::kPurify, stage, review_minimal(run) ? 1 : 0);
            if (!rendered) {
                record_review_failure(context, "purify", "write", rendered.error().message);
            } else {
                context.review_stats.total_ms += rendered.value().total_ms;
                context.review_stats.pages += rendered.value().pages;
                if (auto indexed = update_review_index(context.review_index_root, run, context.song,
                                                       context.review_instrument(),
                                                       review_stages_through(ReviewStage::kPurify));
                    !indexed) {
                    record_review_failure(context, "purify", "index", indexed.error().message);
                }
            }
        }
    }
    return std::nullopt;
}

// skeleton：结构检测、skeleton dump/review 与 --until=skeleton 早退。
std::optional<int> run_skeleton_stage(PipelineContext& context) {
    const RunOptions& run = context.run;
    StageTimings& timings = context.timings;

    emit_event(run.json, "skeleton.started", Json{{"pages", context.purified.pages.size()}});
    auto skeleton_options_result = skeleton::load_options(context.config);
    if (!skeleton_options_result) {
        return fail(skeleton_options_result.error(), run.json);
    }
    skeleton::SkeletonOptions skeleton_options = skeleton_options_result.take();
    // staff/tab 子图只在 core/crops/full dump 或 review 需要；eval 仅写 measure crop；
    // 默认运行让 measure 按 box 现裁。
    skeleton_options.keep_crop_sub_images = dump_staff_tab_images(run) || review_png_full(run);
    skeleton_options.string_count_hint = context.profiles.front().string_count;
    // 旧 layout_rows 仅作 legacy 冲突提示：有效 row_plan 恰一个 pattern 时给（kDrop 行已被
    // T14 丢弃，只投影 kept 行）；多 pattern 由 T13 按 pattern 匹配，不产生伪 layout_conflict。
    const recognition::ImageProfile& first_profile = context.profiles.front();
    if (first_profile.row_plan.patterns.size() == 1) {
        for (const common::RowSpec& row : first_profile.row_plan.patterns.front().rows) {
            if (row.disposition == common::RowDisposition::kKeep) {
                skeleton_options.layout_rows.push_back(row.kind);
            }
        }
    }
    {
        ScopedTimer skeleton_timer(timings, "skeleton");
        auto skeleton_result = skeleton::build_skeleton(context.purified, skeleton_options);
        skeleton_timer.stop();
        if (!skeleton_result) {
            return fail(skeleton_result.error(), run.json);
        }
        context.skeleton.emplace(skeleton_result.take());
    }
    const skeleton::SkeletonResult& skeleton = context.skeleton.value();
    if (run.dump || run.review) {
        ScopedTimer dump_timer(timings, "dump");
        if (auto written =
                dump_layer_both(context, "skeleton", dump_crop_images(run),
                                [&](const DumpOptions& options, bool) -> common::Result<void> {
                                    return skeleton::dump(skeleton, options);
                                });
            !written) {
            return fail(written.error(), run.json);
        }
        if (run.review && review_stage_is_final(run, ReviewStage::kSkeleton)) {
            const fs::path stage = fs::path(context.review_root) / run.review_group / context.song;
            const std::size_t review_pages = review_minimal(run) ? 1 : 0;
            auto rendered = write_page_review(context.purified, &skeleton, nullptr, nullptr,
                                              nullptr, ReviewStage::kSkeleton, stage, review_pages);
            if (!rendered) {
                record_review_failure(context, "skeleton", "write", rendered.error().message);
            } else {
                context.review_stats.total_ms += rendered.value().total_ms;
                context.review_stats.pages += rendered.value().pages;
                if (auto indexed = update_review_index(
                        context.review_index_root, run, context.song, context.review_instrument(),
                        review_stages_through(ReviewStage::kSkeleton));
                    !indexed) {
                    record_review_failure(context, "skeleton", "index", indexed.error().message);
                }
            }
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
        const int exit_code = finish_event(context, Json{{"song", context.song},
                                                         {"until", "skeleton"},
                                                         {"systems", skeleton.meta.systems.size()},
                                                         {"cells", skeleton.measures.size()},
                                                         {"expanded_measures", expanded_measures}});
        if (!run.json) {
            std::cout << "skeleton: systems=" << skeleton.meta.systems.size()
                      << " cells=" << skeleton.measures.size() << " expanded=" << expanded_measures
                      << " warnings=" << skeleton.warnings.size() << "\n";
        }
        return exit_code;
    }
    return std::nullopt;
}

} // namespace aiaomr::cli
