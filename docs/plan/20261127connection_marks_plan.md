# 连线/奏法记号盘点与 slide 实现方案（2026-11-27）

范围：M3 measure 收尾最后一块——TAB 与五线谱上的“连线类”记号：延音线（tie）、连音/圆滑线（slur）、
击勾弦（hammer-on/pull-off）、滑音（slide）。bend/vibrato/let ring/palm mute 等暂列但不实现。
本文只做分析与方案；实现按 §8 分步落地。单位沿用 `deg`（弦距/谱线间距）。

## 1 语料盘点（assessment 真值 GP5 实测）

用 PyGuitarPro 解析 `assessment/**/truth/*.gp5` 的 `NoteEffect`：

| 记号 | GP5 表示 | 语料现状 | 当前状态 |
|---|---|---|---|
| tie 延音线 | `NoteType.tie`；truth 里导出为 `tie_in`/`tie_out` | kletka 1、night_dancer 6、staff_gallery 9、hanabi 56（共 72） | TAB 括号 `(n)` 已识别为 `tied`；五线谱弧、跨小节链、review 弧都没有 |
| slide 滑音 | `note.effect.slides: list[SlideType]`（GP5 6 种） | **old_man_and_sea m32 唯一 2 条**：string3 fret12 同时 `intoFromBelow` + `outDownwards` | 完全未识别（TAB 扫描只把斜线当噪声剔掉） |
| hammer-on/pull-off | `note.effect.hammer`（目标音上置位）+ 连音弧 | 0 | 未识别 |
| slur 圆滑线 | GP5 无独立字段（legato 用 hammer 表达，其余是排版弧） | 0（以 hammer 计） | 未识别；只能记录/归入 hammer 或 review |
| bend/release、vibrato、let ring、palm mute、harmonic、grace、trill、tremolo、staccato、dead/ghost | 各自 `NoteEffect` 字段 | 0 | 不做；检测到也不写，避免编造 |

结论：**唯一有真值、可以立即做硬门的是 slide（old_man 1 小节 2 条）**；tie 的 TAB 侧已有一半，
五线谱弧（尤其是 V 视频帧）和跨小节链是缺口；hammer/slur 及其它技巧在语料里没有样本，先只设计接口。

## 2 视觉证据

1. **slide（old_man m32，cell 11 TAB 裁片 `build/tmp/oldman_slide/dump/skeleton/measure_11.tab.png`）**：
   第 3 弦 `12` 左侧一条 `/`（左下→右上），右侧同弦 `8` 后面一条 `\`（左上→右下）。
   与 truth 的 `intoFromBelow` + `outDownwards` 完全对应。
   对该裁片跑 HoughLinesP（deg≈28.4px）原型：在 x≈125 检出 0.70deg / 53°/up，x≈419 检出
   0.82deg / 43°/down；另在 x≈284 检出一条 35° 线段，落在一个数字块内部（自重叠 >50%），
   按规则剔除——验证了“先数字块、再斜线、再几何关联”的可行性。
2. **tie（gallery page2 bar55）**：TAB `(7)` 括号音 + 五线谱弧同时存在；现有 `tied` 只覆盖括号，
   弧没有画。
3. **tie（hanabi 视频帧 bar17，cell 2）**：五线谱两个音之间有一条弧，TAB 只印 `2`、`4`，**没有括号**。
   说明 V 类的 tie 必须从五线谱弧/跨列同弦延续来，TAB 括号不可依赖。

## 3 slide 语义：side × direction → GP5 SlideType

TAB 斜线相对数字块的位置与方向（从左向右看，y 变小 = up）：

| 相对数字 | 斜线方向 | 含义 | GP5 `SlideType` |
|---|---|---|---|
| 左 | up `/` | 从下方滑入本音 | `intoFromBelow` |
| 左 | down `\` | 从上方滑入本音 | `intoFromAbove` |
| 右 | up `/` | 从本音向上滑出 | `outUpwards` |
| 右 | down `\` | 从本音向下滑出 | `outDownwards` |
| 两数字之间 + 字母 `s`/`sl.` | — | 移滑/连滑 | `shiftSlideTo` / `legatoSlideTo`（需要字母识别；语料 0，先弃权/记录） |

同一个音可同时有 slide-in 与 slide-out（old_man m32 即如此）。注意方向是“斜线自身的朝向”，
不是“相对弦线的高音方向”；弦线本身（近水平）和数字笔画（自重叠）必须在候选阶段排除。

## 4 数据模型与 schema

### 4.1 TAB（本阶段）

`include/aiaomr/measure/api.hpp: TabNote` 增加两个可选枚举（建议字符串化，便于 JSON）：

```cpp
enum class SlideKind { kIntoFromAbove, kIntoFromBelow, kOutUpwards, kOutDownwards,
                       kShiftSlideTo, kLegatoSlideTo };
