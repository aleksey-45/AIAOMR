# 真实页 key 字形 vs 临时号/休止/符头/拍号——测量证据（CP5-C / task-28）

日期：2026-12-24。角色：eval-metrics（CP5-C dev 测量）。基线：master `787ad1f3`（lead 同步 `baseline-20261224-cp6`；skeleton/meta 未变）。状态：初测阈值已先发 `clef-key`（task-29）与 lead；本报告为完整样本/方法/边界记录。

**范围与不改项**：只读 `build/tmp/seq_probe`（9 单元 skeleton+purified）、`assessment/P/*/*/expected`、night/tenshi 既有 purified+skeleton 对照、T01/B1 模板原型；只写 `tools/real_signature_measure.py`、`build/tmp/real_sig_study/**`、本报告。未改产品代码/模板/truth/expected/assessment 原图，未 build，未提交；真实裁片只作 dev 测量/目视，**不进入任何模板或验证集资产**。

## 1. 产物与复算

- 工具：[`tools/real_signature_measure.py`](../../../tools/real_signature_measure.py)（dev-only；Pillow/numpy/cv2；只是测量/汇总，不 import 产品链）。
- 输出：`build/tmp/real_sig_study/real_signature_measure.json`（完整记录，含每候选右缘组件、模板分、true cluster、header runs）、`build/tmp/real_sig_study/key_candidates.csv`（60 行候选表）、`build/tmp/real_sig_study/preview/*.png`（目视裁片）。
- 运行：`$env:PYTHONPATH="python"; .venv\Scripts\python.exe tools\real_signature_measure.py`
- 实跑输出：`units=9 candidates=60 true_sources=2 header_scans=5`；写出 JSON 与 CSV。

方法（全部可复算）：
1. skeleton `meta.signature_glyphs` 中 `kind=key, confidence>=0.5` 的接受 glyph 作为“假 key 候选”（这 9 单元 expected `key_changes=[]`；初始 expected key 除 parade +2 外均 0，因此这些接受候选全是假 key）。坐标直接用 skeleton box（页面像素；skeleton 坐标基准=purified 像素）。
2. glyph tight-ink bbox：purified 灰度 `<160` 的 ink；量宽/高（÷`system.deg`，即行距单位，下面简写 deg）、fill、bbox 中心相对 top staff line 的偏移（÷该 staff 相邻行距）。**注意**：tight-ink 右缘与 skeleton box 右缘可能差若干 px（box padding）；例如 eternal m31 box x1=236→content 约 0.03deg，而 tight-ink→head 为 0.34deg。下表统一用 tight-ink。
3. 右缘组件：glyph tight 右缘右侧 11deg、staff 带内；清掉 5 条 staff line 行 ±2px；闭运算 5×3 修补被谱线切开的符头；连通域（area≥20px）；按 `gap=(comp.x0−gx1)/deg` 排序。
4. head-like 过滤（本报告固定）：宽 0.75–1.40deg、高 0.40–1.15deg、`|dy=(comp_center_y−glyph_center_y)/deg|≤0.65`、fill≥0.25；取 gap 最小者。宽上限 1.40 是为排除 time 数字上半片（约 1.7deg 宽）。`attached`=head-like 且 gap≤1.2deg。
5. 模板参考分：T01 key 原型 `sharp_0/flat_0,flat_1/natural_0,natural_1` 与 B1 rest 原型 `quarter_rest_mean_0/1/eighth_rest_mean_0/1`（128 canonical PNG）；candidate 清线后 tight-crop→等比缩到 112 居中 128；与原型做 1px 容差 binary F1（precision/recall 的调和平均），同 kind 取 max。它是**简化参考分，不是 C++ 内核数值**；不据此直接改生产阈值。
6. true key cluster：night `staff_fixtures/P/night_dancer`（27 keys，2♭）与 tenshi `t21_probe/tenshi_ni_fureta_yo` skeleton + `purify_perf_next/validate/base/tenshi_ni_fureta_yo/dump/purify`（33 keys，2♭）。这些都是 skeleton `kind=key` 的整簇 box（两个 flat 合在一个 box），不是单个字形。go_go/parade 真调号用 header 列 run 扫描单独量（它们未被接受为 key glyph）。
7. header run：从 clef box x1 左 1.5deg 起、向右 18deg、staff 带内清线；按列 ink≥2 的连续列区间合并成 run（宽/高/bbox 中心偏移）。这不是分类器；用来量可见 key/time 簇的边界。go_go 的 skeleton system `page` 为 0-based，page 文件=`page+1`（p1s1→page_001，p2s10→page_002）。

