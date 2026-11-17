#pragma once

#include <string>

#include "aiaomr/common/api.hpp"

namespace aiaomr::cli {

void emit_event(bool json_mode, const std::string& name, const common::Json& data);
int fail(const common::Error& error, bool json_mode);

}  // namespace aiaomr::cli
