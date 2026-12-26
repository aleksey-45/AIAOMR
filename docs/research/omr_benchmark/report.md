# OMR 基准最终汇总（v3）：gallery_without_tab 整页纯 staff 五方 + AIAOMR 调号时间线修复与扣分审计

> 正式归档：2026-12-25 自 `build/tmp/omr_benchmark/final/` 转正。图 1–6 在 `figures/`，canonical 指标与 manifest 在 `data/`，扣分审计在 `audit/`；运行脚本与其余临时产物仍在 `build/tmp/omr_benchmark/`（不入库）。本报告记录 2026-12-24（GP7 迁移前）的实验，文中 GP5 指当时写出格式；v0.5.0 起产品默认输出 Guitar Pro 7/8 `.gp` 与 MusicXML 4.0。

> 另有两个 **dev-only、无 truth** 的案例（单簧管 `viii_get_together`、钢琴 `dancing_line`）已转正到 [`../omr_case_studies/`](../omr_case_studies/README.md)；它们只做结构/耗时/人工看谱对照，不属于下面的五方准确率 benchmark。

2026-12-24 · **主单元** `assessment/P/bass/gallery_without_tab`（3 页 4960×7015，TAB 白掉；truth 与 staff_gallery 字节相同：88 bars / 648 notes / 78 rests）· **副单元** `staff_gallery`（含 TAB；附录 A）· truth 由 GP8 源派生（非独立人工标注）· 只汇总 `build/tmp` 真实运行；未改 unit / truth / src / master

## 结论

- **主结果（同页、同纯 staff 输入、同一 truth）：**homr strict **0.9205** / Pitch 0.9869 / Rest 1.0000 / Exact 79/88 / 59.24 s；AIAOMR（整页纯 staff、TAB 白掉、无 strips、`b333d11d`）strict **0.8225** / Pitch **0.9907** / Rest 0.9487 / Exact **77/88** / **3.17 s**；Audiveris **0.8031** / 0.9659 / 0.7050 / 69/88 / 142.43 s；oemer（OOD）**0.0751** / 0.3356 / 0.0286 / 3/88 / 235.36 s；SMT-fp（OOD，union 主口径）**0.0638** / 0.2417 / 0.0138 / 2/88 / 1151.97 s（GPU 争用，非干净）。白掉 TAB 后 homr/Audiveris 明显变好（strict 0.6441→0.9205；0.2469→0.8031），homr 旧 page 3 小节错位（37 vs 31）消失（本次 22/35/31 = 88）。
- **AIAOMR 调号修复 + 扣分审计：**keyfix 前 strict .6991 / Pitch .8426 / Exact 33/88 → 后 **.8225 / .9907 / 77/88**。真实调号时间线为 bar 61 +1、62 0、63 −1、64 −2、65–88 0；before 的 `meta.key = −1` 全局 → **99 个 B→B♭ + 3 个局部错误**（bar 61/64）；修后 `key_changes` 仅 [63→−1, 67→0]，仍漏系统内换调 61/62/64/65。独立审计：115 错对 = **58 个 3:2 连音 + 44 个 5:4/6:4 连音 + 6 个 bar14 符梁层级 + 5 个调号时间线 + 2 个末拍双音拆分**；**主因 = 连音时值（102/115 = 88.7%）**；真实 .8225，反事实仅诊断上界（见“AIAOMR 扣分审计”）。结构 23 systems / 88 cells / 648 heads / 648 notes / 88 bars 不变（GP5 8714→8718 B）。
- **副单元（staff_gallery 含 TAB；secondary，附录 A）：**AIAOMR TAB-assisted .8290 / .9985 / .9487 / 78/88；homr .6441；Audiveris .2469；SMT .2570；oemer .0693。旧图 fig1–fig3 与旧表保留。跨单元不可直接比：主单元全 staff-only，副单元 AIAOMR 用了 TAB；SMT 主口径在副单元是 staff2（union .2564，仅差 .0006），主单元是 union。
- **校验：**truth 与 staff_gallery 字节相同（sha256 `05c3ef1e…300c71`）；`aiaomr_fixed/keyfix` GP5 用同一 `measure_events.evaluate()` 重评与 JSON 全部一致（18 条 F1 由 TP/FP/FN 重算一致）；keyfix 前后 skeleton meta 核对：`key = −1 / key_changes = []` → `key = 0 / key_changes = [63→−1, 67→0]`。详见 `whiteout_metrics_check.json`。

## 图 4｜gallery_without_tab 五方（主结果）

![图 4：gallery_without_tab 五方 strict Note Event F1、Pitch-match F1、Rest Event F1 与 Exact bars 对比](figures/fig4_whiteout_five_system.png)

**图 4｜gallery_without_tab 五方（主结果：整页纯 staff、同页同输入）。**● strict Note Event F1 = `(bar, onset, duration, written pitch)` 多重集；◇ Pitch-match F1 = `(bar, pitch)`；■ Rest Event F1 = `(bar, onset, duration)`；● Exact bars = 该小节全部音符事件与小节总 ticks 均与 truth 一致（n/88）。同一 truth、同一口径；行按 strict F1 降序。**限制：**① 全部 staff-only（AIAOMR 纯 staff、无 TAB）；oemer 输入为 0.5×（2480×3508，300 dpi），其余原图。② SMT-fp（钢琴 grandstaff 模型）与 oemer（bass-only）为 OOD 且小节切分失败：SMT 46 小节 vs 88、oemer 62 vs 88；oemer content-only pitch-only 0.8920（差距主因是对齐，不是音高）。③ SMT-fp 主表用 union（两 staff 全部检出音符，701 notes；2-staff 输出损坏：staff1 314 / staff2 387）；staff2-only 备选 0.0406 / 0.1565 / 0.0 / Exact bars 2/88 / 387 notes。④ truth 由 GP8 源派生，非独立人工标注。耗时见 图 6（SMT 与 oemer 争 GPU，非干净）。

