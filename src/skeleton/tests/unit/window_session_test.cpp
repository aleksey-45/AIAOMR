// 页窗口会话（SkeletonSession）等价性：整批 build_skeleton vs 会话 K=1..4 逐字节一致（to_json +
// warnings + meta），窗口像素与 MeasureCrop 一一对应，跨窗口 printed 链 / key / clef / time 传播
// 前缀稳定，静默刷新不重复产 meta 变化或 warning，window_pages 非法报错，sort 模式只许一次 append。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "assertions.hpp"
#include "../support.hpp"

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;

namespace {

constexpr int kPageWidth = 800;
constexpr float kDeg = 13.0f;
constexpr int kSystemStride = 300;
constexpr std::array<int, 5> kStaffRows{100, 113, 126, 139, 152};
constexpr std::array<int, 4> kTabRows{185, 207, 229, 251};

void plot(common::Image& image, int x, int y) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
        return;
    }
    const std::size_t offset =
        static_cast<std::size_t>(y) * image.stride() + static_cast<std::size_t>(x) * image.channels;
    for (int channel = 0; channel < image.channels; ++channel) {
        image.pixels[offset + static_cast<std::size_t>(channel)] = 0;
    }
}

// 合成系统：5 线 staff + 4 弦 TAB，与 systems_from_purify_test 同形。
purify::ScoreSystem make_system(int global_index, int page, int position) {
    const int shift = position * kSystemStride;
    purify::ScoreSystem system;
    system.index = global_index;
    system.page = page;
    system.source_page = page;
    system.band = common::Rect{0, 70 + shift, kPageWidth, 190};
    system.core = common::Rect{0, 98 + shift, kPageWidth, 166};
    system.deg = kDeg;
    purify::RowLine staff;
    staff.kind = common::RowKind::kStaff;
    for (const int y : kStaffRows)
        staff.lines.push_back(static_cast<float>(y + shift));
    purify::RowLine tab;
    tab.kind = common::RowKind::kTab;
    for (const int y : kTabRows)
        tab.lines.push_back(static_cast<float>(y + shift));
    system.rows.push_back(std::move(staff));
    system.rows.push_back(std::move(tab));
    return system;
}

// 5 页合成集：每页 1–2 个系统、2–4 格；共 17 格 / 7 系统。K=1..4 切成 5/3/2/2 个窗口，
// 覆盖尾窗不满 K 与页边界切窗。
purify::PurifiedSet synthetic_set() {
    const std::array<std::vector<int>, 5> layout{{{2}, {2, 3}, {4}, {2}, {2, 2}}};
    purify::PurifiedSet set;
    int global_system = 0;
    for (std::size_t page_index = 0; page_index < layout.size(); ++page_index) {
        const std::vector<int>& bars_per_system = layout[page_index];
        common::Image image;
        image.width = kPageWidth;
        image.height = 80 + static_cast<int>(bars_per_system.size()) * kSystemStride;
        image.channels = 3;
        image.pixels.assign(static_cast<std::size_t>(image.width) * image.height * 3, 255);
        purify::PurifiedPage page;
        page.index = static_cast<int>(page_index);
        page.image_width = image.width;
        page.image_height = image.height;
        for (std::size_t position = 0; position < bars_per_system.size(); ++position) {
            const int shift = static_cast<int>(position) * kSystemStride;
            for (const int y : kStaffRows)
                for (int x = 80; x < 640; ++x)
                    plot(image, x, y + shift);
            for (const int y : kTabRows)
                for (int x = 80; x < 640; ++x)
                    plot(image, x, y + shift);
            for (int bar = 0; bar <= bars_per_system[position]; ++bar) {
                const int x = 100 + (520 * bar) / bars_per_system[position];
                for (int y = kStaffRows.front() - 6 + shift; y <= kTabRows.back() + 6 + shift;
                     ++y) {
                    plot(image, x, y);
                }
            }
            page.systems.push_back(make_system(++global_system, static_cast<int>(page_index),
                                               static_cast<int>(position)));
        }
        page.image = std::move(image);
        set.pages.push_back(std::move(page));
        const purify::PurifiedPage& stored = set.pages.back();
        for (std::size_t i = 0; i < stored.systems.size(); ++i) {
            const purify::ScoreSystem& system = stored.systems[i];
            const int page_height = stored.image.height;
            int top = i == 0 ? 0 : std::min(stored.systems[i - 1].band.y1(), system.band.y - 4);
            int bottom = page_height;
            if (i + 1 < stored.systems.size()) {
                const int support = std::max(4, static_cast<int>(std::ceil(system.deg * 3.0f)));
                bottom = std::max(stored.systems[i + 1].band.y, system.band.y1() + support);
            }
            top = std::clamp(top, 0, std::max(0, page_height - 1));
            bottom = std::clamp(bottom, top + 1, page_height);
            const common::Rect rect{0, top, kPageWidth, bottom - top};
            purify::PurifiedSystem item;
            item.system = system;
            item.frame.image = common::crop_region(stored.image, rect);
            item.frame.page_rect = rect;
            item.frame.page_width = kPageWidth;
            item.frame.page_height = page_height;
            item.frame.neighbor_top = i == 0 ? 0 : stored.systems[i - 1].band.y1();
            item.frame.neighbor_bottom =
                i + 1 < stored.systems.size() ? stored.systems[i + 1].band.y : page_height;
            set.systems.push_back(std::move(item));
        }
        set.pages.back().image = common::Image{};
    }
    return set;
}

