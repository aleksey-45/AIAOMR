# T14E 行归属实验（CP1）：O 组件所有权 vs B x-dependent 边界（2026-12-23）

结论：**GO —— 推荐 O（组件级 per-row ink ownership + 共享结构单列）进入 T14 产品实现**，
不采用纯 x-dependent 边界作为主方案。6 个人工审计真实页上：O 外来墨迹/本行丢失均为 0，
B 丢失 0.8%–2.3%（加权 1.25%），B0（水平中点带）丢失 1.9%–10.8%（加权 6.7%）；三者在
共享小节线单列并按行切片后 measure grid 均 63/63 行保留（**presence-only 检查，不惩罚多余
竖线**；T14 产品验收发现 hello-01 的 4/4 拍号竖笔被当作 shared bar，见 §4 勘误）；
但去掉共享小节线的 O_naive 为 **0/63**，证明“共享结构单列”是必需组成而非附属。O 掩码选择 4–59 ms/页，B DP 44–1103 ms/页
（Python 原型，仅掩码选择；不可直接当 C++ 预算）。**未验证**：p3 真实 2px 紧缝、跨谱表
符干梁（仅 1 个跨行候选）、22 页全量人工真值；p7/p8/p3 整页原图不在工作区（仅有裁片），
Hello 实际为每页 11 或 13 行、**每页 1 个 system**（不是“1–2 system/页”）；p12 整页可用。

## 1. 样本与可用性（先核对事实）

| 样本 | 可用性 | 行结构 | 用途 |
|---|---|---|---|
| Hello `build/tmp/hello/page-01..22.png` | 22 张整页，2339×1654 | 9 页 11 行、13 页 13 行；**每页仅 1 个 system**；无 TAB；含 Piano/Keys 双谱表、Gtr/Bass、Drums、歌词、加线、连线、articulation | 全部 22 页：运行时 + grid；其中 01/05/08/22 进入审计指标 |
| p12 `build/tmp/font_study/p12_300-012.png` | **整页可用**（3505×2480；0.3° deskew）；`p12_*left.png` 只是裁片 | 4 systems / 11 行：Intro=staff(bass)+TAB；Verse×2、Chorus=treble(vocal)+bass+TAB。tr→bass 缝 219 px，bass→TAB 118 px | 真实 3 行 staff+TAB、歌词/和弦/长连线密集页；进入审计指标 |
| P/parade `assessment/P/piano/parade/images/page_001.png` | 1328×428 钢琴大谱表（2 行，3 小节） | 2 行/1 system，双谱表共享小节线（连续 run 跨两行） | 真实双谱表；进入审计指标 |
| p7/p8 | **整页缺失**；仅 `build/tmp/font_study/p7_intro_left.png`（900×400）、`p7_verse_left.png`（900×420）为 bass+TAB 左侧裁片，含和弦名/滑音/高把位加线；无 vocal 行整页 | 不构造成整页实验 | 只作形态参考，不计入指标 |
| p3 | **整页缺失**；仅 `build/tmp/hello_probe/p3_gt_bass.png`、`p3_overlap_zoom.png`、`p3_labels_lower.png` 与 `AIAOMR_materials/defense/20261227_v3_assets/p3_source_bw.png` 局部；p3 的 Gtr.1 hollow/Bass high note 2px 紧缝无法在本实验复现 | — | T14 产品验收必须另行用 p3 局部/合成紧缝测试 |
| 紧缝合成 | 未做（时间）；Hello 最紧 staff 缝 42 px≈3.5°@deg12，p12/parade 缝更大 | — | 明确列为未验证项 |

本实验**不使用任何真实裁片作模板**（模板/阈值选型不属于 T14E）；只做行归属/切割原型，
不改 `src/`、`include/`、`assessment/`、truth、原图；只写 `build/tmp/ownership_exp/` 与本报告。

## 2. 原型方法（可复跑）

