// P0-12：provider=stub 回放（文件/目录）与 deepseek 缓存语义（离线，不访问网络）。
// CLI 层的 provider/stub-path 参数校验由 src/cli/tests/unit/paths_test.cpp 覆盖。
#include "catch_amalgamated.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "../../classify/client.hpp"
#include "../../recognize.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;
namespace recognition = aiaomr::recognition;
namespace internal = aiaomr::recognition::internal;
namespace fs = std::filesystem;

namespace {

common::Image make_image() {
    common::Image image;
    image.width = 64;
    image.height = 64;
    image.channels = 3;
    image.pixels.assign(64 * 64 * 3, 255);
    return image;
}

// 把 profile JSON 包成 OpenAI 兼容的 chat/completions 响应体，供注入 transport 使用。
std::string chat_response(const std::string& content) {
    common::Json body;
    body["choices"] = common::Json::array();
    body["choices"].push_back(common::Json{{"message", common::Json{{"content", content}}}});
    return body.dump();
}

} // namespace

TEST_CASE("P0-12: provider=stub 回放响应文件并保持 provider=stub", "[recognition][stub]") {
    recognition::RecognizeOptions options;
    options.provider = "stub";
    options.stub_path = aiaomr::test::fixtures_dir() / "default.json";
    options.prompt_path = aiaomr::test::prompts_dir();

    const auto profile = recognition::recognize(make_image(), options);
    REQUIRE(profile.ok());
    CHECK(profile.value().cls == recognition::InputClass::kP);
    CHECK(profile.value().provider == "stub");
    CHECK(profile.value().confidence == 1.0);
    CHECK(profile.value().rows == std::vector<recognition::RowKind>{recognition::RowKind::kStaff,
                                                                    recognition::RowKind::kTab});
    CHECK(profile.value().row_plan ==
          common::row_plan_from_kinds({recognition::RowKind::kStaff, recognition::RowKind::kTab}));
    CHECK(profile.value().prompt_version == "recognition-classify-3");
    CHECK(profile.value().schema_version == std::string(recognition::kProfileSchemaVersion));
}

TEST_CASE("P0-12: provider=stub 目录回放优先 <hash>.json，缺失回落 default.json",
          "[recognition][stub]") {
    const auto dir = aiaomr::test::temp_dir("recognition_stub_dir");
    const common::Image image = make_image();
    const std::string hash_name = internal::stub_response_name(image);
    REQUIRE(aiaomr::test::write_text_file(dir / (hash_name + ".json"),
                                          R"({"class":"V","instrument":"guitar","rows":[]})"));
    REQUIRE(aiaomr::test::write_text_file(dir / "default.json", R"({"class":"P"})"));

    recognition::RecognizeOptions options;
    options.provider = "stub";
    options.stub_path = dir;
    options.prompt_path = aiaomr::test::prompts_dir();

    const auto matched = recognition::recognize(image, options);
    REQUIRE(matched.ok());
    CHECK(matched.value().cls == recognition::InputClass::kV);
    CHECK(matched.value().provider == "stub");
    CHECK(matched.value().instrument == recognition::Instrument::kGuitar);

    // 同尺寸但像素不同 → 指纹不同 → 目录里没有该 hash 文件，回落 default.json。
    common::Image other = image;
    other.pixels[0] = 0;
    const auto fallback = recognition::recognize(other, options);
    REQUIRE(fallback.ok());
    CHECK(fallback.value().cls == recognition::InputClass::kP);
    CHECK(fallback.value().provider == "stub");
}

