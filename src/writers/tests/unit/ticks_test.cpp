// A5：tick 数学单源（score_doc/ticks.hpp）对拍 —— 写层校验与 rhythm 共用同一份时值/小节 tick。
#include "catch_amalgamated.hpp"

#include "aiaomr/writers/api.hpp"
#include "../../score_doc/rhythm_internal.hpp"

namespace writers = aiaomr::writers;
namespace detail = aiaomr::writers::detail;

TEST_CASE("writers tick: duration/measure 单源与旧公式一致", "[writers][ticks]") {
    CHECK(detail::kTicksPerQuarter == 960);

    CHECK(detail::duration_ticks(writers::DurationValue::kWhole, false) == 3840);
    CHECK(detail::duration_ticks(writers::DurationValue::kHalf, false) == 1920);
    CHECK(detail::duration_ticks(writers::DurationValue::kQuarter, false) == 960);
    CHECK(detail::duration_ticks(writers::DurationValue::kEighth, false) == 480);
    CHECK(detail::duration_ticks(writers::DurationValue::kSixteenth, false) == 240);
    CHECK(detail::duration_ticks(writers::DurationValue::kThirtySecond, false) == 120);
    CHECK(detail::duration_ticks(writers::DurationValue::kSixtyFourth, false) == 60);
    // 附点 = 原值 * 3 / 2（整数运算顺序与旧实现一致）。
    CHECK(detail::duration_ticks(writers::DurationValue::kHalf, true) == 2880);
    CHECK(detail::duration_ticks(writers::DurationValue::kQuarter, true) == 1440);
    CHECK(detail::duration_ticks(writers::DurationValue::kEighth, true) == 720);
    CHECK(detail::duration_ticks(writers::DurationValue::kSixteenth, true) == 360);

    CHECK(detail::measure_ticks(4, 4) == 3840);
    CHECK(detail::measure_ticks(3, 4) == 2880);
    CHECK(detail::measure_ticks(7, 8) == 3360);
    CHECK(detail::measure_ticks(5, 4) == 4800);
    CHECK(detail::measure_ticks(12, 8) == 5760);
    // 非整数 tick 拍号返回 0，由调用方退回 4/4 默认或报 E_WRITE；
    // 4/3 的每拍 tick 仍是整数（3840/3=1280），所以可表达。
    CHECK(detail::measure_ticks(3, 7) == 0);
    CHECK(detail::measure_ticks(4, 3) == 5120);
    CHECK(detail::measure_ticks(0, 4) == 0);
    CHECK(detail::measure_ticks(4, 0) == 0);

    CHECK(detail::bar_ticks_for_time(detail::EffectiveTimeSignature{3, 7, false}) == 3840);
    CHECK(detail::bar_ticks_for_time(detail::EffectiveTimeSignature{7, 8, false}) == 3360);
    CHECK(detail::bar_ticks_for_time(detail::EffectiveTimeSignature{4, 4, true}) == 3840);

    // 小节的 tick 合计 == 各拍 duration_ticks 之和（写层 validate 据此判时值合计）。
    CHECK(4 * detail::duration_ticks(writers::DurationValue::kQuarter, false) ==
          detail::measure_ticks(4, 4));
    CHECK(3 * detail::duration_ticks(writers::DurationValue::kQuarter, false) ==
          detail::measure_ticks(3, 4));
    CHECK(2 * detail::duration_ticks(writers::DurationValue::kWhole, false) ==
          detail::measure_ticks(8, 4));
}
