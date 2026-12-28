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

// T14 行归属/切割产物（additive；ownership 关闭或旧路径时 RowLine.crop 为空，保持旧行为）。
// box 为净化页坐标；image 只含本行墨迹 + 共享结构切片 + 本行 staff/TAB 线，外部墨迹/装饰置白；
// lines 是相对 image 的 staff/TAB 线位 y。
struct RowCrop {
    common::Rect box;
    common::Image image;
    std::vector<float> lines;
};

// 系统内的一行：类别 + 线位（当前净化页坐标 y，自上而下）+ 有效 RowPlan 的原始声明元数据。
// 推断/旧 flat rows 路径下元数据为默认值（unknown / 无 track / keep / 非显式 target）。
// kDrop（~）行保留在 ScoreSystem.rows 中供 T14 切割后再丢弃；kept 行保留元数据供 T15 分轨。
struct RowLine {
    common::RowKind kind{common::RowKind::kStaff};
    std::vector<float> lines;
    common::Instrument instrument{common::Instrument::kUnknown};
    std::optional<common::TrackId> track;
    common::RowDisposition disposition{common::RowDisposition::kKeep};
    bool target{false};
    std::optional<int> transpose_semitones;
    std::optional<RowCrop> crop; // 由 T14 cut 填；空 = 未做 ownership/旧路径
};

// 跨帧合并的一段来源（P2.5）：来自第 frame 帧的 [y0, y1) 像素行。
struct MergePart {
    int frame{0};
    int y0{0};
    int y1{0};
};

// 一条乐谱行（系统）：五线 + TAB + 号行的完整垂直单元；index 从 1 起跨页连续，page 为净化页
// 下标，坐标为当前净化页坐标（restack=true 时为重排页）。契约见 purify_system_contract_spec.md。
struct ScoreSystem {
    int index{0};
    int page{0};
    common::Rect band;    // 含号行/和弦提示 + 上下冗余白边
    common::Rect core;    // 只含线块（不含标记与冗余）
    float deg{0.0f};      // 谱线间距（px）；只有 TAB 行时按弦距换算并置 deg_estimated
    bool deg_estimated{false};
    // 行结构，自上而下，顺序与命中的 RowPlan pattern 一致（含 kDrop 行，T14 切后丢弃；
    // 推断路径由检测块类型给出）。每行带原始声明元数据。
    std::vector<RowLine> rows;
    std::vector<common::RowKind> missing_rows;   // 声明了但没找到的行
    bool layout_inferred{false};           // true=声明为空，按 staff+TAB 配对推断
    std::vector<int> mark_rows;            // band 内属于号行/和弦提示的 rows 下标
    bool clipped_top{false};               // 上边界贴页顶，标记可能被切
    bool clipped_bottom{false};            // 下边界贴页底
    int source_page{0};                    // 重排前来自哪一页（-1=未知）
    std::vector<MergePart> merged_from;    // 跨帧合并证据；空=单帧
    double merge_confidence{1.0};          // 0..1；单帧恒为 1.0
    // T14 可选：本 system 的共享小节线 x（净化页坐标，升序）；空 = 未计算/旧路径。
    std::vector<int> shared_barlines;
};

// 一条系统在净化页内的来源证据（仅 V 拼接路径产出，由 apply 透传到 ScoreSystem）。
struct SystemOrigin {
    common::Rect band;
    std::vector<MergePart> merged_from;
    double merge_confidence{1.0};
};

struct PurifiedPage {
    // 展示投影图（RGB 8-bit）；T4 起默认识别路径为空，仅零系统页在 keep_page_images 时保留
    // fallback（review/dump 无法从系统条重建该页）。有系统的页需要页图时用 compose_pages。
    common::Image image;
    // 页面最终尺寸（始终填入；image 释放/默认不产时 dump/report/投影仍依赖它）。
    int image_width{0};
    int image_height{0};
    Mask mask;                  // 与页同尺寸；默认空；keep_page_mask 时保留供 dump 证据
    int index{0};               // 从 0 开始
    std::string source_id;      // 原文件名/帧号/段号（V 优先用输入文件名）
    std::vector<int> source_frames;  // 本页原始输入帧索引列表（assessment 严格门用）
    std::vector<int> seams;     // 拼接接缝的 y 像素（页面坐标，升序）；空=未拼接
    std::vector<ScoreSystem> systems;    // 空 = 本页未做系统识别
    bool restacked{false};               // 是否为“只含乐谱行”的重排页投影
    std::vector<common::RowKind> layout; // 本页系统行声明结构；空=按 staff+TAB 推断
    std::vector<SystemOrigin> system_origins;   // 跨帧合并证据（仅 V）；空=无
};