预处理（`rowlib.py` → `ownership_core.py`）：灰度二值（Hello/parade thr=170，p12 thr=180）、
按长横 run 检测 5 线 staff / 4 线 TAB、系统窗口；`sym_ink = binary − staff/TAB 线 − barline 像
素`。p12 取 x≥330 排除左侧 brace/谱号/调号/调号/拍号区（header cut 另行处理）；Hello 窗从
staff 线起点（含 system 起始小节线）到末端；parade x≥140 排除钢琴 brace。行号改为**全页全局
唯一**，行线段 cluster 行集合即 `line_mask`。

- **B0（水平中点带，当前固定带基线）**：相邻行边界的 y = `(bottom_i+top_{i+1})//2`；行区域为
  水平矩形带 `[y0,y1)`；选该区域内全部非结构 ink（含歌词/和弦/他行墨迹），再加本行
  shared 小节线切片。
- **B（x-dependent 边界）**：每个相邻行对在 gap 条带 `y∈[bottom_i, top_{i+1}]` 上求一条
  最小代价折线 seam y(x)：代价 = ink 像素 30 + 斜率 1.3/px + 中点拉回 0.015/px；两遍
  min-plus 扫描 O(W·H)，回溯限制步长 16；行区域由上下 seam（首/末行用 system 窗口）夹出。
  选区域内 ink + 本行 shared 小节线切片。非结构 ink 含 tag（释放重音、articulation、
  音符/歌词等）均参与 seam 代价，故 seam 会绕开墨迹岛。
- **O（组件所有权 + 共享结构单列）**：非结构 ink 的 8-连通分量（area≥3）→ 标注/归属；
  行 crop 选 = 本行 owned 分量像素 ∪ shared 分量（复制给 touch 行）∪ 本行小节线切片；
  装饰（歌词/和弦/力度/排练记号/measure number）不进入任何行，也不当“外来墨迹”。
  共享小节线：**单列**（全局 `Barline` 列表，x 为 measure grid；run 记录覆盖的行 band），
  按行把 run 裁剪到 `[row.top−1, row.bottom+2]` 后复制给该行；共享 run（如 Hello Piano 双行、
  Vocal 三行，parade 双谱表连续线）不在每行重新检测，也不切坏。
- 共享结构仅包括：staff/TAB 线（每行自有）、小节线/起始小节线（单列后按行切片）、跨行音乐
  符号（shared 分量，按 touch 行复制）。左侧 brace/header 不进 measure 窗。

参考标注（`oracle.py`）不是独立人工真值：按 staff 锚定的规则给分量赋 `row/shared/decoration`：
core 带像素 → 行；触带 ≤0.45° → 行（stems/低音等）；ledger 残差（k=1..6，≤0.16°）→ 行；
detached notehead 借近邻 ledger/note 锚；arc（细低填充）按最近 notehead 归属；articulation
小点/短横按最近锚定音乐分量；歌词按**密集基线带**（≥6 个 compact glyph 且含 ≥3 连链）为文本。
`manual_audit.json` 记录 48 条人工审计覆盖：
(1) 14 条 arc：自动只给出 13 个 `shared`（多因“最近音符距离”与上一行 beam/drum slur 打平），
人工看 `audit_shared.png` 后 12 条判为单行 tie/slur（主要为 Bass row11 低音上的 tie 紧邻
Drums row12），1 条 hello-03 (647,422–670,451) 保留为真实跨行候选；hello-19 未知 arc 归 row8；
(2) 34 条文本→低音恢复（hello-01/08/12：staff 下 <2 px 的低音音符/加线被“密集 glyph 带”
误判为歌词；按距离变换半径 ≥5.3 恢复其行）。审计页 = hello-01/05/08/22 + p12 + parade；
hello-12 用于补审计但未进 6 页指标表。22 页自动运行另有 1 个 unknown 已用覆盖修复；
**并非 22 页全量人工真值**。

## 3. 指标定义

