#include "fallback.hpp"

namespace aiaomr::recognition::internal {

ImageProfile fallback_profile(const RecognizeOptions& options) {
    ImageProfile profile;
    profile.cls = InputClass::kP;
    profile.instrument = Instrument::kUnknown;
    profile.string_count = options.string_count_hint.value_or(0);
    profile.rows.clear();
    profile.confidence = 0.0;
    profile.provider = "fallback";
    profile.schema_version = std::string(kProfileSchemaVersion);
    return profile;
}

}  // namespace aiaomr::recognition::internal
