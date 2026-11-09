# 符干 / 符尾（以及横梁）的识别方案：资料、实测与设计

> 状态：**调研 + 方案分析，未实现**。这篇文章回答"读时值缺的符号（符干、符尾、横梁）该怎么认"，
> 特别是"模板匹配在这三样上各自管不管用"。数字都可以用 `out/tmp/stem_flag_probe3.py`（一次性探针，
> 不入库）复现；外部资料都给了链接，区分"我读过原文"与"只搜到条目"。
>
> 前置阅读：`docs/spec-v3.md` §2.11（五线谱音高，R-12/R-13/SP-01..08）、`docs/staff-pitch.md`
> （符头/临时记号的落地方式）、`docs/template-matching.md`（模板匹配的总体结论）。

## 0. 一句话结论

**这三样东西不是同一个识别问题**：

- **符干**是"细长竖线"，没有可区分的字形——模板匹配会退化成"匹配任意一条竖线"（谱线、小节线、加线
  都会响应）。文献与本仓库的旧实现都用**行程/形态学/结构判据**，不用模板匹配。
- **符尾**是"弯钩字形"，SMuFL 明确把它定义成字形（flag8thUp/Down…，1–8 条、上下两个方向），外形可区分，
  **模板匹配/自举模板才是对路的**；但要先和横梁分开。
- **横梁**是"填充平行四边形"，靠**形态学 + 结构线**（Audiveris 的 BEAMS 做法）比模板匹配稳；而且
  必须**先认横梁、再数符尾**（有梁的符干不数符尾，梁和尾在字形上完全不同但空间上都贴在符干端）。

所以正确的顺序是：**符头（已有）→ 符干（结构法）→ 横梁（形态学+结构）→ 符尾（模板匹配，只对无梁符干）
→ 归属/时值**，而不是"拿一个模板在整页上扫"。

## 1. 外部资料说了什么

### 1.1 Audiveris 的 `STEM_SEEDS`（符干种子）—— 结构法

原文：<https://audiveris.github.io/audiveris/_pages/explanation/steps/stem_seeds/>（已读）

要点：

1. **先用统计估符干厚度**：在"谱表区 + 上下各约一格的带"里，去掉谱线/小节线/谱号区之后，统计
   **横向墨迹段长度直方图**，峰值就是符干厚度（示例图里 2 px，最大 3 px）。这个值随刻印/分辨率变，
   所以必须**按页校准**，不能写死像素。
2. **竖直线段（vertical filaments）**：用"足够细、足够长"的竖直段建候选，允许把相邻的兼容竖段和小横段
   并入（只要总厚度不超过厚度上限）。
3. **逐候选检查**：斜率、直直程度、长度、干净程度（相邻像素不能太多）、上端黑度/下端白度；阈值按
   "输入质量等级（synthetic/standard/poor）"调。
4. 真实页面里符干会**断**（缺像素、与符头/梁连接处损坏），所以这一步只找**种子**，完整符干留到后面的
   `STEMS` 步用 heads/beams 拼。

对我们的启示：符干厚度/长度**按页统计**、不要写死；"断成几段"是常态，要靠"列行程 + 允许小间隙"。

### 1.2 Audiveris 的 `BEAMS`（横梁）—— 形态学 + 结构

原文：<https://audiveris.github.io/audiveris/_pages/explanation/steps/beams/>（已读）

1. 梁 = **填充的平行四边形**，比较水平、长、厚。
2. 预处理：从 no-staff 图开始 → **去掉"横向段长度小于最大符干厚度"的竖线**（= 去符干）→ 3×3 中值 + 3×3
   高斯 → 用**直径≈梁厚的圆盘做闭运算**（把"厚度接近梁"的斑点挑出来）→ 全局二值化 → 按 run 连接成 glyph。
