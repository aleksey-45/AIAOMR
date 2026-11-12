# AIAOMR v3 P0b 性能优化 Implementation Plan（第二批）

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** 在 P0 基础上继续压缩"父进程串行准备"与 locate：① TAB 两遍 + 滑弦结果落盘缓存（warm read 4.98s → ≤2.5s）；② locate 按页并行（7.88s → ≤4.5s）；③ 几何模式裁片内存化（不写 81 张 1.6MP PNG，cold read −~2.8s），并在等价性门通过时用原生分辨率跑 TAB 字形链（再 −3~5s）。

**Architecture:** 三条互不依赖的改动，只有 ③ 会和 ① 改同一个 `stage_read.py`，所以 ③ 排在 ① 之后（`blocked_by`）。②只动 `score/locate/page.py`（页间无依赖，可线程/进程池并行，失败降级串行）。③先做零行为风险的"裁片只留内存"，再做需要语料等价门的"原生分辨率"。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pydantic、pytest（不新增依赖）。

**Spec:** `docs/spec-v3.md`；上一批计划 `docs/superpowers/plans/2026-10-27-aiaomr-v3-p0-perf.md`；审计报告 `out/analysis/2026-10-27-结构与性能审计.md`。

## 基线（P0 完成后，空载机，NIGHT DANCER 4 页 / 27 系统 / 81 显示小节）

| 指标 | 值 |
|---|---|
| cold read / 整跑 | 25.86s / 27.58s |
| warm read / 整跑 | 4.98s / 6.74s |
| locate 冷跑 | 7.88s |
| verify | 0.015s（已复用 read pass2） |
| 全量 pytest / 快测 | 155.06s（944 passed / 4 skipped / 1 xfailed，949 用例）/ 22.06s |
| warm read 组成 | TAB 两遍 ≈6.1s + slides ≈2.6s + 页灰度/杂项 ≈0.6s（几何缓存已命中） |
| cold read 组成 | 父进程准备 ≈13s（裁片 4.7 + TAB 6.1 + slides 2.6）+ 并行 CV ≈12.4s |

## Global Constraints

- 不新增依赖；不改 `pyproject.toml` 的 runtime 依赖。
- 源文件 ≤400 行、单函数 ≤100 行、注释 ≤非空行 25%、不许跨模块私有名；`tests/test_layers.py` / `tests/test_spec_refs.py` 保持绿。
- 所有 JSON 先写临时文件再改名；缓存文件放 `out/<song>/`，键必须含 `inputSha256` + 版面指纹（`layoutKey`）+ 版本号。
- 每个缓存/并行改动都要有"命中即跳过"的可执行测试；纯行为等价改动用"旧实现参考"钉住行为。
- 并行阶段不 `git add` / `git commit`；临时脚本放 `%TEMP%` 或 `out/tmp/` 并清理。
- 不改 `docs/spec-v3.md` / 计划文件（除 Lead 更新本计划勾选）。
- 测量都要标注机器负载；几何 CV/字形的结果必须与改动前**逐字段一致**（ND `ir.json`、`rhythm-geometry.json`、报警数 32）。

## Review Focus

- **缓存陈旧导致错误复用**：TAB 字形事实依赖裁片像素与 detector 参数；键必须含版面指纹 + 版本，detector 改动时 bump 版本（本批 ③ 若改分辨率必须 bump）。
- **并行 locate 的非确定性**：页顺序、`page_index`、跨页小节编号必须与串行完全一致；异常时必须回退串行而不是半途失败。
- **内存裁片与 PNG 裁片像素不一致**：③ 的"内存化"必须复用同一 `_task_of` 产物（同 LANCZOS 参数、同 RGB→L 转换），才能保证零行为变化；原生分辨率是另一档，必须过等价门。
- **TAB 缓存与 verify 复用叠加**：① 缓存的是 pass1/pass2 与 slides；verify 复用的是 pass2 TabFacts，两者不能互相破坏（reads 不等时仍要能重算）。
- **内存峰值**：81×1.6MP float32 ≈518MB 已存在；③ 只是把 PNG 编解码拿掉，不得再把峰值翻倍（原生档更小）。

