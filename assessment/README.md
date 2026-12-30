# assessment 语料索引

一个单元 = `assessment/<P|V|S>/<instrument>/<song_ascii>/`（`instrument ∈ {bass,piano,guitar,clarinet}`，
且与 `manifest.instrument` 一致；unit id 全局唯一），结构见
[architecture/assessment.md](../docs/architecture/assessment.md)。所有路径 ASCII；中文/日文原名放
`manifest.json` 的 `source.origin_name`。

**帧顺序**：`manifest.json` 的 `images` 数组顺序就是处理顺序（V 类自上而下，`frame_order:
"top_to_bottom"` 显式声明）。`run_assessment.py` 把该数组逐个文件传给 CLI，不再传目录，
所以文件名怎么排都不会悄悄改变帧序。

**stitch 域**：`manifest.json` 可选 `stitch_domain ∈ {scan, ordered_sequence, video_row}`，
assessment 有值就原样传 CLI `--stitch-domain`（purify 拼接域）；V 类单元按单元显式声明，P 单元省略
（保持旧行为）。缺省不传该参数，行为与旧版一致；未知值视为数据错误（退出码 2）。

**显式行计划**：无 TAB 的钢琴/单簧管单元在 `manifest.json` 写 `instruments`（如
`piano:staff,staff*`、`clarinet:staff*`），评估 CLI 原样传 `--instruments`；与 `rows` 互斥。

## 当前单元（节选）

| class | instrument | id | 图片 | truth | 状态 |
|---|---|---|---|---|---:|---|
| P | bass | `night_dancer` | 4 页 | `truth/night_dancer.gp` | ready |
| P | bass | `old_man_and_sea` | 1 页 | `truth/old_man_and_sea.gp` | ready |
| P | bass | `kletka` | 3 页 | `truth/kletka.gp` | ready |
| P | bass | `staff_gallery` | 3 页 | `truth/staff_gallery.gp` | ready（GP8 合成必测；非扫描） |
| P | bass | `slur_tie_slide_stress` | 2 页 | `truth/truth.json` | ready（measure truth；无 staff truth/expected） |
| P | piano | `parade` | 1 页 | — | dev-only（钢琴谱、无 TAB；P 类泛化 smoke） |
| P | piano | `tempruyuan` | 5 页 | — | dev-only（外部 PDF 600dpi；钢琴大谱表、无 TAB） |
| P | piano | `dancing_line` | 2 页 | — | dev-only（外部 PDF 600dpi；钢琴大谱表、无 TAB） |
| P | clarinet | `viii_get_together` | 2 页 | — | dev-only（外部 PDF 600dpi；单簧管单谱表、无 TAB） |
| P | guitar | `plan_b` | 16 页 | `truth/plan_b.json` | ready（6 弦 guitar synthetic；target-bass 缺口见 assessment §7） |
| V | bass | `hanabi` | 5 页 | `truth/hanabi.gp` | ready（本地） |
| V | bass | `tenshi_ni_fureta_yo` | 17 页 | `truth/tenshi_ni_fureta_yo.gp` | ready（本地） |
| V | bass | `tokyo_flash` | 6 页 | — | dev-only（Vaundy - 東京フラッシュ；视频截图、无 truth） |
| V | bass | `nan_hai` | 4 页 | — | dev-only（梁博《男孩》；视频截图、无 truth） |

当前 P 共 27 个（`P/bass` 19 + `P/piano` 3：`parade`/`tempruyuan`/`dancing_line` +
`P/guitar/plan_b` + `P/clarinet` 4：`viii_get_together` + 3 个 PDF dev-only）；V 共 9 个（`V/bass` 8 +
`V/piano/cut_your_rings`，2 个有 truth + 7 个 dev-only），**只在本机评估、不入库**：视频截图可能涉及著作权，
`assessment/V/` 已被 `.gitignore` 排除，单元清单以本地目录为准。
`check_units --strict`：ready=19 / dev-only=17。
P 类与 V 类的判定口径见 [docs/architecture/assessment.md](../docs/architecture/assessment.md)。

按 instrument 选择单元：`run_assessment.py --set assessment/P/bass`（或
`--set assessment/P --instrument bass`）、`--set assessment/P/piano`、`--set assessment/V/bass`；
`--instrument` 支持逗号分隔（如 `bass,guitar`）；`--case <unit_id>` 仍按 unit id 选中并可叠加过滤。

## 缺口

- `rokunen`（六兆年）：本地归档 `archive/out/p1/六兆年/truth.json` 存在（`archive/` 不入库），但 `input/` 图片缺失，
  暂不建单元；补齐 7 张图后可建 `assessment/P/bass/rokunen/`。
- 无 truth 的 V 单元：只能做 smoke/人工抽查，不进入准确率门。
- `P/bass/slur_tie_slide_stress`：GP8 合成的 48 小节压力谱（80 对 legato `sl.` + 8 条单音 out 斜线 +
  60 组 tie + 28 条 slur）；`truth/truth.json` 已由 GP8 GPIF 直接导出（含 slur_ranges），
  但无 staff_symbols_truth / expected，当前只做 smoke 与人工 review。

## 校验

```bash
python tools/assessment/check_units.py
```

`check_units.py` 的 `ready / dev-only / incomplete / invalid` 与迁移计划一致；`--strict` 会把
`incomplete` 视为失败。人工审核图的输出位置与颜色规范见
[docs/spec/manual_review_spec.md](../docs/spec/manual_review_spec.md)；旧版人工审核设计见
[docs/archive/architecture/manual_review.md](../docs/archive/architecture/manual_review.md)（历史资料，不作当前指令）。
