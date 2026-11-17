#pragma once

// measure 层公共 API（M3 实现）：机械读 TAB 小节。
// 当前只有契约与未实现桩，供 CLI 编译与后续里程碑接线。

#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure {

using common::Result;

struct Beat {
    int tick{0};
    int duration_ticks{0};
    bool rest{false};
    std::vector<int> strings;
    std::vector<int> frets;
};

struct Evidence {
    std::string kind;
    common::Rect box;
    double confidence{0.0};
};

struct Abstain {
    std::string reason;
};

struct MeasureData {
    int index{0};
    std::vector<Beat> beats;
    std::vector<Evidence> evidence;
    std::optional<Abstain> abstain;
};

struct MeasureContext {
    int strings{0};
    int ticks_per_beat{0};
};

struct ReadOptions {
    bool enable_ai_review{false};
};

Result<MeasureData> read_measure(const skeleton::MeasureCrop& crop,
                                 const MeasureContext& context,
                                 const ReadOptions& options);

}  // namespace aiaomr::measure
