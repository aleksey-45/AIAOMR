#pragma once

// CLI 参数与入口：只用 public API，不读层内 DTO 字段。
#include <cctype>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::cli {

// dump 分级：json=只写 JSON；eval=JSON+measure 裁片 PNG（assessment 最小集）；
// core=JSON+cell 裁片（含 staff/tab 子图）；crops=JSON+裁片（跳过整页 recognition/purify 大图）；
// full=现状（默认，逐字节不变）。
enum class DumpLevel { kJson, kEval, kCore, kCrops, kFull };
// review 分级：minimal=只写 1 页 purify review + annotations（assessment smoke 最小集）；
// full=现状（默认）。
enum class ReviewLevel { kMinimal, kFull };

const char* dump_level_name(DumpLevel level);
const char* review_level_name(ReviewLevel level);
std::optional<DumpLevel> parse_dump_level(const std::string& text);
std::optional<ReviewLevel> parse_review_level(const std::string& text);

// --write-tracks：target=仅目标轨（默认）；all=全部轨；ids=显式 TrackId 列表（不自动补 target）。
enum class WriteTracksMode { kTarget, kAll, kIds };

struct WriteTrackSelection {
    WriteTracksMode mode{WriteTracksMode::kTarget};
    std::vector<std::string> track_ids; // 仅 kIds：按给出顺序、去重后校验（重复报错）
    bool operator==(const WriteTrackSelection&) const = default;
};

struct RunOptions {
    std::vector<std::string> input; // 目录（按文件名自然序）或多个文件（按给定顺序）
    std::filesystem::path out;
    std::filesystem::path dump_dir;
    std::filesystem::path review_root;
    // --config 可重复；按给出顺序深合并覆盖默认 configs/*.toml（后给的优先）。
    std::vector<std::filesystem::path> configs;
    std::string song;
    std::string review_name;
    std::string class_arg{"auto"};
    std::string until{"write"};
    // 默认 deepseek（无 key 回落 P + warning）；stub 必须显式给 --stub-path 或 config
    // [recognition] stub_path，避免把仓库内 fixture 当成默认结果。
    std::string provider{"deepseek"};
    std::filesystem::path stub_path;         // --stub-path：provider=stub 的回放文件或目录
    std::string rows_arg;                    // --rows 原值；run_cli 解析到 row_plan
    std::string instruments_arg;             // --instruments 原值（乐器→谱两级结构）
    std::optional<common::RowPlan> row_plan; // --rows 有效计划：覆盖 recognition 观察
    std::string write_tracks_arg{"target"};  // --write-tracks 原值
    WriteTrackSelection write_tracks;        // 解析结果（T19B 写轨阶段消费）
    std::string review_group{"single"};
    int strings{0};
    int measure_index{-1}; // >=0：额外输出该显示单小节的 staff review 图
    bool dump{false};
    bool review{false};
    DumpLevel dump_level{DumpLevel::kFull};
    ReviewLevel review_level{ReviewLevel::kFull};
    std::string dump_level_arg{"full"};
    std::string review_level_arg{"full"};
    bool no_review{false};
    bool json{false};
    // --stitch-domain：显式输入域 scan|ordered_sequence|video_row；未给（nullopt）时用 config 值。
    std::optional<std::string> stitch_domain;
    // 系统行识别默认开启；--detect-systems 仅保留兼容（默认即开、no-op）；无关闭 flag。
    bool detect_systems{true};
    bool restack{false};      // --restack：purify 重排成只含乐谱行的页（隐含 detect）
    int input_max_side_px{0}; // --input-max-side-px：输入降采样最长边（0=按 class 默认）
    int page_max_side_px{0};  // --page-max-side-px：输出页最长边（0=按 class 默认）
    // --window-systems：skeleton→measure/review 的系统窗口目标（按 PurifiedSet.systems 顺序）；
    // 1..16，默认 8。运行期选项，不进 config 表。窗口按整页系统组原子切分（同页系统不拆），
    // 达到/超过该目标后在页边界收窗（窗口可超过 N 条）；--until purify 按页流式处理。
    int window_systems{8};
    bool strict{false};       // --strict：写出有损（lossy）即失败，不落盘
    bool musicxml{false};     // --musicxml：--until write 另写同 stem 的 .musicxml
    // writer metadata（--until write）：skeleton/measure 不读这些全局信息，由 CLI 提供。
    std::string title;
    std::string artist;
    std::string tabber;
    std::vector<int> tuning; // 调弦 MIDI，低音弦在前；空=标准贝斯调弦
    int tempo{0};            // 0=未提供（assemble 按 120 + warning）
    int fret_count{24};
    int clef_transpose{-12};
};

