#include "page_ops.hpp"

#include <algorithm>

namespace aiaomr::purify::detail {

int effective_max_side(int max_side_px) {
    if (max_side_px <= 0) {
        return 4096;
    }
    return std::clamp(max_side_px, 16, 20000);
}

int effective_max_pages(int max_pages) {
    if (max_pages <= 0) {
        return 64;
    }
    return std::clamp(max_pages, 1, 4096);
}

double effective_min_overlap(double min_overlap) {
    if (!(min_overlap > 0.0)) {
        return 0.05;
    }
    return std::clamp(min_overlap, 0.0, 0.49);
}

double effective_content_margin(double content_margin) {
    if (!(content_margin >= 0.0)) {
        return 0.01;
    }
    return std::clamp(content_margin, 0.0, 0.2);
}

}  // namespace aiaomr::purify::detail
