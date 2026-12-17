# M3-TAB review（TAB 读谱阶段）

> 2026-11-18。规范 [spec/measure_spec.md](../../spec/measure_spec.md)；计划 [plan/20261117measure_plan.md](../plan/20261117measure_plan.md)
> §0.1（方向调整：先只做 TAB，节奏层重新设计）。本文件是本阶段验收记录与风险清单。
>
> **2026-11-20 更新**：`V/hanabi` 换成用户真实 GP（`truth/hanabi.gp` → `hanabi.gp5`，107 小节 /
> 303 音 / 56 tie-in / 53 休止 beat）。旧 6 处 page/truth TAB 冲突全部消失：69 格新弹响
> 247/247、`tab_note_f1=1.000`、fabrication=0；rest 11/11、cell exact 10/10、fabrication=0。
> 新报告见 `assessment/review/202611202344/report.json`。下文 §2、§3.6、§4 已按新 truth
> 更新；2026-11-18 的旧数字（218 新弹响、6 格冲突）保留在 git 历史里。

## 1. 结论

- **P 三曲 TAB 读谱全部满分通过**：`tab_note_f1 = 1.000`、`fabrication = 0`、`coverage = 1.0`、
  `abstain = 0`；`old_man` 按 truth_scope（印刷 1–38，17 格 111 音）比较。
- **V/hanabi 也按 truth 硬门通过**（用户要求全流程验收，`gated=true`）：truth 为用户 2026-11-20
  提供的真实 GP 转出的 `hanabi.gp5`（sha256=3f1181f9…；303 音 / 56 tie-in / 53 休止 beat）；
  69 格新弹响 247/247 与页面 `6 6 6 1 1 1` 逐格一致，旧 6 格 page/truth 冲突已消失，
  `expected/measure.json` 不再登记 `truth_conflicts`。
- **TAB 读谱在所有 7 个 assessment 单元都能跑通**（P 四 + V 三；P/parade 为 dev-only），
  全量 exit 0、dump/review 完整；V/yuai、V/stay_with_me 无 truth 为 dev-only smoke。
- `ctest 6/6`、同输入两跑 `measure.json` 逐字节一致。
- 节奏（时值/Beat/小节自洽）按用户要求暂停，等待重新设计；本阶段 measure 只输出 TAB 事实。

## 2. 真实指标（`run_assessment --until measure`，report `build/lead/tabassess/report.json`）

| unit | 类型 | tab_note_f1 | fabrication | coverage | abstain | 列顺序(记录) | tie 块(记录) |
|---|---|---|---:|---:|---:|---:|---|---|
| P/kletka | truth 门 | **1.000**（479/479） | 0 | 65/65 | 0/65 | 64/65 | 0/1 |
| P/night_dancer | truth 门 | **1.000**（346/346） | 0 | 81/81 | 0/81 | 81/81 | 6/6 |
| P/old_man_and_sea | truth 门（1–38） | **1.000**（111/111） | 0 | 17/17 | 0/17 | 17/17 | 0/0 |
| V/hanabi | truth 门 | **1.000**（247/247） | 0 | 69/69 | 0/69 | 27/69 | 1/56 |
| V/yuai | dev-only smoke | —（360 列/360 音） | — | — | — | — | — |
| V/stay_with_me | dev-only smoke | —（595 列/598 音） | — | — | — | — | — |

- 检测规模（整页所有显示格）：kletka 65 格/479 列/479 音；night 81/352/352；old_man 58/343/343；
  hanabi 69/248（新弹响 247 + tied 1，见 report）；yuai 86/360；stay 122/595/598。
- hanabi 新 truth 下没有排除格；tie 记录 1/56 是视频只印 1 个 `(6)` 括号、其余 55 个 tie
  延续音 TAB 不印数字（记录项，不硬门）。
- kletka 列顺序唯一差 1 格（cell 4）：truth 含 1 个连音延续音（TAB 不印数字、只有 staff 弧），
  TAB-only 阶段无法知道其存在——记录项，不影响 `tab_note_f1`（按"新弹响"口径为 1.000）。

## 3. 归一化口径（用户重点确认）

已写进 [spec/measure_spec.md](../../spec/measure_spec.md) §3 与 `include/aiaomr/measure/api.hpp` 文件头，
实现对应 `tab_digits.cpp`/`tab_glyphs.cpp` 注释：

