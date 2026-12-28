#include "window_review.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../review/review_index.hpp"

namespace aiaomr::cli {

namespace fs = std::filesystem;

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
