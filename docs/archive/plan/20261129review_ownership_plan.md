# 20261129 review 归属与 common 准入计划

> 状态：v0.1（2026-11-29）。范围：审核图（review）渲染的归属重整 + `common` 公共头准入规则。
> 依据：`docs/archive/review/coupling_review.md` §2 P2 与 §6、`docs/archive/plan/20261113decouple_plan.md` §7/§10、
> `docs/spec/manual_review_spec.md`、`docs/architecture/outline.md`、`AGENTS.md` §2.3/§3.1。
> 边界：只搬代码、只加约束；不改识别算法、不改 review 颜色与像素语义、不改 CLI 参数与产物路径。

## 0. 摘要

三件事，按可独立回滚的提交拆分：

| 编号 | 内容 | 依赖 | 本计划是否执行 |
|---|---|---|---|
| **R1** | `ReviewItem/ReviewPage/ReviewDoc/write_review` 从 `common/api.hpp` 移到 `common/review.hpp`（同一 `aiaomr_common` target） | 无 | 是 |
| **G** | `common` 白名单准入规则 + 3 条机械检查 + health 接线（只接已绿的 `layers,common` 两档） | 无 | 是 |
| **R2** | 新建 `src/review/`（tooling 模块，非流水线层），把 `cli/review_page.cpp` 整体迁入 | 需 outline 批准 | 否，只出方案 |

R1 的关键收益不是"文件更好看"，而是**把 review 从全仓最贵的头文件里赶出去**：现在改一个
`ReviewItem` 字段要重编 206 个 TU（230 个源文件的 90%），移出后只影响 6–10 个文件。

R2 的关键收益是让 CLI 回到"只编排"：`cli/review_page.cpp` 910 行、46 处 `Review*`、
27 处 measure 类型引用，是全仓唯一"表现层住在组合根里"的地方。

## 1. 背景

### 1.1 现状指标（2026-11-29 实测，排除 tests）

| 层 | 代码 LOC | 文件 | Ce | Ca | I | 说明 |
|---|---:|---:|---:|---:|---:|---|
| common | 1216 | 11 | 0 | 6 | 0.00 | 全部层依赖的稳定内核 |
| recognition | 2419 | 34 | 1 | 2 | 0.33 | 最干净 |
| purify | 8235 | 57 | 2 | 2 | 0.50 | review 在本层内（`evidence/dump.cpp`） |
| skeleton | 9930 | 35 | 2 | 3 | 0.40 | review 在 CLI（原 `skeleton/review.cpp` 已删） |
| measure | 10355 | 58 | 2 | 2 | 0.50 | review 在 CLI |
| writers | 1627 | 9 | 3 | 1 | 0.75 | 只吃值类型 |
| cli | 2668 | 26 | 6 | 0 | 1.00 | 组合根 + 910 行 review 渲染 |

`common` 的 1216 行里，**570 行是审核图渲染**（`review_draw.cpp` 501 + `review_annotations.cpp` 69），
占 47%；`common/api.hpp` 共 207 行，其中 review 段是 174–205 行（32 行），其余是
`Result/Error`、`Rect/PointF/Image`、JSON/TOML/sha、`DumpOptions`。

### 1.2 review 类型的消费面

| 指标 | 值 |
|---|---|
| include `common/api.hpp` 的文件 | 101 |
| 其中完全不碰 `ReviewItem/ReviewPage/ReviewDoc/write_review` | **98** |
| 消费 review 类型的层 | **2**（purify、cli） |
| 引用点 | cli 46、purify 14、common 内部 11 |
| 改 `common/api.hpp` 要重编的 TU | **206 / 230（90%）** |

按"进 common 需要跨层共享"的直觉门槛（≥3 层），`Review*` 是唯一不达标的成员。
`RowKind` 有 4 个层在用（recognition/purify/skeleton/measure），过线。

### 1.3 历史：review 被搬过两次

| 提交 | 动作 | 结果 |
|---|---|---|
| `7996bdb` feat(measure): TAB 滑音/tie/slur | 删 `measure/evidence/review.cpp`（111 行）；`measure/evidence/dump.cpp` −407 行只剩 JSON；`common/api.hpp` 改动 27 行；`common/review_draw.cpp` 改动 322 行 | measure 层内不再画页级图；画法沉到 common 当通用图元 |
| `808d075` feat(purify,skeleton,cli): V 行模式 | 删 `skeleton/review.cpp`（**1423 行**）；新增 `cli/review_page.cpp`（832 行） | skeleton/measure 的审核图改由 CLI 渲染 |

