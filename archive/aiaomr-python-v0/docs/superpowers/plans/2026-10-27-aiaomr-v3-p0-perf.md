# AIAOMR v3 P0 性能与测试优化 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** 落地 `out/analysis/2026-10-27-结构与性能审计.md` 的 P0 项：在不改行为的前提下把 ND（4 页/27 系统/81 显示小节）read 从 39.6s 降到约 20–24s、warm 从 19.4s 降到约 10s、locate 冷跑降一半，并把全量 pytest 从 487s 降到约 250s、日常快测约 21s。

**Architecture:** 三条独立线。① CV 热路径去数量级浪费（rests/beams 的逐连通域全图 nonzero 与 O(n²) 合并；locate 每页重复算 62 次阈值）。② 消除一次 run 内的重复准备（裁片 PNG 解码 243 次 → 81 次；TAB 字形链 3 遍 → 2 遍；verify 复用 read pass2；`--resume` 跳过裁片重建）。③ 测试层 session 级缓存 + `slow` marker + 两个 corpus 测试 hermetic 化。另修 README/current-state/spec §1.5 的过期事实。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pydantic、pytest（不新增依赖）。

**Spec:** `docs/spec-v3.md`（R-12/R-15/R-16/R-19/RD-11/RD-14 与 §5.2 常量登记）；审计报告 `out/analysis/2026-10-27-结构与性能审计.md`。

## Global Constraints

- 不新增依赖；不改 `pyproject.toml` 的 runtime 依赖（只允许加 pytest markers 配置）。
- 源文件 ≤400 行、单函数 ≤100 行、注释+docstring ≤非空行 25%（`tools/code_health.py`）。
- 源码不许跨模块 import 私有名；不许新增循环 import；`tests/test_layers.py` LAY 规则不变。
- 不修改 `docs/spec-v3.md` 的 §5.2 常量名（`tests/test_spec_refs.py` 必须继续解析全部引用）；本计划只由 Lead 改 §1.5 目录图。
- 所有时间戳/JSON/原子写沿用现有 helper；错误码只用 `kernel/errors.py`。
- 测试默认离线（`--provider stub`），不联网、不花钱；不跑真实 API 调用。
- **并行阶段禁止 `git add` / `git commit`**；每个任务结束报告建议的提交信息，由 Lead 统一决定是否提交。
- 工作区若有未跟踪文件（`docs/jianpu-tab.md`）不要动；不要 revert 任何已提交代码。
- 像素阈值一律以 deg 归一；新增几何判据必须先证明与旧行为等价，再谈加速。

## Review Focus

- **rests/beams 结果顺序或 tie-break 变化**：合并算法必须保持现有贪心语义与输出顺序，否则下游分类/报警会漂移；用"与暴力参考实现结果相等"的单元测试钉住。
- **全分辨率是否等价的假设**：本计划不做降采样/原生裁片（B 档），所以 rests/beams/noteheads 的阈值与像素语义不变；若实现中顺手改了阈值，必须拆出来单独提交并跑 ND/六兆年语料门。
- **裁片 resume 复用陈旧内容**：pageset/box 变了但像素尺寸恰好相同，复用会送错图给模型；manifest 必须同时校验 box、target_mp、hasStrip、stripPx、px。
- **verify 复用 TabFacts 的语义**：只在 `ctx.reads == read pass2 的 seed reads` 时复用；reread/模型模式改变了读数时必须重算（沿用当前行为）。
- **测试缓存掩盖状态泄漏**：session 级缓存只缓存"确定性的检测结果"，不能让测试顺序影响断言；同一 fixture 必须返回不可变/只读结果。

---

### Task 0: 基线记录（Lead）

**Files:** Create: `out/analysis/p0-baseline.json`（gitignored 产物，不入库）

- [x] **Step 1: 记录基线**：全量 pytest（`918 passed, 4 skipped, 1 xfailed, 0 failed`，487s，本机有负载）；`tools/code_health.py` 0 违规；ND 指标（当前 HEAD `a466460`）：locate 冷跑、read、verify、warm rerun；`--durations=40` top 项。
- [x] **Step 2: 核对工作树干净**：`git status --short` 只允许 `?? docs/jianpu-tab.md`。

### Task 1: rests 热路径重构（owner: runtime-perf-auditor）

**Files:**
- Modify: `src/aiaomr/score/locate/staff/rest_types.py`（`Glyph` 缓存标量 bbox）
- Modify: `src/aiaomr/score/locate/staff/rests.py:98-131`（`_components` 用 `connectedComponentsWithStats`；`_merge_fragments` 去 O(n²)）
- Test: `tests/score/locate/staff/test_rests.py`

