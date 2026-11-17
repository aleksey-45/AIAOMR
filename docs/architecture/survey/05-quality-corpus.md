# 05 · 验证资产与工程实践审计（旧 Python v0 → C++ 重写）

> 审计员：audit-quality；任务：task-5；审计对象：`archive/aiaomr-python-v0`（归档提交 `2d9dfb0`，2026-11-12 20:12 +0800）。
> 方式：只读 + 轻量命令。**没有跑全量 pytest**（旧版依赖未入库的 `out/`、Node、外部语料根），
> 所有实跑命令与输出见文末 §10；正文用「实测 / 文档声称 / 未验证」严格区分。
> 本文件是审计报告，不是规范；与 `docs/spec-v3.md` 冲突时以规格为准。

## 0. 结论摘要

1. 旧版测试工程是**单机 Windows 上的高密度单元测试**：876 个收集用例里 69.5% 在 `tests/score/`，
   真页面/语料门只有 70 个且**全部标 `slow`、在 clean clone 里大面积 skip**。可迁移的是「契约 + 分层 +
   错误码 + 幂等/原子写 + 单页真图」这套骨架；不可直接迁移的是「四曲端到端评测」。
2. **语料与测试已经脱钩**：`corpus/` 只有 29 个入库文件（≈6.8 MB），class-3 四曲**没有图片**，
   `class3-rokunen/` 为空；测试读的是未入库的 `out/p1/**` 与 `E:/Bass Guitar/**`。2026-11-12 的语料统一
   （`corpus/README.md:3-5`）只改了目录，**代码/工具仍指向旧路径**（`tools/bench_songs.py:42-66`）。
3. **准确率口径存在，但语料门没有执行者**：`configs/thresholds.toml` 定义了 `string_fret=0.90` 等门，
   `eval/score.py` 只实现 §9.2 的 4/8 指标，且 `eval` 未接 CLI（`docs/current-state.md:238`）；
   CI 只跑 pytest，不校验任何准确率阈值。
4. 历史两份审计（code-review / quality-audit）确认的 P0 真问题**多数已修且有代码证据**；
   但 R-02（caps 字段未消费）、400 行贴线文件、`_reference_*` 临时 oracle 仍未收口。
5. 给 C++ 新仓库的核心建议：**把测试对象从函数改成「机器可读 artifact 契约 + 冻结 golden」**，
   旧 Python 只做一次性差分 oracle；语料必须自包含（图片 + truth + 许可 + manifest），
   CI 分成 PR 快速门与 nightly 语料门，Node/alphaTab 只保留为独立外部校验器。

## 1. 测试资产盘点（实测）

### 1.1 规模与分布

```text
$ python -m pytest --collect-only -q -p no:cacheprovider        # cwd = archive/aiaomr-python-v0
876 tests collected in 1.75s
$ python -m pytest --collect-only -q -p no:cacheprovider -m "not slow"
796/876 tests collected (80 deselected) in 1.64s
```

| 指标 | 实测值 | 证据/命令 |
|---|---|---|
| 测试文件（`test_*.py`） | **120** | `Get-ChildItem -Recurse -Filter test_*.py` |
| test 函数（`def test_`） | **588** | 正则计数（含参数化前的函数体） |
| 收集用例 | **876** | collect-only |
| 非 slow / slow | **796 / 80** | `-m "not slow"` 对比 |
| `slow` 标记点 | **14 处**（6 个函数级 `@pytest.mark.slow` + 8 个模块级 `pytestmark`） | `tests/corpus/*` 8 个模块整组慢测 |
| 参数化 | 31 处 `parametrize` | 588 函数 → 876 用例的主要扩张来源 |
| `assert` 行 | **2171** | 正则计数 |
| skip 守卫 | 27 行 / 16 个文件 | `skipif` + `pytest.skip(...)` |
| 测试物理行（含 fixtures） | **13,723** 行 / 136 个 `.py` | `Get-Content \| Measure-Object -Line` |
| 源码 | **25,934** 行 / 176 个 `.py` | 同上；`score/` 占 18,933 行（73%） |

按目录收集数（实测）：

| 目录 | 用例 | 其中 slow | 说明 |
|---|---:|---:|---|
| `tests/score/**` | **609** | 9 | 几何/CV/结构/关系指标，绝对主体 |
| `tests/corpus/**` | **70** | **70** | 全部真图/真语料门，clean clone 下大多 skip |
| `tests/measure/**` | 68 | 0 | 裁片、schema、prompt、route/correction 回放 |
| `tests/` 根（cli/events/layers 等） | 63 | 1 | 含 `test_cli.py` 439 行 |
| `tests/tools/**` | 34 | 0 | `scores.py`/`relation_*`/`baseline_metrics` 工具测试 |
| `tests/providers/**` | 12 | 0 | stub/真实 client 契约 |
| `tests/kernel/**` | 10 | 0 | IR/配置/错误码契约 |
| `tests/writers/**` | 8 | 0 | GP5 往返、cp936、审计 |
| `tests/eval/**` | **2** | 0 | 打分器（仅合成 `_perfect`，未接产品） |