两次搬迁的方向是一致的：**层内不再持有"页面坐标 + 整页图"**，审核图只能在下游生成。

### 1.4 为什么最终落在 CLI（不是随手写脏的）

`measure` 的输入契约（`check_layers.py` 强制）禁止读 `MeasureCrop.box/page/system/printed/
multi_rest_count/header_clipped`，只允许 `image/staff_image/tab_image/staff_lines/tab_lines/
deg/index/glyph_exclusions`。层内拿不到页面坐标，就无法把符号画到 `page_XXX.<stage>.review.png` 上。

而 `--review` 需要**同一份**：净化整页 + skeleton 结构（band/measure 框）+ measure 符号。
唯一同时持有三者的组件是 CLI。所以：

> CLI 的高耦合不是判断错误，而是"审核图没有落点"的必然结果。它确实必须在流水线下游，
> 但不该住在"编排"这个角色里。

副作用已经量化：近 80 个提交里 `cli ↔ measure` co-change 8 次 / measure 改动 19 次 = **0.42**，
机制是"measure 加一个字段 → cli 加一段画法"。

### 1.5 已有结论与触发条件

`docs/archive/review/coupling_review.md` §2 P2 原文：

> `common/api.hpp` 现在混了 5 组契约（Result/Error、Rect、Image IO、JSON+配置+sha、Review），
> 暂不急着拆公共头，但如果 M2 再加 review 类型，建议把 review 移到 `include/aiaomr/common/review.hpp`。

同文 §6 记录：

> 未处理（有意保留）：`common/api.hpp` 的 review 段未外移；触发条件见 decouple plan §7/§10。

**触发条件已经满足**：M2/M3 期间 `ReviewItem` 又长出了 `quad`（横梁）、`polyline`/`points`
（符尾）、`ellipse_axes`（符头）、`angle_deg`、`confidence`、`reason`。每一次都是"一个层的
新符号要画图"→ 改 `common/api.hpp` → 全仓重编。本计划就是执行那条被推迟的迁移。

### 1.6 顺带发现：健康检查没有接进 ctest

`AGENTS.md` 与 `check_layers.py` docstring 都写"接 ctest label=health"，但全仓 grep
`check_layers` 只在 `tools/check_layers.py` 自己出现；`cmake/Helpers.cmake` 的
`aiaomr_add_test` 也没有 health 相关注册。也就是说这道闸门**目前靠人记得跑**。

而且它当前是红的：

```text
12 个文件 > 500 行（review_page 910、skeleton/api.cpp 1275、stitch/system_rows.cpp 1558...）
1 处 measure 契约违规（src/measure/audit/audit.cpp:343 读 header_clipped）
```

本计划不负责清这 13 条历史债（见 §2.2），但 R1/G 的验收不能依赖"check_layers 全绿"——
验收口径改为按规则分组执行（§3.6）。

## 2. 目标与非目标

### 2.1 目标（可验证）

| 编号 | 目标 | 判定 |
|---|---|---|
| G1 | `common/api.hpp` 不含 `Review*`，行数 ≤190 | 行数统计 + grep |
| G2 | review 变更的编译影响面 ≤10 TU | 反向 include 闭包脚本（§5.2） |
| G3 | review 产物逐字节不变 | 基线 manifest 对比（§5.1） |
| G4 | common 准入规则可执行 | `check_layers.py --rules common` exit 0 |
| G5 | （R2，需批准）CLI 只剩对 `aiaomr::review` 的 1–2 个调用 | `cli/review_page.cpp` 删除；`cli` 不再直接引用 review 类型 |

### 2.2 非目标

- 不改 review 的颜色、图元、标签、绘制顺序、文件命名（`page_XXX.<stage>.review.png`）；
- 不改 `annotations.json` 的字段与 schema_version；
- 不动 `measure`/`skeleton` 的输入契约（`MeasureCrop` 字段白/黑名单保持不变）；
- 不拆 `common` 的其它段（`Result/Image/JSON` 被所有层一起 include，拆库无编译收益）；
- 不顺手修 §1.6 的 12 个超限文件与 1 处契约违规（另立任务）；
- 不在本计划里实施 R2（需先改 outline）；
- 不改 CLI 参数、事件流、退出码。

