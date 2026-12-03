#include "events.hpp"

#include <iostream>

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

int fail(const common::Error& error, bool json_mode) {
    if (json_mode) {
        common::Json data;
        data["code"] = std::string(common::error_code_name(error.code));
        data["message"] = error.message;
        emit_event(true, "run.failed", data);
    }
    std::cerr << "aiaomr: " << common::error_code_name(error.code) << ": " << error.message
              << "\n";
    return (error.code == common::ErrorCode::kToolError ||
            error.code == common::ErrorCode::kWriteFailed)
               ? 2
               : 1;
}

}  // namespace aiaomr::cli