判断：这是「单元测试重、端到端轻」的金字塔倒置形态——**最贵的 score 单测 609 条，最接近交付的
CLI/写出/评测只有 10+8+2 条**；真图门全部压进 slow 且不可在 CI 复现。

### 1.2 关键门清单（C++ 重写应逐项映射）

| 门 | 文件 | 实测/现状 |
|---|---|---|
| 分层依赖 LAY-01..07 + HTTP 收口 | `tests/test_layers.py:18-42,145-241` | AST 扫描 `src/aiaomr`；含厂商字面量 LAY-07 |
| 代码预算（400 行/100 行/注释比/私有名） | `tests/test_code_budget.py` + `tools/code_health.py` | 实测 `code_health` 0 违规；`stage_read.py`/`dots.py`/`symbol_evidence.py`/`structural_score.py` 均 **400 行贴线** |
| 规格交叉引用 | `tests/test_spec_refs.py` | 规格里 `模块.py::名字` 必须可解析 |
| 检测器文档双向一致 | `tests/test_detector_docs.py` + `tools/check_detector_docs.py` | 只查名字/值，查不出「登记了但从不使用」 |
| lint | `tests/test_lint.py` | 实测 `ruff 0.17.4` → All checks passed |
| CLI 事件契约 | `tests/test_events.py`（6 条） | seq 从 1、UTC 毫秒、单行 JSON、`run.finished` 恰好一次 |
| 幂等/resume | `tests/test_idempotent_rerun.py`、`tests/test_locate_resume.py`、`tests/test_measures_cache.py` | 重跑命中、`--force`、损坏缓存当 miss + 原子写 |
| GP5 往返/编码/审计 | `tests/writers/test_gp5.py`、`test_audit.py` | roundtrip、非 cp936 标题拒绝、alphaTab 审计（Node 缺失时 skip） |
| 不变量/结构 | `tests/score/test_invariants.py`、`tests/score/test_relation_metrics.py`（601 行） | A1–A5/A7–A9、关系指标 |
| 单页真图 golden | `tests/corpus/test_staff_pitch.py`、`test_staff_rhythm.py`、`test_staff_glyph_library.py` | fixture 已入库，离线可跑（见 §2） |

实测守卫子集（本次真跑）：

```text
$ python -m pytest -q -p no:cacheprovider tests/test_layers.py tests/test_code_budget.py \
    tests/test_spec_refs.py tests/test_detector_docs.py tests/test_lint.py
29 passed in 8.30s
```

## 2. fixture 与离线回放

### 2.1 fixture 结构（`tests/fixtures/`，入库 290 个 tests 文件的一部分）

```text
tests/fixtures/
├─ staff/                    138 个文件（全部入库）
│  ├─ manifest.json          13.9 KB：NIGHT DANCER p1 系统 1–5 的裁片坐标/格距 35.5/调号 Bb/真值 1–26 小节
│  ├─ nd_p1_sys1..5.png      5 张系统裁片（22.9 / 25.8 / 25.9 / 17.1 / 21.7 KB）
│  ├─ accidentals/ 19  flags/ 52  rests/ 32  dots/ 12  beams/ 6
│  └─ gallery/       11：gallery.gp/.gp5/.atex/truth.json + export/page01..05.png（合成 5 页）
├─ replay-correction/        15 个录制响应（correction 13 + route 2，*.resp.json）+ README，共 16 个文件
├─ fakes.py / ir.py / pages.py / staff.py / tab.py / text_call.py   测试工厂（共 910 行）
└─ __init__.py
```

- **录制回放目录只覆盖两个 L2 文本入口**：`route`/`correction` 的 `*.resp.json`；读谱（TAB/五线谱/骨架）没有入库回放。
- stub provider 在 `src/aiaomr/providers/deepseek_flash/client.py:277`（`class StubClient`），
  只读 `out_dir/calls/<call_id>.resp.json`，禁止网络（V-10）；`--provider stub` 的 replay 目录由
  `cli/control.py:34-40` 指向 `<out>/calls`。`tests/test_cli.py:62-96` 用 `write_fixtures()` 在
  `tmp_path` 合成 calls，因此 **CLI e2e 离线可跑**；但**历史真实 calls 没有归档**（`out/` 未入库，
  git 跟踪数为 0）。
- 可复现性分层：`tests/fixtures/staff/**` 与 `gallery/export/*.png` 已入库 → 单页音高/节奏/字形门
  离线可跑；`tests/corpus/**` 依赖 `out/` 与外部路径 → clean clone 下 skip。
- 卫生问题：工作树里存在 `tests/fixtures/__pycache__/`（8 个 pyc）、`tools/**/__pycache__/`，
  虽未入库，但 `tools/samples.py` 的扫描目录含 `tests/fixtures`，后续重建时应排除缓存目录。

## 3. 语料：四曲的真实状态（重点）

### 3.1 先纠正一个口径

