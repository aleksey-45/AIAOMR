# AIAOMR v3 性能修复（P0 冷跑 + warm 缓存）Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: 按任务逐个执行：先写会失败的测试、跑红、再实现、跑绿、过门。
> 勾选框由 Lead 维护。

**Goal:** 落地 `out/analysis/2026-11-09-性能优化审计.md` 的 P0 批：**冷跑 37.2 s → 20–22 s**、
**warm 6.3 s → 1.5–2.0 s**，全部改动行为等价（逐字节/逐字段 + 四曲 sha 门），不改检测判据、
不新增依赖。

**非目标（本轮明确不做）：** matchTemplate 模板裁剪与两级扫描重设计、降检测分辨率（30 s 那档另立项，
需四曲 + 真机门）、class-5 整曲、FFT（已实测负收益）。

**基线（2026-11-09，HEAD `5283a1d`，ND 4 页 4960×7015 / 27 系统 / 102 小节 / 81 裁片）**

| 指标 | 值 | 来源 |
|---|---|---|
| 冷跑（`tools/bench_songs.py --only night-dancer`） | **37.16 s** | Lead（复测 33.45–35.64 s，负载差） |
| 冷跑分阶段 | locate 6.56 / skeleton 3.05 / read 23.64 / verify 0 / write 0.03 / audit 0.17 | metrics.json |
| 未入账 | preprocess 2.16、import 1.04、python 启动 0.2 | cold.prof / importtime |
| warm（`--resume`） | **6.30 s**（locate 4.33 = 页解码 0.58 + 画像 2.82 + 号链 1.01；read 0.062；audit 0.45） | 事件流 |
| 全量 pytest | 412.65 s / 1442 用例（1436 passed / 5 skipped / 1 xfailed） | devloop 审计 |
| 峰值工作集 | 父进程 1.66 GB（§12 上限 1.5 GB，无 WARN） | pipeline 审计 |
| 本轮 golden sha（`out/bench/night-dancer`，同目录重跑必须全等） | judgements `e7fca1d0…d7f38a`、rhythm-geometry `d084b86f…9e1df1`、`NIGHT DANCER.gp5` `b337a65d…9b8a68`、alarms 32 | Lead |

**Spec:** `docs/spec-v3.md` §2.10/§7.1.4（resume/幂等）、§8（状态布局/缓存键）、§10（事件契约）、
§12（墙钟/内存预算）；审计报告 `out/analysis/2026-11-09-性能优化审计.md` §4/§13。

## 全局约束

- 不新增依赖；不改 `pyproject.toml` 运行时依赖；不改 `configs/*.toml`（除非任务明确要求）。
- 源文件 ≤400 行、单函数 ≤100 行、注释+docstring ≤非空行 25%、不许跨模块 import 私有名；
  `tools/code_health.py` 必须 0 违规；`tests/test_layers.py`、`tests/test_spec_refs.py` 必须绿。
- 每个"行为等价"改动必须先写**等价性测试**（旧实现作参考实现，逐元素/逐字段相等），再改实现。
- 缓存键一律 `inputSha256 + layoutKey + 版本号`（沿用 `cli/geometry_cache.py` 的 `layout_key`）；
  新增缓存文件必须先读后写、缓存命中即跳过、损坏当没有。
- 事件契约：`run.finished` 恰好一次、`seq` 连续、stdout 只放事件；**干净页 preprocess 不发事件**
  （spec PP-05），观测信息只进 `metrics.json`。
- 不动 `docs/spec-v3.md` 的判据/常量节（Lead 只在必要时补 §1.5 目录与 §5.1 参数登记）；
  不动判据常量本身。
- 并行阶段**不 `git add`/`git commit`**；每任务完成后报告改了哪些文件 + 测试命令输出；
  Lead 在集成门全绿后按任务分别提交（conventional commits）。

## Review Focus（最容易被破坏的语义）

1. **串行 vs 并行路径等价**：几何 CV 的串行回退（≤2 band / 沙箱）与进程池路径必须给出同一份
   `MeasureRhythm`（本轮 T2/T3 会动灰度输入，注意 uint8/float32 的 `ink()` 归一化口径）。
2. **PageProfile 复用**：`PageProfile.summary()` 逐字段必须与重新计算一致；`stage_locate` 的
   `try/except` 降级（异常→空画像）必须保留。
3. **缓存陈旧**：`rhythm-geometry.json` 键没有 detector 版本（已知缺陷）；本轮新增的
   `page-profile.json` / `printed-chain.json` 读回必须带 `layoutKey`，否则改定位后会用错缓存。
4. **事件顺序**：父/池重叠（T9）只改等待方式，`read.done` 仍在最后、`seq` 连续、异常语义不变。
5. **TAB/`print` 无关**：本轮不碰字形判据，但 T3 改 `gray()` dtype 会牵到 skeleton 链与号链，
   必须落 `skeleton.json`/`printed-chain.json` 逐字段门。

---

## 任务

### Task 0（Lead）基线固化为 golden

- [x] 用 HEAD 跑一次 ND 冷跑 + warm，产物放 `out/tmp/perf-fix/golden/`；记录
      `judgements.json` / `rhythm-geometry.json` / `tab-geometry.json` / `.gp5` 的 sha 与 alarms（32）。
- [x] 同命令再跑一次，确认上述 sha **确定性**（若 judge 文件含时间戳字段，改用"去掉
      `meta.generatedAt`/`outDir` 后逐字段比较"作为门，并写进本计划）。
- [x] 记录 warm 事件分阶段、`import aiaomr.cli.run` 墙钟。
- [x] `--resume` 与直接重跑的行为差异（带/不带 flag 的 phases/付费）写进计划附录。

### Task 1（Lead）`python -m aiaomr` 的 spawn 重导入修复

- **Files**：`src/aiaomr/__main__.py`、`tests/test_entrypoint.py`（新建）。
- **现状**：`from .cli import main` 在模块顶层 → 每个 spawn 子进程重执行 `__main__` 时把整个 CLI
  重导入一遍（heavy 启动 7.4 s/20 worker vs light 1.5 s）。
- [x] **Step 1 写失败测试** `test_import_does_not_load_cli`：子进程
      `python -c "import aiaomr.__main__; import sys; print('aiaomr.cli' in sys.modules)"` 断言 `False`；
      再 `test_module_runs`：`python -m aiaomr --help` 退出码 0 且 stdout 有 `usage`。
- [x] **Step 2 跑测试确认失败**（当前 `test_import_does_not_load_cli` 红）。
- [x] **Step 3 实现**：import 移进 `if __name__ == "__main__":`；`aiaomr/__init__.py` 不动。
- [x] **Step 4 回归**：`pytest tests/test_entrypoint.py tests/test_cli.py -q`；ND 冷跑 pool 前后 wall
      （`out/tmp/lead-prof/heavy_pool.py` 复跑，期望 heavy 形态 −3.8~4.5 s）。
- [x] **Step 5 报告**：`tests/test_entrypoint.py` 2 passed；`tests/test_cli.py tests/test_layers.py tests/test_packaging.py` 50 passed。**实测无性能收益**（CPython 对 `.__main__` 结尾的 spawn main 直接 return，子进程本来就不重导入 CLI；A/B read 23.08/23.09 vs 23.58/23.19 s），保留为防御性清理，建议 commit `chore(cli): 入口 import 移进 __main__ 守卫（防御性，无性能收益）`。

### Task 2（owner: page-owner）`detection_gray` 的 `np.ptp` 慢归约