struct TabNote {
    int string; int fret; bool tied; bool mute;
    std::optional<SlideKind> slide_in;   // 本音之前
    std::optional<SlideKind> slide_out;  // 本音之后
};
```

- `measure.json` 的 note 增加 `slide_in`/`slide_out`（无则省略，schema_version +1）；
- 证据新增 `kind=tab_slide`，box 用斜线外接框，label 形如 `slide intoFromBelow G:12`；
  原有 `tab_digit/tab_tie` 不变；
- 不把 slide 当成新的“列”，列顺序与音高计数不变。

### 4.2 五线谱（tie/slur 弧，第二阶段）

`StaffSymbols` 增加 `connectors`（schema v4）：

```cpp
struct ConnectorMark {
    std::string kind;      // tie / slur
    int from_head{-1};     // noteheads 下标
    int to_head{-1};       // -1 表示跨小节/跨行，用 edge 标记
    bool from_right_edge{false};
    std::vector<common::PointF> ink;   // 检测到的弧墨迹（review 直接染色）
    common::Rect box;
};
```

- 本格内相邻两符头：`from_head/to_head` 直接引用；
- 跨小节 tie：弧在格右边被裁断，第二个端点落在下一格；第二阶段先只记录 `to_head=-1` +
  `right_edge=true`，measure 装配时用“同弦/同音高 + 相邻列”链接。

## 5 TAB slide 检测算法（建议直接照 archive v0 `score/locate/tab/slides.py` 重写为 C++）

在“数字块已确定”之后跑，纯几何、无模型：

1. 取 TAB 带二值 ink（`tab_box` 内、弦线区域内），对整带做 `HoughLinesP`；
2. 线段 gates（单位 deg，全部进 config 注册表）：
   - 角度 20°–75°（太小=弦线/梁，太大=小节线/符干）；
   - 长度 ≥0.50deg，断线最大间隙 0.20deg；
   - 线段与任一数字块的重叠面积 / 线段外接框面积 > 0.50 → 数字笔画，剔除；
3. 关联：线段中心与某数字块中心的 |dy| ≤1.5deg，水平间隙 ≤1.20deg；取最近块；
4. 同块同侧保留最长一条（Hough 会把粗线拆成多条）；
5. side+direction 按 §3 映射成 `slide_in`/`slide_out`；落在块左侧且另一块也在 1.2deg 内的
   “两数字之间”的斜线，若两端都贴块且无字母证据，先标 `tab_slide` 证据但**不猜** shift/legato；
6. 失败/歧义：不写 slide，保留 evidence + `abstain` 原因码（例如 `slide_ambiguous`）。

C++ 落点：`src/measure/tab/tab_digits.cpp` 现在用 `slide_height_ratio/slide_width_ratio`
把斜线从候选里删掉；改为在数字块 merge 之后单独跑 `detect_slides(ink, blocks, options)`，
放在新文件 `src/measure/tab/tab_slides.{hpp,cpp}`，输入 `DigitBlock` 列表（含 string 行），
输出按 block 排序的 `SlideMark`，再回填到 `TabNote`。这样不破坏现有数字扫描的稳定性。

## 6 五线谱 tie/slur 弧检测（第二阶段）

目标样本：gallery bar53–59（9 ties，括号+弧都有）、hanabi 17–31/45–66（56 ties，TAB 无括号）。

1. 取 staff 带 ink，去纯谱线像素（复用 `pure_staff_line_mask`）；
2. 只在“相邻两个 notehead 的 x 区间 + 上下 3deg”内找连通块；弧是“细（1–3px）、长（≥2deg）、
   弯”的墨迹：宽度/高度比 >1.5 或轮廓 `approxPolyDP` 后近似为弧、厚度中位 ≤0.2deg；
3. 端点约束：两端各距某 notehead 的 stem/头中心 ≤0.5deg；弧整体在两头之上或之下；
4. 分类：两端同音高（|cy 差| ≤0.15deg）→ tie；不同音高 → slur（只记录，不写 GP5）；
5. review：`kind=tie`/`kind=slur` 直接用检测 ink 染色（tie 青色 2px、slur 蓝色 2px），
   不再画“bbox 中心贯穿直线”（当前 `review_draw.cpp` 的 tie 画法是 bbox 直线，第二阶段的弧
   会替换它）；
6. 跨小节：格右边缘被切断的弧记录 `right_edge`，measure 装配阶段按“同 string、同 fret、
   相邻列”链接成 tie_in/tie_out；TAB 括号仍作为 tie 的强证据，两者冲突时以括号为准并 warning。

## 7 Truth、指标与验收

**2026-11-27 已完成 truth 侧（检测未接入）**：`measure_truth.py` 已把 GP5 `NoteEffect.slides` /
`hammer` 写进 truth（old_man m32 两条 slide：`intoFromBelow` + `outDownwards`，hammer=0），
`expected/measure.json` 升级 schema_version=2 并在 4 个有 expected 的单元重新冻结；
`make_expected.py --check` 全绿、pytest 通过。下一节指标等检测接入后启用。

1. `python/aiaomr_assess/measure_truth.py`：解析 `note.effect.slides`，按 enum 名写
   `slide_in`/`slide_out`（含 `intoFromBelow` 等；同一 note 可两个都有）；`hammer` 写
   `hammer=true`（当前 0 条）；同步更新 `expected/measure.json` 及其校验（schema +1）。
2. 新指标（`measure.py`/`report.py`）：
   - `tab_slide_notes`（硬门）：expected/actual 的 `(cell,string,fret,slide_in,slide_out)`
     多重集 P/R/F1。语料只有 old_man 2 条 → **old_man 2/2 硬门**；其他单元 expected 为空，
     因此天然要求“0 误报”（fabrication 口径并入该指标）；
   - `tab_tie_notes` 保持记录（V 不印括号），五线谱 tie 弧稳定后再加
     `staff_tie_arcs`（先 record，gallery 稳定后硬门）。
3. 单测：
   - truth loader：GP5 slides → `slide_in/out`（old_man m32 断言两个都有、方向正确）；
   - 检测器：old_man cell 11 真图裁片断言 2 条、块/侧/方向正确；数字笔画内部斜线被自重叠
     闸剔除；远离数字的斜线不关联；两数字间无字母 → 不猜 slide；
   - 证据/review：`tab_slide` 染色位置、label 文案；
   - 回归：fixture 1246/25、gallery staff truth、全量 assessment 8/8。

## 8 实施顺序

**2026-11-27 状态：§8.1（TAB slide）已实现并通过验收。**
- C++：`src/measure/tab/tab_slides.*`（Hough 斜线 + 数字块关联）、`TabNote.slide_in/out`、
  `tab_slide` evidence（含 `points`）、measure.json schema 2、`tab_slide_*` config、10 个单测。
- assessment：`tab_slide_notes` 指标 + 报告列；路由修复后 staff_truth 单元（kletka/night_dancer/
  old_man/hanabi）复用同一次 dump 同时跑 measure 门。验收：old_man 2/2 pass、kletka/night_dancer
  0/0 pass、hanabi 1 条真实斜线 record（V truth 无滑音数据），全量 assessment 8/8。
- review：measure 阶段 `tab_slide` 画橙色 #FFB300 2px 折线（`slide` item）。
- 相对 archive v0 的三处实现收敛（均非针对单曲）：Hough `minLineLength=0.30×弦距`（长度≥0.5
  闸在 filter 独立判）；线段 bbox 与数字块水平投影必须**不相交**（剔除数字笔画弧线）；
  斜线两侧 dy 闸内都有数字块时判 shift/legato 候选、无字母证据不输出。
- 接受的口径：整页检测、按 truth_scope 评分（old_man 整页 5 条真实斜线 = scope 内 2 + scope 外 3）；
  V 的 slide 检测保留但只记录（画面有真实斜线、GP truth 缺该数据）。

**2026-11-27 状态：§8.2（五线谱 tie/slur 弧）已实现并通过记录验收。**
- C++：`src/measure/staff/connector_scan.*`（去谱线/符干/梁/尾后找细弧 → 端点关联相邻符头 →
  同音高 tie / 不同音高 slur）；`StaffSymbols.connectors`、`StaffSymbolOptions::Connectors`
  10 个阈值、`staff.json` schema 4（cell `connectors` + summary 计数）、6 个单测。
- 检测验收：gallery intra tie **8/8 完全命中**（bar53:1、56:2、57:2、58:1、59:2）；跨小节
  bar54→55 的弧 v1 不输出；gallery staff 计数不变（648/24/599/255/42/62）。V/hanabi 检出 39 条
  tie（V staff truth 无 tie 数据，仅记录）。
- assessment：`staff_tie_arcs` **record-only**（expected 由 truth `tieOrigin`/`tieFromPrevious`
  推 intra-bar；actual=dump `connectors` kind=tie），gallery 8/8 record pass，报告 staff 表新增
  `tie_arcs act/exp record` 列。
- review：`staff_tie` 青 `#00BCD4` / `staff_slur` 蓝 `#3D5AFE` 2px 折线，gallery review JSON
  8 条与 dump 一致（page_002:5 + page_003:3）。