旧版「四曲」指 **class-3 四首**：NIGHT DANCER / 老人与海 / Клетка / 六兆年
（`docs/current-state.md:301,439` 与 AGENTS「四曲 16 artifact sha」均指这四首）；
**打上花火是 class-5**，单独作为页级/整曲实验能力。任务描述把 `class5-hanabi` 列入四曲，
与旧版文档口径不一致，写 outline 时需统一。

### 3.2 入库语料清单（`git ls-files archive/aiaomr-python-v0/corpus` = 29 个文件）

| 目录 | 图片 | truth | 入库 | 可用于评测？ |
|---|---|---|---|---|
| `class3-kletka/` | **无** | `truth/Клетка.gp5`（6.5 KB） | 1 文件 | 仅 truth；输入图靠 `out/p1/Клетка/input`（3 文件，未入库） |
| `class3-night-dancer/` | **无** | `truth/NIGHT DANCER.gp5`（6.6 KB） | 1 文件 | 同上；`tests/fixtures/staff` 只覆盖 p1 系统 1–5（真值 1–26 小节） |
| `class3-old-man/` | **无** | `truth/老人与海.gp5`（2.9 KB） | 1 文件 | 同上；`out/p1/老人与海` 存在但未入库 |
| `class3-rokunen/` | **无** | **无**（空目录，git 不跟踪空目录） | 0 文件 | **不可评测**；truth 在外部 `.gp`，需 alphaTab 现导 |
| `class5-hanabi/` | `images/1..4.png`（4 帧，2.59 MB） | `truth/打上花火.gp5`（5.7 KB）+ `truth-user.json`（55.3 KB，107 小节、tuning `[28,33,38,43]`、alphaTab tick 960/四分） | 6 文件 | 页 1（印刷 1–51）已确认真；整曲 truth 为用户手写，只可评分、不可调参 |
| `class5-yuai/` | `images/01..07.jpg`（1.64 MB） | **无** | 7 文件 | 不可算准确率；GT 39 小节在未入库的 `out/tmp/p3a2-gt/gt-39.json` |
| `class5-stay-with-me/` | `images/01..12.jpg`（2.57 MB） | **无** | 12 文件 | 不可算真实准确率；只有 `out/tmp/.../gt-dev.json` 种子 GT |

结论：**语料是「半自包含」的**——class-3 的 truth 入了库但图没入；class-5 的图入了库但 truth 只有花火有；
六兆年连 truth 都没有。`README.md` 要求「第一里程碑用旧 corpus 做对照」，按当前入库内容**做不到**。

### 3.3 truth 来源与已确认口径（文档声称，已核对文档一致）

- NIGHT DANCER / Клетка / 老人与海：truth 为 `.gp5`（魔数 `FICHIER GUITAR PRO` 已抽查全部通过）；
  fixture 的 `manifest.json` 写明对齐口径（印刷小节号人工核对）。
- 打上花火：`truth/打上花火.gp5` 经 2026-11-08 逐小节核对，与 GPX 真值
  `打上花火/truth.gp` **107 小节音符/拍数/tick 0 差异**（`docs/current-state.md:280`），可作等价转换；
  同目录另一份 `打上花火.gp5` 是**不同转写**（306 vs 305 音，m19/20/26/30/32 不同），**不可用于评测**。
- 页 1 范围已确认：`打上花火#1.png` 是干净导出第 1 页（印刷 1–51），只允许该页评测
  （`docs/current-state.md:417`）；视频帧 p1 只是预览口径（43/51、78/88），不能替代。
- class-5 整曲：truth 由用户手写（AGENTS 红线「truth 由用户手写」），4 帧拼页实验口径；
  `truth-user.json` 只作为评分输入，不参与调参（`docs/superpowers/plans/README.md:23-24`）。
- 不可用于评测的 truth：① 花火同目录另一份 `.gp5`；② `out/p1` 里 Клетка 的旧 79 框编号
  （`docs/current-state.md:417`）；③ 六兆年仓库内无 truth；④ 雨爱/SWM 无 truth。

### 3.4 评测脚本与「精度数字」的可复现性

- `src/aiaomr/eval/score.py`：实现 §9.2 的 **4/8** 指标（`alignment/string_fret/pitch_exact/bars_add_up`），
  加载 truth 时校验每小节 tick 和（尺子不可信就拒绝打分）；**未接 CLI**。
- `configs/thresholds.toml`：`string_fret=0.90`、`bars_add_up=0.95`、`alarm_resolved=1.00`、
  audit `pitch_mismatch=0`/`bar_errors=0`、`roundtrip_ok=true`；`tests/kernel/test_config.py:115-117`
  只锁了 3 个值，**没有任何测试/CI 用它们判语料**。
- `tools/bench_songs.py`：构造四曲端到端基准，但 truth 仍写 `corpus/truth/*.gp5`
  （`bench_songs.py:42,50,66`，迁移后已不存在），input/replay 依赖 `out/`，外部根默认
  `E:\Bass Guitar\AIAOMR`（`:31`）→ **当前不可复跑**。