// 系统级交付（系统直供 skeleton 的迁移数据）：系统条覆盖虚拟页上的 page_rect，
// 坐标仍按虚拟 page 坐标保存，skeleton 用 page_rect 平移取像素。
struct SystemImage {
    common::Image image;        // 全宽系统条，至少覆盖 band 与 skeleton 所需上下文
    Mask mask;                  // 与 image 同尺寸；空 = 页面未保留 mask
    common::Rect page_rect;     // 系统条对应虚拟页坐标区域（当前 x=0、宽=页宽）
    int page_width{0};          // 虚拟页宽（page_rect.width 相同，便于窗口/坐标校验）
    int page_height{0};         // 虚拟页高（系统窗口失去整页图后仍保留页边界）
    int neighbor_top{0};        // 上一系统的 band 底（page y）；首系统=0
    int neighbor_bottom{0};     // 下一系统的 band 顶（page y）；末系统=页高
};

struct PurifiedSystem {
    ScoreSystem system;                // 元数据/几何（虚拟 page 坐标）
    SystemImage frame;                 // 系统条像素
    std::vector<int> source_frames;    // 虚拟页的原始输入帧索引（p.owned/restack 可空）
};

// task-82/86：输入尺度归一化事件（显式字段保 batch/stream 的 warnings 顺序一致）。V/S：
// estimated→[min,max] 界内钳制；P：页面实测 deg → 固定参考 20deg（T4 起 page_max_side 不再压低）。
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
    // 输入尺度归一化事件（batch/stream 都填；不用 warning 以保 report.warnings 一致）。
    std::vector<PurifyScaleEvent> input_scale_events;
    // 行模式 assembly 诊断 JSON（仅 V row-mode；dump 写 stitch_assembly.json）；不参与判定。
    std::string stitch_assembly_json;
    // 页面收口降级（缩放后线厚/线距不足或评估模式 UI 覆盖过高）；true 时门不静默通过。
    bool degraded{false};
};

struct PurifiedSet {
    std::vector<PurifiedPage> pages; // 虚拟页元数据/展示投影描述（默认无 image/mask）
    // 识别主交付：按 pages[].systems 顺序展平；T4 起 skeleton 只消费 systems。
    std::vector<PurifiedSystem> systems;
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
    // 输入谱线间距上下界（task-82）：只对 V/S 生效；0=该方向关闭。P 在页内实测 staff 线距后
    // 统一到 20–30deg（见 p_flow），不走这套上下界。
    double min_staff_spacing_px{20.0};
    double max_staff_spacing_px{30.0};
    double max_input_upscale{2.0};
    double max_input_downscale{2.0};
    // T4：input_max_side 控输入降采样；page_max_side 仅保 stitch/restack 的虚拟页分组预算，
    // 不再缩放识别页/投影页。0=4096。类画像补 P 8192、V/S 5120；CLI 两个 flag 显式覆盖。
    int input_max_side_px{0};
    int page_max_side_px{0};
    int max_pages{64};
    std::vector<std::string> source_ids;   // P 多页的来源标识；空则自动生成 frame_XXX
    // V 默认开系统带拼接（三开关由类画像补）；P/S 关闭。
    bool stitch_gaps{false};    // 无可信重叠时按输入顺序直接接上
    bool clean_video_ui{false}; // 拼页前裁/抹 UI 条并裁空白边
    bool system_stitch{false};  // 按系统带对齐/去重拼页（优先于整帧拼接）
    // 输入域显式声明（CLI --stitch-domain / config stitch_domain）；默认 ordered_sequence。
    StitchDomain stitch_domain{StitchDomain::kOrderedSequence};
    // V ordered_sequence：输入页边界即输出页边界（一图一页；旧滚动视频语料可关）。
    bool preserve_input_pages{true};
    // V ordered_sequence：裁/抹 music ROI 外标题/页眉/播放器 UI；默认 false 保持既有 V 基线。
    bool music_roi_trim{false};
    // recognition 声明的行结构（V 行模式用；0=未声明，退回 fragment 统计，不猜）。
    int declared_staff_lines{0};
    int declared_tab_strings{0};
    bool keep_page_mask{false};  // 仅 dump 页 mask 证据；默认不产（省 1 B/px）
    // 运行期开关（不进 TOML/C4）：允许保留无法从系统条投影的页（当前=零系统页）的
    // page.image/mask 供 review/dump fallback；有系统的页收尾后仍释放页像素。
    bool keep_page_images{false};
    bool evaluation_mode{false}; // 评估模式：只能告警/降级，置 report.degraded；默认 false
    // 系统行识别默认开启（契约见 purify_system_contract_spec.md）；显式 false 仅 API/契约测试。
    bool detect_systems{true};
    bool restack{false};                  // 需 detect_systems：重排成只含乐谱行的页
    double system_margin_deg{1.2};        // core 上下的冗余白边（deg 倍数）
    double mark_margin_deg{2.5};          // core 上方为号行/和弦提示额外留的高度（deg）
    double restack_gap_deg{2.0};          // 重排时相邻 band 之间的空白（deg）
    std::string original_png_dir;         // 重排前原页落盘目录；空=不落盘（仅 dump/review）
    bool operator==(const PurifyOptions&) const = default;
};

// 显式取值：0 统一回落到 4096，避免调用方漏设时页高预算为 0。
inline int effective_input_max_side(const PurifyOptions& options) {
    return options.input_max_side_px > 0 ? options.input_max_side_px : 4096;
}
inline int effective_page_max_side(const PurifyOptions& options) {
    return options.page_max_side_px > 0 ? options.page_max_side_px : 4096;
}