## 3. 设计

### 3.1 目标结构

```text
include/aiaomr/common/api.hpp      # Result/Error/Rect/PointF/Image/JSON/TOML/sha/DumpOptions
include/aiaomr/common/review.hpp   # ReviewItem/ReviewPage/ReviewDoc/write_review   (R1)
src/common/review_draw.{hpp,cpp}   # 绘制实现（include review.hpp）
src/common/review_annotations.cpp  # JSON + 缩放（include review.hpp）

下游消费者（R1 后只有这些需要 include review.hpp）：
  src/purify/evidence/dump.cpp
  src/cli/review_page.cpp          # R2 后迁到 src/review/
```

R2 之后：

```text
include/aiaomr/review/api.hpp      # tooling 模块 public 头（非流水线层）
src/review/{api,render_layout,render_purify,render_skeleton,render_measure}.cpp
src/review/tests/review_relayout_geometry.py
cli → aiaomr_review（PRIVATE），CLI 里只剩两个调用点
```

### 3.2 R1：`common/review.hpp`

**新头内容**（`namespace aiaomr::common`，保持现有命名，零调用方改动）：

```cpp
#pragma once

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"   // Rect / PointF / Image / Result / Json

namespace aiaomr::common {

struct ReviewItem { /* 现有 174-190 行原样 */ };
struct ReviewPage { /* 现有 192-198 行原样 */ };
struct ReviewDoc  { /* 现有 200-203 行原样 */ };

Result<void> write_review(const ReviewDoc& doc, const std::filesystem::path& stage_dir);

}  // namespace aiaomr::common
```

**`common/api.hpp` 保留**：`DumpOptions`（167–172 行）。它是所有层 `dump()` 的签名参数，
技术属性明确、变更率低，不跟着搬。

**为什么同一个 target**：`aiaomr_common` 已经是静态库，把类型挪到另一个头就足以切断编译影响面；
拆成独立 library 只会多一条链接边，没有额外收益（`common` 的 OpenCV 本来就是 PUBLIC 之外的
PRIVATE 依赖，`image.cpp` 也需要它，拆不掉）。

**include 修正清单**（只加不删，禁止依赖传递 include）：

| 文件 | 动作 |
|---|---|
| `src/common/review_draw.hpp` | 加 `#include "aiaomr/common/review.hpp"` |
| `src/common/review_annotations.cpp` | 同上（现有 `api.hpp` 可保留，`Rect`/`Json` 仍用） |
| `src/purify/evidence/dump.cpp` | 同上 |
| `src/cli/review_page.cpp` | 同上 |

`review_draw.hpp` 是 `src/common/` 私有头，不进 public API，不需要改 `check_layers` 的层规则。

### 3.3 R2：`src/review/`（方案，待批）

**定位**：tooling/表现模块，**不是第六层**。依赖方向 `review → {common, purify, skeleton, measure}`，
没有任何流水线层依赖它；只有 `cli` 私有链接。五层单向依赖图不变。

**API 草案**：

```cpp
namespace aiaomr::review {

enum class Stage { kPurify, kSkeleton, kStaff, kMeasure };

struct Input {
    const purify::PurifiedSet* purified{nullptr};
    const skeleton::SkeletonResult* skeleton{nullptr};
    const measure::MeasureResult* measure{nullptr};
    const std::vector<measure::StaffSymbols>* symbols{nullptr};
};

common::Result<void> write_pages(const Input& in, Stage stage,
                                 const std::filesystem::path& dir);
common::Result<void> write_single_measure(const skeleton::MeasureCrop& crop,
                                          const measure::StaffSymbols& symbols,
                                          const std::filesystem::path& path);

}  // namespace aiaomr::review
```

`Input` 用指针表达"这一阶段允许为空"（`--until skeleton` 时没有 measure），比可选值链更好读；
空指针在实现里直接跳过对应 item，不报错。

**`cli/review_page.cpp` 迁移映射**（函数级，搬移不改逻辑）：