- 本地未入库证据：`out/bench/results.md`（mtime 2026-11-12 09:17）记录 NIGHT DANCER 102 小节
  geometry 模式 0 次调用、墙钟 16.32 s、alignment/string_fret/pitch/bars 全 100%、audit 0。
  `out/analysis/structural-scoring/` 有 51 个文件（baseline-*.json、gt-hanabi-page1.json、
  gt-hanabi.json 等）——这些才是当前数字的真实载体，但 `out/` 未入库（实测 5,087 MB / 41,726 文件）。

**「当前可复现精度」置信度分级（重要）**

| 数字 | 来源 | 置信度 |
|---|---|---|
| 876 收集 / 796 非 slow / 80 slow / 29 守卫测试通过 | 本次实跑 | **已验证** |
| code_health 0、ruff 0、check_detector_docs 0、scores.py check 0 | 本次实跑 | **已验证**（后者需 `PYTHONPATH=src`） |
| 845 passed / 31 skipped（末次门禁） | `current-state.md:526`；845+31=876 与实测自洽 | 高中（未实跑） |
| 51/51、88/88、107/107、303/303、audit 0/0、beatLevel 106/107 | `current-state.md:512-518` 等 | 中：文档声称，依赖未入库 `out/tmp` 产物 |
| 雨爱 GT 28/28/0、coverage 0.8434；SWM 54/120 | `current-state.md:485,510` | 中低：GT/产物均在未入库 `out/` |
| 四曲 16 artifact sha 全等 | 多份计划与 `current-state.md` | 低（无法从归档复验） |
| 「1492 用例 / 345.8 s」「978 用例」「1535 passed」 | `current-state.md:439,301`、`quality-audit:8`、`code-review:8` | **已过时/不可复现**（见 §8） |

## 4. 工具链：依赖与可移植性

| 工具/资产 | 作用 | 外部依赖 | 现状（实测/文档） | C++ 新仓库建议 |
|---|---|---|---|---|
| `tools/scores.py` | 统一入口（`dump/audit/truth/gallery/degrade/glyphs/check`） | Node（dump/audit/gallery build）；python 子命令 | stdlib-only；`check` 实测 0 问题；Node 缺失时中文报错返回 2 | 保留为**外部校验器**包装，不移植 |
| `tools/audit.mjs` / `dump.mjs` | alphaTab 独立审计（音高恒等式/小节拍和）、真值导出 | Node ≥ 内置，`ALPHATAB_PATH` 或本地 `node_modules` | `tools/gpverify/package.json` 依赖 `@coderline/alphatab ^1.8.4`；**node_modules 未入库** | 继续用 Node + alphaTab 作 GP5 外部 oracle；CI 单独 job `npm ci` |
| `tools/bench_songs.py` | 四曲端到端基准 + eval + 审计 | `out/p1/**`、`out/tmp/*/calls`、`E:\Bass Guitar`、Node | **已因 corpus 迁移+缺 out 产物失效** | 重写为 C++ benchmark + 冻结语料清单 |
| `tools/baseline_metrics.py` | canonical artifact 冻结/对比（确定性 sha） | `out/tmp/e2e/**`、truth JSON、子进程 CLI | dev-only；基线 JSON 在未入库 `out/analysis/` | **直接移植概念**：冻结 artifact sha + 稳定视图 diff |
| `tools/relation_gt.py` / `relation_metrics.py` | 从 truth dump 派生关系 GT、算关系指标 | truth dump（Node alphaTab）、out 产物 | dev-only；有 34 条 `tests/tools` 测试 | 保留 Python 工具做标注/评分，结果 JSON 入语料库 |
| `tools/build_glyph_assets.py` | 重建 `assets/glyphs/*.svg`（14 个） | 需 `out/nd-rerun-v2`（**实测缺失**）、`out/p1/六兆年`、`out/p1/Клетка` | **不可重建**；`assets/glyphs/README.md` 自述依赖未入库产物 | **把 14 个 SVG 当冻结资产入库并加 sha 锁**，不要求可重建 |
| `tools/code_health.py` | 代码预算唯一口径 | 无 | 实测 0 违规 | 移植为独立 lint 器或直接换成 clang-tidy + 自建脚本 |
| `tools/check_detector_docs.py` | 检测器常量 ↔ 文档双向一致 | 需 `aiaomr` 可 import | 归档后**直接跑失败**：338 条 `No module named 'aiaomr'`；`PYTHONPATH=src` 后 0 | C++ 侧改成「常量 JSON 表 + 文档生成/校验」 |
| `tools/samples.py`（`scores.py check`） | 静态核对 JSON/manifest/GP 魔数/密钥 | 无 | 扫描目录含已不存在的 `corpus/truth`，**静默跳过** | 换成 corpus manifest 校验器，缺文件必须失败 |
| `scripts/p0_probe.py` | P0 参数实测探针 | **API key + 网络** | 一次性脚本 | 不入新仓库运行链，只留报告 |
| `scripts/template_spike.py` | 符头模板匹配调研 | numpy/cv2、外部字体 | 已冻结，只为复跑文档数字 | 不进产品/CI |
| `.github/workflows/tests.yml` | 离线 CI | windows-latest + py3.10 | 只跑两遍 pytest；不装 Node → 审计门 skip；注释「fast ~25s / full ~155s」已过时 | 见 §9 CI 矩阵 |