- **Files**：`src/aiaomr/score/locate/page.py`、`tests/score/locate/test_page.py`。
- [x] **Step 1 写失败测试** `test_detection_gray_matches_legacy_formula`：随机 RGB + 真图 fixture，
      旧 `np.ptp(rgb, axis=2)` 结果 == 新通道式 `maximum/minimum` 结果（`np.array_equal`）；
      `test_detection_gray_mode_rgb_no_copy`：RGB 输入不再多做一次 `convert("RGB")` 拷贝
      （用输出等价断言，不测拷贝次数）。
- [ ] **Step 2 跑红**。
- [ ] **Step 3 实现**：
      ```python
      rgb = np.asarray(image) if image.mode == "RGB" else np.asarray(image.convert("RGB"))
      chroma = (np.maximum(np.maximum(rgb[..., 0], rgb[..., 1]), rgb[..., 2])
                - np.minimum(np.minimum(rgb[..., 0], rgb[..., 1]), rgb[..., 2]))
      ```
      `gray` 的 PIL `convert("L")` 保留不动。
- [x] **Step 4 回归**：`pytest tests/score/locate -q` → 582 passed（真图用例标 slow）；微基准 detection_gray 1.547→0.281 s、仅彩度 1.312→0.109 s（12×，逐位相等）。
- [x] **Step 5 报告** + commit 建议 `perf(locate): detection_gray 彩度改通道式归约（逐位等价）`（已报 Lead，待 sha 门）。

### Task 3（owner: skeleton-owner）skeleton 链 uint8 灰度 + 每页 (arr, cut) 缓存

- **Files**：`src/aiaomr/score/locate/skeleton.py`、`src/aiaomr/score/skeleton_cv.py`、
  `src/aiaomr/score/locate/staff/numbers.py`、`src/aiaomr/cli/stage_skeleton.py`、
  `tests/score/test_skeleton_cv.py`、`tests/corpus/test_skeleton_cv.py`（只加等价测试，不改断言）。
- **现状**：`gray()` float32（139 MB/页）+ 每次 `_count_glyph` 重算 `page_cut`；一次 run 整页转换 14 次。
- [ ] **Step 1 写失败测试**：`test_gray_uint8_matches_float32`（同一真图：uint8/float32 两种
      `gray` 下 `page_cut` 相等、`read_printed_measures`/`detect_multirest`/`read_printed_chain`
      逐字段相等）；`test_page_facts_cache_single_conversion`（monkeypatch `gray` 计数：一页在一次
      skeleton 阶段只转 1 次）。
- [ ] **Step 2 跑红**。
- [ ] **Step 3 实现**：`gray()` 改 `dtype=np.uint8`；在 `read_skeleton_cv` 内建每页
      `dict[page_number] -> (arr, cut)`，`detect_multirest`/`read_printed_measures`/
      `_apply_printed_multirest`/`read_printed_chain` 消费同一份；`numbers.read_printed_chain`
      加可选 `facts=` 参数（默认 None 时保持旧行为）。注意 `numbers.py` 已 353 行，改动
      ≤400 行预算；超了就先拆 facade。
- [ ] **Step 4 回归**：`pytest tests/score/test_skeleton_cv.py tests/score/locate/staff -q`；
      `skeleton.json` / `printed-chain.json` 逐字段 + 花火页 1 `printed` 24/24 + golden sha。
- [ ] **Step 5 报告** + commit 建议 `perf(locate): skeleton 链整页灰度改 uint8 并每页只算一次`。

### Task 4（owner: read-pipeline-owner）裁片渲染：先做精确等价微改（灰度优先降级为 T4b）

- **Files**：`src/aiaomr/measure/crop_plan.py`、`tests/measure/test_crop_plan.py`。
- **实测修正（2026-11-09）**：grayscale-first 与现状**不是** ±1 灰度级差——真实页是 RGBA 且带抗锯齿彩边，
  81/81 裁片有差（0.2207% 像素、max 25 级），会让 `tab-geometry.json` sha 变（1 个 block x 偏 0.38px）。
  故本轮只做**删两次同 mode `convert("RGB")`**（81/81 逐像素/逐字节等价，−99ms）；
  grayscale-first（−1490ms/81 张）单独立 **T4b**，走行为门。
- [x] **Step 1 写失败测试** `test_geometry_crops_are_grayscale_first`：geometry 链内存裁片
      与现状"RGB 渲染后转 L"逐像素相等（容差 0）；`test_model_crops_still_rgb`：`plan()`
      （模型路径）输出 PNG 仍是 RGB 且像素不变。
- [ ] **Step 2 跑红**。
- [ ] **Step 3 实现**：`plan_in_memory` 用 `page_image.convert("L").crop(...).resize(...)` 生成灰度数组；
      `_render_spec_image` 保留给模型路径；删同 mode 的 `convert("RGB")`。
- [x] **Step 4 回归**：`pytest tests/measure/test_crop_plan.py tests/test_cli.py -q` → 46 passed；81/81 裁片逐像素/逐 PNG 字节相等，渲染 −145 ms；
      geometry 模式裁片 PNG 仍 0 张；golden sha（rhythm/tab/judgements/gp5）。
- [x] **Step 5 报告** + commit `perf(measure): 去掉 geometry 裁片同 mode 的 RGB 拷贝（像素等价）`。

### Task 5（owner: Lead）audit 先查 alphaTab 可用性

- **Files**：`src/aiaomr/writers/audit.py`、`src/aiaomr/cli/stage_output.py`、`tests/writers/test_audit.py`。
- [x] Step 1 写失败测试：alphaTab 不可用时 `audit()` 不启动 node 子进程（mock `subprocess.run`
      断言未调用）且返回"不可用"语义不变；可用时仍正常调用。
- [x] Step 2 跑红；Step 3 实现（spawn 前检查 `ALPHATAB_PATH` 候选文件存在性）；
- [x] Step 4 回归 `pytest tests/writers tests/test_cli.py -q`（15 passed / 2 skipped）；Step 5 报告 + commit
      `perf(writers): audit 先检查 alphaTab 再起 node`。

### Task 6（owner: page-owner，blocked_by Task 2）PageProfile 复用 locate 页级事实

- **Files**：`src/aiaomr/score/locate/preprocess.py`（新增 `PageFacts` + `page_facts()`）、
  `src/aiaomr/score/locate/page.py`（`locate_page` 产出 facts）、`src/aiaomr/score/route.py`
  （`PageProfile.measure(..., facts=None)` / `_measure_page` 消费）、`src/aiaomr/cli/stage_locate.py`、
  `tests/score/locate/test_pagefacts.py`（新建）、`tests/score/test_route.py`。
- [x] Step 1 写失败测试：`test_profile_with_facts_matches_recompute`（同一页：`summary()` 逐字段相等）；
      `test_page_facts_reuse_line_runs_and_extents`（monkeypatch 计数，profile 不再重算）。
- [ ] Step 2 跑红。
- [ ] Step 3 实现：`PageFacts(arr, cut, dark, line_runs_result, ink_extents_result, color)`；
      `locate_page` 构造并随 `locate()` 返回（或存 `page.__dict__`——二选一并写注释）；
      `PageProfile.measure` 接受 `facts_by_page`，缺失时回落重算（降级语义不变）。
- [ ] Step 4 回归：`pytest tests/score/locate tests/score/test_route.py -q`；route 事件 profile 逐字段；
      golden sha + alarms。
- [x] Step 5 报告 + commit `perf(locate): PageFacts 页级事实 + PageProfile 复用`（3bf7d1b；stage_locate 接线留给 T7/T8 一起提交）。

### Task 7（owner: page-owner，blocked_by Task 6）warm 路径缓存画像与号链

