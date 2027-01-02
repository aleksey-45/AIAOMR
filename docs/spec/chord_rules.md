# 和弦识别与判定规则

> 状态：已按本规则实现（2026-12-25）。实现落点与验证结果见 §5/§6；仍留的残项见 §6 末。
> 原则：**独立符头用一套门；和弦成员只在“因邻头遮挡/错位造成的证据损失”上另算，不全局放宽。**

## 1. 术语

- **独立符头**：一个时间位置上、不属于任何其它符头的单音头（含单音和弦、旋律音）。
- **和弦**：同一 onset、共享一组时值的一列音头。物理上通常共享一根符干，或同一 onset 的两个声部各自有 stem。
- **紧邻和弦**：和弦成员在相邻谱线/间上（二度、三度等），邻头框互相贴近或重叠。
- **错位和弦**：相邻音级（尤其二度）为了不重叠，音头被横向错开，分布在符干两侧（示例 M21：x=214/251，stem≈231.5）。
- **和弦成员候选**：已经过首轮符头候选/复核，但被白环/侧白门拒掉、且被已接受邻头包围的候选。
- **同 x 双声部**：同一 x 上两根不同方向/不同 beam 的 stem，各自独立（示例 M31/M32 类，**不得合并成一个和弦**）。

## 2. 证据与优先级

1. **单头墨迹证据**：raw NCC、masked NCC、interior ink、实心/空心形状、ring white。
2. **和弦几何证据**：与已接受符头的谱线步进关系、bbox 重叠/错位、是否被上下邻头夹住、是否在同一个 stem/beam 组。
3. **节奏证据**：stem 方向、beam 层数、dot 列、同一 onset。
4. **反证**：梁端/粗黑带、arpeggio 波浪线、临时记号/降号、休止符、符尾、跨声部同 x 音符。

判定顺序必须是：**先单个候选证据 → 再和弦上下文 → 再 stem/dot/rhythm**，不能只凭“旁边有音符”就收头。

## 3. 独立符头门（现有基线，保持不变）

- 实心 family raw ≥ 0.72；或 `solid_interior` 扩展：raw ≥ 0.58 且 interior ink ≥ 0.85。
- 空心 family raw ≥ 0.55。
- 形状 / 实心度 / 空心洞等门不变。
- 外圈白环：raw 路径 ≥ 0.55；extended 路径 ≥ 0.30；实心 extended 还要求左右一侧白（≥0.70，挡梁端/黑块）。
- 白环排除谱线行和已接受临时记号；去重、候选排序、候选不新增。

以上门值不在和弦规则中改。

## 4. 目标和弦规则

### 4.1 何时认定为“疑似和弦成员”

需同时满足：

1. 候选已产生，且不是 hollow/实心之外的新族；其**masked 证据**已过原有下限：
   - solid：masked raw ≥ 0.58、interior ≥ 0.85、shape ok；
   - hollow：family raw ≥ 0.55、覆盖/洞/形状门通过且 ring（邻头豁免后）≥ 0.30。
2. **邻头夹持/错位证据**：
   - 候选被至少两个已接受符头**上下夹住**（如 M21 `(217,217)` 夹在 `(214,251)` 与 `(251,204)` 之间；M14 同类）；或
   - 候选与已接受头在同一和弦布局中：y 位于相邻音级、bbox 重叠或错位不超过一个符头宽、围绕同一 stem/onset。
3. 单个候选反证不成立：不能是梁端宽块、arpeggio、临时记号/降号、rest、flag 的一部分。

### 4.2 和弦成员的准入

对满足 4.1 的候选：

- 继续要求原有 `masked raw ≥ 0.58`、`interior ≥ 0.85`、shape、`ring（排除 accepted solid+hollow 邻头后）≥ 0.30`。
- **只对侧白门放松**：若候选两侧白度主要被已接受和弦邻头/共享符干占用，侧白门（`max(left,right) ≥ 0.70`）不再作为拒绝依据；或改为只统计“未被邻头占用的外侧”。
- 不降低 `.72` raw 门；不全局降低 ring；不把独立符头旁的单块墨直接当和弦成员。
- 邻头豁免是**迭代的**：先接受外头/已确定头 → 用其椭圆作为白环豁免 → 再向内重核；实心 + 空心都参与（三音、四音叠置）。
- M14 的实心中间头：raw `0.5764 < 0.58`，但 masked raw 提升到 `0.662`（≥0.58）、interior `0.9931`；按和弦成员准入。
- M21 中间头 `(217,217)`：masked raw `0.673`、interior `0.980`、shape ok、豁免后 ring `0.684`；仅在侧白 `sides=(.33,.70,.99,.68)` 处卡门；按本规则放行（`max=.70` 不再作为和弦成员拒绝依据）。

### 4.3 stem 与和弦分组

- 和弦分组的判据不能只有 `|cx差| ≤ 0.25deg`（当前实现）。
- 同一和弦允许：
  - 同 x 的上下音头；
  - **错位二度**：头位于符干两侧，bbox 与邻头重叠/相距不超过一个符头宽，垂直相邻音级且属于同 stem/同 onset。
- 同 x 两根方向不同/beam 不同的 stem 仍是独立声部，不合并。
- 一个 chord 的 `notehead_indices` 应包含组内全部头；stem 的贴头端按组内最低/最高音取。
- 判定时优先以 stem 方向、beam 组、onset 为边界，而不是仅按 y 距离或 x 聚类。

### 4.4 附点（dot）关联

