#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "../synthetic_page.hpp"
#include "../../internal.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace synth = aiaomr::skeleton::test;

namespace {

namespace fs = std::filesystem;

// 构建产物与临时产物统一落在 build/team/review/ 下；用 __FILE__ 推导仓库根，
// 找不到 assessment/ 时再从 cwd 向上找，兼容不同 ctest 工作目录。
fs::path repo_root() {
    fs::path path(__FILE__);
    for (int i = 0; i < 5; ++i) {
        path = path.parent_path();
    }
    if (fs::is_directory(path / "assessment")) {
        return path;
    }
    fs::path cwd = fs::current_path();
    for (int i = 0; i < 8; ++i) {
        if (fs::is_directory(cwd / "assessment")) {
            return cwd;
        }
        if (cwd.has_parent_path()) {
            cwd = cwd.parent_path();
        }
    }
    return path;
}

fs::path temp_dir(const std::string& name) {
    const fs::path dir = repo_root() / "build" / "team" / "review" / "test_tmp" / name;
    std::error_code ignored;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir, ignored);
    return dir;
}

std::vector<uint8_t> read_bytes(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(stream),
                                std::istreambuf_iterator<char>());
}

bool exists(const fs::path& dir, const std::string& name) {
    return fs::is_regular_file(dir / name);
}

common::Rect measure_box(int index) {   // 手工 result 的 3 个显示格（2 系统）
    switch (index) {
        case 1:
            // 首格框从 header 右侧开始，header 区 = system band 左侧到框左缘。
            return common::Rect{60, 45, 160, 156};
        case 2:
            return common::Rect{220, 45, 180, 156};
        default:
            return common::Rect{60, 295, 160, 156};
    }
}

common::Image crop_rgb(const common::Image& image, const common::Rect& rect) {    const common::Rect box = common::intersect(rect, common::Rect{0, 0, image.width, image.height});
    common::Image out;
    if (box.empty() || image.channels != 3) {
        return out;
    }
    out.width = box.width;
    out.height = box.height;
    out.channels = 3;
    out.pixels.resize(static_cast<std::size_t>(box.width) * box.height * 3);
    for (int row = 0; row < box.height; ++row) {
        const uint8_t* source = image.row(box.y + row) + static_cast<std::size_t>(box.x) * 3;
        std::copy(source, source + static_cast<std::size_t>(box.width) * 3,
                  out.pixels.begin() + static_cast<std::size_t>(row) * box.width * 3);
    }
    return out;
}

purify::PurifiedSet make_purified_page(const common::Image& image) {
    purify::PurifiedSet set;
    purify::PurifiedPage page;
    page.image = image;
    page.content = common::Rect{0, 0, image.width, image.height};
    page.index = 0;
    page.source_id = "synthetic";
    set.pages.push_back(std::move(page));
    set.report.output_pages = 1;
    return set;
}

common::Image synthetic_page() {    synth::PageSpec spec;
    spec.width = 900;
    spec.height = 520;
    spec.staff_top = 60;
    spec.staff_spacing = 10;
    spec.tab_gap_lines = 40;
    spec.tab_spacing = 15;
    spec.bar_x = {40.0f, 220.0f, 400.0f, 760.0f};
    common::Image image = synth::make_score_page(spec);
    constexpr int kSecondSystemOffset = 250;
    for (int y = 0; y < 120; ++y) {
        const int source_y = spec.staff_top + y;
        const int target_y = source_y + kSecondSystemOffset;
        if (source_y >= image.height || target_y >= image.height) {
            break;
        }
        const uint8_t* source = image.row(source_y);
        uint8_t* target = image.row(target_y);
        std::copy(source, source + static_cast<std::size_t>(spec.width) * 3, target);
    }
    return image;
}

