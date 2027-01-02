#include "pipeline_stages.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../core/events.hpp"
#include "../review/review_index.hpp"
#include "../review/review_page.hpp"
#include "../core/timing.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::DumpOptions;
using common::ErrorCode;
using common::Image;
using common::Json;

namespace {

// V/S 批量并行解码的 worker 上限：AIAOMR_THREADS 显式给定时 min(n, hw)，默认 min(hw, 8)；
// 与 measure 单元格 / review 输出并行同口径，不超过页数（每页只解一次）。
std::size_t decode_worker_count(std::size_t pages) {
    const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
    unsigned budget = std::min(hardware, 8u);
    if (const char* env = std::getenv("AIAOMR_THREADS")) {
        char* end = nullptr;
        const long value = std::strtol(env, &end, 10);
        if (end != env && *end == '\0' && value > 0) {
            budget = std::min(static_cast<unsigned>(value), hardware);
        }
    }
    return std::min<std::size_t>(pages, std::max(1u, budget));
}

} // namespace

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
    // 页面级 mask 只服务 --dump 的 annotations/systems 证据（review 不读 mask）；默认不产，
    // 省每页 1 B/px。
    options.keep_page_mask = run.dump;
    // 零系统页无法由系统条投影：仅在 review/full dump 需要页证据时让 purify 保留其整页图。
    options.keep_page_images = needs_page_images(run);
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

