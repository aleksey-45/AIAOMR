#include "events.hpp"

#include <iostream>
#include <utility>

namespace aiaomr::cli {

void emit_event(bool json_mode, const std::string& name, const common::Json& data) {
    if (!json_mode) {
        return;
    }
    common::Json event;
    event["event"] = name;
    event["data"] = data;
    std::cout << event.dump() << "\n";
}

int exit_code_for(const common::Error& error) {
    switch (error.code) {
    case common::ErrorCode::kToolError:
    case common::ErrorCode::kWriteFailed:
        return kExitCodeWriteOrTool;
    default:
        return kExitCodeRuntime;
    }
}

int exit_code_for_cli_parse(int cli11_exit_code) {
    return cli11_exit_code == 0 ? kExitCodeOk : kExitCodeBadArguments;
}

int fail(const common::Error& error, bool json_mode) {
    if (json_mode) {
        common::Json data;
        data["code"] = std::string(common::error_code_name(error.code));
        data["message"] = error.message;
        emit_event(true, "run.failed", data);
    }
    std::cerr << "aiaomr: " << common::error_code_name(error.code) << ": " << error.message << "\n";
    return exit_code_for(error);
}

int fail_bad_arguments(const std::string& message, bool json_mode) {
    if (json_mode) {
        emit_event(true, "run.failed",
                   common::Json{{"code", kBadArgumentsCode}, {"message", message}});
    }
    std::cerr << "aiaomr: " << kBadArgumentsCode << ": " << message << "\n";
    return kExitCodeBadArguments;
}

common::Json lossy_reasons_json(const std::vector<writers::LossyReason>& reasons) {
    common::Json array = common::Json::array();
    for (const writers::LossyReason& reason : reasons) {
        array.push_back(common::Json{{"code", reason.code}, {"message", reason.message}});
    }
    return array;
}

std::optional<common::Json> review_render_report(bool review_requested, double total_ms,
                                                 long long pages) {
    if (!review_requested || total_ms <= 0.0) {
        return std::nullopt;
    }
    return common::Json{{"total_ms", total_ms}, {"pages", pages}};
}

} // namespace aiaomr::cli