| 现函数 | 去向 |
|---|---|
| `label_for_rest`、`offset_rect`、`head_review_box`、`count_staff_rows`、`head_review_item`、`flag_color`、`flag_review_item`、`beam_review_item`、`padded_rect`、`slide_review_item`、`connector_review_item` | `review/render_measure.cpp` |
| `review_needs_row_relayout`、`review_row_page_height`、`plan_review_rows`、`compose_review_pages`、`translate_review_item`、`clamp_item_to_band`、`relayout_review_pages` | `review/render_layout.cpp` |
| `clef_label`、`signature_label`、`add_signature_items` | `review/render_skeleton.cpp` |
| `write_single_measure_review`、`write_page_review` | `review/api.cpp` |

**outline 补丁草案**（§1.1 目录树，一句话即可）：

```text
│  ├─ review/                    # 人工审核图渲染（tooling，非流水线层；只被 cli 链接）
```

并在 §1.1 的依赖说明后补一句："`review/` 是工具模块，不属于五层单向依赖，任何层不得依赖它。"

**CMake 草案**：

```cmake
add_library(aiaomr_review STATIC ${AIAOMR_REVIEW_SOURCES})
target_include_directories(aiaomr_review PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_review PUBLIC aiaomr_common aiaomr_purify aiaomr_skeleton aiaomr_measure)
```

`cli/CMakeLists.txt` 增加 `aiaomr_review`（PRIVATE），`cli/review_page.{hpp,cpp}` 删除，
`pipeline_measure_stages.cpp` 的调用改成 `review::write_pages(...)`。

**测试迁移**：`src/cli/tests/review_relayout_geometry.py`（19 KB，断言 review 行重排几何，
读 dump + review 输出）随实现移到 `src/review/tests/`。它不进 ctest（需要先跑 CLI 产出数据），
移动后命令路径同步更新文档。

### 3.4 R3：purify 层内 review 是否统一（决策点）

purify 在 `evidence/dump.cpp` 内自建 `ReviewItem`，skeleton/measure 由 CLI 建，归属不一致。
统一成"层只出 JSON、review 统一渲染"要把 `dump(PurifiedSet)`（public API）拆成产图/产标注两件事。
**默认不做**：purify 的 review 只服务本层、与 `manual_review_spec` §1.3 强绑定，耦合半径小；
R1 后它 include 的是 `review.hpp`，主要收益已拿到。

### 3.5 G：common 准入白名单

替换 `AGENTS.md` §3.1 中现有的一句（"`common/` 只放值类型、`Result<T>`、`Error`、`Image`、
`Rect`、JSON 工具；不放业务逻辑"）为可判定的四条：