以审计后的参考标签为真值，像素统计（排除 staff/TAB 线；小节线单列，不计入 music 指标）：
- `own_loss` = 本行私有 music ink 未被本行选中 / 本行私有真值；`foreign` = 本行选中像素中属于
  其它行私有 music 的像素 / 本行选中私有 music（`foreign_rate`）；二者在 B/B0 因“区域内非结构
  ink 全部归某一行”而守恒相等（丢失的本行像素即成为他行 foreign）。
- `nonmusic` = 选中像素中 decoration 真值（歌词/和弦/力度等）；共享结构另计。
- `foreign_comp`：一个 ≥20px 其它行分量 ≥50% 像素落入本行；`lost_comp.role`：本行分量
  <80% 像素被选中，按启发式 role（notehead/rest、stem、beam、ledger、arc、articulation、
  mixed、small-glyph）分类。
- `grid`：每个 system 的小节线 x（检测覆盖该 system 全部行、run 覆盖各行的竖线；含起始/终止
  双线），本行选中 ink 在 `[top−1,bottom+2]`、x±1 内列暗像素覆盖 ≥85% 行，则该 bar 算保留。
  **该指标只查“应有 grid bar 被保留”，不检查多余/假阳 bar**；rowlib 候选未做 header-zone
  （谱号/调号/拍号竖向笔画）排除，Hello-01 的 4/4 拍号竖笔在 native 页是斜的、未被 rowlib
  检到，所以 T14E 未暴露该假阳（见 §4 勘误）。
- `barline_cov` = 本行 shared 小节线切片中实际被选中的比例。
- 运行时不包含检测/CC/标注；O = 掩码选择+barline OR；B = seam+区域选择；B0 = 区域选择。

## 4. 结果（6 个审计真实页；`metrics_audited.json`）

| 页 | rows | 真值 own px | O own_loss / foreign / nonmusic | B own_loss | B foreign px / comps | B nonmusic | B0 own_loss | B0 foreign px / comps | B0 nonmusic | grid O/B/B0 |
|---|---:|---:|---|---:|---|---:|---:|---|---:|---|
| hello-01 | 11 | 57,843 | 0 / 0 / 0 | 2.19% | 1,265 / 12 | 9,034 | 6.41% | 3,705 / 16 | 9,034 | 11/11 |
| hello-05 | 13 | 81,097 | 0 / 0 / 0 | 2.30% | 1,862 / 4 | 8,660 | 5.87% | 4,761 / 8 | 8,660 | 13/13 |
| hello-08 | 13 | 119,648 | 0 / 0 / 0 | 0.83% | 995 / 6 | 4,138 | 10.78% | 12,898 / 18 | 4,138 | 13/13 |
| hello-22 | 13 | 119,858 | 0 / 0 / 0 | 1.43% | 1,714 / 23 | 2,336 | 9.48% | 11,368 / 38 | 2,336 | 13/13 |
| p12 | 11 | 97,536 | 0 / 0 / 0 | 0.00% | 0 / 0 | **52,098** | 0.00% | 0 / 0 | 52,098 | 11/11 |
| parade | 2 | 17,276 | 0 / 0 / 0 | 2.01% | 347 / 2 | 146 | 1.93% | 333 / 2 | 146 | 2/2 |
| **合计** | **63** | **493,258** | **0 / 0 / 0** | **1.25%** (6,183 px) | **47 comps** | **76,412 px** | **6.70%** (33,065 px) | **82 comps** | **76,412 px** | **63/63** |

- O 的 own_loss/foreign = 0 是**相对于参考标注的定义性结果**（O 实现同一归属规则 + 审计覆盖），
  不是独立准确率；真正有信息量的是 B/B0 对同一真值的偏离、O 的 grid/共享/运行时与失败面。
- B 的 own-ink loss 几乎全是非主音符类：按 role（6 页合计）arc 25 分量/4,139 px（占丢失 67%）、
  ledger 20/893、mixed 4/630、articulation 9/140、small-glyph 1/126、audited 低音恢复 1/147；
  **notehead/rest、stem、beam 丢失分量数 = 0**（B 对核心符头/符干/符梁在本样本保留良好）。
  B0 更差：除 arc 50/13,810、mixed 45/15,915、ledger 20/893 外，还丢 notehead/rest 8 分量/600 px。