TEST_CASE("P0-12: deepseek 返回 Unknown 不落缓存", "[recognition][deepseek][cache]") {
    aiaomr::test::ScopedEnvironmentVariable api_key("DEEPSEEK_API_KEY", "test-key");
    const auto dir = aiaomr::test::temp_dir("recognition_deepseek_unknown");
    recognition::RecognizeOptions options;
    options.provider = "deepseek";
    options.prompt_path = aiaomr::test::prompts_dir();
    options.cache_dir = dir / "cache";
    options.model = "test-model";
    options.max_retries = 0;

    const internal::HttpTransport transport = [](const internal::HttpRequest&) {
        internal::HttpResponse response;
        response.status_code = 200;
        response.body = chat_response(R"({"class":"Unknown","instrument":"unknown","rows":[]})");
        return response;
    };
    std::vector<std::string> warnings;
    const auto profile =
        internal::recognize_with_transport(make_image(), options, transport, &warnings);
    REQUIRE(profile.ok());
    CHECK(profile.value().cls == recognition::InputClass::kUnknown);
    CHECK(profile.value().provider == "deepseek");
    CHECK(profile.value().confidence == 0.0);

    // 只有成功且非 Unknown 才落盘：cache 目录不应出现任何缓存文件。
    bool has_cache_file = false;
    if (fs::exists(options.cache_dir)) {
        for (const auto& entry : fs::directory_iterator(options.cache_dir)) {
            has_cache_file = has_cache_file || entry.is_regular_file();
        }
    }
    CHECK_FALSE(has_cache_file);
}

TEST_CASE("P0-12: 改 suffix.md 内容导致缓存 miss 并重新请求", "[recognition][deepseek][cache]") {
    aiaomr::test::ScopedEnvironmentVariable api_key("DEEPSEEK_API_KEY", "test-key");
    const auto dir = aiaomr::test::temp_dir("recognition_suffix_cache");
    const fs::path prompts = dir / "prompts";
    REQUIRE(fs::create_directories(prompts));
    for (const char* name : {"classify.md", "suffix.md", "versions.toml"}) {
        REQUIRE(fs::copy_file(aiaomr::test::prompts_dir() / name, prompts / name,
                              fs::copy_options::overwrite_existing));
    }
    recognition::RecognizeOptions options;
    options.provider = "deepseek";
    options.prompt_path = prompts;
    options.cache_dir = dir / "cache";
    options.model = "test-model";
    options.max_retries = 0;
    const common::Image image = make_image();

    int requests = 0;
    const auto transport = [&requests](const std::string& content) {
        return [&requests, content](const internal::HttpRequest&) {
            ++requests;
            internal::HttpResponse response;
            response.status_code = 200;
            response.body = chat_response(content);
            return response;
        };
    };
    const std::string p_content = R"({"class":"P","instrument":"bass","rows":["staff","tab"]})";
    const std::string v_content = R"({"class":"V","instrument":"bass","rows":[]})";
    std::vector<std::string> warnings;

    auto first =
        internal::recognize_with_transport(image, options, transport(p_content), &warnings);
    REQUIRE(first.ok());
    CHECK(first.value().cls == recognition::InputClass::kP);
    CHECK(first.value().provider == "deepseek");
    CHECK(requests == 1);

    // 同一 suffix 内容：命中缓存，不发第二次请求（即使 transport 会返回 V）。
    auto second =
        internal::recognize_with_transport(image, options, transport(v_content), &warnings);
    REQUIRE(second.ok());
    CHECK(second.value().cls == recognition::InputClass::kP);
    CHECK(requests == 1);

    // 改 suffix.md 内容：键变化 → miss → 重新请求（得到 V）。
    const std::string suffix = aiaomr::test::read_text_file(prompts / "suffix.md");
    REQUIRE(aiaomr::test::write_text_file(prompts / "suffix.md", suffix + "\nExtra hint.\n"));
    auto third =
        internal::recognize_with_transport(image, options, transport(v_content), &warnings);
    REQUIRE(third.ok());
    CHECK(third.value().cls == recognition::InputClass::kV);
    CHECK(requests == 2);

    // 两个键各一份缓存；无 .tmp 残留。
    std::size_t cache_files = 0;
    for (const auto& entry : fs::directory_iterator(options.cache_dir)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        ++cache_files;
        CHECK(entry.path().extension() != ".tmp");
    }
    CHECK(cache_files == 2);
}
