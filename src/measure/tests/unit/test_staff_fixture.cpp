#include <cstdlib>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

namespace {

struct ExpectedCell {
    int notes{0};
    int long_notes{0};
    int short_notes{0};
    int columns{0};
    int multi_rest_count{1};
    std::map<std::string, int> rests;
};

std::vector<skeleton::MeasureInput> load_crops_uncached(const fs::path& unit_dir) {
    std::vector<skeleton::MeasureInput> crops;
    const auto skeleton_json =
        common::parse_json_file(unit_dir / "dump" / "skeleton" / "skeleton.json");
    if (!skeleton_json) {
        return crops;
    }
    const common::Json& data = skeleton_json.value();
    std::map<int, const common::Json*> systems;
    for (const auto& system : data.at("systems")) {
        systems[system.at("index").get<int>()] = &system;
    }
    for (const auto& measure : data.at("measures")) {
        skeleton::MeasureInput crop;
        crop.index = measure.at("index").get<int>();
        crop.deg = measure.at("deg").get<float>();
        crop.multi_rest_count = measure.at("multi_rest_count").get<int>();
        crop.box = common::Rect{measure.at("box")[0].get<int>(), measure.at("box")[1].get<int>(),
                                measure.at("box")[2].get<int>() - measure.at("box")[0].get<int>(),
                                measure.at("box")[3].get<int>() - measure.at("box")[1].get<int>()};
        common::Rect tab_box;
        if (measure.contains("tab_box")) {
            tab_box = common::Rect{
                measure.at("tab_box")[0].get<int>() - crop.box.x,
                measure.at("tab_box")[1].get<int>() - crop.box.y,
                measure.at("tab_box")[2].get<int>() - measure.at("tab_box")[0].get<int>(),
                measure.at("tab_box")[3].get<int>() - measure.at("tab_box")[1].get<int>()};
        }
        const auto system_it = systems.find(measure.at("system").get<int>());
        // 行线位只从 systems[].rows 读（dump 不再复制首行 staff_lines/tab_lines）。
        for (const auto& row : system_it->second->at("rows")) {
            const std::string kind = row.at("kind").get<std::string>();
            if (kind == "staff" && crop.staff_lines.empty()) {
                for (const auto& line : row.at("lines")) {
                    crop.staff_lines.push_back(line.get<float>() - static_cast<float>(crop.box.y));
                }
            } else if (kind == "tab" && crop.tab_lines.empty()) {
                const int tab_top = tab_box.y > 0 ? tab_box.y : 0;
                for (const auto& line : row.at("lines")) {
                    crop.tab_lines.push_back(line.get<float>() - static_cast<float>(crop.box.y) -
                                             static_cast<float>(tab_top));
                }
            }
        }
        const fs::path image_path = unit_dir / "dump" / "skeleton" /
                                    ("measure_" + std::to_string(crop.index) + ".crop.png");
        const auto image = common::decode_image(image_path);
        if (image) {
            crop.image = image.value();
        }
        const fs::path staff_path = unit_dir / "dump" / "skeleton" /
                                    ("measure_" + std::to_string(crop.index) + ".staff.png");
        if (const auto staff = common::decode_image(staff_path); staff) {
            crop.staff_image = staff.value();
        }
        const fs::path tab_path =
            unit_dir / "dump" / "skeleton" / ("measure_" + std::to_string(crop.index) + ".tab.png");
        if (const auto tab = common::decode_image(tab_path); tab) {
            crop.tab_image = tab.value();
        }
        if (!crop.image.empty()) {
            crops.push_back(std::move(crop));
        }
    }
    return crops;
}

std::map<int, ExpectedCell> load_expected_uncached(const fs::path& unit_dir) {
    std::map<int, ExpectedCell> expected;
    const auto json = common::parse_json_file(unit_dir / "expected.json");
    if (!json) {
        return expected;
    }
    for (const auto& [key, value] : json.value().at("cells").items()) {
        ExpectedCell cell;
        cell.notes = value.at("notes").get<int>();
        cell.long_notes = value.at("long").get<int>();
        cell.short_notes = value.at("short").get<int>();
        cell.columns = value.at("columns").get<int>();
        cell.multi_rest_count = value.at("multi_rest_count").get<int>();
        for (const auto& [kind, count] : value.at("rests").items()) {
            cell.rests[kind] = count.get<int>();
        }
        expected[std::stoi(key)] = cell;
    }
    return expected;
}

// 同一 suite 里 5 个用例共享 fixture：裁片/期望只解码一次，staff 识别每格只跑一次。
const std::vector<skeleton::MeasureInput>& load_crops(const fs::path& unit_dir) {
    static std::map<std::string, std::vector<skeleton::MeasureInput>> cache;
    const std::string key = unit_dir.string();
    const auto found = cache.find(key);
    if (found != cache.end()) {
        return found->second;
    }
    return cache.emplace(key, load_crops_uncached(unit_dir)).first->second;
}

const std::map<int, ExpectedCell>& load_expected(const fs::path& unit_dir) {
    static std::map<std::string, std::map<int, ExpectedCell>> cache;
    const std::string key = unit_dir.string();
    const auto found = cache.find(key);
    if (found != cache.end()) {
        return found->second;
    }
    return cache.emplace(key, load_expected_uncached(unit_dir)).first->second;
}

struct CachedSymbols {
    std::optional<measure::StaffSymbols> value;
    std::optional<common::Error> error;
};

const CachedSymbols& cached_symbols(const skeleton::MeasureInput& crop) {
    static std::map<const skeleton::MeasureInput*, CachedSymbols> cache;
    const auto found = cache.find(&crop);
    if (found != cache.end()) {
        return found->second;
    }
    CachedSymbols entry;
    auto result = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    if (result) {
        entry.value = result.take();
    } else {
        entry.error = result.error();
    }
    return cache.emplace(&crop, std::move(entry)).first->second;
}

} // namespace

