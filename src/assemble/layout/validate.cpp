#include "validate.hpp"

#include <span>

#include "aiaomr/assemble/api.hpp"
#include "tracks/validate.hpp"

namespace aiaomr::assemble {

ScoreValidation validate_score(const ScoreDocument& document) {
    return detail::validate_track_document(document, {});
}

ScoreValidation validate_score(const ScoreDocument& document,
                               std::span<const common::TrackId> write_tracks) {
    return detail::validate_track_document(document, write_tracks);
}

std::vector<std::string> validate_system_breaks(const ScoreDocument& document) {
    std::vector<std::string> errors;
    detail::validate_system_breaks(document, errors);
    return errors;
}

} // namespace aiaomr::assemble