// 手工 result：2 个系统、3 个显示格，带 marks/多小节休止/header/warning 的 hook 数据。
skeleton::SkeletonResult make_manual_result(const common::Image& page) {
    skeleton::SkeletonResult result;
    result.meta.string_count = 4;
    result.meta.clef = skeleton::Clef::kBass;
    result.meta.systems = {
        skeleton::SystemLayout{1, 0, common::Rect{20, 45, 840, 156}, 10.0f,
                               {60.0f, 70.0f, 80.0f, 90.0f, 100.0f},
                               {140.0f, 155.0f, 170.0f, 185.0f}},
        skeleton::SystemLayout{2, 0, common::Rect{20, 295, 840, 156}, 10.0f,
                               {310.0f, 320.0f, 330.0f, 340.0f, 350.0f},
                               {390.0f, 405.0f, 420.0f, 435.0f}},
    };
    for (int index = 1; index <= 3; ++index) {
        skeleton::MeasureCrop measure;
        measure.index = index;
        measure.page = 0;
        measure.system = index <= 2 ? 1 : 2;
        measure.box = measure_box(index);
        measure.deg = 10.0f;
        measure.image = crop_rgb(page, measure.box);
        measure.printed = index == 1 ? 5 : 0;
        measure.multi_rest_count = index == 3 ? 3 : 1;
        measure.header_clipped = index == 1;
        result.measures.push_back(std::move(measure));
    }
    result.meta.barlines = {
        skeleton::BarlineMark{1, skeleton::BarlineKind::kDouble},
        skeleton::BarlineMark{2, skeleton::BarlineKind::kRepeatStart},
    };
    result.meta.repeat_counts = {skeleton::RepeatMark{2, 2}};
    result.meta.endings = {skeleton::EndingMark{1, 3, 1}};
    result.meta.navigations = {skeleton::NavigationMark{1, skeleton::NavigationKind::kSegno}};
    result.meta.multi_rests = {skeleton::MultiRestMark{3, 3}};
    result.warnings = {
        skeleton::SkeletonWarning{"crop_scaled", "synthetic crop warning",
                                  common::Rect{700, 60, 120, 120}},
        skeleton::SkeletonWarning{"no_system", "synthetic global warning", std::nullopt},
    };
    return result;
}

common::Json load_annotations(const fs::path& dir) {
    const auto parsed = common::parse_json_file(dir / "annotations.skeleton.json");
    REQUIRE(parsed.ok());
    return parsed.value();
}

std::set<std::string> kinds_of(const common::Json& annotations) {
    std::set<std::string> kinds;
    for (const auto& item : annotations["items"]) {
        kinds.insert(item["kind"].get<std::string>());
    }
    return kinds;
}

}  // namespace

TEST_CASE("review: 合成 2 系统 3 格 result 输出契约", "[skeleton][review]") {
    const common::Image page = synthetic_page();
    const skeleton::SkeletonResult result = make_manual_result(page);
    const purify::PurifiedSet set = make_purified_page(page);
    const fs::path dir = temp_dir("contract");
    detail::render_review(set, result, detail::ReviewOptions{dir, true, true});

    for (const char* name : {"page_001.systems.png", "page_001.measures.png",
                             "systems_contact.png", "measures_contact.png",
                             "annotations.skeleton.json"}) {
        REQUIRE(exists(dir, name));
    }

    const auto systems_png = common::decode_image(dir / "page_001.systems.png");
    REQUIRE(systems_png.ok());
    CHECK(systems_png.value().width >= page.width);
    // legend + 底部页脚使高度大于原页；原页内容不被裁切。
    CHECK(systems_png.value().height > page.height);
    const auto measures_png = common::decode_image(dir / "page_001.measures.png");
    REQUIRE(measures_png.ok());
    CHECK(measures_png.value().width >= page.width);
    for (const char* name : {"systems_contact.png", "measures_contact.png"}) {
        const auto contact = common::decode_image(dir / name);
        REQUIRE(contact.ok());
        CHECK(contact.value().width > 0);
        CHECK(contact.value().height > 0);
    }

    const common::Json annotations = load_annotations(dir);
    CHECK(annotations["schema_version"] == 1);
    CHECK(annotations["layer"] == "skeleton");
    CHECK(annotations["images_written"] == true);
    REQUIRE(annotations["files"].is_array());
    CHECK(annotations["files"].size() == 4);   // 2 张页面图 + 2 张 contact
    bool has_page_file = false;
    bool has_contact_file = false;
    for (const auto& file : annotations["files"]) {
        CHECK(file.contains("image"));
        CHECK(file.contains("space"));
        CHECK(file.contains("scale"));
        CHECK(file["written"] == true);
        if (file["space"] == "page") {
            has_page_file = true;
            CHECK(file["scale"].is_number());
        } else {
            has_contact_file = true;
            CHECK(file["space"] == "contact");
        }
    }
    CHECK(has_page_file);
    CHECK(has_contact_file);

    REQUIRE(annotations["items"].is_array());
    CHECK(annotations["items"].size() >= 9);
    const std::set<std::string> kinds = kinds_of(annotations);
    for (const char* expected : {"system", "measure", "printed_number", "multirest",
                                 "excluded_header", "barline", "repeat", "ending", "navigation",
                                 "warning"}) {
        CHECK(kinds.count(expected) == 1);
    }
    bool has_global_warning_reason = false;
    for (const auto& item : annotations["items"]) {
        CHECK(item.contains("image"));
        CHECK(item.contains("space"));
        CHECK(item.contains("kind"));
        CHECK(item.contains("bbox"));
        CHECK(item.contains("color"));
        CHECK(item.contains("label"));
        CHECK(item.contains("confidence"));   // M2 固定 null，不伪造
        CHECK(item.contains("reason"));
        CHECK(item["confidence"].is_null());
        CHECK_FALSE(item["label"].get<std::string>().empty());
        const auto& bbox = item["bbox"];
        REQUIRE(bbox.is_array());
        REQUIRE(bbox.size() == 4);
        CHECK(bbox[0].get<int>() < bbox[2].get<int>());
        CHECK(bbox[1].get<int>() < bbox[3].get<int>());
        if (item["space"] == "page") {
            CHECK(bbox[0].get<int>() >= 0);
            CHECK(bbox[1].get<int>() >= 0);
            CHECK(bbox[2].get<int>() <= page.width);
            CHECK(bbox[3].get<int>() <= page.height);
        }
        if (item["kind"] == "warning" && item["reason"] == "no_system") {
            has_global_warning_reason = true;
        }
    }
    CHECK(has_global_warning_reason);
}

