#pragma once

// 页窗口流水线的 review 协调：逐窗 review 渲染/增量行重排 writer、写失败缓冲与阶段 flush。
// 只在 src/cli/ 内部使用（WindowPipeline 持有），不承载生产判定。
#include <cstddef>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "pipeline_stages.hpp"
#include "../review/review_page.hpp"

namespace aiaomr::cli {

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

} // namespace aiaomr::cli