- **Files**：`src/aiaomr/cli/stage_locate.py`、`src/aiaomr/cli/geometry_cache.py`（或新增
  `cli/locate_cache.py`，优先复用 geometry_cache）、`tests/test_cli.py`（`test_resume_reads_back_*`）。
- [ ] Step 1 写失败测试：`test_resume_reads_printed_chain`（第二次 `--resume` 不再调用
      `read_printed_chain`，monkeypatch 计数；读回值与计算结果逐字段相等）；
      `test_resume_reads_page_profile`（同上，`PageProfile.summary()` 逐字段）；
      `test_cache_key_invalidates_on_layout_change`（改 pageset 后不复用）。
- [ ] Step 2 跑红。
- [ ] Step 3 实现：`printed-chain.json` 增加 `inputSha256/layoutKey/version` 字段（读旧文件无字段→当没有）；
      `page-profile.json` 同键；命中时不解码页图（懒 `Image.open` 尺寸）；配套修正 F17
      `_strip_of` 不得把整页解码拉回（若拉回则记录 warning 并保留解码）。
- [ ] Step 4 回归：`pytest tests/test_cli.py -q`；warm 墙钟（`--resume` 二次）目标 ≤2.0 s；
      两次 warm 的 judgements/rhythm/gp5 sha 全等。
- [ ] Step 5 报告 + commit `perf(cli): warm 复用画像与印刷号链缓存`。

### Task 8（owner: page-owner，blocked_by Task 7）preprocess 解码复用

- **Files**：`src/aiaomr/cli/preprocess.py`、`src/aiaomr/cli/stage_locate.py`、
  `tests/test_cli.py`（或 `tests/score/test_preprocess.py`）。
- [ ] Step 1 写失败测试：干净页 preprocess 解码后的图被 locate 复用（monkeypatch `load_page`
      计数：一次 run 每页只解码一次）；`preprocess` 耗时写入 `metrics.json`（不发事件，符合 PP-05）。
- [ ] Step 2 跑红。
- [ ] Step 3 实现：`ctx.preloaded_images`（失败/不适用时回落按路径解码）；`stage_locate` 优先用；
      计时挂到 metrics（见 Task 10 的计时接口）。
- [ ] Step 4 回归：四曲干净页 16 artifact sha 不变；golden sha + alarms。
- [ ] Step 5 报告 + commit `perf(cli): preprocess 解码结果供 locate 复用`。

### Task 9（owner: read-pipeline-owner）父进程 plan/TAB 与几何池重叠

- **Files**：`src/aiaomr/cli/stage_read.py`、`src/aiaomr/score/rhythm_second_opinion.py`、
  `tests/test_cli.py`、`tests/score/test_rhythm_second_opinion.py`。
- [x] Step 1 写失败测试：`test_geometry_pool_overlaps_parent_work`（假 payload：父进程 plan/TAB
      与池并发，总墙钟 < 串行之和且结果逐字段相等）；`test_pool_error_still_raises_before_build`。
- [ ] Step 2 跑红。
- [ ] Step 3 实现：`_geometry_rhythms` 拆出 `submit`→future，父进程依次做 `_plan_tasks`/
      `_geometry_slides`/`_tab_evidence`，最后 `future.result()`；worker 数随 P0-1 后改
      `min(len(payloads), max(2, cpu*3//4))`；事件顺序/异常语义不变。
- [x] Step 4 回归：`pytest tests/test_cli.py tests/score/test_rhythm_second_opinion.py -q` → 54 passed（提交快照独立 worktree 复验 69 passed）；
      events seq 连续 + `run.finished` 一次；golden sha；冷跑 A/B（同负载）。
- [ ] Step 5 报告 + commit `perf(read): 几何 CV 池与父进程准备重叠`。

### Task 10（Lead）§12 预算观测：墙钟/峰值内存 + stages 补全

- **Files**：`src/aiaomr/cli/stage_output.py`（metrics 写入处）、`src/aiaomr/cli/run.py`
  （`run.finished` 增字段）、`tests/test_events.py`、`tests/test_cli.py`。
- **约束**：spec §12 的 20 s / 1.5 GB 是 **WARN 不阻断**；不新增事件类型（字段加在
  `run.finished` / `metrics.json`）；干净页 preprocess 仍不发事件（PP-05）。
- [ ] Step 1 写失败测试：`metrics.json` 含 `wallMs`/`peakMemoryMb`/`stagesMs.preprocess`；
      `run.finished` 含 `wallBudget: {limitMs: 20000, exceeded: bool}`；超预算不改退出码。
- [ ] Step 2 跑红；Step 3 实现（`tracemalloc` 峰值或平台 RSS 采样，二选一，注释写清口径）；
- [ ] Step 4 回归 `pytest tests/test_events.py tests/test_cli.py -q`；Step 5 报告 + commit
      `feat(cli): 记录墙钟/峰值内存与 preprocess 阶段耗时（只 WARN）`。

### Task 11（Lead）集成验证与收口

- [ ] 全量 `pytest -q`（0 failed；`-m "not slow"` 记录）+ `tools/code_health.py`（0 违规）+
      `tests/test_layers.py` / `tests/test_spec_refs.py`。
- [ ] ND golden sha（judgements/rhythm-geometry/tab-geometry/gp5）+ alarms 32；六兆年离线回放四 sha
      + alarms 130（若 replay 可用）。
- [ ] 计时（空载或标注负载）：ND cold 整跑/read/locate/skeleton、warm 整跑；`out/tmp/lead-prof/heavy_pool.py`
      复跑记录池启动；目标 cold ≤22 s、warm ≤2.0 s。
- [ ] 更新本计划勾选框 + 执行结果；给用户报告：改动文件、测试输出、前后数字、与计划偏差；
      **不擅自 commit**（列出建议的单任务 commit message，由用户决定）。

---

## 预期收益（逐任务累加，均为同负载 A/B 口径）

| 任务 | 期望 wall 收益 | 作用面 |
|---|---|---|
| T1 入口 import 守卫 | **0（撤回，见审计 §13.9）** | 防御性清理 |
| T2 detection_gray | cold **−2.2~2.6 s** | locate + PageProfile + 号链 |
| T3 skeleton uint8+缓存 | cold **−1.9~2.3 s** | skeleton + 号链 |
| T6 PageProfile 复用 | cold **−1.6~1.8 s** | locate |
| T7 warm 缓存 | warm **−4.0~4.1 s**（cold 0） | warm locate |
| T8 preprocess 复用 | cold **−0.76 s** | preprocess→locate |
| T4 裁片灰度 | cold **−1.2 s** | read 父进程 |
| T9 父/池重叠 | cold **−3~5 s** | read |
| T5 audit 检查 | cold/warm **−0.1~0.45 s** | audit |
| **合计** | **cold 37.2 → ~24–26 s（T4b 过行为门可到 ~23 s）；warm 6.3 → ~1.5–2.0 s** | — |

## 并行与写作用域

| 批次 | 任务 | owner | 允许写 |
|---|---|---|---|
| A（并行） | T1 | Lead | `src/aiaomr/__main__.py`、`tests/test_entrypoint.py` |
| A | T2 | page-owner | `score/locate/page.py`、`tests/score/locate/test_page.py` |
| A | T3 | skeleton-owner | `score/locate/skeleton.py`、`score/skeleton_cv.py`、`score/locate/staff/numbers.py`、`cli/stage_skeleton.py`、skeleton 相关测试 |
| A | T4 | read-pipeline-owner | `measure/crop_plan.py`、`tests/measure/test_crop_plan.py` |
| A | T5 | Lead | `writers/audit.py`、`cli/stage_output.py`、`tests/writers/test_audit.py` |
| B（顺序） | T6→T7→T8 | page-owner | 见任务 Files |
| B | T9 | read-pipeline-owner | `cli/stage_read.py`、`score/rhythm_second_opinion.py`、相关测试 |
| C | T10、T11 | Lead | 见任务 Files |

