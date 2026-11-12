# 代码结构审计：拆分、合并、目录命名与二级目录

> 这是**审计报告，不是规范**。与 `docs/spec-v3.md` 冲突时以规格为准。
> **历史快照（2026-10-28，基线 `c5acd50`）**：结构与行数已被后续批次改变，现状见
> [`current-state.md`](current-state.md) §4 与 [`code-review-2026-11-10.md`](code-review-2026-11-10.md)；本文件保留当时的判断依据，不再逐行刷新。
> 审计对象：`master` @ `c5acd50` 工作树（含当时 10 个未提交改动）。只读审计，未改任何源码、测试、spec 与计划。
> 行数口径与 `tools/code_health.py` 一致（物理行，含空行；`Measure-Object -Line` 那种"非空行"口径会少 10–25%）。
> 分区底稿在 `out/structure-audit/`（已被 `.gitignore` 忽略，不入库）：`l1-l2-cli.md`、`locate.md`、`score-core.md`、`repo.md`。

## 0. 三问三答

| 问题 | 结论 |
|---|---|
| 有没有该**拆分**的文件？ | 有，但只有 3 个"已顶格"的必须拆：`measure/crop_plan.py`（400/400）、`score/staff/flags.py`（397/400）、`score/staff/rhythm.py`（398/400，且 `read_system_rhythm` 正好 100/100 行）。另有 3 个"下次动到再拆"的条件候选。`tests/` 里 3 个超大测试文件建议按被测模块拆。 |
| 有没有该**合并**的文件？ | 源码层**一个都没有**。现有小文件是 2026-10-26 为 400 行预算拆出的 facade + 实现，合回去普遍超 400 行，或破 spec §5.2 的路径锚点。真正该"合并"的是 7 处**重复真相/重复算法**（单个函数级），不是文件。 |
| 有没有**命名不规范的目录**？ | 没有"格式不规范"（全小写、无中文空格驼峰、与 spec §1.5 一一对应）。有 6 类"同名 / 名实不符 / 未登记 / 孤儿"问题，最值得修的是 `tests/fixtures/staff.py` 与 `tests/fixtures/staff/` 同名冲突，以及 `score/locate/staff` ↔ `score/staff` 同名不同义（只改注释，不改目录）。 |
| 要不要**建二级目录搬文件**？ | **不要**。spec §1.5/§1.6 把文件级布局钉死，`tests/test_spec_refs.py` 机械校验 spec §5.2 的 `路径.py::名字`；搬 `score/locate/staff/` 要改 spec 31 行、`tab/` 17 行，再改约 40 处 import 和 19 个测试文件，而 AGENTS.md 禁止 agent 改 spec。唯一建议的"移动"是 `tests/` 内 6 处对齐（搬进**已存在**的子目录，零 spec 改动）。 |

基线：`tools/code_health.py` → **0 违规**；`pytest tests/test_layers.py tests/test_spec_refs.py tests/test_code_budget.py` → **22 passed**；全量收集 **978 个用例**（`-m "not slow"` 时 903）。也就是说机械门槛都没被踩，真正的问题是"顶格 + 重复 + 未接线"，不是"违规"。

## 1. 该拆分：3 个必须 + 3 个条件

### 1.1 必须拆（任何一个新功能都会撞 400 行硬门槛）

| 文件 | 现状 | 拆法 | 要改 spec？ | 风险 |
|---|---|---|---|---|
| `measure/crop_plan.py` | **400/400 行**，混三件事：裁片分组/缩放、裁片渲染、`crops.json` 指纹清单读写 | 清单持久化搬 `measure/crop_manifest.py`（`_MANIFEST_*` + `_manifest_path/_read_manifest/_write_manifest` + 只此处用的 `import json`，约 45 行）→ crop_plan ≈370 | 是：§1.5 measure/ 目录树补 1 行（Lead） | 低。`_STAFF_PAD_DEG/_TAB_PAD_DEG` 被 §5.2 带路径引用，必须留在原文件 re-export；`tests/measure/test_crop_plan.py` 覆盖指纹复用 |
| `score/staff/flags.py` | **397/400 行**（拆分时 368，之后 28 个提交又 +29），单一 R-17 判据但子关注点可切 | `flag_rules.py`（11 个 `_FLAG_*` + `FlagMark`，~95）+ `flag_ink.py`（墨团/钩数，~215）+ `flags.py`（窗口几何 + `find_flags` + re-export，~160） | **否**：`flags.py` 继续 re-export，§5.2 的 `flags.py::_FLAG_*` 仍成立；测试 import 路径不变 | 低。顺带删 `flags.py:396` 死别名 `_window_bounds` |
| `score/staff/rhythm.py` | **398/400 行** + `read_system_rhythm` 正好 **100/100 行**；混符号检测链 / 音符误差时值 / 逐拍组装 | 保留 facade：`symbols.py`（`_read_symbols` + 共享干符尾复核，~145）、`notes.py`（`duration_of` + `read_system_notes`，~130）、`beats.py`（`read_system_rhythm`，~135）；最小变体只加 `notes.py`（→ ~275 行） | 否（§5.2 无 `staff/rhythm.py::` 引用）；但 §1.5 第 105 行注释枚举了文件名，建议同步 | 中低。`tests/conftest.py:86` 的 monkeypatch 目标要同批改；`staff/read.py:86-100` 有 `_infer_deg/_measure_of` 重复副本可一并去重 |