TEST_CASE("staff fixture: 真实页横梁层数与跨 stem 贡献", "[measure][staff][beams][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path root(env);
    REQUIRE(fs::is_directory(root));

    int total_beams = 0;
    int total_stems = 0;
    int total_resolved = 0;
    int two_layer_stems = 0;
    int total_flags = 0;
    for (const auto& cls : fs::directory_iterator(root)) {
        if (!cls.is_directory()) {
            continue;
        }
        for (const auto& unit : fs::directory_iterator(cls.path())) {
            if (!unit.is_directory()) {
                continue;
            }
            const auto& crops = load_crops(unit.path());
            for (const auto& crop : crops) {
                if (crop.multi_rest_count > 1) {
                    continue;
                }
                const CachedSymbols& symbols = cached_symbols(crop);
                REQUIRE_FALSE(symbols.error.has_value());
                const auto& data = *symbols.value;
                total_beams += static_cast<int>(data.beams.size());
                total_stems += static_cast<int>(data.stems.size());
                for (const auto& stem : data.stems) {
                    CHECK(stem.beam_layers >= -1);
                    CHECK(stem.beam_layers <= 3);
                    if (stem.beam_layers >= 0) {
                        ++total_resolved;
                    }
                    if (stem.beam_layers == 2) {
                        ++two_layer_stems;
                    }
                }
                for (const auto& beam : data.beams) {
                    CHECK_FALSE(beam.stems.empty());
                    for (int stem_index : beam.stems) {
                        REQUIRE(stem_index >= 0);
                        REQUIRE(stem_index < static_cast<int>(data.stems.size()));
                        CHECK(data.stems[static_cast<std::size_t>(stem_index)].beam_layers > 0);
                    }
                }
                total_flags += static_cast<int>(data.flags.size());
                for (const auto& flag : data.flags) {
                    REQUIRE(flag.stem_index >= 0);
                    REQUIRE(flag.stem_index < static_cast<int>(data.stems.size()));
                    const auto& stem = data.stems[static_cast<std::size_t>(flag.stem_index)];
                    CHECK(stem.beam_layers == 0);
                    CHECK(stem.flag_hooks > 0);
                    CHECK(flag.centerline.size() >= 2);
                    CHECK(flag.box.width > 0);
                    CHECK(flag.box.height > 0);
                }
            }
        }
    }
    CHECK(total_beams > 0);
    CHECK(total_resolved > 0);
    CHECK(total_flags > 0);
    // ND m6 有“附点八分 + 十六分”组；真实 fixture 上至少应出现二层梁。
    CHECK(two_layer_stems > 0);
}