```text
- `common/` 只放跨层技术内核，准入白名单（新增成员必须同时满足）：
  1) 错误与结果：`Result<T>`、`Error`、`ErrorCode`；
  2) 值类型与图像 IO：`Rect`、`PointF`、`Image`、`decode_image`、`encode_png`、`crop_region`；
  3) 序列化与工具：JSON、TOML、sha256、`DumpOptions`；
  4) 跨层契约枚举：当前只有 `RowKind`。
  禁止：表现层（颜色/标签/图例/`Review*`）、算法、阈值与回退策略、任何具体层的 DTO 行为。
  评审门槛：新类型必须在 ≥3 个层被使用；`include/aiaomr/common/*.hpp` 不得 include 其它层的 public 头。
```

`Review*` 在新规则下判为"表现层"，落点是 `common/review.hpp`（R1）→ 将来 `review/`（R2）。

### 3.6 机械检查

`tools/check_layers.py` 增加 `--rules` 参数（逗号分隔，取值 `all|common|layers|measure-contract|lines`，
默认 `all`），新增三条 common 规则：

```python
# R-common-1：include/aiaomr/common/*.hpp 允许标准库 <...> 与 <nlohmann/json.hpp>；
#             禁止 opencv2/ 与其它第三方、禁止 aiaomr/ 下非 common 的头
COMMON_ALLOWED_EXTERNAL = {"nlohmann/json.hpp"}

# R-common-2：api.hpp ≤190 行，且禁止表现层标识符（review.hpp 豁免）
COMMON_API_FORBIDDEN_RE = re.compile(r"\b(ReviewItem|ReviewPage|ReviewDoc|write_review|render_review)\b")

# R-common-3（评审用，不进 CI）：每个 common 类型至少 3 个层在用，结果写进 docs
```

`--rules common` 只跑新增规则，这样在 §1.6 的历史债清完之前也能单独验收。
接线分档见 T5：先接已经绿的规则，历史债规则最后接。

## 4. 任务分解

每个任务独立提交、独立回滚；不混格式化、不混无关修复。

### T0 基线冻结

- 产出：`build/tmp/review_base/` 下的 dump + review + manifest。
- 命令（P 类一份；V 类同法，见下）：

```powershell
build\ninja\src\cli\aiaomr.exe run --input assessment\P\bass\staff_gallery\images `
  --out build\tmp\review_base\p\out --dump build\tmp\review_base\p\dump `
  --review --review-root build\tmp\review_base\p\review --review-group P `
  --class P --until measure
```

V 类同法：输入换 `assessment\V\bass\hanabi\images`，参数换 `--class V --strings 4 --review-group V`；
这条覆盖"行重排后的 review 坐标"（`review_relayout_geometry.py` 的主要断言）。

- 清单：对 `review/**/*.png` 与 `review/**/json/*.json` 取 sha256（`Get-FileHash -Algorithm SHA256`），
  存 `build/tmp/review_base/manifest.txt`；JSON 先删 `generated_at`/路径字段再取 sha
  （`tools/assessment/normalize_artifacts.py` 已有归一化逻辑，直接复用）。
- 验收：同一次构建跑两遍，manifest 一致。
- 回滚：无（只产临时文件）。

### T1 新建 `review.hpp`，瘦身 `api.hpp`

- 改动：`include/aiaomr/common/api.hpp`（删 174–205）、新建 `include/aiaomr/common/review.hpp`。
- 约束：类型定义逐字节复制，不改字段、不改默认值、不改注释里的颜色说明。
- 验收：编译通过（此时会因缺少 include 报错，正好暴露 T2 的清单）。
- 回滚：revert 单提交。

### T2 include 修正

- 改动：§3.2 表里的 4 个文件。
- 验收：编译通过；`Select-String -Path include\aiaomr\common\api.hpp -Pattern Review` 无输出。
- 回滚：随 T1 一起 revert。

### T3 行为不变验收

- 命令：§5.1 全序列。
- 验收：ctest 结果与 T0 记录的基线一致（不新增失败）；T0 manifest 与 T3 后 manifest 逐字节一致
  （路径/时间除外）。
- 回滚：revert T1/T2/T3 三个提交。

### T4 `check_layers.py --rules common`

- 改动：`tools/check_layers.py`（加 `--rules` 与三条规则）、`AGENTS.md` §3.1（白名单文字）。
- 验收：

```powershell
python tools\check_layers.py --rules common --verbose   # exit 0
python tools\check_layers.py --rules lines               # 仍报 12 条（历史债，预期红）
```

- 反向验收（必须能抓住回潮）：临时把一个 `ReviewItem` 加回 `api.hpp`，`--rules common` 必须 exit 1；
  验证后还原。
- 回滚：revert 单提交。

### T5 health 接线（分三档，只做档 1）

- **档 1（本计划做）**：把 `check_layers.py --rules layers,common` 注册成 ctest 测试（label=health）。
  两条规则在 R1 后都是绿的，接了不会把 CI 变红。
  实现：`find_package(Python3 COMPONENTS Interpreter)` 找不到就 `message(STATUS ...)` 跳过；
  找到则 `add_test(NAME health_layering COMMAND ${Python3_EXECUTABLE} tools/check_layers.py --rules layers,common)`。
- **档 2（紧随其后，需 1 处修复）**：`src/measure/audit/audit.cpp:343` 不再读 `header_clipped`
  （该字段属 dump/review 视图），改用允许的字段表达同一判据后，再接 `measure-contract`。
- **档 3（另立任务）**：清掉 12 个 >500 行文件后再接 `lines`。在此之前不接——AGENTS 明确
  `LINE_EXEMPTIONS` 必须为空、不允许新增条目，所以不能用"白名单"绕过。
- 依据：见 §7（无强制=不可管理；Chromium/Bazel 把层规则放进构建；Sonar 的"只卡新增"模式）。

### T6 R2 方案评审

- 产出：本文件 §3.3 + outline 补丁文字，交 Lead 决定。
- 批准后另开 `20261129review_module_plan.md`，按映射表分四次提交：
  measure 图元 → skeleton 图元 → 布局重排 → CLI 收口。

## 5. 验收

### 5.1 命令序列

```powershell
cmake --preset dev-ninja
cmake --build build\ninja          # 全量：ctest 需要所有测试目标都构建
ctest --test-dir build\ninja --output-on-failure
python tools\check_layers.py --rules common --verbose
```

review 产物对比：

```powershell
build\ninja\src\cli\aiaomr.exe run ... --review --review-root build\tmp\review_after\review
python tools\assessment\normalize_artifacts.py --compare build\tmp\review_base\manifest.txt
```

### 5.2 指标对比

| 指标 | 现状 | R1 后 | R2 后（目标） |
|---|---:|---:|---:|
| `common/api.hpp` 行数 | 207 | ≤190 | ≤190 |
| `api.hpp` 里 review 段落行数 | 32 | 0 | 0 |
| 被 review 变更波及的 TU | **206** | **≤10** | **≤10** |
| include `common/review.hpp` 的文件 | — | 4 | ≤6 |
| `cli` 代码 LOC | 2668 | 2668 | ~1800 |
| `cli` 里 measure 类型引用处数（仅 review_page） | 27 | 27 | ≤5 |
| `cli ↔ measure` co-change 置信度 | 0.42 | 0.42 | 待观察 |

"重编 TU 数"用一次性脚本算：对 `include/aiaomr/common/review.hpp` 做反向传递闭包
（解析 `#include` 图，逻辑同 §1.2 的口径），记录到 PR 描述。

### 5.3 判定

R1/G 合并条件（全部满足）：

1. ctest 不新增失败（与 T0 记录的基线逐一对比，不允许"本来红的更红"）；
2. T0 manifest 与合并后 manifest 逐字节一致（除路径/时间）；
3. `check_layers.py --rules common` exit 0，且反向验收能抓住回潮；
4. `common/api.hpp` 不再出现 `Review*`，行数 ≤190；
5. 没有新增 >500 行文件（R1 不改逻辑，天然满足）；
6. `check_layers.py --rules layers,common` 已作为 ctest（label=health）接入且为绿（T5 档 1）。

R2 另评，判定条件见 G5。本计划不做：修 §1.6 历史债、拆 `common` 其它段、改 review 颜色、
动 `MeasureCrop` 字段、把 `DumpOptions` 一起搬走、重命名 `write_review`。

## 6. 风险与回滚

| 风险 | 影响 | 对策 |
|---|---|---|
| 逐字节对比受 OpenCV/PNG 编码影响 | 误判回归 | 只在同一次构建、同一环境下对比；跨版本不比 |
| 有文件靠 `api.hpp` 传递 include 到 review 类型 | 编译断 | T1 后先编译暴露，T2 按清单逐个显式 include；禁止"在 api.hpp 里再 include review.hpp" |
| `review.hpp` 自己 include `api.hpp` 造成循环 | 编译错 | 单向：`review.hpp → api.hpp`；`api.hpp` 永不反向 include |
| check 规则误伤 common 私有头 | 误报 | 规则只作用于 `include/aiaomr/common/*.hpp`，不扫 `src/common/` 私有头 |
| `common` 规则与 `RowKind` 冲突 | 规则不自洽 | `RowKind` 明确写进白名单第 4 类 |
| AGENTS 改动引起并行 agent 困惑 | 协作冲突 | AGENTS 改动单独提交（`docs(agents): ...`），不与代码混 |
| R2 未经 outline 批准就开工 | 架构失序 | 本计划只到方案；T6 明确"等 Lead 拍板" |

回滚：R1/G 各是一个独立提交，整段 revert 即可；revert 后重跑 §5.1 与 T0 对比，
确认回到基线，不留半迁移状态（不允许出现"类型在 review.hpp、但 api.hpp 还留着重复定义"）。

## 7. 开放问题：业界惯例与结论

五个问题按"业界通行做法 → 本项目结论"落定，原文依据见 §7.1。

| # | 问题 | 业界通行做法 | 结论 |
|---|---|---|---|
| 1 | R2 是否值得做 | 表现层单独成模块、依赖域层而不是编排层；物理依赖必须无环、按层分级；一起被复用的东西放同一组件（Fowler / Lakos / CRP） | **做**。`review → {common, purify, skeleton, measure}`，CLI 只留 1–2 个入口。`review` 必须是叶子：**任何层不得依赖它**，否则会重演 common 的困境 |
| 2 | `review/` 还是 `view/` | 风格指南把"与既有代码一致"列为明确的判定依据；命名空间按项目名与路径取 | **`review/`**。`write_review`/`ReviewDoc`/`manual_review_spec.md`/`--review`/`assessment/review` 已全用 review，引入 `view` 只是多一个同义词 |
| 3 | check_layers 怎么接线 | 没有强制就管不住，优先机械检查并渐进引入；层规则放进构建/presubmit；质量门只卡新增，存量债务单独可见 | **分三档接**（见 T5）：`layers,common` 现在接；修掉 audit 的 1 处后接 `measure-contract`；`lines` 清完 12 个超限再接。不搞"一次全接然后长期红着" |
| 4 | purify 内层 review 是否统一 | 渲染与领域分离，使多个表现复用同一领域而不重复；但"标注语义"（颜色/标签/顺序）属于各层领域知识 | **不统一（不做 R3）**。渲染引擎唯一（review 模块），标注语义归产生方；purify 的 review 只服务自己，留在层内是对的 |
| 5 | ≥3 层门槛是否覆盖函数 | CRP 的真实判据是"是否一起被复用"，不是数量；计数只是启发式 | **按单元判定**：类型 + 其配套函数算一个单元（`Image`+`decode_image`、`ReviewDoc`+`write_review`），不对单个自由函数计数 |

**顺带修正一条早期建议**：第一轮分析里提过"用前向声明切断公共头链"。Google 风格指南对此是明确反对的
（"Avoid using forward declarations where possible. Instead, include the headers you need."），
理由与 IWYU 一致：前向声明会把"头文件是否自包含"的负担转嫁给调用方。正确做法是 R1 采用的
**把类型拆到独立头**，而不是前向声明。

### 7.1 依据（一行一源，原文摘录）

- [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html)：头文件必须自包含；
  "Do not rely on transitive inclusions"；"Avoid using forward declarations where possible. Instead,
  include the headers you need."；"Be consistent with existing code"（一致性优先于个人偏好）。
- [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines)：
  "Rules with no enforcement are unmanageable for large code bases."；偏好机械检查
  （"humans are slow, inaccurate, and bore easily"）；规则支持 gradual adoption。
- [Lakos, Large-Scale C++ Software Design](https://ptgmedia.pearsoncmg.com/images/9780201717068/samplepages/9780201717068_Sample.pdf)：
  "**No Cyclic Physical Dependencies!** … dependencies among physical aggregates must be acyclic."；
  "physical design quality will dictate the correct outcome of many logical design decisions."
- [Fowler, Presentation Domain Data Layering](https://martinfowler.com/bliki/PresentationDomainDataLayering.html)：
  依赖自上而下（presentation 依赖 domain）；模块边界是 "seams that are good affordance for testing"。
- [Bazel, C++ and Bazel](https://bazel.build/docs/bazel-and-cpp)：
  "The `layering_check` feature enforces that targets only include headers provided by their direct dependencies."
- [Chromium Chronicle #15](https://developer.chrome.google.cn/blog/chromium-chronicle-15)：
  GN `visibility` + `gn check` 每次构建校验；DEPS `include_rules` 按目录继承、presubmit 校验，
  且**新增"允许"条目要 OWNERS 批准**——放行比收紧贵，正是 common 白名单该有的成本。
- [CRP（Common Reuse Principle）](https://blog.avenuecode.com/principles-of-package-and-component-design)：
  "The classes in a component are reused together. If you reuse one of the classes in a component,
  you reuse them all."——按"一起复用"划组件，不按主题划。
- [Sonar "Clean as You Code"](https://docs.sonarsource.com/sonarqube-server/user-guide/about-new-code)：
  质量门只对新增代码设条件，整体债务另设视图——历史债未清零也能先立闸门。

## 8. 参考

- `docs/architecture/outline.md` §1.1（目录与依赖）、§1.7（dump/review 产物）、§2（API）
- `docs/spec/manual_review_spec.md`（颜色/画法/顺序的唯一权威，本计划不改）
- `docs/archive/review/coupling_review.md` §2 P2、§6（立项依据）与 `docs/archive/plan/20261113decouple_plan.md` §7/§10
- `AGENTS.md` §2.3（审核图规则）、§3.1（common 定位）；`tools/check_layers.py`（现有检查实现）

## 9. 执行记录

（待填：每完成一个任务记录提交号、命令、真实输出与指标变化。）
