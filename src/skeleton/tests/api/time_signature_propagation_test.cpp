#include "catch_amalgamated.hpp"

#include <string>
#include <utility>
#include <vector>

#include "aiaomr/skeleton/api.hpp"
#include "../../internal.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace common = aiaomr::common;

namespace {

skeleton::SkeletonResult make_result(int measure_count) {
    skeleton::SkeletonResult result;
    for (int index = 1; index <= measure_count; ++index) {
        skeleton::MeasureCrop measure;
        measure.index = index;
        result.measures.push_back(std::move(measure));
    }
    return result;
}

detail::HeaderRef make_header(int measure, int beats, int beat_type) {
    detail::HeaderRef ref;
    ref.measure = measure;
    detail::RowHeader row;
    row.kind = skeleton::RowKind::kStaff;
    row.time_explicit = true;
    row.beats = beats;
    row.beat_type = beat_type;
    ref.header.rows.push_back(row);
    return ref;
}

skeleton::TimeSigEvent make_event(int measure, int beats, int beat_type,
                                  skeleton::TimeSigSource source, double confidence = 0.9) {
    skeleton::TimeSigEvent event;
    event.measure = measure;
    event.beats = beats;
    event.beat_type = beat_type;
    event.source = source;
    event.confidence = confidence;
    event.box = common::Rect{0, 0, 10, 10};
    return event;
}

bool has_warning(const skeleton::SkeletonResult& result, const std::string& code) {
    for (const skeleton::SkeletonWarning& warning : result.warnings) {
        if (warning.code == code) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("propagate: courtesy fills next system first measure", "[skeleton][timesig]") {
    skeleton::SkeletonResult result = make_result(4);
    result.meta.time_sig_events.push_back(
        make_event(3, 6, 8, skeleton::TimeSigSource::kCourtesy));
    const std::vector<detail::HeaderRef> headers = {make_header(1, 4, 4)};

    detail::propagate_time_signatures(result, headers);

    REQUIRE(result.measures[0].time_beats == 4);
    REQUIRE(result.measures[0].time_beat_type == 4);
    REQUIRE(result.measures[0].time_source == skeleton::TimeSigSource::kHeader);
    REQUIRE(result.measures[1].time_beats == 4);
    REQUIRE(result.measures[1].time_source == skeleton::TimeSigSource::kInherit);
    REQUIRE(result.measures[2].time_beats == 6);
    REQUIRE(result.measures[2].time_beat_type == 8);
    REQUIRE(result.measures[2].time_source == skeleton::TimeSigSource::kCourtesy);
    REQUIRE(result.measures[3].time_beats == 6);
    REQUIRE(result.measures[3].time_source == skeleton::TimeSigSource::kInherit);
    REQUIRE(result.meta.time_signatures.size() == 2);
    REQUIRE(result.meta.time_signatures[0].measure == 1);
    REQUIRE(result.meta.time_signatures[1].measure == 3);
    REQUIRE_FALSE(has_warning(result, "time_signature_courtesy_conflict"));
}

TEST_CASE("propagate: header wins over agreeing courtesy without duplicate change",
          "[skeleton][timesig]") {
    skeleton::SkeletonResult result = make_result(3);
    result.meta.time_sig_events.push_back(
        make_event(2, 6, 8, skeleton::TimeSigSource::kCourtesy));
    const std::vector<detail::HeaderRef> headers = {make_header(1, 4, 4),
                                                     make_header(2, 6, 8)};

    detail::propagate_time_signatures(result, headers);

    REQUIRE(result.measures[1].time_beats == 6);
    REQUIRE(result.measures[1].time_beat_type == 8);
    REQUIRE(result.measures[1].time_source == skeleton::TimeSigSource::kHeader);
    REQUIRE(result.meta.time_signatures.size() == 2);
    REQUIRE_FALSE(has_warning(result, "time_signature_courtesy_conflict"));
}

TEST_CASE("propagate: disagreeing courtesy is hint only, header wins with warning",
          "[skeleton][timesig]") {
    skeleton::SkeletonResult result = make_result(3);
    result.meta.time_sig_events.push_back(
        make_event(2, 6, 8, skeleton::TimeSigSource::kCourtesy));
    const std::vector<detail::HeaderRef> headers = {make_header(1, 4, 4),
                                                     make_header(2, 4, 4)};

    detail::propagate_time_signatures(result, headers);

    REQUIRE(result.measures[1].time_beats == 4);
    REQUIRE(result.measures[1].time_source == skeleton::TimeSigSource::kHeader);
    REQUIRE(result.meta.time_signatures.size() == 1);
    REQUIRE(has_warning(result, "time_signature_courtesy_conflict"));
}

TEST_CASE("propagate: courtesy beyond last measure is ignored", "[skeleton][timesig]") {
    skeleton::SkeletonResult result = make_result(3);
    result.meta.time_sig_events.push_back(
        make_event(4, 6, 8, skeleton::TimeSigSource::kCourtesy));
    const std::vector<detail::HeaderRef> headers = {make_header(1, 4, 4)};

    detail::propagate_time_signatures(result, headers);

    REQUIRE(result.measures.size() == 3);
    for (const skeleton::MeasureCrop& measure : result.measures) {
        REQUIRE(measure.time_beats == 4);
        REQUIRE(measure.time_beat_type == 4);
    }
    REQUIRE(result.meta.time_signatures.size() == 1);
}

TEST_CASE("propagate: multiple change events at one measure pick highest confidence",
          "[skeleton][timesig]") {
    skeleton::SkeletonResult result = make_result(2);
    result.meta.time_sig_events.push_back(
        make_event(2, 6, 8, skeleton::TimeSigSource::kChange, 0.72));
    result.meta.time_sig_events.push_back(
        make_event(2, 3, 4, skeleton::TimeSigSource::kChange, 0.91));
    const std::vector<detail::HeaderRef> headers = {make_header(1, 4, 4)};

    detail::propagate_time_signatures(result, headers);

    REQUIRE(result.measures[1].time_beats == 3);
    REQUIRE(result.measures[1].time_beat_type == 4);
    REQUIRE(has_warning(result, "time_signature_event_conflict"));
}

TEST_CASE("propagate: unknown time stays zero and empty change table", "[skeleton][timesig]") {
    skeleton::SkeletonResult result = make_result(2);

    detail::propagate_time_signatures(result, {});

    for (const skeleton::MeasureCrop& measure : result.measures) {
        REQUIRE(measure.time_beats == 0);
        REQUIRE(measure.time_beat_type == 0);
        REQUIRE(measure.time_source == skeleton::TimeSigSource::kInherit);
    }
    REQUIRE(result.meta.time_signatures.empty());
}