TEST_CASE("review: 两次渲染逐字节一致（确定性）", "[skeleton][review]") {
    const common::Image page = synthetic_page();
    const skeleton::SkeletonResult result = make_manual_result(page);
    const purify::PurifiedSet set = make_purified_page(page);
    const fs::path first = temp_dir("deterministic_a");
    const fs::path second = temp_dir("deterministic_b");
    detail::render_review(set, result, detail::ReviewOptions{first, true, true});
    detail::render_review(set, result, detail::ReviewOptions{second, true, true});
    for (const char* name : {"page_001.systems.png", "page_001.measures.png",
                             "systems_contact.png", "measures_contact.png",
                             "annotations.skeleton.json"}) {
        const std::vector<uint8_t> a = read_bytes(first / name);
        const std::vector<uint8_t> b = read_bytes(second / name);
        CAPTURE(name);
        REQUIRE_FALSE(a.empty());
        CHECK(a == b);
    }
}

TEST_CASE("review: images/json 开关只影响对应产物", "[skeleton][review]") {
    const common::Image page = synthetic_page();
    const skeleton::SkeletonResult result = make_manual_result(page);
    const purify::PurifiedSet set = make_purified_page(page);

    const fs::path json_only = temp_dir("json_only");
    detail::render_review(set, result, detail::ReviewOptions{json_only, false, true});
    CHECK(exists(json_only, "annotations.skeleton.json"));
    CHECK_FALSE(exists(json_only, "page_001.systems.png"));
    CHECK_FALSE(exists(json_only, "systems_contact.png"));
    const common::Json annotations = load_annotations(json_only);
    CHECK(annotations["images_written"] == false);
    CHECK(annotations["items"].size() > 0);   // 只出 JSON 时仍记录 overlay 几何
    CHECK(annotations["files"].empty());

    const fs::path images_only = temp_dir("images_only");
    detail::render_review(set, result, detail::ReviewOptions{images_only, true, false});
    CHECK(exists(images_only, "page_001.systems.png"));
    CHECK(exists(images_only, "systems_contact.png"));
    CHECK_FALSE(exists(images_only, "annotations.skeleton.json"));
}

TEST_CASE("review: 无页/空页不崩溃且不产页面图", "[skeleton][review]") {
    const skeleton::SkeletonResult empty;
    const purify::PurifiedSet empty_set;
    const fs::path dir = temp_dir("no_pages");
    detail::render_review(empty_set, empty, detail::ReviewOptions{dir, true, true});
    CHECK(exists(dir, "annotations.skeleton.json"));
    CHECK_FALSE(exists(dir, "page_001.systems.png"));
    CHECK_FALSE(exists(dir, "systems_contact.png"));
    const common::Json annotations = load_annotations(dir);
    CHECK(annotations["schema_version"] == 1);
    CHECK(annotations["items"].empty());
    CHECK(annotations["files"].empty());
}

