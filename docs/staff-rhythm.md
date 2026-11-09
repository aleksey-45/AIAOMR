# 五线谱小节内节奏判定：NIGHT DANCER 第 1 页实测报告

> 状态：**里程碑 A/B 全部通过**（2026-10-23，NIGHT DANCER p1 系统 1-5）。
> 范围：单页、单曲、单排版（GP 导出图，deg = 35.5 px）；本层只做"独立对账证据"，不写 IR、不发报警、不改 CLI（SP-07/SP-12）。

## 1. 一句话方法

**几何定坐标、符号定类别、程序验拍和**：符头（已有）→ 符干 → 横梁 → 符尾 → 附点 → 休止字形，
全部只从图像几何判符号类别；时值只由"实心/空心 + 符干有无 + 入射横梁层数 + 符尾钩数 + 附点"查表，
最后把逐拍 tick 和与拍号比对——判不准就 abstain 并带原因，不补、不猜（SP-09/SP-10/SP-11）。

## 2. 代码分工

| 文件 | 职责 | 规格 |
|---|---|---|
| `src/aiaomr/score/locate/staff/stems.py` | 符干候选：按页厚度直方图 + 逐列最长行程 + 宽行剪裁 + 配符头 | R-15 |
| `src/aiaomr/score/locate/staff/beams.py` | 横梁段/层：去线去干 → 连通域 → 分层/合并 → 接符干；`incident_counts` 数入射 | R-16 |
| `src/aiaomr/score/locate/staff/flags.py` | 符尾钩数：只在无梁符干的自由端右侧窗口数行分组 | R-17 |
| `src/aiaomr/score/locate/staff/dots.py` | 符头/休止附点：锚点右侧墨点，最多两点 | R-18 |
| `src/aiaomr/score/locate/staff/rests.py` | 休止字形：去谱线 → 连通域/碎片合并 → 类别（bar/rect/squiggle/hook） | R-19 |
| `src/aiaomr/score/staff/duration.py` | 符号类别 → 时值名（纯映射表） | SP-09/10 |
| `src/aiaomr/score/staff/rhythm.py` | 音符级组装（`read_system_notes`）与整小节逐拍组装（`read_system_rhythm`）；`status` 与 `sumMatches` 分开 | SP-11 |
| `src/aiaomr/score/verify/invariants.py` | 抽出公开 `ticks_of_duration(duration, dots)`，`ticks_of` 改调它 | SP-11 |
| `tools/review/check_staff_rhythm.py` | 唯一的验收口径：逐盒表 + 全部门（语料测试直接 import 它） | SP-13 |
| `tests/corpus/test_staff_rhythm.py` | 真图门（A 段 fixtures、逐组件门、里程碑 A/B） | SP-13 |
| `tests/fixtures/staff/` | 真图裁片 + `manifest.json`（音高真值 + `truthRhythm` 逐拍真值 + 符尾/休止字形裁片） | SP-13 |

## 3. 逐盒结果

真值 = `corpus/truth/NIGHT DANCER.gp5` 经 `tools/dump.mjs` 现导；fixtures 是它的冻结副本（`manifest.json` 的 `truthRhythm`，横梁/符尾层数为人工读图标注）。
表里 `r` 后缀 = 休止；`quarter.r` = 附点四分休止。

| 盒 | 真值小节 | 真值拍序列 | 判出拍序列 | status | sumReason |
|---|---|---|---|---|---|
| 1 | 1,2,3,4,5 | —（多小节休止） | — | unknown | multi_rest |
| 2 | 6 | eighth. 16th eighth eighth eighthr eighth eighthr eighth | eighth. 16th eighth eighth eighthr eighth eighthr eighth | ok | complete |
| 3 | 7 | halfr eighthr eighth eighth eighth | halfr eighthr eighth eighth eighth | ok | complete |
| 4 | 8 | eighth. 16th eighth eighth eighthr eighth eighthr eighth | eighth. 16th eighth eighth eighthr eighth eighthr eighth | ok | complete |
| 5 | 9 | quarterr eighthr eighth quarter quarter | quarterr eighthr eighth quarter quarter | ok | complete |
| 6 | 10 | eighth. 16th eighth eighth eighthr eighth eighthr eighth | eighth. 16th eighth eighth eighthr eighth eighthr eighth | ok | complete |
| 7 | 11 | quarterr eighthr eighth quarter eighth eighth | quarterr eighthr eighth quarter eighth eighth | ok | complete |
| 8 | 12 | eighth. 16th eighth eighth eighthr eighth eighthr eighth | eighth. 16th eighth eighth eighthr eighth eighthr eighth | ok | complete |
| 9 | 13 | quarter quarter quarter quarter | quarter quarter quarter quarter | ok | complete |
| 10 | 14,15,16,17,18,19,20,21 | —（多小节休止） | — | unknown | multi_rest |
| 11 | 22 | eighth quarterr eighth quarter.r eighth | eighth quarterr eighth quarter.r eighth | ok | complete |
| 12 | 23 | halfr quarter quarter | halfr quarter quarter | ok | complete |
| 13 | 24 | eighth quarterr eighth quarter.r eighth | eighth quarterr eighth quarter.r eighth | ok | complete |
| 14 | 25 | halfr quarter quarter | halfr quarter quarter | ok | complete |
| 15 | 26 | eighth quarterr eighth quarter.r eighth | eighth quarterr eighth quarter.r eighth | ok | complete |