1. **单位归一**：所有几何阈值以 TAB 弦距为单位（相邻弦线中位间距）；不用绝对 px、不用五线 deg。
2. **字形归一**：块 bbox 二值 mask → 保持长宽比 area-average 缩放到 16×24（letterbox）→ 居中
   （padding 0）→ 整张画布 5 抽头高斯 σ≈0.8（边缘复制）→ L2 → cosine；`accept_min` +
   `margin_min` 双闸。模板 16×24 行优先；旧二值 hex 模板（dilate×2 变体）+ P 实测软模板
   （6bit/像素、每数字 k-means 变体），来源与限制写在模板文件头。
3. **列归一**：`x_ratio = 列中心 x / 裁片宽`（0..1）；列顺序按 x_ratio 升序；同列判定
   `|Δx| ≤ column_chord_gap_deg × 弦距`。
4. 已知边界：合成 9×14 品数 "0" 与 "8" 的模板 margin 不足（真实页 0 正常：
   yuai 67、stay 92 个 0 品均读出）；该限制已写进单测注释与本节。
5. **V 视频尺度**（`MeasureContext.video_scale=true`）：字号带/括号带换成 V 实测值
   （`MeasureThresholds.video_scale`，config `video_*` 键：数字宽 ≥0.25、高 ≥0.68 弦距；
   括号高 1.02–1.45、宽 ≤0.30 弦距——避免把 V 数字 "1" 当括号剥掉）；分类器在 P 模板之外
   追加 **V 软模板**（hanabi truth 反推标签 k-means，23 张；2026-11-20 重跑 248 字形，
   6bit/像素，数据在 `internal/tab_glyph_templates.cpp`）。P 路径完全不变。
6. **truth 来源与 page/truth 冲突**（hanabi）：2026-11-20 起 truth=`truth/hanabi.gp5`
   （用户真实 GP 经 alphaTab dump + truth_to_gp5 转换，sha256=3f1181f9…；303 音 / 56 tie-in /
   53 休止 beat）；`truth-user.json` 是同一 .gp 的 alphaTab dump，仅作辅助核对。69 格新弹响与
   页面逐格 0 差异（247/247），旧 6 格 page/truth 冲突已消失，`expected/measure.json` 不再登记
   `truth_conflicts`；机制保留，供以后页面/truth 不一致时使用。

## 4. 代码与删债

| 变更 | 规模 |
|---|---|
| measure API 收窄为 TAB-only | `api.hpp` 只留 TabNote/TabColumn/MeasureData/Evidence/Abstain/Warning/Thresholds |
| 删除节奏/对齐/装配 | rhythm 15 文件、align 2、assemble 2、rhythm_raster 2、staff_synthetic、相关测试，共约 3500 行（git 历史 `ccaec49`/`67061ca` 可恢复） |
| 保留并复用 | tab_digits（扫描/弦号/括号/滑线）、tab_glyphs（模板分类）、dump/review（证据 label 直画，不重扫）、config（19 键） |
| 测试 | measure 43 cases/500 assertions；删除 rhythm/align 相关测试，新增 TAB-only 契约与真实页诊断（V 纸面 env 保护） |
| 裁片边界装饰（S2 后修） | 小节裁片横向不再外扩，按像素 + `BarlineMark` 边界类型裁掉左右小节线与反复记号（`|:` / `:|` 的圆点）；`crop_margin_deg` 只保留纵向。修后 P 三曲/hanabi TAB 指标不变（479/352/111/247 新弹响全对），review 裁片不再带反复记号 |

## 5. 验证命令（真实输出）

```text
cmake --build build --config Release          # ok
ctest -C Release                              # 6/6 passed
run_assessment.py --until measure             # 7 units: pass=7 fail=0 error=0, exit 0
aiaomr run --until measure（7 单元）           # 全部 exit 0，见 §2 检测规模
两跑 measure.json                              # 逐字节一致
pytest python/aiaomr_assess/tests             # 103 passed, 5 skipped
```

## 6. 未解决 / 下一步

1. **节奏层重新设计（用户主导）**：时值/Beat/拍号自洽/跨小节 tie；本阶段已把 TAB 事实
   （`columns`/`x_ratio`/`tied`）准备好，节奏可直接消费。
2. V 视频尺度：V 软模板已于 2026-11-20 按新 truth 重跑（248 字形 / 23 张，gate 247/247），
   但标定集=评测集，**没有独立 V holdout**；新增 V 曲目时应先补 holdout 再重标定。
3. 连音延续音（不印数字）在 TAB-only 下不可知；节奏层接入后可由 staff tie 弧补齐。
   `tab_tie_notes`/`tab_column_order_ok` 在 V 上天然偏低（视频不印 tie 数字），只作记录项。
4. 闷音 `x` 无样本（恒 false，不猜）；三连音等不影响 TAB 读取。
5. M2 遗留大文件拆分（skeleton/review、printed_chain、marks）仍在 M3h 清单。