TEST_CASE("review: 真实 build_skeleton 结果可直接渲染", "[skeleton][review]") {
    const auto set = synth::make_two_system_page();
    const auto result = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    REQUIRE(result.ok());
    const fs::path dir = temp_dir("real_synthetic");
    detail::render_review(set, result.value(), detail::ReviewOptions{dir, true, true});
    CHECK(exists(dir, "page_001.systems.png"));
    CHECK(exists(dir, "page_001.measures.png"));
    CHECK(exists(dir, "systems_contact.png"));
    CHECK(exists(dir, "measures_contact.png"));
    const common::Json annotations = load_annotations(dir);
    int measure_items = 0;
    for (const auto& item : annotations["items"]) {
        if (item["image"] == "page_001.systems.png" && item["kind"] == "measure") {
            ++measure_items;
        }
    }
    CHECK(measure_items == static_cast<int>(result.value().measures.size()));
}

TEST_CASE("review: P 三曲真实 skeleton 结果渲染", "[skeleton][review][corpus]") {
    const fs::path root = repo_root();
    // 测试产物放 test_tmp/corpus，CLI 抽查产物在 out/<unit>/dump/skeleton，两者不混。
    const fs::path output_root = root / "build" / "team" / "review" / "test_tmp" / "corpus";
    int rendered_units = 0;
    for (const char* unit : {"night_dancer", "old_man_and_sea", "kletka"}) {
        CAPTURE(unit);
        const fs::path images_dir = root / "assessment" / "P" / unit / "images";
        REQUIRE(fs::is_directory(images_dir));
        std::vector<fs::path> image_paths;
        for (const auto& entry : fs::directory_iterator(images_dir)) {
            if (entry.is_regular_file() && entry.path().extension() == ".png") {
                image_paths.push_back(entry.path());
            }
        }
        std::sort(image_paths.begin(), image_paths.end());
        REQUIRE_FALSE(image_paths.empty());

        std::vector<common::Image> frames;
        for (const fs::path& path : image_paths) {
            const auto decoded = common::decode_image(path);
            REQUIRE(decoded.ok());
            frames.push_back(decoded.value());
        }
        recognition::ImageProfile profile;
        profile.cls = recognition::InputClass::kP;
        profile.instrument = recognition::Instrument::kBass;
        profile.provider = "test";
        profile.confidence = 1.0;
        // 与 CLI pipeline 的 P 类参数一致（pipeline.cpp）：长边 >= 8192、关 median denoise、
        // deskew 只处理 >2°。用 2048 时净化输出过小，skeleton 检不出线组，不能代表真实链路。
        purify::PurifyOptions purify_options;
        purify_options.max_side_px = 8192;
        purify_options.enable_denoise = false;
        purify_options.min_deskew_deg = std::max(purify_options.min_deskew_deg, 2.0);
        const auto purified = purify::purify(
            std::span<const common::Image>(frames.data(), frames.size()), profile,
            purify_options);
        REQUIRE(purified.ok());
        REQUIRE(purified.value().pages.size() == frames.size());

        const auto built = skeleton::build_skeleton(purified.value(), skeleton::SkeletonOptions{});
        if (!built.ok()) {
            UNSCOPED_INFO(unit << " skeleton failed: " << built.error().message);
        }
        REQUIRE(built.ok());
        const skeleton::SkeletonResult& result = built.value();

        const fs::path out_dir = output_root / unit;
        detail::render_review(purified.value(), result,
                              detail::ReviewOptions{out_dir, true, true});

        for (std::size_t page = 0; page < purified.value().pages.size(); ++page) {
            char systems_name[64];
            char measures_name[64];
            std::snprintf(systems_name, sizeof(systems_name), "page_%03d.systems.png",
                          static_cast<int>(page) + 1);
            std::snprintf(measures_name, sizeof(measures_name), "page_%03d.measures.png",
                          static_cast<int>(page) + 1);
            CAPTURE(systems_name);
            CHECK(exists(out_dir, systems_name));
            CHECK(exists(out_dir, measures_name));
        }
        CHECK(exists(out_dir, "systems_contact.png"));
        CHECK(exists(out_dir, "measures_contact.png"));
        CHECK(exists(out_dir, "annotations.skeleton.json"));

        const common::Json annotations = load_annotations(out_dir);
        CHECK(annotations["schema_version"] == 1);
        CHECK(annotations["items"].size() > 0);
        int page_measure_items = 0;
        for (const auto& item : annotations["items"]) {
            const std::string image = item["image"].get<std::string>();
            const bool is_systems_overlay =
                image.rfind("page_", 0) == 0 && image.size() > 12 &&
                image.compare(image.size() - 12, 12, ".systems.png") == 0;
            if (is_systems_overlay && item["kind"] == "measure") {
                ++page_measure_items;
            }
        }
        CHECK(page_measure_items == static_cast<int>(result.measures.size()));
        ++rendered_units;
    }
    CHECK(rendered_units == 3);
}