std::optional<recognition::InputClass> parse_input_class(const std::string& text);

// --class 归一化：auto 原样返回；p/v/s 解析成功后返回 "P"/"V"/"S"（事件枚举与流式口径都按
// 大写）；非法值返回 nullopt。
std::optional<std::string> normalized_class_arg(const std::string& text);

// 旧 flat rows 兼容包装（pipeline.cpp 旧校验用）：解析成功返回首 pattern 的 kind 列表；
// 非法返回 nullopt。新代码用 parse_row_plan。
std::optional<std::vector<recognition::RowKind>> parse_rows(const std::string& text);

// --rows 新语法（T11）：`;` 分 pattern；行 token `[~]kind[:instrument][@track][*]` 逗号分隔；
// pattern 可加 `@page.system:` 绑定（1 起）。每 system 最多 16 行。旧 `staff,tab` 等价一个
// 未绑定 pattern（keep/unknown/无显式目标）。sax/other/drums/显式 unknown 不可作 kept 轨
// （CLI 无 transpose 语法；显式移调量走 RowSpec/API/manifest）。
common::Result<common::RowPlan> parse_row_plan(std::string_view text);

// --instruments：`[id=]instrument[:kind,kind...][*]` 用 ';' 分隔（从上到下），归一化为
// RowPlan；省略 kind 才用乐器默认（guitar/bass=staff+tab、piano/keys=staff+staff、其它=staff），
// 列了就严格按列表。与 --rows 二选一。
common::Result<common::RowPlan> parse_instruments(std::string_view text);

// --write-tracks：target|all|<TrackId,...>；显式 ids 不自动补 target（不静默漏写）。
common::Result<WriteTrackSelection> parse_write_tracks(std::string_view text);

// ---- review 清理安全策略（P0-1）----
// 受控生成根以 base（CLI 取当前工作目录）为基准：
//   - <base>/assessment/review（含自身及其子目录）；
//   - <base>/build/tmp 的严格子目录（不含 build/tmp 本身）。
// 任何不在受控根内的 --review-root 都是参数错误；清理前还要校验目标是受控根的严格子路径。
// 这些 helper 只做纯校验/受控删除，返回值语义统一为“未通过校验时不删除任何东西”。

// --review-group 白名单：single|P|V|S（区分大小写；拒绝空串、路径、.. 等）。
inline bool is_valid_review_group(std::string_view group);

// --review-root 校验：拒绝空串、含 .. 的路径、仓库根/语料目录/系统目录；允许相对路径（按 base
// 解析）。 成功返回规范化后的绝对路径；失败返回 nullopt 并写 error（调用方按参数错误退出码 3
// 处理）。
inline std::optional<std::filesystem::path> resolve_review_root(const std::filesystem::path& raw,
                                                                const std::filesystem::path& base,
                                                                std::string* error);

// 判断已解析路径是否位于受控生成根内（用于清理前的二次校验）。
inline bool is_controlled_review_root(const std::filesystem::path& resolved,
                                      const std::filesystem::path& base);

// 校验 remove_all 目标：group 白名单内、song 为安全单段（非 . / .. / 含分隔符）、
// 目标是受控根下 <review_root>/<group>/<song> 的严格子路径。失败写 error。
inline bool is_safe_review_unit_path(const std::filesystem::path& review_root,
                                     const std::string& group, const std::string& song,
                                     const std::filesystem::path& base, std::string* error);

// 受控清理：先校验再 remove_all；校验失败返回 false 且不删除任何目录。
inline bool clean_review_unit(const std::filesystem::path& review_root, const std::string& group,
                              const std::string& song, const std::filesystem::path& base,
                              std::string* error);

// 解析参数并执行；返回值即进程退出码。
int run_cli(int argc, char** argv);

// 开发/测试入口：把 ScoreDocument JSON 写成 .gp（不读图、不装配）。
// repeat 只用于基准测试（同一文档重复写 N 次）；strict 时有损即返回失败（退出码非 0）。
int write_command(const std::string& score_doc_path, const std::filesystem::path& out,
                  const std::filesystem::path& dump_dir, int repeat, bool json_mode,
                  bool strict = false);