**表 1｜主结果：gallery_without_tab 五方端到端（同一 truth；行按 strict F1 降序）**

| 系统（输入 / 口径） | strict F1 | Pitch F1 | Rest F1 | 逐小节全对 | pred notes | 3 页耗时 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| homr 0.7.0（staff-only） | 0.9205 | 0.9869 | 1.0000 | 79/88 | 647 | 59.24 s |
| AIAOMR（pure staff, no TAB；`b333d11d`） | 0.8225 | 0.9907 | 0.9487 | 77/88 | 648 | 3.17 s |
| Audiveris 5.11.0（staff-only） | 0.8031 | 0.9659 | 0.7050 | 69/88 | 642 | 142.43 s |
| oemer 0.1.8（staff-only；**OOD**；0.5× 300 dpi） | 0.0751 | 0.3356 | 0.0286 | 3/88 | 657 | 235.36 s（GPU） |
| SMT-fp（staff-only；**OOD**；union 主口径） | 0.0638 | 0.2417 | 0.0138 | 2/88 | 701 | 1151.97 s（GPU 争用*） |

measures：homr / AIAOMR / Audiveris 88/88；oemer 62（18/20/24）；SMT-fp 46（5/20/21）；SMT-fp union 预测 701 notes，staff2-only 备选 0.0406 / 0.1565 / 0.0 / Exact 2/88 / 387 notes（同一 JSON `summary`）。耗时均为 as-shipped、单轮、异构硬件：AIAOMR 3.17 s = total timings 3167 ms；homr 59.24 s（17.95+20.49+20.80）；Audiveris 142.43 s wrapper（含 JVM；逐页 44.52+49.47+46.72 = 140.71）；oemer 235.36 s（89.15+75.60+70.61；GPU 独占；输入 0.5× 300 dpi）；SMT-fp 1151.97 s（GPU 推理 331.12+406.60+414.25；与 oemer 争用 RTX 3060，**非干净**；同模型干净 staff_gallery 409.4 s）。

## 图 5｜AIAOMR 调号时间线修复（keyfix 前→后）

![图 5：AIAOMR 在 gallery_without_tab 上 keyfix 前后对比（strict、Pitch、Rest、Exact bars），含 staff_gallery TAB-assisted 参考](figures/fig5_whiteout_aiaomr.png)

**图 5｜AIAOMR 调号时间线修复（gallery_without_tab，纯 staff，无 TAB）；根因已按独立审计更正。**空心橙 = keyfix 前（`aiaomr_fixed`）；实心蓝 = keyfix 后（`aiaomr_keyfix`，`b333d11d`）；绿色菱形 = `staff_gallery` TAB-assisted 参考（不同输入，vertical offset +0.30 仅为可读）。**真实调号时间线（审计）：**bar 61 +1（G）、62 0（C）、63 −1（F）、64 −2（B♭）、65–88 0（C）。before 的 `meta.key = −1` 全局 → **99 个 B→B♭**（47→46 ×73、59→58 ×26）+ **3 个局部错误**（bar 61 F♯→F ×2、bar 64 G→F♯ ×1）。修复 `b333d11d` 后 `key_changes` 仅 [63→−1, 67→0]，**仍漏系统内换调 61/62/64/65**。剩余 6 个 pitch FN/FP 中 **5 个是 key 时间线**（bar 61 +1: F♯→F ×2；bar 65 回 0: B→B♭ ×1；bar 66 仍 −1: B→B♭ ×2），只有 bar 64 的 1 个是 G♭/G 同谱位临时记号。**节奏分账（115 = 58+44+6+5+2）：**3:2 连音 **58**（66,67,68,71,72 的 10+12+24+4+8）；5:4/6:4 连音 **44**（69 的 20、70 的 24）；bar 14 **符梁层级 6**（stem2 `beam_layers`=2 应为 1；dot 4/4 正确，不是附点读错）；bars 64–65 **末拍双音拆分 2**（不是 tuplet；5 拍/4800 ticks；bar 64 G♭/G 同谱位 flat 复制、bar 65 onset）；调号 **5**。bar 72 的 4 个 rests（320 vs 480）随 3:2 连带，不是独立 rest bug。**主因 = 连音时值（58+44 = 102/115 = 88.7%）**；修复后 strict .6991→.8225、Pitch .8426→.9907、Exact 33→77、Rest .9487 不变；结构 23 systems / 88 cells / 648 heads / 648 notes / 88 bars，GP5 8714→8718 B。

**表 2｜AIAOMR 调号修复前/后与 staff_gallery TAB-assisted 参考（参考列输入不同，仅作对照）**

| 指标 | before keyfix（`aiaomr_fixed`） | after keyfix（`b333d11d`） | Δ | staff_gallery TAB-assisted（参考） |
| --- | ---: | ---: | ---: | ---: |
| strict Note Event F1 | 0.6991 | 0.8225 | +0.1234 | 0.8290 |
| Pitch-match F1 | 0.8426 | 0.9907 | +0.1481 | 0.9985 |
| pitch+duration F1（忽略 bar） | 0.7099 | 0.8349 | +0.1250 | 0.8382 |
| Rest Event F1 | 0.9487 | 0.9487 | 0 | 0.9487 |
| Exact bars | 33/88 | 77/88 | +44 | 78/88 |
| bars same total ticks | 78/88 | 78/88 | +0 | 78/88 |
| pred notes | 648 | 648 | 0 | 650 |
| structure | 23 sys / 88 cells / 648 heads / 8714 B | 23 / 88 / 648 / 8718 B | — | 88 bars / 648 heads / 8710 B |