## 2. 样本与 actual/expected 对照

`seq_probe` 9 单元（expected 来自 `assessment/P/<instrument>/<unit>/expected/skeleton.json`；actual 为当前 T21 revert build dump）：

| unit | expected key（初始/变化） | actual key（初始/changes） | expected time | actual time | accepted key glyphs |
|---|---|---|---|---|---|
| aitsura_zenin_dousoukai | 0；[] | +1；[] | 1:4/4 | [] | 16 |
| black_shout | 0；[] | +1；[] | 1:4/4 | 1:4/4 | 1 |
| doukoukai | 0；[] | +1；[] | 1:4/4 | 1:4/4 | 10 |
| eternal_flame | 0；[] | +1；[] | 1:4/4 | 1:4/4 | 2 |
| moujiki_natsu | 0 (major=false)；[] | None；[] | 1:4/4 | 1:4/4 | 0 |
| parade_yorushika | +2；[] | None；[] | 1:4/4 | [] | 0 |
| seiza_ni_naretara | 0；[] | +1；changes (98,+2),(106,+1) | 1:4/4,108:2/4,109:4/4 | 1:4/4,61:11/4,109:4/4 | 13 |
| tenkyuu | 0；[] | −1；[] | 1:4/4 | 1:4/4 | 9 |
| yuushinron | 0；[] | +1；[] | 1:4/4 | 1:4/4 | 9 |

- 接受 key 候选合计 **60**（全部 conf=1.0）：aitsura 16、black 1、doukoukai 10、eternal 2、seiza 13、tenkyuu 9、yuushinron 9；moujiki/parade 无接受候选。60 个全部是假 key（expected changes=[]）。
- 60 假 key 形态：**58 个单字形紧跟同-y head-like**；**1 个宽 cluster**（seiza m98，w7.033deg，含 notehead）；**1 个 rest**（black m153，quarter rest）。58 attached 中：模板 top sharp 49、flat 9；hollow fill≤0.55 计 **31**、solid fill≥0.65 计 **27**（其余无，58=31+27）。
- true key cluster：**60 个 skeleton 整簇**（night 27 + tenshi 33；2♭）；另 **3 个 header-run 真簇**（go_go p1s1 4♭、go_go p2s10 2♯、parade 2♯）= 63 个 true 簇样本（但后者不是 classifier 接受样本，仅图像测量）。

## 3. 真实 key cluster（正例）测量

### 3.1 night / tenshi（skeleton key box，2♭）

| 来源 | n | 宽 deg（min/med/max） | 高 deg | top line 以上 deg | top line 以下 deg | key→同-y head-like gap deg | 无 head-like |
|---|---|---|---|---|---|---|---|
| night_dancer | 27 | 1.900 / 1.900 / 1.900 | 3.867–3.900 | 0.233–0.267 | 3.633–3.667 | 2.367 / 2.400 / 3.533（n=20） | 7 |
| tenshi_ni_fureta_yo | 33 | 1.892 / 1.946 / 1.946 | 3.842–4.000 | 0.211–0.270 | 3.632–3.784 | 2.432 / 2.703 / 6.270（n=20） | 13 |

- key→time（仅首个系统有 time glyph 的样本）：night gap=0.967deg、dy=0.283deg；tenshi gap=1.027、dy=0.270。
- 真 key→同-y head-like gap **min 2.367（night）/ 2.432（tenshi）**；对应 gap/cluster_width ≥1.25。多数系统（7/27、13/33）在右 11deg 窗口内根本没有同-y head-like（下一内容不是同-y 符头或超出窗口）。
- 关键：若不做 head 宽上限/先排除 time，time 数字上半片（night 1.70×0.80deg, fill≈0.51, dy≈−0.22；tenshi 1.68×0.70）会被误当 head，把 true min gap 压到 0.967/1.027。head 宽上限 1.40deg 后恢复 min 2.37/2.43。

### 3.2 go_go / parade（header runs；可见真簇）

