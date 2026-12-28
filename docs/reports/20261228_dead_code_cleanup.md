# 死代码精简（2026-12-28，system-direct/T4 之后）

用户要求：查找可精简的代码并执行精简。前置：`64369699`（round 5 性能收尾）、T4 system-direct 重构。
范围：主要审 recent 的 system-direct/T4 改动及其遗留（`c55863d8..HEAD`），只删“无调用/不可达/只写不读/
测试专用”的代码，不改阈值、判定、输出格式与行为；不新增 API/config/env。

## 0. 结论

- 删减本身 **48 个文件、+113/−508 行**（另有本报告与 remaining_items 记录）；其中**生产代码
  （src+include，非测试）30 个文件 +48/−278（净 −230 行）**，测试 +18/−176（含删除
  `restack_each_test.cpp` 161 行），文档/工具同步。
- 删除项：T4 后彻底失去调用者的 page 级 restack 流式实现、5 个无调用者函数、若干只写字段/不可达分支/
  未用参数/未用 include、一个只被测试使用的 skeleton 内部辅助组。
- 输出**逐字节不变**：plan_b 737 out + 41 review、kletka 216+15、hanabi 232+16 文件，
  除 `dump/purify/report.json` 的 `duration_ms` 外与删减前 exe（`64369699` 构建）0 diff。
- 测试：8 套 C++ **480 cases / 115,214 assertions**、pytest 131 passed / 1 skipped、health 7/7、
  `git diff --check` 干净。final exe `7DA85E3EC19A28CFBA6DA4BFA48603B11E98C65559B6E08B904261F8392C6604`。

## 1. 删减清单

### 1.1 死函数/死路径

| 位置 | 删除内容 | 证据 |
|---|---|---|
| `src/purify/system/restack.cpp/.hpp` | `restack_systems_each` + `restack_each_impl` 模板 + `<functional>`；`restack_systems` 改为直接批量循环（保留为 `layout_pages` 布局/溢出单测入口） | T4 后生产只用 `restack_system_records`；`_each` 仅 `restack_each_test.cpp` 调用（该测试删除，2 用例 161 行；坏带校验用例移入 `restack_test.cpp`） |
| `src/purify/system/strip.cpp/.hpp` | `rebuild_system_records`、`append_system_records` 及 `<iterator>` | 0 调用；仅 T4 前遗留，生产直接 `build_system_records` |
| `src/purify/video_flow.cpp/.hpp` | `detect_music_roi` 公共包装 | 0 调用；生产统一用 `video/internal.hpp` 的 `detect_music_roi_impl`（`ui_trim.cpp`） |
| `src/purify/deskew/estimate.cpp/.hpp` | `estimate_skew_deg(common::Image,...)` | 0 调用；P 路径用 `estimate_skew_deg_from_gray`，候选回退用 `estimate_skew_candidates` |
| `src/purify/stitch/system_seam.cpp` + `system_internal.hpp` | `band_sample_ncc`、`kBandSampleWidth` | 0 调用（唯一旧测试已在 12-25 删除）；`resize_gray_to_width` 仍被 `match.cpp`/`order.cpp` 使用 |
| `src/purify/mask/overlay.cpp/.hpp` | `mask_coverage` | 0 调用；`measure/evidence/audit_dump.cpp` 的是同名 JSON 键，不是该函数 |
| `src/skeleton/system/preprocess.cpp` + `internal/image.hpp` | `to_gray`、`flatten_illumination`、`adaptive_cut`（skeleton 生产只用 `flatten_and_adaptive_cut`；仅 `tail_box_evidence_test` 调前两者） | 测试改为 `common::gray_pixels` 填 Gray + `flatten_and_adaptive_cut`（单次页级入口，等价） |

### 1.2 不可达分支 / 只写字段 / 未用参数

- `src/skeleton/api/internal.hpp`、`page.cpp`、`system_plan.cpp`：删除 `ConsumedSystem::from_purify`（T4 后恒 true）
  与 `!from_purify` 时重算 band 的不可达分支；`SystemLayout.from_purify`（对外 JSON 字段）保持恒 true。
- `src/skeleton/api/build.cpp`：删除 `sort_system_plans` 返回长度不等时的 `systems_reorder_failed`
  防御分支（`sort_system_plans` 恒返回全排列；无测试/文档引用该 warning）；删除 `build_skeleton(span)` 中与
  `SkeletonSession::check_window_options` 重复的 `window_pages` 校验（错误码/消息仍由 append 返回，原测试通过）。
- `include/aiaomr/skeleton/api.hpp` + `cli/pipeline/pipeline_measure_stages.cpp` + `skeleton/api/build.cpp` +
  tests + `docs/spec/skeleton_spec.md`：删除 `SkeletonOptions::input_class`（CLI/build 写入、从未读取；V 行恢复
  删除后失去唯一用途）。
- `src/purify/p_flow.cpp`：`PPageGeometry` 的只写字段 `tab_band_ratio`/`staff_groups`/`tab_groups` 及
  `tab_spacings` 收集（只有 `staff_spacing_px` 被读）；`source_longest` 只用于 `>0` 守卫，图像已非空 → 直接
  `if (scaled)`。**不影响** staff 线距中位与任何输出。
