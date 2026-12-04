#pragma once

// CLI 参数与入口：只用 public API，不读层内 DTO 字段。
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::cli {

// dump 分级：json=只写 JSON；core=JSON+assessment 必需裁片 PNG；crops=JSON+裁片（跳过整页
// recognition/purify 大图）；full=现状（默认，逐字节不变）。
enum class DumpLevel { kJson, kCore, kCrops, kFull };
// review 分级：minimal=只写 1 页 purify review + annotations（assessment smoke 最小集）；
// full=现状（默认）。
enum class ReviewLevel { kMinimal, kFull };

const char* dump_level_name(DumpLevel level);
const char* review_level_name(ReviewLevel level);
std::optional<DumpLevel> parse_dump_level(const std::string& text);
std::optional<ReviewLevel> parse_review_level(const std::string& text);

struct RunOptions {
    std::vector<std::string> input;   // 目录（按文件名自然序）或多个文件（按给定顺序）
    std::filesystem::path out;
    std::filesystem::path dump_dir;
    std::filesystem::path review_root;
    std::filesystem::path config;
    std::string song;
    std::string review_name;
    std::string class_arg{"auto"};
    std::string until{"write"};
    std::string provider{"stub"};
    std::string rows_arg;   // --rows：单个小节的垂直结构，逗号分隔 staff|tab|number
    std::string review_group{"single"};
    int strings{0};
    int measure_index{-1};  // >=0：额外输出该显示单小节的 staff review 图
    bool dump{false};
    bool review{false};
    DumpLevel dump_level{DumpLevel::kFull};
    ReviewLevel review_level{ReviewLevel::kFull};
    std::string dump_level_arg{"full"};
    std::string review_level_arg{"full"};
    bool no_review{false};
    bool json{false};
    bool stitch_gaps{false};
    std::string stitch_domain_arg{"ordered_sequence"};  // --stitch-domain：scan|ordered_sequence|video_row
    bool detect_systems{false};   // --detect-systems：purify 产出 systems[]
    bool restack{false};          // --restack：purify 重排成只含乐谱行的页（隐含 detect）
    int input_max_side_px{0};     // --input-max-side-px：输入降采样最长边（0=按 class 默认）
    int page_max_side_px{0};      // --page-max-side-px：输出页最长边（0=按 class 默认）
    bool strict{false};           // --strict：写出有损（lossy）即失败，不落盘
    // writer metadata（--until write）：skeleton/measure 不读这些全局信息，由 CLI 提供。
    std::string title;
    std::string artist;
    std::string tabber;
    std::vector<int> tuning;      // GP5 MIDI，低音弦在前；空=标准贝斯调弦
    int tempo{0};                 // 0=未提供（assemble 按 120 + warning）
    int fret_count{24};
    int clef_transpose{-12};
};

std::optional<recognition::InputClass> parse_input_class(const std::string& text);

// --rows 解析：逗号分隔的 staff/tab/number；有非法项或超过 8 项返回 nullopt。
std::optional<std::vector<recognition::RowKind>> parse_rows(const std::string& text);

// 解析参数并执行；返回值即进程退出码。
int run_cli(int argc, char** argv);

// 开发/测试入口：把 ScoreDocument JSON 写成 .gp5（不读图、不装配）。
// repeat 只用于基准测试（同一文档重复写 N 次）；strict 时有损即返回失败（退出码非 0）。
int write_command(const std::string& score_doc_path, const std::filesystem::path& out,
                  const std::filesystem::path& dump_dir, int repeat, bool json_mode,
                  bool strict = false);

}  // namespace aiaomr::cli