- 逐行外来看：hello-01 B 丢失集中在 row6→row7（605 px：Pno treble 低音/加线）与 row7→row8
  （493 px）；hello-05 B：row8 Pno treble 367→row7，row10 Gtr 660→row9，row11 Bass 835→row10
  （相邻行的加线/高音/梁/连音线跨中点）；hello-22 B：row3/4 互相 301/719 px（Tpt/Sax 高频
  articulation+arc）、row5→6 401、row7/8 235/65、row10/11 161/67；parade B：row1→row0 347 px
  （LH 高音/梁越过中点进入 treble）。hello-08 B 仅 995 px（主要为 row11 tie+BG2 低音/arc）。
- **p12 特别说明**：B/B0 own_loss=foreign=0，因为 treble→bass 缝 219 px、bass→TAB 118 px，
  中点带已天然分开各行；但 B/B0 各把 **52,098 px 非音乐/装饰 ink**（歌词、和弦名、长延音线、
  lyric extender、排练文字）留在行 crop 内（相对 O=0）。所以“foreign 低”不等于 crop 干净；
  对由多行大缝组成的 staff+TAB 页，边界法的主要污染是装饰文本，不是他行符头。
- 共享结构/measure grid：O/B/B0 均 **63/63 行**全 grid 保留；`barline_cov_min=1.0`；全 24 页
  （Hello 22 + p12 + parade）O/B 均全行 grid OK。**O_naive（同样组件所有权，但不把小节线单列
  切片）grid 0/63** —— 共享 barlines 单列是必需项。B 若不单列小节线，共享 run 会被 seam 切成
  半段/归错行，故推荐中 B 也共享同一 barline list，不比较“无共享”的 B。
- **勘误（T14 产品验收后，2026-12-23）**：T14E 的 63/63 是 **presence-only**，不惩罚额外
  spurious bar，也未覆盖 header 区拍号假阳。Hello-01 的 T14E bars 列表 9 条 = 起始 + 8 内部
  = **8 measures**；native rowlib 漏掉的 native x≈413–417 竖笔是 **4/4 拍号竖线，不是小节线**。
  T14 C++ 在 deskew 后 e2e 页（3361×2446，11 行 deg19）把它作为贯穿全部行的竖线检入
  shared 列表（scaled x=513），直接使用会把 8 measures 误切成 9（measure_1 header-only，
  measure_2 从 4/4 中段起；真首小节线 x=730）。T15 以 `max(row.header_right)=541` 过滤
  `shared x<=541` 后恢复 **8 measures**（start + 8 内部 bar 共 9 界）。因此：**O 的 ownership
  结论 GO 不变；T14 的 shared-barlines 检测需补 header-zone 排除（拍号/谱号/调号竖向笔画
  不得进 grid）；“共享单列必需”（O_naive 0/63）仍成立，但 grid 63/63 不能当作无假阳证明。**
- 跨行符号：审计后 6 页内真正 `shared` 音乐分量 = 0（hello-03 的候选不在 6 页表；它是唯一保留
  的跨行 slur 候选）；Hello Pno/Keys 双谱表未出现跨谱表符干梁。O 的 shared 分量“按 touch 行
  复制”仅有 1 个候选支持，**跨谱表梁/跨行 slur 的真实覆盖未验证**。

运行时（Python 原型，含 numpy/OpenCV；`runtime_all.json`、`metrics_audited.json.runtime`）：