- 独立音符：允许沿用现有的 `notehead_dx_min/max_deg`、`dy` 窗口。
- 和弦：**以整个和弦的右侧 dot 列为准**，不是每个头各自中心 ±2.5deg：
  - dot 列通常位于和弦最右头右侧；按 y 位置匹配到对应和弦成员；
  - M21 三个 dots 在 x≈290，`y≈189.5/218/246.5`；`(214,251)` 的 dx≈2.53deg 只比 2.5deg 门多约 1px，按和弦列关联即可；
  - 中间头未检出时它的 dot 无主；头恢复后自动关联。
- 保留 dot 候选的形状/填充率/尺寸门；不把横梁边碎屑当 dot。每个头最多 2 个附点。

### 4.5 时值与节奏

- 一个和弦是**一个 onset / 一个 beat 事件**；不能把错位头按原 x 序列拆成多个 beat。
- 时值由和弦对应 stem 的 beam 层数与 dot 数决定；所有成员用同一时值。
- M21：当前 `eighth D4(480) + quarter G4(960)=1440` 是错的；三头归一个和弦 + 三个 dots → dotted-eighth = **720**，M21 top 总时值 `4560 → 3840`。
- 二度错位和弦仍可能是一根 beam 的一个事件；不能因为 x 差就拆。
- 同 x 双声部（M31/M32 类）各用各的 stem/beam，不合并时值。

### 4.6 输出不变量

- 每个 accepted head 恰好属于一个 stem 或明确的 orphan；无重复 beat。
- 同 stem 成员的 `notehead_indices` 按 y 排序，dot 的 `notehead_index` 指向有效头。
- 一个和弦内的每个成员按同一时值/附点处理；例外需显式记录。
- 若小节总时值仍不等于拍号，按 lossy 记录，不为了凑拍号造休止/加音。

## 5. 实现状态（2026-12-25）

| 项 | 实现 |
|---|---|
| 首轮白环豁免 | accepted solid+hollow 邻头进入白环豁免；masked NCC；已迭代（M14/M36/M74 等） |
| 侧白门 | `chord_member_between`：被已接受实心邻头在 y 方向上下夹住、bbox 相接/错位 ≤ 头宽/头高，且候选框与邻头框 x/y 相接；仅对这类 chord member 取消 `solid_extended` 的左右白侧门。raw/ring/interior/shape 不变 |
| 和弦分组 | `group_chord_heads` 保持同 x 聚类；`merge_staggered_chords` 以“音级差 1 + 中心错位 ≤ 头宽 + 共享 stem 证据”并入错位二度；两簇各有不同 stem 保持独立 |
| dots | `detect_dots` 传 stems；同 stem 组以组内最右头 cx 为共享 dot 列锚点，按 y 对成员匹配；无 stems 退化逐头窗口；max 2 dots/note 与形状门不变 |
| 节奏 | `collect_events` 仍按 stem 出 beat；错位成员并入同 stem 后自然得到单 beat；M21 由 `eighth+quarter` 变为 dotted-eighth 720，总 4560→3840 |
| 同 x 双声部 | M31/M32 保持独立（各簇不同 stem）：逐字段不变 |

生产改动：`measure/staff/head/{scan,candidate,decision,internal}.*`（侧白/夹持）、
`measure/staff/symbols/stems_marks.cpp`（错位和组合并）、
`measure/staff/marks/dot_scan.cpp` + `measure/internal/dot_scan.hpp` +
`measure/staff/symbols/{heads,stems_marks}.cpp`（和弦级 dot 锚点；原 `staff_symbols_extra.*` 已并入）与测试/fixture。
无新数值阈值、无新 px 规则、无 sample/measure 特判。

## 6. 实例

- **M36 top（三音紧邻实心）**：缺前 4 个中间头；masked/ring 豁免已修；不在本表侧白卡点。
- **M14 top（实心三连 + 空心三连）**：缺两个中间头；实心 masked raw .662、空心 raw .6502；按和弦成员准入解决。
- **M21 top（错位三音和弦）**：**已修复**。头 12→13（新增 `(217,219.5)`）；stem x=231.5
  成员 `[5,4,3]`；3 个 dots（x≈290.4，y≈189.5/219.5/249.5）全部关联；beats 8→7，
  总时值 4560→3840（两个 dotted-eighth 和弦）。见 §5。
- **M74 top（四音空心叠置）**：中间两个头互相占环，需迭代 tentative 豁免（已做）。
- **M29/M45/M56**：同规则顺带修复的真实 orphan 并组（M29 h11、M45 h4、M56 六个
  y=220 头）；时值各由 4800/4800/9600→**3840**，逐格视觉核对。
- **M31/M32/M33/M57**：同 x 多声部或其它 grouping 问题，保持独立/不变；M31/M32/M33/M57
  仍有既有 lossy（M31 defaulted、M32/M33/M57 overfull）。

## 7. 测试矩阵（必需）

正例：
- M36 tight triad（实心）。
- M14 mixed solid/hollow triad。
- M74 four-stack hollow。
- M21 staggered triad + 3 dots + dotted-eighth 720。
- 合成：实心夹心、空心夹心、二度错位和弦。

负例：
- 只有梁端/黑块、无和弦邻头 → 不接受。
- 无夹心两音（中间无墨）→ 不造头。
- arpeggio、降号、rest 不进入和弦路径。
- 同 x 两 stem 的独立声部不被按 x 合并。
- M29/M31/M32/M56 的 grouping/notes 不变（或显式记录预期变化）。

跨样本：
- tempruyuan / Dancing 全量 E2E。
- P 21 单元 + V 6 单元 A/B（实现前后：P 9 pass/12 fail→9/12；V 4 pass/2 fail→4/2，
  无 pass→fail、无 error）。tempruyuan 最终 80 小节 / 2088 音符；Dancing 54 / 868。
