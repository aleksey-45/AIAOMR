# 五线谱小节内节奏判定 实施计划

> **执行状态（2026-10-23，已全部完成）**：任务 0–8 全部执行，里程碑 A/B 全部通过；整支 review 后修掉 2 个 Critical + 5 个 Important（修复提交 `70b6d06..2c20d18`），门未动、仍全绿。
> 19 个提交（`d8b1eee..b5cd8e2`）；实测报告见 [`docs/staff-rhythm.md`](../../staff-rhythm.md)。
> 门数字：逐拍 73/73 = 100%、13/13 单小节盒 `status=ok` 且 `sumMatches`、2/2 多小节休止盒干净、
> 分部件 符干 51/51 / 横梁 51/51 / 符尾 51/51 / 附点 51/51 / 休止字形 22/22+2 条、abstain 0。
> 执行中的计划缺陷与实测订正（含每条 Ruling 的影响）记在 SDD ledger 与报告 §8；本计划仍**不接线**（SP-07/SP-12）。

> **For agentic workers:** REQUIRED SUB-SKILL: Use subagent-driven-development (recommended) or executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** 在 NIGHT DANCER 第 1 页系统 1-5（15 盒 / 26 小节）上，只用五线谱几何（符头、符干、横梁、符尾、附点、休止字形）判出每小节的逐拍时值序列，作为独立对账证据；本版不写 IR、不发报警、不改 CLI 阶段。

**Architecture:** `score/locate/staff/` 新增五个纯 CV 候选模块（`stems` / `beams` / `flags` / `dots` / `rests`），只交位置与字形类别；`score/staff/duration.py` 是纯映射表，`score/staff/rhythm.py` 负责小节归属、x 排序、拍号否决与 abstain。真值冻结在 `tests/fixtures/staff/`，用真图回归测试 + `tools/review/check_staff_rhythm.py` 打分。分两个里程碑：先过"音符时值"门（Task 6），再进"休止符/整小节"（Task 7-8）；门不过就停，不猜、不调阈值。

**Tech Stack:** Python 3.10、numpy、opencv-python-headless、pytest；不引入任何新依赖，不引外部字体，不用 GPU。

**Spec:** `docs/spec-v3.md`（现有 §2.11 的 SP-01..08、§2.1 的 R-12/R-13；本计划新增的 SP-09..SP-13、R-15..R-19、§1.6/§5.2/§9.3 条目见 §0，由 Lead 在开工前写入）。研究依据：`docs/stem-flag-matching.md`。

**Baseline（2026-10-23 实测）:**

- 现有符头/音高层：NIGHT DANCER p1 系统 1-5，**51/51 音、15/15 盒、0 误检、0 abstain**（`tests/corpus/test_staff_pitch.py`）。
- 真值统计（`corpus/truth/NIGHT DANCER.gp5` 经 `tools/dump.mjs`）：13 个单小节盒共 **73 拍 = 51 音符拍 + 22 休止拍**，其中 eighth 及更短 **40 拍**、附点音符 **4 拍**、附点休止 **3 拍**；另有 2 个多小节休止盒（m1-5、m14-21），由骨架阶段处理，本层只要求判出"休止条、无拍"。
- 候选生成本地复现（`out/tmp/stem_flag_probe3.py`，零成本）：期望符干 51，naive 附着 **47/51**；符干厚 p50 **0.141 deg**、长 p5-p95 **3.41-4.11 deg**；横梁 naive 只在 5 对相邻符干上分出 1 层（明显偏少）；符尾候选块 0/1/2 个 = **27/18/2**。结论：符干低风险，**横梁/符尾是主风险**，休止符尚未量过。
- 当前全量 `pytest -q`：**377 passed, 3 skipped, 1 xfailed, 7 errors**（2026-10-23 21:30 实测；7 个 error 全是 `tests/corpus/test_glyph_library.py` 写 `out/tmp/` 被拒的 `PermissionError`，与本计划无关）。

**Non-goals（本计划不做）:** 不接线进 IR/verify/assemble/write、不发报警、不新增 CLI 阶段或事件；不做双声部、三连音、装饰音、跨系统连梁、tremolo；不判 onset/tick（横坐标只用于"谁在谁左边"）；不用横向间距或拍格反推时值；不处理整小节单休止符（本页没有样本，遇到给 `rest_unknown`）。**弱起、与弱起互补的末小节、跨系统切分小节也不纳入本层**：它们与漏读在图形上同形，本层只记 `sumMatches=false / underfilled`，不猜是哪一种；要覆盖它们，需要先改真值加载（`load_truth` 要求每小节和==拍号）、A1 口径与 GP5 writer，另立计划（该范围决定已于 2026-10-23 经用户确认）。

**结论（开工前判断）:**

- **可以做，但要分两段验收。** 符头/音高已经 51/51 零误检，输入基础够；符干结构法是低风险（naive 已 47/51）。横梁和符尾是主风险（naive 横梁只出 1 层、符尾候选数不对），所以 Task 3/4 各设一个真图硬门，过不了就停在那一任务，不进入时值。
- **只做"音符时值"证据的话，做到 Task 6 就可以交付**（里程碑 A）：51 个音符的时值序列可判定、可对账，不碰休止符。
- **要做"整小节逐拍"（例如给 A1 做独立否决证据），必须完成 Task 7-8**：本页 13 个单小节盒里有 12 个含休止符，不认休止就无法验证拍和。休止符是本页唯一没被旧探针量过的部分，所以放在里程碑 A 之后、单独设门。
- **接线（把几何节奏写进 IR/报警/复读）不在本计划**：等 Task 8 的数字出来后再由用户决定是否另立计划；本层先做"证据"，不改变任何现有阶段行为（SP-12）。

---

## 0. 开工前置（Lead，不计入任务）

### 0.1 规范增补

开工前由 Lead 改 `docs/spec-v3.md`，执行 agent 不改规格：

1. **§1.6 目录说明** 第 141、142 行：`score/locate/staff/` 的"禁止任何音高/时值/谱号语义"改为"禁止音高/谱号语义；只允许输出符干/横梁/符尾/附点/休止的几何与字形类别（R-15..R-19），时值语义只在 `score/staff/duration.py` 换算"；`score/staff/` 允许输出本地 dataclass 节奏证据（不写 IR、不报警、不改阶段）。
2. **§2.1** 在 R-14 后增加：

| ID | 规则 |
|---|---|
| R-15 | **符干候选**用结构法：按页统计符干厚度（横向段长度直方图众数），逐列取最长暗行程（允许 ≤0.10 格小断裂），相邻列合并成一根符干；只输出 `Stem(x/top/bottom/thickness/direction/head_index)`，不输出时值。判据在 `score/locate/staff/stems.py` |
| R-16 | **横梁候选**：去谱线/去符干后，按预期梁厚（=符干厚的 1.5-3 倍）做 3×3 平滑 + 圆盘闭运算挑出梁候选连通域，再按宽度、平均厚度、中心线最小二乘斜率过滤。对每个候选分层：**倾斜梁先把带内像素按拟合斜率做坐标剪切再按行投影分层**；层厚必须落在预期梁厚带里；同一层、同厚度、端点相接的相邻段**合并成整条梁线**。一条梁线覆盖到的每根符干各记一次入射——**长梁不能按相邻符干对重复计数**；只接一端的短段是 beam hook（部分梁），只给那根符干一层。`layer` 从最靠符干自由端数起。只输出 `Beam`，不输出时值。判据在 `score/locate/staff/beams.py`（对齐 Audiveris BEAMS 的 elementary beams / beam hooks 与"合并成整条梁"的做法） |
| R-17 | **符尾候选**：只在自由端没有横梁入射的符干上找；窗口 = 自由端右/左侧 0.05-1.40 格、上下各 1.80 格；窗口内按行分组的墨迹段数就是钩数（1-3），不成形给 `None` 并 abstain，**禁止猜**。只输出 `FlagMark`。判据在 `score/locate/staff/flags.py` |
| R-18 | **附点候选**：锚点是符头或休止字形右侧（左边缘向右 0.35-1.30 格、y 差 ≤0.55 格）；墨点尺寸/长宽比过滤；第二个点再右 ≤0.90 格。断音点画在符头另一侧，不得计入。只输出 `DotMark(count=1/2)`。判据在 `score/locate/staff/dots.py` |
| R-19 | **休止字形候选**：灰度图去谱线行后做连通域，按"x 重叠 ≥45%、纵向间隙 ≤0.60 格"合并被谱线切断的碎片；输出 `RestMark(kind ∈ {bar, rect_sits, rect_hangs, squiggle, hook, unknown}, hooks, dots)`。`rect_sits`=下沿贴线（二分休止）、`rect_hangs`=上沿贴线（全休止）、`squiggle`=四分休止、`hook`=八/十六/三十二分休止（`hooks`=1/2/3）、`bar`=多小节休止条；认不准给 `unknown`。判据在 `score/locate/staff/rests.py` |

3. **§2.11** 在 SP-08 后增加：

| ID | 规则 |
|---|---|
| SP-09 | 时值**只许**由几何符号判：符头实心/空心、符干有无、入射横梁层数、符尾钩数、附点个数、休止字形类别。**禁止**用横向间距/拍格反推时值或 onset，**禁止**用模型读数或真值反推 |
| SP-10 | 每根符干的横梁条数 = **入射横梁段条数**，不是"两根符干之间的行数"；有梁入射的符干不数符尾；横梁与符尾同时非零判 `beam_flag_conflict`。**横梁层数与符尾钩数是同一个"短音符层级信号"，时值映射按两者相加**（主流实现 oemer 在 rhythm 步也把 beams/flags 合并计数） |
| SP-11 | 判不准就 abstain，必须带原因（`head_fill_unknown` / `stem_missing` / `beam_flag_conflict` / `levels_gt_3` / `flag_unknown` / `dot_unknown` / `rest_unknown` / `multi_rest` / `no_symbols`）；**`status` 只表示符号判定**（ok/partial/unknown），**小节和的判定单独用 `sumMatches` + `sumReason`**（complete / underfilled / overfilled / multi_rest / no_symbols / no_time_signature / symbols_unknown）。`sumMatches=false` 只记录、不判错、**不调整时值、不补休止**：弱起、与弱起互补的末小节、跨系统切分的小节、漏读/排版错在图形上可能同形，本层不猜是哪一种 |
| SP-12 | 本版输出 `list[MeasureNoteSet]`（Task 6）与 `list[MeasureRhythm]`（Task 8），都是本地 frozen dataclass，不进 `kernel/`；不写 IR、不发报警、不改 CLI/事件（与 SP-07 同口径），只被测试与审核工具消费 |
| SP-13 | 验收：NIGHT DANCER p1 系统 1-5、15 盒（13 单小节 + 2 多小节休止）、73 拍（51 音符拍 + 22 休止拍）；门见 Task 6/8；真值必须 `tools/dump.mjs` 现导并校验每小节 tick 和 == 拍号；fixtures 冻结样本，测试离线回放 |

4. **§5.2** 逐行登记本计划各任务 `Interfaces` 里列出的全部 `_*` 常量（路径::常量名 + 规则号），并给每个常量补一条锁值测试（照 `tests/score/locate/staff/test_heads.py` 的参数化写法）。
5. **§9.3** 在语料表补一行：`tests/fixtures/staff/` 同时包含 p1 系统 1-5 的节奏真值（`manifest.json` 的 `truthRhythm`，人工读图标注的 `beams`/`flags`）与真图字形裁片（符尾/附点/休止）。

### 0.2 测试与写盘约定

- 新测试**只读 fixtures**，不写 `out/`（当前沙箱里 `out/` 不可写；`tests/corpus/test_glyph_library.py` 的 7 个 error 就是它写 `out/tmp/` 造成的，与本计划无关）。
- 验收工具默认打印表格/JSON，不落盘；需要图时用 `--overlay-dir` 指向 pytest tmp 或系统临时目录，不写 `out/`。
- 开工前先跑一次 `pytest -q`，确认基线是绿的（或失败只来自 `out/` 权限问题，与本计划无关）；本计划不修 `out/` 问题。开工前先确认当前 HEAD 与写作用域：仓库里可能还有并发的 R-14/字形工作线在提交，**本计划开工后串行做，不要与其他写作用域并行**。
- 执行完成后由 Lead 统一更新 `docs/current-state.md` 与 README 的进度表；执行 agent 不改这两份文档（Task 8 只写 `docs/staff-rhythm.md`）。

---

## 与主流方案核对（外部资料，2026-10-23）