### 1.2 条件拆（现在 376–392 行，先别动，记录触发条件）

| 文件 | 行数 | 判断 |
|---|---|---|
| `score/verify/onset_anchor.py` | 392 | **不拆**。两半是 R-20"对账 → 缺口补扫"的同一条判据，不是两件事；先做两处内部去重（同小节 x 单链聚类、Δx 样本中位数）→ ~375。将来若拆会被 §5.2 私有常量引用 + "禁止跨模块 import 私有名"双约束卡住 |
| `score/locate/staff/accidental_shapes.py` | 386 | 条件拆：常量+解析字形 vs 取画布/匹配/结构判据。下次调模板/NCC 时做 |
| `score/locate/tab/glyphs.py` | 382 | 条件拆：字形切分/擦线 vs 归一化/模板/自举库（`GlyphLibrary` 单类 109 行）。净增 >15 行时做 |
| `score/locate/staff/dots.py` | 382 | **不拆文件**。单一 R-18 判据；真正的问题是 `_left_neighbour_owner`(88) 与 `find_dots`(87) 两个函数逼近 100 行上限——加逻辑先拆函数 |
| `score/locate/staff/stem_detect.py` | 376 | 保持。12 个函数是一条检测流水线，属"步骤多"不是"混职责" |
| `cli/stage_read.py` | 359 | 可选拆几何证据链（`_geometry_rhythms/_geometry_slides/_tab_evidence` → `cli/geometry_evidence.py`，→ ~280）。当前工作树正在改 `tests/test_cli.py`，等落地再做 |
| `score/tab/facts.py` | 360 | 不必拆（余量 40）。唯一干净边界是页面↔裁片坐标换算（→ `tab/coords.py`） |

**不拆**：`events/render.py`(303)、`writers/gp5/writer.py`(328)、`providers/deepseek_flash/client.py`(274)、`measure/structure.py`(244) 等都 <350 且单一职责。

### 1.3 测试与工具的大文件（不受 400 行预算约束，算导航收益）

| 文件 | 现状 | 建议 |
|---|---|---|
| `tests/score/locate/staff/test_beams.py` | 603 行 / 29 例 | 拆 3：`test_beam_detect / test_beam_layers / test_beam_geometry`（文件已同时 import 这 3 个模块）；`beams.py` 只留 facade 冒烟 |
| `tests/score/staff/test_read.py` | 564 行 / 26 例 | 拆 3：pitch（:99-185）/ accidentals（:186 起）/ anchor（:367 起） |
| `tests/test_cli.py` | 546 行 / 18 例 | 新建 `tests/cli/`（镜像 13 个 cli 模块）拆 4 个文件 |
| `tools/review/check_staff_pitch.py` | 756 行，`evaluate_cases` 单函数 213 行 | 抽纯函数模块（脚本只留 argparse/main）；`check_staff_rhythm.py`(553) 同理 |
| `scripts/template_spike.py`(1350)、`tools/corpus/make_staff_gallery.mjs`(979) | 一次性实验 / 冻结语料生成器 | **不拆**，拆了反而增加复现成本 |
| 其余 300–400 行测试（test_dots/test_accidentals/test_rhythm/test_digits 等） | 与单个 src 模块 1:1 | **不拆**，拆了降低"测试↔实现"映射 |

## 2. 该合并：源码没有，重复代码有 7 处

现有小文件不是"碎片"，是 2026-10-26 `c5678cf`/`8657b4e` 在 400 行预算下拆出的 facade + 实现（`heads/beams/stems/rests/accidentals/digits/tab.read` 是纯 re-export 门面，locate 侧合计 296 行）。**合回去不成立**：

