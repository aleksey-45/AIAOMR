// 回归：首个可读调号在中途（bar63 flat），开头仍是 C；之后无调号行回到 C。
// 旧逻辑把首个可读调号当全曲初始调号，导致 1-62 的 B 全部被 staff_pitch 降半音。
#include "catch_amalgamated.hpp"

#include <string>
#include <vector>

#include "aiaomr/skeleton/api.hpp"
#include "../../api/internal.hpp"
#include "../../internal/header.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

detail::HeaderRef make_header(int measure, int fifths, bool explicit_key) {
    detail::HeaderRef ref;
    ref.measure = measure;
    detail::RowHeader row;
    row.kind = aiaomr::common::RowKind::kStaff;
    row.key_fifths = fifths;
    row.key_major = true;
    row.key_explicit = explicit_key;
    ref.header.rows.push_back(row);
    return ref;
}

} // namespace

TEST_CASE("finalize_meta: key at bar63 is a change; unprinted key after it returns to C") {
    skeleton::SkeletonResult result;
    std::vector<detail::HeaderRef> headers;
    headers.push_back(make_header(1, 0, false));
    headers.push_back(make_header(63, -1, true));
    headers.push_back(make_header(67, 0, false));

    detail::finalize_meta(result, headers);

    REQUIRE(result.meta.key.has_value());
    CHECK(result.meta.key->measure == 1);
    CHECK(result.meta.key->fifths == 0);
    CHECK(result.meta.key_changes.size() == 2);
    CHECK(result.meta.key_changes[0].measure == 63);
    CHECK(result.meta.key_changes[0].fifths == -1);
    CHECK(result.meta.key_changes[1].measure == 67);
    CHECK(result.meta.key_changes[1].fifths == 0);
}