- 实现收敛：`edge_tol_deg=0.8`（gallery 弧端离符头框 0.7–0.78deg）；厚度用逐列墨迹中位
  （抗符头粘连）；v1 只输出两端都关联本格符头的弧，每符头对最多一条。
- 未做（2026-11-27 当时）：跨小节弧连接（12-05 已接入，见下）；slur 真实数据（GP truth 无 slur 字段，
  detector 现已能检出谱表下方低音 slur，只记录不写 GP5）；hammer/pull。writers 目前只用本格内两端有
  符头的 tie 弧，跨小节弧（另一端 -1）留到 M4 的跨小节链。

**2026-12-05 状态：staff 侧滑线、跨小节 tie/slur、低音 slur 已实现，指标改为只测 staff。**
- C++：`src/measure/staff/marks/slide_scan.*`（去谱线/符干/梁/尾 → 连通域直线拟合 → 贴符头才输出，
  阈值进 `StaffSymbolOptions::Slides`）；`StaffSymbols.slides`、`staff.json` schema 5 计数；
  滑线墨迹先检并从连音弧输入里抹掉，避免与 slur 粘连。
- 跨小节：`src/measure/staff/cross_measure.cpp` 把同系统相邻两格 staff 图拼接补跑 connector scan，
  只保留真正跨边界、两端分属两格的弧，挂到**右格**（`tie_in` 所在小节，另一端 head=-1）。
  相邻判据按 deg（gap ≤ max(2px, 1.2deg)），因为 skeleton 的 measure box 之间有栏距；
  实测 gallery bar54→55 检出（挂 cell55），night_dancer truth 6 条跨 bar tie 检出 5 条
  （cell 9/35/72/78/80，cell 74 漏），da_shi/stay_with_me/yuai 也有跨格弧检出。