// ---- review 路径策略的实现（header-only：参数校验纯函数，便于 CLI 单测不依赖完整编排）----
namespace review_path_detail {

inline std::filesystem::path normalize_path(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::path canonical = std::filesystem::weakly_canonical(path, error);
    if (!error) {
        return canonical;
    }
    error.clear();
    const std::filesystem::path absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

inline bool has_dotdot_component(const std::filesystem::path& path) {
    for (const std::filesystem::path& part : path) {
        if (part == "..") {
            return true;
        }
    }
    return false;
}

// 用词法相对路径判段数，避免 "assessment/review_x" 被字符串前缀误判为 "assessment/review" 子路径。
inline bool is_strict_descendant(const std::filesystem::path& child,
                                 const std::filesystem::path& parent) {
    const std::filesystem::path relative = child.lexically_relative(parent);
    if (relative.empty() || relative == ".") {
        return false;
    }
    return !has_dotdot_component(relative);
}

inline bool is_safe_path_segment(std::string_view text) {
    if (text.empty() || text == "." || text == "..") {
        return false;
    }
    for (const unsigned char ch : text) {
        if (ch < 0x20 || ch == '/' || ch == '\\' || ch == ':') {
            return false;
        }
    }
    return true;
}

// Windows 解析路径时会剥掉分量的尾随点/空格，并把 CON/NUL/COM1… 当设备而不是目录：
// `...` 会落到父目录、`<group>/<song>.` 等价于 `<group>/<song>`。song 必须是"落盘后仍等于
// 自身"的单段，否则 remove_all 的实际目标会偏离 <root>/<group>/<song>（`--song ...` 会删掉
// 整个 group）。通配符与 <>|" 本身不能作 Windows 文件名，一并拒绝。
inline bool is_safe_song_segment(std::string_view text) {
    if (!is_safe_path_segment(text)) {
        return false;
    }
    for (const unsigned char ch : text) {
        if (ch == '*' || ch == '?' || ch == '<' || ch == '>' || ch == '|' || ch == '"') {
            return false;
        }
    }
    if (text.back() == '.' || text.back() == ' ') {
        return false;
    }
    static constexpr std::string_view kReservedDevices[] = {
        "CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
        "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    const std::string_view stem = text.substr(0, text.find('.'));
    for (const std::string_view device : kReservedDevices) {
        if (stem.size() != device.size()) {
            continue;
        }
        bool same = true;
        for (std::size_t index = 0; index < stem.size(); ++index) {
            const char upper =
                static_cast<char>(std::toupper(static_cast<unsigned char>(stem[index])));
            if (upper != device[index]) {
                same = false;
                break;
            }
        }
        if (same) {
            return false;
        }
    }
    return true;
}

} // namespace review_path_detail

inline bool is_valid_review_group(std::string_view group) {
    return group == "single" || group == "P" || group == "V" || group == "S";
}

inline bool is_controlled_review_root(const std::filesystem::path& resolved,
                                      const std::filesystem::path& base) {
    using namespace review_path_detail;
    const std::filesystem::path base_path = normalize_path(base);
    const std::filesystem::path root = normalize_path(resolved);
    if (!root.is_absolute()) {
        return false;
    }
    const std::filesystem::path review = normalize_path(base_path / "assessment" / "review");
    const std::filesystem::path tmp = normalize_path(base_path / "build" / "tmp");
    if (root == review || is_strict_descendant(root, review)) {
        return true;
    }
    return is_strict_descendant(root, tmp);
}

inline std::optional<std::filesystem::path> resolve_review_root(const std::filesystem::path& raw,
                                                                const std::filesystem::path& base,
                                                                std::string* error) {
    using namespace review_path_detail;
    if (raw.empty()) {
        if (error != nullptr) {
            *error = "--review-root must not be empty";
        }
        return std::nullopt;
    }
    if (has_dotdot_component(raw)) {
        if (error != nullptr) {
            *error = "--review-root must not contain '..': " + raw.string();
        }
        return std::nullopt;
    }
    const std::filesystem::path base_path = normalize_path(base);
    const std::filesystem::path candidate =
        normalize_path(raw.is_absolute() ? raw : (base_path / raw));
    if (!is_controlled_review_root(candidate, base_path)) {
        if (error != nullptr) {
            *error = "--review-root must be under assessment/review or build/tmp: " + raw.string();
        }
        return std::nullopt;
    }
    return candidate;
}

inline bool is_safe_review_unit_path(const std::filesystem::path& review_root,
                                     const std::string& group, const std::string& song,
                                     const std::filesystem::path& base, std::string* error) {
    using namespace review_path_detail;
    if (!is_valid_review_group(group)) {
        if (error != nullptr) {
            *error = "--review-group must be single|P|V|S: " + group;
        }
        return false;
    }
    if (!is_safe_song_segment(song)) {
        if (error != nullptr) {
            *error = "review song name is not a safe single path segment: " + song;
        }
        return false;
    }
    const std::filesystem::path base_path = normalize_path(base);
    const std::filesystem::path root = normalize_path(review_root);
    if (!is_controlled_review_root(root, base_path)) {
        if (error != nullptr) {
            *error = "--review-root is not a controlled generation directory: " + root.string();
        }
        return false;
    }
    // 解析后必须仍是 <root>/<group>/<song>：weakly_canonical 一旦把 song 折叠掉（尾随点、
    // 设备名等），清理目标就不再是单个单元。
    const std::filesystem::path group_dir = normalize_path(root / group);
    const std::filesystem::path target = normalize_path(group_dir / song);
    if (target.parent_path() != group_dir || target.filename().string() != song) {
        if (error != nullptr) {
            *error =
                "review cleanup target does not resolve to <review-root>/<group>/<song>: " + song;
        }
        return false;
    }
    if (!is_strict_descendant(target, root)) {
        if (error != nullptr) {
            *error = "review cleanup target must be a strict subpath of --review-root";
        }
        return false;
    }
    if (!is_controlled_review_root(target, base_path)) {
        if (error != nullptr) {
            *error = "review cleanup target escapes the controlled generation directory";
        }
        return false;
    }
    return true;
}

inline bool clean_review_unit(const std::filesystem::path& review_root, const std::string& group,
                              const std::string& song, const std::filesystem::path& base,
                              std::string* error) {
    using namespace review_path_detail;
    if (!is_safe_review_unit_path(review_root, group, song, base, error)) {
        return false;
    }
    const std::filesystem::path target = normalize_path(normalize_path(review_root) / group / song);
    std::error_code remove_error;
    std::filesystem::remove_all(target, remove_error);
    if (remove_error) {
        if (error != nullptr) {
            *error = "cannot clean review unit " + target.string() + ": " + remove_error.message();
        }
        return false;
    }
    return true;
}

// ---- provider / stub_path 参数校验（P0-12，header-only 便于 CLI 单测）----
// --provider 白名单：deepseek|stub。--provider stub 必须显式提供 --stub-path 或 config
// [recognition] stub_path，且路径必须存在（文件=单响应；目录=按图像指纹/default.json 回放）。
// 校验与 --class 无关：--class 有值时仍先通过 provider/stub_path 校验，之后才走 class-hint
// 跳过 AI。

inline bool is_valid_provider(std::string_view provider) {
    return provider == "deepseek" || provider == "stub";
}

struct ProviderOptions {
    bool ok{false};
    std::filesystem::path stub_path; // provider=stub 时是规范化后的回放路径；deepseek 为空
    std::string error;
};

// 校验 run.provider 并解析 provider=stub 的回放路径：CLI 非空 --stub-path 优先于
// config_stub_path；相对路径按 base（CLI 取 cwd）解析；必须存在且为文件或目录。
// provider=deepseek 不需要 stub_path；非法 provider 即使带 --class 也返回 ok=false。
inline ProviderOptions resolve_provider_options(const RunOptions& run,
                                                const std::filesystem::path& config_stub_path,
                                                const std::filesystem::path& base) {
    using namespace review_path_detail;
    ProviderOptions result;
    if (!is_valid_provider(run.provider)) {
        result.error = "--provider must be deepseek|stub (got: " + run.provider + ")";
        return result;
    }
    if (run.provider != "stub") {
        result.ok = true;
        return result;
    }
    const std::filesystem::path raw = !run.stub_path.empty() ? run.stub_path : config_stub_path;
    if (raw.empty()) {
        result.error = "--provider stub requires --stub-path or config recognition.stub_path";
        return result;
    }
    const std::filesystem::path base_path = normalize_path(base);
    const std::filesystem::path candidate =
        normalize_path(raw.is_absolute() ? raw : (base_path / raw));
    std::error_code fs_error;
    const bool is_file = std::filesystem::is_regular_file(candidate, fs_error);
    fs_error.clear();
    const bool is_dir = !is_file && std::filesystem::is_directory(candidate, fs_error);
    if (!is_file && !is_dir) {
        result.error = "--stub-path not found (expected file or directory): " + raw.string();
        return result;
    }
    result.ok = true;
    result.stub_path = candidate;
    return result;
}

} // namespace aiaomr::cli