common::RowPlan instrument_row_plan(common::Instrument instrument,
                                    std::vector<common::RowKind> kinds) {
    common::InstrumentPlan plan;
    common::InstrumentEntry entry;
    entry.instrument = instrument;
    entry.target = true;
    for (const common::RowKind kind : kinds)
        entry.staves.push_back(common::StaffEntry{kind});
    plan.instruments.push_back(std::move(entry));
    auto normalized = common::row_plan_from_instruments(plan);
    REQUIRE(normalized.ok());
    return normalized.take();
}

// 真实 P 页：与 CLI class=P 相同的净化参数（configs/purify.toml + P 覆盖），逐页 decode。
// 非 bass 单元按 manifest --instruments 传等价 row_plan（clarinet:staff* / piano:staff,staff*）。
purify::PurifiedSet real_set(const std::string& unit, const common::RowPlan* plan,
                             int expected_pages) {
    const std::filesystem::path root = aiaomr::skeleton::test_support::repo_root();
    REQUIRE_FALSE(root.empty());
    std::vector<std::filesystem::path> files;
    const auto dir = root / "assessment" / unit / "images";
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".png") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    REQUIRE(static_cast<int>(files.size()) == expected_pages);
    std::vector<std::string> sources;
    std::vector<common::Image> frames;
    for (const std::filesystem::path& file : files) {
        auto image = common::decode_image(file);
        REQUIRE(image.ok());
        frames.push_back(image.take());
        sources.push_back(file.filename().string());
    }
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    if (plan != nullptr)
        profile.row_plan = *plan;
    purify::PurifyOptions options;
    options.enable_denoise = false;
    options.min_deskew_deg = 2.0;
    options.input_max_side_px = 8192;
    options.page_max_side_px = 8192;
    options.source_ids = std::move(sources);
    options.detect_systems = true;
    // 与 CLI class=P 的流式路径一致：逐页 purify_append（批量 purify(span) 的 P
    // 尺度归一化口径不同）。
    purify::PurifiedSet purified;
    for (common::Image& frame : frames) {
        auto appended = purify::purify_append(purified, std::move(frame), profile, options);
        REQUIRE(appended.ok());
    }
    return purified;
}

skeleton::SkeletonResult batch_build(const purify::PurifiedSet& set) {
    skeleton::SkeletonOptions options;
    options.window_pages = 0; // 整批（历史路径），作为等价基准
    auto built = skeleton::build_skeleton(set, options);
    REQUIRE(built.ok());
    return built.take();
}

const skeleton::MeasureCrop* find_measure(const skeleton::SkeletonResult& result, int index) {
    for (const skeleton::MeasureCrop& measure : result.measures) {
        if (measure.index == index)
            return &measure;
    }
    return nullptr;
}

// 裁片像素必须等于页面同一区域（page_x/page_y 为页面坐标）；channels 一致。
void check_crop_pixels(const common::Image& page, const common::Image& crop, int page_x, int page_y,
                       int width, int height, const char* what) {
    INFO(what << " " << page_x << "," << page_y << " " << width << "x" << height);
    REQUIRE_FALSE(crop.empty());
    REQUIRE(crop.width == width);
    REQUIRE(crop.height == height);
    REQUIRE(crop.channels == page.channels);
    const std::array<std::pair<int, int>, 3> samples{
        {{0, 0}, {width / 2, height / 2}, {width - 1, height - 1}}};
    for (const auto& [x, y] : samples) {
        const int px = page_x + x;
        const int py = page_y + y;
        REQUIRE((px >= 0 && py >= 0 && px < page.width && py < page.height));
        for (int c = 0; c < crop.channels; ++c) {
            const std::size_t src = static_cast<std::size_t>(py) * page.stride() +
                                    static_cast<std::size_t>(px) * page.channels + c;
            const std::size_t dst = static_cast<std::size_t>(y) * crop.stride() +
                                    static_cast<std::size_t>(x) * crop.channels + c;
            CHECK(crop.pixels[dst] == page.pixels[src]);
        }
    }
}

