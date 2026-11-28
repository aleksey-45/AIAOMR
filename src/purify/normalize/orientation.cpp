#include "orientation.hpp"

#include "../internal/image_ops.hpp"

namespace aiaomr::purify::detail {

Result<common::Image> orient(const common::Image& image) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    return to_rgb(image);
}

}  // namespace aiaomr::purify::detail