---

### Task A1: TAB 几何缓存（owner: devloop-auditor）

**Files:**
- Create: `src/aiaomr/score/tab/cache.py`
- Modify: `src/aiaomr/cli/geometry_cache.py`（`_layout_key` 提升为公共 `layout_key`；新增 TAB 缓存读写）
- Modify: `src/aiaomr/cli/stage_read.py`（命中缓存时跳过 TAB 两遍与 slides）
- Test: `tests/score/tab/test_cache.py`（新建）、`tests/test_cli.py`

**Interfaces:**
- `score/tab/cache.py`：`TAB_CACHE_VERSION = 1`；`pack_tab_facts(tab: TabFacts) -> dict`、`unpack_tab_facts(data) -> TabFacts`（`samples=[]`）、`pack_slides(dict) -> dict`、`unpack_slides(dict) -> dict`、`pack_evidence(tab1, tab2, slides) -> dict`、`unpack_evidence(data) -> tuple[TabFacts, TabFacts, dict]`（版本不符抛 `ValueError`）。序列化字段：`blocks_by_measure`、`labels_by_measure`/`machine_labels_by_measure`（`BlockValue` → `{labels,value,mute,score,margin}`）、`facts`（GlyphFact）、`counts`（DigitCountFact）、`classes`、`removed`、`abstained_blocks`、`suspects`；`samples` 不落盘。
- `cli/geometry_cache.py`：`layout_key(pageset) -> str`、`load_tab_geometry(path, input_sha, pageset) -> tuple | None`、`save_tab_geometry(path, input_sha, pageset, tab1, tab2, slides)`；缓存文件名 `tab-geometry.json`。
- `cli/stage_read.py`：`_tab_evidence(ctx, tasks) -> (tab1, tab2, slides)`：命中缓存直接返回；未命中按现流程计算并在 pass2 后保存。缓存命中时 `build_reads` 只用 tab2，warning 用 tab1/tab2 的 machine labels（现有 `unstable_measures` 语义不变）。

- [x] **Step 1: 写失败测试**：`test_pack_unpack_roundtrip`（构造含 BlockValue/GlyphFact/DigitCountFact 的 TabFacts，unpack 后关键字段逐字段相等、`samples==[]`）；`test_unpack_rejects_wrong_version`；e2e `test_second_run_skips_tab_chain`（`run_cli` 两次 `--resume`，第二次 monkeypatch `aiaomr.cli.stage_read.collect_tab_facts` 抛 AssertionError，仍 exit 0 且 `tab-geometry.json` 存在）。
- [x] **Step 2: 跑测试确认失败**（模块不存在/第二次仍调用）。
- [x] **Step 3: 实现**（原子写缓存，键 = version + inputSha256 + layoutKey；`samples` 不存）。
- [x] **Step 4: 回归**：`pytest tests/score/tab tests/test_cli.py tests/measure -q` 全绿；ND warm rerun read ≤2.5s（`--resume` 两次，标注负载）；cold 变化 ≤0.3s。
- [x] **Step 5: 报告**（文件、测试输出、warm/cold 秒数、建议 commit message）。

### Task A2: locate 按页并行（owner: structure-auditor）

**Files:**
- Modify: `src/aiaomr/score/locate/page.py`
- Test: `tests/score/locate/test_page.py`

**Interfaces:** `locate(pages: list[str], class_: int) -> tuple[PageSet, list[Image.Image]]` 签名不变；新增内部 `_locate_serial(pages)` 供测试对比；并行实现优先 `ThreadPoolExecutor`（cv2/numpy 释放 GIL），实测增益 <1.5× 再评估进程池；任何并行异常/启动失败回退 `_locate_serial`（不得改变结果）。页顺序与 `page_index` 必须保持。

