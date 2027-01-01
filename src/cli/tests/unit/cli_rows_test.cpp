// T11：--rows 行计划语法 / --instruments / --write-tracks 解析。
#include <optional>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "core/options.hpp"

namespace common = aiaomr::common;

TEST_CASE(
    "T11: --rows flat rows shorthand maps to one unbound target-bass pattern and allows 16 rows") {
    auto flat = aiaomr::cli::parse_row_plan("staff,tab,number");
    REQUIRE(flat.ok());
    REQUIRE(flat.value().patterns.size() == 1);
    const common::SystemRowPattern& pattern = flat.value().patterns[0];
    CHECK_FALSE(pattern.binding.has_value());
    REQUIRE(pattern.rows.size() == 3);
    CHECK(pattern.rows[0].kind == common::RowKind::kStaff);
    CHECK(pattern.rows[0].instrument == common::Instrument::kBass);
    CHECK(pattern.rows[0].target);
    CHECK(pattern.rows[1].kind == common::RowKind::kTab);
    CHECK(pattern.rows[2].kind == common::RowKind::kNumber);
    for (const common::RowSpec& row : pattern.rows) {
        CHECK(row.disposition == common::RowDisposition::kKeep);
        CHECK_FALSE(row.track.has_value());
    }
    CHECK(pattern.rows[1].instrument == common::Instrument::kUnknown);
    CHECK_FALSE(pattern.rows[1].target);
    CHECK(pattern.rows[2].instrument == common::Instrument::kUnknown);
    CHECK_FALSE(pattern.rows[2].target);
    auto canonical = aiaomr::cli::parse_row_plan("staff:bass*,tab,number");
    REQUIRE(canonical.ok());
    CHECK(flat.value() == canonical.value());

    const auto flat_rows = [](int count) {
        std::string text = "staff";
        for (int index = 1; index < count; ++index) {
            text += ",number";
        }
        return text;
    };
    auto sixteen = aiaomr::cli::parse_row_plan(flat_rows(16));
    REQUIRE(sixteen.ok());
    CHECK(sixteen.value().patterns[0].rows.size() == 16);
    auto seventeen = aiaomr::cli::parse_row_plan(flat_rows(17));
    CHECK_FALSE(seventeen.ok());
    CHECK(seventeen.error().message.find("16") != std::string::npos);
}

TEST_CASE("T11: --rows tokens cover drop/instrument/track/target and @page.system binding") {
    auto plan = aiaomr::cli::parse_row_plan("~staff:vocal,staff:bass@bass,tab;"
                                            "@2.1:staff:keys,staff:keys,tab;"
                                            "staff:guitar@lead,staff:bass*");
    REQUIRE(plan.ok());
    REQUIRE(plan.value().patterns.size() == 3);

    const common::SystemRowPattern& first = plan.value().patterns[0];
    CHECK_FALSE(first.binding.has_value());
    REQUIRE(first.rows.size() == 3);
    CHECK(first.rows[0].kind == common::RowKind::kStaff);
    CHECK(first.rows[0].disposition == common::RowDisposition::kDrop);
    CHECK(first.rows[0].instrument == common::Instrument::kVocal);
    CHECK(first.rows[1].kind == common::RowKind::kStaff);
    CHECK(first.rows[1].instrument == common::Instrument::kBass);
    CHECK(first.rows[1].track == std::optional<std::string>{"bass"});
    CHECK(first.rows[2].kind == common::RowKind::kTab);

    const common::SystemRowPattern& second = plan.value().patterns[1];
    REQUIRE(second.binding.has_value());
    CHECK(second.binding->page == 2);
    CHECK(second.binding->system == 1);
    REQUIRE(second.rows.size() == 3);
    CHECK(second.rows[0].instrument == common::Instrument::kKeys);
    CHECK(second.rows[1].instrument == common::Instrument::kKeys);

    const common::SystemRowPattern& third = plan.value().patterns[2];
    REQUIRE(third.rows.size() == 2);
    CHECK(third.rows[0].track == std::optional<std::string>{"lead"});
    CHECK(third.rows[0].instrument == common::Instrument::kGuitar);
    CHECK(third.rows[1].target);
    CHECK(third.rows[1].instrument == common::Instrument::kBass);

    // 合法 kept 子类型与 ~ 丢弃任何 instrument。
    CHECK(aiaomr::cli::parse_row_plan("staff:alto_sax,staff:trombone,tab").ok());
    CHECK(aiaomr::cli::parse_row_plan("staff:violin").ok());
    CHECK(aiaomr::cli::parse_row_plan("staff:flute,staff:french_horn,staff:keys").ok());
    CHECK(aiaomr::cli::parse_row_plan("~staff:drums,~staff:other,~staff:sax,staff:bass,tab").ok());
    CHECK(aiaomr::cli::parse_row_plan("@1.2:tab").ok());
}