## 4. 汇总（分母固定，全部来自 SP-13）

**分部件真图门（Task 2-7）：**

| 部件 | 数字（分母） | 说明 |
|---|---|---|
| 符干 | **51/51** 音符配上符干；13/13 盒逐盒数量全对；多小节休止盒 0 符干 | 含 m6 型两个高音（符干 176-178 px ≈ 5.0 格） |
| 横梁 | **51/51** 入射层数与人工标注一致 | m6 型 = `[1,2,1,1,0,0]`（第二层是只接 16 分符干的 beam hook） |
| 符尾 | **51/51** 钩数一致（20 个 1、31 个 0）；有梁符干 0 符尾 | 20 个真图符尾窗 + 20 个反例 |
| 附点 | **51/51**（4 个附点八分 dots=1，47 个 0） | 断音点/左侧墨点不计 |
| 休止字形 | **22/22** 字形类别逐盒全对 + **2/2** 多小节休止条 | 钩 11、四分（含附点）8、半休止 3 |

**里程碑 A（音符时值，`evaluate_cases`）：**

| 门 | 数字 | 要求 |
|---|---|---|
| 音符时值正确率（分母 = 判出的音符） | **51/51 = 1.0000** | 判出的必须全对 |
| 音符覆盖率（分母 = 51 个真值音符） | **51/51 = 1.0000** | ≥ 0.90 |
| 逐盒全对（分母 13） | **13/13** | ≥ 10 |
| 多小节休止盒干净（分母 2） | **2/2** | = 2 |
| 多检音符的盒 | **0** | = 0 |

**里程碑 B（整小节逐拍，`evaluate_cases_full`）：**

| 门 | 数字 | 要求 |
|---|---|---|
| 逐拍正确率（分母 = 判出的拍） | **73/73 = 1.0000** | 判出的必须全对 |
| 逐拍覆盖率（分母 = 73 真值拍） | **73/73 = 1.0000** | ≥ 0.90 |
| 拍数不符的盒 | **0/13** | = 0 |
| `sumMatches` 的盒 | **13/13** | = 13 |
| `status=ok` 且完整且逐拍全对的盒 | **13/13** | ≥ 10 |
| `status=ok` 且完整但判错的盒 | **0/13** | = 0 |
| `underfilled` 的盒 | **0/13** | = 0（本页无弱起/漏读） |
| abstain 却缺原因的盒 | **0/13** | = 0 |
| 多小节休止盒干净（分母 2） | **2/2** | = 2 |
| 多检音符的盒 | **0** | = 0 |

abstain 总数 **0**：本页 51 个音全部有确定时值。

## 5. 耗时（本机实测，单次）

| 阶段 | 5 个系统合计 |
|---|---|
| 符头模板扫描（已有层，本计划复用） | 14.3 s |
| 符干 | 0.25 s |
| 横梁 | 2.3 s |
| 符尾 | 0.01 s |
| 附点 | 0.07 s |
| 休止字形 | 3.69 s |
| `read_system_rhythm` 整条（含上面的 CV） | 20.7 s |
| `tools/review/check_staff_rhythm.py` 整次（含读图/表格/JSON） | 22.0 s |

耗时大头是 R-12 符头模板扫描（已有层），本计划新增的几何/字形步骤合计约 6.3 s / 5 系统。

## 6. 复现

```bash
# 全量测试（含所有真图门）
.venv/Scripts/python.exe -m pytest -q

# 只看节奏真图门（约 2 分钟：每组件门都会重跑一遍 CV）
.venv/Scripts/python.exe -m pytest tests/corpus/test_staff_rhythm.py -v

# 验收工具（人读表 + 汇总；--json 写完整报告）
.venv/Scripts/python.exe tools/review/check_staff_rhythm.py
.venv/Scripts/python.exe tools/review/check_staff_rhythm.py --json out/review/check_staff_rhythm.json

# 真值与 fixtures 的现导交叉复核
AIAOMR_STAFF_TRUTH=out/tmp/nd_truth.json .venv/Scripts/python.exe -m pytest \
  tests/corpus/test_staff_rhythm.py::test_manifest_rhythm_matches_truth_export -v
```

## 7. 与主流方案的关系