**并行纪律**：不要碰别人的文件、不跑全仓库格式化、不 `git add/commit`；每个任务先写红测试；
A 批三个任务同时改不同文件，但**共享的 ND/六兆年 sha 门只在 Lead 的集成分支上跑**（避免并行跑
写 `out/` 的端到端测试）。

## 验证门（每次合入前）

- ND golden sha 全等（本轮以 Task 0 固化的 `out/tmp/perf-fix/golden/` 为准）+ alarms 32；
- 四曲干净页 16 artifact sha 不变（T3/T4/T6/T7/T8 必查）；
- 六兆年离线回放四 sha + alarms 130（replay 可用时）；
- `pytest -q` 全绿、`code_health` 0 违规、layers/spec_refs 绿；
- `events.ndjson`：`seq` 连续、`run.finished` 恰好一次、stdout 只有事件；
- 同负载 A/B 计时（本机有并发时用 min-of-3）。
---

## 执行结果（2026-11-09，进行中）

### Task 0 已固化的门（可直接复用）

- golden 目录：`out/tmp/perf-fix/golden/`（`out/bench/night-dancer` 的冷跑拷贝，`5283a1d`）。
- **确定性已验证**：同命令第二次冷跑 `out/tmp/perf-fix/det/`，`judgements.json`/`skeleton.json`/
  `printed-chain.json`/`.gp5` 逐字节相等；`pageset`（仅 `page.path` 因相对/绝对路径不同）、`rhythm-geometry`
  与 `tab-geometry`（仅 `layoutKey`，由 pageset 路径派生）去掉这些键后逐字段相等。
- 比较器：`.venv/Scripts/python.exe out/tmp/perf-fix/compare.py <golden> <new>`（忽略 `page.path` /
  `layoutKey`，其余含 `.gp5` 逐字节 + alarms 32）。**后续所有任务用它做 ND 门。**
- 注意：一次冷跑曾因 OpenCV worker `Insufficient memory`（10.9MB 分配失败）退出，重跑即过；
  说明 20 worker 的峰值内存/提交额度确实吃紧（对应 §12 内存 WARN 未实现那条）。
- `--resume` 与直接重跑：`--resume` 复用 pageset/skeleton/measures；**不带 flag 直接重跑会重算
  phases 且在模型模式下重新计费**（spec §2.10/§7.1.4 说两者等价，实现不符——本轮不改，单独立项）。

### Task 1（完成）

- 改动：`src/aiaomr/__main__.py`（import 进守卫）；新增 `tests/test_entrypoint.py`。
- 测试：`pytest tests/test_entrypoint.py -q` → 2 passed；`test_cli/test_layers/test_packaging` → 50 passed。
- 待集成时用 `out/tmp/lead-prof/heavy_pool.py` 同负载 A/B 复核池启动收益。

### Task 5（完成）

- 改动：`src/aiaomr/writers/audit.py`（新增 `DEFAULT_ALPHATAB` + `_alphatab_available()`，不可用时不 spawn node）；
  新增 `tests/writers/test_audit_precheck.py`。
- 测试：precheck 2 passed；`pytest tests/writers -q` → 15 passed / 2 skipped。
- 预期：无 alphaTab 的机器上每次 run/audit 省 0.1–0.4 s；`tests/` 里约 26 次 node 调用相应减少。
### Task 4b（后续，行为门）裁片灰度优先渲染

- **Files**：`src/aiaomr/measure/crop_plan.py`、`tests/measure/test_crop_plan.py`、必要时 `docs/detectors.md`。
- **证据（crop-owner 2026-11-09）**：灰度优先 81 张 2655→1165 ms（−1490 ms）；但 81/81 裁片像素有差
  （285999/129.6M = 0.2207%，max 25 级；把裁片先去色成 R=G=B 后 0 差异 → 差异全来自彩色抗锯齿边）。
  下游（ND 81 真实裁片）：TAB 机器标签 352/352、suspects/abstained/classes 相等；1 个 block x 偏 0.38px；
  `tab-geometry.json` sha 必然变；ink_mask 阈值不变、504/129.6M 掩码像素翻转（≤0.0031%）。
- **门（比等价批更严）**：四曲 e2e 的 `judgements.json`/`.gp5`/`rhythm-geometry.json` 逐字段或 sha 全等；
  `tab-geometry.json` 允许坐标级 diff 但必须证明"读数不变"（labels/suspects/块值逐项相等）；
  class-5 页 1 指标不变（string_fret 88/88、bars 51/51、barErrors 0）；真实 key 门不在本轮。
- **收益**：cold read −1.2~1.5 s；同时砍掉 81×4.8 MB≈389 MB RGB 驻留。
### Task 2/3/4A（完成，Phase A）

- T2（page-owner）：`detection_gray` 彩度改通道式；`pytest tests/score/locate` 582 passed；
  微基准 detection_gray 1.547→0.281 s、仅彩度 1.312→0.109 s（逐位相等）。
- T3（skeleton-owner）：`gray()`→uint8 + 每页 `(arr,cut)` 缓存（skeleton/numbers/stage_skeleton）；
  491 passed 28.10 s；`read_skeleton_cv` 2.265→0.559 s、`read_printed_chain` 0.924→0.606 s
  （传 facts 0.091 s）；逐字段等价；code_health 0 违规。
- T4A（crop-owner）：只删 `_render_spec_image` 两处同 mode `convert("RGB")`；46 passed；
  81/81 裁片逐像素/逐 PNG 字节相等，渲染 −145 ms。灰度优先（−1490 ms）降级为 T4b（行为门）。
- **Phase A 集成门（Lead，ND 冷跑 `out/tmp/perf-fix/afterA/`）**：
  - 墙钟 **31.63 s**（基线 37.16 s；其中 locate 6.56→3.47、skeleton 3.05→0.70，read 仍 ~24.0）；
  - `compare.py golden afterA` → **PASS**（pageset/judgements/skeleton/printed-chain/rhythm-geometry/
    tab-geometry/`.gp5` 全等，alarms 32）；
  - 结论：T2+T3 合计 −5.5 s，符合预期；T1 无收益已撤回（审计 §13.9）。
### Task 6（完成，2026-11-09 下午）

- 方案：`PageFacts`（arr/cut/dark/line_runs/ink_extents/color）放 `locate/preprocess.py`，`locate_page` 用
  `object.__setattr__` 挂到 Page 私有属性（`locate()` 二元组签名不变、`pageset.json` 不含）；
  `route.PageProfile.measure(..., facts)` 命中时不重算；`stage_locate` 传 facts 并在 finally 释放。
- 实测：`PageProfile.measure` 1.640 → 0.724 s（−0.916 s）；facts 增量串行 1.111 s CPU、locate 池内
  0.413 s wall → **净 −0.503 s/run**（比审计估的 −1.7 s 小：T2 之后 detection_gray 已便宜，facts 还新增
  color_ratio 等计算）。`PageProfile.summary()` 12 字段逐一相等；`pageset` 逐字段、`pageset.json` 无
  `_page_facts`。
