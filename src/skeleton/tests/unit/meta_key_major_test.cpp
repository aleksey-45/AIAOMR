// B5：skeleton 的调号只从升降号个数读 fifths；同调号可对应关系大小调，本层没有音符/调式
// 或临时记号证据，不猜大小调。已知 limitation：key_major 恒按默认 true 输出。这里锁定该
// 契约（不要把默认值误当推断结果，也不要在无证据时改推 minor）。
#include "catch_amalgamated.hpp"

#include "aiaomr/skeleton/api.hpp"
#include "../../api/internal.hpp"
#include "../../internal/header.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

TEST_CASE("skeleton meta: 调号只读升降号数，不推断大小调（limitation）", "[skeleton][meta]") {
    skeleton::SkeletonResult result;
    detail::HeaderRef ref;
    ref.measure = 1;
    detail::RowHeader row;
    row.kind = skeleton::RowKind::kStaff;
    row.key_fifths = -2;
    row.key_explicit = true;
    ref.header.rows.push_back(row);

    detail::finalize_meta(result, {ref});

    REQUIRE(result.meta.key.has_value());
    CHECK(result.meta.key->measure == 1);
    CHECK(result.meta.key->fifths == -2);
    // 两个降号既是 Bb 大调也是 G 小调；本层只有调号证据，保持默认 major=true。
    CHECK(result.meta.key->major);
    CHECK(result.meta.key_changes.empty());
}