// 本窗口 images[i] 属于 measures[i]：整格裁片/legacy staff+tab 子图逐像素等于页面裁区；
// 多行路径 images.rows 与 rows 同长，行图尺寸等于 row.box，staff/tab 兼容图取对应行图。
void check_window_images(const purify::PurifiedSet& set,
                         const skeleton::MeasureCropWindow& window) {
    REQUIRE(window.images.size() == window.measures.size());
    for (std::size_t i = 0; i < window.measures.size(); ++i) {
        const skeleton::MeasureCrop& measure = window.measures[i];
        const skeleton::MeasureCropImages& images = window.images[i];
        REQUIRE((measure.page >= 0 && measure.page < static_cast<int>(set.pages.size())));
        const std::vector<int> page_indices{measure.page};
        auto projected = purify::compose_pages(set, page_indices, true);
        REQUIRE(projected.ok());
        const common::Image& page = projected.value().front().image;
        check_crop_pixels(page, images.image, measure.box.x, measure.box.y, measure.box.width,
                          measure.box.height, "image");
        if (measure.rows.empty()) {
            CHECK(images.rows.empty());
            REQUIRE_FALSE(measure.staff_local_box.empty());
            check_crop_pixels(page, images.staff_image, measure.box.x + measure.staff_local_box.x,
                              measure.box.y + measure.staff_local_box.y,
                              measure.staff_local_box.width, measure.staff_local_box.height,
                              "staff_image");
            REQUIRE_FALSE(measure.tab_box.empty());
            check_crop_pixels(page, images.tab_image, measure.tab_box.x, measure.tab_box.y,
                              measure.tab_box.width, measure.tab_box.height, "tab_image");
            continue;
        }
        REQUIRE(images.rows.size() == measure.rows.size());
        int target_staff = -1;
        int first_tab = -1;
        for (std::size_t r = 0; r < measure.rows.size(); ++r) {
            const skeleton::MeasureRow& row = measure.rows[r];
            REQUIRE((row.kind == common::RowKind::kStaff || row.kind == common::RowKind::kTab));
            CHECK_FALSE(images.rows[r].empty());
            CHECK(
                (images.rows[r].width == row.box.width && images.rows[r].height == row.box.height));
            if (row.kind == common::RowKind::kStaff && row.target) {
                target_staff = static_cast<int>(r);
            }
            if (row.kind == common::RowKind::kTab && first_tab < 0)
                first_tab = static_cast<int>(r);
        }
        REQUIRE(target_staff >= 0);
        const common::Image& staff_row = images.rows[static_cast<std::size_t>(target_staff)];
        CHECK((images.staff_image.width == staff_row.width &&
               images.staff_image.height == staff_row.height &&
               images.staff_image.pixels == staff_row.pixels));
        if (first_tab >= 0) {
            const common::Image& tab_row = images.rows[static_cast<std::size_t>(first_tab)];
            CHECK((images.tab_image.width == tab_row.width &&
                   images.tab_image.height == tab_row.height &&
                   images.tab_image.pixels == tab_row.pixels));
        }
    }
}

common::Json prefix_by_measure(const common::Json& items, int last_measure) {
    common::Json kept = common::Json::array();
    for (const common::Json& item : items) {
        if (item.at("measure").get<int>() <= last_measure)
            kept.push_back(item);
    }
    return kept;
}