- 回归：628 passed（`tests/score/locate`+`test_route`+`test_preprocess`）；`code_health` 本任务文件 0 违规。
- 提交：3bf7d1b（仅 core；`stage_locate.py` 接线随 T7/T8 提交）。
### Task 9（完成，2026-11-09 下午）

- 实现：`submit_geometry()->_GeometryJob` / `collect_geometry` / `abort_geometry`；`geometry_by_measure`
  保留为同步包装（verify/corpus 用）；worker 改 `min(tasks, max(2, cpu*3//4))`=14；`_tab_evidence` 拆成
  两段（pass1 与 plan/slides 一起与池重叠，collect 后再 pass2）；`_fill_hints`/`_geometry_slides` 下沉
  `cli/bridges`（`fill_read_hints`/`detect_slides`，别名 re-export 保 monkeypatch 名），stage_read 回到 396 行。
- A/B（ND `--until read`，stub 回放）：HEAD min **27.66 s** → 新 min **23.75 s（−3.9 s，−14%）**；
  同负载插队对 **−5.6 s**；内部：submit 0.7–1.2 s、plan 3.9–4.0 + TAB pass1 5.4–6.2 与池重叠、
  collect 只等 11.1–12.4 s（旧：plan 2.5 + 等池 21.3–22.1 + TAB 3.8–4.2 串行）。
- 等价：rhythm-geometry/tab-geometry/pageset/skeleton/printed-chain/input sha 全等；geometry 模式 0 张
  裁片 PNG；events seq 连续、`run.finished` 恰好一次；code_health 0、layers/spec_refs 15 passed。
- 提交：`67123da perf(read): 几何 CV 池与父进程准备重叠`；并用独立 worktree 对提交快照复验
  `tests/test_cli.py + test_rhythm_second_opinion.py + layers + spec_refs` → 69 passed。
---

## Phase B 结果（2026-11-09 下午）

### T7 + T8（完成，提交 5eecf24）

- 实现：`page-profile.json` / `printed-chain.json`（含 entries）按 `inputSha256+layoutKey+version` 落盘；
  `--resume` 双命中不重算、页图懒解码；`preprocess` 解码结果挂 `ctx.preloaded_images` 供 locate 复用；
  干净页 preprocess 耗时只进 `metrics.stagesMs.preprocess`，不发事件（PP-05，实测事件流 0 条）。
- **warm：6.30 → 2.44 / 2.67 s**（两次），stages locate 16ms / read 516–593ms / write 32ms / audit 78ms；
  两次 warm 产物 sha 相同；冷跑 `compare.py` 对 golden **PASS**（judgements/rhythm/tab/pageset/skeleton/
  printed-chain 语义全等、gp5 逐字节、alarms 32；printed-chain 新增缓存信封已加入比较器忽略集）。
- 残差：read 里 ~0.47 s 是 F17（`crop_plan._strip_of` 在 render=False 时仍把 4 页解码拉回）→ 修掉后
  warm ≈1.9–2.0 s；另 ~1.8 s 是 import/启动（P1-8 未做）。
- 提交快照用独立 worktree 复验：`test_cli + test_locate_resume + test_preprocess + test_crop_plan +
  layers + spec_refs + code_budget` → 91 passed / 2 skipped。

### T6/T9 已在前面提交（3bf7d1b / 67123da）

- T6：PageFacts 复用，PageProfile.measure 1.64→0.72 s，**净 −0.5 s**（facts 增量 0.41 s wall）。
- T9：池/父重叠 + worker 14，read min **27.66→23.75 s（−3.9 s，同负载对 −5.6 s）**。

### 冷跑计时状态

Phase B 集成时机器有 ~65% 外部负载，冷跑复测 35–39 s 不可用；T9 A/B（负载 27–28%）是可信口径
（read 23.75 s）。**待空载复测冷跑总账**（预期 37.2 → ~25–27 s）；本项不阻塞后续任务。

---

## Phase D：依赖放开后的优化（2026-11-09 用户授权）

用户授权放开依赖白名单。三条登记位已同步：`pyproject.toml`、`AGENTS.md` 红线、`docs/spec-v3.md` §1.4
（提交 e20a961）。约束保留：GPU 禁用、AGPL 禁用、litellm 类网关禁用；重依赖**必须懒加载**、缺包回落。

可行性实测（`out/tmp/perf-fix/numba_probe.py`、scipy FFT 探针）：

| 依赖 | 许可证 | 实测 | 结论 |
|---|---|---|---|
| **imagecodecs** | BSD-3 | 34.8MP PNG 解码 **246→119 ms（2×）**；import 306 ms（必须懒加载） | **T12 直接做**：冷跑省 0.3–0.6 s |
| **numba** | BSD-2 | `runs` 逐行 15.2→1.8 ms（8.4×）、纵向行程 49.5→6.3 ms（7.9×）；首次编译 1.45 s、缓存后首次调用约 2.0 s（含 import 1.2 s/进程） | **T13 先做原型**：只在 worker 内懒加载 + `cache=True`，必须 e2e A/B 证明净收益；成功后可考虑 T14 |
| **scipy** | BSD-3 | `ndimage.label` 10.9→7.4 ms；`distance_transform_edt` 110 ms；`scipy.fft` 单模板 ~81 ms vs cv2 27 ms；import 0.46–1.3 s | **T15 只做 R&D**：Chamfer/距离表替代 matchTemplate 的可行性；短期不进产品 |
| psutil | BSD-3 | import 88 ms | **不引入**：内存 WARN 用 stdlib（ctypes/resource）实现更划算 |

### T12（page-owner）imagecodecs 懒加载解码

- Files：`src/aiaomr/score/locate/page.py`、`src/aiaomr/cli/preprocess.py`、测试。
- 做法：`load_page`/`load_page_image` 优先 `imagecodecs.png_decode`（懒 import，失败回落 PIL）；
  输出必须与 PIL 路径**逐像素相等**（RGBA→RGB→L 全链路），否则停手。
- 门：四曲 16 artifact sha；ND/六兆年三/四 sha；冷跑同负载 A/B；warm 不触发 import。

### T13（skeleton-owner）numba JIT 原型（R&D，可放弃）

- 不改产品代码：写 `out/tmp/numba-proto/` 探针，把 2–3 个热点 Python 循环（逐行 runs、纵向行程、
  glyph 扫描）换成 `@njit(cache=True)`，monkeypatch 后跑 ND `--until read` 同负载 A/B。
- 判据：端到端 wall 净收益 ≥0.8 s 且逐字段输出相等才进入产品化；否则记录负结论。
- 产品化前置：惰性导入、缺包回落、每 worker 编译/缓存成本测量、代码预算。

### T14（R&D，gated on T13）线程池替代进程池

- numba `njit` 释放 GIL、cv2/numpy 大操作也释放 GIL；若 T13 证明 Python 级循环不再是瓶颈，
  可以评估线程池：省掉 spawn 启动（1.5–2.2 s）与 PNG payload（编解码 ~0.4 s），页面数组可共享。
- 高风险：需要全量等价门；仅作探索，不承诺。

### T15（R&D）scipy 距离表 / Chamfer 匹配

- 用 `scipy.ndimage.distance_transform_edt` 做 weighted Chamfer 模板打分（Audiveris HEADS 思路，
  AGPL 代码不可用、只借思路），对比 `matchTemplate` 的 630 次/系统开销；必须过四曲 + 画廊门。
### F17（完成，提交 86858e1）