3. 判据：宽、平均厚度、glyph 中心线的**最小二乘斜率**。
4. 结构：在每个 glyph 的**竖直剖面**上取最显著的顶/底边线，检查直与斜率；厚结构（叠在一起的 2–3 条梁）
   会被拆成薄结构；再转成 elementary beams，合并/延伸到整条梁与梁钩。
5. 副产物：多小节休止条也被这一步认出来（"中间横线 + 两端竖衬线"）。

对我们启示：**"先抹掉符干"再找梁**是稳的（我们的谱线是已知行，抹线很容易；符干可以用"横向段太短"过滤掉）；
梁的厚度/斜率都要有判据，不能只看"有横线"。

### 1.3 SMuFL 的 Flags（符尾字形）

原文：<https://www.w3.org/2019/03/smufl13/tables/flags.html>（已读）

- 符尾是**独立字形**：`U+E240–U+E25F`，`flag8thUp/Down`、`flag16thUp/Down`、… 到 `flag1024th`；
  另有 `flag8thUpStraight` / `Short` 等风格变体（有连谱号/附点避让的变体）。
- 16 分及更短的符尾是**叠起来的**：`flag16thUp` + N 个 `flagInternalUp`，等距堆叠；附点音符上方有专门
  的短变体来避让附点。
- 这条对我们有两个直接用途：①符尾是"字形"，模板匹配/自举模板合理；②**数符尾 = 数字形/数堆叠**，不是
  "符干旁边有几条线"的模糊判断；③"上下 × 1–3 条"是有限类别，分类器可以做得小而准。

### 1.4 OpenCV 的形态学直线提取

原文：<https://docs.opencv.org/4.x/dd/dd7/tutorial_morph_lines_detection.html>（已读）

- 用**竖直结构元做开运算/腐蚀**提取竖线、**水平结构元**提取横线；教程的示例图就是乐谱，目标正是
  "把音符从谱线里分离出来"。
- 对我们：符干候选的**形态学版本**（比逐列扫描更抗噪），以及横梁的"水平结构元 + 闭运算"都有现成依据。
  但注意它只能提出"线"，不能区分"符干/小节线/加线"——那是结构判据（长度、位置、与符头的关系）的事。

### 1.5 旧项目的教训（本仓库 `legacy/geometry/staff/`）

- `stems.py`：逐列取最长暗行程（允许 ≤3 px 断裂），长度 2.0–5.5 格、宽度约 2 px 的列合并成一根符干，
  太长的丢掉（小节线/竖线误检）。—— 思路对，但当时**没有先按页估厚度**，也没和符头配对。
- `beams.py`：在相邻符干之间做"行覆盖率 > 阈值 → 分层"，给出每层的左右端点与 attach 关系；文档里特别
  写了：**每根符干的横梁条数 = 入射横梁段的条数，不是"两根符干之间的行数"**——否则前八后十六这种混合
  时值会被平均掉。这条经验必须继承。
- 失败根因（`legacy/README.md`）：候选生成（假符干、假休止）与预处理（抹线把穿线符号切坏）——所以这次
  要把**符干/横梁/符尾的候选生成质量**也过真图门，而不是只写判据。

### 1.6 其它（只搜到条目、未读全文）

- Fujinaga 1988《Optical music recognition using projections》提出用**投影**（行/列投影）分割符号；
  符干/系统检测都可以用投影峰值。检索条目：<https://scholar.google.cl/citations?view_op=view_citation&user=s9_GiYMAAAAJ&citation_for_view=s9_GiYMAAAAJ:qjMakFHDy7sC>
- 早期 OMR 系统设计文章《Issues in the design of an optical music recognition system》（1989）讨论了
  字符/结构两级识别：<https://quod.lib.umich.edu/i/icmc/bbp2372.1989.028/1/--issues-in-the-design-of-an-optical-music-recognition-system>
- （本仓库**禁止**引 Audiveris/homr/oemer 代码或依赖；这里只借鉴思路。）

## 2. 我们在真图上量到的数字（NIGHT DANCER 第 1 页，deg = 35.5，51 个音）