- 行数直接超限：`stem_model+stem_detect=430`、`glyphs+glyph_svg=473`、`tab/digit_read+digit_scan=515`、`tab/apply+tab/facts=525`、`pitch+read=389`（且关注点不同）；
- spec §5.2 用 `file.py::name` 把文件路径当契约：locate 侧 35 个非 `__init__` 模块里 **21 个**被精确路径钉死，`beam_layers.py::column_bands` 这类引用让 `beam_geometry+beam_layers`（373 行，本来可合）也不能合；
- facade 是 spec 引用的锚点，合并等于同时改 spec + 40 处 import + 19 个测试。

**该合并的是重复实现/重复真相**（函数级，不是文件级）：

| # | 重复项 | 位置 | 处置 |
|---|---|---|---|
| 1 | `_uniform_spacing` 12 行两拷贝 | `locate/staff/lines.py:68-79` 与 `locate/tab/lines.py:31-42` | 抽到 `locate/preprocess.py` 公开函数（符合 §1.6"两带共用 CV 原语"），两个 `_*_SPACING_TOL` 常量留在原处 |
| 2 | TAB 带几何 + `_BAND_PAD_DEG=0.50` 两拷贝 | `tab/slides.py:45-71` 与 `tab/digit_scan.py:309-326` | 抽 `digit_scan.band_geometry()` 给 slides 调用，删 ~29 行；注意退化输入返回 `None` 要逐条等价 |
| 3 | `_infer_deg`/`_measure_of` 两拷贝 | `score/staff/rhythm.py:60-74` 与 `score/staff/read.py:86-100` | 拆 rhythm 时搬到 `staff/grid.py`，两边改 import |
| 4 | 退出码表 | `cli/control.py:44-48` 的 if 链重复 `kernel/errors.py:48-57` 的 `ERROR_EXIT_CODE`（表目前只有测试用），且 if 链漏了 `E_SKELETON_UNREAD` | `block()` 改用 `ERROR_EXIT_CODE.get(code, 2)` |
| 5 | `rhythm-geometry.json` 文件名 | `cli/stage_read.py:135` 与 `cli/stage_verify.py:16` 各写一份 | 收进 `cli/geometry_cache.py`（已有 `TAB_GEOMETRY`） |
| 6 | "修复摘要 ≤500 字符"上限 | `providers/client.py`、`measure/{read,schema,structure,rhythm_review}.py` 共 5–6 份 | 至少 L2 内共用 `measure/schema.py::MAX_REPAIR_CHARS` |
| 7 | 死别名/死常量 | `measure/read.py:103-108`（旧私有名兼容块，让 L3 从 `measure.read` 取 `pair_blocks_to_notes`）、`rhythm.py:53 _Symbols`、`tab/read.py:21 _seed_digit`、`geometry_measures.py:40 _TICKS`、`flags.py:396 _window_bounds`、`cli/context.py:18 ZERO_COST` | 删除 + 6 处 import 改指 `measure.align`；纯清理、不破测试、不改 spec |

**最大的结构债不是重复，是未接线**：音高证据整链 `score/staff/read.py`(246) + `pitch.py`(143) + `locate/staff/accidentals{,_locator,_shapes}.py`(681) = **1070 行源码没有产品调用方**（只被测试与 `tools/review/` 用；`cli/` 无动态引用）。要么冻结（删死别名、不新增功能），要么立项 A2 对账接上；删除要 Lead 同批改 spec §2.11 SP-01..08 + §5.2 + 删 `docs/staff-pitch.md`，**不建议在本轮结构优化里做**。另有 `measure/rhythm_review.py`(214，实验线) 与 `eval/score.py`(207，未接 CLI) 按 spec 状态保留，不删。

## 3. 目录命名：没有"格式不规范"，有 6 类语义问题