- 方案（比计划更简单，已确认）：`_strip_of(render=False)` 只按几何算
  `strip_width=max(1, round(headerX1)-round(headerX0))`，不做 PIL `crop()`（crop 会先 `load()` 整页）；
  `_task_spec` 的 `has_strip` 改成 `part_index>1 and strip_width>1`（与旧 `strip_image is not None` 等价）。
  **没有**读 `crops.json` manifest：strip 宽度是纯几何量，manifest 里的 stripPx 是缩放后值，反推 scale
  反而有循环依赖；等价性用「tasks `model_dump()` 逐字段 + `crops.json` 逐字节相等」证明，比读回更强。
- 实测（ND `--resume`，干净配对）：read 阶段中位 **515 → 78 ms（−437 ms，−85%）**；进程墙钟
  **2.05/1.96 → 1.48/1.53 s，两次都 ≤2.0 s 目标**；warm 产物全 sha 相等（ir.json 仅 outDir/generatedAt）。
- 提交快照独立 worktree 复验：`test_crop_plan + test_cli + test_locate_resume + layers/spec_refs/code_budget`
  → 80 passed。
---

## Phase E：数据与缓存优化（2026-11-09，审计 §13.12）

数据结论（15,974 条已录调用）：prompt 前缀缓存**中位命中 84.2%**（98.5% 调用有命中），
不要再动 prompt 结构。新机会按收益排序：

### T16（page-owner，task-15）印刷号链接 PageFacts

- `read_printed_chain(..., facts=)` 已在 T3 留好（传 facts 0.924→0.091 s），`stage_locate._printed_chain`
  仍走旧路；接线后 locate 冷跑 **−0.6~0.83 s**。逐字段等价门。

### T17（crop-owner，task-14）TAB 两遍链共享 `_prepare_task`

- pass1/pass2 对同一裁片重复 `scan_blocks/glyphs/normalize`；上一轮实测去重 **−1.20 s wall**。
  run 内存记忆化（不落盘、不加缓存版本），`tab-geometry.json` 逐字段相等。

### T18（Lead）`calls/` 响应复用 + 普通重跑幂等（spec §8.1/§7.1.4）

- **真 provider 从不读 `calls/<callId>.resp.json`**：普通重跑/`--force read` 会重新付费。实现：请求前
  查 `calls/` 命中即复用 content/usage、计 0 成本、发事件；这是 spec 明文要求，也是唯一同时省钱和
  2–5 s/次网络等待的缓存项。模型模式一次 31–54 次调用，收益按曲目算。
- **`--resume` 门槛**：`pageset/skeleton/page-profile/printed-chain` 只在 flag 下命中；spec §2.10/§7.1.4 说
  "直接重跑同名命令 = --resume"。改成幂等键命中（`inputSha256+layoutKey+版本`）后普通重跑 ~25 s → ~2 s。
  **前置**：给 `rhythm-geometry.json` 补 detector 版本（现在只有 sha+拍号+layout，改检测器不会失效）。

### T19（后续）class-5 `class5-align.json` 读回

- `stage_input` 只写不读；`--resume` 命中时跳过 `align_frames`（4 帧 1.21–1.53 s）。只有第 1 页样本，
  先做页级、整曲不承诺。

**不建议**：自举字形库跨曲共享、`rhythm-geometry` 跨曲复用、给 prompt 前缀加字段（缓存已 84% 命中）。
---

## Phase D/E 执行状态（2026-11-09 傍晚）

### T12（完成，提交 4e7234d）

- `load_page`/`load_page_image` 优先 `imagecodecs.png_decode`（函数内 lazy import，缺包/失败回落 PIL）；
  真图 RGB 与 L 全链路逐像素相等；启动链不 import imagecodecs（测试守住）。
- 提交快照独立 worktree 复验：`test_page + test_preprocess + test_cli + layers + code_budget`
  → 104 passed / 2 skipped。冷跑 A/B 待空载补测（预期 −0.3~0.6 s）。

### T13（完成，**负结论**，不改产品代码）

`out/tmp/numba-proto/` 证据（14 worker、ND `--until read` A/B）：

| 项 | 数据 |
|---|---|
| 可 JIT 的 Python 循环（真实 ND 27 系统） | 合计约 **12% 串行 CPU**；最大单点 `_local_maxima_sparse` 9.6%（2430 次/run），`column_candidates` 1.0%、`candidate_mask` 1.1%、`page_thickness` 0.2%；matchTemplate 72% 是 cv2 C 代码 |
| 微基准（逐元素全等） | `_local_maxima_sparse` 3.0×、`column_candidates` 13.3×、`page_thickness` 9.7×、`candidate_mask` 1.4× → **wall 节省上限 1.25 s**（低负载折算 ~0.97 s） |
| worker 启动（14 worker，cache 预暖） | base 2.80 s → import numba **5.87 s（+3.07）** → JIT 首次调用 **9.61 s（+6.81）**；单进程 import 798 ms |
| worker 内存 | 每个 29 → 55 → **106 MB（+77 MB）**，15 worker ≈ **+1.17 GB**；A/B 期间 2 次 run 因内存不足 exit=1 |
| read A/B | head min **22.05 s**；staff_cold 36.0 / staff_warm 34.7 / focal 30.5 / tab_warm 23.9 s——全部更差或持平；配对轮 staff +5.64、focal +7.36/+3.21 s，方向一致 |
| 等价性 | **成功 run 与 head 的 pageset/skeleton/rhythm-geometry/tab-geometry 逐字段全等**（此前记录的 focal "不等" 是比较脚本取了 OOM exit=1 的未完成产物，已更正） |

**结论：numba 在「Windows spawn + 14 进程池」架构下不产品化**——可 JIT 部分只占 12% CPU、上限 1.25 s，
而 worker 启动 +6.81 s、内存 +1.17 GB、且 A/B 造成 OOM；行为等价没问题，否决纯因成本。
`perf` extra 保留给 R&D；几何 CV 继续走 cv2/C 层（模板裁剪、两级扫描）。
仅当 T14 线程池/常驻 worker 使 numba 只 import 一次时再重评。

### 仍待办

- T16（task-15，page-owner）：印刷号链接 facts，locate 冷跑 −0.6~0.83 s
- T17（task-14，crop-owner）：TAB 两遍链共享 `_prepare_task`，cold read −0.5~1.2 s
- T18（Lead）：`calls/` 响应复用 + 普通重跑幂等（spec §8.1/§7.1.4）
- T14/T15 R&D 暂缓；冷跑总账待空载复测
---

## Phase E 执行结果（2026-11-09 傍晚）

### T16（完成，8b74e21）印刷号链接 plain-L 页级事实

- 关键口径修正：`read_printed_chain(facts=)` 的契约是 `skeleton.page_region` 的 **(plain L, page_cut)**，
  **不是** `PageFacts.arr`（detection_gray）；实测 gallery 页两者差 24,111/34.8M 像素、ND 链条目不等，
  按字面接会破等价门。实现改为 `stage_locate._chain_facts` 用 `page_region` 在 4 线程小池并行构建。
- 实测：号链段 0.623→0.314 s（另一组干净测量 1.203→0.562 s），**net −0.3~−0.6 s**；完整 locate
  2.507→2.385 s（几何 CV 段噪声大）。
- 等价：gallery 真图 entries/report/grid 与旧路逐字段相等；ND `printed-chain.json` 的 chain/gridUncertain
  对 golden 逐字段相等（trusted/values 81/81、grid 4、entries 118）。
- 顺带在 `numbers.read_printed_chain` docstring 注明口径（99a1a42）。

### T17（完成，6b2d5c6）TAB 两遍链共享 `_prepare_task`

- `read_tab_facts(..., prepared)` run 内记忆化（callId→prepare 结果，含 None；不落盘/不加版本）；
  `stage_read` pass1/pass2 共用；bridges 只在目标函数签名支持时透传（避免改 test_cli 的 4 参替身）。