探针：`out/tmp/stem_flag_probe3.py`（列行程 + 符头配对 + 相邻符干分层 + 符干端右侧连通域）。

| 量 | 实测（NIGHT DANCER p1） | 含义 |
|---|---|---|
| 符干厚度 | 横向段长度众数 5 px = **0.141 deg**（也有 6 px=0.169） | 按页统计；判据带宽建议 0.10–0.25 格 |
| 符干长度 | p5 **3.41** / p50 **3.61** / p95 **4.11** deg | 约 3.5 个谱间距，和刻印惯例一致 |
| 符头↔符干附着 | naive 列行程法 **47/51 = 92%**（方向 up 25 / down 22） | 说明"列行程 + 配对"已经接近，但要修那 4 个（断/被梁盖住） |
| 真值期望符干数 | **51/51**（p1 所有音的 duration ≠ whole，都有符干） | 这是第一条可离线验收的门 |
| 横梁层厚 | p50 **0.23 deg**（约 8 px） | 闭运算圆盘直径应取这个量级 |
| 横梁组 | naive 只在 5 对相邻符干上分出 1 层（明显偏少） | 说明梁的候选生成比符干难：间距大（本页 6–10 格）、有斜度、有 2–3 层叠放 |
| 符尾候选块 | w p50 **0.79** / h p50 **0.93** deg；每根符干 0/1/2 个 = 27/18/2 | 窗口/判据还粗；真值里 eighth 及更短的音有 **40/51**，说明符尾/横梁必须认准 |

结论：**符干**用结构法已经能到 92%，是低风险项；**横梁**和**符尾**是主要工作量与风险所在。

## 3. 方案设计（按依赖顺序，全部 deg 化 + abstain）

沿用已经落地的写法：`locate/` 只出几何/字形候选，`score/staff/` 负责音高以外的语义与归属；判不准就
`unknown`/`None`，不猜；先写失败测试再实现。

### 3.1 `locate/staff/stems.py` —— 符干（结构法）

```python
@dataclass(frozen=True)
class Stem:
    x: float
    top: float          # 页面/裁片坐标，与 arr 同系
    bottom: float
    thickness: float    # deg
    slope: float
    head_y: float | None  # 与哪个符头配对（配不上 None）
    direction: str | None # "up" | "down"
def find_stems(arr, system, deg, heads: list[NoteHead]) -> list[Stem]
```

步骤：

1. **按页估厚度**：谱表带内、去掉五条谱线行后，统计横向段长度直方图，取 2–8 px 区间的众数（换算成 deg，
   记为 `stem_thickness_deg`）。按页估比写死稳（Audiveris 1.1）。
2. **候选**：逐列最长暗行程（允许 0.11 格以内的小断裂）；连续列（≤2 px 间距）分组成一根符干，**组宽 =
   厚度**；过滤：厚度 ∈ [0.08, 0.30] 格、长度 ∈ [1.2, 5.0] 格、斜率 ≤0.15（tan）。
3. **去大竖线**：长度接近谱表全高且贴小节框边界的，判为小节线（不与任何符头配对时丢弃）。
4. **与符头配对**：符干 x 与符头中心 x 差 ≤0.85 格；符干端点到符头中心 y 差 ≤0.7 格；取最近的符头；
   方向 = 自由端在符头上方 → "up"（符干朝上），否则 "down"。每根符干只配一个符头；配不上的符干保留
   `head_y=None`（可能是和弦的第二根/装饰音，交给上层 abstain）。
5. 输出按 x 排序。

### 3.2 `locate/staff/beams.py` —— 横梁（形态学 + 结构）

```python
@dataclass(frozen=True)
class Beam:
    x0: float; x1: float
    top: float; bottom: float
    layer: int            # 1 = 最靠近符干自由端的一层
    left_stem: int | None # 入射段：左端点接哪根符干（下标）
    right_stem: int | None
def find_beams(arr, system, deg, stems: list[Stem]) -> list[Beam]
```

