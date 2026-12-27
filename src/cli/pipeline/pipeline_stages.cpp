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
// on_window：P 流式净化的页窗口回调（每攒满 run.window_pages 页或到尾页时调用一次；回调
// 内不 emit 事件，失败由调用方在收尾统一报错）。
std::optional<int> run_recognition_purify_stage(PipelineContext& context,
                                                const WindowCallback& on_window) {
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
    // 直接写 context.profiles：窗口回调（P 融合）在识别循环内就要用 profiles.front()
    // （识别提示/layout_rows），不能等循环结束后才 move 进来。
    context.profiles.reserve(context.image_paths.size());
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
    // 流式 P 的窗口起点（context.purified.pages 下标）；回调按页窗口逐窗消费。
    const std::size_t window_pages =
        static_cast<std::size_t>(run.window_pages > 0 ? run.window_pages : 1);
    int window_start = 0;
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
            context.profiles.push_back(recognized.take());
            const recognition::ImageProfile& profile = context.profiles.back();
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
            {
                // 与批量口径一致：P 的缩放下限取首个 profile（批量入口只用 profiles.front()）。
                // purify 桶只含 purify_append 本身；窗口回调里的 skeleton/staff/measure/dump
                // 各自计时，不能算进 purify（否则 purify 吞掉后续流水线且重复计时）。
                ScopedTimer purify_timer(timings, "purify");
                auto appended =
                    purify::purify_append(context.purified, std::move(page_image),
                                          context.profiles.front(), purify_options.value());
                if (!appended) {
                    return fail(appended.error(), run.json);
                }
            }
            // 窗口就绪（攒满 K 页或最后一页）：立刻交给窗口流水线，之后页图/裁片可释放。
            if (on_window) {
                const int page_count = static_cast<int>(context.purified.pages.size());
                const bool window_ready =
                    page_count - window_start >= static_cast<int>(window_pages) ||
                    index + 1 == context.image_paths.size();
                if (window_ready) {
                    const std::span<const purify::PurifiedPage> pages(
                        context.purified.pages.data() + window_start,
                        static_cast<std::size_t>(page_count - window_start));
                    on_window(pages, window_start);
                    window_start = page_count;
                }
            }
        } else {
            images.push_back(std::move(page_image));
        }
    }
    if (run.dump || run.review) {
        // 写出与识别分开计时：dump 是 I/O，不应掩盖识别本身的开销。
        ScopedTimer dump_timer(timings, "dump");
        for (std::size_t index = 0; index < context.profiles.size(); ++index) {
            if (auto written =
                    dump_layer_both(context, "recognition", dump_page_images(run),
                                    [&](const DumpOptions& options, bool) -> common::Result<void> {
                                        return recognition::dump(context.profiles[index],
                                                                 static_cast<int>(index), options);
                                    });
                !written) {
                return fail(written.error(), run.json);
            }
        }
    }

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

} // namespace aiaomr::cli