- 实测：pass2 `collect_tab_facts` **1447–1572 → 463–502 ms（−1.0~1.1 s CPU）**；
  **冷跑 `--until read` 墙钟无可测收益（20.5/22.3→20.9/21.3 s）**——T9 重叠把父进程 TAB 藏在池关键路径后，
  省下的时间变成更长的 collect 等待。收益只在 TAB 链处于关键路径时体现：几何缓存命中 + 强制 TAB miss 的
  隔离口径 read 中位 **11.36→7.65 s**（model/hybrid 读、warm TAB miss 场景）。
- 等价：两口径 sha 全等 + labels/suspects 逐字段相等。

### T18a（完成，d2d45f5）`calls/` 响应回放（spec §8.1）

- `DeepSeekClient.read` 先构请求体，再查 `calls/<callId>.{req,resp}.json`：仅当 **payload + promptVersion +
  schemaVersion + model 全等**才回放（repair 重试 suffix 变化自然 miss，不会把旧回复当新答案）。
- 回放返回 `cached=True`、`usage={}` → `CostGuard` 不计费；**没有 API key 也能复跑已录曲目**。
- 测试：providers 15 passed（新增 4 条：命中回放、payload 变化 miss、无 key 回放、空内容不复活）；
  相关回归 `tests/test_locate_resume + locate/staff + measure + providers` 642 passed。

### Phase E 仍待办

- **T18b**（Lead）：去掉 `--resume` 门槛的幂等命中（pageset/skeleton/profile/chain），前置：给
  `rhythm-geometry.json` 补 detector 版本
- **T19**：class-5 `class5-align.json` 读回
- 冷跑绝对总账空载复测 + 全量 pytest/code_health/golden 终门
### 集成门（2026-11-09 傍晚，提交 ecd06c3）

- 提交快照独立 worktree 复验：`test_cli + test_locate_resume + measure + providers + locate/tab +
  layers + spec_refs + code_budget` → **311 passed**（numbers.py docstring 曾把文件顶到 401 行，
  已压回 400，见 ecd06c3）。
- ND 冷跑（`out/tmp/perf-fix/afterE/`，load ~48% 外部负载，**绝对值不可用作终值**）：
  wall 36.4 s，stages locate **2.98** / skeleton 0.92 / read 27.52（CV 池受负载抬高）/ preprocess 2.73。
- warm（`--resume` 二次，同负载）：**2.28 s**（低负载口径 1.48–1.53 s）。
- **golden 等价门 PASS**：pageset/judgements/skeleton/printed-chain/rhythm-geometry/tab-geometry/`.gp5`
  全等、alarms 32。
- 结论：功能与等价性收口；冷跑绝对数待机器空载再测一次。

### 仍待办（优先级）

1. **T18b**（Lead）：去掉 `--resume` 门槛的幂等命中 + 给 `rhythm-geometry.json` 补 detector 版本
   （普通重跑 ~25 s → ~2 s，spec §2.10/§7.1.4）
2. **T19**：class-5 `class5-align.json` 读回（class-5 warm −1.2~1.5 s）
3. 冷跑空载终测 + 全量 pytest 收尾
### T18b（完成，22424ee）普通重跑 = `--resume`（幂等键命中）

- `pageset.json`/`skeleton.json` 正文格式不变，顶层加 `_cache` 信封：
  pageset = `version + inputSha256 + preprocessKey`；skeleton = `version + inputSha256 + layoutKey + preprocessKey`；
  `preprocessKey` = `PREPROCESS_VERSION + 逐页 ops/尺寸 sha`（无 manifest 记 "none"）。
- `stage_locate`/`stage_skeleton` 去掉 `--resume` 门；`--force locate/skeleton` 仍强制重算；
  `stage_input` 幂等命中时置 `ctx.args.resume=True`（spec §2.10「重跑=resume」）→ preprocess 不解码、
  read 复用已付 measures（未改 preprocess.py）。
- 缺信封/版本不符/键不符/JSON 坏/正文校验失败 → 当没有缓存（旧格式自然重建）。
- **e2e（ND 真实 4 页，外部负载 ~44%）**：冷跑 **27.5 s** → 普通重跑 **1.5 s** → `--resume` **1.49 s**；
  事件流：重跑只有 `locate.cached` + `skeleton.cached`、无 preprocess 事件；`--force locate/skeleton`
  语义正常（page-owner 实测 6.68/2.95 s）。
- **golden 等价门 PASS**（pageset/skeleton 比较器已忽略 `_cache` 信封；judgements/rhythm/tab/
  printed-chain/`.gp5` 全等、alarms 32）；冷跑与重跑产物 sha 全等。
- 提交快照独立 worktree 复验：`test_cli + test_locate_resume + test_idempotent_rerun + test_preprocess +
  measure + layers/spec_refs/code_budget` → 238 passed / 2 skipped。

### 当前冷跑口径

- 基线 37.16 s → **27.5 s（负载 44%）**；空载终测待补（低负载预计 ~24–26 s）。
- warm / 普通重跑都到 1.5 s 量级。

### 剩余

- T19（crop-owner 在跑）：class-5 帧对齐缓存复用
- 全量 pytest 收尾（T18b 后）、空载冷跑终测、README/current-state 性能数字同步
### T19（完成，82f7194）class-5 帧对齐缓存复用

- `class5-align.json` = 摘要正文（旧字段不变）+ `_cache` 信封（version/inputSha256/frameShas）+ `assembly`
  完整载荷；`--resume`（含 T18b 幂等命中）且非 `--force input` → 读回 `PageAssembly`，不调 `align_frames`；
  键不符/坏 JSON/旧格式 → miss 重建；命中照发 `class5.align.done`（既有字段不变，新增 cached=true）。
- 真实打上花火 4 帧 `--resume --until input`：**2.31 → 1.44 s（中位 −0.87s）**；读回与现算逐字段相等；
  回归 61 passed；class-3 行为不变。

### 最终状态（2026-11-09 傍晚）

| 指标 | 基线（10-27） | 本轮 |
|---|---|---|
| ND 冷跑 | 37.2 s | **27.5 s**（负载 44%；locate 2.19 / skeleton 0.69 / read 20.83） |
| 普通重跑（无 `--resume`） | 重算 ~25 s | **1.5 s** |
| `--resume` warm | 6.3 s | **1.49 s** |
| class-5 帧对齐 input | 2.31 s | 1.44 s |
| 全量 pytest | 978 用例 / 155 s | **1492 用例 / 345.8 s（0 failed）** |
| code_health | 0 | 0 |

已提交：`8a188a3…82f7194` 共 20+ 条（每条任务一条）；README / current-state §11 性能数字已同步。

**仍未做**：空载冷跑终测（负载一直 40–65%）、matchTemplate 模板裁剪/两级扫描重设计（`perf-cv` P0-3，
需四曲语料门）、降分辨率检测（最大杠杆，高风险）、T14 线程池 R&D、四曲 16 artifact 全门（只跑了 ND golden）。

### 政策变更（2026-11-09 晚，用户定）

GPU 由「禁用」改为**默认开启**（有可用 GPU 时加速纯几何 CV，无 GPU 静默回落 CPU，产物必须等价）：
spec §1.3/§1.4/§1.8、`AGENTS.md` 红线、`docs/plan-v3.md` §20-C 已同步更新；本计划 §Phase D 开头
「约束保留：GPU 禁用」自本日起作废（其余约束——AGPL/litellm/懒加载/缺包回落——不变）。
实施调查与任务见 [`2026-11-09-aiaomr-v3-gpu-accel.md`](2026-11-09-aiaomr-v3-gpu-accel.md)。
---