TEST_CASE("staff fixture: P+hanabi 真图骨架上的符头数和空心/实心", "[measure][staff][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path root(env);
    REQUIRE(fs::is_directory(root));

    int total_expected = 0;
    int total_actual = 0;
    int total_long_expected = 0;
    int total_long_actual = 0;
    for (const auto& cls : fs::directory_iterator(root)) {
        if (!cls.is_directory()) {
            continue;
        }
        for (const auto& unit : fs::directory_iterator(cls.path())) {
            if (!unit.is_directory()) {
                continue;
            }
            const auto& expected = load_expected(unit.path());
            const auto& crops = load_crops(unit.path());
            std::map<int, const skeleton::MeasureInput*> by_index;
            for (const auto& crop : crops) {
                by_index[crop.index] = &crop;
            }
            for (const auto& [index, truth] : expected) {
                const auto crop_it = by_index.find(index);
                if (crop_it == by_index.end()) {
                    continue;
                }
                const skeleton::MeasureInput& crop = *crop_it->second;
                // 与 CLI staff 阶段一致：多小节休止格不参与符头/符干识别。
                if (crop.multi_rest_count > 1) {
                    continue;
                }
                const CachedSymbols& symbols = cached_symbols(crop);
                REQUIRE_FALSE(symbols.error.has_value());
                int actual = 0;
                int actual_long = 0;
                for (const auto& head : symbols.value->noteheads) {
                    ++actual;
                    if (head.fill == measure::NoteHeadFill::kHollow) {
                        ++actual_long;
                    }
                }
                total_expected += truth.notes;
                total_actual += actual;
                total_long_expected += truth.long_notes;
                total_long_actual += actual_long;
            }
        }
    }
    CHECK(total_expected == total_actual);
    CHECK(total_long_expected == total_long_actual);
}

namespace {

std::string rest_kind_name(measure::RestKind kind) {
    switch (kind) {
    case measure::RestKind::kWhole:
        return "whole";
    case measure::RestKind::kHalf:
        return "half";
    case measure::RestKind::kQuarter:
        return "quarter";
    case measure::RestKind::kEighth:
        return "8th";
    case measure::RestKind::kSixteenth:
        return "16th";
    case measure::RestKind::kThirtySecond:
        return "32nd";
    case measure::RestKind::kSixtyFourth:
        return "64th";
    case measure::RestKind::kUnknown:
        return "unknown";
    }
    return "unknown";
}

} // namespace

TEST_CASE("staff fixture: P 真图骨架上的 TAB 列/音数与 rest 类型", "[measure][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path root(env);
    REQUIRE(fs::is_directory(root));
    const fs::path p_dir = root / "P";
    REQUIRE(fs::is_directory(p_dir));
    for (const auto& unit : fs::directory_iterator(p_dir)) {
        if (!unit.is_directory()) {
            continue;
        }
        const auto& expected = load_expected(unit.path());
        const auto& crops = load_crops(unit.path());
        std::map<int, const skeleton::MeasureInput*> by_index;
        for (const auto& crop : crops) {
            by_index[crop.index] = &crop;
        }
        int expected_columns = 0;
        int expected_notes = 0;
        std::map<std::string, int> expected_rests;
        for (const auto& [index, truth] : expected) {
            expected_columns += truth.columns;
            expected_notes += truth.notes;
            for (const auto& [kind, count] : truth.rests) {
                expected_rests[kind] += count;
            }
            (void)index;
        }
        int actual_columns = 0;
        int actual_notes = 0;
        std::map<std::string, int> actual_rests;
        for (const auto& [index, truth] : expected) {
            const auto crop_it = by_index.find(index);
            if (crop_it == by_index.end()) {
                continue;
            }
            const skeleton::MeasureInput& crop = *crop_it->second;
            if (crop.multi_rest_count > 1) {
                continue;
            }
            measure::MeasureContext context;
            context.strings = static_cast<int>(crop.tab_lines.size());
            const auto tab = measure::read_measure(crop, context, measure::ReadOptions{});
            REQUIRE(tab.ok());
            actual_columns += static_cast<int>(tab.value().columns.size());
            for (const auto& column : tab.value().columns) {
                actual_notes += static_cast<int>(column.notes.size());
            }
            const auto rests = measure::read_rests(crop, tab.value(), measure::RestOptions{});
            REQUIRE(rests.ok());
            for (const auto& rest : rests.value().rests) {
                ++actual_rests[rest_kind_name(rest.kind)];
            }
            (void)truth;
        }
        const double column_f1 = expected_columns == 0
                                     ? 1.0
                                     : 2.0 * actual_columns / (actual_columns + expected_columns);
        const double note_f1 =
            expected_notes == 0 ? 1.0 : 2.0 * actual_notes / (actual_notes + expected_notes);
        CHECK(column_f1 >= 0.99);
        CHECK(note_f1 >= 0.99);
        CHECK(expected_rests == actual_rests);
    }
}