其他可移植性事实：测试/工具里硬编码 `E:/Bass Guitar` **8 处**、引用 `out/` 的代码行 **39 行**；
`tests/fixtures/staff/manifest.json` 的 `truth` 指向旧 `corpus/truth/NIGHT DANCER.gp5`；
`tests/fixtures/staff.py:4`、`tools/truth_to_gp5.py:15`、`tools/samples.py:18` 也仍是旧路径。

## 5. 质量门禁：实测状态与盲区

**本次真跑（cwd=`archive/aiaomr-python-v0`）**

```text
$ python tools/code_health.py                → 违规 0 条
  贴线文件：cli/stage_read.py 400、score/locate/staff/dots.py 400、
            score/locate/staff/symbol_evidence.py 400、score/structure/structural_score.py 400
  超长函数：无
$ ruff check src tests                       → All checks passed!（ruff 0.17.4）
$ python tools/check_detector_docs.py        → exit=1（338 条 No module named 'aiaomr'）
$ $env:PYTHONPATH="src"; python tools/check_detector_docs.py → detectors.md 与代码常量一致，exit=0
$ python tools/scores.py check               → 0 个问题，exit=0
$ pytest 守卫子集                              → 29 passed in 8.30s
```

门禁体系本身是旧版最强资产：**分层/预算/spec 引用/检测器文档/lint 全部机械强制**，不靠自觉。
但有四个结构性盲区：

1. **只查「形」，不查「义」**：`check_detector_docs` 查不出「登记了但从不使用」的常量
   （code-review `:113` 已自认）；`test_layers` 查不出函数内延迟 import 形成的环。
2. **门禁与产品交付解耦**：没有一条测试断言「准确率 ≥ 阈值」；`thresholds.toml` 无消费者。
3. **真图门全在 slow**：CI 的 fast 步骤（`pytest -m "not slow"`）永远不跑任何真图/语料门。
4. **无确定性/跨平台门**：没有「同输入两次运行字节相同」的通用测试；Windows 专用路径假设散落。

## 6. 历史审计：已确认的真问题 Top10 与未修项

来源：`docs/code-review-2026-11-10.md`（基线 `2bd8dc4`）、`docs/quality-audit-2026-11-10.md`
（基线 `148af64`）。「状态」列是本次到源码抽查的结果，未抽查的标「文档声称」。

| # | 问题 | 位置 | 状态 |
|---|---|---|---|
| 1 | `run.finished` 成功路径缺 `gp5/seconds/artifacts[]`、失败缺 `block{}`（契约/红线） | `cli/run.py`、`events/render.py`（code-review R-01） | **已修**：`run.py:98-119` 有 `_artifacts()`/`seconds`，失败 block 在 `control.block()`，实测存在 |
| 2 | 并发未取 `min(cfg, caps)`；`caps` 另有 6 字段全仓 0 读取（违反 AGENTS 红线） | `providers/base.py:21-34`、`deepseek_flash/caps.py:13-25`（R-02） | **部分修**：并发已收口（文档声称）；6 字段仍只定义在 `base/caps`（本次 grep 确认无消费者）→ **未修** |
| 3 | `_UI_DARK_ROW_RATIO=0.85` 定义后零引用，代码/overlay/detectors 三处文档登记了不存在的判据 | `score/locate/class5.py`（R-03） | **已修**：全仓引用数 0，detectors 已同步（文档声称） |
| 4 | correction prompt 写「空数组 `[]`」「六个字段」，解析器要 `{"corrections":[]}` 与 7 字段 → 照提示词输出会付费重试 | `measure/prompts/correction.md`（R-04） | **已修**：`correction.md:9` 为 `{"corrections":[]}`、`:11` 为七个字段，版本 correction-3 |
| 5 | structure prompt 允许 `count` 1–999，契约 `le=64` | `measure/prompts/structure.md`（R-05） | **已修**：`:9` 为「正整数，1–64」 |
| 6 | measures 缓存非原子写 + 读侧不容忍损坏，违反 AGENTS「JSON 先写临时文件再改名」 | `cli/stage_read.py`（quality S-01） | **已修**：`stage_read.py:89,104` 走 `write_json`；新增 `tests/test_measures_cache.py` 2 例 |
| 7 | 事件测试恒真断言（`line is None or isinstance(line, str)`）等于没测内容 | `tests/test_events.py:395`（quality T-06） | **已修**：现文件 148 行/6 条测试，改为 parametrize + 具体断言（文档声称） |
| 8 | 测试里重写实现当 oracle（`_reference_*` 约 200 行），且与 SUT 共用阈值常量 | `test_shapes/test_beams/test_rests/test_heads`（quality T-13） | **部分修**：6/7 删除（−242 行、−10 例）；`heads._reference_local_maxima` 保留并标注「临时 oracle」（文档声称） |
| 9 | 死代码约 230 行（`cli/reread.py` 旧盲读链等）与 6 个 400 行贴线文件 | code-review §2/§4 | **部分修**：`_GeometryJob/load_cached_route/keysig_crop/_note_missing` 引用数 0；`cli/reread.py` 仍 154 行；400 行贴线 4 文件（见 §5） |
| 10 | 测试坏味道：705 个多断言无消息、131 个条件逻辑、46/69 个 `raises` 只断言类型；`test_cli.py` 1317 行 | quality-audit §1.2–1.4 | **已大幅瘦身**：`test_cli.py` 现 439 行；assert 由 3063→2171；但未做二次坏味审计（当前 2171 断言/588 函数） |