**根因与更正（独立审计 `audit/aiaomr_deduction_audit.md`）：**真实调号时间线是 **bar 61 G(+1)、62 C(0)、63 F(−1)、64 B♭(−2)、65–88 C(0)**（不是 v2 曾写的 1–62 C / 63–66 F / 67–88 C）。修复前 `aiaomr_fixed` 的 skeleton `meta.key = {fifths: −1}`、`meta.key_changes = []`（首个可读调号 bar 63 被当成全曲初始），assemble 对全部小节取 `effective_key = −1`；重评 GP5：102 个 pitch FN/FP = 99 个 B→B♭（47→46 ×73、59→58 ×26）+ 3 个局部错误（bar 61 F♯→F ×2、bar 64 G→F♯ ×1）。修复 `b333d11d` 后 `meta.key = 0`、`key_changes = [63→−1, 67→0]`，但**仍漏系统内换调 61/62/64/65**；剩余 6 个 pitch FN/FP 中 **5 个是 key 时间线**（bar 61 +1 F♯→F ×2；bar 65 回 0 B→B♭ ×1；bar 66 仍 −1 B→B♭ ×2），只有 bar 64 的 1 个是 G♭/G 同谱位临时记号。节奏 115 对分账：3:2 连音 58（66,67,68,71,72）+ 5:4/6:4 连音 44（69,70）+ bar 14 符梁层级 6（stem2 `beam_layers`=2 应为 1；dot 4/4 正确，不是附点读错）+ bars 64–65 末拍双音拆分 2（不是 tuplet；5 拍/4800 ticks）+ 调号 5；bar 72 的 4 个 rests（320 vs 480）随 3:2 连带，不是独立 rest bug。修复使 strict .6991→.8225、Pitch .8426→.9907、Exact 33→77、Rest .9487 不变；结构 23 systems / 88 cells / 648 heads / 648 notes / 88 bars（GP5 8714→8718 B）。以上以独立审计为准；v2 的“bar 14 附点、64–72 tuplets/ties、4 个 accidental pitch bars”表述已废弃（详见 `data/manifest.json` 的 `conflicts_and_clarifications`）。

## 图 6（补充）｜速度—准确率参考

![图 6：gallery_without_tab 上各系统 strict Note Event F1 与 3 页墙钟时间（log x）散点图](figures/fig6_whiteout_runtime.png)

**图 6（补充）｜strict F1 vs 3 页墙钟（gallery_without_tab，log x）。**as-shipped 单轮：AIAOMR 3.17 s（`b333d11d`，total timings 3167 ms）、homr 59.24 s（17.95+20.49+20.80）、Audiveris 142.43 s（wrapper 含 JVM；逐页 44.52+49.47+46.72 = 140.71）、oemer 235.36 s（89.15+75.60+70.61；GPU 独占；输入 0.5× 300 dpi）、SMT-fp 1151.97 s（GPU 推理 331.12+406.60+414.25；与 oemer 共用 RTX 3060，**非干净**；同模型干净 staff_gallery 409.4 s）。硬件/运行时路径不同（CPU / Java / GPU），仅参考、不是受控效率结论；SMT-fp、oemer 为 OOD；按这些未归一化时间 AIAOMR 最快、homr strict F1 最高，不画 Pareto 前沿。

**表 3｜耗时口径（as-shipped；非受控效率比较）**

| 系统 | 3 页 wall (s) | 口径 / 备注 |
| --- | ---: | --- |
| AIAOMR（pure staff） | 3.17 | `/wall_seconds` = 3.167 s；total timings 3167 ms；`b333d11d`；单轮 CPU |
| homr 0.7.0 | 59.24 | 17.95+20.49+20.80；pass-2 wrapper stopwatch；机器基本空闲 |
| Audiveris 5.11.0 | 142.43 | wrapper total（含 JVM 启动/退出）；逐页 44.52+49.47+46.72 = 140.71 |
| oemer 0.1.8 | 235.36 | 89.15+75.60+70.61；GPU 独占；输入 0.5×（2480×3508，300 dpi） |
| SMT-fp（union） | 1151.97 | GPU 推理 331.12+406.60+414.25（load 1.17 s）；与 oemer 争用 RTX 3060，**非干净** |

SMT 耗时与 oemer 争用同一张 RTX 3060；同模型在 staff_gallery 上的干净运行为 409.4 s。该图只作 as-shipped 参考：硬件/运行时路径不同（CPU / Java / GPU）、单轮、SMT 受 GPU 争用、oemer 输入 0.5×；不能写成受控效率结论，也不画 Pareto 前沿（按这些未归一化时间 AIAOMR 最快、homr strict F1 最高）。

## AIAOMR 扣分审计（独立审计；真实分数仍 .8225）

来源：`audit/aiaomr_deduction_audit.md` + `audit/`（`audit_events.py`、`audit_data.json`、`evidence.json`、`per_bar_aiaomr_keyfix.csv`；只读输入、独立实现）。复现总账：strict 533/115/115 = **.8225**；115 个错对中 **109 对是“音高对、时序错”**，只有 6 对音高错；错误只在 **11 个 bar**（14, 61, 64, 65, 66, 67, 68, 69, 70, 71, 72），其余 77 bar 全对；无跨 bar cascade；648/648 notes、88/88 音数、无漏/多音；rest F1 .9487 的 4 FN/4 FP 全部来自 bar 72。**真实输出仍是 .8225；以下反事实全部只是诊断上界**（假设该类错误被完美修复、无新错误、note 数不变），不是成绩或收益承诺。

