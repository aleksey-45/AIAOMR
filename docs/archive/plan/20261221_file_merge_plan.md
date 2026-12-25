# 2026-12-21 文件合并 plan：撤销行数驱动拆分，文件大小改 S/M/L/X 四档

> 状态：四档与登记已落地（`tools/check_layers.py` + `tools/file_size_tiers.py`）；
> M1–M7 已执行。基线 HEAD `8ab992c`（审计基线为 `f53ecff`）；当前工作树的
> slide/tab 头文件收敛是并行改动，不在本 plan 的提交范围内。

## 1. 目标

只撤销上一轮审计中「明显因为 500 行上限而拆、且边界没有独立职责」的拆分：

- 把搬进 internal header 的函数体并回原 `.cpp`，或并入唯一消费者，删掉
  不再需要的拆分文件/声明。
- 合并只搬代码、include、namespace/声明；不改算法、常量、字段、输出、函数名
  和调用顺序，不顺手做重构或格式化。
- 登记对象是 **每个 `.cpp` 和独立 `.hpp`**；对应 `.cpp` 的 `.hpp` 不单独登记、
  不单独计行。每个登记对象在 `tools/file_size_tiers.py` 显式登记一个档位。
- 不合并的灰区：`signature_helpers.cpp`（签名字形共享）、`rest_dump.cpp`
  （evidence 导出）、各层按阶段拆出的 `api/`、`stitch/`、`staff/`、`tab/digits/`
  等既有模块，以及只做函数级拆分的提交。

## 2. 四档与登记（已实施）

| 档位 | 上限 | 定位 |
|---|---:|---|
| S | 300 | 默认；普通单职责 TU/独立头。新增登记先按 S。 |
| M | 500 | 职责完整但已有一定规模的中型 TU；合并/改档需在提交说明写理由。 |
| L | 1000 | 例外；只用于合并后仍是单一职责的 cohesive 模块。 |
| X | 无上限 | 例外中的例外；不分档，不得用来藏多个职责。当前为空。 |

- 登记对象：全部 `src/**/*.cpp`（含测试）+ 没有对应 `.cpp` 的独立 `.hpp`。
- **对应 `.cpp` 的 `.hpp` 不考虑**：同目录 `X.hpp` 有 `X.cpp`，或
  `X_internal.hpp` 有 `X.cpp`，都视为该 cpp 的配套头，不单独登记、不单独计行。
  其它头（如目录级 `internal.hpp`、多个 cpp 共用的内部头、测试 helper）是独立头，
  必须登记。配套头不因新规则获得单实现豁免；M6/M7 仍按下表合并。
- `tools/check_layers.py` 强制：每个登记对象必须且只能在一档；未登记、重复登记、
  登记路径不存在/已被归为配套头、或行数超过 S/M/L 档位都会失败；X 档只校验登记，
  不查行数。合并后快照 290 个 cpp + 53 个独立 hpp = 343：S 281 / M 58 / L 4 / X 0。
- L 档 4 个文件是下列 M3/M4/M6/M7 的目标；M5 目标
  `measure_split.cpp` 已调到 M。每次删 `.cpp` 时同步删登记项，
  改档与合并同一提交。`src/**/*.hpp` 作为配套头不计行，但仍不允许把实现塞进
  内部头来躲 `.cpp` 档位。

### 2.1 改档还是拆分的粗判（不是硬定义）

1. 先用一句话说清这份文件做什么。若需要“还有/顺便”串起几件互不相干的事，
   是混装，按变化原因拆；若一句话自然、改动集中，只是行数到了档线，就诚实改档。
2. 看修改是否集中：同类 bug/功能通常只改一处就够。若每次小改都要同步改三四个
   只负责一小段的文件，说明拆碎了，考虑并回；不要按目录名或“同属一个模块”
   把多个阶段硬合成一个文件。
3. 看边界有没有独立性：稳定共享协议、多调用方的内部接口、可单独测试的行为，
   可以留独立文件/独立头；只有一个调用方、无独立复用价值、只是按行把某 TU
   尾部搬到新文件的 helper，不是模块，应并回。
4. 行数只是触发复核：超 S/M/L 先问“改档是否诚实”；职责不单一才拆。
   超过 1000 且拆任何一块都会破坏同一个机制，才考虑 X；模块总行数超过 1000
   不是 X 的理由。

## 3. 合并清单（按执行顺序）

| 项 | 并入目标 | 删除/并入的拆分文件 | 合并前 拆出 → 目标 | 合并后实测 | 目标档 |
|---|---|---|---|---:|---:|
| M1 | `src/measure/tab/digits/candidates.cpp` | `src/measure/tab/tab_shapes.cpp` | 47 → 165 | 204 | S |
| M2 | `src/skeleton/meta/signature_helpers.cpp` | `src/skeleton/meta/timesig.cpp` | 58 → 405 | 456 | M |
| M3 | `src/measure/tab/tab_slides.cpp` | `src/measure/tab/tab_slide_tracking.cpp` | 70 → 479 | 551 | L |
| M4 | `src/writers/score_doc/rhythm_events.cpp` | `src/writers/score_doc/rhythm_marks.cpp` | 84 → 441 | 516 | L |
| M5 | `src/skeleton/measure_split.cpp` | `src/skeleton/measure_split_internal.hpp` 的 inline 实现 | 312 → 187 | 475 | M |
| M6 | `src/purify/page_finalize.cpp` | `src/purify/page_finalize_internal.hpp` | 360 → 219 | 557 | L |
| M7 | `src/writers/gp5/encode.cpp` | `src/writers/gp5/encode_internal.hpp` | 118 → 444 | 530 | L |