仍未修/未复验的其余项：R-02 的 6 个 caps 字段；`eval/score.py` 只实现 4/8 指标且未接 CLI；
`docs/threshold-audit.md` 引用不存在的 `src/aiaomr/cli.py::_keysig_crop`（code-review `:94`）；
code-review §6 的 `check_pitch_identity` 越界 `IndexError`、GP5 writer warning 不可达、
`_actual_cost` 恒按峰价（均未抽查，**未验证**）；测试瘦身的「争议删除」项（三态 route 参数表、
crop_plan 并行实现细节等）按质量审计需要时从 git 恢复，属于**已知覆盖回退风险**。

## 7. 问题清单（Q-01…，按严重度）

| 编号 | 级别 | 问题 | 证据 | 建议 |
|---|---|---|---|---|
| **Q-01** | P0 | **真页面门不可执行**：class-3 四曲只有 truth、没有图片；六兆年无 truth；corpus 测试读未入库 `out/` 与 `E:/` 外部路径 | 本文 §3.2；`tests/corpus/*` 顶部路径常量；`out/` git 跟踪 0 | 新仓库语料必须「图片 + truth + 许可 + manifest」四件套；首里程碑先定义可评测页集合 |
| **Q-02** | P0 | **语料门没有执行者**：8 个指标只实现 4 个，`thresholds.toml` 无调用方，`eval` 未接 CLI | `src/aiaomr/eval/score.py` 模块 docstring；`configs/thresholds.toml`；`tests/kernel/test_config.py:115-117` | 指标定义 + 阈值进 `contracts/` JSON，C++ CLI 增加 `--eval` 子命令并在 CI nightly 跑 |
| **Q-03** | P0 | **端到端 golden 缺失**：无模型读数/IR/gp5 的 golden 哈希门；只有 NIGHT DANCER p1 的两块五线谱证据门 | `current-state.md:309` 自认「端到端（模型读数）仍没有真页面 golden 门」 | 见 §9：IR/pageset/judgements 字段级 golden + GP5 规范化哈希 |
| **Q-04** | P0 | **离线回放不可复现**：真实 calls/ 未入库；correction/route 有 16 个录制响应，读谱/骨架没有 | `git ls-files out`=0；`tests/fixtures/replay-correction` 仅 2 类 | 回放夹具按 artifact 分类入库（calls、pageset、IR），弃用「依赖本机 5 GB out/」 |
| **Q-05** | P1 | **测试金字塔倒置**：score 609/876，eval 2、writers 8、CLI 根 63；真图门 70 条全 slow | §1.1 分布表 | C++ 侧按「契约/单元/集成/golden/差分/性能」分层，给每层预算 |
| **Q-06** | P1 | **瘦身回退风险**：历史两次激进删测（1096→903→358 函数），后又涨到 588/876；争议删除靠 git | `quality-audit.md:328-353,397-419`；本次实测 588/876 | 新建仓库时把「允许删的测试类型」写成 ADR，golden/契约/错误码永不删 |
| **Q-07** | P1 | **fixture 漂移**：manifest/工具引用已迁移的旧 `corpus/truth` 路径；`samples.py` 扫描不存在的目录静默跳过；`__pycache__` 混入 fixture 树 | `tests/fixtures/staff/manifest.json`、`staff.py:4`、`tools/samples.py:18`、`tools/truth_to_gp5.py:15` | 语料路径只允许从单一 manifest 解析；check 遇到缺文件必须失败 |
| **Q-08** | P1 | **工具可移植性**：`check_detector_docs` 归档后直接跑失败（338 错误）；`bench_songs` 双重失效；alphaTab node_modules 未入库；glyph 资产不可重建 | §4 表；`assets/glyphs/README.md` | Node/alphaTab 保留为独立外部校验器（`npm ci` + lockfile）；其余工具改读 corpus manifest |
| **Q-09** | P1 | **CI 覆盖不足**：仅 windows/py3.10；不装 Node（审计门 skip）；无 coverage/准确率/确定性门；同一 job 跑两遍 pytest；注释耗时数字过时 | `.github/workflows/tests.yml:12,25-28` | 见 §9 CI 矩阵（OS×编译器×sanitizer + nightly 语料/Node job） |
| **Q-10** | P1 | **语料版权/隐私**：入库商业曲谱（打上花火、NIGHT DANCER、Клетка、老人与海等）与用户手写 truth，仓库内无许可/来源声明 | `corpus/**`；`README-ARCHIVE.md` 未提许可 | 新仓库加 `corpus/LICENSE-NOTES.md` 与每曲 `source/license` 字段；对外分发前重审 |
| **Q-11** | P2 | **文档漂移/数字不可复现**：1492/978/1535/845 多套用例口径并存；plans 索引 8 vs 19；多处已修项无逐条证据 | 见 §8 | outline 只引用「可复算」数字；历史报告加时间戳与「基线 commit」 |
| **Q-12** | P2 | **机械门禁盲区**：只查命名字符串与行长，查不出「登记未使用」；Magic Number 靠 AGENTS 人工约定 | `check_detector_docs` docstring；§5 | C++ 侧用「常量表 JSON + 生成代码」消除三份副本 |
| **Q-13** | P2 | **耗时/资源**：全量 pytest 文档 2:24–3:26；corpus 真图重算依赖 5 GB 未入库 out/；无 pytest-timeout | `quality-audit.md:418,195,227`；本次 `out` 实测 | 测试分 suite 打标签；CI 加 timeout；真图测试改用冻结 fixture |
| **Q-14** | P2 | **确定性门缺失**：仅 2–3 条本地 determinism 测试（印刷号链/五线谱读数），无跨平台字节确定性 | `tests/corpus/test_measure_numbers.py:67`、`test_staff_pitch.py:320` | 见 §9 确定性检查 |