- [x] **Step 1: 先测量串行组成**：每页 decode+detection_gray、`find_systems`、`find_bars` 27 次、`find_header_x1` 27 次各占多少（脚本放 `%TEMP%`）。
- [x] **Step 2: 写失败测试**：`test_parallel_locate_matches_serial`（同一输入 `locate()` 与 `_locate_serial()` 的 `model_dump()` 完全相等；用 monkeypatch 或参数强制并行路径）；`test_locate_falls_back_when_parallel_fails`（monkeypatch 线程池抛异常 → 结果仍正确）。
- [x] **Step 3: 实现**并行 + 回退。
- [x] **Step 4: 回归**：`pytest tests/score/locate tests/score/locate/staff -q` 全绿；ND locate 冷跑 ≤4.5s；六兆年 7 页 locate 实测（输入目录 `E:\Bass Guitar\AIAOMR\六兆年と一夜物語`，只跑到 locate，离线零成本）。
- [x] **Step 5: 报告**（并行方式选择依据、前后秒数、六兆年数字、建议 commit message）。

### Task A3: 几何模式裁片内存化（owner: runtime-perf-auditor，blocked_by Task A1）

**Files:**
- Modify: `src/aiaomr/measure/crop_plan.py`（`_task_of` 拆出"任务 + 裁片图像"产物；新增 `plan_in_memory(...) -> tuple[list[MeasureTask], dict[str, np.ndarray]]`）
- Modify: `src/aiaomr/cli/bridges.py`（`load_crop_images` 支持既有内存数组；新增 `materialize_crops(tasks, images, reuse_files=True)` 把内存裁片写成 PNG，复用 `crops.json` 指纹）
- Modify: `src/aiaomr/cli/stage_read.py`（`_plan_tasks` 改用 `plan_in_memory`；mode==geometry 直接用内存数组；mode≠geometry 时再物化模型裁片，行为与现在一致）
- Test: `tests/measure/test_crop_plan.py`、`tests/test_cli.py`

**Interfaces:**
- `plan_in_memory(page_image, systems, out_dir, cfg, page_index=0, skip_measures=None) -> (tasks, {callId: np.ndarray})`：裁片像素与 `plan()` 完全相同（同 crop box、同 LANCZOS、同 `target_mp`、同 strip 处理），只是不写 PNG；`task.crop.path` 仍指向将来 PNG 的路径。
- `materialize_crops(tasks, images, reuse=True) -> int`：把每张内存裁片按 `crops.json` 指纹写入 PNG（`reuse` 且命中则跳过），返回写出张数。
- **A3.1（必做，零行为风险）**：geometry 模式不写裁片 PNG；非 geometry 模式在确定 mode 后 `materialize_crops`，然后按现流程 load/复核。验收：ND geometry 冷 read ≤23.5s（25.86 起），`ir.json`/报警/`.gp5` 与改前一致。
- **A3.2（gated，可放弃）**：先做等价性实验——同一批 ND(76 显示小节) 与六兆年(162) 任务，分别用 1.6MP 裁片与**原生分辨率**裁片跑 `read_tab_facts`，比较 `blocks_by_measure`/`machine_labels_by_measure`/`suspects` 是否 100% 一致。等价才在 `plan_in_memory(..., native=True)` 下启用原生裁片给 TAB 链/slides（geometry 模式），并把 `TAB_CACHE_VERSION` bump；不等价则保留 1.6MP 内存裁片，报告差异样本，不做后续。

- [x] **Step 1: 等价性实验（A3.2 门）**：脚本放 `%TEMP%`，输出逐字段差异统计；结论写进报告。
- [x] **Step 2: 写失败测试**：`test_plan_in_memory_matches_plan_pixels`（同一输入：内存裁片数组 == 磁盘裁片 PNG 解码后数组，逐像素相等）；`test_geometry_mode_writes_no_crop_png`（e2e：geometry 模式 `--until read` 后 `pageNN/crops/*.png` 数量为 0，`tab-geometry.json` 可命中）。
- [x] **Step 3: 实现 A3.1**（`_task_of` 拆分、`plan_in_memory`、`materialize_crops`、stage_read 分支）。
- [x] **Step 4: A3.2 视门结果实现或放弃**（bump 缓存版本；若启用，重新跑 ND/六兆年 corpus 门与 e2e 等价）。
- [x] **Step 5: 回归与计时**：`pytest tests/measure tests/test_cli.py tests/corpus -q` 全绿；ND geometry cold read 前后；hybrid 路径（六兆年）confirm 不回归（可对比 `read` 阶段秒数，允许 ±1s）；`ir.json`（ND）逐字段一致。
- [x] **Step 6: 报告**。