// 跑一次会话：逐窗口 append/take；每次 append 后静默刷新必须让派生 meta 成为整批 meta 的前缀
// （key/clef/time 变化不重复、不越界）；finish 前后 meta/measures 不因二次 pass 改变；最终
// to_json 与整批逐字节相同（含 warnings）。
void check_session_equivalence(const purify::PurifiedSet& set, int k,
                               const common::Json& base_json) {
    const std::string base_text = common::write_json_string(base_json);
    const std::size_t base_warnings = base_json.at("warnings").size();
    skeleton::SkeletonOptions options;
    options.window_pages = k;
    skeleton::SkeletonSession session(options);
    const int pages = static_cast<int>(set.pages.size());
    int seen = 0;
    for (int start = 0; start < pages; start += k) {
        const int end_page = std::min(pages, start + k);
        std::size_t begin = 0;
        while (begin < set.systems.size() && set.systems[begin].system.page < start) {
            ++begin;
        }
        std::size_t end = begin;
        while (end < set.systems.size() && set.systems[end].system.page < end_page) {
            ++end;
        }
        REQUIRE(session
                    .append_window(std::span<const purify::PurifiedSystem>(
                        set.systems.data() + begin, end - begin))
                    .ok());
        auto window = session.take_window();
        REQUIRE(window.ok());
        check_window_images(set, window.value());
        for (const skeleton::MeasureCrop& measure : window.value().measures) {
            CHECK(measure.index == seen + 1);
            ++seen;
        }
        REQUIRE(seen > 0);
        const common::Json current = skeleton::to_json(session.result());
        for (const char* key :
             {"key_changes", "clef_changes", "time_signatures", "time_sig_events"}) {
            INFO("K=" << k << " after " << seen << " measures, meta." << key);
            CHECK(current.at("meta").at(key) ==
                  prefix_by_measure(base_json.at("meta").at(key), seen));
        }
        CHECK(current.at("warnings").size() <= base_warnings);
    }
    auto empty = session.take_window();
    REQUIRE(empty.ok());
    CHECK(empty.value().measures.empty());
    CHECK(empty.value().images.empty());
    // finish 前（所有 append 之后，最后一次静默刷新已跑）：meta 与 measures 必须已等于整批；
    // finish 带 warning 重跑 5 个 pass 只补 warning，不得重复/改变数据。
    const common::Json before = skeleton::to_json(session.result());
    REQUIRE(session.finish().ok());
    const common::Json after = skeleton::to_json(session.result());
    INFO("K=" << k);
    CHECK(after.at("meta") == before.at("meta"));
    CHECK(after.at("measures") == before.at("measures"));
    CHECK(common::write_json_string(after) == base_text);
    skeleton::SkeletonResult moved = session.take_result();
    CHECK(common::write_json_string(skeleton::to_json(moved)) == base_text);
}

void check_all_windows(const purify::PurifiedSet& set, const skeleton::SkeletonResult& base) {
    const common::Json base_json = skeleton::to_json(base);
    for (int k = 1; k <= 4; ++k)
        check_session_equivalence(set, k, base_json);
}

} // namespace

TEST_CASE("skeleton window: 合成 5 页 build_skeleton vs SkeletonSession K=1..4 逐字节一致",
          "[skeleton][window]") {
    const purify::PurifiedSet set = synthetic_set();
    const skeleton::SkeletonResult base = batch_build(set);
    REQUIRE(base.measures.size() == 17);
    const std::string base_text = common::write_json_string(skeleton::to_json(base));
    // build_skeleton 按 window_pages 内部分窗（默认 2；0=整批）；K=1..4 都与整批相同。
    for (const int k : {0, 1, 2, 3, 4}) {
        skeleton::SkeletonOptions options;
        options.window_pages = k;
        auto built = skeleton::build_skeleton(set, options);
        REQUIRE(built.ok());
        INFO("build_skeleton K=" << k);
        CHECK(common::write_json_string(skeleton::to_json(built.value())) == base_text);
    }
    CHECK(skeleton::SkeletonOptions{}.window_pages == 2); // 默认 K=2
    check_all_windows(set, base);
}

TEST_CASE("skeleton window: window_pages 越界报错；0=整批（单窗口全部页）", "[skeleton][window]") {
    const purify::PurifiedSet set = synthetic_set();
    for (const int bad : {-1, 5, 99}) {
        skeleton::SkeletonOptions options;
        options.window_pages = bad;
        auto built = skeleton::build_skeleton(set, options);
        REQUIRE_FALSE(built.ok());
        CHECK(built.error().code == common::ErrorCode::kSkeletonFailed);
        CHECK(built.error().message.find("window_pages") != std::string::npos);
        skeleton::SkeletonSession session(options);
        auto appended = session.append_window(set.systems);
        REQUIRE_FALSE(appended.ok());
        CHECK(appended.error().code == common::ErrorCode::kSkeletonFailed);
        CHECK(appended.error().message.find("window_pages") != std::string::npos);
    }
    skeleton::SkeletonOptions all;
    all.window_pages = 0;
    skeleton::SkeletonSession session(all);
    REQUIRE(session.append_window(set.systems).ok());
    auto window = session.take_window();
    REQUIRE(window.ok());
    CHECK(window.value().measures.size() == 17);
    REQUIRE(session.finish().ok());
}