**表 4｜AIAOMR strict 扣分互斥分账（115 FN=FP；A→E 累计反事实*）**

| 编号 | 主因 | 错对 (FN=FP) | bars（对数） | 累计 strict F1 上界* | 关键证据 / 备注 |
| --- | --- | ---: | --- | ---: | --- |
| A | 3:2 三连音未写 | 58 | 66(10), 67(12), 68(24), 71(4), 72(8) | .9120 | GP5 无 tuplet；同时修好 bar 72 4 rests → rest 1.0 |
| B | 5:4 / 6:4 连音未写 | 44 | 69(20), 70(24) | .9799 | A+B = 102 时序错（102/115 = 88.7%） |
| C | bar 14 符梁层级 | 6 | 14(6) | .9892 | stem2 `beam_layers`=2 应为 1；dot 4/4 正确，不是附点 |
| D | 调号时间线缺失 | 5 | 61(2), 65(1), 66(2) | .9969 | 剩余 6 pitch 中 5 个；bar61 +1、bar65 回 0、bar66 仍 −1 |
| E | 末拍双音拆到下一拍 | 2 | 64(1), 65(1) | 1.0000 | 非 tuplet；5 拍/4800 ticks；bar64 G♭/G 同谱位 flat、bar65 onset |
| — | **合计** | **115** | 11 bars | — | 115 = 58 + 44 + 6 + 5 + 2 |

* 累计反事实按 A→E 顺序“完美修复”：每对 = 1/648 ≈ +.001543，等计数下 F1 = (533+x)/648；真实 .8225。单项仅修上界：A .9120、B .8904、C .8318、D 当前时序只 +3 → .8272、E .8241；所有时序 oracle（pitch 不动）也只有 .9907（= pitch-bar 上限）。逐 bar 表与证据见 `audit_aiaomr/per_bar_aiaomr_keyfix.csv` / `evidence.json`。

**表 5｜relaxed matching F1（AIAOMR keyfix；独立审计 §2.3）**

| Relaxed 口径 | TP / FP / FN | F1 | 相对 strict 救回 |
| --- | ---: | ---: | ---: |
| strict `(bar,onset,ticks,pitch)` | 533 / 115 / 115 | .8225 | — |
| 忽略 duration `(bar,onset,pitch)` | 542 / 106 / 106 | .8364 | +9 |
| 忽略 onset `(bar,ticks,pitch)` | 540 / 108 / 108 | .8333 | +7 |
| 忽略 pitch `(bar,onset,ticks)` | 536 / 112 / 112 | .8272 | +3 |
| bar+pitch `(bar,pitch)` | 642 / 6 / 6 | .9907 | +109 |
| pitch+ticks（无 bar，发布口径） | 541 / 107 / 107 | .8349 | 比上行多 1 个跨 bar 配对 |

只放宽 duration 或 onset 都只到 .833–.836（93/115 是 duration+onset 同时错）；只忽略 pitch 仅 .8272 → pitch 不是瓶颈；bar+pitch .9907 是“节奏全修好、pitch 不动”的天花板。

**表 6｜AIAOMR keyfix vs homr（gallery_without_tab；独立审计 §6）**

| 指标 | AIAOMR keyfix（pure staff） | homr 0.7.0 |
| --- | --- | --- |
| strict TP/FP/FN / F1 | 533/115/115 · .8225 | 596/51/52 · .9205 |
| pitch+bar | 642/6/6 · .9907 | 639/8/9 · .9869 |
| ignore duration / ignore onset / ignore pitch | .8364 / .8333 / .8272 | .9236 / .9344 / .9375 |
| rest | 74/4/4 · .9487 | 78/0/0 · 1.0 |
| exact bars / same ticks / same count | 77 / 78 / 88 | 79 / 75 / 87 |
| pred notes / truth | 648/648 | 647/648 |

- **AIAOMR 比 homr 多 63 个 FN**（596−533）：**+58**（3:2 连音）+ **+10**（bar 14 的 6 + bar 61 的 2 + bar 65 的 2）**−5**（homr 独有的 pitch 错：bars 9/55/75/81/82）。
- **homr 的错：**3:2 基本做对（bars 67/68/71/72 全对；bar 66 时值对、仅 2 个 pitch 错）、bar 14 也 exact；只错 5:4/6:4（bars 69/70，44 对）+ 7 个 pitch 错对（bars 9, 55, 66×2, 75, 81, 82；bar 70 的 1 个 pitch 并入 24 对）+ bar 64 漏 1 音（52 FN / 51 FP）。
- AIAOMR pitch .9907 > homr .9869（6 vs 9 个 pitch FN），但节奏差距压倒性。AIAOMR 错而 homr 对的 bars：14, 61, 65, 67, 68, 71, 72；homr 错而 AIAOMR 对的 bars：9, 55, 75, 81, 82；both 错：64, 66, 69, 70。
- 结构/覆盖无差：AIAOMR 648 notes / 88 bars，homr 647 notes / 88 bars；差距完全在事件级时值，不是漏小节或整体崩坏。AIAOMR 的 pitch 略高但 strict 低 .0980。

**表 7｜纯 staff（keyfix）vs TAB-assisted（staff_gallery；独立审计 §7）**