合并后实测来自 `tools/check_layers.py` 的同口径行数。M5 的
`measure_split_internal.hpp` 保留为 57 行纯声明头（2 个既有单测 include 它），
其余 3 个 internal 头已删除。

### M1 `tab_shapes.cpp` → `digits/candidates.cpp`（S 档）
`is_paren_shaped`、`is_mute_candidate` 全仓只被 `digits/candidates.cpp` 调用。
把两个谓词及其常量移入该文件的匿名 namespace，删除 `tab_digits.hpp` 的这两个
声明，删 `tab_shapes.cpp` 及登记项。

### M2 `timesig.cpp` → `signature_helpers.cpp`（M 档）
`detect_timesig_region_right` 全仓只被 `signature_helpers.cpp:423` 调用。
把函数移入该文件匿名 namespace，删 `skeleton/internal/header.hpp` 的声明，
删 `timesig.cpp` 及登记项。`timesig_events.cpp` 是独立的事件识别阶段，保持不动。

### M3 `tab_slide_tracking.cpp` → `tab_slides.cpp`（L 档）
当前工作树已把 `tab_slide_tracking.hpp` 声明并入 `tab_slides.hpp`。本次把
`extend_tab_slide_along_ink`、常量与 `TabSlideSegment` 移入 `tab_slides.cpp`
匿名 namespace；确认无其他调用者后删 `tab_slides.hpp` 的内部声明，删
`tab_slide_tracking.cpp` 及登记项。

### M4 `rhythm_marks.cpp` → `rhythm_events.cpp`（L 档）
`annotate_slurs`、`annotate_pair_slides` 只被 `rhythm_events.cpp:312-313`
调用。把实现移回 `rhythm_events.cpp` 的匿名 namespace（`annotate_slurs` 原本
就在这里），删 `rhythm_internal.hpp` 的声明及 `rhythm_marks.cpp`/登记项。
两函数里重复的 `event_of_head` 构造**本轮不改**，另立优化任务。
`rhythm.cpp`、`rhythm_align.cpp`、`rhythm_events.cpp` 分别负责编排、对齐/落拍、
事件构造，是三个可独立变化阶段，**不整组合并到 X**。

### M5 `measure_split_internal.hpp` → `measure_split.cpp`（M 档）
把所有 inline 函数体移回 `measure_split.cpp` 的匿名 namespace，移除
`#include "measure_split_internal.hpp"`；头只保留给既有单测用的函数声明
（不放 inline 函数体、不放新 helper），或在不丢现有边界用例的前提下去掉测试
对内部 helper 的直接调用后删头。当前 2 个单测直接 include 该头
（`measure_split_system_edge_test.cpp`、`measure_split_thin_right_edge_test.cpp`）；
不保留实现头、不删有效边界用例。合并后 `measure_split.cpp` 目标 M 档。

### M6 `page_finalize_internal.hpp` → `page_finalize.cpp`（L 档）
当前头内 16 处 inline 实现（`median_of`、`estimate_line_metrics`、
`plan_seam_cuts` 等）只被 `page_finalize.cpp` include，阶段单测已删。将整段
实现移回 `page_finalize.cpp` 的匿名 namespace，删除这个 internal 头与登记项。

### M7 `encode_internal.hpp` → `encode.cpp`（L 档）
当前头里的 `ByteWriter` 全部方法内联，且只有 `encode.cpp` include。将
`ByteWriter` 定义与所需声明移到 `encode.cpp`（不再被外部 include），删
`encode_internal.hpp` 及登记项；字节写入顺序/token 不改。

## 4. 执行约束与验证

1. 每项一个独立提交（或至少独立 diff），先记录拆分前基线；禁止把 M1–M7 和
   功能/阈值改动混在一起。
2. 每次删除/并入 `.cpp`：同步 `tools/file_size_tiers.py`；`check_layers.py`
   必须通过（未登记/重复/失效/超档都会失败）。删除源文件后按仓库约定重配 CMake。
3. 行为验证：对应层 C++ 测试通过；最终跑 7 个 `*_tests.exe`、health 7/7、
   `check_layers --strict-submodules`、`check_format`、`git diff --check`。
   M6/M7/M5 另做已有 dev 单元 dump/GP5 的 before/after 字节对比；只允许搬移，
   不新增判定、不伪造新的测试预算。无阈值/px/C4 改动。
4. 失败即回滚该项（恢复拆出文件与登记项）；不靠补测试或放宽档位掩盖搬移差异。