- 未用参数：`process_window(..., int system_offset, ...)`（原 `static_cast<void>` 静默）、
  `process_purify_pages(bool final_page)`（原 `static_cast<void>`）、`build_source_pages(..., report, ...)`
  （`static_cast<void>`，源页 items 不读 purify report）→ 连同调用点/声明一并删除。
- `src/skeleton/internal/image.hpp`：`RgbView::width()`、`RgbView::crop()`、`RgbView::page_width`（无调用；
  宽度在骨架里由 `system_page_width` 另行提供）。
- 未用 include：`purify/api.cpp` 的 `system/strip.hpp`、`purify/page_finalize.cpp` 的 `<cmath>`、
  `purify/evidence/dump.cpp` 的 `<fstream>` 与 `../internal/page_ops.hpp`。

### 1.3 阈值/px 登记与文档同步

- `kBandSampleWidth` 是 `operational_limit`（**不是** legacy 阈值）：删除
  `tools/px_threshold_manifest.json` 对应条目（entries 70→69，`legacy_budget` 仍 55/55）、
  `tools/calibration_registry_data.py` 的名称/描述项；`python tools/calibration_registry.py --build`
  重建 `tools/calibration_registry.json` 与 `docs/spec/calibration_registry.md`（同时刷新因删减移动的行号）。
  **未改**任何阈值/规则值，px legacy 预算未上调。
- 文档：`skeleton_spec.md`（删 `input_class` 与旧说明）、`purify_parameters.md`（删 `kBandSampleWidth` 行，
  行号同步；顺带修正 `kMinMeasurableStaffSpacingPx`/`kGeometryThresholds`/`kMaxOverlapBands` 的过期行号）、
  `skeleton_parameters.md`（删已不存在的 `kLineMinRunFraction` 行，`kFlatten*` 行号 30/31/33/34→18/19/21/22）、
  `purify_spec.md`（删 `tab_band_ratio` 诊断描述）、`purify_system_contract_spec.md` §5.2（改为 T4
  `restack_system_records` 口径，保留 `restack_systems` 测试入口说明）、
  `tools/file_size_tiers.py`（删 `restack_each_test.cpp` 登记）、`docs/plan/20261217_remaining_items.md` P2-8。

## 2. 刻意保留（不是遗漏）

- `write_page_review`（`cli/review`）：仅测试调用（6 处），是 review 渲染/发布的主回归入口；删除需重写测试
  的 `ReviewWindow` 构造，收益约 24 行，保留。
- `restack_systems`：仅测试调用，但与 `restack_system_records` 共用 `layout_pages`，保留作布局/切页/溢出
  单测入口（生产不调用）。
- `PurifyReport::degraded`（public API，`evaluation_mode` 写入、当前无消费者）、
  `PurifiedSystem::source_frames`（契约字段，仅测试断言相等）：公开契约/评估可能依赖，未删，列入残余。
- `RunOptions::detect_systems`：CLI11 `--detect-systems` 兼容 no-op 需要绑定目标；字段不读但保留。
- `append_sorted_systems` / `SkeletonOptions::system_sort_printed`：CLI 未启用，但属公开运行期选项且有
  单测覆盖；`digit_bitmap` 是测试读取模板数据的入口；均未动。

## 3. 验证

- **等价性**：删减前 exe = `64369699` 构建 `308F98157E9B…`，删减后 `7DA85E3EC19A…`；同一命令
  `run --until write --musicxml --dump --json --review`（P/guitar/plan_b、P/bass/kletka、V/bass/hanabi）：
  out 文件 737/216/232、review 文件 41/15/16 **全部 sha256 相同**，仅 `dump/purify/report.json`
  `duration_ms` 不同（去掉后 JSON 相等）。工作目录 `build/tmp/eq`（已删）。
- **C++**：common 7/73、purify 65/1389、recognition 29/360、skeleton 82/91,996、measure 130/15,255、
  assemble 73/1,251、writers 32/458、cli 62/4,432 → **480 cases / 115,214 assertions，全 exit 0**。
  restack_each_test 删除（2 cases / ~55 assertions），新增坏带校验用例，净 −1 case。
- **pytest** 131 passed / 1 skipped；**health 7/7**（format、layers `--strict-submodules`、config、spec、
  px `--strict`、units `--strict`、calibration `--strict-evidence`）；`git diff --check` 干净。
- 生产净行数：`src+include`（非测试）**+48/−278**；无新文件/API/config/env，无阈值改动。

## 4. 残余/后续可精简（未做）

1. `PurifyReport::degraded`、`PurifiedSystem::source_frames`：公开 API/契约字段，当前无消费者；需评估/契约
   决定后再删。
2. `write_page_review`、`restack_systems`：测试专用入口；若要彻底去掉，需把测试迁到 `ReviewWindow` /
   `restack_system_records`。
3. `RunOptions::detect_systems`：CLI 兼容 no-op 的死存储；要删得把选项绑定到局部占位并同步帮助文本。
4. `SkeletonOptions::system_sort_printed`/`append_sorted_systems`：CLI 不可达但公开可选、单测覆盖。
5. 其余未做：`PurifiedSystem::source_frames` 去重、多 staff 页 `pages[].systems` RowCrop 镜像、restack 每源页
   释放等（属行为/内存设计，不是纯删减）。

本轮临时证据（`build/tmp/base` 基线 exe、`build/tmp/eq` 输出树、审计脚本）在提交前删除；只保留
`staff_fixtures` 与空 `temp`。
