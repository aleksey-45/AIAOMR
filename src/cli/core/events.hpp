#pragma once

#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::cli {

// 退出码契约（outline §CLI）：0 成功、1 输入/处理失败、2 写出/工具失败、3 参数错误。
// 参数错误（CLI11 解析失败/非法枚举/缺必填/非法 review 路径）统一 3，运行期失败按错误码区分。
inline constexpr int kExitCodeOk = 0;
inline constexpr int kExitCodeRuntime = 1;
inline constexpr int kExitCodeWriteOrTool = 2;
inline constexpr int kExitCodeBadArguments = 3;

// 参数错误在 run.failed 事件里的 code；与运行期 E_INPUT/E_WRITE 区分，脚本可据退出码 3 判定。
inline constexpr const char* kBadArgumentsCode = "E_BAD_ARGUMENTS";

void emit_event(bool json_mode, const std::string& name, const common::Json& data);

// 错误码 → 退出码：写出失败/工具失败 2，其余运行期失败 1。
int exit_code_for(const common::Error& error);

// CLI11 ParseError 的退出码 → 统一契约：help/version（0）保持 0，其余解析/校验错误都算参数错误 3。
int exit_code_for_cli_parse(int cli11_exit_code);

// 记录失败事件与 stderr 并返回 exit_code_for(error)。
int fail(const common::Error& error, bool json_mode);

// 参数错误统一退出 3：stderr 输出 E_BAD_ARGUMENTS；JSON 模式另发 run.failed 事件。
int fail_bad_arguments(const std::string& message, bool json_mode);

// write.done 与 run.finished 共用的 lossy_reasons 口径：始终输出 [{code,message}]
// 数组（空也输出）。
common::Json lossy_reasons_json(const std::vector<writers::LossyReason>& reasons);

// review.render 汇报口径：只有显式 --review 路径且实际发生 review 渲染（total_ms > 0）才汇报；
// dump 路径内部为写证据图而做的渲染不计入。返回 nullopt 表示不写字段、不发事件。
std::optional<common::Json> review_render_report(bool review_requested, double total_ms,
                                                 long long pages);

} // namespace aiaomr::cli