| # | 问题 | 证据 | 建议 |
|---|---|---|---|
| 1 | **同名冲突**：`tests/fixtures/staff.py`（加载器）与 `tests/fixtures/staff/`（137 个数据文件）同 stem | 现在靠"数据目录没有 `__init__.py`"才解析到模块；哪天有人加 `__init__.py`，import 会静默切到包，测试全红且难查 | 加载器改名 `staff_samples.py`（4 处 import 引用）；数据目录不动 |
| 2 | **同名不同义**：`score/locate/staff/` ↔ `score/staff/`、`score/locate/tab/` ↔ `score/tab/` | 前者是纯几何候选（不认识音高/时值），后者是音高/节奏语义；全限定名唯一但新人易误读 | **不改目录**（要动约 50 处 spec 路径引用 + 40 处 import + 19 个测试），只改两个 `__init__.py` docstring 互指，并在 `docs/current-state.md` 加一句对照 |
| 3 | **测试目录只镜像了一半** | `tests/test_cli.py`、`test_events.py` 平铺根；`test_invariants/test_digit_check` 不在 `tests/score/verify/`；`test_assemble/test_skeleton` 不在子目录；`test_client.py` 不在 `providers/deepseek_flash/`；`test_gp5.py` 不在 `writers/gp5/`。另外 9 个测试目录有 `__init__.py`、7 个没有，两对重名测试文件靠"一边是包"区分 | 4 移动 + 2 改名（零 spec/pyproject 改动）；并定一条 `__init__.py` 规则写进 tests 说明 |
| 4 | **同一概念三个名字** | 根 `corpus/`（真值数据）、`tests/corpus/`（真图验收，全带 `slow` 标记）、`tests/fixtures/`（冻结样本） | `tests/corpus/` → `tests/acceptance/`（可选，约 23 处引用，主要是历史计划） |
| 5 | **名实不符** | `tests/measure/test_global.py` 测 `global_facts`；`measure/prompts/skeleton.md` 实际是"首页头部全局事实" prompt 且 §4.2 表漏登 `keysig.md`；`verify/digit_check.py` 还产 A8/A8b 事实；`tools/review/rhythm_review.py` 与测试名 `test_check_rhythm_review.py` 不一致；`score/assemble/assemble.py::assemble` 目录/文件/函数三重同名 | 改名三处（`test_global_facts.py`、`check_rhythm_review.py`、`staff/pitch`→可选 `build.py`）+ 文档补两行；其余可选 |
| 6 | **未登记 / 孤儿** | `tools/gpverify/` 被 `.gitignore:9` 忽略、spec §1.5/§1.6 未登记，且 3 个脚本写死 3 种 alphaTab 路径（`tools/audit.mjs:22` 的默认目录根本不存在）；`docs/jianpu-tab.md`(312 行) 未入库且无任何索引入口；`.github/workflows/tests.yml` 未入库 ⇒ CI 不生效；`docs/superpowers/` 用工具名当目录名 | 统一 alphaTab 路径并登记（唯一要改 spec 的项）；`jianpu-tab.md` 入库并进索引，或删；`.github/` 入库；`docs/superpowers/` → `docs/plans/`（低成本） |

**不要动的**：`assets/glyphs/`、`corpus/truth/`、`configs/providers/` 的"单儿子目录"是 spec §1.5/§9.3 钉死的；`legacy/` 保留（0 条被 pytest 收集、src/tests 零引用，但 `scripts/template_spike.py:27` 还在读 `legacy/geometry/fixtures-heads/`，8 篇文档引用其行号；只需修 `legacy/README.md` 里已失效的复活步骤）；`scripts/` 与 `tools/` 不合并（spec 写死两个目录名，scripts 在 src/tests/tools 里零引用）。

## 4. 二级目录：明确不建

结论：**源码树不新建二级目录，也不搬文件。** 四条理由：

1. **spec 是唯一权威且已把布局写死**：§1.5 目录树 + §1.6 登记表逐文件列出 `cli/measure/score/locate/{staff,tab}/...`；`tools/code_health.py:42` 甚至把 `legacy` 写进 `SKIP_DIRS` 这种目录级假设。新增目录按 §1.6 必须登记，这活只能 Lead 做。
2. **机械守卫会立刻红**：`tests/test_spec_refs.py` 对 spec §5.2 里带 `/` 的 `路径.py::名字` 按 `SRC / 路径` 精确解析。当前 spec 有 **54 处** locate 路径引用（staff 31 行 / tab 17 行 / 根 6 行），另有 measure/score/cli/writer/kernel 若干；搬 `locate/staff/` 就要改这 31 行 + 约 40 处 import + 19 个测试文件。
3. **收益已被现有约定吃掉**：平铺是"一条 spec 规则 R-12..R-21 ↔ 一个判据文件"的直接映射，文件名前缀（`head_*`、`beam_*`、`stem_*`、`rest_*`、`digit_*`、`accidental_*`、`glyph_*`）已经承担分组；facade 已把大类拆开。分组轴还不唯一（`raster.py` 被 9 个检测器共用、`flags.py` 同时依赖 beams 与 stems），任何二级树都要新增 `staff/common/` 或把共用模块硬塞进某一族。
4. **时机不对**：这套结构 2026-10-26 刚重排完（`c5678cf`/`8657b4e`），`docs/current-state.md:181` 刚同步；此刻搬家让 spec、current-state、19 个测试、40+ import 同时漂。