| 样本 | key runs（px） | key cluster | time run | key→time gap | 备注 |
|---|---|---|---|---|---|
| go_go page1 sys1（初始 4♭，4/4） | flat runs x244–271、274–301、304–332、334–362（各 w0.90–0.93deg、h2.43–2.47、bbox off 2.47/0.98/2.98/1.47） | x244–362，w=3.57deg；纵向 above 0.233 / below 4.20deg；h=4.43deg | x381–433，w1.73deg，h3.83deg，center off2.02 | **0.633deg**（(381−362)/30）；dy≈0.04 | 4♭ bbox off 对应音位 3.0/1.5/3.5/2.0−0.52；clef box 过宽（x1=255 但实际 clef ink 到 229），scan 起点取 clef x1−1.5deg 仍覆盖首 flat x244 |
| go_go page2 sys10（printed 34，真 2♯） | F# x194–222（w0.93/h2.77/off1.02）、C# x227–255（w0.93/h2.77/off2.52） | x194–255，w=2.03deg；above≈0.37 / below≈3.91deg；h≈4.27deg | 无（该行不重印 time） | —；key→首内容 any-y gap≈0.70deg（run x276–293, dy−0.85，不是同-y head） | sharp bbox 中心≈音位 |
| parade page1 sys1（真 2♯ + 4/4） | 一个合并 run x259–318（w2.03deg，h4.34deg，center off1.74） | 2.03×4.34deg；above≈0.43 / below≈3.91deg | x348–399，w1.76deg，h3.86deg，center off2.02 | **1.034deg**（(348−318)/29）；dy=0.28 | 当前 actual key=None/time=[]，图像清楚可见 |
| night page1 sys1（验证 run 法） | x269–296、299–326（两 flat 分开；cluster 269–326 w1.90） | 与 skeleton box 一致 | x355–406，w1.70，h3.86 | 0.967deg；dy=0.28 | run 法与 skeleton box 对齐 |

- 真 key→time 汇总（4 例）：gap **0.633（go_go 4♭）、0.967（night 2♭）、1.027（tenshi 2♭）、1.034（parade 2♯）deg**；dy 0.04–0.28deg。2 符号簇宽 1.89–2.03deg；4♭ 簇宽 3.57deg。真簇 key→time 间隙是很紧的 0.6–1.0deg（不可把“gap 大”作为 key 的单独判据）。
- 真簇纵向范围：2♭/2♯ 约 above 0.21–0.43deg 到 below 3.63–3.91deg；4♭ above0.23 到 below4.20deg。

## 4. 假 key → accidental/head（负例）分布

58 个紧跟同-y head-like 的单字形候选（全 conf=1.0；expected state 为 C 大调/0）：

| 量 | min | median | max | n |
|---|---|---|---|---|
| glyph→head gap deg | **0.200** | 0.373 | **0.567** | 58 |
| gap / glyph_width | **0.200** | 0.408 | **0.608** | 58 |
| head dy deg | −0.017 | 0.085 | **0.533** | 58 |
| head width deg | 1.067 | 1.119 | **1.233** | 58 |
| head height deg | **0.400** | 0.833 | 0.862 | 58 |
| hollow head fill（≤0.55，n=31） | 0.335 | 0.436 | 0.481 | 31 |
| solid head fill（≥0.65，n=27） | 0.683 | 0.827 | 0.840 | 27 |

- head 的 dy 全部在 −0.02…+0.53deg；**多数假 key 的 dy 为正（+0.02…+0.53）**，真 cluster→同-y head 的 dy 为 −0.24…−0.18（night）或 −0.24…−0.21（tenshi）；但假里也有 dy=−0.017（eternal m31），且 dy 量级都小，**dy 单独不能做门**。
- 假 key 的 head 类型：hollow（空心头/被谱线切开的局部）与 solid（实心，常附 stem/beam 残段 at 同 x0、dy≈+1.5 或 −1…−3）都有；如 doukoukai m31 hollow head + 同 x0 的 stem 段 dy+1.51/+2.76；eternal m31 solid head + beam 5.97×0.92deg at gap1.39/dy−3.05。
- 关键分离：假 key→head gap **最大 0.567**、gap/w **最大 0.608**；真 key→head gap **最小 2.367/2.432**、gap/w **最小 1.25**。中间空带 0.567–2.367deg（约 1.8deg 宽）。