TEST_CASE("staff fixture: V/hanabi 8th rest 按锁定模板形态接受，符尾尾端不再误检",
          "[measure][rest][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path unit_dir = fs::path(env) / "V" / "hanabi";
    REQUIRE(fs::is_directory(unit_dir));
    const auto& expected = load_expected(unit_dir);
    const auto& crops = load_crops(unit_dir);
    std::map<int, const skeleton::MeasureInput*> by_index;
    for (const auto& crop : crops) {
        by_index[crop.index] = &crop;
    }
    // 旧自由拉伸把 flag 右下 8x29 的尾端拟合成 8th rest（V/hanabi cells 25/37/58/68）。
    const std::set<int> flag_tail_cells{25, 37, 58, 68};
    int checked_flag_tail_cells = 0;
    int checked_rest_cells = 0;
    for (const auto& [index, truth] : expected) {
        if (truth.multi_rest_count > 1) {
            continue;
        }
        const auto crop_it = by_index.find(index);
        if (crop_it == by_index.end()) {
            continue;
        }
        const skeleton::MeasureInput& crop = *crop_it->second;
        measure::MeasureContext context;
        context.strings = static_cast<int>(crop.tab_lines.size());
        const auto tab = measure::read_measure(crop, context, measure::ReadOptions{});
        REQUIRE(tab.ok());
        const auto rests = measure::read_rests(crop, tab.value(), measure::RestOptions{});
        REQUIRE(rests.ok());
        std::map<std::string, int> actual_rests;
        for (const auto& rest : rests.value().rests) {
            ++actual_rests[rest_kind_name(rest.kind)];
        }
        INFO("cell index=" << index);
        // fixture 的 load_crops 只给单行线位（不重建 MeasureInput.rows）；多行单元的
        // 非 staff 行可能在 truth 无 rest 的格产生额外候选，不把这种 fixture 限制当行为。
        // 回归目标：真 rest 格计数不丢；四个符尾尾端格不得出现 rest。
        if (!truth.rests.empty()) {
            ++checked_rest_cells;
            CHECK(actual_rests == truth.rests);
        }
        if (flag_tail_cells.count(index) != 0) {
            ++checked_flag_tail_cells;
            CHECK(rests.value().rests.empty());
        }
    }
    CHECK(checked_flag_tail_cells == static_cast<int>(flag_tail_cells.size()));
    CHECK(checked_rest_cells > 0);
}

TEST_CASE("staff fixture: 小节内临时记号与附点", "[measure][staff][accidentals][dots][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path root(env);
    REQUIRE(fs::is_directory(root));
    int total_accidentals = 0;
    int total_sharp = 0;
    int total_flat = 0;
    int total_natural = 0;
    int total_dots = 0;
    int associated_accidentals = 0;
    for (const auto& cls : fs::directory_iterator(root)) {
        if (!cls.is_directory()) {
            continue;
        }
        for (const auto& unit : fs::directory_iterator(cls.path())) {
            if (!unit.is_directory()) {
                continue;
            }
            const auto& crops = load_crops(unit.path());
            for (const auto& crop : crops) {
                if (crop.multi_rest_count > 1) {
                    continue;
                }
                const CachedSymbols& symbols = cached_symbols(crop);
                REQUIRE_FALSE(symbols.error.has_value());
                const auto& data = *symbols.value;
                for (const auto& accidental : data.accidentals) {
                    ++total_accidentals;
                    CHECK(accidental.box.width > 0);
                    CHECK(accidental.box.height > 0);
                    CHECK(accidental.center_x >= accidental.box.x);
                    CHECK(accidental.center_x <= accidental.box.x1());
                    REQUIRE(accidental.notehead_index >= 0);
                    REQUIRE(accidental.notehead_index < static_cast<int>(data.noteheads.size()));
                    ++associated_accidentals;
                    const auto& head =
                        data.noteheads[static_cast<std::size_t>(accidental.notehead_index)];
                    // 只能在符头左侧检出：整框在符头中心左侧。
                    CHECK(accidental.box.x1() <= head.cx + 1.0f);
                    switch (accidental.kind) {
                    case measure::AccidentalKind::kSharp:
                        ++total_sharp;
                        break;
                    case measure::AccidentalKind::kFlat:
                        ++total_flat;
                        break;
                    case measure::AccidentalKind::kNatural:
                        ++total_natural;
                        break;
                    }
                }
                for (const auto& dot : data.dots) {
                    ++total_dots;
                    REQUIRE(dot.notehead_index >= 0);
                    REQUIRE(dot.notehead_index < static_cast<int>(data.noteheads.size()));
                    const auto& head = data.noteheads[static_cast<std::size_t>(dot.notehead_index)];
                    CHECK(head.dotted);
                    CHECK(head.dot_count >= 1);
                    CHECK(dot.box.width > 0);
                    CHECK(dot.box.height > 0);
                    // 附点只能在符头右侧检出。
                    CHECK(dot.box.x >= head.cx - 1.0f);
                }
                for (const auto& head : data.noteheads) {
                    if (head.dotted) {
                        CHECK(head.dot_count >= 1);
                    }
                }
            }
        }
    }
    CHECK(total_accidentals > 0);
    CHECK(total_sharp + total_flat + total_natural > 0);
    CHECK(total_dots > 0);
    CHECK(associated_accidentals == total_accidentals);
}
