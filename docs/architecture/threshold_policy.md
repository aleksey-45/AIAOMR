# 阈值、px、救援与校准纪律（强制）

状态：2026-12-16 起生效；适用于 `src/`、`include/`、`tools/`、测试、C3/C4 与任务验收。
背景：C3 修复中出现 `kSolidRunMinPx=250` 这类“从当前失败样本两侧取中值”的绝对 px 阈值；它能通过当前条件，但不具尺度不变性。同类问题还包括绝对 luma/chroma、`1px` 余量、固定 `5x5` 核、固定 top-64 候选上限等。

## 1. 阈值与单位

- **决策阈值禁止绝对 px**：不得用 `px` 作为接受/拒绝/预算/救援门限；必须用 `deg`（谱线间距）、页宽/页高比例、线距/系统高度、模板尺度、噪声底或相对对比度。
- **同理禁止绝对 luma/chroma 阈值**：颜色/亮度门必须相对页面噪声底、对比度或背景分布；无法相对化时标 `legacy/uncalibrated` 并登记，不得当作已标定。
- **允许的 px**：坐标/rect/index、循环边界、连通性/邻域、插值半径、抗锯齿/形态学机械量。此类必须命名 `*Px` 并在注释说明“为什么不参与判定”；不得作为阈值。
- **禁止从失败样本取中值/常数**：如无几何/物理推导，必须给出跨条件分布（至少不同 scale/DPI/noise/contrast）并由 C4 `measured` 登记；否则只能是实验性/未标定，不得作为默认门。
- 存量绝对 px/luma 阈值是 **legacy**（C4 当前 16 条 constexpr `unit=px` + 4 条 px 豁免；PX-1 清单共 61 条 legacy）：只减不增，逐项迁移/删除；新增由 `tools/check_px_thresholds.py`（health `health_px_thresholds --strict`）拒绝或带 owner/到期日/derivation 显式登记。
- 预期例子：`250px` → 页宽比例/连通域面积/填充率；`1px` 余量 → `deg` 比例；`5×5` 核 → 随尺度/线距推导；`top-64` → 候选密度自适应或证明平台无关。

## 2. 救援 / override

- 不新增散落 rescue/override if 链；判定必须收敛到**单一 decision table**：`rule_id`、独立证据、`score/threshold/accepted/reason`、预算、trace 命中。
- 每条 rescue/override 必须有独立贡献；零命中、与其它规则 co-pass、仅 trace-only 的合并或删除（B6-2 已删 10 条）；保留项必须有 attempts/hits/accepted 与 holdout/扰动证据。
- **删除有命中的规则前**：先做 disable-all 消融，列出会丢失的 accepted/门；必须有替代（并入主判定/placement/shape 模型或新主模型）与 C1/C3 证据。不得为了净行数直接删 3564 次 accepted 的 offstaff、929 次 accepted 的 extra_hook 等。
- `override` 优先并入主 placement/shape 检查（B1 head/rest 已把决策集中；名字保留只为 trace/C4 兼容）；不得保留“第二份判定逻辑”。

## 3. 证据与验收

- **C3 是 dev/回归集，不是泛化证明**；C3 通过不得到“已解决”。C1 的真实 GP5 holdout（P≥2/V≥1/S≥1）是改变默认判定/删样本补丁的前置。
- 新阈值/改动必须补相关网格：`scale 0.7/1.4/2.0`、DPI/截图、noise/contrast/JPEG、旋转×scale；至少 baseline 5 单元 + C3 12 代表 + 新条件的 before/after。不能只验失败的那个条件。
- C4：新规则必须有 `unit`、来源推导/observed 分布、owner、selection_method；`calibrated` 只能用于有 `measured` 分布者；`--strict-evidence` 纳入 health/准入门；C4 的 inventory 不得冒充 calibration。
- 任务报告必须列：**新增/修改的每个阈值（rule_id/值/单位/推导或分布/是否 legacy）、C4 状态、禁 px 例外、验证覆盖与未验证项、生产净行数**。
- 生产净删只来自删除重复/死代码/无证据规则；**不得以降低准确率、删除有命中规则或放宽/收紧阈值来换净删**。

## 4. 任务模板（写入任务描述）

```
阈值/证据要求：
- 新增/修改阈值：rule_id / value / unit / 推导或分布 / C4 状态 / owner；
- px：0 个（或逐条列出机械量 + 为什么不是阈值 + C4 豁免）；
- rescue/override：keep/merge/delete 表 + attempts/hits/独立贡献；
- 验证：baseline5、C3 12 代表、相关 scale×rotate/DPI/noise/contrast 网格、C1 holdout（若改默认）；
- 报告：列出新常数、C4 状态、未验证项、生产净 diff；不得用单一 C3 条件通过作为完成。
```

## 5. 当前待办（任务板）

- **PX-1（2026-12-16 第一批已落地）**：`tools/check_px_thresholds.py --strict` + `tools/px_threshold_manifest.json`（C4 扩展清单，inventory 非 calibration；legacy 61 条只减不增，机械/运营豁免 15 条带 `why_not_decision`）；health 7 项。已迁移：`kSolidRunMinPx=250`→`kSolidRunMinPageFraction=0.10`（页长边；C4 measured）、rest 残条 `1px`→`0.05·deg`、band_spacing `±1px`→`ceil(0.05·gap)`；`kRowNoiseSmoothHalfSpanPx=2` 把既有 5×5 裸核显式化（仍 legacy_fixed_kernel）。**剩余**：tint 绝对 luma/chroma/p25/5×5、`kMaxCoarsePeaks=64`、`kMinNoiseSamplePixels=4096` 及 40+ 条存量绝对光度/px 门仍为 legacy（uncalibrated，清单有 owner/derivation/expiry 2027-06-30）；C1 holdout 未做，多尺度网格只验到 V rotate×scale（0.7/1.4/2.0）+ P rotate 6/6 + baseline5 + C3 12。
- **RESCUE-1（2026-12-16 已落地）**：内部 env `AIAOMR_RESCUE_ABLATION`（默认关；非 CLI/配置）
  + `tools/assessment/protocols/rescue_ablation.py` 跑 baseline5 + C3 12 代表 + holdout3
  （da_shi/stay_with_me/yuai）disable-all 与逐条消融。证据：disable-all 20 runs 下
  `tab_note_f1`/baseline5 staff truth 不变，但 rests 862→617（16th 221→0、32nd 24→0，GP5
  staff_gallery 变）、da_shi heads -38、C3 old_man screenshot -1 head、full_bar 44→0；
  `solid_offstaff` 0 accepted（逐条仅 trace 变），`hollow_gate` 38 accepted 全 co-pass
  whole_note_geometry，`offstaff_tolerance` 3564、`solid_interior` 765、`extra_hook_gate` 929
  有真实命中不得删。决策：delete `head.rescue.solid_offstaff`；fold `hollow_gate`→
  `whole_note_geometry`；fold `rest.override.tab_unavailable` 行为进 `evaluate_rest_glyph`
  （trace 保留）；其余 6 条 trace 规则 keep（head 4 + rest 2，head budget 6→4）；未 trace guard
  已在 rest decision 单表（full_bar 触发 flags；其余 5 个矩阵 0 触发）。详见
  `measure_spec.md` §4.2 / `assessment.md` RESCUE-1 节。
- **CAL-1**：C4 `--strict-evidence` 入 health；新阈值 measured 分布/owner；C1 holdout/多尺度证据；C3 只作回归。