**唯一建议做的"移动"**（不算建二级目录）：`tests/` 内 4 个文件搬进**已存在**的子目录（`score/verify/`、`score/assemble/`、`score/skeleton/`）+ 2 个改名。零风险、零 spec/pyproject 改动。

**如果确实想做文档的二级目录**：`docs/` 根平铺 12 个 md，可拆 `docs/reports/`（P0/P1/current-state/threshold-audit）+ `docs/design/`（template/stem-flag/jianpu/staff-*），但要改约 25 处交叉链接。建议先做**成本为零**的一步：建 `docs/README.md` 单一索引（现在 README 的"文档地图"缺 5 篇，`current-state.md:213` 说"五个计划"实际有 8 个，`jianpu-tab.md` 是孤儿）。

**什么时候才值得建**：`locate/staff/` 的实现模块超过 ~30 个、或接入第三类谱面（手机照片/视频截图）需要新代码垂直层、或 spec 换大版本时顺带重排。到那时也建议"一次改完 spec + 代码 + 测试"，而不是逐步搬。

## 5. 优先级清单

| 优先级 | 动作 | 收益 | 改 spec？ |
|---|---|---|---|
| P0 | 拆 `flags.py`（3 文件，facade 保锚点） | 解除撞线风险；R-17 三个子关注点可独立测 | 否 |
| P0 | 拆 `crop_plan.py` 的清单持久化（→ `measure/crop_manifest.py`） | 400 行天花板解除，余量 ~30 | 是（§1.5 一行） |
| P0 | 拆 `rhythm.py`（facade + symbols/notes/beats，最小变体只加 notes） | 398/400 + 100/100 双顶格解除 | 否（§1.5 注释同步） |
| P0 | 清 5 处死别名/死常量 + `measure/read.py:103-108` 兼容块 | 去掉 L3 因取配对函数而把 L2 编排整模块带进依赖图的隐藏耦合 | 否 |
| P0 | 合并 2 处真重复（`uniform_spacing`、`band_geometry`） | 删约 40 行，消除"改一处漏一处" | 否 |
| P1 | 未接线音高链决策（冻结 / 立项接线 / 删除） | 1070 行 src + ~1450 行测试 + 137 个 fixture 的去留 | 删除才要改 |
| P1 | `tests/` 4 移动 + 2 改名；拆 3 个超大测试文件 | 测试↔实现一一对应 | 否 |
| P1 | `docs/README.md` 索引 + 补 README 文档地图 + 处理 `jianpu-tab.md` 孤儿 | 消除两份索引 drift | 否 |
| P1 | alphaTab 路径统一 + `tools/gpverify/` 登记 | 照文档跑 audit 不再失败 | 是 |
| P2 | `accidental_shapes.py` / `glyphs.py` 条件拆；`cli/stage_read.py` 拆几何证据链；`tools/review` 拆 `evaluate_cases`；`assemble.py` 改名；修 `legacy/README.md` 复活步骤 | 余量恢复、命名一致 | 部分 |

**不建议做**：任何源码目录搬/改名建二级目录；`scripts/` 与 `tools/` 合并；给 `tools/review/` 建二级目录；整体删除 `legacy/`；给 300–400 行测试继续细分；动 `assets/glyphs/`、`corpus/truth/`、`configs/providers/` 的单儿子结构。

## 6. 验证方式

- 行数/函数长/注释比/私有名：`.venv/Scripts/python.exe tools/code_health.py`（本次 0 违规）。
- 三个守卫：`.venv/Scripts/python.exe -m pytest tests/test_layers.py tests/test_spec_refs.py tests/test_code_budget.py -q`（22 passed）。
- import 图与"谁在用"：对 `src/ tests/ tools/ scripts/` 做 AST 全量扫描 + `git grep` 交叉验证；`git grep import_module/importlib src` 无命中，排除动态 import 漏判。
- 用例基线：`pytest --collect-only -q` → 978 collected（`-m "not slow"` → 903）。
- 本次审计**未**执行：端到端测试、真实 API 调用、任何代码修改、任何 git 写操作。所有拆分边界的行数是静态估算（新增文件会多出 docstring/import 开销，约 +10%）。