## 8. 文档漂移 / 不可复现（单列）

1. **用例数四套口径**：`current-state.md:301` 978 用例；`:439` 1492 用例/345.8 s；
   `quality-audit.md:8` 1535 passed/1570 收集；`quality-audit.md:401` 358 函数/635 用例（第 8 批末）；
   **实测当前 588 函数/876 收集**。任务描述引用的「1492 用例」是 2026-11-09 的过时快照。
   `current-state.md:526` 的「845 passed/31 skipped」与实测 876 自洽，是唯一可信的末次门禁数字。
2. **CI 注释过时**：`.github/workflows/tests.yml:3` 称「18 个用例自动 skip」、`:25/:27` 称
   fast ~25 s/full ~155 s；质量审计实测 full 已到 2:24–3:26，且 skip 数随 `out/` 状态变化。
3. **计划索引漂移**：`current-state.md:261` 说 `plans/` 有 8 个计划；
   `docs/superpowers/plans/README.md` 现列 **19 行**（含 2026-11-10/11-11 的新计划）。
4. **语料迁移未回写**：`corpus/README.md:32` 自己承认「既有代码/工具中引用旧路径…会在从零重建时统一改」；
   但 `bench_songs.py`、`samples.py`、`truth_to_gp5.py`、`fixtures/staff.py` 的旧路径仍在，
   `bench_songs` 因此不可跑——属于**文档/工具承诺与实现不一致**。
5. **四曲口径冲突**：任务描述把 `class5-hanabi` 算进「四曲」；旧文档四曲是 class-3 四首
   （`current-state.md:439`「class-3 四曲 16 artifact sha」）。outline 必须二选一并写死定义。
6. **代码审查「已修」与代码现状**：R-01/R-03/R-04/R-05/S-01 本次抽查**成立**；R-02 明确未修完；
   其余「已修」项（T-06/T-13 等）只有报告自述，未逐条复验 → 引用时应标「文档声称」。
7. **环境假设失效**：AGENTS 规定 `.venv` 在仓库根，但归档只搬 `archive/`，根 `.venv` 仍在旧位置；
   归档目录内直接跑 `tools/*.py` 会 `No module named 'aiaomr'`（实测 338 条错误），
   只有 pytest 因 `pyproject.toml` 的 `pythonpath=["src"]` 能跑。
8. **历史路径引用不存在**：`docs/threshold-audit.md` 引用 `src/aiaomr/cli.py::_header_crop/_keysig_crop`；
   `tests/fixtures/staff/manifest.json` 的 `truth` 仍指 `corpus/truth/...`；`docs/code-review:93`
   提到的 `out/tmp/t0/gen_templates.py` 不存在。

## 9. 给 survey.md 的测试策略建议（C++ 新仓库）

1. **框架与目录**：Catch2 v3（CMake/CTest 原生、断言宏表达力好、无外部运行时）作为主框架；
   可选 RapidCheck 做属性测试、Google Benchmark 做性能。目录按验证层级：
   `tests/contract/`（schema/错误码）、`tests/unit/`、`tests/golden/`（artifact 字段级）、
   `tests/corpus/`（真图 + 准确率门，slow）、`tests/differential/`（旧 Python oracle）、
   `tests/perf/`、`tests/ci/`（脚本化门禁）。
2. **契约测试优先**：把 IR/pageset/tab-geometry/rhythm-geometry/judgements/事件流/GP5 IR 定义成
   JSON Schema（nlohmann json-schema 或手写 validator）；每个 artifact 一个 `validate_*.cpp`。
   C++ 侧的「分层守卫」改用 **CMake target 链接图**：`aiaomr_score` 禁止 link `aiaomr_providers`、
   只有 `aiaomr_providers` 允许 link curl —— 比 Python 的 AST 扫描更强、无法绕过。
