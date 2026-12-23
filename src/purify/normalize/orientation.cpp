#include "orientation.hpp"

#include "../internal/image_ops.hpp"

namespace aiaomr::purify::detail {

Result<common::Image> orient(common::Image image) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    if (image.channels == 3) {
        return image;
    }
    return to_rgb(image);
}

}  // namespace aiaomr::purify::detail