**Interfaces:**
- `Glyph(ys, xs)` 的 `x0/x1/top/bottom/width/height/area` 属性与值保持不变，但构造时只算一次（`__post_init__` 写 `field(init=False)`）。
- `_components(mask: np.ndarray, y0: int, x0: int) -> list[Glyph]` 与 `_merge_fragments(glyphs, deg)` 保持名字与返回类型。

- [x] **Step 1: 写失败测试**：新建 `test_components_match_full_mask_scan`（合成随机 mask，逐 label 全图 `nonzero` 的参考结果 == `_components` 的 bbox/area）与 `test_merge_fragments_matches_bruteforce`（测试内保留当前 O(n²) 贪心实现作参考，随机 glyph 集合上结果 bbox 顺序相等）。
- [x] **Step 2: 跑测试确认失败**（新测试应 AttributeError/不等）。
- [x] **Step 3: 实现**：`__post_init__` 缓存标量；`connectedComponentsWithStats` + 组件 bbox 切片取像素；`_merge_fragments` 按 x0 排序，仅比较 `second.x0 <= first.x1 + 1` 的候选，保持原贪心"从前往后、合并后重扫"语义。
- [x] **Step 4: 回归**：`pytest tests/score/locate/staff/test_rests.py tests/corpus/test_staff_rhythm.py -q` 全绿；记录 `test_rest_candidates_match_boxes` setup 秒数变化。
- [x] **Step 5: 报告**：改了哪些文件、测试命令输出、find_rests 前后耗时（微基准或 `--durations`）、建议 commit message。

### Task 2: beams 热路径重构（owner: runtime-perf-auditor，依赖 Task 1 的相同模式）

**Files:**
- Modify: `src/aiaomr/score/locate/staff/beam_geometry.py:55-108,124-186`（`Segment` 缓存 bbox；`center_line`/`segment_slope` 用 lexsort+reduceat 一次算每列；`merge_similar` 候选按 x 邻域）
- Modify: `src/aiaomr/score/locate/staff/beam_detect.py:75-91`（`components_to_segments` 用 stats+bbox 切片）
- Test: `tests/score/locate/staff/test_beams.py`

**Interfaces:** `Segment(ys, xs, slope)` 属性不变；`center_line(segment) -> tuple[float, float]`、`segment_slope(ys, xs) -> float`、`components_to_segments(mask, y0, x0, deg) -> list[Segment]` 签名不变。

- [x] **Step 1: 写失败测试**：`test_center_line_and_slope_match_per_column_reference`（随机点集，与逐列 bool 索引参考相等，容差 1e-9）；`test_merge_similar_matches_bruteforce`（参考实现 == 新实现的分组）。
- [x] **Step 2: 跑测试确认失败**。
- [x] **Step 3: 实现**（同上：缓存标量、stats 切片、每列 top/center 用一次排序+reduceat、合并候选按 x 邻域剪枝）。
- [x] **Step 4: 回归**：`pytest tests/score/locate/staff/test_beams.py tests/corpus/test_staff_rhythm.py -q` 全绿；梁 fixture `gp8_bar67_69_system` 仍 44/44。
- [x] **Step 5: 报告**（同 Task 1）。

### Task 3: locate 每页只算一次阈值 + detection_gray 降内存（owner: structure-auditor）

**Files:**
- Modify: `src/aiaomr/score/locate/preprocess.py`（`line_runs`/`ink_extents` 增加 keyword `cut: float | None = None`）
- Modify: `src/aiaomr/score/locate/system.py:88`（`find_systems(..., cut=None)`）、`src/aiaomr/score/locate/tab/bars.py:40,220`（`bar_columns`/`find_bars` 加 `cut=None`）、`src/aiaomr/score/locate/staff/headers.py:78`（`find_header_x1(..., cut=None)`）
- Modify: `src/aiaomr/score/locate/page.py`（`locate_page` 每页算一次 `cut = adaptive_cut(arr)` 并传下去；`detection_gray` 用 `np.ptp` 替代 int16 max-min）
- Test: `tests/score/locate/test_page.py`

**Interfaces:** 新参数全部 keyword-only 且默认 `None`（`None` 时函数内部按旧逻辑 `adaptive_cut(arr)`）；`detection_gray(image) -> np.ndarray` 输出必须与旧实现逐像素相等。

- [x] **Step 1: 写失败测试**：`test_locate_page_computes_cut_once`（monkeypatch `aiaomr.score.locate.preprocess.adaptive_cut` 计数，`locate_page` 一页应恰好 1 次；现在远大于 1）；`test_detection_gray_matches_legacy_formula`（同一随机 RGB 图，旧 int16 公式结果 == 新实现）。
- [x] **Step 2: 跑测试确认失败**。
- [x] **Step 3: 实现**：阈值参数穿透；page.py 计算一次；`detection_gray` 用 `np.ptp(rgb, axis=2)`（uint8）比较 `> _CHROMA_MAX`，语义完全等价。
- [x] **Step 4: 回归**：`pytest tests/score/locate -q` 全绿；`locate` 冷跑在 ND 4 页上耗时记录（前后各一次，说明机器负载）。
- [x] **Step 5: 报告**。

