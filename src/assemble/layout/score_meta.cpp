#include "score_meta.hpp"

namespace aiaomr::assemble::detail {

skeleton::KeySignature effective_key(const skeleton::ScoreMeta& meta, int display_index) {
    skeleton::KeySignature key;
    key.measure = 1;
    key.fifths = 0;
    key.major = true;
    if (meta.key.has_value()) {
        key = *meta.key;
    }
    for (const skeleton::KeySignature& change : meta.key_changes) {
        if (change.measure <= 0) {
            continue;
        }
        if (change.measure > display_index) {
            break;
        }
        key = change;
    }
    return key;
}

} // namespace aiaomr::assemble::detail