步骤（照 Audiveris BEAMS 1.2 的简化版）：

1. 输入图 = 去谱线后的墨迹；**去符干**：任何"横向段长度 < 最大符干厚度"的竖线段丢掉（竖线被切碎）。
2. 3×3 中值 + 3×3 高斯；用**直径≈梁厚的圆盘**做闭运算挑出"厚度接近梁"的斑点；二值化。
3. 在**相邻两根已配对符干之间**（间距 0.8–12 格）做"行覆盖率 > 0.80"的分层；每层量：左右端点、斜率
   （顶边/底边最小二乘）、层厚（应在 1.5–3×符干厚度）。
4. 段的两端都要能接上符干（attach 容差 0.3 格），否则丢弃（谱线残留/装饰线）。
5. 输出层号与 attach；**横梁条数 = 一根符干上的入射段数**（继承 legacy 的教训，禁止"两根符干之间数行"）。

### 3.3 `locate/staff/flags.py` —— 符尾（模板匹配，只在无梁符干上）

```python
@dataclass(frozen=True)
class FlagMark:
    x: float; y: float
    count: int            # 1..3（8/16/32 分）
    score: float
    stem: int | None
def find_flags(arr, system, deg, stems: list[Stem], beams: list[Beam]) -> list[FlagMark]
```

原则：**符尾只在"没有任何横梁入射"的符干自由端找**（有梁就不数尾）。做法：

1. **自举模板**（推荐，先按本页）：同一页里 8 分/16 分音符的符尾形状一致，取自由端窗口里的墨迹块，
   按归一化画布聚类成 medoid（同 `legacy/geometry/staff/templates.py` 的思路，但不落盘、不依赖字体）。
2. **或解析模板**：按 SMuFL 的"钩形 + 堆叠"几何画弧钩（上/下 × 1–3 条）；但曲钩的解析形状比椭圆难，
   先用自举，解析模板作兜底。
3. 匹配窗口：符干自由端，右/左侧 0.2–1.8 格、上下 1.5 格（方向决定在上还是下）；NCC ≥0.70（沿用符头
   的阈值），多尺度 ±15%。
4. **数条数**：在窗口里按行投影数"钩"的峰（1 条/2 条/3 条，SMuFL 说明是等距堆叠），或用模板分别匹配
   `flag16thUp`/`flag32ndUp` 再拆；分不开时 `count=unknown` → 上层 abstain，**不猜**。
5. 与横梁互斥：符干已有梁 → 该符干不产出 FlagMark。

### 3.4 `score/staff/duration.py` —— 时值（策略层，最后做）

输入：符头（实心/空心）、符干（有无/方向）、横梁（入射段数）、符尾（条数）、附点（**还没做**，单独一步）。
输出：`duration ∈ {whole, half, quarter, eighth, 16th, 32nd}` + `dots` + 证据 + abstain 原因。

规则（按旧 `legacy/geometry/spec-staff.md` 的分组，但只信"结构"不信"位置"）：

- 空心 + 无符干 → whole；空心 + 符干 → half；
- 实心 + 符干 + 无梁无尾 → quarter；
- 实心 + 符干 + （梁条数 或 尾条数）= 1/2/3 → eighth / 16th / 32nd；
- 同一拍里多声部/多符头 → 本层不支持，整拍 abstain（旧层教训：复调会把符干检测搞错）；
- 拍号/小节 tick 只做否决（累加不等于拍号 → 该小节 unknown），**不用横向间距推时值**（三条铁律）。

附点（`. ` 在符头右侧、断音点在另一侧）是这套时值判据的前置，建议和符尾同一批做（同属"小字形模板"）。

## 4. 验收（必须先有离线门，再谈接线）

1. **符干门**：`len(stems)` == 真值里 duration≠whole 的音数（p1：51/51）；附着率 ≥0.95。真值来自
   `corpus/truth/*.gp5` 的 dump（不含 x，只能比"小节内数量/多重集"）。
