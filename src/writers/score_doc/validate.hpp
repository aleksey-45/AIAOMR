#pragma once

// writers/score_doc 内部：写层 ScoreDocument 校验（结构/范围/时值合计/空拍），只消费值对象。
// 只在 writers 内部使用。

#include <string>
#include <vector>

#include "aiaomr/writers/api.hpp"

namespace aiaomr::writers::detail {

// 返回校验错误（空 = 可写）；warning 是人读降级记录，lossy_reasons 是结构化保真损失。
std::vector<std::string> validate_document(const ScoreDocument& document,
                                           std::vector<std::string>& warnings,
                                           std::vector<LossyReason>& lossy_reasons,
                                           int& incomplete_beats);

} // namespace aiaomr::writers::detail