TEST_CASE("skeleton window: system_sort_printed 只允许一次整批 append",
          "[skeleton][window][sort]") {
    const purify::PurifiedSet set = synthetic_set();
    skeleton::SkeletonOptions options;
    options.system_sort_printed = true;
    options.window_pages = 1; // 排序模式下忽略；build_skeleton 一次交齐所有页
    auto built = skeleton::build_skeleton(set, options);
    REQUIRE(built.ok());
    const std::string expected = common::write_json_string(skeleton::to_json(built.value()));
    skeleton::SkeletonSession session(options);
    const std::span<const purify::PurifiedSystem> all(set.systems);
    REQUIRE(session.append_window(all).ok());
    auto window = session.take_window();
    REQUIRE(window.ok());
    CHECK(window.value().measures.size() == 17);
    auto second = session.append_window(all);
    REQUIRE_FALSE(second.ok());
    CHECK(second.error().code == common::ErrorCode::kSkeletonFailed);
    CHECK(second.error().message.find("single") != std::string::npos);
    REQUIRE(session.finish().ok());
    CHECK(common::write_json_string(skeleton::to_json(session.take_result())) == expected);
}

TEST_CASE("skeleton window: moved-from SkeletonSession 的 append/take/finish 报错",
          "[skeleton][window]") {
    skeleton::SkeletonOptions options;
    skeleton::SkeletonSession session(options);
    skeleton::SkeletonSession moved(std::move(session));
    (void)moved; // 只验证源会话的 moved-from 行为；目标会话仍需存活到析构
    auto appended = session.append_window({});
    REQUIRE_FALSE(appended.ok());
    CHECK(appended.error().code == common::ErrorCode::kSkeletonFailed);
    auto window = session.take_window();
    REQUIRE_FALSE(window.ok());
    CHECK(window.error().code == common::ErrorCode::kSkeletonFailed);
    auto finished = session.finish();
    REQUIRE_FALSE(finished.ok());
    CHECK(finished.error().code == common::ErrorCode::kSkeletonFailed);
}

TEST_CASE("skeleton window: P/bass/night_dancer 跨页 printed 链与 multi-rest 窗口等价",
          "[skeleton][window][fixture]") {
    const purify::PurifiedSet set = real_set("P/bass/night_dancer", nullptr, 4);
    const skeleton::SkeletonResult base = batch_build(set);
    REQUIRE(base.measures.size() == 81);
    // multi-rest（printed 30 展开 8 格 → 下一格 38）与跨页 printed 链：页 0 末 39 → 页 1 首 40 →
    // 页 2 首 64 → 页 3 首 90；K=1 时每条页边界都是独立窗口，链状态必须由会话跨窗口携带。
    CHECK(base.measures[18].printed == 30);
    CHECK(base.measures[18].multi_rest_count == 8);
    CHECK(base.measures[21].printed == 40);
    CHECK(base.measures[21].page == 1);
    CHECK(base.measures[45].printed == 64);
    CHECK(base.measures[67].printed == 86);
    CHECK(base.measures[67].multi_rest_count == 3);
    CHECK(base.measures[69].printed == 90);
    check_all_windows(set, base);
}