### Task A4: 集成验证与收口（owner: Lead）

- [x] 全量 `pytest -q`（0 失败）+ `tools/code_health.py`（0 违规）+ `tests/test_layers.py` / `tests/test_spec_refs.py`
- [x] ND 最终计时：cold 整跑/read、warm 整跑/read、locate 冷跑（空载机，标注负载）；六兆年 locate/read 前后（能测就测）
- [x] 确认行为不变：ND `ir.json`、`judgements.json` 报警数（32）、`rhythm-geometry.json` 与 P0 基线一致
- [x] 更新本计划勾选与结果；给用户报告：改动文件、测试输出、前后数字、与计划偏差、未做项与风险；不擅自 git commit

## Execution Handoff

用户已授权继续做（"就这么做"）。执行方式：**Agent Teams 并行**：A1 → devloop-auditor；A2 → structure-auditor；A3 → runtime-perf-auditor（blocked_by A1，先做等价性实验）；A4 → Lead。并行期间不 commit。

---

## 执行结果（2026-10-27，全部完成；A3.2 按等价门放弃）

### 最终实测（NIGHT DANCER 4 页 / 27 系统 / 81 显示小节；空载机，仓库 out/ 下复测）

| 指标 | P0 基线 | P0b 完成后 | 变化 |
|---|---|---|---|
| cold read（locate 复用） | 25.86s | **23.45s** | −9% |
| warm read | 4.98s | **0.078s** | −98% |
| locate 冷跑 | 7.88s | **2.33s** | −70%（3.4×） |
| cold 整跑（真冷：含 locate 全跑） | ≈34.4s（7.88+25.86+0.7） | **27.14s** | −21% |
| warm 整跑 | 6.74s | **1.97s** | −71%（3.4×） |
| 六兆年 7 页 locate | 13.94s（同进程串行） | **2.89s** | −79%（4.96×） |
| geometry 模式裁片 PNG | 81 张/次 | **0 张** | 全内存 |
| 全量 pytest | 155.06s / 949 用例 | **155.33s / 965 用例**（960 passed / 4 skipped / 1 xfailed） | 0 失败 |
| `pytest -q -m "not slow"` | 22.06s | 25.34s（新增测试所致） | 日常 25s |
| code_health | 0 违规 | **0 违规** | — |

行为等价（ND）：`judgements.json` sha `274F8EC3…62FA7`、`rhythm-geometry.json` sha `7F725B45…A33B95`、`nd-pages.gp5` sha `0FFEDD00…74B20B` 与 `out/tmp/p0-final` **完全相等**；报警 32；`ir.json` 除 `meta.generatedAt`/输出路径外逐字段相等。六兆年 hybrid 离线回放：read 200.47→197.55s（本沙箱禁 ProcessPool，串行口径），judgements/.gp5 sha 相等、alarms 245、162 张模型裁片正常物化。

### 与计划的偏差
- **A3.2（原生分辨率）按等价门放弃**：六兆年 2/812 块 label 在 accept 0.80 边界翻转（m34/m146），suspects 变化；收益仅 ~0.4–1.1s，不做。
- A3 的 `render=False` 回退是"整个 read 退回 render=True 重新规划"，没有新增单张重渲染 API（实现更简单、行为更保守）。
- `out/` 对三个 teammate 子会话只读，他们的计时/比对在 `%TEMP%` 拷贝目录完成；本文件的最终数字是 Lead 在仓库 out/ 复测（行为等价 sha 也在此复测）。
- `crop_plan.py` 现在正好 400 行（预算上限内，code_health 0 违规），下一次再动它需要先拆。

### 未做（留待后续）
- find_noteheads 降调用数（生产 cold read 预计再 −6~9s，需语料门）、进程池调优（−2~4s）、骨架 6 次模型调用并行（真机 −10~20s）、CI、缓存版本随代码自动 bump。