- **Audiveris（规则/结构法，开源最强基线之一）**：本计划照它的思路做——符干厚度按页统计、横梁 = 填充平行四边形 + 形态学候选 + 结构线、STEM_SEEDS→STEMS 的"种子再拼完整"思路。差异：我们第一版就用 heads 直接拼完整符干、没有独立种子步；横梁不做闭运算（见 §8）。
- **oemer（分割 + 规则）**：它明确说 "beams/flags 在 rhythm extraction 里是同一个层级信号"、dots 单独先扫；本计划的 `note_duration` 把横梁层数与符尾钩数相加，并有"先抹已检出符号再找点"的做法，和它一致。
- **SMT / SMT++ / homr（端到端 transformer）**：不采用——仓库红线禁深度模型/AGPL/新依赖，且端到端黑箱没有可信 abstain 与证据链（GPU 只用于既有纯几何 CV 加速，spec §1.8）。只作趋势核对。
- **不采用的具体做法**：oemer 的 Beat Adjustment 会给小节补休止配平（与"禁止程序补写休止"红线冲突）；本计划遇到拍和不符只记 `sumMatches=false / underfilled`，不补、不判错。
- **定位**：本层是"独立对账证据"（几何时值 vs 模型/TAB 读数），不是主读路径；是否接线由后续计划决定。

## 8. 与计划的差异（全部是实测订正，已记入 SDD ledger）

1. **标注表笔误**：m22/m24/m26 的 `flags` 应为 `[1,1,1]`（计划写 `[1,0,1]`，与"三个独立八分各一尾"及总数 20 矛盾）；m9 的 `beams/flags` 应为 `[0,0,0]/[1,0,0]`（计划只写了一个值）。
2. **梁厚比**：计划沿用研究笔记的"梁厚 = 符干厚 × 1.6"；本页实测两种梁厚 ≈2.4× 与 3.8×（MuseScore 梁厚 0.5 格、符干厚 0.14 格），已改为 `(2.0, 4.5)`、期望 3.5。
3. **不做闭运算**：计划要求"梁厚圆盘闭运算"；本页梁厚 0.5 格、叠层间隙 0.25 格，3×3 闭运算就会把两层粘成一块，层数直接判错。改为只平滑，被谱线切断的上下两半用"每列中心高度差 ≤一个期望梁厚"合并。
4. **休止字形分母**：计划 fixture 表把 squiggle 记成 5，但它自己的逐盒门要求 m22/24/26 各 2（四分 + 附点四分休止）；真值是 8（quarter 5 + dotted quarter 3）。
5. **调号/拍号不是休止**：fixtures 原 `headerX1` 只覆盖谱号，调号（和首系统拍号）落在检测区里会被认成四分休止；已把 `headerX1` 修到调号右侧。
6. **休止条与半休止的尺寸**：多小节休止条（含两端竖衬线）实测 627×69 px ≈ 0.55 盒宽、1.94 格高；半休止 41×19 px。计划的 0.60 盒宽 / 0.6 格高 / 0.45 格高都会把它们滤掉，已按实测改并登记 §5.2。
7. **符干长度上限**：真图两个最高音符干 176-178 px ≈ 5.0 格，5.0 的旧上限被抗锯齿顶出去；检测带上限改 5.5 格（检测参数，验收门未动）。
8. **叠层双梁的合并**（review 后修复）：第一版合并判据只看"x 重叠 + 每列中心高度差 ≤期望梁厚"，真实叠放的 2 层梁（中心距 ≈ 一个梁厚）会被先粘成一块、再因厚度超带整段丢掉；现在合并前要求"拼起来剪切投影只有一层"，紧贴无白缝的叠层按厚度带 1.30–3.20 倍均分。门未动，新增合成双梁测试（贴住/隔 1 行两种）。
9. **休止 `unknown` 与上下文排除**（review 后修复）：第一版把认不准的候选直接丢掉，SP-11 的 `rest_unknown` 不可达；现在"像休止但认不准"必须交 `unknown`，只把明显不是休止的块丢掉，并新增"贴梁的短矩形片不是半休止""跨出五线的连音弧不是休止""矩形只认中线/第 4 线"三条上下文判据。
10. **附点只调一次**（review 后修复）：原来 `read_system_notes` 与 `read_system_rhythm` 各调一次 `find_dots`，同一个点可能被不同锚点归属；现在整条节奏只调一次、按 `anchor=="head"/"rest"` 拆开。`dot_unknown` 常量删除（附点要么配上唯一最近锚点、要么丢掉，不产生不确定状态）。
11. **常数纪律**（review 后修复）：`_LINE_ROW_COVERAGE`/`_BARLINE_LENGTH_RATIO`/`_BARLINE_EDGE_DEG`、`_THICKNESS_HIST_PAD_DEG`/`_STEM_TAB_PAD_DEG`、`_FLAG_STEM_MARGIN_DEG`、`_BEAM_MERGE_OVERLAP`/`_BEAM_LAYER_SPLIT_RATIO`、`_REST_HOOK_ROW_GAP_PX`/`_REST_LINE_ROW_PAD_PX` 等原先的表外魔数全部命名、登记 §5.2 并锁值；R-18 的锚点措辞改为"外接框右边缘"。