3. **Golden（两级）**：
   - 字段级：稳定视图 JSON（丢弃 `generatedAt/seconds/timings/stagesMs/layoutKey` 等字段，
     沿用旧 `tools/baseline_metrics.py` 的 `DROP_KEYS` 口径）做逐字段 diff；
   - 字节级：GP5 输出先规范化（固定排序、UTF-8/cp936 规则、CRLF 归一）再算 sha256，
     golden 哈希清单入 `corpus/<song>/golden/sha256.json`。
   建议把旧 `out/analysis/structural-scoring/baseline-*.json`、`gt-hanabi*.json`
   经人工审核后迁入语料库，而不是重跑生成。
4. **差分测试（旧 Python 当 oracle）**：只在**一次性/离线**阶段用：
   固定 Python 3.10 + `uv.lock`/`requirements.lock` 镜像，提供
   `oracle-run --input <page> --out <dir>`（`--provider stub`，回放夹具入库），
   C++ 侧按稳定视图逐字段比较。风险与对策：
   - oracle 自身有已知 bug（如 R-02、已知回归清单）→ 维护 `known-regressions.json` 白名单；
   - CV 浮点/OpenCV 版本差异 → 坐标/格距用整数化或容差（±1 px / ±0.01 deg），不要逐 float 相等；
   - Python/Node 环境腐烂 → oracle 镜像只读、产物冻结；**长期 CI 不得依赖 oracle**，
     差分结论一次性转成入库 golden 后即冻结。
5. **语料门**：`corpus/manifest.json` 每曲含 `{song, images[], truth, license, source, pageScope,
   evalScope}`；门槛沿用并升级 `thresholds.toml`：
   `string_fret ≥ 0.90`、`bars_add_up ≥ 0.95`、`alarm_resolved = 1.00`、`audit pitch/bar = 0`、
   `roundtrip = true`，再加「页 1 alignment 51/51 + string_fret 88/88」双门；
   缺语料在 release/nightly 必须**失败而非 skip**；PR 默认跑合成/单页 fixture。
6. **CI 矩阵**：`windows-latest` 为主（当前开发平台），`ubuntu-latest`/`macos-latest` 做可移植性；
   `Debug`（断言/sanitizer）与 `Release`；MSVC/clang/gcc；Linux 加 ASan/UBSan；PR 只跑
   `ctest -L "unit|contract"`（目标 <5 min），nightly 跑 `-L "golden|corpus|perf"`；
   Node/alphaTab 单独 job（`npm ci` 用入库 lockfile）作为 GP5 外部校验器；上传 golden diff 与
   覆盖率（gcov/lcov，行覆盖门槛先定基线值再逐步提高）。
7. **确定性检查**：统一 `TZ=UTC`、`LC_ALL=C`、`SOURCE_DATE_EPOCH`；JSON 键排序、浮点定格式、
   禁用随机数/时间戳入 artifact；`ctest -L determinism` 对同一输入跑两次，要求稳定视图逐字段相等、
   GP5 规范化后 sha256 相等；同一套检查在 Windows/Linux 各跑一次（换行/编码差异暴露点）。
8. **性能基准**：把旧版实测当基线（`current-state.md:432-439`：ND 冷跑 27.5 s = locate 2.19 /
   skeleton 0.69 / read 20.83；普通重跑 1.5 s；`--resume` 1.49 s；全量 pytest 2:24–3:26）；
   用独立 runner + Google Benchmark 固定输入集，输出 JSON 存档；回归阈值建议「关键路径 +20% 失败」，
   并区分冷跑/warm/resume 三种口径。

## 10. 复现命令与未验证声明

本次实际执行（cwd 均为 `E:\Workspace\AIAOMR\archive\aiaomr-python-v0`，Python 用
`E:\Workspace\AIAOMR\.venv\Scripts\python.exe`，Python 3.10.11 / cv2 5.0.0 / numpy 2.2.6 /
pydantic 2.14.1 / pytest 9.1.1）：

```powershell
python -m pytest --collect-only -q -p no:cacheprovider                # 876 collected
python -m pytest --collect-only -q -p no:cacheprovider -m "not slow"  # 796/876, 80 deselected
python -m pytest -q tests/test_layers.py tests/test_code_budget.py `
    tests/test_spec_refs.py tests/test_detector_docs.py tests/test_lint.py  # 29 passed / 8.30s
python tools/code_health.py             # 0 违规
ruff check src tests                    # All checks passed!
python tools/scores.py check            # 0 问题
$env:PYTHONPATH="src"; python tools/check_detector_docs.py   # 0（不加 PYTHONPATH 则 338 条报错）
```

**未验证**：全量 pytest 的通过/跳过数（文档 845/31，未实跑）；任何准确率数字（51/51、
107/107、28/28、0.8434 等，依赖未入库 `out/` 产物）；Node/alphaTab 审计（node_modules 未入库）；
`bench_songs` 端到端；历史审计「已修」项中未抽查的部分（T-06/T-13、`_read_one` 计费、
pitch identity IndexError、writer warnings）。凡本文标「文档声称」处，均未复验。

