#include "review_index.hpp"

#include <array>
#include <chrono>
#include <system_error>
#include <thread>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "../core/io.hpp"
#include "../core/paths.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::Json;

namespace {

// 跨进程互斥：assessment --jobs>1 时多个 CLI 会同时更新同一个 index.json。
// 用目录创建作为原子锁；崩溃遗留的锁超过 30s 视为 stale 后清除。
class IndexFileLock {
  public:
    explicit IndexFileLock(fs::path path) : path_(std::move(path)) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        for (;;) {
            std::error_code ec;
            if (fs::create_directory(path_, ec)) {
                held_ = true;
                return;
            }
            if (ec && ec != std::errc::file_exists) {
                return;
            }
            std::error_code time_ec;
            const auto modified = fs::last_write_time(path_, time_ec);
            if (!time_ec &&
                fs::file_time_type::clock::now() - modified > std::chrono::seconds(30)) {
                fs::remove_all(path_, time_ec);
                continue;
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

    ~IndexFileLock() {
        if (held_) {
            std::error_code ec;
            fs::remove_all(path_, ec);
        }
    }

    IndexFileLock(const IndexFileLock&) = delete;
    IndexFileLock& operator=(const IndexFileLock&) = delete;

    bool held() const {
        return held_;
    }

  private:
    fs::path path_;
    bool held_{false};
};

} // namespace

ReviewStageInfo review_stage_info(ReviewStage stage) {
    switch (stage) {
    case ReviewStage::kPurify:
        return {"purify", "purify"};
    case ReviewStage::kSkeleton:
        return {"skeleton", "skeleton"};
    case ReviewStage::kStaff:
        return {"staff", "staff"};
    case ReviewStage::kMeasure:
        return {"measure", "measure"};
    }
    // 枚举只有上面四个值；兜底避免未初始化返回，值取 measure 老默认。
    return {"measure", "measure"};
}

const char* review_stage_name(ReviewStage stage) {
    return review_stage_info(stage).name;
}

const char* review_stage_layer(ReviewStage stage) {
    return review_stage_info(stage).layer;
}

std::vector<std::string> review_stages_through(ReviewStage stage) {
    // 流水线顺序；recognition 不是 review 阶段（没有 review 产物），只进 index 前缀。
    constexpr std::array<ReviewStage, 4> kReviewOrder{ReviewStage::kPurify, ReviewStage::kSkeleton,
                                                      ReviewStage::kStaff, ReviewStage::kMeasure};
    std::vector<std::string> stages{"recognition"};
    stages.reserve(kReviewOrder.size() + 1);
    for (const ReviewStage each : kReviewOrder) {
        stages.emplace_back(review_stage_info(each).name);
        if (each == stage) {
            break;
        }
    }
    return stages;
}

common::Result<void> update_review_index(const fs::path& root, const RunOptions& run,
                                         const std::string& entry_id, const std::string& instrument,
                                         const std::vector<std::string>& stages) {
    const fs::path index_path = root / "index.json";
    fs::path lock_path = index_path;
    lock_path += ".lock";
    const IndexFileLock lock(lock_path);
    if (!lock.held()) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "review index: timed out waiting for lock: " +
                                      lock_path.string());
    }
    Json index;
    if (fs::is_regular_file(index_path)) {
        if (auto parsed = common::parse_json_file(index_path); parsed) {
            index = parsed.value();
        }
    }
    if (!index.is_object()) {
        index = Json::object();
    }
    index["schema_version"] = 1;
    // 目录不再带 run 名，index 里单独记一个标签（--run-name 只影响这里）。
    index["run"] =
        run.review_name.empty() ? root.filename().string() : sanitize_run_name(run.review_name);
    index["timezone"] = "Asia/Shanghai";
    index["mode"] = run.review_group == "single" ? "single" : "assessment";
    if (!index.contains("units") || !index["units"].is_array()) {
        index["units"] = Json::array();
    }
    Json* target = nullptr;
    for (auto& unit : index["units"]) {
        if (unit.value("class", "") == run.review_group && unit.value("id", "") == entry_id &&
            unit.value("instrument", "") == instrument) {
            target = &unit;
            break;
        }
    }
    if (target == nullptr) {
        Json created;
        created["class"] = run.review_group;
        created["instrument"] = instrument;
        created["id"] = entry_id;
        created["stages"] = Json::array();
        index["units"].push_back(created);
        target = &index["units"].back();
    }
    for (const auto& stage : stages) {
        bool present = false;
        for (const auto& existing : (*target)["stages"]) {
            if (existing == stage) {
                present = true;
                break;
            }
        }
        if (!present) {
            (*target)["stages"].push_back(stage);
        }
    }
    if (auto written = write_text_file(index_path, common::write_json_string(index) + "\n");
        !written) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "review index: " + written.error().message);
    }
    return {};
}

} // namespace aiaomr::cli
