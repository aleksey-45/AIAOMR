#pragma once

// purify 层公共 API：P/V/S 输入净化为 PurifiedSet（页面、内容框、掩码、报告）。
// 只做机械图像处理；不读音符、不调 AI。规范见 docs/spec/purify_spec.md。

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"

namespace aiaomr::purify {

using common::Result;

enum class PurifyClass { kP, kV, kS };

std::string_view purify_class_name(PurifyClass cls);

struct Mask {
    int width{0};
    int height{0};
    std::vector<uint8_t> bits;   // 0=可用；255=无证据（UI/遮挡）；按行存储

    bool empty() const { return width <= 0 || height <= 0 || bits.empty(); }
    std::size_t index(int x, int y) const {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
               static_cast<std::size_t>(x);
    }
    uint8_t at(int x, int y) const { return bits[index(x, y)]; }
};

// 系统内的一行：类别 + 线位（当前净化页坐标 y，自上而下）。
struct RowLine {
    common::RowKind kind{common::RowKind::kStaff};
    std::vector<float> lines;
};

// 跨帧合并的一段来源（P2.5）：来自第 frame 帧的 [y0, y1) 像素行。
struct MergePart {
    int frame{0};
    int y0{0};
    int y1{0};
};

// 一条乐谱行（系统）：一个“小节行”在页面上的完整垂直单元（五线 + TAB + 号行）。
// index 从 1 起跨页连续；page 是所在净化页下标。坐标均为当前净化页坐标
// （restack=true 时是重排页）。契约见 docs/spec/purify_system_contract_spec.md。
struct ScoreSystem {
    int index{0};
    int page{0};
    common::Rect band;    // 含号行/和弦提示 + 上下冗余白边
    common::Rect core;    // 只含线块（不含标记与冗余）
    float deg{0.0f};      // 谱线间距（px）；只有 TAB 行时按弦距换算并置 deg_estimated
    bool deg_estimated{false};
    std::vector<RowLine> rows;             // 行结构，自上而下，顺序与声明一致
    std::vector<common::RowKind> missing_rows;   // 声明了但没找到的行
    bool layout_inferred{false};           // true=声明为空，按 staff+TAB 配对推断
    std::vector<int> mark_rows;            // band 内属于号行/和弦提示的 rows 下标
    bool clipped_top{false};               // 上边界贴页顶，标记可能被切
    bool clipped_bottom{false};            // 下边界贴页底
    int source_page{0};                    // 重排前来自哪一页（-1=未知）
    std::vector<MergePart> merged_from;    // 跨帧合并证据；空=单帧
    double merge_confidence{1.0};          // 0..1；单帧恒为 1.0
};

// 一条系统在净化页内的来源证据：band 为页坐标矩形；merged_from 非空表示跨帧合并。
// 只有 V 拼接路径会产出（P/S 或单帧恒为空），由 apply 透传到 ScoreSystem。
struct SystemOrigin {
    common::Rect band;
    std::vector<MergePart> merged_from;
    double merge_confidence{1.0};
};

struct PurifiedPage {
    common::Image image;        // 净化后整页，RGB 8-bit；restack=true 时是重排页
    common::Rect content;       // 页面内的有效乐谱区域（页面坐标）
    Mask mask;                  // 与 image 同尺寸；P 类可全 0
    int index{0};               // 从 0 开始
    std::string source_id;      // 原文件名/帧号/段号（V 优先用输入文件名）
    std::vector<int> source_frames;  // 本页原始输入帧索引列表（assessment 严格门用）
    std::vector<int> seams;     // 拼接接缝的 y 像素（页面坐标，升序）；空=未拼接
    std::vector<ScoreSystem> systems;    // 空 = 本页未做系统识别
    bool restacked{false};      // image 是否为“只含乐谱行”的重排页
    std::vector<common::RowKind> layout; // 本页系统行声明结构；空=按 staff+TAB 推断
    std::vector<SystemOrigin> system_origins;   // 跨帧合并证据（仅 V）；空=无
};

// task-82/86：输入尺度归一化事件。用显式字段而非 warning，保证 batch/stream 两条路径的
// report.warnings 顺序/内容一致。V/S：estimated→[min,max] 界内钳制；P：页面实测 deg →
// 固定参考 20deg（page_max_side 只作物理上限，可能压不到 20）。
struct PurifyScaleEvent {
    int frame{0};
    int estimated_deg{0};   // 实测/估计的谱线间距（px，即 deg）；0=估计失败
    int target_deg{0};      // 目标 deg；P 恒为 20，V/S 为钳制目标
    double scale{1.0};
    std::string code;   // input_upscaled | input_downscaled | input_scale_ok | input_scale_unknown
};

using PurifyWarning = common::Warning;

struct PurifyReport {
    PurifyClass cls{PurifyClass::kP};
    std::vector<PurifyWarning> warnings;
    int input_frames{0};
    int dropped_frames{0};
    int output_pages{0};
    double duration_ms{0.0};
    // task-82：输入尺度归一化事件（batch/stream 两条路径都填；不用 warning 以保持
    // report.warnings 顺序/内容一致）。序列化见 evidence/serialize.cpp。
    std::vector<PurifyScaleEvent> input_scale_events;
    // 行模式 assembly 诊断 JSON（仅 V row-mode；--dump 时写到
    // <dump>/purify/stitch_assembly.json）。不参与 report.json/to_json 与任何判定。
    std::string stitch_assembly_json;
    // 页面收口降级：缩放后线厚/线距低于检测下限，或评估模式下 UI 覆盖过高。
    // true 时 assessment 应把该 unit 视为 degraded（门不静默通过）；warnings 里有 *_degraded 原因。
    bool degraded{false};
};

struct PurifiedSet {
    std::vector<PurifiedPage> pages;
    PurifyReport report;
};

// 输入域（M4 显式声明；不由文件名/帧数猜）：
//   scan=P/S 扫描/长图（旧路径），ordered_sequence=按捕获顺序排列的 V 截图（旧顺序拼接），
//   video_row=V 视频截图逐行切分/去重（行模式）。
enum class StitchDomain { kScan, kOrderedSequence, kVideoRow };

struct PurifyOptions {
    bool enable_deskew{true};
    bool enable_denoise{true};     // normalize 的 3x3 中值去噪；关闭后只统一 RGB
    double min_deskew_deg{0.5};
    double max_deskew_deg{5.0};
    double min_overlap{0.05};
    double max_ui_cover{0.40};
    double content_margin{0.01};
    // max_side_px 语义已拆分（M7/P0-1），仅作兼容别名/未设置 input/page 时的 fallback：
    // 输出侧旧代码仍读它，CLI 会把它镜像成 page_max_side_px。新代码请用下面的显式键。
    int max_side_px{4096};        // deprecated：兼容旧配置/输出侧调用，不再同时管输入与页上限
    // 输入谱线间距上下界（task-82）：**只对 V/S 生效**，deg<min 放大、deg>max 缩小到界内；
    // [min,max] 内不动。0=该方向关闭；缩放倍数上限 max_input_upscale/downscale。
    // P 不走这套上下界：P 在页面内实测 staff 线距后统一到 20deg（见 p_flow）。
    double min_staff_spacing_px{20.0};
    double max_staff_spacing_px{30.0};
    double max_input_upscale{2.0};
    double max_input_downscale{2.0};
    int input_max_side_px{0};     // 输入图降采样最长边（0=用 max_side_px；CLI 默认 P 8192、V/S 5120）
    int page_max_side_px{0};      // 输出页最长边（0=用 max_side_px）
    int max_pages{64};
    std::vector<std::string> source_ids;   // P 多页的来源标识；空则自动生成 frame_XXX
    bool stitch_gaps{false};               // V：无可信重叠时按输入顺序直接接上（默认仍多页）
    bool clean_video_ui{false};           // V：拼页前裁/抹 UI 条并裁空白边（视频截图适配）
    bool system_stitch{false};            // V：按系统带对齐/去重拼页（优先于整帧拼接）
    // V 行模式：逐帧切出完整系统行，跨帧去重后重新打包成页；行顺序不保证（skeleton 按
    // 印刷号排序）。只对 system_stitch 生效，默认开。默认还会先检测输入帧是否已按顺序
    // 排列（相邻帧系统带能可靠重叠/合并）：已有序输入自动回旧顺序拼接路径，保持逐字节
    // 既有输出；检测失败（乱序/缺帧）才真正走行模式。
    bool row_mode{true};
    // 已废弃（M4 起由 stitch_domain 显式声明）；保留字段仅兼容旧配置解析。
    bool row_mode_force{false};
    // 页面级 Mask 只服务 dump/review 证据（UI 区域叠加、report.coverage），下游层不读。
    // 默认不产：P 类本来恒全 0，V 类拼页用完即弃；开启后按页保留 1 B/px。
    // M4：输入域显式声明（CLI --stitch-domain / configs stitch_domain）。
    StitchDomain stitch_domain{StitchDomain::kOrderedSequence};
    // V ordered_sequence：输入页边界即输出页边界（source frame 变化时 flush_page；
    // 同一帧内仍按 max_side 切页）。默认开：新前端有序图片一图一页；旧滚动视频语料可关。
    bool preserve_input_pages{true};
    // V ordered_sequence：拼贴前用谱线组检测 music ROI，裁掉 ROI 外的标题/页眉/播放器 UI，
    // 并用 UI profile（整行暗条/彩色 overlay）抹白 ROI 内 UI。默认 false：现有 V 旧单元
    // （P/hanabi/stay/yuai 基线）保持逐字节不变；新“强制有序图片”语料显式开启。
    // 开关：configs/purify.toml [purify] music_roi_trim 或 PurifyOptions。
    bool music_roi_trim{false};
    // M4：recognition 声明的行结构（V 行模式使用；0=未声明，退回 fragment 统计，不猜）。
    int declared_staff_lines{0};
    int declared_tab_strings{0};
    bool keep_page_mask{false};
    // 评估模式：页面收口阶段只能“告警/降级”而不能静默接受的场景（缩放后线厚/线距低于
    // 检测下限、max_ui_cover 过高等）会置 report.degraded 并给 *_degraded warning；
    // 人工 review 保持 false（照常出图，仅 warning）。默认 false，避免改既有输出。
    bool evaluation_mode{false};
    // 系统行识别（契约见 docs/spec/purify_system_contract_spec.md）：
    bool detect_systems{false};           // 关闭时 systems 为空，其余行为不变
    bool restack{false};                  // 需要 detect_systems：把页重排成只含乐谱行的新页
    double system_margin_deg{1.2};        // core 上下的冗余白边（deg 倍数）
    double mark_margin_deg{2.5};          // core 上方为号行/和弦提示额外留的高度（deg）
    double restack_gap_deg{2.0};          // 重排时相邻 band 之间的空白（deg）
    // 重排前原页的落盘目录；仅 --dump/--review 时由 CLI 填入，空=不落盘（不进内存）。
    std::string original_png_dir;
    bool operator==(const PurifyOptions&) const = default;
};

// 拆分后的显式取值（M7/P0-1）：0 表示回退 deprecated 的 max_side_px。
inline int effective_input_max_side(const PurifyOptions& options) {
    return options.input_max_side_px > 0 ? options.input_max_side_px : options.max_side_px;
}
inline int effective_page_max_side(const PurifyOptions& options) {
    return options.page_max_side_px > 0 ? options.page_max_side_px : options.max_side_px;
}

Result<PurifiedSet> purify(std::span<const common::Image> frames,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options);

Result<PurifiedSet> purify(const common::Image& image,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options);

// 流式净化（目前只有 P 类）：把一页净化结果累加进 sink，并更新 report 的
// input_frames/output_pages/warnings。调用方可以在每页净化后立刻释放原图，
// 峰值内存从“全部原图 + 全部净化页”降到“单页原图 + 已净化页”。
// 逐页等价于批量 purify：同一组帧按顺序 append，结果与 purify(span) 相同
// （report.duration_ms 例外，它是各页耗时之和，不是整批墙钟）。
// 非 P 类返回 kPurifyFailed：V/S 需要跨帧拼接状态，必须走批量入口。
Result<void> purify_append(PurifiedSet& sink, const common::Image& frame,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options);

// 从合并后的 config JSON 读取本层参数（缺键/坏类型回退默认值）。
Result<PurifyOptions> load_options(const common::Json& config);

// 结果序列化：dump 的 report.json 与 CLI 共用，字段见 docs/spec/purify_spec.md §7。
common::Json to_json(const PurifiedSet& set);

// 审核输出：page_XXX.purified.png、page_XXX.stitch.png（仅拼接页）与 annotations.json；
// 不输出 before 对照图与 mask.png。
common::Result<void> dump(const PurifiedSet& set, const common::DumpOptions& options);

}  // namespace aiaomr::purify