| 指标 | pure staff（keyfix） | TAB-assisted | 差 |
| --- | --- | --- | --- |
| strict TP/FP/FN / F1 | 533/115/115 · .8225 | 538/112/110 · .8290 | TP −5 / FP +3 / FN +5 / F1 −.0064 |
| pitch+bar | 642/6/6 · .9907 | 648/2/0 · .9985 | TAB 多 2 FP（bars 64/65） |
| rest | 74/4/4 · .9487 | 74/4/4 · .9487 | 相同 |
| exact bars | 77/88 | 78/88 | 差 bar 61 |
| same ticks | 78/88 | 78/88 | 相同（10 bars） |
| same note count | 88/88 | 86/88 | TAB 在 64/65 多 1 音/bar |
| pred notes / truth | 648/648 | 650/648 | TAB +2 notes |

- **错 bar 集合：**pure 只多 bar 61（11 vs 10 个）；bars 64/65 两条路径都错（都 5 拍 / 4800 ticks）——TAB 写出全部 8 个真值音 + 1 个重复音 FP，pure 则是 pitch/onset 错 + FN。
- **事件/TP 口径：**pure 比 TAB 少 **5 个 TP**（bar 61 的 2 + bar 64 的 1 + bar 65 的 2）、多 3 个 FP；F1 .829→.8225。若只差 bar 61，pure 会是 TP 536/FP 114/FN 112 = .8259；实际 .8225 差在 bars 64/65 的错法。
- **同一批节奏问题：**10 个总 ticks 错 bar 相同（14、64–72）；110 个节奏错对（bar 14 的 6 + bars 66–72 的 104）完全同源、TAB 也全错。TAB 的 .829 不是“节奏已好”的基线（TAB 的 66–72 全部是 pitch-correct 时序错）；起点高是因为品位绕过 pitch 且 chords 64/65 多写 1 个重复音。

### 修复优先级（独立审计 §8；收益均为反事实诊断上界，真实 .8225）

1. **P0｜3:2 tuplet 识别/写出**（8th/16th/quarter；320/160/640）：**58 对**（66:10, 67:12, 68:24, 71:4, 72:8）→ 累计 **.9120**；同时修好 bar 72 的 4 rests → rest 1.0。单项最大，先做。
2. **P1｜5:4 / 6:4 tuplet**（bar 69 的 20、bar 70 的 24）：**44 对** → 累计 **.9799**（A+B 后远超 homr .9205）；与 P0 同一 tuplet 通路。
3. **P2｜bar 14 符梁层级**：检查 stem2 的 `beam_layers`（2→1）与附点联合；**不要改 dot 检测器**（dots 4/4 正确）→ **6 对** → .9892。
4. **P3｜调号时间线补全**：system 内 mid-system key / 还原号（bar 61 +1、bar 62 0、bar 64 −2、bar 65 0）；**不是 4 个 accidental scope** → **5 对** → .9969。
5. **P4｜末拍双音/符干漏检/拆分**（bars 64–65 的 `{54,55}`；head6 无符干 → 默认四分；bar 64 同谱位 G♭/G 归属）→ **2 对** → 1.0000。
6. **低收益 / 不要动：**单独修 pitch 仅 +3（当前时序 .8272）；不要写 bar 72 rest 特判（随 P0 恢复）；不要改附点检测器；不要修 note 数/结构覆盖（648/648、88/88）。

**结论：主因 = 连音时值（A+B 102/115 = 88.7%）**；其次 bar 14 符梁层级（6）与调号时间线（5）；真实 strict 仍 **.8225**，以上反事实均为诊断上界。若只做一件事：P0 的 3:2（单项上界 .9120，且顺带 rest 1.0）；若目标超过 homr，P0+P1 累计上界 .9799。

## 口径（主单元 gallery_without_tab）

- **数据与 truth：**`assessment/P/bass/gallery_without_tab` = `staff_gallery` 的 3 页原图（4960×7015），TAB 整行白掉；truth `truth/staff_symbols_truth.json` 与 `staff_gallery` 字节相同（sha256 `05c3ef1e…300c71`，完整值见 `whiteout_metrics_check.json`；88 bars / 648 notes / 78 rests）；由 GP8 源派生，非独立人工标注。960 tick = 四分音符。AIAOMR 的纯 staff 输入是**整页白掉 TAB**（不是 23 条裁剪 strips；旧 v1 的 strips 对照只在附录 A）。
- **指标：**strict Note Event F1 = `(bar, onset_ticks, duration_ticks, written_midi_pitch)` 多重集；Pitch-match F1 = `(bar, pitch)`；Rest Event F1 = `(bar, onset_ticks, duration_ticks)`；Exact bars = 该小节音符 `(onset, ticks, pitch)` 多重集与小节总 ticks 均等于 truth（不单独比 rest）。逐小节“全对”即 `bars_exact_event`。
- **小节映射：**AIAOMR GP5 measure i ↔ truth bar i（同 `eval_whiteout_aiaomr_keyfix.py` / `measure_events.evaluate()`）；homr、Audiveris、oemer 页内顺序（page p measure i → 页起始 bar + i，PAGE_RANGES 22/35/31）；SMT-fp 用 barline-trusting、页内顺序，溢出小节计 FP（46 小节）；oemer 缺小节 FN、多出小节计 FP（62 小节）。无任何 truth 辅助对齐进入主表。
- **SMT-fp 主口径 = union：**`gallery_without_tab_smt.md` §0 建议 union（两 staff 全部检出音符，701 notes = staff1 314 + staff2 387），因为本次 2-staff 输出损坏、staff2-only 会人为丢掉 314 个音；`staff2_barline_trusting` 备选（387 notes；strict .0406 / Pitch .1565 / Rest 0.0 / Exact 2/88）保留在 `smt_events.json.summary` 与 `data/whiteout_metrics.json` 的 `diagnostics.staff2_only`。注意 `smt_events.json` 的**顶层字段是 staff2 口径**，union 在 `summary.union_barline_trusting`；本报告主表取 union。
- **oemer 输入：**唯一缩放输入——4960×7015 → LANCZOS ×0.5 → 2480×3508（300 dpi），整页不裁；其余系统原图。oemer content-only（忽略 bar）pitch-only .8920、pitch+duration .7234、duration-only .7816；DP 对齐诊断 strict .3840 / Pitch .6384 仅归因，不进主表。
- **排除的 oracle / 诊断值（不进主表）：**SMT-fp staff2 + pitch-DP strict .1043 / Pitch .3246、strict-DP .0715；oemer truth-assisted DP strict .3840 / Pitch .6384；oemer content-only（上述）；旧 staff_gallery 的 SMT oracle .4161 / oemer DP .3501 等见附录 A / `archive/`。
- **冲突与核对：**① before 的 102 个 pitch 错误 = 99 B→B♭ + 3 局部错误（重算；keyfix.md 旧表述 102/102 B→B♭，F1 不变）；② SMT 顶层 staff2 vs 主表 union（见上）；③ GP5 bytes：before 8714、after 8718；④ AIAOMR 耗时：`wall_seconds` 3.167 s = total timings 3167 ms；⑤ truth 与旧单元字节相同；⑥ 独立审计更正 v2 根因：真实 key 时间线为 bar 61 +1 / 62 0 / 63 −1 / 64 −2 / 65–88 0；after keyfix 只记 [63→−1, 67→0]，仍漏系统内 61/62/64/65；剩余 6 pitch 中 5 个 key + 1 个 bar 64 G♭/G；节奏 115 = 58+44+6+5+2；v2 的“1–62 C / 63–66 F / 67–88 C”“bar 14 附点”“bars 64–72 tuplets”均已更正（audit §9.2）。