TEST_CASE(
    "T11: --rows accepts whitespace around structural symbols; full syntax does not auto-target") {
    auto spaced = aiaomr::cli::parse_row_plan("  staff , tab  ");
    REQUIRE(spaced.ok());
    auto canonical = aiaomr::cli::parse_row_plan("staff:bass*,tab");
    REQUIRE(canonical.ok());
    CHECK(spaced.value() == canonical.value());

    auto full_spaced = aiaomr::cli::parse_row_plan("staff : bass, tab");
    auto full_compact = aiaomr::cli::parse_row_plan("staff:bass,tab");
    REQUIRE(full_spaced.ok());
    REQUIRE(full_compact.ok());
    CHECK(full_spaced.value() == full_compact.value());
    CHECK_FALSE(full_spaced.value().patterns[0].rows[0].target);
    CHECK(full_spaced.value().patterns[0].rows[0].instrument == common::Instrument::kBass);

    auto track = aiaomr::cli::parse_row_plan("staff : bass @ lead * , tab");
    REQUIRE(track.ok());
    REQUIRE(track.value().patterns[0].rows.size() == 2);
    CHECK(track.value().patterns[0].rows[0].instrument == common::Instrument::kBass);
    CHECK(track.value().patterns[0].rows[0].track == std::optional<std::string>{"lead"});
    CHECK(track.value().patterns[0].rows[0].target);

    auto bound = aiaomr::cli::parse_row_plan("staff, tab; @ 1.2 : tab");
    REQUIRE(bound.ok());
    REQUIRE(bound.value().patterns.size() == 2);
    REQUIRE(bound.value().patterns[1].binding.has_value());
    CHECK(bound.value().patterns[1].binding->page == 1);
    CHECK(bound.value().patterns[1].binding->system == 2);
}

TEST_CASE("T11: --rows rejects malformed grammar, kept instruments and binding/target errors") {
    const char* invalid[] = {
        "",
        "staff,",
        ",staff",
        "staff,,tab",
        ";",
        ";staff,tab",
        "staff,tab;",
        "staff;;tab",
        "~",
        "bogus",
        "staff:",
        "staff@",
        "staff:bass@lead:vocal",
        "staff*@lead",
        "staff@lead*extra",
        "tab*",
        "@0.1:staff",
        "@1:staff",
        "@1.2.3:staff",
        "@1.2",
        "@x.y:staff",
        "@-1.2:staff",
        "staff:sax",
        "staff:other",
        "staff:drums",
        "staff:unknown",
        "staff:bass@all",
        "staff::bass",
        "staff:bass@",
        "staff:~",
        "staff@lead bass",
        "~ staff",
    };
    for (const char* text : invalid) {
        INFO("input: " << text);
        auto plan = aiaomr::cli::parse_row_plan(text);
        REQUIRE_FALSE(plan.ok());
        CHECK(plan.error().message.find("invalid --rows") != std::string::npos);
        CHECK(plan.error().message.size() > std::string("invalid --rows: ").size());
    }
}

TEST_CASE(
    "T11: flat rows shorthand rejects multi-staff or target-less lists and points to full syntax") {
    for (const char* text : {"staff,staff", "tab", "tab,number"}) {
        INFO("input: " << text);
        auto plan = aiaomr::cli::parse_row_plan(text);
        REQUIRE_FALSE(plan.ok());
        CHECK(plan.error().message.find("invalid --rows") != std::string::npos);
        CHECK(plan.error().message.find("full syntax") != std::string::npos);
    }
}