Result<PurifiedSet> purify(std::span<const common::Image> frames,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options);

// 占用式批量净化（V 走原地预处理/逐帧清洗，不保留“原图 + 预处理/清洗帧”两份全帧拷贝）。
// raw_paths 与 frames 一一对应；仅在 V 首轮系统带拼接无页且启用去斜、进入
// raw-deskew-before-clean 回退时惰性重解码并重放输入尺度预处理（空或解码失败则跳过
// raw 回退，仍走已清理帧去斜/整帧回退）。P/S 等同借用路径，忽略 raw_paths；输出与
// purify(span) 一致（duration_ms 除外）。
Result<PurifiedSet> purify_owned(std::vector<common::Image> frames,
                                 std::span<const std::filesystem::path> raw_paths,
                                 const recognition::ImageProfile& profile,
                                 const PurifyOptions& options);

Result<PurifiedSet> purify(const common::Image& image,
                           const recognition::ImageProfile& profile,
                           const PurifyOptions& options);

// 展示投影：只从 PurifiedSet.systems 的系统条按 page_rect 重建指定虚拟页。零系统页是例外：
// 若 pages[].image 仍保留（keep_page_images fallback），原样返回该页（mask 同理）；否则显式
// 报错。page_indices 必须升序且不重复；with_mask 时从系统条 mask 合成页面 mask（所有条均无
// mask 时保留元数据 mask 的宽高、bits 为空）。缺系统条、页面越界/覆盖不全、条尺寸不符时显式
// 返回 kPurifyFailed，不补白页。
Result<std::vector<PurifiedPage>> compose_pages(const PurifiedSet& set,
                                                 std::span<const int> page_indices,
                                                 bool with_mask);

// 流式净化（P 类）：把一页净化结果累加进 sink，并更新 report 的
// input_frames/output_pages/warnings。调用方可以在每页净化后立刻释放原图，
// 峰值内存从“全部原图 + 全部净化页”降到“单页原图 + 已净化页”。
// 逐页等价于批量 purify：同一组帧按顺序 append，结果与 purify(span) 相同
// （report.duration_ms 例外，它是各页耗时之和，不是整批墙钟）。
// options.restack=true 时 append 期不做逐页布局（空 systems），须再调用 purify_finish 一次性
// 做系统识别/重排；非 restack 时逐页布局、不调用 purify_finish。非 P 返回 kPurifyFailed。
Result<void> purify_append(PurifiedSet& sink, common::Image frame,
                           const recognition::ImageProfile& profile, const PurifyOptions& options);

// 流式收尾（仅 P restack 流式）：全曲页边界确定后一次性执行系统识别/重排/编号/裁行
// （detail::apply_system_layout，与批量 finalize 同一份逻辑），计时并入 report.duration_ms，
// 回填 output_pages 与每页 image_width/height 快照。非 P 或 options.restack=false 返回
// kPurifyFailed（非 restack 流式已在 purify_append 逐页布局，不能再跑一次）。
Result<void> purify_finish(PurifiedSet& sink, const recognition::ImageProfile& profile,
                           const PurifyOptions& options);

// 从合并后的 config JSON 读取本层参数（缺键/坏类型回退默认值）。
Result<PurifyOptions> load_options(const common::Json& config);

// 类画像：以 load_options 的结果为底按 cls 补 P/V/S 默认策略（P：关去噪、去斜门 2°、8192 预算；
// V：系统带拼接/清 UI/允许缝隙、5120 预算；S：5120 预算）。类画像只补默认值：explicit_config
// 是 --config 叠加层，其中显式给出的键优先（显式用户配置 > 类画像 > 默认）。
PurifyOptions resolve_for_class(PurifyOptions options, recognition::InputClass cls,
                                const common::Json& explicit_config = common::Json::object());

// 结果序列化：dump 的 report.json 与 CLI 共用，字段见 docs/spec/purify_spec.md §7。
common::Json to_json(const PurifiedSet& set);

// 审核输出：page_XXX.purified.png、page_XXX.stitch.png（仅拼接页）与 annotations.json；
// 不输出 before 对照图与 mask.png。
common::Result<void> dump(const PurifiedSet& set, const common::DumpOptions& options);

// 页窗口审核输出：只写本窗口的 page_XXX.purified.png / page_XXX.stitch.png（options.images 时）
// 与 annotations.json（options.json 时；append_annotations=true 且已有文件时保留既有 header 并
// 追加 items）。逐页标注与 dump 相同（mask/system/seam/frame、footer 用 report 的 cls/
// input_frames/dropped_frames）；不写 report.json/systems.json/stitch_assembly.json（收尾
// dump(set,{dir,false,true}) 写）。images=true 要求有像素；images=false 允许 metadata-only。
common::Result<void> dump_window(std::span<const PurifiedPage> pages, const PurifyReport& report,
                                 const common::DumpOptions& options, bool append_annotations);

}  // namespace aiaomr::purify