## 限制

1. **主单元同页、同纯 staff 输入、全 staff-only**（AIAOMR 这次不再用 TAB）：比旧的“AIAOMR 用 TAB、其余 staff-only”更接近同信息量；但仍非通用 OMR：只有 3 页、GP8 合成/派生域、truth 非独立人工标注、单轮、无 CI、无 matched-coverage 曲线。
2. **SMT-fp / oemer 是 OOD 且小节切分失败：**SMT 46 小节 vs 88（5/20/21；2-staff 输出损坏，主表 union，含 314 个 staff1 音）；oemer 62 vs 88（18/20/24；输入 0.5× 300 dpi）。它们的低 strict 主要反映结构/对齐失败，不是音符识别上限：oemer content-only pitch-only .8920；SMT 与旧含 TAB 输入相比还出现自回归重复退化（.2564→.0638 union）。
3. **AIAOMR 剩余误差不是符头识别：**heads 648/648、notes 648/648、88/88 小节音符数相同；pitch 仅 6 个 FN/FP（5 个 key 时间线：bar 61/65/66；1 个 bar 64 G♭/G 临时记号）；与 homr 的 strict 差距（.8225 vs .9205）主因是连音时值：3:2 58 + 5:4/6:4 44 = 102/115（88.7%），加 bar 14 符梁层级 6、调号 5、末拍 dyad 2；bar 72 的 4 rests 随 3:2 连带。调号时间线修复不改变时值/节奏问题。
4. **homr 也不是满：**strict 错 9 小节（9, 55, 64, 66, 69, 70, 75, 81, 82）：tuplet 节奏为主（其日志 `Removing tuplets`），另 bars 9/55/66/81/82 有半音/全音音高错；Rest 78/78 全对、79/88 exact bars。
5. **耗时是 as-shipped、单轮、异构硬件：**SMT 与 oemer 共用 RTX 3060（1151.97 s 非干净；同模型干净 staff_gallery 409.4 s）；oemer 输入 0.5× 300 dpi；Audiveris wrapper 含 JVM；AIAOMR 3.17 s 是 total timings 3167 ms。不可作受控效率结论、不画 Pareto。
6. **副单元 staff_gallery 与主单元不是同一输入：**AIAOMR 旧表是 TAB-assisted；homr 旧 page 3 为 37 vs 31（本次已消失）；SMT 旧表主口径是 staff2（.2570 与 union .2564 仅差 .0006）、主单元是 union；oemer 旧输入 300dpi 裁/白方式不同。附录 A 仅作历史对照，不作主结论。
7. **V 视频帧、其它语言/印刷体、真实扫描倾斜/噪声、多轮 CI、独立人工 truth、matched-coverage 均未验证**；调号修复仅覆盖 skeleton→assemble 的 key timeline（`b333d11d`），其它阈值/模型未改；旧 gallery TAB 回归（`regress_keyfix`）88 cells / 648 heads / exit 0（见 keyfix md §3）。

## 复现命令

本报告生成链（repo 根目录，`.venv`）：

```powershell
# 1) extract + verify whiteout metrics (before/after re-eval)
.venv\Scripts\python.exe `
  build\tmp\bench_final\extract_whiteout_metrics.py
# 2) primary figures fig4-fig6 (2x PNG + SVG) + bbox check
.venv\Scripts\python.exe `
  build\tmp\omr_benchmark\final\make_figures_whiteout.py
# 3) report.md / report.html / manifest.json
.venv\Scripts\python.exe `
  build\tmp\omr_benchmark\final\build_report.py
# 4) deliverables / links / embedded images / hashes
.venv\Scripts\python.exe `
  build\tmp\bench_final\verify_deliverables.py
# 5) independent deduction audit (read-only inputs; writes audit_aiaomr/ only)
.venv\Scripts\python.exe `
  build\tmp\omr_benchmark\audit_aiaomr\audit_events.py
