#pragma once

// CLI 流水线各阶段的实现与共享运行状态；只允许 src/cli/ 内部 include。
// 对外入口仍是 options.cpp 的 run_command：它只做参数校验、阶段编排与事件收尾。
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../core/options.hpp"
#include "../review/review_page.hpp"
#include "../core/timing.hpp"

namespace aiaomr::cli {

// review 写/复制/索引失败记录：不阻断主产物，但必须进事件与退出码（A9）。
struct ReviewFailure {
    std::string stage; // purify/skeleton/staff/measure/write
    std::string
        operation; // write（PNG/annotations 画出/移动失败）/copy（gp 复制）/index（index 写）
    std::string message;
};

// 一次 run 的共享状态：只做阶段间传值与产物持有，不放业务判断。
// 生命周期由 run_command 持有，各阶段只接收引用。
struct PipelineContext {
    PipelineContext(const RunOptions& run_in, const common::Json& config_in,
                    const common::Json& explicit_config_in, StageTimings& timings_in,
                    std::chrono::steady_clock::time_point start)
        : run(run_in), config(config_in), explicit_config(explicit_config_in), timings(timings_in),
          run_start(start) {}
    PipelineContext(const PipelineContext&) = delete;
    PipelineContext& operator=(const PipelineContext&) = delete;

    const RunOptions& run;
    const common::Json& config;
    const common::Json& explicit_config; // 只含 --config 叠加键；类画像优先级判断用
    StageTimings& timings;
    std::chrono::steady_clock::time_point run_start; // total 计时起点
    std::string song;
    std::vector<std::filesystem::path> image_paths;
    std::filesystem::path dump_root;
    std::filesystem::path review_root;
    // index 落盘目录：review_root/<group>。assessment 与 single 各一份，互不覆盖。
    std::filesystem::path review_index_root;
    std::vector<recognition::ImageProfile> profiles;
    // review index 的 instrument 键：取 recognition 观察（--class 提示时为 stub/默认乐器）。
    std::string review_instrument() const {
        return profiles.empty() ? std::string{}
                                : std::string(common::instrument_name(profiles.front().instrument));
    }
    purify::PurifiedSet purified;
    std::optional<skeleton::SkeletonResult> skeleton;
    std::vector<measure::StaffSymbols> staff_symbols;
    // T19B：T17 read_measure_rows 逐 kept staff 行（含非目标轨；legacy rows 空则为空）。
    std::vector<measure::StaffRowSymbols> staff_rows;
    // 只由 review 路径（write_page_review/write_single_measure_review）的公开统计累计：
    // dump 内部渲染不计入，--no-review 时保持 0（P0-10/A8）。
    common::ReviewRenderStats review_stats;
    // review 写/复制/索引失败：逐条发 review.write_failed，收尾进 run.finished.review_errors。
    std::vector<ReviewFailure> review_errors;
};

// 页窗口流水线的 review 协调：逐窗 review 渲染/增量行重排 writer、写失败缓冲与阶段 flush。
// 只在 src/cli/ 内部使用（WindowPipeline 持有），不承载生产判定。
class WindowReviewCoordinator {
  public:
    explicit WindowReviewCoordinator(PipelineContext& context) : context_(context) {}

    // V full review：增量行重排 writer；调用方已做预检（所有页有图且有 systems）。
    void enable_row_relayout(ReviewStage stage);

    // 终审 review 分派：V full review 走增量行重排 writer；其余（P/S/回退单窗/minimal）走
    // write_review_window。view 是当前窗口的只读视图。
    void run_final(ReviewStage stage, const ReviewWindow& view, int page_offset);

    // 收尾增量行重排 writer：写最后一页目的 review 图并发布/合并 annotations。
    void finish_row_relayout();

    // --measure-index：窗口含该格时写单小节 staff review 图（传窗口裁片像素）。
    void write_single(const skeleton::MeasureCropWindow& window,
                      std::span<const measure::StaffSymbols> window_symbols);

    // 阶段收尾按 baseline 阶段位置发出已缓冲的 review.write_failed。
    void flush_failures(std::string_view stage);

    // 投影/前置校验等非写出错误：与写出失败同口径（置失败态、缓冲到阶段收尾）。
    void fail(ReviewStage stage, const std::string& message);

    bool failed() const {
        return review_failed_;
    }