TEST_CASE("T11: --write-tracks parses target/all/explicit ids and rejects malformed selection") {
    auto target = aiaomr::cli::parse_write_tracks("target");
    REQUIRE(target.ok());
    CHECK(target.value().mode == aiaomr::cli::WriteTracksMode::kTarget);
    CHECK(target.value().track_ids.empty());

    auto all = aiaomr::cli::parse_write_tracks("all");
    REQUIRE(all.ok());
    CHECK(all.value().mode == aiaomr::cli::WriteTracksMode::kAll);
    CHECK(all.value().track_ids.empty());

    auto ids = aiaomr::cli::parse_write_tracks("bass,lead_1,rhythm-2");
    REQUIRE(ids.ok());
    CHECK(ids.value().mode == aiaomr::cli::WriteTracksMode::kIds);
    CHECK(ids.value().track_ids == std::vector<std::string>{"bass", "lead_1", "rhythm-2"});

    auto single = aiaomr::cli::parse_write_tracks("vocal");
    REQUIRE(single.ok());
    CHECK(single.value().mode == aiaomr::cli::WriteTracksMode::kIds);
    CHECK(single.value().track_ids == std::vector<std::string>{"vocal"});

    for (const char* text : {"", "bass,", ",bass", "bass,,vocal", "bass,vocal,bass", "bass vocal",
                             "bass:lead", "bass@lead", "bass*", " bass"}) {
        INFO("input: " << text);
        auto selection = aiaomr::cli::parse_write_tracks(text);
        REQUIRE_FALSE(selection.ok());
        CHECK(selection.error().message.find("invalid --write-tracks") != std::string::npos);
    }
}

TEST_CASE("T11: --instruments writes ordered instrument→staves structure; defaults only if omitted",
          "[cli][rows]") {
    auto simple = aiaomr::cli::parse_instruments("keys;bass;violin*");
    REQUIRE(simple.ok());
    const auto& rows = simple.value().patterns[0].rows;
    REQUIRE(rows.size() == 5);
    CHECK(rows[0].instrument == common::Instrument::kKeys);
    CHECK(rows[0].track == std::optional<std::string>{"keys"});
    CHECK(rows[1].instrument == common::Instrument::kKeys);
    CHECK(rows[2].instrument == common::Instrument::kBass);
    CHECK(rows[3].instrument == common::Instrument::kBass);
    CHECK(rows[4].instrument == common::Instrument::kViolin);
    CHECK(rows[4].track == std::optional<std::string>{"violin"});
    CHECK(rows[4].target);

    auto explicit_plan = aiaomr::cli::parse_instruments(
        "stage=keys:staff,staff;bass=bass:staff,tab;lead=violin:staff*");
    REQUIRE(explicit_plan.ok());
    const auto& custom = explicit_plan.value().patterns[0].rows;
    REQUIRE(custom.size() == 5);
    CHECK(custom[0].track == std::optional<std::string>{"stage"});
    CHECK(custom[2].track == std::optional<std::string>{"bass"});
    CHECK(custom[3].kind == common::RowKind::kTab);
    CHECK(custom[4].track == std::optional<std::string>{"lead"});
    CHECK(custom[4].target);

    // 打击乐不写成轨，但可通过 ~ 保留其在输入行序中的 drop 位置。
    auto with_drums = aiaomr::cli::parse_instruments("vocal;~drums;bass:staff");
    REQUIRE(with_drums.ok());
    const auto& drum_rows = with_drums.value().patterns[0].rows;
    REQUIRE(drum_rows.size() == 3);
    CHECK(drum_rows[1].instrument == common::Instrument::kDrums);
    CHECK(drum_rows[1].disposition == common::RowDisposition::kDrop);
    CHECK(drum_rows[2].instrument == common::Instrument::kBass);

    for (const char* text : {"", ";keys", "keys;", "keys=", "=keys", "keys:bogus", "keys:",
                             "violin:staff,tab", "keys@x", "keys:staff*extra", "a=violin;a=cello",
                             "violin*;cello*", "bass:bass:tab", "~drums:staff", "~drums*", "~"}) {
        INFO("input: " << text);
        auto plan = aiaomr::cli::parse_instruments(text);
        REQUIRE_FALSE(plan.ok());
        CHECK(plan.error().message.find("invalid --instruments") != std::string::npos);
    }
}