```

原始测量（完整 version pin / 环境见各源报告）：

- **AIAOMR keyfix：**`aiaomr run --rows staff --strings 4`（输入 `assessment/P/bass/gallery_without_tab/images`，输出到 `build/tmp/gallery_without_tab_bench/` 下 `aiaomr_keyfix`；完整参数见 `gallery_without_tab_aiaomr_keyfix.md` §4；commit `b333d11d`；before 为 `aiaomr_fixed`）；评估 `eval_whiteout_aiaomr_keyfix.py` / `analyze_whiteout_keyfix.py`。
- **homr / Audiveris：**`homr.exe page_00X.png`（3 页各起进程，cwd 页目录）；Audiveris 命令（`maxPixelCount=200000000` 放开）见 `gallery_without_tab_staff_baselines.md`；评估 `gallery_without_tab_staff_eval.py`。
- **SMT-fp：**在 `build\tmp\omr_envs\SMT` 用其 venv 跑 `build\tmp\gallery_without_tab_bench\smt\run_smt.py` → 再跑 `gallery_without_tab_smt_eval.py`（`gallery_without_tab_smt.md` §1）。
- **oemer：**按 `gallery_without_tab_oemer.md` §2 用 `oemer.exe ... --save-cache --without-deskew` 三页串行 → `eval_oemer.py`。
- **旧 staff_gallery（附录）：**`run_pure_systems.ps1`、`eval_pure_ai10.py`、`gallery_latest_eval` 等见 `archive/report_staff_gallery_v1.md` 及 `pure_staff_fix2.md` / `smt_fix.md` / `oemer_fix.md`。

## 产物与溯源

- `data/manifest.json`（v3）：主/副单元全部数字 → 源文件 + pointer/where；6 张图 → 生成命令 / 输入字段 / 哈希；含冲突、审计更正与澄清。
- `audit/aiaomr_deduction_audit.md` + `audit/`（独立审计；只读输入）：A–E 分账、relaxed、homr/TAB 对比、反事实与优先级；本报告“AIAOMR 扣分审计”小节全部数字来自 `audit_data.json` / audit 报告；manifest 的 `audit` 块逐项列出源与 pointer。
- `data/whiteout_metrics.json`（主单元 canonical 快照；每个数值带 `file` / `pointer`）；`build/tmp/bench_final/whiteout_metrics_check.json`：before/after 重评、pitch 99+3、key timeline、结构、F1 重算等全部检查。
- `data/metrics_staff_gallery.json`（旧 staff_gallery canonical 快照，附录）；`build/tmp/bench_final/metrics_check.json`、`gallery_latest_eval.json`。
- `data/qa_notes.md`、`data/design_audit.md`（含新图 read_image / bbox / design_audit 记录）；`data/figure_layout_check.json`、`data/whiteout_figure_layout_check.json`；`qa/` 截图在 `build/tmp/omr_benchmark/final/qa/`。
- 图（2x PNG 220 dpi + SVG）：主图 `figures/fig4_whiteout_five_system.{png,svg}`、`figures/fig5_whiteout_aiaomr.{png,svg}`、`figures/fig6_whiteout_runtime.{png,svg}`；附录旧图 `fig1_five_system.*`、`fig2_aiaomr_pure_staff.*`、`fig3_runtime_accuracy.*`（未改动）。
- `archive/`：v1 报告（`report_staff_gallery_v1.md/html`）、v1 manifest、v1 QA 与 v1 build_report 脚本，供对照；`build/tmp/bench_final/verify_deliverables.py` 做断链/内嵌图/哈希/关键数字检查。

## 附录 A｜staff_gallery（含 TAB）对照（secondary；旧图/旧表保留）

以下为 v1 的 `staff_gallery`（原图含 TAB、AIAOMR 为 TAB-assisted）结果，仅作历史对照；主结论以 图 4–6 / 表 1–7 为准。旧版的冲突处理：`report_five.md` 的 SMT 0.0459 / 0.5377 与“oemer 未完成”已被 `smt_fix`（.2570/.5269/.1299/15 of 88）与 `oemer_fix`（.0693/.3672/0/0 of 88）取代；AIAOMR 旧五方表（.8290/.9985/.9487/78）来自 `events.json`（`22c5bcc5`），`f04b8589` 的 gallery GP5 同口径重评一致。

### 图 1 与表 A1｜staff_gallery 五方

![图 1：staff_gallery 五方 strict、Pitch、Rest、Exact bars 对比（secondary）](figures/fig1_five_system.png)

**图 1｜五方对照（staff_gallery，含 TAB；secondary）。**● strict Note Event F1 = `(bar, onset, duration, written pitch)` 多重集；◇ Pitch-match F1 = `(bar, pitch)`；■ Rest Event F1 = `(bar, onset, duration)`；● Exact bars = 该小节全部音符事件与小节总 ticks 均与 truth 一致（n/88）。同一 truth、同一口径；行按 strict F1 降序。**四条限制：**① AIAOMR 用 TAB（其余 4 方仅 staff）；② SMT-fp（钢琴 grandstaff 模型）与 oemer（bass-only 300 dpi）为 OOD，且小节切分失败（SMT 74 小节 vs 88、oemer 66 vs 88）；③ homr page 3 输出 37 小节 vs truth 31（总 94 vs 88；page 1–2 strict F1 = 0.995）；④ truth 由 GP8 源派生，非独立人工标注。oracle / truth-assisted DP 对齐值不进入本图。

**表 A1｜staff_gallery 五方端到端（旧五方表；AIAOMR 为 TAB-assisted）**

| 系统（输入） | strict F1 | Pitch F1 | Rest F1 | 逐小节全对 | pred notes | 3 页耗时 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| AIAOMR（TAB-assisted） | 0.8290 | 0.9985 | 0.9487 | 78/88 | 650 | 4.0 s |
| homr 0.7.0（staff-only） | 0.6441 | 0.7225 | 0.9231 | 60/88 | 653 | 71.5 s |
| SMT-fp（staff-only；**OOD**） | 0.2570 | 0.5269 | 0.1299 | 15/88 | 597 | 409.4 s（GPU） |
| Audiveris 5.11.0（staff-only） | 0.2469 | 0.7738 | 0.5315 | 40/88 | 559 | 313 s |
| oemer 0.1.8（staff-only；**OOD**） | 0.0693 | 0.3672 | 0.0000 | 0/88 | 621 | 218.6 s（冷跑估计） |

旧表耗时 as-shipped：AIAOMR 4.0 s = `22c5bcc5` TAB-assisted assessment 墙钟（未在 `f04b8589` 重测）；homr 71.47 s；Audiveris 313 s；SMT-fp 409.4 s = GPU 推理 161.5+105.7+142.2；oemer 218.6 s = 冷跑估计 73.6+71.2+73.8。预测小节数：SMT-fp 74/88、oemer 66/88、homr 94/88。旧 oracle 诊断（不进主表）：SMT pitch-DP .4161/.6892、strict-DP .3839；oemer DP .3501；oemer content-only pitch-only .8558 / pitch+duration .7029；homr pitch+duration .9301。

### 图 2 与表 A2｜AIAOMR 23 条纯 staff 条带 vs gallery（v1；已被整页主结果取代）

![图 2：AIAOMR 纯 staff 条带与 gallery 的事件指标及结构完整度对比（secondary）](figures/fig2_aiaomr_pure_staff.png)

**图 2｜AIAOMR 23 条单系统纯 staff 条带 vs gallery（staff_gallery；secondary）。**实心 = gallery（TAB-assisted，`f04b8589` 回归 GP5），空心 = pure staff（无 TAB，`f04b8589`，23 条单系统条带）。左：四项事件指标（Exact bars 以 n/88 标注）；右：纯 staff 识别与写出完整度（noteheads 648/648、cells 23/23、GP5 23/23）。**限制：**纯 staff 输入是 23 条预裁单系统条带（`systems_clean4`；非整页），与 gallery 整页 + TAB 的信息/版式不同；本图是 v1 的条带对照，已被 图 4/图 5 的整页纯 staff 结果（主结果）取代。其余差距在节奏/时值/tie 而非符头：`pred_notes` 593 vs 648、49/88 小节全对（82/88 音符数相同）、`pred_rests` 84 vs 78。gallery 列为同口径重评结果，与五方表（`events.json`，`22c5bcc5`）一致；truth 同为 GP8 派生、非人工。

**表 A2｜staff_gallery：gallery（TAB）与 23 条纯 staff 条带（v1；条带不是整页）**

| 指标 | gallery（TAB-assisted） | pure staff（无 TAB，23 条条带） |
| --- | --- | --- |
| noteheads（识别） | 648/648 | 648/648 |
| cells / systems | 88/88 bars | 23/23 systems（88/88 bar cells） |
| GP5 写出 | exit 0（8710 B） | 23/23（exit 0） |
| strict Note Event F1 | 0.8290 | 0.5077 |
| Pitch-match F1 | 0.9985 | 0.9492 |
| Rest Event F1 | 0.9487 | 0.8025 |
| Exact bars | 78/88 | 49/88 |
| pred_notes / pred_rests | 650 / 78 | 593 / 84 |

`systems_clean4` 23 条单系统条带：heads 648/648、cells 23/23（88/88 bar cells）、GP5 23/23；strict .5077 / Pitch .9492 / Rest .8025 / Exact 49/88。该对照不是整页输入；整页纯 staff 结果见主结果 图 4/图 5（keyfix 后 strict .8225）。

### 图 3｜staff_gallery 耗时参考（v1）

![图 3：staff_gallery 上各系统 strict F1 与 3 页墙钟时间（log x）散点图（secondary）](figures/fig3_runtime_accuracy.png)

**图 3（补充，staff_gallery）｜strict F1 vs 3 页墙钟（log x）。**时间为 as-shipped 单轮 3 页运行：AIAOMR 4.0 s（`22c5bcc5` assessment、TAB-assisted，未在 `f04b8589` 重测）、homr 71.47 s、Audiveris 313 s、SMT-fp 409.4 s（GPU 推理 161.5+105.7+142.2）、oemer 218.6 s（冷跑估计 73.6+71.2+73.8；page 1 在 `get_key` 崩后带缓存完成）。硬件/运行时路径不同（CPU / Java / GPU），仅作参考、不是受控效率结论；SMT-fp、oemer 为 OOD。按这些未归一化时间，AIAOMR 同时最快且 strict F1 最高，因此不画 Pareto 前沿。

旧版视觉/口径 QA 记录保留在 `archive/qa_notes_staff_gallery_v1.md` / `archive/design_audit_staff_gallery_v1.md`；旧图文件未重绘（sha256 不变，见 manifest）。

---

task-51 · 主单元 gallery_without_tab · 生成脚本 `build/tmp/omr_benchmark/final/build_report.py`（v3）· 独立审计更正 fig5/report 根因；真实分数仍 .8225，反事实仅诊断上界；所有数值来自真实运行与源 JSON，未编造或外推。