| 页 | comps | overrides | O ms | B0 ms | B ms |
|---|---:|---:|---:|---:|---:|
| hello-01 | 936 | 14 | 25.1 | 31.1 | 596.5 |
| hello-05 | 1,148 | 1 | 31.3 | 38.7 | 732.6 |
| hello-08 | 1,440 | 11 | 32.0 | 42.1 | 760.6 |
| hello-22 | 1,732 | 0 | 34.0 | 39.5 | 681.1 |
| p12 | 1,374 | 0 | 59.0 | 72.7 | 1,103.1 |
| parade | 219 | 0 | 4.3 | 1.0 | 44.0 |
| 全 24 页范围/中位 | — | — | 6.4–58.3 / 32.4 | — | 44.3–1,168.7 / 726.1 |

O 掩码选择为 B 的 1/10 量级（p12 约 1/19），主要因为无 DP 逐列循环；B0 选择快但质量差。
C++ 中 O 的一次 CC/标注 + 每行掩码预计为 purify 小头（仍需 T14 实测；不把 Python ms 当预算）。

## 5. 失败案例与边界（必须带入 T14）

1. **staff 下的文本 vs 低音音符**：Hello 歌词是粗体（距离变换半径 5.4–5.6），与低音 notehead
   （5.8–6.4）几乎不可分；hello-01/08/12 的 staff 下 <2 px 低音链被自动“密集 glyph 带”误判为
   文本（共 34 分量，审计覆盖恢复）。p12 歌词细体较易分；hello-01 歌词在 staff 下 2 px。
   产品实现需要**显式 text 带/字体先验或保守规则**；当前建议以“密集基线带 + 至少 3 连链 +
   仅 top-3 行 gap 的文本候选”起步，但**不要**把任意 compact 粗块归行；未在 22 页全量审计。
   次要：单字/短词（如 "Ku"）若紧贴 staff 且不在密集带会误落 row；p12/Hello 有少量此风险。
2. **砍断后的碎片**：去掉 staff/TAB 线后，低音 notehead 与 stem 被线分开（hello-01/08/12）；
   tie 与 note 分离；ledger 线是独立分量。O 需要**分组锚定**：触带 ≤0.45°、ledger 残差、
   近邻 note/ledger 锚、arc 找最近 notehead、articulation 找最近锚；实现中应检测
   “staff 线断开”的碎片并在 CC 前后做**行内连通补接**（共用同一 x 的 stem 上下段），否则
   注释/归属规则会变复杂。原型中 5 个规则 pass + 人工覆盖才到 0 unknown。
3. **紧凑缝（p3）未测**：本实验最紧为 Hello 42 px（3.5°）；p3 的 ink 间 2 px、Gtr.1 低
   hollow 与 Bass 高 note 在同一 y 区。O 在 2 px 缝时仍可凭“低音 stem 向上/ledger 在
   note 上方 → 上行；高音 stem 向下/ledger 在 note 下方 → 下行”区分，但**没有真实整页/裁片
   验证**；B 的 seam 在 2 px 缝会被迫穿墨，预期差，但未实测。T14 验收必须用 p3 局部
   （hello_probe p3_gt_bass/p3_overlap_zoom）或合成紧缝页面覆盖。
4. **跨谱表符干梁/跨行 slur**：真实样本中未出现（只有 hello-03 一个候选）。O 的 shared 列表
   按 touch 行复制可处理，但需要产品中明确：shared 分量不得作为任一行的私有 symbol 被
   measure/staff reader 重读；只在需要行出现，并带去重/来源 flag。未验证。
5. **左侧 header/brace、谱号/调号/起始小节线**：p12 的 x<330（brace/clef/key/time）与 Hello
   起始小节线（x≈x0）处理不同；p12 的 brace 被排除在 ownership 之外，Hello x0 是共享起始
   barline（计入 grid）。产品里 header cut 仍由 skeleton 的 `safe_header_cut` 负责；T14 的
   ownership 窗应从 T13/RowPlan 的 content/row band 推，不能把左侧 brace 当音乐。
   **产品验收勘误**：header 区不只有 brace/起始线——Hello-01 的 4/4 拍号竖笔（native
   x≈413–417；deskew 后 scaled x=513）横跨全部 11 行，会被“贯穿全部行”的 shared-barline
   规则误检（native rowlib 因倾斜未捡到，故 T14E grid 未暴露）。shared-barlines 候选/输出
   必须排除 header 区（谱号/调号/拍号；可用 `row.header_right` 或等价 header zone），
   T15 当前以 `max(row.header_right)=541` 过滤 `shared x<=541`，Hello-01 恢复 **8 measures**；
   T14 侧后续应把该排除前移（或在 API 文档明确 shared 列表仍需 header filter）。