  private:
    // review 写失败先缓冲，finish 在 baseline 对应阶段位置发出 review.write_failed。
    void buffer_failure(const std::string& stage, const std::string& operation,
                        const std::string& message);
    void append_row_relayout(ReviewStage stage, const ReviewWindow& view, int page_offset);
    void render_review(ReviewStage stage, const ReviewWindow& view);

    PipelineContext& context_;
    std::vector<ReviewFailure> pending_review_failures_;
    std::unique_ptr<RowRelayoutReviewWriter> row_relayout_writer_;
    ReviewStage row_relayout_stage_{ReviewStage::kMeasure};
    bool review_started_{false};
    bool review_failed_{false};
    bool use_row_relayout_{false};
};

// dump/review 分级判定（CLI 快路径）：full 保持现状；minimal/json 只写最小必需产物。
inline bool dump_page_images(const RunOptions& run) {
    return run.dump && run.dump_level == DumpLevel::kFull;
}
inline bool dump_crop_images(const RunOptions& run) {
    return run.dump && run.dump_level != DumpLevel::kJson;
}
// eval 只保留 assessment 必需的 measure_*.crop.png；staff/tab 子图不落盘（评测不用）。
inline bool dump_staff_tab_images(const RunOptions& run) {
    return dump_crop_images(run) && run.dump_level != DumpLevel::kEval;
}
inline bool review_png_full(const RunOptions& run) {
    return run.review && run.review_level == ReviewLevel::kFull;
}
inline bool review_minimal(const RunOptions& run) {
    return run.review && run.review_level == ReviewLevel::kMinimal;
}

// 是否需要在 review/dump 中重建整页图像（T3-b 起按需投影；T3-a 暂用 purify 保留页图）。
inline bool needs_page_images(const RunOptions& run) {
    return dump_page_images(run) || (run.review && run.until != "recognition");
}
// 页面 mask 只服务 --dump 的 annotations/systems 证据；review 不读 mask。
inline bool needs_page_mask(const RunOptions& run) { return run.dump; }

// review 图只输出 --until 停下的最后一个环节（后阶段图本身已叠加前阶段内容）：
// recognition 没有 review 产物；purify → purify、skeleton → skeleton、staff → staff、
// measure/write → measure。
inline ReviewStage review_final_stage(const RunOptions& run) {
    if (run.until == "purify") {
        return ReviewStage::kPurify;
    }
    if (run.until == "skeleton") {
        return ReviewStage::kSkeleton;
    }
    if (run.until == "staff") {
        return ReviewStage::kStaff;
    }
    return ReviewStage::kMeasure;
}

inline bool review_stage_is_final(const RunOptions& run, ReviewStage stage) {
    return review_final_stage(run) == stage;
}

// 单层 dump 双写：dump_root/<stage> 与 review_root/<group>/<song>/json 各一次。
// dump 写失败中止；review 写失败登记到 review_errors 并继续（否则收尾无法汇总
// review.write_failed/run.finished.review_errors）。
void record_review_failure(PipelineContext& context, std::string stage, std::string operation,
                           const std::string& message);

// dump/review 双写去重：两层产物是同一份 JSON 字节（层 dump 只依赖数据、不依赖目标目录；
// 例外：measure 的 audit.json 历来只进 dump 目录、不进 review/json）。先写 dump 目录一次，
// 再把本次新增/改写的 JSON 复制到 review/json，避免整层二次构建+序列化。
struct JsonFileStamp {
    std::filesystem::file_time_type mtime{};
    std::uintmax_t size{0};
};

inline std::map<std::string, JsonFileStamp> json_file_stamps(const std::filesystem::path& dir) {
    std::map<std::string, JsonFileStamp> stamps;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) {
        return stamps;
    }
    std::filesystem::recursive_directory_iterator it(
        dir, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    while (!ec && it != end) {
        std::error_code entry_ec;
        if (it->is_regular_file(entry_ec) && !entry_ec && it->path().extension() == ".json") {
            const auto size = it->file_size(entry_ec);
            const auto mtime = it->last_write_time(entry_ec);
            const auto rel = std::filesystem::relative(it->path(), dir, entry_ec);
            if (!entry_ec) {
                stamps[rel.generic_string()] = JsonFileStamp{mtime, size};
            }
        }
        it.increment(ec);
    }
    return stamps;
}

template <typename Write>
common::Result<void> dump_layer_both(PipelineContext& context, std::string_view stage, bool images,
                                     Write&& write) {
    const RunOptions& run = context.run;
    const std::filesystem::path dump_dir = context.dump_root / std::string(stage);
    const std::filesystem::path review_json_dir =
        std::filesystem::path(context.review_root) / run.review_group / context.song / "json";
    if (run.dump) {
        const auto before = json_file_stamps(dump_dir);
        if (auto written = write(common::DumpOptions{dump_dir, images, true}, false); !written) {
            return written;
        }
        if (run.review) {
            const auto after = json_file_stamps(dump_dir);
            std::error_code ec;
            std::filesystem::create_directories(review_json_dir, ec);
            if (ec) {
                record_review_failure(context, std::string(stage), "write",
                                      "cannot create review json dir: " + review_json_dir.string());
            } else {
                for (const auto& [name, stamp] : after) {
                    // audit 只进 dump 目录；review 侧历来不写 audit.json。
                    if (name == "audit.json") {
                        continue;
                    }
                    const auto previous = before.find(name);
                    if (previous != before.end() && previous->second.size == stamp.size &&
                        previous->second.mtime == stamp.mtime) {
                        continue;
                    }
                    std::error_code copy_ec;
                    std::filesystem::copy_file(dump_dir / name, review_json_dir / name,
                                               std::filesystem::copy_options::overwrite_existing,
                                               copy_ec);
                    if (copy_ec) {
                        record_review_failure(context, std::string(stage), "write",
                                              "cannot copy review json: " + name + ": " +
                                                  copy_ec.message());
                        break;
                    }
                }
            }
        }
        return {};
    }
    if (run.review) {
        if (auto written = write(common::DumpOptions{review_json_dir, false, true}, true);
            !written) {
            record_review_failure(context, std::string(stage), "write", written.error().message);
        }
    }
    return {};
}

// run.finished 的 review_errors 数组：[{stage,operation,message}]（空也输出）。
common::Json review_errors_json(const std::vector<ReviewFailure>& errors);

// 净化选项装配：类画像/配置/显式 flag + 来源标识与重排落盘目录；CLI 测试直接调用做类策略断言。
common::Result<purify::PurifyOptions> prepare_purify_options(PipelineContext& context,
                                                             recognition::InputClass cls);
// run.finished 收尾：同一份 timings 同时写 JSON 事件与 human stderr；返回退出码
// （--review 且存在 review 写/复制/索引失败时为 2，否则 0；review.render 仅 review 路径）。
int finish_event(PipelineContext& context, common::Json data);

// 阶段函数返回 optional<int>：nullopt 表示继续流水线；有值即本 run 的退出码
// （0 = --until 早退完成；非 0 = fail 的返回码，fail 已写好事件与 stderr）。
//
// 净化进度回调（P/auto→P 非 restack 流式）：每页 append 后调用，final_page=本页是最后一个输入。
// 回调只通知“有新增净化结果”，窗口按 PurifiedSet.systems 自行切分并在内部落盘/缓冲失败；
// restack 的页/系统在 purify_finish 后才完整，循环内不回调，由调用方在净化后 consume(true)。
using PurifyProgressCallback = std::function<void(bool final_page)>;

// recognition + purify；P/auto→P 非 restack 流式每页 append 后调用 on_progress（窗口流水线
// 由系统窗口/页闭合驱动）。purify 的 dump/report/review 不在这里写出（由 WindowPipeline 按
// 窗口/页闭合/收尾落盘）；until==recognition 在本函数内早退（不净化、不保留页图）。
std::optional<int> run_recognition_purify_stage(PipelineContext& context,
                                                const PurifyProgressCallback& on_progress = {});
// 窗口化实现（until 为 purify|skeleton|staff|measure|write 时进入）：P/auto→P 在识别净化
// 循环内逐窗融合；restack P 在 purify_finish 后按窗口消费；V/S/auto→V/S 批量净化后按 K 页
// 窗口消费；purify 的 dump/report/review 与各阶段事件在窗口/收尾按批处理顺序落盘与补发。
// 返回本 run 的退出码（成功/失败均在此收尾）。
int run_window_stages(PipelineContext& context);

} // namespace aiaomr::cli
