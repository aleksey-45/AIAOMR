#include "aiaomr/common/api.hpp"

namespace aiaomr::common {

std::string_view error_code_name(ErrorCode code) {
    switch (code) {
        case ErrorCode::kNone: return "E_NONE";
        case ErrorCode::kInputError: return "E_INPUT";
        case ErrorCode::kProcessingError: return "E_PROCESSING";
        case ErrorCode::kToolError: return "E_TOOL";
        case ErrorCode::kNotImplemented: return "E_NOT_IMPLEMENTED";
        case ErrorCode::kImageInvalid: return "E_IMAGE_INVALID";
        case ErrorCode::kVlmUnavailable: return "E_VLM_UNAVAILABLE";
        case ErrorCode::kVlmSchema: return "E_VLM_SCHEMA";
        case ErrorCode::kLowConfidence: return "E_LOW_CONFIDENCE";
        case ErrorCode::kPurifyFailed: return "E_PURIFY_FAILED";
        case ErrorCode::kSkeletonFailed: return "E_SKELETON_FAILED";
        case ErrorCode::kMeasureFailed: return "E_MEASURE_FAILED";
        case ErrorCode::kWriteFailed: return "E_WRITE";
        case ErrorCode::kConfigError: return "E_CONFIG_ERROR";
    }
    return "E_UNKNOWN";
}

Error make_error(ErrorCode code, std::string message) {
    return Error{code, std::move(message)};
}

}  // namespace aiaomr::common