// recognition + purify：解码、识别、净化与 recognition dump；until==recognition 早退时
// 不保留页图、不净化。purify 的 dump/report/review 与后续阶段事件在窗口化路径里由
// WindowPipeline 按窗口/收尾落盘与补发；本函数只发 recognition.done* 与 purify.done。
// on_progress：P 流式净化每页 append 后回调（非 restack；final_page=最后一个输入）。restack 的
// 页/系统在 purify_finish 后才完整，由调用方在净化后 consume(true)。回调内不 emit 事件；
// 失败由调用方缓冲并在收尾统一报错。
std::optional<int> run_recognition_purify_stage(PipelineContext& context,
                                                const PurifyProgressCallback& on_progress) {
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

    // 显式 --class P（含 restack）：识别循环内逐页 purify_append；restack 的布局/重排在
    // purify_finish 整批做一次。auto 在首屏 profile 判定为 P 后切同一路径；V/S/Unknown
    // 保留批量 purify_owned（跨帧拼接/滚动分段需要整批帧）。
    std::optional<purify::PurifyOptions> purify_options;
    if (run.class_arg == "P" && run.until != "recognition") {
        auto prepared = prepare_purify_options(context, recognition::InputClass::kP);
        if (!prepared) {
            return fail(prepared.error(), run.json);
        }
        purify_options = prepared.take();
    }
    bool streaming = purify_options.has_value();
    // until==recognition 不保留解码图（不预解码、不净化）；其余路径批量时保留原图给
    // purify_owned（占用式：产出页后输入帧释放）。
    const bool retain_images = run.until != "recognition";

    // 流式时每页解码后立刻释放；批量路径保留原图给一次性的 purify_owned。
    std::vector<Image> images;
    if (retain_images && !streaming) {
        images.reserve(context.image_paths.size());
    }
    // 直接写 context.profiles：窗口回调（P 融合）在识别循环内就要用 profiles.front()
    // （识别提示/layout_rows），不能等循环结束后才 move 进来。
    context.profiles.reserve(context.image_paths.size());
    // 流式 P：下一页在 worker 里预解码，与当前页 recognition+purify 重叠。worker 只返回
    // {Image, decode_ms, Error}；计时、报错、事件都在主线程，StageTimings 仍是单线程访问。
    // 批量路径同样提前 1 帧解码：全部原图本来就要保留到 purify，峰值不变；until==recognition
    // 不预解码、不保留。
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
    const std::size_t total_pages = context.image_paths.size();
    // 仅显式 V/S 或 auto 首屏判定为 V/S 的批量路径并行解码：这些路径本来就把全部帧保留到
    // purify_owned，并行只提前解码时刻，峰值不增加；P 流式与 --until recognition（不保留帧）
    // 仍走原有单页/顺序解码，避免额外内存。
    bool parallel_batch_decode =
        retain_images && !streaming && (run.class_arg == "V" || run.class_arg == "S");
    std::vector<std::future<DecodedPage>> parallel_decodes;
    std::size_t parallel_launch = 0;
    std::size_t decode_workers = 0;
    const auto start_parallel_decode = [&](std::size_t first_index) {
        parallel_batch_decode = true;
        decode_workers = decode_worker_count(total_pages);
        parallel_decodes.resize(total_pages);
        parallel_launch = first_index;
    };
    if (parallel_batch_decode) {
        start_parallel_decode(0);
    }
    const auto launch_parallel_decode = [&](std::size_t limit) {
        const std::size_t until = std::min(total_pages, limit);
        while (parallel_launch < until) {
            const std::size_t page_index = parallel_launch++;
            parallel_decodes[page_index] =
                std::async(std::launch::async, [&, page_index] { return decode_page(page_index); });
        }
    };
    std::future<DecodedPage> next_decode;
    for (std::size_t index = 0; index < total_pages; ++index) {
        const bool single_prefetch =
            retain_images && !parallel_batch_decode && (run.class_arg != "auto" || streaming);
        DecodedPage decoded_page;
        if (parallel_batch_decode) {
            // 保持至多 decode_workers 个未消费解码；按页序 get，首个解码错误仍按最早页报。
            launch_parallel_decode(index + decode_workers);
            decoded_page = parallel_decodes[index].get();
        } else {
            decoded_page = next_decode.valid() ? next_decode.get() : decode_page(index);
        }
        if (!decoded_page.ok) {
            return fail(decoded_page.error, run.json);
        }
        timings.add("decode", decoded_page.decode_ms);
        Image page_image = std::move(decoded_page.image);
        if (single_prefetch && index + 1 < total_pages) {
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
        // auto 首屏判定为 P：装配 P 类净化选项，切流式 append（restack 与否都流式；restack
        // 的布局/重排延迟到 purify_finish）。V/S/Unknown 不切，保持批量。
        if (!streaming && run.class_arg == "auto" && run.until != "recognition" &&
            !purify_options.has_value() &&
            context.profiles.back().cls == recognition::InputClass::kP) {
            auto prepared = prepare_purify_options(context, recognition::InputClass::kP);
            if (!prepared) {
                return fail(prepared.error(), run.json);
            }
            purify_options = prepared.take();
            streaming = true;
        }
        // auto 首屏判定为 V/S：后续页走批量并行解码（首屏已顺序解完；总帧数仍全部保留）。
        if (!streaming && run.class_arg == "auto" && retain_images && run.until != "recognition" &&
            !parallel_batch_decode &&
            (context.profiles.back().cls == recognition::InputClass::kV ||
             context.profiles.back().cls == recognition::InputClass::kS)) {
            start_parallel_decode(index + 1);
        }
        // auto→P 在首屏后才切流式：补上第 2 页的预取；后续循环仍按单页预取。
        if (streaming && !parallel_batch_decode && retain_images && !next_decode.valid() &&
            index + 1 < total_pages) {
            const std::size_t next_index = index + 1;
            next_decode =
                std::async(std::launch::async, [&, next_index] { return decode_page(next_index); });
        }
        bool purified_inline = false;
        if (streaming) {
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
            purified_inline = true;
            // 非 restack 流式：每页 append 后通知窗口流水线（系统窗口/页闭合由它自己维护）。
            // restack 的页 systems 尚待 purify_finish 重排，不能在循环内消费。
            if (on_progress && !purify_options->restack) {
                on_progress(index + 1 == context.image_paths.size());
            }
        }
        if (!purified_inline && retain_images) {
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
    if (streaming) {
        // P（含 restack）：append 已在循环内逐页做完；restack 的 apply_system_layout/重排整批
        // 做一次（purify_finish），输出与批量 purify 相同；非 restack 无需收尾。
        if (purify_options->restack) {
            ScopedTimer purify_timer(timings, "purify");
            auto finished = purify::purify_finish(context.purified, context.profiles.front(),
                                                  purify_options.value());
            if (!finished) {
                return fail(finished.error(), run.json);
            }
        }
    } else {
        ScopedTimer purify_timer(timings, "purify");
        // V/S/auto→V/S 批量：占用式入口把输入帧移入（原地预处理/逐帧清洗）；产出页后输入帧
        // 释放（V 的 raw-deskew 回退只在需要时按 image_paths 惰性重解码）。
        auto purified_result =
            purify::purify_owned(std::move(images), std::span<const fs::path>(context.image_paths),
                                 context.profiles.front(), purify_options.value());
        if (!purified_result) {
            return fail(purified_result.error(), run.json);
        }
        context.purified = purified_result.take();
        std::vector<Image>{}.swap(images);
    }

    emit_event(run.json, "purify.done",
               Json{{"pages", context.purified.pages.size()},
                    {"warnings", context.purified.report.warnings.size()},
                    {"class", std::string(purify::purify_class_name(context.purified.report.cls))},
                    {"input_max_side_px",
                     purify_options.has_value() ? purify_options->input_max_side_px : 0},
                    {"page_max_side_px",
                     purify_options.has_value() ? purify_options->page_max_side_px : 0}});
    return std::nullopt;
}

namespace {

fs::path review_dir_of(const PipelineContext& context) {
    return fs::path(context.review_root) / context.run.review_group / context.song;
}

} // namespace

void WindowReviewCoordinator::enable_row_relayout(ReviewStage stage) {
    row_relayout_stage_ = stage;
    use_row_relayout_ = true;
}

void WindowReviewCoordinator::buffer_failure(const std::string& stage, const std::string& operation,
                                             const std::string& message) {
    pending_review_failures_.push_back(ReviewFailure{stage, operation, message});
}

void WindowReviewCoordinator::flush_failures(std::string_view stage) {
    for (const ReviewFailure& failure : pending_review_failures_) {
        if (failure.stage == stage) {
            record_review_failure(context_, failure.stage, failure.operation, failure.message);
        }
    }
    pending_review_failures_.erase(
        std::remove_if(pending_review_failures_.begin(), pending_review_failures_.end(),
                       [stage](const ReviewFailure& failure) { return failure.stage == stage; }),
        pending_review_failures_.end());
}

void WindowReviewCoordinator::fail(ReviewStage stage, const std::string& message) {
    review_failed_ = true;
    buffer_failure(review_stage_name(stage), "write", message);
}

// 终审 review 分派：V full review 走增量行重排 writer；其余（P/S/回退单窗/minimal）走
// write_review_window（预检失败回退时 allow_row_relayout=true 复现旧整批口径）。
void WindowReviewCoordinator::run_final(ReviewStage stage, const ReviewWindow& view,
                                        int page_offset) {
    if (use_row_relayout_) {
        append_row_relayout(stage, view, page_offset);
        return;
    }
    render_review(stage, view);
}

// 增量行重排 writer：每窗追加本窗口 systems 的 rows/items；首窗/后续 annotations 与
// PNG 由 writer 按 baseline 整批字节增量写出。
void WindowReviewCoordinator::append_row_relayout(ReviewStage stage, const ReviewWindow& view,
                                                  int page_offset) {
    if (review_failed_) {
        return;
    }
    if (!row_relayout_writer_) {
        row_relayout_writer_ =
            std::make_unique<RowRelayoutReviewWriter>(stage, review_dir_of(context_));
        row_relayout_stage_ = stage;
    }
    auto rendered = row_relayout_writer_->append_window(view, page_offset);
    if (!rendered) {
        review_failed_ = true;
        buffer_failure(review_stage_name(stage), "write", rendered.error().message);
        return;
    }
    context_.review_stats.total_ms += rendered.value().total_ms;
    context_.review_stats.pages += rendered.value().pages;
}

// 收尾 writer：写最后一页目的 review 图并发布/合并 annotations；统计并入 review_stats。
void WindowReviewCoordinator::finish_row_relayout() {
    if (!row_relayout_writer_) {
        return;
    }
    if (review_failed_) {
        row_relayout_writer_.reset();
        return;
    }
    auto rendered = row_relayout_writer_->finish();
    row_relayout_writer_.reset();
    if (!rendered) {
        review_failed_ = true;
        buffer_failure(review_stage_name(row_relayout_stage_), "write", rendered.error().message);
        return;
    }
    context_.review_stats.total_ms += rendered.value().total_ms;
    context_.review_stats.pages += rendered.value().pages;
}

// 窗口 review（终审阶段；P/S/回退/minimal/purify）：full 每窗追加 annotations（首窗覆盖），
// minimal 只写首窗 1 页。首窗失败后停止后续窗口（不把后续 items 追加进缺失/不完整的
// annotations；失败已记录）。
void WindowReviewCoordinator::render_review(ReviewStage stage, const ReviewWindow& view) {
    const RunOptions& run = context_.run;
    if (review_failed_ || (review_minimal(run) && review_started_)) {
        return;
    }
    auto rendered = write_review_window(view, stage, review_dir_of(context_),
                                        review_minimal(run) ? 1 : 0, review_started_);
    review_started_ = true;
    if (!rendered) {
        review_failed_ = true;
        buffer_failure(review_stage_name(stage), "write", rendered.error().message);
        return;
    }
    context_.review_stats.total_ms += rendered.value().total_ms;
    context_.review_stats.pages += rendered.value().pages;
}

// --measure-index：窗口含该格时写单小节 staff review 图（传窗口裁片像素）。
void WindowReviewCoordinator::write_single(const skeleton::MeasureCropWindow& window,
                                           std::span<const measure::StaffSymbols> window_symbols) {
    const RunOptions& run = context_.run;
    const fs::path stage = review_dir_of(context_);
    for (std::size_t position = 0; position < window.measures.size(); ++position) {
        const skeleton::MeasureCrop& crop = window.measures[position];
        if (crop.index != run.measure_index) {
            continue;
        }
        for (const measure::StaffSymbols& symbols : window_symbols) {
            if (symbols.index != crop.index) {
                continue;
            }
            auto single = write_single_measure_review(
                crop, window.images[position], symbols,
                stage / ("measure_" + std::to_string(crop.index) + ".staff.review.png"));
            if (!single) {
                buffer_failure("staff", "write",
                               "measure_" + std::to_string(crop.index) + ": " +
                                   single.error().message);
            } else {
                context_.review_stats.total_ms += single.value().total_ms;
                context_.review_stats.pages += single.value().pages;
            }
            break;
        }
    }
}

} // namespace aiaomr::cli