6. **参考标注不是真值**：6 页人工审计仅覆盖 boundary arcs（14）与三页文本/低音（34）以及
   visual overlay 全页检查；未人工逐分量核对所有 6 页，也未审完 22 页；真实页不能作模板/
   阈值选型，本实验亦未用于任何阈值。C3/C4/P/V/staff truth 与 p7/p8 回归未在本实验跑
   （T14 实现后由 lead/T31 跑）。

## 6. 推荐实现（T14，可直接写 C++ purify crop）

**判定：GO（O）**；B 仅作为紧急 fallback/实验对照，不写入主路径。

- **单元**：**非结构 ink 的 connected component + 行内碎片分组**，不是像素归属、也不是
  “原始连通域 ownership”。先在 purify 的行带/核心外屏蔽 staff/TAB 线、barlines 与左侧
  header，再 CC（8 连通，area≥3；CC 前把被 staff 线切断的 stem 上下段/同 x 的 note 与 ledger
  用行内补接恢复，或 CC 后按 x 邻域并组）→ 每个 group 标 `row owner | shared(cross-row) |
  decoration`；输出**每行 bitmap mask**，不是只给矩形框。
- **共享结构（单列）**：`SharedStructure { vector<Barline> }`，每条 = `x/x0/x1 + vector<Run>`
  （run 覆盖的 row ids 与 y 区间）。小节线检测按 system 全行覆盖（缺任一行不算 barline，
  排除对齐 stem/beam；起始小节线/重复小节线同列）；共享 run（Piano/Keys/Vocal 组、parade
  双谱表）只存一份，**按行取 `[row.top−1, row.bottom+2]` 的 y 切片**复制入行。行 staff/TAB 线
  仍属各行自身结构，不共享。跨行音乐分量进 `shared_symbols`（带 touch rows），不进私有
  owner；不要对 shared 分量重复计入 barline/grid 或私有 note。
- **归属顺序（建议常量先按本实验 derivation 命名，T24/C4 前不新增 px 阈值）**：
  1. 行 core band overlap → 该行（若多行高厚像素分裂 → shared cross-row；细薄 overhang 仍归
     主行）；
  2. 无 core：触带 ≤0.45°（stem/低音/rest）→ 行；ledger 残差 k=1..6 ≤0.16° → 行；
  3. 纯 ledger 线：残差唯一 → 行；双侧残差打平/均无 → 近邻 notehead 锚（**优先 notehead/
     stem/small-glyph，不取 beam/arc**，否则 hello-22 Keys 高音 ledger 会被上方 Keys treble
     的 beam 抢走——审计已见）；
  4. detached compact notehead：借近邻 ledger/note 锚；否则近侧 ≤0.8°；
  5. arc（细低填充）：按最近 notehead 的 owner；多 owner → shared；top/bottom detached
     → 首/末行；
  6. 小 articulation 点/短横：归最近锚定音乐分量；
  7. 文本/装饰：密集基线带（≥6 glyph 且 ≥3 连链）或远离 staff 的 compact/短横 → decoration；
     **不进任何行**；p12 长 lyric extender 等 `w>3.3°` 的细长横线必须文本，不能当 ledger；
  8. 仍未决的 gap ink：**宁可保留不丢** —— 进 `shared` 给相邻两行（并记 warning），而不是
     静默归一行或丢掉；这也符合“共享结构单列/不静默失败”。T14 需输出 unresolved 计数供验收。