## 9. 已知缺口（不能外推的部分）

- **单页/单曲/单字体/单分辨率**：所有规则阈值都在 NIGHT DANCER p1（deg=35.5）上标定；换字体、换分辨率、扫描/手机照片必须重新扩样本与复测。规则式符尾/休止分类跨字体不稳（主流用训练分类器正说明这点）。
- **符尾窗口只取自由端右侧**：真图 40 个窗口都是右侧有符尾；若换字体出现左向符尾会漏（R-17 的"右/左侧"按本页实测收窄成右侧）。
- **`Stem.top/bottom` 是剪裁前的可见行程**：长度/斜率过滤用剪裁后的值；下游按"墨迹连到哪"用它接梁/开符尾窗口，报告与接口语义要一起看。
- **没有真图样本的符号**：2/3 钩符尾、全休止（rect_hangs）、十六/三十二分休止、整小节单休止；这些路径只有合成图单测覆盖。本页没有 2/3 钩符尾，16/32 分只经由横梁层数覆盖。
- **和弦/共享符干（2026-10 已支持）**：`Stem` 改为 `head_indices`（一干多头，`head_index` 保留为向后兼容属性），同一根干覆盖的每个符头都取同一 stem_index 的横梁/符尾证据；多头干的符尾窗口裁剪到"自由端 → 最近自带头"再数钩。gallery 实测：`stem_missing` abstain 小节 20→0、S10 和弦 0/6→5/6、判出时值音符 529→646、整小节全对 46→68/88。**仍不支持**：双声部/多声部按声部分组（同拍两套独立符干/符尾的声部结构），本页语料没有样本。
- **三连音等 tuplets**：本页没有。**拍和相等不能证明没有 tuplet**（三连音可能凑出相同总 tick），`sumMatches` 只能否决、不能证明。
- **弱起/不完整小节/跨系统切分**：本层只记 `sumMatches=false / underfilled`，不判错、不补；当前四首语料实测 0 例。将来语料出现弱起时，真值加载（`load_truth` 要求每小节和==拍号）、A1 口径、GP5 writer 都要先改。
- **装饰音/倚音/tremolo/反复/跳房子/跨行连音**：本层不读；遇到时可能落 partial/unknown 或拍和不符，但不保证全被拍和抓到。
- **TAB 带裁剪逻辑没在真系统裁片上验证**：fixtures 只有五线谱带（`tabY0=0`、无 `tabLines`），Task 2/7 的"按 `tabY0` 裁剪"没有真图门；接线到真实系统裁片前必须补一条"含 TAB 带的系统裁片"集成测试。
- **`filled`（实心/空心）只有本页全实心**：空心音符（whole/half）路径只有合成图与真值交叉测试覆盖，没有真图空心符头门。
- **叠层双梁的两条路径都只有合成图覆盖**：本页的叠层梁在二值化后是分离连通域，合并/厚度拆分两条路径都靠合成测试（gap 0/1 行）；"紧贴无白缝"与"单层厚梁"在图像上本质同形，靠 1.30–3.20 倍的标定倍数带区分，换字体/换分辨率要复测。
- **休止 `unknown` 依赖上下文**：`rect`/`unknown` 的排除需要上层传 `stems`/`beams`（`find_rests(..., stems=, beams=)`）；不传时贴梁的短矩形片仍可能被认成半休止（测试里有对照）。`rect_hangs`（全休止）按"上沿贴第 4 线"判，换页若排版不同要重标。
- **多小节休止只用 `bar` 字形证据**：不用 fixtures 的 `multi_rest` 元数据（节奏层拿不到）；本页 2 个多小节盒都画了条。若某页多小节休止没画条，会落 `no_symbols` 而不是 `multi_rest`。
- **`evaluate_cases_full` 比计划多两项报告门**（`beatCoverage`、`extraNotes`），corpus 里程碑 B 仍只断言计划的 8 项。
- **fixtures 的构造方式**：符尾/休止裁片的位置由检测结果裁出、标签来自真值/人工读图；候选生成由 corpus 真图门独立覆盖（按检测位置重跑），但单测只覆盖"窗口内分类"，换字体时缺"候选生成"级的跨字体门。
- **未接线**：不写 IR、不发报警、不改 CLI/events；`MeasureNoteSet`/`MeasureRhythm` 是本地 dataclass（SP-12）。是否作为 A1 的独立否决证据、是否覆盖模型读数，由后续计划决定。