代表性样本：

| 样本 | box | glyph（w×h deg, fill, bbox off, type/score） | 同-y head-like | gap / gap_w / dy | 线位 |
|---|---|---|---|---|---|
| aitsura m18 | [240,3367,270,3446] | 1.00×2.60, fill.419, off3.433, sharp .833 / natural .688 | 1.17×0.83 fill.473 hollow | 0.500 / 0.50 / +0.083 | sharp order idx4=A#（off3.5） |
| aitsura m25 | [231,281,259,359] | 0.93×2.60, fill.443, off3.433, sharp .749 | 1.17×0.83 fill.830 solid | **0.567** / 0.61 / +0.083 | idx4=A# |
| eternal m31 | [207,2031,236,2114] | 0.98×2.81, fill.389, off2.525, sharp .838 / natural .703 | 1.19×0.81 fill.835 solid；同 x stem/beam 段（beam5.97×0.92@gap1.39,dy−3.05） | 0.339 / 0.35 / −0.017 | idx1=C#（off2.5） |
| doukoukai m31 | [207,2328,236,2411] | 0.98×2.81, fill.432, off2.017, sharp .915 / natural .793 | 1.12×0.85 fill.441 hollow；stem 同 x gap0.20 dy+1.51/+2.76 | 0.203 / 0.21 / +0.508 | idx3=D#（off2.0） |
| tenkyuu m19 | [279,4295,306,4368] | 0.92×2.48, fill.330, off2.492, flat .926 | 1.12×0.81 fill.452 hollow | 0.373 / 0.41 / +0.017 | flat idx0=B♭（bbox2.48，**合法首位**） |
| seiza m117 | [241,737,271,820] | 1.03×2.83, fill.418, off1.026, sharp .938 | 1.10×0.86 fill.420 hollow | 0.207 / 0.20 / +0.500 | sharp idx0=F#（off1.0，**合法首位**） |
| seiza m98 | [207,2805,418,2941] | **7.03×4.53**, fill.195, off1.593；top flat .197 | 含两个 head/符梁；box 右侧同-y comp gap2.767 | — | 宽簇，非单字形 |
| black m153 | [121,1839,137,1883] | 1.07×2.93, fill.452, off2.034；natural .664 | 无同-y head（最近同-y comp gap5.533/dy+0.50） | — | rest；非 sharp/natural 字形 |

注：aitsura m18 的简化模板参考分 top sharp .833、natural .688（T21 C++ 也按 sharp 接受为 +1）。lead 早前目视曾记为 ♮；若确实目视为 ♮，则是模板/分类歧义，不影响本轮 gap 门的证据（该样本 off3.433 非首位且 gap0.50）。**此样本的 sharp/natural 语义不用于定阈值。**

## 5. 线位/序位（bass clef；必须按真实 bbox 中心校正）

用 go_go 真调号标定（不要直接把 bbox 中心当音位）：

