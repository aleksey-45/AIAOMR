#include "accidental_templates.hpp"

#include "accidental_template_data.inc"

namespace aiaomr::measure::detail::staff {

const GlyphTemplate& sharp_template() {
    static const GlyphTemplate kTemplate{kSharpW, kSharpH, kSharpRows};
    return kTemplate;
}

const GlyphTemplate& flat_template() {
    static const GlyphTemplate kTemplate{kFlatW, kFlatH, kFlatRows};
    return kTemplate;
}

const GlyphTemplate& natural_template() {
    static const GlyphTemplate kTemplate{kNaturalW, kNaturalH, kNaturalRows};
    return kTemplate;
}

}  // namespace aiaomr::measure::detail::staff