TEST_CASE("skeleton window: P/bass/ishizue_no_kakan 跨页拍号变更与页边界 printed warning",
          "[skeleton][window][fixture]") {
    const purify::PurifiedSet set = real_set("P/bass/ishizue_no_kakan", nullptr, 5);
    const skeleton::SkeletonResult base = batch_build(set);
    REQUIRE(base.measures.size() == 156);
    // 拍号在页 0/1/2/3 均有变化（页 2、页 3 属晚发变更）：m54(3/4) m62(4/4) m94(3/4) m98(3/4)
    // m100(4/4)；K=1 时每个页窗口结束后这些值不得被后续窗口改写。
    const std::array<std::tuple<int, int, int, int>, 5> times{
        {{2, 54, 3, 4}, {3, 62, 4, 4}, {4, 94, 3, 4}, {8, 98, 3, 4}, {9, 100, 4, 4}}};
    REQUIRE(base.meta.time_signatures.size() == 10);
    for (const auto& [pos, measure, beats, beat_type] : times) {
        const skeleton::TimeSignature& signature = base.meta.time_signatures[pos];
        CHECK(signature.measure == measure);
        CHECK(signature.beats == beats);
        CHECK(signature.beat_type == beat_type);
        const skeleton::MeasureCrop* crop = find_measure(base, measure);
        REQUIRE(crop != nullptr);
        CHECK(crop->time_beats == beats);
        CHECK(crop->time_beat_type == beat_type);
    }
    const skeleton::MeasureCrop* page0_last = find_measure(base, 31);
    const skeleton::MeasureCrop* page1_first = find_measure(base, 32);
    REQUIRE(page0_last != nullptr);
    REQUIRE(page1_first != nullptr);
    // 页 0 末格无号（printed=0，不改 expected_printed=43）；页 1 首格读 44 → 必报链断。
    // K=1 时页 1 是独立窗口：只有 expected_printed 跨窗口携带，这条 warning 才与整批一致。
    CHECK(page0_last->printed == 0);
    CHECK(page1_first->printed == 44);
    bool boundary_warning = false;
    for (const skeleton::SkeletonWarning& warning : base.warnings) {
        if (warning.code == "printed_chain_broken" &&
            warning.message == "printed 44 != expected 43") {
            boundary_warning = true;
        }
    }
    CHECK(boundary_warning);
    check_all_windows(set, base);
}

TEST_CASE("skeleton window: P/clarinet/swan_lake_waltz 跨页 key/clef 变更（晚发）窗口等价",
          "[skeleton][window][fixture]") {
    const common::RowPlan plan =
        instrument_row_plan(common::Instrument::kClarinet, {common::RowKind::kStaff});
    const purify::PurifiedSet set = real_set("P/clarinet/swan_lake_waltz", &plan, 4);
    const skeleton::SkeletonResult base = batch_build(set);
    REQUIRE(base.measures.size() == 293);
    REQUIRE(base.meta.key.has_value());
    CHECK(base.meta.key->fifths == 5); // 实图调号 5 个升号（旧期望 2# 是只读出前两枚）
    // key 变化：m130 页 2 → 1；m218/m227 页 3 → 0/5。clef 变化：m218 页 3 → bass；m227 → treble。
    // （3.1deg header 残格已按 min_measure_width_deg=5deg 丢弃，之后内部索引前移 1。）
    REQUIRE(base.meta.key_changes.size() == 3);
    CHECK(base.meta.key_changes[0].measure == 130);
    CHECK(base.meta.key_changes[0].fifths == 1);
    CHECK(base.meta.key_changes[1].measure == 218);
    CHECK(base.meta.key_changes[1].fifths == 0);
    CHECK(base.meta.key_changes[2].measure == 227);
    CHECK(base.meta.key_changes[2].fifths == 5);
    REQUIRE(base.meta.clef_changes.size() == 2);
    CHECK(base.meta.clef_changes[0].measure == 218);
    CHECK(base.meta.clef_changes[0].clef == skeleton::Clef::kBass);
    CHECK(base.meta.clef_changes[1].measure == 227);
    CHECK(base.meta.clef_changes[1].clef == skeleton::Clef::kTreble);
    REQUIRE(find_measure(base, 130) != nullptr);
    CHECK(find_measure(base, 130)->page == 2);
    REQUIRE_FALSE(find_measure(base, 130)->rows.empty()); // rows=1 多行路径
    const skeleton::MeasureCrop* m218 = find_measure(base, 218);
    REQUIRE(m218 != nullptr);
    CHECK(m218->rows[0].clef == skeleton::Clef::kBass);
    check_all_windows(set, base);
}

TEST_CASE("skeleton window: P/piano/parade 多行行图与 measures 同下标对齐",
          "[skeleton][window][fixture]") {
    const common::RowPlan plan = instrument_row_plan(
        common::Instrument::kPiano, {common::RowKind::kStaff, common::RowKind::kStaff});
    const purify::PurifiedSet set = real_set("P/piano/parade", &plan, 1);
    const skeleton::SkeletonResult base = batch_build(set);
    REQUIRE(base.measures.size() == 3);
    for (const skeleton::MeasureCrop& measure : base.measures) {
        REQUIRE(measure.rows.size() == 2);
        CHECK(measure.rows[0].target);
        CHECK_FALSE(measure.rows[1].target);
    }
    check_all_windows(set, base);
}