2. **横梁/符尾门**：逐小节比较"时值多重集"（需要 3.4 与附点一起做完）；先阶段性地比较
   "每小节短于 8 分的音数"与"符尾+梁的计数"是否自洽（不要求一一对应，梁的归属是排版自由度）。
3. **时值门**：逐小节时值多重集与真值完全一致（无附点小节先过，再上附点）；目标先定"确定的小节 ≥5/7、
   确定小节逐拍一致"——和当年废弃几何读谱时的门一致，但这次**候选生成有真图门兜底**。
4. **反例集**：连音弧（穿过符干）、装饰音/倚音、双声部、tremolo 斜线梁、跨系统梁、休止符——每一类都要
   样本，不能只测正例。
5. 性能：`read_system` 现在约 2.3–2.5 s/系统（主要是符头模板扫描）；符干/梁是行程/形态学，增量应该很小；
   符尾模板只在无梁符干端扫，量也不大。

## 5. 风险与取舍

- **最大风险是横梁/符尾的候选生成**（不是分类）：梁的间距大、有斜度、多层叠放；符尾与附点、装饰音、
  休止符的窗口重叠。建议按 3.1→3.2→3.3→3.4 的顺序做，每一步都先出"候选数 vs 真值期望数"的离线数字。
- **不做**：双声部/复调、跨小节连梁、装饰音、"拍格切图"、"用间距推 tick"——遇到就 abstain，交模型和
  复读（沿用 spec §2.11 SP-07 的边界）。
- **不引**：Audiveris/homr/oemer、深度模型、外部字体（R-12/R-13 已定死）；GPU 只用于纯几何 CV 加速（spec §1.8）。
- 阈值（厚度/长度/覆盖率/厚度倍数）**按页统计或 deg 化**，新增常量登记 spec §5.2；不要重演"40 个
  绝对像素参数"的旧账。

## 6. 工作量估计

| 步骤 | 内容 | 估时 |
|---|---|---|
| A | `stems.py` + 单测 + 真图符干门 | 1 天 |
| B | `beams.py` + 单测 + 真图分层数字 | 1–2 天 |
| C | `flags.py`（自举模板 + 数钩）+ 附点检测（可同批）+ 真图字形样本 | 1–2 天 |
| D | `duration.py` + 逐小节时值门 + 与现有 `score/staff` 契约对齐 | 1 天 |
| E | 接线（可选）：几何时值作为 A1 的独立证据，报警不阻断 | 0.5–1 天 |

## 7. 来源

- Audiveris `STEM_SEEDS` step（已读）：<https://audiveris.github.io/audiveris/_pages/explanation/steps/stem_seeds/>
- Audiveris `BEAMS` step（已读）：<https://audiveris.github.io/audiveris/_pages/explanation/steps/beams/>
- Audiveris `HEADS` step（前次调研已读）：<https://audiveris.github.io/audiveris/_pages/explanation/steps/heads/>
- SMuFL Flags（已读）：<https://www.w3.org/2019/03/smufl13/tables/flags.html>
- OpenCV 形态学直线提取（已读）：<https://docs.opencv.org/4.x/dd/dd7/tutorial_morph_lines_detection.html>
- Fujinaga 1988 投影法（只搜到条目）：<https://scholar.google.cl/citations?view_op=view_citation&user=s9_GiYMAAAAJ&citation_for_view=s9_GiYMAAAAJ:qjMakFHDy7sC>
- 《Issues in the design of an optical music recognition system》1989（只搜到条目）：<https://quod.lib.umich.edu/i/icmc/bbp2372.1989.028/1/--issues-in-the-design-of-an-optical-music-recognition-system>
- 本仓库旧实现（读代码）：`legacy/geometry/staff/stems.py`、`legacy/geometry/staff/beams.py`、`legacy/README.md`
- 本仓库已有结论：`docs/template-matching.md`（"检测用解析模板 + 网格 + 形状校验；分类用自举 medoid"）
