#include "catch_amalgamated.hpp"

#include <thread>
#include <vector>

#include "../../timing.hpp"

namespace cli = aiaomr::cli;

TEST_CASE("timing: 同名阶段累加，阶段顺序按首次记录") {
    cli::StageTimings timings;
    timings.add("purify", 10.0);
    timings.add("decode", 1.5);
    timings.add("purify", 5.0);

    CHECK(timings.get("purify") == Catch::Approx(15.0));
    CHECK(timings.get("decode") == Catch::Approx(1.5));
    CHECK(timings.get("measure") == 0.0);
    REQUIRE(timings.entries().size() == 2);
    CHECK(timings.entries()[0].first == "purify");
    CHECK(timings.entries()[1].first == "decode");
}

TEST_CASE("timing: to_json 带 total 且不与阶段求和混淆") {
    cli::StageTimings timings;
    timings.add("skeleton", 20.0);
    timings.set_total_ms(100.0);

    const auto json = timings.to_json();
    CHECK(json.at("skeleton").get<double>() == Catch::Approx(20.0));
    CHECK(json.at("total").get<double>() == Catch::Approx(100.0));
    CHECK(json.size() == 2);
}

TEST_CASE("timing: to_line 同时给出 total 与各阶段") {
    cli::StageTimings timings;
    timings.add("measure", 12.34);
    timings.set_total_ms(20.0);

    const std::string line = timings.to_line();
    CHECK(line.find("total=20.0ms") != std::string::npos);
    CHECK(line.find("measure=12.3ms") != std::string::npos);
}

TEST_CASE("timing: ScopedTimer 析构入账，stop 可提前结算") {
    cli::StageTimings timings;
    {
        cli::ScopedTimer timer(timings, "skeleton");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const double before = timer.stop();
        CHECK(before >= 4.0);
        CHECK(timings.get("skeleton") == Catch::Approx(before));
    }
    // stop 后再析构不得重复累加。
    CHECK(timings.get("skeleton") < 200.0);
    CHECK(timings.entries().size() == 1);
}

TEST_CASE("timing: summarize 的边界与百分位") {
    const cli::SampleStats empty = cli::summarize({});
    CHECK(empty.count == 0);
    CHECK(empty.max == 0.0);

    const cli::SampleStats single = cli::summarize({7.0});
    CHECK(single.count == 1);
    CHECK(single.mean == Catch::Approx(7.0));
    CHECK(single.p50 == Catch::Approx(7.0));
    CHECK(single.p95 == Catch::Approx(7.0));
    CHECK(single.max == Catch::Approx(7.0));

    // 1..100：nearest-rank p50 = 第 50 个，p95 = 第 95 个。
    std::vector<double> samples;
    samples.reserve(100);
    for (int i = 1; i <= 100; ++i) {
        samples.push_back(static_cast<double>(i));
    }
    const cli::SampleStats stats = cli::summarize(samples);
    CHECK(stats.count == 100);
    CHECK(stats.mean == Catch::Approx(50.5));
    CHECK(stats.p50 == Catch::Approx(50.0));
    CHECK(stats.p95 == Catch::Approx(95.0));
    CHECK(stats.max == Catch::Approx(100.0));

    const auto json = cli::to_json(stats);
    CHECK(json.at("count").get<int>() == 100);
    CHECK(json.at("p95").get<double>() == Catch::Approx(95.0));
}