查了四类 OMR 实现（Audiveris / oemer / homr / SMT 系列）、商用闭源套件，以及 MUSCIMA++ / DeepScores 的标注定义与一篇 OMR 综述。结论：本计划落在"传统结构法"这一支，技术路线与主流一致，**不需要推翻**；补 4 处细节即可（见本节末尾）。

| 主流做法 | 来源 | 本计划对应 | 结论 |
|---|---|---|---|
| **符干厚度按页统计**：去掉谱线/小节线/谱号区后，统计横向黑行程长度直方图的峰值；再用"细长竖直段（vertical filaments）+ 斜率/直度/长度/洁净度"筛选，断口允许小间隙 | Audiveris `STEM_SEEDS`（[原文](https://audiveris.github.io/audiveris/_pages/explanation/steps/stem_seeds/)） | Task 2 的"按页估厚度 + 列行程 + 合并 + 过滤" | 一致，采纳 |
| **横梁 = 填充平行四边形**：去谱线、去符干（抹掉长度小于最大符干厚的横向 run）、中值+高斯、用"梁厚圆盘"做闭运算挑候选、二值化、按 run 连 glyph；按宽度/平均厚度/中心线斜率过滤；厚结构拆成薄层；最后转成 elementary beams 与 **beam hooks（部分梁/短梁）**；多小节休止条是 BEAMS 的副产物 | Audiveris `BEAMS`（[原文](https://audiveris.github.io/audiveris/_pages/explanation/steps/beams/)） | Task 3 的"去线/去干 + 行覆盖率分层 + 一端 attach 的部分梁"与 Task 7 的 `bar` | 简化但同构；部分梁（beam hook）必须保留，已写进任务 |
| **种子与完整符干分开**：STEM_SEEDS 只找种子，真正的完整符干在后续 `STEMS` 步用 heads/beams 拼；真图符干会断、会与头/梁连接损坏 | Audiveris `STEM_SEEDS`/`STEMS`（[STEMS 文档暂缺](https://audiveris.github.io/audiveris/_pages/explanation/steps/stems/)） | Task 2 直接出完整符干并配对；门要求 51/51 | 第一版够用；门不过时按"种子→完整符干恢复"补，不预做 |
| **节奏提取里 beams 与 flags 是同一个层级信号**：oemer 明说 "The latter two (beams, flags) are considered the same thing in the extraction"，在 note group 中心 x 向左右、y 到最近音符/符干方向的小区域里数梁/尾条数；dot 单独先扫（先减掉其它符号预测图再找小点） | oemer `Rhythm Extraction`（[README](https://github.com/BreezeWhite/oemer)） | `note_duration` 把 `beams` 与 `flags` 相加成 1/2/3 级；附点单独判 | 一致，采纳；Task 5 补"先抹掉已检出的头/干/梁再找墨点" |
| **休止符/符尾/附点用训练分类器**：oemer 用 SVM 在 DeepScores 上分类 rest / flag 等符号；Audiveris 有独立符号分类器 | oemer README；Audiveris `SYMBOLS`（文档暂缺） | 本计划用规则/字形类别 + 真图 fixtures（单字体、单页） | 可行但样本面窄；外推前必须扩字体/分辨率样本，报告里写清 |
| **端到端 transformer**：SMT / SMT++ 直接从整页图出符号序列，不经过显式 primitives；homr 用 Polyphonic-TrOMR 做 staff 级符号序列，无显式坐标 | SMT [arXiv:2402.07596](https://arxiv.org/abs/2402.07596)、SMT++ [arXiv:2405.12105](https://arxiv.org/abs/2405.12105)、homr [README](https://github.com/liebharc/homr) | 不采用：仓库红线禁深度模型/GPU/AGPL/新依赖，且端到端黑箱没有可信 abstain 与证据链 | 只作趋势核对，不入选 |
| **商用闭源套件**：PhotoScore/NotateMe、SmartScore、ScanScore、PlayScore 2 等，厂商自测准确率很高，但不可批量驱动、导出多要付费、不可嵌入 | Neuratron 官网（[PhotoScore](https://www.neuratron.com/PhotoScore.htm)）、第三方横评页（[trysheetly benchmark](https://www.trysheetly.com/compare/omr-benchmark)，作者自述有利益相关） | 不采用：不能作为本地依赖，也不能当独立证据层 | 只作市场核对 |
| **数据集与评测**：MUSCIMA++ 用 notation graph（notehead/stem/beam 等 primitives，音符由关系重建）；DeepScores 用原子符号类（如 `noteheadBlack` + `flag8thUp`），且明确不标 stems/beams；OMR 评测至今没有统一标准 | [MUSCIMA++](https://github.com/OMR-Research/muscima-pp)、[DeepScores](https://arxiv.org/abs/1804.00525)、[OMR 综述](https://arxiv.org/abs/2006.07885) | 真值 = 目标曲 `corpus/truth/NIGHT DANCER.gp5` 的 dump + 人工读图标注 primitives；门按 primitive/盒计数 | 思路一致（primitive 级），但**不宣称与公开 benchmark 可比** |
| **抹谱线会伤符号**：综述指出简单去谱线会让与线相切的符号破碎；MUSICMA++ 也记录 staff-removal 把符干像素一起削掉 | OMR 综述（[ar5iv](https://ar5iv.labs.arxiv.org/html/2006.07885)）、MUSICMA++ README | 本计划只"忽略"谱线行、不做等距整行抹除；符干允许小间隙桥接 | 与"保留谱线/延迟移除"一派一致；继续坚持 |

**一个 2026-08 的外部横评**（Sheetly 自测，作者在卖其中一个引擎，只能当方向参考）在 31 首干净渲染上按 strict F1（音高、小节内 onset、时值**全对**才算一个音）给 Audiveris 88.43%、oemer 38.45%；同一批模拟手机照片 Audiveris 50.43%、oemer 9.81%；OMR-NED 干净页 Audiveris 0.216（越低越好）。方向上说明两件事：**干净印刷谱上规则结构法仍是开源最强基线**（与我们"电脑导出清晰图"的输入吻合），以及**节奏错一个音就直接扣分**——这正是本计划把时值判定放在第一段、并逐音设门的原因。厂商自测的 ">99.5%" 不可复核，不作依据。

**由核对得出的 4 处修订（已落到任务里）:**

1. R-16/SP-10 明确 "beam hooks（部分梁/短梁）" 与 "beams+flags 同一层级信号"——Task 3 的"一端 attach 的梁"就是 beam hook；时值映射按两者相加。
2. Task 5 找墨点前先抹掉已检出的符头/符干/横梁区域（oemer 先减符号图的做法），减少头/干边缘被当附点。
3. Task 2 的符干门不过时，按 Audiveris 的 "STEM_SEEDS → 完整符干（用 heads/beams 拼）" 思路补恢复；第一版不预做，避免 YAGNI。
4. Task 7 的休止符是**单字体规则分类**；主流用训练分类器正说明它跨字体不稳。报告里必须写"只在 NIGHT DANCER p1 字体上验过"。

**不采用的主流做法**：oemer 的 "Beat Adjustment" 会给小节补休止符配平（与仓库"禁止程序补写休止"红线冲突）；本计划遇到拍和不符只记 `sumMatches=false / underfilled`，不补、不判错。

---

## Global Constraints

以下每一条都是硬约束；任务里不再重复。

1. 先写失败测试，跑一遍确认失败，再动实现；一次提交只做一件事，提交前缀用 feat/test/docs。
2. 不引入新依赖；不引 Audiveris/homr/oemer/深度模型/GPU/外部字体。
3. 所有几何阈值以格（deg）表达，禁止绝对像素；常量必须登记 §5.2 并补锁值测试；代码里不许出现表外魔数。
4. `score/locate/staff/` 只出几何/字形类别，不出音高/时值/谱号语义；时值换算只在 `score/staff/duration.py`。
5. 判不准就 abstain，必须带原因；漏检不补、不猜；**不许为了让测试变绿改阈值、放宽断言、删测试**，过不了门就停下来报告。
6. 不写 IR、不发报警、不改 CLI/`events.py`/`kernel/contracts.py`；只有测试和审核工具消费新层输出。
7. 真值只来自 `corpus/truth/NIGHT DANCER.gp5` 经 `tools/dump.mjs` 的现导结果；fixtures 是它的冻结副本，必须有一条"fixtures == 现导真值"的交叉复核测试（设了 `AIAOMR_STAFF_TRUTH` 时跑）。
8. 符号顺序只按 x 升序；横坐标不参与时值/onset 计算；拍号只做否决，不用来反推时值。
9. 新增文件不要改 `tests/test_layers.py`（它按目录树自动扫描，无逐包白名单）；新目录才需要登记 spec §1.6。

---

## Review Focus

按"最可能咬住使用者"排序。每条都要有对应任务里的测试兜住：

1. **横梁层数错**：m6 型（附点八分 + 十六分，第二层是只接一根符干的部分梁）最容易把 16th 判成 8th 或反之。Task 3 的 m6 真图门锁死入射层数 [1,2,1,1,0,0]。
2. **符尾与横梁互斥**：m7/m9/m11/m22 型有未连梁的八分音符，认不出符尾会把八分判成四分；反过来把短梁当符尾会判短。Task 4 用 51 个音符的 `flags` 期望 + "有梁符干不得有符尾"互斥测试锁死。
3. **休止符贴线判据**：二分休止（下沿贴中间线）与全休止（上沿贴线）在低分辨率下只差几个像素；m7/m23/m25 三个二分休止是真图样本，多小节休止条是负样本。Task 7 用 3 类真图字形 fixture + 2 个 bar 门锁死。
4. **附点与断音点/休止附点混淆**：4 个附点八分在 m6/m8/m10/m12，3 个附点四分休止在 m22/m24/m26；点只认右侧，断音点/左侧装饰不得计入。Task 5 与 Task 7 各有一组 fixture。
5. **断裂符干 / 被梁盖住的符干 / 连音弧**：naive 附着只有 47/51；p1 里 m12 第 7 拍（八分）到 m13 第 1 拍（四分）有一条跨小节连音。Task 2 的真图符干门要求 51/51；Task 6 的里程碑 A 门逐音比较，天然覆盖这条连音两端按**书写时值**判（八分、四分），连音不改时值、不参与本层。

---

## 文件结构

| 操作 | 文件 | 职责 |
|---|---|---|
| 改 | `tests/fixtures/staff/manifest.json` | 加 `truthRhythm`（26 小节逐拍 truth + `beams`/`flags` 人工标注） |
| 改 | `tests/fixtures/staff.py` | `BeatSpec`、`MeasureExpectation.beats`、`note_beats` |
| 建 | `src/aiaomr/score/locate/staff/stems.py` | 符干候选（R-15） |
| 建 | `src/aiaomr/score/locate/staff/beams.py` | 横梁段/层（R-16） |
| 建 | `src/aiaomr/score/locate/staff/flags.py` | 符尾钩数（R-17） |
| 建/改 | `src/aiaomr/score/locate/staff/dots.py` | 符头/休止附点（R-18；Task 8 补 `rests` 锚点） |
| 建 | `src/aiaomr/score/locate/staff/rests.py` | 休止字形（R-19） |
| 建 | `src/aiaomr/score/staff/duration.py` | 符号类别 → 时值名（SP-09/10） |
| 建 | `src/aiaomr/score/staff/rhythm.py` | 小节归属/排序/拍号否决/abstain（SP-11/12） |
| 改 | `src/aiaomr/score/verify/invariants.py` | 抽出公共 `ticks_of_duration(duration, dots)`，`ticks_of` 改调它 |
| 建 | `tools/review/check_staff_rhythm.py` | 审核/验收工具（逐盒表 + JSON + 门） |
| 建/改 | `tests/score/locate/staff/test_{stems,beams,flags,dots,rests}.py` | 合成图单元测试 |
| 建 | `tests/score/staff/test_{duration,rhythm}.py` | 映射与组装单测 |
| 建/改 | `tests/corpus/test_staff_rhythm.py` | 真图 A 段（fixtures）+ B 段（组件门/里程碑门） |
| 建 | `tests/fixtures/staff/flags/`、`tests/fixtures/staff/rests/` | 真图字形裁片 + manifest |
| 建 | `docs/staff-rhythm.md` | 真图实测报告（Task 8） |

写作用域按任务划分；本计划串行执行，后一任务改前一任务的文件时**只改**自己列出的位置。

---

### Task 1: 真值与逐拍期望进 fixtures

**Files:**
- Modify: `tests/fixtures/staff/manifest.json`
- Modify: `tests/fixtures/staff.py`
- Create: `tests/corpus/test_staff_rhythm.py`

**Interfaces:**
- Produces: `BeatSpec(duration: str, dots: int, rest: bool, beams: int | None = None, flags: int | None = None)`；`MeasureExpectation.beats: tuple[BeatSpec, ...]`（`multi_rest > 1` 的盒为 `()`）与 `.note_beats`；`StaffCase.measures` 不变。
- Produces: `manifest["truthRhythm"]: dict[str, list[dict]]`，键是**真值小节号**（1..26），值按谱面顺序；多小节休止的每个真值小节写一条 `{"duration":"whole","dots":0,"rest":true}`（只作交叉复核，装入盒时丢弃）。

- [x] **Step 1: 写会失败的测试**

`tests/corpus/test_staff_rhythm.py`：

```python
"""五线谱小节内节奏的真图回归（SP-09..SP-13；离线，只读 fixtures）。"""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
TRUTH_EXPORT = Path(os.environ["AIAOMR_STAFF_TRUTH"]) if os.environ.get("AIAOMR_STAFF_TRUTH") else None
REQUIRES_TRUTH_EXPORT = pytest.mark.skipif(
    TRUTH_EXPORT is None or not TRUTH_EXPORT.exists(),
    reason="需要 AIAOMR_STAFF_TRUTH 指向 tools/dump.mjs 导出的真值 JSON",
)


def _cases():
    from tests.fixtures.staff import load_cases
    return load_cases()


def _single_boxes():
    return [m for case in _cases() for m in case.measures if m.multi_rest == 1]


def test_rhythm_fixture_totals():
    """SP-13 的数字：13 个单小节盒 / 2 个多小节休止盒 / 73 拍。"""
    cases = _cases()
    boxes = [m for case in cases for m in case.measures]
    assert len(boxes) == 15
    assert len([m for m in boxes if m.multi_rest > 1]) == 2
    single = _single_boxes()
    assert len(single) == 13
    note_beats = [b for m in single for b in m.note_beats]
    rest_beats = [b for m in single for b in m.beats if b.rest]
    assert len(note_beats) == 51
    assert len(rest_beats) == 22
    assert sum(b.duration in {"eighth", "16th", "32nd"} for b in note_beats) == 40
    assert sum(b.dots for b in note_beats) == 4
    assert sum(int(b.beams) for b in note_beats) == 24
    assert sum(int(b.flags) for b in note_beats) == 20


def test_representative_beat_sequences():
    by_measure = {m.truth_measures[0]: m for m in _single_boxes()}
    assert [(b.duration, b.dots, b.rest) for b in by_measure[6].beats] == [
        ("eighth", 1, False), ("16th", 0, False), ("eighth", 0, False), ("eighth", 0, False),
        ("eighth", 0, True), ("eighth", 0, False), ("eighth", 0, True), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[7].beats] == [
        ("half", 0, True), ("eighth", 0, True), ("eighth", 0, False),
        ("eighth", 0, False), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[22].beats] == [
        ("eighth", 0, False), ("quarter", 0, True), ("eighth", 0, False),
        ("quarter", 1, True), ("eighth", 0, False),
    ]
    assert [(b.duration, b.dots, b.rest) for b in by_measure[13].beats] == [
        ("quarter", 0, False)] * 4


def test_multi_rest_boxes_have_no_beats():
    multi = [m for case in _cases() for m in case.measures if m.multi_rest > 1]
    assert len(multi) == 2
    assert all(m.beats == () for m in multi)


def test_beam_and_flag_annotations_match_durations():
    """人工标注与真值时值自洽：每拍 beams+flags 的层数 == 时值应有的层数。"""
    levels = {"eighth": 1, "16th": 2, "32nd": 3}
    for box in _single_boxes():
        for beat in box.note_beats:
            assert (int(beat.beams) + int(beat.flags)) == levels.get(beat.duration, 0), beat


@REQUIRES_TRUTH_EXPORT
def test_manifest_rhythm_matches_truth_export():
    truth = json.loads(TRUTH_EXPORT.read_text(encoding="utf-8"))
    by_index = {int(m["index"]): m for m in truth["measures"]}
    tokens = {1: "whole", 2: "half", 4: "quarter", 8: "eighth", 16: "16th", 32: "32nd"}
    for number in range(1, 27):
        expected = [
            (tokens[b["duration"]], int(b["dots"]), bool(b["rest"]))
            for b in by_index[number]["beats"]
        ]
        actual = [(b["duration"], int(b["dots"]), bool(b["rest"])) for b in _truth_rhythm()[str(number)]]
        assert actual == expected, number
        assert sum(int(round({1: 32, 2: 16, 4: 8, 8: 4, 16: 2, 32: 1}[tokens[b["duration"]]] * {0: 1.0, 1: 1.5, 2: 1.75}[b["dots"]])) for b in by_index[number]["beats"]) == 32


def _truth_rhythm() -> dict:
    from tests.fixtures.staff import load_manifest
    return load_manifest()["truthRhythm"]
```

- [x] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py -v`
Expected: FAIL，`MeasureExpectation` 没有 `beats` / `note_beats`；manifest 没有 `truthRhythm`。

- [x] **Step 3: 实现 loader 与 manifest 数据**

`tests/fixtures/staff.py` 加：

```python
@dataclass(frozen=True)
class BeatSpec:
    duration: str
    dots: int
    rest: bool
    beams: int | None = None
    flags: int | None = None


def _beats_of(box: dict, truth_rhythm: dict) -> tuple[BeatSpec, ...]:
    if int(box["multiRest"]) > 1:
        return ()
    out: list[BeatSpec] = []
    for number in box["truthMeasures"]:
        for beat in truth_rhythm[str(number)]:
            out.append(BeatSpec(
                duration=beat["duration"],
                dots=int(beat["dots"]),
                rest=bool(beat["rest"]),
                beams=beat.get("beams"),
                flags=beat.get("flags"),
            ))
    return tuple(out)
```

`MeasureExpectation` 增字段 `beats: tuple[BeatSpec, ...]` 和属性：

```python
@property
def note_beats(self) -> tuple[BeatSpec, ...]:
    return tuple(beat for beat in self.beats if not beat.rest)
```

`load_cases` 里从 `manifest["truthRhythm"]` 传参生成。

`manifest.json` 增加 `truthRhythm`，逐小节数据来自 `out/tmp/nd_truth.json`（`tools/dump.mjs` 导出，不入库），并用上面的 `beams`/`flags` 人工读图标注：

| 盒型（真值小节） | `beams`（按非休止拍顺序） | `flags` |
|---|---|---|
| m6/m8/m10/m12 | `[1, 2, 1, 1, 0, 0]` | `[0, 0, 0, 0, 1, 1]` |
| m7 | `[0, 1, 1]` | `[1, 0, 0]` |
| m9 | `[0]` | `[1]` |
| m11 | `[0, 0, 1, 1]` | `[1, 0, 0, 0]` |
| m13 | `[0, 0, 0, 0]` | `[0, 0, 0, 0]` |
| m22/m24/m26 | `[0, 0, 0]` | `[1, 0, 1]` |
| m23/m25 | `[0, 0]` | `[0, 0]` |

多小节休止的真值小节（1-5、14-21）每条写 `{"duration":"whole","dots":0,"rest":true}`。标注依据：m6 型第一、二拍是一个连梁组（第二层只接 16 分那根符干）；第三、四拍一组；第五、八拍是独立八分（带符尾）；m7 第 2-3 个八分一组、第 1 个八分独立；m11 最后两个八分一组；m22 型三个八分各自独立。标注完成后用 `tools/review` 的叠加图抽查一遍（Task 6 才有工具，可先用 `out/tmp` 的一次性脚本），标错可以改标注并写明依据，**不能改代码去迁就标注**。

- [x] **Step 4: 跑测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py -v`
Expected: A 段 5 passed；没设 `AIAOMR_STAFF_TRUTH` 时交叉复核那条 skip。

再跑 `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_pitch.py -q`，确认 loader 改动没有破坏音高回归。

- [x] **Step 5: 提交**

```bash
git add tests/fixtures/staff/manifest.json tests/fixtures/staff.py tests/corpus/test_staff_rhythm.py
git commit -m "test(rhythm): 冻结五线谱逐拍真值与横梁/符尾标注（SP-13）"
```

---

### Task 2: 符干候选（R-15）

**Files:**
- Create: `src/aiaomr/score/locate/staff/stems.py`
- Create: `tests/score/locate/staff/test_stems.py`
- Modify: `tests/corpus/test_staff_rhythm.py`

**Interfaces:**
- Consumes: `NoteHead`（`score/locate/staff/heads.py`，字段 `x/y/width/height/filled/score`）、`System.staffLines`。
- Produces:

```python
@dataclass(frozen=True)
class Stem:
    x: float
    top: float
    bottom: float
    thickness: float
    direction: Literal["up", "down"] | None
    head_index: int | None

def find_stems(arr: np.ndarray, system: System, deg: float, heads: list[NoteHead]) -> list[Stem]
```

- 常量（登记 §5.2，名字照抄）：`_THICKNESS_HIST_DEG=(0.05, 0.40)`、`_STEM_THICKNESS_DEG=(0.08, 0.30)`、`_STEM_LENGTH_DEG=(1.2, 5.0)`、`_STEM_GAP_DEG=0.10`、`_STEM_COL_MERGE_DEG=0.06`、`_STEM_ATTACH_DX_DEG=0.85`、`_STEM_ATTACH_DY_DEG=0.70`、`_STEM_SLOPE_MAX=0.15`、`_STEM_PAGE_THICKNESS_FALLBACK_DEG=0.14`、`_STEM_BAND_PAD_DEG=6.0`（检测带外拓：符干实测 3.41-4.11 格 + 加线音符头偏移，2.5 格是符头带的参数，不够符干用）。

- [x] **Step 1: 写会失败的单元测试**

`tests/score/locate/staff/test_stems.py`（合成图辅助：`_page()` 画 5 条 1 px 谱线；`_stem()` 画竖向墨迹；`NoteHead(x=…, y=…, width=1.0*deg, height=0.95*deg, filled=True, score=0.9)` 手工构造，不依赖符头检测）：

```python
def test_attaches_up_stem_to_head():
    deg = 12.0
    arr = _page(deg)
    _stem(arr, x=200, top=60, bottom=100, thickness=2)   # 头在 bottom=100 附近，干朝上
    head = NoteHead(x=200.0, y=100.0, width=1.0 * deg, height=0.95 * deg, filled=True, score=0.9)
    stems = find_stems(arr, _system(deg), deg, [head])
    assert len(stems) == 1
    assert stems[0].head_index == 0
    assert stems[0].direction == "up"
    assert 3.0 <= (stems[0].bottom - stems[0].top) / deg <= 4.5


def test_direction_down():
    ...  # 干在头下方，断言 direction == "down"


def test_bridges_staff_line_gaps():
    ...  # 在每根谱线行把符干抠掉 2 px，仍然只出一根 stem


def test_barline_is_not_attached():
    ...  # 画一条贯穿谱表、贴小节框边界的竖线；不与任何符头配对，head_index 全为 None


def test_thickness_outside_band_is_rejected():
    ...  # 3 px 宽的粗竖条（deg=12 时 0.25 格可以，但 6 px=0.5 格不行）不出候选


def test_stem_table_is_deterministic():
    ...  # 同输入调两次，Stem 列表逐字段相等


def test_finds_stem_far_below_staff():
    ...  # 符头在谱表下方 4 格、符干朝上：仍在检测带内（2.5 格带的实现会漏掉）


def test_constants_are_registered():
    from aiaomr.score.locate.staff import stems
    assert stems._STEM_THICKNESS_DEG == (0.08, 0.30)
    assert stems._STEM_LENGTH_DEG == (1.2, 5.0)
    assert stems._STEM_BAND_PAD_DEG == 6.0
```

- [x] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_stems.py -v`
Expected: FAIL，`ModuleNotFoundError: aiaomr.score.locate.staff.stems`。

- [x] **Step 3: 实现 `find_stems`**

按 R-15：

1. 取检测带：`system.staffLines` 上下各 `_STEM_BAND_PAD_DEG`（6 格；符干长 3.41-4.11 格 + 加线音符偏移，2.5 格是符头带的参数、不够用），再按裁片边界裁剪；**若 `system.tabLines` 非空，下界取 `tabY0 - 1 格`**，防止 TAB 带进符干厚度直方图与候选（fixtures 的 `tabY0=0` 表示没有 TAB 带）；`dark = arr < adaptive_cut(arr)`；谱线行整行按 run 厚度置 False（这里只做"忽略"，不按等距网格抹，避免旧层把符号切坏）。
2. 按页估厚度：**只在五条谱线上下各 1 格内**统计横向暗段长度（Audiveris 的 core staff area 口径；检测带外拓的 6 格会把标题/小节号/文字笔画带进来，污染直方图），取 `_THICKNESS_HIST_DEG` 范围内的众数（换算成格）；没有众数就用 `_STEM_PAGE_THICKNESS_FALLBACK_DEG`。
3. 逐列取最长暗行程，允许 `_STEM_GAP_DEG` 以内的小断裂；同一根符干的相邻列（间距 ≤ `_STEM_COL_MERGE_DEG`）合并，合并后的 x 跨度 = 厚度。
4. 过滤：厚度 ∈ `_STEM_THICKNESS_DEG`、长度 ∈ `_STEM_LENGTH_DEG`、（若测得出）斜率 ≤ `_STEM_SLOPE_MAX`；长度接近谱表全高、且 x 距小节边界 <0.2 格的候选直接丢（小节线）。
5. 和符头配对：|dx| ≤ `_STEM_ATTACH_DX_DEG`、自由端到符头中心 |dy| ≤ `_STEM_ATTACH_DY_DEG`，取最近符头；一根符干最多配一个符头（和弦本页没有；出现多符头时只保留最近，其余交给上层 abstain）。方向：自由端在符头上方 = `"up"`，下方 = `"down"`；配对不上给 `head_index=None`。
6. 输出按 x 升序。

> 主流对照：Audiveris 把这一步拆成 `STEM_SEEDS`（只出种子）与 `STEMS`（用 heads/beams 拼完整符干），因为真图符干会断、会与头/梁连接损坏。本任务第一版直接出完整符干；**如果 51/51 门过不了**，再按这个思路补"种子 + 按头/梁对齐恢复"，新增常量照 §5.2 登记，不预做。

- [x] **Step 4: 跑单元测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_stems.py -v`
Expected: PASS。

- [x] **Step 5: 加真图符干门并跑**

`tests/corpus/test_staff_rhythm.py` 追加：

```python
@pytest.fixture(scope="module")
def stem_report():
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.stems import find_stems
    total_expected = total_attached = 0
    boxes_clean = multi_rest_stems = 0
    heads_covered: set[int] = set()
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        stems = find_stems(case.arr, case.system, case.deg, heads)
        attached = [s for s in stems if s.head_index is not None]
        heads_covered |= {s.head_index for s in attached}
        head_measure = {}
        for head_index, head in enumerate(heads):
            head_measure[head_index] = next(
                box.index for box in case.system.measures if box.x0 <= head.x < box.x1)
        for box in case.measures:
            expected = 0 if box.multi_rest > 1 else len(box.note_beats)
            got = sum(1 for s in attached if head_measure.get(s.head_index) == box.index)
            total_expected += expected
            total_attached += got
            boxes_clean += int(got == expected)
            if box.multi_rest > 1:
                multi_rest_stems += got
    return {"expected": total_expected, "attached": total_attached,
            "headsCovered": len(heads_covered),
            "boxes": 13, "boxesClean": boxes_clean, "multiRestStems": multi_rest_stems}


def test_stems_cover_every_stemmed_note(stem_report):
    """SP-13 符干门：51/51 个音符都有符干；2 个多小节休止盒没有符干。"""
    assert stem_report["expected"] == 51
    assert stem_report["attached"] == stem_report["expected"]
    assert stem_report["headsCovered"] == 51     # 一根干对上了两次不算
    assert stem_report["boxesClean"] == stem_report["boxes"]
    assert stem_report["multiRestStems"] == 0
```

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py::test_stems_cover_every_stemmed_note -v`
Expected: PASS（51/51）。若只在 47-50 徘徊，改算法（列合并/间隙/配对），**不要**改门。

- [x] **Step 6: 提交**

```bash
git add src/aiaomr/score/locate/staff/stems.py tests/score/locate/staff/test_stems.py tests/corpus/test_staff_rhythm.py
git commit -m "feat(staff): 符干候选结构法（R-15）"
```

---

### Task 3: 横梁候选与分层（R-16）

**Files:**
- Create: `src/aiaomr/score/locate/staff/beams.py`
- Create: `tests/score/locate/staff/test_beams.py`
- Modify: `tests/corpus/test_staff_rhythm.py`

**Interfaces:**
- Consumes: `Stem`（Task 2）。
- Produces:

```python
@dataclass(frozen=True)
class Beam:
    x0: float
    x1: float
    top: float
    bottom: float
    layer: int                 # 1 = 最靠符干自由端
    stems: tuple[int, ...]     # 这条梁线覆盖的符干下标（升序）；beam hook 只有 1 个

def find_beams(arr, system, deg, stems) -> list[Beam]
def incident_counts(stems: list[Stem], beams: list[Beam]) -> list[int]   # 对每条梁线的每个 stems 下标 +1
```

- 常量（登记 §5.2）：`_BEAM_GAP_DEG=(0.8, 12.0)`、`_BEAM_COVERAGE=0.80`、`_BEAM_ROW_GAP_DEG=0.12`、`_BEAM_THICKNESS_RATIO=(1.5, 3.0)`、`_BEAM_EXPECTED_THICKNESS_RATIO=1.6`（研究实测梁厚/符干厚 ≈1.63）、`_BEAM_ATTACH_TOL_DEG=0.30`、`_BEAM_MAX_LAYERS=3`、`_BEAM_BAND_DEG=1.2`、`_BEAM_STEM_ERASE_DEG=0.12`、`_BEAM_SMOOTH_KERNEL_PX=3`（结构核，不是阈值）、`_BEAM_SLOPE_MAX=0.25`、`_BEAM_MERGE_GAP_DEG=0.40`。

- [x] **Step 1: 写会失败的单元测试**

合成图：两个同向符干 + 横梁（1 层/2 层/倾斜/部分梁），断言层号、attach、入射计数：

```python
def test_single_beam_two_stems():
    arr = _page(); _stem_pair(arr, x_left=100, x_right=160, top=60, thickness=2)
    beams = find_beams(arr, _system(), 12.0, _stems_at(100, 160))
    assert len(beams) == 1
    assert (beams[0].layer, beams[0].stems) == (1, (0, 1))
    assert incident_counts(_stems_at(100, 160), beams) == [1, 1]


def test_double_beam_counts_two_layers():
    ...  # 画两条平行横梁；断言 layer={1,2}、每条 stems==(0,1)，incident_counts == [2, 2]


def test_partial_beam_hook_counts_one_stem():
    ...  # 第二层只从右符干向左伸出一小段；断言它 stems==(1,)，另一条 stems==(0,1)，incident_counts == [1, 2]


def test_slanted_beam_is_found():
    ...  # 右端低 1.0 格倾斜；仍出 1 条 stems==(0,1) 的梁


def test_long_beam_counts_each_stem_once():
    """关键回归：四根符干一条长梁，不能按相邻对重复计数。"""
    stems = _stems_at(100, 160, 220, 280)
    beams = find_beams(_page_with_beam_across(stems), _system(), 12.0, stems)
    assert len(beams) == 1
    assert beams[0].stems == (0, 1, 2, 3)
    assert incident_counts(stems, beams) == [1, 1, 1, 1]


def test_staff_line_is_not_a_beam():
    ...  # 只有谱线、无符干时 find_beams 返回 []


def test_beam_gap_outside_band_is_rejected():
    ...  # 两干间距 20 格（>12）不出梁


def test_constants_are_registered():
    from aiaomr.score.locate.staff import beams
    assert beams._BEAM_GAP_DEG == (0.8, 12.0)
    assert beams._BEAM_THICKNESS_RATIO == (1.5, 3.0)
```

- [x] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_beams.py -v`
Expected: FAIL，模块不存在。

- [x] **Step 3: 实现 `find_beams`**

1. 检测图 = `dark`（`arr < adaptive_cut(arr)`）去掉谱线整行、去掉符干列（宽 `_BEAM_STEM_ERASE_DEG`；`stems` 的 x/top/bottom 已知）。
2. **候选生成（照 Audiveris BEAMS 的简化版）**：3×3 中值 + 3×3 高斯（`_BEAM_SMOOTH_KERNEL_PX`）→ 用直径 = `_BEAM_EXPECTED_THICKNESS_RATIO × 中位符干厚` 的圆盘闭运算挑"厚度接近梁"的斑点 → 全局二值化 → 连通域。候选块过：宽度 ≥0.8 格、平均厚度（面积/宽）∈ `_BEAM_THICKNESS_RATIO × 中位符干厚`、顶边最小二乘斜率 ≤ `_BEAM_SLOPE_MAX`。
3. **按组分层**：对每个候选块，取 x 范围内的符干自由端，用最小二乘把顶边拟合成梁线斜率；**沿该斜率剪切坐标**（`y' = y - slope·(x - x0)`）后做行投影。行覆盖率（有墨列/有效列）> `_BEAM_COVERAGE` 的行按间隙 > `_BEAM_ROW_GAP_DEG` 分层；层厚不在预期梁厚带的丢掉；候选块高度超过约 2.2× 预期梁厚时按行投影拆成叠层（对应 2/3 条梁）。
4. **合并成整条梁线**：同一层、厚度相近、斜率相近、x 端点间隙 ≤`_BEAM_MERGE_GAP_DEG` 的相邻段合并（跨谱线/断墨导致的碎段）；合并后按整条线的 x 区间和线方程重新量 `x0/x1/top/bottom`。
5. **归属符干**：对每根同向符干，若 `x0 - tol ≤ stem.x ≤ x1 + tol`（`tol=_BEAM_ATTACH_TOL_DEG`）、与相邻同向符干的间距 ∈ `_BEAM_GAP_DEG`，且自由端到线方程的距离 ≤`_BEAM_BAND_DEG`，记进该梁线的 `stems`。至少 1 根，否则丢掉；只接 1 根的就是 beam hook。`layer` 从最靠自由端数起，最多 `_BEAM_MAX_LAYERS` 层。
6. `incident_counts`：对每条梁线的 `stems` 里每个下标 +1（**不是只数左右端点**）。

- [x] **Step 4: 跑单元测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_beams.py -v`
Expected: PASS。

- [x] **Step 5: 加真图横梁门（m6 型 + 全 51 音）并跑**

`tests/corpus/test_staff_rhythm.py` 追加：

```python
@pytest.fixture(scope="module")
def beam_report():
    from aiaomr.score.locate.staff.beams import find_beams, incident_counts
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.stems import find_stems
    total = exact = 0
    mismatches = []
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        stems = find_stems(case.arr, case.system, case.deg, heads)
        beams = find_beams(case.arr, case.system, case.deg, stems)
        counts = incident_counts(stems, beams)
        stem_of_head = {s.head_index: i for i, s in enumerate(stems) if s.head_index is not None}
        for box in case.measures:
            if box.multi_rest > 1:
                continue
            in_box = sorted(
                ((i, head) for i, head in enumerate(heads) if box.x0 <= head.x < box.x1),
                key=lambda item: item[1].x,
            )
            got = [counts[stem_of_head[i]] if i in stem_of_head else 0 for i, _head in in_box]
            expected = [int(beat.beams) for beat in box.note_beats]
            assert len(got) == len(expected), (case.name, box.index, got, expected)
            total += len(expected)
            exact += sum(1 for g, e in zip(got, expected) if g == e)
            if got != expected:
                mismatches.append((case.name, box.index, got, expected))
    return {"total": total, "exact": exact, "mismatch": mismatches}


def test_beam_incidence_matches_annotation(beam_report):
    """R-16/SP-10：每根符干的入射横梁条数 == 人工读图标注。"""
    assert beam_report["total"] == 51
    assert beam_report["exact"] == beam_report["total"], beam_report["mismatch"]
```

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py::test_beam_incidence_matches_annotation -v`
Expected: PASS（51/51）。重点看 m6 型应为 `[1,2,1,1,0,0]`。过不了就停在这一步，不要带着横梁问题进入符尾/时值。

- [x] **Step 6: 提交**

```bash
git add src/aiaomr/score/locate/staff/beams.py tests/score/locate/staff/test_beams.py tests/corpus/test_staff_rhythm.py
git commit -m "feat(staff): 横梁段与分层候选（R-16）"
```

---

### Task 4: 符尾钩数（R-17）

**Files:**
- Create: `src/aiaomr/score/locate/staff/flags.py`
- Create: `tests/score/locate/staff/test_flags.py`
- Create: `tests/fixtures/staff/flags/`（真图裁片 + `manifest.json`）
- Modify: `tests/corpus/test_staff_rhythm.py`

**Interfaces:**
- Consumes: `Stem`、`Beam`（Task 2/3）。
- Produces:

```python
@dataclass(frozen=True)
class FlagMark:
    stem: int
    hooks: int | None        # 1..3；认不准 None（abstain）
    score: float
    bbox: tuple[float, float, float, float]

def find_flags(arr, system, deg, stems, beams) -> list[FlagMark]

def count_flag_hooks(window: np.ndarray, stem_x: int, direction: str, deg: float) -> tuple[int | None, float]:
    """给字形 fixture 单测用：window 是裁片灰度图，stem_x 是符干在 window 里的 x。"""
```

- 常量（登记 §5.2）：`_FLAG_DX_DEG=0.05`、`_FLAG_WINDOW_DEG=1.40`、`_FLAG_DY_DEG=1.80`、`_FLAG_MIN_AREA_DEG2=0.06`、`_FLAG_MIN_WIDTH_DEG=0.15`、`_FLAG_ROW_MERGE_DEG=0.15`、`_FLAG_MAX_HOOKS=3`。

- [x] **Step 1: 造真图字形 fixture 并写会失败的测试**

从 `tests/fixtures/staff/nd_p1_sys1.png`（以及 sys2/sys4/sys5）里，用 Task 2 的 `find_stems` + Task 1 的盒/拍号定位，裁出**孤立八分**的符尾窗口（m6 第 5/6 拍、m7 第 1 拍、m9 第 1 拍、m11 第 1 拍、m22/24/26 的第 1/3 拍）和**反例**窗口（m6 第 1 拍连梁干端、m13 四分音符干端、m8 第 2 拍十六分干端）。裁片存 `tests/fixtures/staff/flags/`，`manifest.json` 记：

```json
{"samples": [
  {"file": "m6_n5_flag1.png", "source": "nd_p1_sys1", "measure": 6, "note": 5,
   "direction": "down", "stemX": 17, "deg": 35.5, "expected": 1},
  {"file": "m13_n1_none.png", "source": "nd_p1_sys3", "measure": 13, "note": 1,
   "direction": "up", "stemX": 15, "deg": 35.5, "expected": 0}
]}
```

至少 8 个正例（`expected=1`）+ 3 个反例（`expected=0`）。裁片生成脚本放 `out/tmp`（不入库），裁片本身入库。

`tests/score/locate/staff/test_flags.py`：

```python
def test_real_flag_fixtures_classify():
    from tests.fixtures.staff import ...  # 直接读 flags/manifest.json + PNG
    for sample in samples:
        window = np.asarray(Image.open(FIXTURES / sample["file"]).convert("L"))
        hooks, _score = count_flag_hooks(window, sample["stemX"], sample["direction"], sample["deg"])
        assert hooks == sample["expected"], sample["file"]   # 正例 1，反例 0


def test_window_without_ink_returns_none():
    ...  # 全白窗口 → (None, 0.0)


def test_constants_are_registered():
    from aiaomr.score.locate.staff import flags
    assert flags._FLAG_WINDOW_DEG == 1.40
    assert flags._FLAG_MAX_HOOKS == 3
```

- [x] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_flags.py -v`
Expected: FAIL，模块不存在。

- [x] **Step 3: 实现 `find_flags` / `count_flag_hooks`**

1. 只处理 `beams` 里没有任何入射段的符干（`incident_counts` 为 0）。
2. 窗口：自由端（方向 up 取 top，down 取 bottom）右侧 0.05-1.40 格、上下各 1.80 格；先把窗口里的谱线整行置 False（用 `line_runs` 的行）与符干自身列抹掉（宽 0.10 格），避免把谱线/干当尾。
3. 窗口内取墨迹列跨度 ≥`_FLAG_MIN_WIDTH_DEG` 的行，按行间隙 ≤`_FLAG_ROW_MERGE_DEG` 合并成段；段数 = 钩数；面积 <`_FLAG_MIN_AREA_DEG2` 的段不计；钩数 1-3 之外、或墨迹太碎/太糊时返回 `None`。
4. `score` 用"有效段数 / 期望段数"的墨量比或行投影峰值高度（0..1），只作诊断；hooks 认不准必须 `None`。
5. `find_flags` 只给无梁符干产出 `FlagMark`；`bbox` 是窗口里墨迹外接框。

- [x] **Step 4: 跑单元测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_flags.py -v`
Expected: PASS（正例 1、反例 0）。

- [x] **Step 5: 加真图符尾门并跑**

`tests/corpus/test_staff_rhythm.py` 追加：

```python
@pytest.fixture(scope="module")
def flag_report():
    from aiaomr.score.locate.staff.beams import find_beams, incident_counts
    from aiaomr.score.locate.staff.flags import find_flags
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.stems import find_stems
    total = exact = 0
    mismatches, conflicts = [], []
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        stems = find_stems(case.arr, case.system, case.deg, heads)
        beams = find_beams(case.arr, case.system, case.deg, stems)
        incident = incident_counts(stems, beams)
        marks = find_flags(case.arr, case.system, case.deg, stems, beams)
        flags = {mark.stem: mark.hooks for mark in marks}
        stem_of_head = {s.head_index: i for i, s in enumerate(stems) if s.head_index is not None}
        for stem_index in flags:
            if incident[stem_index] > 0:
                conflicts.append((case.name, stem_index, incident[stem_index], flags[stem_index]))
        for box in case.measures:
            if box.multi_rest > 1:
                continue
            in_box = sorted(
                ((i, head) for i, head in enumerate(heads) if box.x0 <= head.x < box.x1),
                key=lambda item: item[1].x,
            )
            got = []
            for head_index, _head in in_box:
                stem_index = stem_of_head.get(head_index)
                if stem_index is None or stem_index not in flags:
                    got.append(0)              # 没找到符尾 = 0 个钩
                elif flags[stem_index] is None:
                    got.append(-1)             # 认不准：不通过门
                else:
                    got.append(flags[stem_index])
            expected = [int(beat.flags) for beat in box.note_beats]
            assert len(got) == len(expected), (case.name, box.index, got, expected)
            total += len(expected)
            exact += sum(1 for g, e in zip(got, expected) if g == e)
            if got != expected:
                mismatches.append((case.name, box.index, got, expected))
    return {"total": total, "exact": exact, "mismatches": mismatches, "conflicts": conflicts}


def test_flag_hooks_match_annotation(flag_report):
    """R-17/SP-10：无梁符干的钩数 == 标注；有梁符干不得同时有符尾。"""
    assert flag_report["total"] == 51
    assert flag_report["exact"] == flag_report["total"], flag_report["mismatches"]
    assert flag_report["conflicts"] == []
```

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py::test_flag_hooks_match_annotation -v`
Expected: PASS（51/51）。过不了就停，不要带着符尾问题进入时值。

- [x] **Step 6: 提交**

```bash
git add src/aiaomr/score/locate/staff/flags.py tests/score/locate/staff/test_flags.py tests/fixtures/staff/flags tests/corpus/test_staff_rhythm.py
git commit -m "feat(staff): 符尾钩数候选（R-17）"
```

---

### Task 5: 附点候选（R-18）

**Files:**
- Create: `src/aiaomr/score/locate/staff/dots.py`
- Create: `tests/score/locate/staff/test_dots.py`
- Modify: `tests/corpus/test_staff_rhythm.py`

**Interfaces:**
- Consumes: `NoteHead`；休止字形留到 Task 7 再传，签名先带默认值。
- Produces:

```python
@dataclass(frozen=True)
class DotMark:
    anchor: Literal["head", "rest"]
    anchor_index: int
    count: int                              # 1 | 2
    bbox: tuple[float, float, float, float]

def find_dots(arr, system, deg, heads, rests=()) -> list[DotMark]:
    """rests 接收 RestMark（Task 7 才传）：取 x/y/width/height 组成 bbox 当锚点。"""
```

- 常量（登记 §5.2）：`_DOT_DX_DEG=(0.35, 1.30)`、`_DOT_DY_DEG=0.55`、`_DOT_SECOND_GAP_DEG=0.90`、`_DOT_MIN_AREA_DEG2=0.005`、`_DOT_MAX_AREA_DEG2=0.30`、`_DOT_MAX_SIDE_DEG=0.50`、`_DOT_ASPECT=(0.5, 2.0)`。

- [x] **Step 1: 写会失败的单元测试（合成图）**

```python
def test_dot_right_of_head_is_detected():
    ...  # 画符头 + 右侧一个 2×2 px 墨点；断言 count == 1

def test_dot_on_left_is_ignored():
    ...  # 墨点在符头左侧（断音点位置）→ []

def test_two_dots_count_two():
    ...  # 右侧间隔 0.9 格两个墨点 → count == 2

def test_far_or_too_big_blob_is_not_a_dot():
    ...  # 离 2.0 格 / 0.6 格大块 → []


def test_constants_are_registered():
    from aiaomr.score.locate.staff import dots
    assert dots._DOT_DX_DEG == (0.35, 1.30)
    assert dots._DOT_SECOND_GAP_DEG == 0.90
```

- [x] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_dots.py -v`
Expected: FAIL，模块不存在。

- [x] **Step 3: 实现 `find_dots`**

1. 连通域找候选墨点：检测前把谱线整行置 False（只忽略，不整行抹图），再把已检出的符头/符干/横梁区域从检测图里抹掉（oemer 先减符号图的做法），防止头/干边缘被当附点；面积/边长/长宽比过 `_DOT_*` 过滤。
2. 锚点 = 每个符头（以及 Task 7 传入的休止 bbox）中心；只认右侧 `dx ∈ _DOT_DX_DEG`、`|dy| ≤ _DOT_DY_DEG`。
3. 若第一点右侧 `_DOT_SECOND_GAP_DEG` 内还有一点，`count=2`；否则 1。
4. 一个墨点只配一个锚点（取 dx 最近的）。

- [x] **Step 4: 跑单元测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_dots.py -v`
Expected: PASS。

- [x] **Step 5: 加真图附点门并跑**

`tests/corpus/test_staff_rhythm.py` 追加：

```python
@pytest.fixture(scope="module")
def dot_report():
    from aiaomr.score.locate.staff.dots import find_dots
    from aiaomr.score.locate.staff.heads import find_noteheads
    exact = total = 0
    mismatches = []
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        marks = {m.anchor_index: m.count for m in find_dots(case.arr, case.system, case.deg, heads)}
        by_measure = {}
        for head_index, head in enumerate(heads):
            box = next(b for b in case.system.measures if b.x0 <= head.x < b.x1)
            by_measure.setdefault(box.index, []).append(marks.get(head_index, 0))
        for box in case.measures:
            if box.multi_rest > 1:
                continue
            got = by_measure.get(box.index, [])
            expected = [b.dots for b in box.note_beats]
            total += len(expected)
            exact += sum(1 for g, e in zip(got, expected) if g == e) if len(got) == len(expected) else 0
            if got != expected:
                mismatches.append((case.name, box.index, got, expected))
    return {"total": total, "exact": exact, "mismatches": mismatches}


def test_note_dots_match_annotation(dot_report):
    """R-18：4 个附点八分判出 1 个点，其余 47 个音符 0 个点。"""
    assert dot_report["total"] == 51
    assert dot_report["exact"] == dot_report["total"], dot_report["mismatches"]
```

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py::test_note_dots_match_annotation -v`
Expected: PASS（51/51）。

- [x] **Step 6: 提交**

```bash
git add src/aiaomr/score/locate/staff/dots.py tests/score/locate/staff/test_dots.py tests/corpus/test_staff_rhythm.py
git commit -m "feat(staff): 符头附点候选（R-18）"
```

---

### Task 6: 时值映射 + 音符级小节组装 + 里程碑 A 门

**Files:**
- Create: `src/aiaomr/score/staff/duration.py`
- Create: `src/aiaomr/score/staff/rhythm.py`
- Modify: `src/aiaomr/score/verify/invariants.py`（抽 `ticks_of_duration`）
- Create: `tools/review/check_staff_rhythm.py`
- Create: `tests/score/staff/test_duration.py`
- Create: `tests/score/staff/test_rhythm.py`
- Modify: `tests/score/test_invariants.py`
- Modify: `tests/corpus/test_staff_rhythm.py`

**Interfaces:**
- Consumes: Task 1-5 的 `find_noteheads/find_stems/find_beams/incident_counts/find_flags/find_dots`。
- Produces（`score/verify/invariants.py`）: `ticks_of_duration(duration: str, dots: int) -> int`；`ticks_of(beat)` 改为调用它。
- Produces（`score/staff/duration.py`）: `note_duration(filled: bool | None, has_stem: bool, beams: int, flags: int) -> str | None`，规则见 SP-09/10；判不出返回 `None`。
- Produces（`score/staff/rhythm.py`）:

```python
@dataclass(frozen=True)
class RhythmNote:
    x: float
    duration: str | None
    dots: int
    beams: int
    flags: int
    evidence: tuple[str, ...]       # 例 ("head_filled", "beam_layers:2", "flag_hooks:0", "dot:1")

@dataclass(frozen=True)
class MeasureNoteSet:
    measure: int
    notes: tuple[RhythmNote, ...]
    abstain: str | None             # 第一个 abstain 原因；全部判出为 None

def read_system_notes(arr, system, deg=None) -> list[MeasureNoteSet]
```

（不需要调号/谱号：音高不是这一层的输入，符头检测已经给出实心/空心与位置。）

- [x] **Step 1: 写会失败的单元测试**

`tests/score/staff/test_duration.py`：

```python
def test_filled_with_stem_is_quarter():
    assert note_duration(True, True, beams=0, flags=0) == "quarter"

def test_filled_with_one_level_is_eighth():
    assert note_duration(True, True, beams=1, flags=0) == "eighth"
    assert note_duration(True, True, beams=0, flags=1) == "eighth"

def test_filled_with_two_levels_is_16th_and_three_is_32nd():
    assert note_duration(True, True, beams=2, flags=0) == "16th"
    assert note_duration(True, True, beams=3, flags=0) == "32nd"
    assert note_duration(False, True, beams=0, flags=0) == "half"
    assert note_duration(False, False, beams=0, flags=0) == "whole"

def test_unknown_inputs_abstain():
    assert note_duration(None, True, 1, 0) is None
    assert note_duration(True, False, 1, 0) is None
    assert note_duration(True, True, 1, 1) is None      # beam_flag_conflict
    assert note_duration(True, True, 4, 0) is None      # levels_gt_3
```

`tests/score/staff/test_rhythm.py`：用合成图（5 线 + 符头/符干/横梁/符尾/附点）调用 `read_system_notes`，断言逐盒 `duration` 与 `abstain`：

```python
def test_synthetic_measure_reads_note_values():
    ...  # 一盒：四分、八分、两个十六分；断言 duration == ["quarter","eighth","16th","16th"]

def test_unknown_head_fill_abstains_whole_measure():
    ...  # 换一个 filled=None 的符头候选（monkeypatch find_noteheads）→ 该盒 abstain == "head_fill_unknown"

def test_chord_second_head_abstains():
    ...  # 同一 x 两个符头、一根干：第二个 head 的 duration is None，该盒 abstain == "stem_missing"
```

`tests/score/test_invariants.py` 加一条锁值测试：

```python
def test_ticks_of_duration_matches_beat_table():
    assert ticks_of_duration("whole", 0) == 32
    assert ticks_of_duration("quarter", 1) == 12
    assert ticks_of_duration("32nd", 0) == 1
```

- [x] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/score/staff/test_duration.py tests/score/staff/test_rhythm.py tests/score/test_invariants.py -v`
Expected: FAIL，模块不存在 / `ticks_of_duration` 不存在。

- [x] **Step 3: 实现映射、组装与工具**

1. `score/verify/invariants.py`：把 `_TICKS`/`_DOT_FACTORS` 的换算抽成公开 `ticks_of_duration(duration, dots)`，`ticks_of(beat)` 调它；行为不变。
2. `score/staff/duration.py`：照 SP-09/10 —— 空心 + 无干 = whole，空心 + 有干 = half；实心 + 无干 = `None`；实心 + 有干：横梁层数 + 符尾钩数（两者必须有一个为 0）1/2/3 → eighth/16th/32nd，0 → quarter；>3 或两者都非零 → `None`。
3. `score/staff/rhythm.py::read_system_notes`：对每个 `MeasureBox`，取落在盒内（半开区间）的符头；按 x 排序；对每个符头找符干/横梁入射/符尾/附点；算 `duration`；`abstain` 取第一个原因。**不判休止、不校验小节和**。
4. `tools/review/check_staff_rhythm.py`：复用 `check_staff_pitch.py` 的写法（`_cases()` + `importlib`），`evaluate_cases(cases)` 返回 `{"overall": ..., "gates": ..., "systems": ...}`；音符门定义：
   - `noteAccuracy`：分母 = 判出时值的音符数；分子 = 与真值同位置且 `duration`/`dots` 全同的数量；要求 `value == 1.0`。
   - `noteCoverage`：分母 51，分子 = 判出时值的音符数；要求 ≥0.90。
   - `boxExact`：分母 13，分子 = 该盒全部音符判出且时值序列与真值 `note_beats` 全同的盒数；要求 ≥10。
   - `multiRestClean`：分母 2，分子 = 两个多小节休止盒判出 0 个音符的盒数；要求 2。
   - `extraNotes`：判出的符头数超过真值音符数的小节数；要求 0。
   `--json` 打印 JSON，人读模式打印逐盒表。

- [x] **Step 4: 跑单测确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/score/staff/test_duration.py tests/score/staff/test_rhythm.py tests/score/test_invariants.py -v`
Expected: PASS。

- [x] **Step 5: 加里程碑 A 门并跑**

`tests/corpus/test_staff_rhythm.py` 追加（走工具，保持"只有一份口径"）：

```python
SCRIPT = ROOT / "tools" / "review" / "check_staff_rhythm.py"


@pytest.fixture(scope="module")
def note_report() -> dict:
    spec = importlib.util.spec_from_file_location("check_staff_rhythm_corpus", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.evaluate_cases(_cases())


def test_note_gate_milestone_a(note_report: dict) -> None:
    """里程碑 A：音符时值可判定部分 100% 正确，覆盖 ≥90%，逐盒全对 ≥10/13。"""
    gate = note_report["gates"]
    assert gate["noteAccuracy"]["denominator"] > 0
    assert gate["noteAccuracy"]["value"] == 1.0, gate["noteAccuracy"]
    assert gate["noteCoverage"]["denominator"] == 51
    assert gate["noteCoverage"]["value"] >= 0.90, gate["noteCoverage"]
    assert gate["boxExact"]["denominator"] == 13
    assert gate["boxExact"]["value"] >= 10, gate["boxExact"]
    assert gate["multiRestClean"]["value"] == 2, gate["multiRestClean"]
    assert note_report["overall"]["extraNotes"] == 0


def test_all_heads_have_definite_fill():
    """本页 51 个音都是实心音符（四分/八分/十六分）；filled 的判定不能有 None。

    音高层之前只验位置/音高，没验 filled；时值层依赖它，所以这里补一道独立门。
    """
    from aiaomr.score.locate.staff.heads import find_noteheads
    total = 0
    for case in _cases():
        for head in find_noteheads(case.arr, case.system, case.deg):
            assert head.filled is True
            total += 1
    assert total == 51
```

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py -v`
Expected: `test_note_gate_milestone_a` PASS。**这一步是第一个总门**：过不了就停，把 `mismatch` 打出来、按 x/音符逐个查，不许改阈值；音符时值不过，不做休止符。

- [x] **Step 6: 提交**

```bash
git add src/aiaomr/score/staff/duration.py src/aiaomr/score/staff/rhythm.py src/aiaomr/score/verify/invariants.py tools/review/check_staff_rhythm.py tests/score/staff/test_duration.py tests/score/staff/test_rhythm.py tests/score/test_invariants.py tests/corpus/test_staff_rhythm.py
git commit -m "feat(staff): 音符时值映射与小节组装（SP-09/10/11；里程碑 A）"
```

---

### Task 7: 休止字形候选（R-19）

**Files:**
- Create: `src/aiaomr/score/locate/staff/rests.py`
- Create: `tests/score/locate/staff/test_rests.py`
- Create: `tests/fixtures/staff/rests/`（真图裁片 + `manifest.json`）
- Modify: `tests/corpus/test_staff_rhythm.py`

**Interfaces:**
- Consumes: `NoteHead`；附点留给 Task 8（本任务只出字形类别与 bbox，`dots` 恒 0）。
- Produces:

```python
@dataclass(frozen=True)
class RestMark:
    x: float
    y: float
    width: float
    height: float
    kind: Literal["bar", "rect_sits", "rect_hangs", "squiggle", "hook", "unknown"]
    hooks: int | None            # hook 类：1/2/3；其他 None
    dots: int = 0

def find_rests(arr, system, deg, heads) -> list[RestMark]:
    """按 x 升序返回休止字形候选。"""
```

- 常量（登记 §5.2）：`_REST_H_DEG=(1.0, 3.6)`、`_REST_W_DEG=(0.35, 1.7)`、`_REST_MIN_AREA_DEG2=0.02`、`_REST_MERGE_OVERLAP=0.45`、`_REST_MERGE_GAP_DEG=0.60`、`_REST_LINE_SNAP_DEG=0.30`、`_REST_RECT_W_DEG=(0.8, 1.6)`、`_REST_RECT_H_DEG=(0.18, 0.45)`、`_REST_RECT_FILL_MIN=0.85`、`_REST_QUARTER_ASPECT_MIN=1.30`、`_REST_HOOK_PROTRUDE=0.30`、`_REST_HEAD_CLEAR_DEG=0.70`、`_REST_BAR_WIDTH_RATIO=0.60`、`_REST_BAND_PAD_DEG=0.5`（休止都在五线内；用 2.5 格外拓会把谱表上方的印刷小节号/文字带进来）、`_REST_TAB_PAD_DEG=1.0`。

- [x] **Step 1: 造休止字形 fixture 并写会失败的测试**

真图裁片来源：`legacy/geometry/fixtures-heads/` 里已有的 `rest_half`（3 个）、`rest_quarter`（2 个）、`rest_eighth`（3 个）、`dot_on_rest`（3 个）拷进 `tests/fixtures/staff/rests/`；再从 ND p1 系统 1/2/4/5 裁：m7/m23/m25 的二分休止、m6 型八分休止、m9/m11 四分休止、m22/24/26 的附点四分休止、m1-5/m14-21 的多小节休止条。`manifest.json` 记 `{file, source, deg, kind, hooks, dots}`，期望：

| kind | 数量 | hooks | dots |
|---|---|---|---|
| `rect_sits`（二分） | 3 | null | 0 |
| `squiggle`（四分） | 5 | null | 0/1（m22 型 3 个 dots=1） |
| `hook`（八分） | 11 | 1 | 0 |
| `bar`（多小节休止条） | 2 | null | 0 |

其中 `squiggle` 5 = m9/m11 各 1 + m22/24/26 各 1；`hook` 11 = m6 型 2×4 + m7 1 + m9 1 + m11 1。另外加**负样本**：符头、符干、横梁、**临时记号（m13 的降号）**、**谱面文字（m11 的 "sl."）**、**连音弧（m12→m13）**，全部 `kind="unknown"`。这几类是实际页面里离休止字形最近的干扰项，不能只测正例。

`tests/score/locate/staff/test_rests.py`：

```python
def test_real_rest_fixtures_classify():
    ...

def test_classifier_abstains_on_notehead_and_stem():
    ...  # 全部负样本（头/干/梁/临时记号/谱面文字/连音弧）must be "unknown"


def test_multi_rest_bar_is_one_rest_mark():
    ...  # 两个多小节休止盒各判出 1 个 kind="bar"


def test_constants_are_registered():
    from aiaomr.score.locate.staff import rests
    assert rests._REST_RECT_W_DEG == (0.8, 1.6)
    assert rests._REST_BAR_WIDTH_RATIO == 0.60
```

- [x] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_rests.py -v`
Expected: FAIL，模块不存在。

- [x] **Step 3: 实现 `find_rests`**

1. `dark = arr < adaptive_cut(arr)`；检测带 = **首线 − `_REST_BAND_PAD_DEG` 到末线 + `_REST_BAND_PAD_DEG`**（休止都在五线内，紧带同时挡掉谱表上方的印刷小节号/文字与下方 TAB 带）；若 `system.tabLines` 非空，下界再取 `min(bottom + pad, tabY0 - _REST_TAB_PAD_DEG)`；谱线行整行置 False（只忽略，不按等距网格抹）。
2. **先判 `bar`**：贯穿 ≥`_REST_BAR_WIDTH_RATIO` 盒宽、高 ≤0.6 格的粗横条直接记 `kind="bar"`，不再进字形分类（多小节休止条本来就不是 1.0-3.6 格高的字形）。
3. 其余：连通域 + 面积/尺寸过滤；按"x 重叠 ≥`_REST_MERGE_OVERLAP`、纵向间隙 ≤`_REST_MERGE_GAP_DEG`"合并被谱线切断的碎片。
4. 排除与符头重叠（中心距 <`_REST_HEAD_CLEAR_DEG` 或 bbox 相交）、与符干重叠（同 x 且高度 >2.5 格）的候选。
5. 分类（`bar` 已在第 2 条处理，这里不再判）：
   - `rect_*`：宽高比 ≥2.5、填充 ≥`_REST_RECT_FILL_MIN`、尺寸过 `_REST_RECT_*`；上沿贴线（距线 ≤`_REST_LINE_SNAP_DEG`）→ `rect_hangs`，下沿贴线 → `rect_sits`；
   - `squiggle`：高宽比 ≥`_REST_QUARTER_ASPECT_MIN`、非矩形、过尺寸；
   - `hook`：高宽比 <1.3、按最左墨迹相对主体左缘凸出的连续行段数数钩 1/2/3（`_REST_HOOK_PROTRUDE`）；
   - 都不满足 → `unknown`。
6. 附点留给 Task 8：本任务 `find_rests` 只判字形类别（`RestMark.dots` 恒 0）；Task 8 对 rest bbox 跑 `find_dots(..., rests=...)` 回填附点。`dot_on_rest` fixture 在本任务只用来确认字形本身仍判成 `squiggle`，点的计数由 Task 5 的模块负责。

- [x] **Step 4: 跑单元测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/score/locate/staff/test_rests.py -v`
Expected: PASS。

- [x] **Step 5: 加真图休止候选门并跑**

`tests/corpus/test_staff_rhythm.py` 追加：

```python
@pytest.fixture(scope="module")
def rest_report():
    from aiaomr.score.locate.staff.heads import find_noteheads
    from aiaomr.score.locate.staff.rests import find_rests
    per_box = {}
    bars = 0
    for case in _cases():
        heads = find_noteheads(case.arr, case.system, case.deg)
        for mark in find_rests(case.arr, case.system, case.deg, heads):
            box = next((b for b in case.system.measures if b.x0 <= mark.x < b.x1), None)
            if box is None:
                continue
            if mark.kind == "bar" and box.multi_rest > 1:
                bars += 1
                continue
            per_box.setdefault((case.name, box.index), []).append(mark.kind)
    expected = {
        ("nd_p1_sys1", 2): ["hook", "hook"],      # m6
        ("nd_p1_sys1", 3): ["rect_sits", "hook"], # m7
        ("nd_p1_sys2", 4): ["hook", "hook"],      # m8
        ("nd_p1_sys2", 5): ["squiggle", "hook"],  # m9
        ("nd_p1_sys2", 6): ["hook", "hook"],      # m10
        ("nd_p1_sys3", 7): ["squiggle", "hook"],  # m11
        ("nd_p1_sys3", 8): ["hook", "hook"],      # m12
        ("nd_p1_sys3", 9): [],                    # m13：纯音符
        ("nd_p1_sys4", 11): ["squiggle", "squiggle"],  # m22（第二个带附点）
        ("nd_p1_sys4", 12): ["rect_sits"],        # m23
        ("nd_p1_sys5", 13): ["squiggle", "squiggle"],  # m24
        ("nd_p1_sys5", 14): ["rect_sits"],        # m25
        ("nd_p1_sys5", 15): ["squiggle", "squiggle"],  # m26
    }
    return {"bars": bars, "perBox": per_box, "expected": expected}


def test_rest_candidates_match_boxes(rest_report):
    """R-19：单小节盒的休止字形类别按谱面顺序；多小节休止条 2 个。"""
    assert rest_report["bars"] == 2
    for key, expected in rest_report["expected"].items():
        assert rest_report["perBox"].get(key, []) == expected, (key, rest_report["perBox"].get(key))
```

（上表是逐盒精确期望，盒号取自 `tests/fixtures/staff/manifest.json`：m6 型 2 个 hook、m7 是 rect_sits+hook、m9/m11 是 squiggle+hook、m22 型是两个 squiggle（第二个带附点，附点门在 Task 8 的整拍门里）、m23/m25 是 rect_sits。）

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py::test_rest_candidates_match_boxes -v`
Expected: PASS。过不了就停：休止符是整小节门的前提，不许用"音符少了就补休止"绕过。

> 主流对照：oemer 用 SVM 在 DeepScores 上分类 rest；本页字体单一，规则分类够用，但跨字体/分辨率不稳。报告里必须写"只在 NIGHT DANCER p1 字体上验过"。

- [x] **Step 6: 提交**

```bash
git add src/aiaomr/score/locate/staff/rests.py tests/score/locate/staff/test_rests.py tests/fixtures/staff/rests tests/corpus/test_staff_rhythm.py
git commit -m "feat(staff): 休止字形候选（R-19）"
```

---

### Task 8: 整小节逐拍组装 + 里程碑 B 门 + 实测报告

**Files:**
- Modify: `src/aiaomr/score/staff/rhythm.py`
- Modify: `src/aiaomr/score/locate/staff/dots.py`（支持 `rests` 锚点）
- Modify: `tools/review/check_staff_rhythm.py`
- Modify: `tests/score/staff/test_rhythm.py`
- Modify: `tests/corpus/test_staff_rhythm.py`
- Create: `docs/staff-rhythm.md`

**Interfaces:**
- Consumes: Task 7 `find_rests` / `RestMark`；Task 6 `read_system_notes` 的内部实现（把 `_note_marks` 抽成私有函数共用）。
- Produces:

```python
@dataclass(frozen=True)
class RhythmBeat:
    x: float
    duration: str | None
    dots: int
    rest: bool
    evidence: tuple[str, ...]

@dataclass(frozen=True)
class MeasureRhythm:
    measure: int
    beats: tuple[RhythmBeat, ...]
    status: Literal["ok", "partial", "unknown"]   # 只表示符号判定，不表示小节是否完整
    abstain: str | None                            # 符号判定的 abstain 原因
    sumMatches: bool | None                        # 判出的拍和 == 生效拍号；None = 无法判
    sumReason: str                                 # complete/underfilled/overfilled/multi_rest/no_symbols/no_time_signature/symbols_unknown

def read_system_rhythm(arr, system, time_signatures, deg=None) -> list[MeasureRhythm]
```

组装规则（SP-11；**符号判定与小节和是两件事，不能互相冒充**）：

1. 音符按 Task 6 判时值；休止按 `RestMark`：`rect_sits → half`、`rect_hangs → whole`、`squiggle → quarter`、`hook` + `hooks=1/2/3 → eighth/16th/32nd`、`bar → 该盒 `multi_rest` 不产拍`、`unknown → None`；休止附点用 `find_dots(arr, system, deg, heads, rests=rests)` 里 `anchor="rest"` 的 `count` 回填（Task 5 已实现）。
2. 同一盒内音符和休止按 x 升序合并成 `beats`。
3. 若盒内出现 `bar` 或（fixtures 里）`multi_rest`：`status="unknown"`, `abstain="multi_rest"`, `beats=()`, `sumMatches=False`, `sumReason="multi_rest"`。
4. 任一 `duration is None` → `status="partial"` 或 `"unknown"`，`abstain` 记第一个原因；`sumMatches=None`、`sumReason="symbols_unknown"`；**已经判出的拍照常交出来**。
5. 全部符号判出后，用 `ticks_of_duration` 算 tick 和，与 `expected_ticks(该小节生效拍号)` 比较：相等 → `sumMatches=True`、`sumReason="complete"`；小于 → `sumMatches=False`、`sumReason="underfilled"`；大于 → `sumMatches=False`、`sumReason="overfilled"`。**`status` 仍然是 `"ok"`（符号都判出来了），但 `sumMatches` 如实记录；不调整 beats、不补休止**。
6. 没有生效拍号 → `sumMatches=None`、`sumReason="no_time_signature"`，符号判定照常；盒内没有符号 → `status="unknown"`、`abstain="no_symbols"`、`sumMatches=False`、`sumReason="no_symbols"`。

> 口径：弱起（anacrusis）、与弱起互补的末小节、跨系统切分的小节、自由节拍，都可能出现 `underfilled`；漏读休止/时值也会有 `underfilled`。图形上分不清这些，所以本层**只记录、不判错、不补**（见"简化方案已知盲点"第 8 条）。

- [x] **Step 1: 写会失败的单元测试**

`tests/score/staff/test_rhythm.py` 追加：

```python
def test_full_measure_sum_matches_time_signature():
    ...  # 合成一盒 4/4：四分+四分+八分+八分；status=="ok"、sumMatches is True、sumReason=="complete"

def test_missing_rest_reports_underfilled_not_error():
    ...  # 少一个八分（图上没有休止字形）：符号都判出 → status=="ok"，但 sumMatches is False、sumReason=="underfilled"；beats 不被补

def test_pickup_measure_reports_underfilled():
    ...  # 4/4 的第一盒只有一拍四分：status=="ok"、sumMatches is False、sumReason=="underfilled"（不判错、不补）

def test_overfilled_measure_reports_overfilled():
    ...  # 4/4 盒塞了 34 tick → sumMatches is False、sumReason=="overfilled"

def test_rest_glyph_kind_maps_to_duration():
    ...  # rect_sits→half、squiggle→quarter、hook(hooks=2)→16th

def test_multi_rest_box_has_no_beats():
    ...  # 传入带 bar 的盒 → status=="unknown"、abstain=="multi_rest"、beats==()、sumReason=="multi_rest"

def test_uses_effective_time_signature_per_measure():
    ...  # 两盒：第一盒 4/4 四个四分；第二盒从 3/4 起、三个四分；两盒都 sumMatches is True
```

- [x] **Step 2: 跑测试确认失败**

Run: `.venv/Scripts/python.exe -m pytest tests/score/staff/test_rhythm.py -v`
Expected: FAIL，`read_system_rhythm` 不存在。

- [x] **Step 3: 实现 `read_system_rhythm` 与工具扩展**

按上面的组装规则实现（`dots.py` 补 `rests` 锚点分支：用 `RestMark` 的 x/y/width/height 组 bbox，`DotMark.anchor_index` 指向 rests 下标）；`tools/review/check_staff_rhythm.py` 增加全拍对比。fixtures 的拍号固定用 `TimeSignature(measure=1, beats=4, beatType=4)`（SP-13）。工具的门定义（每项都带分母；`beatAccuracy`、`boxLengthMismatch`、`boxOk`、`boxComplete` 的分母都只统 13 个单小节盒）：

- `beatAccuracy`：分母 = 所有判出时值的拍数；分子 = 与该盒真值**同位置**并且 `duration`/`dots`/`rest` 全同的拍数；要求 `value == 1.0`（判出来的必须对，不猜）。
- `boxLengthMismatch`：判出的 `len(beats)` ≠ 真值拍数的盒数；要求 0（先保证每个符号都被检出，再谈时值）。
- `boxWrongClaimedOk`：`status == "ok"` 且 `sumMatches is True`、但逐拍与真值不同的盒数；要求 0（"声称确定且完整但错"是缺陷）。
- `boxComplete`：分母 13，分子 = `sumMatches is True` 的盒数；要求 13（p1 全是完整 4/4 小节）。
- `boxOk`：分母 13，分子 = `status == "ok"` 且 `sumMatches is True` 且逐拍全对的盒数；要求 ≥10。
- `boxUnderfilled`：`sumReason == "underfilled"` 的盒数（p1 应为 0；弱起/末小节/漏读都会落这里，只报告不判错）。
- `multiRestClean`：分母 2，分子 = 两个多小节休止盒都 `status == "unknown"`、`beats == ()`、`sumReason == "multi_rest"` 的盒数；要求 2。
- `boxAbstainMissingReason`：`status != "ok"` 却没有 `abstain` 的盒数；要求 0。

工具只读 fixtures，不写文件。

- [x] **Step 4: 跑单元测试确认通过**

Run: `.venv/Scripts/python.exe -m pytest tests/score/staff/test_rhythm.py -v`
Expected: PASS。

- [x] **Step 5: 加里程碑 B 门并跑**

`tests/corpus/test_staff_rhythm.py` 追加：

```python
@pytest.fixture(scope="module")
def measure_report() -> dict:
    spec = importlib.util.spec_from_file_location("check_staff_rhythm_full", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.evaluate_cases_full(_cases())


def test_measure_gate_milestone_b(measure_report: dict) -> None:
    """里程碑 B：判出的拍 100% 正确；完整小节（sumMatches）13/13；ok 且完整且全对 ≥10/13。

    真值拍号固定 4/4（SP-13）；多小节休止盒不产拍、状态 unknown 且带原因。
    弱起/末小节/漏读都会落 sumReason=underfilled，这里只要求 p1 的 13 盒都为 complete。
    """
    gates = measure_report["gates"]
    assert gates["beatAccuracy"]["denominator"] > 0
    assert gates["beatAccuracy"]["value"] == 1.0, gates["beatAccuracy"]
    assert gates["boxLengthMismatch"]["value"] == 0, gates["boxLengthMismatch"]
    assert gates["boxWrongClaimedOk"]["value"] == 0, gates["boxWrongClaimedOk"]
    assert gates["boxComplete"]["denominator"] == 13
    assert gates["boxComplete"]["value"] == 13, gates["boxComplete"]
    assert gates["boxUnderfilled"]["value"] == 0, gates["boxUnderfilled"]
    assert gates["boxOk"]["denominator"] == 13
    assert gates["boxOk"]["value"] >= 10
    assert gates["multiRestClean"]["value"] == 2
    assert gates["boxAbstainMissingReason"]["value"] == 0
```

Run: `.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py -v`
Expected: 全绿。**这是最终门**：`status=ok` 且 `sumMatches` 的盒必须逐拍全对（否则说明"猜对了/猜错了"都算缺陷，见 SP-11）；不到 10/13 就停，不接线、不写报告粉饰。`underfilled` 只报告、不判断是弱起还是漏读——p1 应为 0，出现就先查。

- [x] **Step 6: 写实测报告并提交**

`docs/staff-rhythm.md`：方法一句话、代码分工表、逐盒表（盒/真值小节/真值拍序列/判出拍序列/状态/abstain）、汇总（每项带分母：符干 51/51、横梁 51/51、符尾 51/51、附点 51/51、休止 22/22、里程碑 A/B 数字）、耗时、复现命令、**与主流方案的关系**（Audiveris 结构法 / oemer 分割+规则 / SMT 端到端；本计划为什么走传统结构法、哪些主流做法没采用）、已知缺口（单页、单曲、单排版；无三连音/双声部/跨小节连梁；整小节单休止未验；未接线）。

```bash
git add src/aiaomr/score/staff/rhythm.py src/aiaomr/score/locate/staff/dots.py tools/review/check_staff_rhythm.py tests/score/staff/test_rhythm.py tests/corpus/test_staff_rhythm.py docs/staff-rhythm.md
git commit -m "feat(staff): 小节内逐拍节奏判定与真图验收（SP-11/12/13；里程碑 B）"
```

---

## 里程碑门汇总

| 门 | 任务 | 条件 | 不过怎么办 |
|---|---|---|---|
| 符干 | Task 2 | 51/51 个音符有符干；13 盒逐盒数量全对；2 个多小节休止盒 0 符干 | 改算法，不许改门 |
| 横梁 | Task 3 | 51 根符干的入射层数 == 标注（m6 型 `[1,2,1,1,0,0]`） | 停下，横梁是主风险 |
| 符尾 | Task 4 | 51 个钩数 == 标注（20 个 1，31 个 0）；有梁符干不得有符尾 | 停下 |
| 附点 | Task 5 | 51 个音符的 dots == 标注（4 个 1，47 个 0） | 停下 |
| **里程碑 A** | Task 6 | 音符可判定部分 100% 正确；覆盖 ≥46/51；逐盒全对 ≥10/13；多小节盒 0 音符 | **停**，报告数字，不进休止符 |
| 休止候选 | Task 7 | 22 个休止字形 + 2 个 bar == 标注；类别全对 | 停下 |
| **里程碑 B** | Task 8 | 判出的拍 100% 正确；拍数不符 0；完整小节 13/13；status=ok 且完整但错的盒 0；ok 且完整且全对 ≥10/13；多小节盒干净且带原因 | **停**，不接线、不写粉饰报告 |

所有门的分母固定为 SP-13 登记的数字；**任何一条都禁止通过改门、删断言、调阈值来变绿**。

---

## 后续（不在本计划）

Task 8 出数字后，由用户决定是否另立计划做下列任一件（本计划一律不做）：

1. **接线为独立证据**：几何节奏 vs 模型 beat 序列对账，新增报警（例如 A13 `rhythm_mismatch`）或给小节打分器供几何证据（`docs/plan-measure-score.md` §2.3）。
2. **用几何时值覆盖模型读数**：风险最高，需要先解决"程序不许补写"与"几何认错怎么办"的边界；不在本层职责内。
3. **扩语料**：第二首歌/第二页/不同分辨率/不同刻谱；当前所有数字只对 NIGHT DANCER p1 系统 1-5 有分母，不外推。
4. **补符号**：三连音、装饰音、双声部、跨小节连梁、整小节单休止符；每一类都要先有真图样本与独立门。

---

## 简化方案已知盲点（相对主流，核对后）

按"会不会让本页门通过、但结论其实错"排序。前 5 条已修进上面的任务；后 5 条是本层明确不覆盖、必须写进报告的。

**已修进任务（不修就是真漏）：**

1. **长连梁按相邻对重复计数**：4 根符干一条长梁，若按相邻对生成三段再数端点，中间两根会被数 2 次、判成十六分。已改 `Beam.stems` 元组 + "同一层、同厚度、端点相接合并成整条梁线"，并加 `test_long_beam_counts_each_stem_once`。本页所有连梁组都是 2 根，旧写法在这个语料上**测不出来**——这是最危险的一条。
2. **斜梁用整行覆盖率会失效**：m6/m7 的梁是斜的，一行墨迹不可能横跨整个符干间距；naive 探针"5 对只出 1 层"很可能就有这个原因。已改成 Audiveris 式"平滑 + 梁厚圆盘闭运算出候选块 + 按拟合斜率剪切后分层"。
3. **符干检测带**：2.5 格是 R-12 符头带的参数，而符干实测 3.41-4.11 格，加线音符还要再加偏移；已改 `_STEM_BAND_PAD_DEG=6.0`，并加"谱表下方 4 格的头"单测。
4. **`filled`（实心/空心）没被音高层验证过**：时值层依赖它区分四分/二分/全音符。本页 51 个音全是实心，已加独立门；判出 `None` 就过不了门。
5. **负样本不足**：休止/符尾/附点的窗口会撞上临时记号（m13 降号）、谱面文字（m11 "sl."）、连音弧（m12→m13）、断音点；已把这些加进 rest/flags 的负样本，dot 的左侧/断音点已有单测。

**本层明确不覆盖（报告里必须写，不能默默当"能判"）：**

6. **和弦/双音与多声部**：本页 0 个和弦，计划里 `Stem.head_index` 是单数、`RhythmNote` 按符头计；出现两个符头共享一根干时，第二个符头会 `stem_missing` → 整小节 unknown（不猜）。要支持双音/多声部，需要把 `Stem` 改成 `head_indices`、按声部分组、拍序列去重——那是下一份计划，不在本层。
7. **三连音等 tuplets**：本页没有。**拍和相等不能证明没有 tuplet**（三连音可能凑出和普通音符相同的总 tick），所以 `sumMatches` 只能否决、不能证明；报告必须写"本层不判 tuplet"。后续语料出现时，要单独检测数字/括号再 abstain。
8. **弱起/不完整小节（口径已订正）**：缺口不在"判不了"，而在"不能把合法不完整和漏读混在一起判错"。
   - 弱起的定义是第一个小节只有一部分拍；**缺失的整拍不写休止**，谱面直接从第一个音开始，最后一个小节通常也不完整、与弱起互补。弱起内部在起始拍上可以有休止（例如从反拍进，前面画一个八分休止），但"缺的整拍"不会补休止。
   - 跨系统切分的小节、自由节拍也可能看起来"少拍"；换拍号不是不完整——换拍后按**新拍号**是完整小节（本层只消费 skeleton 的 `timeSignatures` 事件，不从拍和反推换拍；换拍检测是 verify 的 A11）。
   - 所以本层把"符号判定"和"拍和"分开：`status` 只说符号判没判出，`sumMatches/sumReason` 说拍和；`underfilled` 只记录，不判错、不补。弱起/末小节/漏读在图形上同形时，本层不猜是哪一种。
   - **全链路现状**：四首冻结真值 dump 实测每小节和都等于拍号（NIGHT DANCER 102/102、打上花火 107/107、老人与海 38/38、Клетка 65/65，0 例外），所以当前语料没有弱起；但 `eval/score.py::load_truth` 仍会拒绝弱起真值（要求每小节和==拍号）。将来语料出现弱起，真值加载、A1 口径、GP5 writer 都要先改——不只是节奏层。
   - **范围决定（2026-10-23，用户确认）**：本计划保持 p1 + 现有四首语料（实测无弱起/不完整小节）；`underfilled` 只报告、不判错；弱起/末小节/跨系统切分作为下一计划的前置，先改真值加载与 A1/GP writer 口径。
9. **跨小节/跨系统连梁、跨行连音、装饰音/倚音、tremolo、反复/跳房子/反复结尾**：本层不读；遇到时符号会多出来或少拍，可能落 `partial`/`unknown` 或 `sumMatches=false`，但**不能保证所有情况都被拍和抓到**（例如装饰音不影响拍和）。
10. **单字体/单分辨率/单页**：规则式符尾/休止分类只在这页字体和 35.5 deg 上验过；换字体、换分辨率、扫描/手机照片都要重新扩样本，报告里不能外推。

**介于两者之间的已知风险：**

- **2 钩/3 钩符尾没有真图样本**：本页能确认的只是 1 钩八分和"有梁无尾"；16/32 分只走合成图单测和 `beams` 层级。若后续页面出现无梁十六分，需要补真图 fixture。
- **梁厚用"符干厚 × 1.6"估计**：Audiveris 提到一页里可能存在两种梁厚；我们的比例带 (1.5-3.0) 能兜一部分，但换刻谱要重测。
- **谱面文字/数字/指法**：休止检测会把这些当候选再靠形状 abstain；本页只有 "sl." 一处，换曲可能更多。
- **和弦/双声部之外，单声部内的"多符头同拍"**（如装饰音）也按"多出来的头"处理，可能整小节 unknown。
- **TAB 带没在真系统裁片上验过**：`tests/fixtures/staff/` 只有五线谱带（loader 把 `tabY0` 设成 0），所以 Task 2/7 的"按 `tabY0` 裁剪"逻辑没有真图门；接线到真实 system 裁片前，必须补一条"含 TAB 带的系统裁片"集成测试，否则 TAB 数字/斜线可能被当休止/符干。
- **fixtures 垂直留白只有 ±100 px（2.82 格）**：本页 probe 实测符干候选最高超出谱表 2.34 格、最低 1.97 格，没有真符干被裁；但 6 格检测带会被裁片边界截断，换页/换裁片要复核留白。
- **印刷小节号/谱面文字**：休止检测用"五线内 + 0.5 格"的紧带挡；符干厚度直方图限制在"五线上下各 1 格"；但本页没有把"文字压在谱表内"的版式验过（m11 的 "sl." 在谱表上方），换曲要加负样本。

---

## 自检（写完计划后逐条核对）

- **Spec coverage：** SP-09..SP-13、R-15..R-19 都有任务；§5.2 常量在每个任务 `Interfaces` 里逐条给出；§1.6/§9.3 的前置由 §0 覆盖。
- **Step scan：** 每个 step 都能让执行者只写一样东西：测试 step 给了断言，代码 step 给了签名/规则/常量，验证 step 给了命令与期望输出。
- **Type consistency：** `Stem`/`Beam`/`FlagMark`/`DotMark`/`RestMark`/`RhythmNote`/`MeasureNoteSet`/`RhythmBeat`/`MeasureRhythm` 的字段在后续任务里的引用与定义一致；`ticks_of_duration` 只在 `invariants.py` 定义一次。
- **Review Focus：** 五条风险各自绑定了任务（横梁→Task 3、符尾→Task 4、休止→Task 7、附点→Task 5/7、断符干/连音→Task 2/6）。
- **盲点核对：** 主流方案核对后补了长梁入射合并、斜梁剪切分层、符干/休止检测带、`filled` 独立门、负样本、TAB 带裁剪；和弦/声部、tuplets、弱起、装饰音等按"不做但要报告"单列，见"简化方案已知盲点"。
- **比例：** 任务 1-8 覆盖同一份 5 系统样本，没有为未来的多页/多曲提前设计；不做接线、不做 A1 报警、不碰 CLI。
