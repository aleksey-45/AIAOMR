#pragma once

// writers 层公共 API（M4）：把 assemble 产出的 ScoreDocument 写成 Guitar Pro 5 文件。
//
// 本期只写 GP5 的一个子集：单轨、4..7 弦（GP5 调弦槽位上限 7）、whole..sixtyFourth
// 时值 + 附点、休止、弦号/品位、闷音、括号音、滑音、拍号/调号、反复。不写多轨/多声部/
// 和弦图/歌词/效果器/RSE 细节；GP5 表达不了的装配内容默认降级写出并标 lossy（结构化 code），
// strict 时由写层拒绝。只有一侧证据（TAB 或 staff）也写出音符：缺时值按默认四分音符并逐条
// 标 lossy；缺音高用 staff 谱面音高换算弦/品，只记 warning、不计 lossy。
//
// 模型类型、装配与 JSON 导出在 assemble 层（aiaomr/assemble/api.hpp）；本层只保留 GP5
// 写出选项/结果与写出入口。
//
// 实现是纯 C++（docs/spec/gp5_format_notes.md）；PyGuitarPro 只作为开发期 oracle
// 放在测试里，不进产品运行链。

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"

namespace aiaomr::writers {

using common::Result;

// 写出选项。strict=true 时任何 lossy（空小节/未读出 beat/时值合计不符/装配降级）
// 都返回 E_WRITE 且不落盘；默认 false，写文件并在结果里标记 lossy。
struct WriteOptions {
    bool strict{false};
};

// 写出结果。roundtrip 不在这里：产品运行链没有 GP5 reader，roundtrip 是
// 测试/assessment 用开发期 oracle（PyGuitarPro）跑的验收门。
struct WriteResult {
    std::string output_path;
    std::uint64_t bytes{0};
    int measures{0};
    int incomplete_beats{0}; // kEmpty 的数量；>0 表示文件可打开但需要人工改
    std::vector<std::string> warnings;
    // 非空 = 写出的文件与输入文档不是等价保真（子集降级/空小节/未读出 beat/时值不符）。
    std::vector<assemble::LossyReason> lossy_reasons;
    bool lossy{false};
};

// 写一个已装配完成的 .gp5（ScoreDocument 契约）：只做写层校验（空小节/时值合计/kEmpty
// 等）与编码，不含装配阶段的 lossy/strict；产品路径请用 write_score。保留旧签名给
// write 子命令与编码器测试直接驱动。先写 <path>.tmp 再原子改名；失败不留下半成品。
// 结构/范围/编码不合法时返回 E_WRITE，不做任何截断或替换；kEmpty beat 写出空拍 +
// 可选 text 标记并计入 incomplete_beats（不猜音符/休止）。
// 空小节/时值合计不符等“可写出但不完整”的情况默认降级写出并标 lossy；strict 时 E_WRITE。
Result<WriteResult> write_gp5(const assemble::ScoreDocument& document,
                              const std::filesystem::path& output_path,
                              const WriteOptions& options = {});

// 统一写出入口的产物：装配结果（--dump 用）与合并两侧 lossy/warnings 后的写出摘要。
struct ScoreWriteResult {
    assemble::LayoutResult layout;
    WriteResult write;
};

// 统一写出入口（产品路径）：assemble_layout -> 合并装配 lossy/warnings（排在前）-> write_gp5。
// 直接 API 与 CLI 共用这一份合并/strict 逻辑；strict 时任一侧有损都返回 E_WRITE 且不落盘。
// staff_symbols 可省略或传空向量：没有 staff 节奏证据时按 TAB 列/默认四分兜底并逐条记 lossy，
// 不越界、不猜休止。
Result<ScoreWriteResult> write_score(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const assemble::WriterMetadata& metadata,
                                     const std::filesystem::path& output_path,
                                     const WriteOptions& options = {},
                                     const std::vector<measure::StaffSymbols>& staff_symbols = {});

// 已装配 LayoutResult 的直接写出：复用同一合并/strict 逻辑，返回含两侧合并结果的 WriteResult。
Result<WriteResult> write_score(const assemble::LayoutResult& layout,
                                const std::filesystem::path& output_path,
                                const WriteOptions& options = {});

} // namespace aiaomr::writers