- **sharp**：bbox 中心≈音位。true 2♯：F# bbox off 1.02（音位1.0）、C# bbox off 2.52（音位2.5）。
- **flat**：bbox 中心≈音位−0.52deg。true 4♭：bbox off 2.47/0.98/2.98/1.47 ↔ 音位 3.0/1.5/3.5/2.0。
- 因此 bass 标准位（相对 top line，bbox 中心）：
  - sharp：[1.00(F#), 2.50(C#), 0.50(G#), 2.00(D#), 3.50(A#), 1.50(E#), 3.00(B#)]
  - flat：[2.48(B♭), 0.98(E♭), 2.98(A♭), 1.48(D♭), −0.02(G♭), 1.98(C♭), 0.48(F♭)]
  （treble 同表 pitch−0.52，工具也存了；但本批候选全是 bass。）

本批 58 个 attached 假 key 的 bbox offset 分布（工具 `attached_bbox_offset_bins`）：

| 模板 top kind | off 档 | n | 对应 |
|---|---|---|---|
| sharp | +3.5 | 12 | A#（第5个 sharp） |
| sharp | +2.0 | 27 | D#（第4个 sharp；black rest 单列未计） |
| sharp | +2.5 | 9 | C#（第2个 sharp） |
| sharp | +1.0 | 1 | F#（**首位**）：seiza m117 |
| flat | +2.5 | 9 | B♭（**首位**，tenkyuu m19/34/46/49/73/97/109/142/181） |

- C 大调（当前 key=0）若要判“新 key 的首个调号”，只允许 sharp idx0=F# 或 flat idx0=B♭：
  - **48/58（82.8%）attached 假 key 非首位**，位置/序位粗筛可先拒：sharp off2.0×27 + off2.5×9 + off3.5×12 = 48。
  - **10/58（17.2%）恰在合法首位**：tenkyuu 9 个 flat（B♭首位，gap0.367–0.400、dy+0.017…+0.05、hollow fill0.335–0.478）+ seiza m117 sharp（F#首位，gap0.207、dy0.500、hollow .420）。这 10 个**必须靠 gap/head 门拒**。
  - 另有：seiza m98 宽簇 7.03deg（不是首位，且模板分低、含符头）；black m153 rest（off2.034 落入 sharp +2.0 档但字形是 rest，未计入上表 48/58）。
- 结论：**位置/序位只能粗筛（82.8%），不能替代 gap 门**。在 go_go 4♭ 等已有调号状态下，首音临时号可能落在既有合法 flat 位（B♭/E♭/A♭/D♭），位置门可能完全放行——这正是需要 gap/head 主门的原因；go_go 逐 change 的候选 box 本轮未测（见 §8）。

## 6. rest vs key

唯一 confirmed rest 假 key：`black_shout m153 box [121,1839,137,1883]`（deg15）：

- 字形 16×44px → **1.067×2.933deg**，fill=.452，bbox off=2.034；无同-y head-like（最近同-y comp gap=5.533deg, dy+0.50；attached 门不会触发）。
- BLSME 参考分：quarter_rest **0.825**（q_0=.825，q_1=.754）、natural .664、sharp .604、flat .263、eighth_rest .403；rest_best−key_best = **+0.161**。
- 目视：preview `black_shout_m153.png` 框内确为 quarter rest（右侧另一 quarter rest 在约5.5deg外）。
- Tentative gate（仅单字形候选）：`rest_best≥0.80 且 key_best<0.80` → 判 rest、拒 key。**n=1**，且 true key 单字形没有被接受样本可作对照；先作参考，不建议当硬门直到有更多 rest 假 key 样本（尤其 eighth/半/全休止）验证。模板分是简化 F1、不是 C++ 内核分。

## 7. 宽 cluster（seiza m98）与真簇宽度

- seiza m98 box [207,2805,418,2941]：**7.033×4.533deg**，fill .195，模板 top flat .197（sharp .134、natural .042、quarter_rest .058、eighth .15；half/solid 见 JSON）；box 内含两个实心 notehead（例如 gap0.20/dy−1.05/1.17×0.83/fill.82）与符梁——是“连体多音符簇”误当 key 合计 +2，不是 key 字形。
- true 簇宽参照：2♭/2♯ 1.89–2.03deg；4♭ 3.57deg（go_go p1s1）。seiza 7.03deg 明显更宽。
- **不要只按绝对宽度设门**：没有 5–7 个升降号的真 key 样本；5♭/6♯ 等真簇可能 >4deg。更有依据的门是“簇含 notehead/符头组件（gap≈0 的 solid/hollow head 在 box 内）或 key 模板参考分 <0.30”；seiza 两者都满足（key 模板 max .197，含 head）。宽度 7.03 可作 hard guard 参考（真测得 max 3.57，差值 3.46deg），但**不能声称已验证 5+ 调号**。

## 8. 拍号与 header 观察（供 T29；本轮不做数字切分/阈值结论）

- **aitsura page1 sys1**：图像清楚印有 **4/4**。header runs：clef 残片 x188–201；**time 字形 run x218–270**，w1.42deg、h3.12deg、center off2.02；首内容（whole rest）run x325–357，gap≈0.47deg。但 skeleton 当前 `accepted time glyphs=0`、`time=[]`；`clef box [118,529,237,827]` 的 x1=237 **越过 time glyph 左缘218**（clef key box 过宽），疑为 time 候选被排除/切分失败。`time_uncertain`/`key_region_uncertain` warnings 存在。**T29 需先修 clef/time 分区，再谈 digit 切分。**
- **parade page1 sys1**：图像清楚印有 **2♯ + 4/4**；当前 key/time glyph 均无（key_unknown/time_unknown）。runs：key 合并 x259–318（2.03×4.34deg）、time x348–399（1.76×3.86deg）、key→time 1.034deg/dy0.28。真 2♯ 与 4/4 可见但整段被拒——不是 width/head 单点问题，是 header key/time 读取未产出候选。
- **seiza**：current time `[(1,4,4),(61,11,4),(109,4,4)]`；expected `[(1,4,4),(108,2,4),(109,4,4)]`。m61 time glyph box `[393,1683,431,1791]`（beats11/4）在 p3 s16 header 预览中落在音符/符梁内容区（不是拍号文字位置）；m108 2/4 未被接受。即 m61 多出 11/4 是内容误当 time，m108 2/4 缺失；需按 time 位置/音符排除与事件索引（display vs truth measure：expected 108 而 current 61，T21 报告亦提到显示格/truth 偏移；本轮按 skeleton measure 记录，未修对齐）。
- **go_go m43 额外 1/4**：本轮未对事件做因果测量（t21_probe 的 time glyph 仅 `(136, beats0, beat_type0)`，且 skeleton 坐标与当前 CP5 可能不同）；T29 处理。header scan 仅验证 go_go p1s1 的 4/4 run 存在（x381–433）。
- night/tenshi 已接受的 time（1 个/33 keys 中）与 key 的间隙测量见 §3.1；**key→time 0.63–1.03deg**，time 数字上半片 1.68–1.70deg 宽，必须在 head 过滤里被排除（head 宽上限 1.40deg 或先扣 time glyph）。

## 9. 建议门（初始、待 T29 实现与验证；不是生产 code 改动）

| 门 | 负例证据（假 key） | 正例证据（true key） | 建议初值 | margin / 样本 | 置信 |
|---|---|---|---|---|---|
| 同-y head-like gap | 58/58 attached：gap **≤0.567deg**；gap/w ≤0.608 | night/tenshi gap **min 2.367/2.432**；gap/w ≥1.25（n=40 有 head；另20无） | `gap ≤ 0.9deg`（或 `gap/glyph_width ≤0.8`）→判 accidental 拒 key | 到负 max +0.33deg（或+0.19 ratio）；到正 min −1.47deg（−0.45 ratio） | 高（C 大调/2♭ 样本）；4♭ go_go 逐点待验 |
| head-like 形状 | 假 head：w1.067–1.233、h0.400–0.862、fill hollow .335–.481 / solid .683–.840、dy −0.017…+0.533 | true key→head：w1.19–1.24、h0.70–0.83、fill .48–.87、dy −0.24…−0.18 | 过滤 `w0.75–1.40, h0.40–1.15, |dy|≤0.65, fill≥0.25`；宽≤1.40 排除 time 上半片 | 小于 true head 宽；time 1.68–1.70 被排除 | 中（h0.40–0.44 为被谱线切开的实心头 fragment） |
| 线位/序位粗筛 | 48/58 attached 非 C 大调首位（首 sharp F# idx0 / 首 flat B♭ idx0）；10/58 在合法首位 | true 4♭/2♯ 位置由 go_go 标定（flat bbox=音位−0.52，sharp≈音位） | 已知当前 fifths+clef 时，按 “下一允许顺序位置” 校验（bass 标准 bbox 表见 §5）；residual 容差 ≤0.20deg | 只筛掉 82.8%；首位假例必须靠 gap | 中；只作粗筛，不可替代 gap |
| rest | n=1：rest .825 / key .664，rest−key +.161；无同-y head≤1.2deg | 无 true rest 对照；true key 单字形无接受样本 | 仅单字形：`rest_best≥0.80 & key_best<0.80` → 拒（tentative） | +.161；n=1 | 低；需更多 rest 假 key |
| 宽 cluster | seiza 7.033×4.533、含 head、模板 key max .197；真簇 2sym≤2.03、4♭3.57 | 缺 5–7 调号真簇 | 不设纯宽度硬阈；拒 “含 notehead + key 模板分<0.30”；宽>~4.5 仅 guard 参考 | seiza 较 4♭ 宽 3.46deg | 低（缺 5+ 真簇） |
| time 排除 | aitsura/parade time 当前未产出；seiza m61 time 落在音符上 | true key→time gap 0.633–1.034deg，time 宽1.42–1.76deg，中心 dy0.04–0.30 | ① 先独立定位 time（digit run）；② key 的 head 过滤宽≤1.40；③ 不要用 key→time gap 本身当 key 证据 | 4 例 true gap | 中；time 读取修法归 T29 |

实现次序建议（T29）：**(a) time glyph 位置/宽高识别**（把 time 从 note/rest 与 clef box 重叠中分离）→ **(b) 同-y head-like gap≤0.9 拒 accidental** → **(c) 已知当前 key 的序位/线位粗筛**（至少排除非首位 48/58）→ **(d) rest/宽簇分类** → 才更新 key change 链。仅用 (c) 会漏掉 tenkyuu 9 个首 flat + seiza m117；仅用 gap 不做 time 排除会把 true time 上半片误当 head（0.97/1.03→低于门）。

## 10. 不能判定 / 未验证（明确边界）

1. **dy 单独**：假 key→head dy 达 +0.533，真→head dy 为 −0.24…−0.18；符号相反看似可分，但假例有 −0.017、数值本身小且受 hem/stem 组件影响；不单独作门。
2. **rest n=1**：只有一个 black quarter rest；无 eighth/半/全/多休止的假 key 样本，模板分也仅参考。（多小节休止另有 T21 规则，不在本轮。）
3. **true single-key（1♯/1♭）没有被接受样本**；真样本是 2♭ 合并 box / go_go 2♯、4♭ / parade 2♯ 可见簇；不能把“true key 模板分”与 rest 直接对比。
4. **go_go 逐 change/首音临时号未测**：t21_probe go_go skeleton 只有 2 个 conf.4 key glyph、没有 true header key glyph boxes（header key 由后续链修正）；本轮仅用图像 header runs 测了真 4♭（p1s1）与真 2♯（p2s10），未对 27 个 change 中每个假候选量 gap/位置，也未证明 4♭ 状态下首音临时号全部能被 gap 门拦。需 CP5b/新 dump 的候选 box 回归。
5. **time 数字分类**：本轮只测 header run/位置；未做数字切分、未量 digit 宽高分布；aitsura time_glyph 与 clef box 重叠、seiza m61 内容误判、go_go m43 1/4、m108 2/4 缺失的根因/修法留给 T29；不能据本轮给 digit 阈值。
6. **宽簇绝对阈值**：缺 5–7 个升降号真 key 簇；不可用 4.5deg 一刀切；只用“含 head/模板分”形态证据。
7. **多声部/提示性/courtesy key / 压缩格/display vs truth**：本轮 9 单元均为单 track bass、expected key_changes=空（除 seiza actual 误 change 但 truth 无 change）；未覆盖多声部或提示性调号，也未做 display measure↔truth 对齐校正（seiza m61/m108 的 measure 语义仍待 T29）。
8. **模板分非生产内核**：1px 容差 F1 简化值（如 sharp .74–.94）不等于 C++ classifier 输出；不可直接搬数值为阈值。
9. **tight-ink vs skeleton box**：gap 值用 tight-ink；skeleton box 可能含 padding，故 eternal m31 skeleton box→content 0.03deg vs tight-ink→head 0.34deg；实现时须统一坐标系（建议用 band/ink tight 右缘，或显式把 box padding 归零），否则门会偏移。

## 11. 对 task-28 验收逐项

- 真实 key vs 临时号/休止/符头/拍号正反例：key 候选 60 假（7 单元）+ true 簇 63（night/tenshi 60 skeleton + go_go 4♭/2♯ + parade 2♯ header runs）；rest 1；宽簇 1。— 已完成（go_go 逐 change 例外，见 §10.4）。
- gap/dy、符头形态、rest 模板分、真 key 标准线位/序位、调号簇→内容/下一 glyph、拍号观察：§3–§8。— 已完成可测部分；拍号仅观察，T29 另修。
- 分布 min/max/median/样本数/来源：§3–§7。— 已完成。
- 不能判定边界：§10。— 已列。
- 文件位置：`tools/real_signature_measure.py`、`build/tmp/real_sig_study/real_signature_measure.json`、`build/tmp/real_sig_study/key_candidates.csv`、`build/tmp/real_sig_study/preview/*.png`、本报告。— 已完成。
- 未改产品/模板/truth/expected；未 build/commit。— 遵守。
