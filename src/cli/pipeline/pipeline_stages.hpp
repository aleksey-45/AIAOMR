#pragma once

// CLI 流水线各阶段的实现与共享运行状态；只允许 src/cli/ 内部 include。
// 对外入口仍是 pipeline.hpp 的 run_command：它只做参数校验、阶段编排与事件收尾。
#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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

// 一次 run 的共享状态：只做阶段间传值与产物持有，不放业务判断。
// 生命周期由 run_command 持有，各阶段只接收引用。staff_by_index 的元素指向 staff_symbols
// 内部：staff_symbols 在 measure 阶段开始后不再增删，指针因此在 measure 期间保持有效。
struct PipelineContext {
    PipelineContext(const RunOptions& run_in, const common::Json& config_in,
                    StageTimings& timings_in, std::chrono::steady_clock::time_point start)
        : run(run_in), config(config_in), timings(timings_in), run_start(start) {}
    PipelineContext(const PipelineContext&) = delete;
    PipelineContext& operator=(const PipelineContext&) = delete;

    const RunOptions& run;
    const common::Json& config;
    StageTimings& timings;
    std::chrono::steady_clock::time_point run_start;   // total 计时起点
    std::string song;
    std::vector<std::filesystem::path> image_paths;
    std::filesystem::path dump_root;
    std::filesystem::path review_root;
    // index 落盘目录：review_root/<group>。assessment 与 single 各一份，互不覆盖。
    std::filesystem::path review_index_root;
    std::vector<recognition::ImageProfile> profiles;
    purify::PurifiedSet purified;
    std::optional<skeleton::SkeletonResult> skeleton;
    std::vector<measure::StaffSymbols> staff_symbols;
    std::map<int, const measure::StaffSymbols*> staff_by_index;
    // dump 路径内部为写证据图触发的 review 渲染（purify dump 会调 write_review）；
    // 只属于 dump 开销，从 review_render_ms/review.render 中扣除（P0-10）。
    double dump_review_render_ms{0.0};
    long long dump_review_render_pages{0};
};

// dump/review 分级判定（CLI 快路径）：full 保持现状；minimal/json 只写最小必需产物。
inline bool dump_page_images(const RunOptions& run) {
    return run.dump && run.dump_level == DumpLevel::kFull;
}
inline bool dump_crop_images(const RunOptions& run) {
    return run.dump && run.dump_level != DumpLevel::kJson;
}
inline bool review_png_full(const RunOptions& run) {
    return run.review && run.review_level == ReviewLevel::kFull;
}
inline bool review_minimal(const RunOptions& run) {
    return run.review && run.review_level == ReviewLevel::kMinimal;
}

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
// write(options, is_review) 返回 Result；任一次失败即中止（不再静默吞掉写盘错误）。
template <typename Write>
common::Result<void> dump_layer_both(PipelineContext& context, std::string_view stage, bool images,
                                     Write&& write) {
    const RunOptions& run = context.run;
    if (run.dump) {
        if (auto written =
                write(common::DumpOptions{context.dump_root / std::string(stage), images, true},
                      false);
            !written) {
            return written;
        }
    }
    if (run.review) {
        const std::filesystem::path dir = std::filesystem::path(context.review_root) /
                                          run.review_group / context.song / "json";
        if (auto written = write(common::DumpOptions{dir, false, true}, true); !written) {
            return written;
        }
    }
    return {};
}

// run.finished 收尾：同一份 timings 同时写 JSON 事件与 human stderr。
void finish_event(PipelineContext& context, common::Json data);

// 阶段函数返回 optional<int>：nullopt 表示继续流水线；有值即本 run 的退出码
// （0 = --until 早退完成；非 0 = fail 的返回码，fail 已写好事件与 stderr）。
std::optional<int> run_recognition_purify_stage(PipelineContext& context);
std::optional<int> run_skeleton_stage(PipelineContext& context);
std::optional<int> run_staff_stage(PipelineContext& context);
// measure 是流水线终点：成功时发出 run.finished 并返回 0，失败返回 fail 的退出码。
int run_measure_stage(PipelineContext& context);

}  // namespace aiaomr::cli