- slur：connector scan 放宽谱表下方 ROI（5deg）与端点 y 容差（3deg），并加
  `height*1.2 <= width` 的横扁闸；da_shi M63/M71/M172 三条低音 slur 检出（V 无 slur truth，记录）。
- 指标：`staff_tie_arcs` 的 actual 只数**本格内**弧（跨小节弧不混入），truth 无 tie 标注的单元记
  pending 而不是 fail；新增 `staff.gp5_marks`（record-only，actual 只取 staff 检测结果，不从 TAB 借数）；
  V 的 slide 差异只记录。实测：gallery tie 8/8；old_man staff slide 检出 7 条（truth 只标 m32 的 2 条，
  gp5_marks 记 1/2）；hanabi tie 53/56（三个 cell 漏 1）、slide 1 条（V truth 无此数据，记录）。
- 测试：`test_slide_scan`（4 例：贴头检出/远离不检/角度闸/实心块剔除）、
  `test_cross_measure`（跨格挂右格 + 坐标换算；不同系统不拼接）。
- 明确不做：TAB tied/slide 不再回填 staff 占位几何（会把"staff 漏检"测成"通过"）；跨小节弧的
  逐格归属差保留在记录项。 

原计划（保留）：1. **TAB slide（本轮最后一步的最小闭环）**
   - config：新增 `tab_slide` 阈值组（angle/length/gap/overlap），旧的 `slide_height_ratio/
     slide_width_ratio` 保留到 detector 切换后再删；
   - 新 `tab_slides.{hpp,cpp}` + `TabNote.slide_in/out` + `tab_slide` evidence + dump schema；
   - truth/metric/report + old_man 硬门 + 其它单元 0 误报；
   - review 染色 + 单测 + 全量回归。
2. **五线谱 tie 弧**：`staff_symbols` connector 检测 → review 弧染色 → gallery 9 ties 记录 →
   稳定后接跨小节链与 hanabi 56 ties。
3. **hammer/pull 与其它技巧**：语料无样本，先只做“检测接口 + 弃权 + review 记录”，
   不写 GP5；等语料扩充（带 H/P、bend 等）后再开门。

风险：
- slide 斜线与数字笔画/弦线同形，必须靠自重叠和角度双闸；old_man 只有 2 条，指标稀疏，
  主要靠“其它单元 0 误报”兜底；
- V 帧符线/弧非常淡（hanabi tie 弧 1–2px），tie 弧检测参数需要按 deg 归一化并允许断线；
- GP5 的 shift/legato slide 需要字母 `s`/`sl.` 证据，TAB 斜线几何无法区分，先不写避免编造；
- 五线谱 slur 与 tie 除了音高没有可靠区分特征，V 转谱可能存在 truth 与画面不一致
  （hanabi m17 画面弧像 slur、GP5 truth 却记 tie），tie 链以 TAB 同弦/同音高 + 括号优先，
  冲突记 warning 不阻断。