### Task 4: 一次准备、三处复用（TAB/crop/verify）（owner: Lead）

**Files:**
- Modify: `src/aiaomr/cli/context.py`（`RunContext` 加 `crop_images: dict[str, np.ndarray]`、`tab_facts`、`tab_facts_reads`）
- Modify: `src/aiaomr/cli/bridges.py`（`collect_tab_facts(..., images=None)`、`attach_digit_geometry(..., crop_images=None)`、新增 `load_crop_images(tasks, cache=None)`）
- Modify: `src/aiaomr/cli/stage_read.py`（一次加载裁片数组；slides/attach 复用；保存 pass2 `TabFacts`）
- Modify: `src/aiaomr/cli/stage_verify.py`（reads 全等时复用 `ctx.tab_facts`，否则重算）
- Modify: `src/aiaomr/measure/crop_plan.py`（`plan(..., reuse: bool = False)` + 每页 `crops.json` manifest；`--resume` 且命中时跳过 LANCZOS+PNG 写盘）
- Test: `tests/measure/test_crop_plan.py`、`tests/test_cli.py`

**Interfaces:** `load_crop_images(tasks, cache: dict | None = None) -> dict[str, np.ndarray]`（callId → float32 灰度）；`plan(page_image, systems, out_dir, cfg, page_index=0, skip_measures=None, reuse=False)`。

- [x] **Step 1: 写失败测试**：`test_resume_skips_crop_rebuild`（同一页 plan 两次，`reuse=True` 第二次 crop PNG 的 `st_mtime_ns` 不变；改 system box 后必须重建）；`test_verify_reuses_read_tab_facts`（构造 `RunContext`，`ctx.reads == ctx.tab_facts_reads` 时 `tab_facts_for_verify(ctx)` 返回同一对象，否则重新收集）。
- [x] **Step 2: 跑测试确认失败**。
- [x] **Step 3: 实现**（manifest 字段：`box/targetMp/hasStrip/stripPx/px`；原子写；`stage_read` 保存 pass2；`stage_verify` 复用判断）。
- [x] **Step 4: 回归**：`pytest tests/measure/test_crop_plan.py tests/test_cli.py tests/score/test_rhythm_second_opinion.py -q` 全绿；ND warm rerun read 秒数（目标 14.2 → ≤8s）。
- [x] **Step 5: 报告**。

### Task 5: 测试提速（owner: devloop-auditor）

**Files:**
- Create: `tests/conftest.py`（session 级：`nd_cases`、每 case 的 symbols 检测结果缓存、`read_system` 结果缓存）
- Modify: `tests/corpus/test_staff_rhythm.py`（7 个模块 fixture + `test_all_heads_have_definite_fill` 消费同一缓存，断言不变）
- Modify: `tests/corpus/test_staff_pitch.py`（report/determinism 共享缓存；determinism 保留一次独立重算对比）
- Modify: `tests/score/staff/test_read.py`（真图验收/m13 复用缓存）
- Modify: `tests/corpus/test_staff_glyph_library.py`（双层调用改模块级 fixture）
- Modify: `pyproject.toml`（`[tool.pytest.ini_options] markers = ["slow: 真图/语料验收"]`）
- Modify: `tests/corpus/test_glyph_library.py`、`tests/corpus/test_tab_machine.py`、`tools/review/check_glyphs.py`（`build_inputs(run, cfg, out_dir=None)`；测试传 `tmp_path_factory` 目录，不再写共享 `out/tmp/check-glyphs`）
- Modify: 真图/语料测试模块加 `pytest.mark.slow`（module-level `pytestmark`）

**Interfaces:** 缓存 fixture 返回既有类型（`list[MeasureRhythm]` 等），测试断言一行不删；`check_glyphs.build_inputs(..., out_dir)` 默认 `None` 保留旧行为。

- [x] **Step 1: 先量化**：`pytest -q --durations=20` 记录三个归因点的 setup/call 秒数。
- [x] **Step 2: 写失败测试**：新增 `tests/test_test_cache.py`？不新建——用"跑一次 `pytest -q -m "not slow"` 断言收集数 < 100 且耗时 < 60s"作为可执行验收（该 marker 当前不存在，先失败）。
- [x] **Step 3: 实现**缓存与 marker（保持每个测试断言不变；只改 fixture 边界）。
- [x] **Step 4: 验证**：`pytest -q -m "not slow"` ≈21s；`pytest tests/corpus -q` 全绿；两次连续全量（可只跑 corpus）结果一致；`git diff` 确认没删断言。
- [x] **Step 5: 报告**（前后秒数、改了哪些断言边界、建议 commit message）。