- **裁片输出**：行 crop 矩形 = x 由 T13 measure cell、y 由本行 owned 分量 bbox ∪ 本行 staff
  band ∪ 共享栏 y 切片（不扩到相邻行 core；ledger/arc 的超出由 owned 分量 bbox 自带）；
  矩形内像素只保留 owned + shared + 本行 staff/TAB 线；他行私有 ink、decoration 用白底清零。
  旋转/坐标：purify 坐标不变，crop 只取像素不改 `rows[].lines`。
- **与 T13/T15 的契约**：`~`/kDrop 行**完整参与**分带、归属、共享、切割；切完后从
  `ScoreSystem.rows` 移除（**只在输出里存在 kept 行**），kept 行保持 top-down 声明顺序与
  row 身份（line 坐标仍为 purified page 坐标，不做平移）；T13 给的 instrument/
  optional track/target/transpose/disposition 元数据原样透传，row_index 在 drop 后按 kept
  顺序重映射（skeleton 的目标/逐行 header 读取用 rows[].lines 直接工作，不依赖原 drop 行号）。
  这与 row-cli 的 T15 需求一致；T14 ready 时需告知其 drop 后 rows/line 语义。
- **集成点**：T14 写 `src/purify/crop/**`（新增 ownership/row crop 模块）与
  `src/purify/system/cut*`，以及在 `include/aiaomr/purify/api.hpp` 增加每行 crop mask /
  shared barline 输出（与 T13 的 `layout/api` 串行，不并行改同一文件）；行归属必须在 purify
  发布 `ScoreSystem` 之前完成（plan §3.9），skeleton 只消费 result rows/crops。O 的 CC/
  mask 放 purify；measure/staff 不重新做归属。性能/内存：只做一次全页 CC（O(页像素)）+
  每行 u8 mask（页大小）或 row bitmap；barline 列表 O(bars×rows)；避免对每行复制整页
  gray/binary。T14 先以 p3 局部 + Hello 11/13 行 + p12 3 行 + parade 2 行为验收门，
  再跑 staff truth/P/V 回归；p7/p8 目标 notes 88/89 由 lead/T31 用可用替代样本声明未验证。

## 7. 复跑与产物（`build/tmp/ownership_exp/`）

- `rowlib.py`：整页检测（Hello 22/p12/parade）、staff/TAB 线、系统窗口、barlines（全行覆盖）；
- `ownership_core.py`：预处理、连通分量、行带/二值/barline mask；
- `oracle.py`：参考标注 5-pass + `apply_overrides`；
- `build_manual_audit.py` → `manual_audit.json`（14 arc + 34 text/low-note）；
- `ownership_exp.py`：O/B0/B 掩码、逐行指标、overlay、crop 对比；输出 `metrics_audited.json`、
  `runtime_all.json`；
- 视觉：`overlay_O_<page>.png` / `overlay_B_<page>.png`（6 页；O 行色 + B 红 seam）、
  `crop_O_<page>_rNN.png` / `crop_B_...`（逐行对比）、`audit_shared.png`、`audit_unknowns.png`、
  `labels_hello-01/05/08/12/22.png`、`labels_p12.png`、`labels_parade.png`。
- 复跑（`.venv\Scripts\python.exe`，`$env:PYTHONPATH='build\tmp\ownership_exp'`）：
  `import build_manual_audit; build_manual_audit.main()` 后
  `import ownership_exp; ownership_exp.main()`（约 1–2 分钟，含 24 页运行时）。

**未验证/未做**：p3 真实 2px 紧缝、跨谱表符干梁/真实跨行 shared 符号、22 页全量人工真值、
C3/C4/P/V/staff truth、p7/p8 notes 88/89、T14 产品 C++ 性能/内存、C++ 侧阈值 C4 登记（原型中
0.45°/0.16°/0.8°/1.8° 等为本次 derivation，进产品须按 threshold_policy 记录 owner/selection，
或先作为具名常量待 T24）；Hello “1–2 system/页”的 lead 描述与实际不符（实测每页 1 system、
11/13 行）——本报告以实测为准。