## Phase F：GPU 加速（spec §1.8，2026-11-09 用户定）

政策：GPU 默认开启、无 GPU 静默回落；只加速现有纯几何 CV；两条路径产物等价（四曲 16 artifact sha 硬门）；
依赖只进可选 `gpu` extra（MIT/BSD/Apache，懒加载、不进 CLI 启动链）；**GPU 上下文不得每个 spawn worker 各建一份**；
必须有显式关闭途径与设备可观测字段；无 GPU 的 CI 必须全绿。

### 可行性现状（Lead 探针，out/tmp/gpu-proto/）

- 硬件 RTX 3060 6GB（驱动 572.83）；CuPy 14.2.0（MIT）在 Windows 需要 `cupy-cuda12x[ctk]` 才有 NVRTC 头文件。
- 负面结论：**逐模板搬 GPU 的 FFT NCC 没有收益**（2.01s vs CPU 2.27–4.16s/90 模板）；
  `cupyx.scipy.signal.correlate2d` 更慢（76s）。瓶颈是"每个模板一次全尺寸 FFT"的算法结构，不是设备。

### G0（Lead）依赖与开关登记（探针通过后再做）

- `pyproject.toml` 加 `gpu` extra（候选 cupy-cuda12x==14.2.0，MIT；Windows 安装写 README）；
  spec §1.4/§1.3/§1.8 与 AGENTS 红线同步；`--no-gpu`/配置项登记 §2.10/§5.1；运行事件/metrics 记录设备与后端版本。

### G1（完成，正结论）批量/直接 NCC R&D 探针

- **结论：值得产品化。** ND system#0 base band（321×4152、90 模板）：GPU 全流程 **235ms**
  （H2D + fp64 积分图 + 单次 90 通道 conv + GPU local maxima + 稀疏 peak D2H）vs CPU 单线程
  `matchTemplate` 2054ms → **8.7×**（相对 matchTemplate+maxima ~12×），显存 peak 772MiB/记录 982MiB。
  端到端 `find_noteheads` 3 系统：2.62/3.00/2.64 → **0.44/0.52/0.46s（5.7–5.9×）**。
- **算法正解**：一个桶 (40,64) 零填充 + 一次 90 通道 `conv2d`（torch 探针，系统 Python torch 2.0.1+cu117）；
  cuDNN 对小通道多次调用有 80–150ms 固定成本，分组/逐模板都被否决。
- **关键口径**：cv2 `TM_CCOEFF_NORMED` 在零方差窗口（本 band 28.4% 位置）返回 DFT 噪声
  （CPU 5359 peaks 中 97.9% 是假峰）；等价门必须落在 **heads / 四曲 16 artifact sha**，
  不能要求响应图逐点相等。定义域内 maxdiff 7.4e-5、argmax/peak 全匹配；heads 逐字段全等。
- 风险：torch 2.0.1+cu117 与 venv numpy 2.2.6 ABI 不兼容（探针借系统 Python）；产品化需
  torch≥2.3+CUDA12（~2.5GB）或 CuPy 手写 kernel；deg≈17/六兆年/gallery 未复测。

### G2（gated on G1）产品化：GPU 批量符头相关

- 形态：**主进程/固定 1 个 GPU 进程**批量算 matchTemplate 响应 → 峰值候选回 CPU 池继续 stems/beams/rests 等
  （不改每 worker 建上下文的进程模型）；CPU 池 worker 数相应调整。
- 门：ND/四曲 16 artifact sha + alarms 32/130 不变；GPU/CPU 两条路径逐字段等价；`--no-gpu` 可复现 CPU 路径；
  无 GPU 机器全绿；显存与回退路径有测试。

### G3（可选）其它 GPU 热点

`page_cut`/`detection_gray`/裁片 resize/class-5 帧互相关——逐项按"传输 vs 计算"评估，不达标就不做。

### G4 CI/文档

GPU 测试 `skipif`；CI 无 GPU 全绿；README 安装/关闭说明；`docs/current-state.md` 记录设备与收益。
### G2a（cv-rhythm-auditor，task-19）CuPy-only 后端探针（避免 2.5GB torch）

- 目标：不装 torch，只用已装的 CuPy（MIT）在 ND base band 上达到 **≤683ms/band**（CPU/3），
  候选实现：`cupy.RawKernel` 分块直接卷积（一个 kernel 循环 90 通道桶）、或 `cupyx.scipy.ndimage.correlate`
  按通道分桶；分母 fp64 积分图；GPU local maxima 复刻 `_local_maxima_sparse`；稀疏 peak D2H。
- 正确性：定义域响应 maxdiff ≤1e-3、peak 与 CPU 非退化峰全匹配；heads 逐字段全等。
- **多尺度**：必须复测 deg≈35.5（class-3）与 deg≈17（class-5 video）两档，gallery/六兆年各取 1–2 band。
- 产出 report.md + 结论：CuPy 版本是否 ≥3× 且正确；若达不到，给"torch 2.5GB 是否可接受"的判断依据。
- 若 CuPy 路线 1 天内不可行，就明确回退 torch 方案（G0 里登记），不要无限拖。

### G2b（gated on G2a 选型后）产品化：GPU 批量符头相关

- 形态：单 GPU context 只在主进程/1 个专职 GPU 进程；主进程按系统算 base band peaks
  （~百条/系统、几 KB）塞进 `_read_task` payload；worker 跳过 base band scan、继续 accept/heads/ledger/stems 等；
  GPU 段（27×235ms≈6.3s）与进程池流水重叠；预计 read 几何段 18.6s→6.5–7.5s。
- 回退：无 GPU/`AIAOMR_GPU=0`/`--no-gpu` 静默走 CPU；gpu extra 懒加载、不进 CLI 启动链；
  GPU 上下文不得每 worker 建。
- 门：四曲 16 artifact sha + rhythm/tab/judgements/.gp5 sha + corpus 测试 + GPU skipif 测试 +
  无 GPU CI 全绿；确定性用两跑 sha 钉住。
---

## Phase F 状态修正（2026-11-09 晚）

用户同日发布权威计划 **`docs/superpowers/plans/2026-11-09-aiaomr-v3-gpu-accel.md`**（G1–G4），
GPU 任务编号、验收门槛与进程模型以该计划为准；本文件 Phase F 只保留 perf-fix 侧的探针结论：

- G1 探针（task-18，cv-rhythm-auditor）：**正结论**——ND base band 90 模板批量 NCC 235ms vs CPU 单线程
  `matchTemplate` 2054ms（8.7×），端到端 `find_noteheads` 3 系统 2.62/3.00/2.64 → 0.44/0.52/0.46s；
  显存 peak 772MiB；heads 逐字段全等。关键口径：cv2 在零方差窗口返回 DFT 噪声（28.4% 位置），
  等价门看 heads/四曲 sha 而非响应图逐点。
- 后端选型：G1 用 CuPy（MIT）先验证（task-19：CuPy-only 批量卷积探针，避免 2.5GB torch）；
  torch≥2.3+CUDA12 作为回退方案。
- G2 骨架（task-20，page-owner）：`score/locate/compute.py` 设备探测/静默回落 + `compute.device` 配置 +
  `--no-gpu` + `gpu.detected/gpu.fallback` 事件；无 GPU 行为 no-op。
- G3 产品化（gated on G1）：单 GPU 上下文批量 base-band 峰 → worker 跳过 base band；e2e ≥20% 才收。