### Task 6: 文档过期事实（owner: structure-auditor）

**Files:**
- Modify: `README.md:7,29,163-164,197,237-238`（状态/架构/测试数/目录树）
- Modify: `docs/current-state.md:132,147-149,180,343`（"未接线"过期说法）与 §8（923 用例）
- 注意：`docs/spec-v3.md` 由 Lead 单独修 §1.5；不要动 spec 其它节。

- [x] **Step 1: 核对事实来源**：`docs/current-state.md` 头部时间线 + git log（`a466460`）+ 全量 pytest 实际数字。
- [x] **Step 2: 改 README / current-state**（只改事实，不重写结构；README 目录树改为 `cli/`、`events/` 包，测试数 923）。
- [x] **Step 3: 验证**：`git diff --stat` 仅两个文件；不碰 spec/计划；报告改动的每一行理由。

### Task 7: 集成验证与收口（owner: Lead）

- [x] 全量 `pytest -q`（0 失败）+ `tools/code_health.py`（0 违规）+ `tests/test_spec_refs.py` + `tests/test_layers.py`
- [x] ND 前后计时（locate 冷跑 / read / verify / warm rerun），机器负载标注
- [x] 更新本计划勾选框；给用户最终报告：改动文件、测试输出、前后数字、未做项与风险
- [x] 询问用户是否要提交（不擅自 commit）

## Execution Handoff

用户已授权"直接写 plan 然后直接做"，执行方式：**Agent Teams 并行**（Task 1+2 → runtime-perf-auditor；Task 3+6 → structure-auditor；Task 5 → devloop-auditor；Task 4+spec §1.5+Task 7 → Lead）。并行期间不 commit；Task 7 统一验证。

---

## 执行结果（2026-10-27，全部完成）

### 实测对比（NIGHT DANCER 4 页 / 27 系统 / 81 显示小节；本机 20 逻辑核，最终数字为空载机）

| 项 | 改前 | 改后 | 变化 |
|---|---|---|---|
| 全量 pytest | 487s（918 passed/4 skip/1 xfail，有 15 个 out/ 权限 ERROR 的旧环境口径） | **155.06s（944 passed / 4 skipped / 1 xfailed，949 用例，0 failed/0 errors）** | −68% |
| `pytest -q -m "not slow"` | 无 marker | **22.06s（872 passed / 2 skipped / 75 deselected）** | 日常开发循环 22s |
| cold read（无 crops/无几何缓存） | 39.56s | **25.86s** | −35% |
| warm read（crops manifest + 几何缓存） | 14.20s | **4.98s** | −65% |
| verify | 3.5s | **0.015s（复用 read pass2 TabFacts）** | −99% |
| warm 整跑 | 19.4s | **6.74s** | −65% |
| locate 冷跑 | 12.17s（a466460 彩度过滤后）/ 6.86s（更早 HEAD） | **7.88s** | 相对 a466460 −35% |
| 串行几何 CV（27 系统） | 143.59s | **93.65s** | −35% |
| find_rests（串行） | 27.34s | **0.76s** | 36× |
| find_beams（串行） | 16.92s | **2.89s** | 5.8× |
| TAB 字形链 / verify | read 2 遍 + verify 1 遍（9.75s） | read 2 遍（verify 复用第 2 遍） | verify ≈0 |
| 裁片 PNG 解码 | 243 次/run | 81 次/run（run 内缓存，一次加载多阶段复用） | −67% |

行为等价证据：新代码重算 ND `rhythm-geometry.json` 与重构前 **81/81 小节逐字段一致**；梁 fixture `gp8_bar67_69_system` 44/44；`.gp5` 与报警数（32）不变；`code_health` **0 违规**。

### 与计划的偏差（如实记录）
- Task 5 的 `slow` marker 按 module-level 覆盖 75 个测试（计划写"约 20 个"），因此 `-m "not slow"` 会连同 `tests/score/staff/test_read.py` 的 22 个合成单测一起跳过；如需保留可改函数级 marker（未做，因不降覆盖的全量仍只 155s）。
- Task 6 的 README 里"弦号换算只允许两次"仍与 spec E-02 口径冲突（模型路径在 `measure/convert.py`、几何路径在 `score/locate/tab/digit_read.py`），涉及规范措辞，留待规范决策，未擅自改。
- Task 4 额外把 `cli/reread.py` 的 `collect_tab_facts` 接上裁片缓存（同属"一次准备"范围）。
- 全量用例数 923 → 949 是本次新增回归测试（rests/beams 等价性、locate 缓存、crop resume、tab facts 复用）所致。

### 未做（P1/P2 留给后续）
符头扫描降调用数（生产 read 预计再 −8~12s，需语料门）、进程池调优、几何模式原生分辨率、骨架 6 次模型调用并行（真机 −10~20s）、CI 与 legacy/计划归档。
