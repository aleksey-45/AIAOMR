# AIAOMR × `gallery_without_tab` 扣分独立审计

> 对象：`build/tmp/gallery_without_tab_bench/aiaomr_keyfix/gallery_without_tab.gp5`（commit `b333d11d`，keyfix 后）
> 口径：`build/tmp/omr_benchmark/measure_events.py`（strict = bar+onset+ticks+written pitch；rest = bar+onset+ticks；pitch+bar；pitch+ticks）
> Truth：`assessment/P/bass/gallery_without_tab/truth/staff_symbols_truth.json`（88 bars / 648 notes / 78 rests）
> 审计脚本与数据：`build/tmp/omr_benchmark/audit_aiaomr/`
> **真实分数仍是 strict TP533/FP115/FN115 = .8225；本文所有“反事实”都只是诊断上界，不是成绩。**

---

## 0. 结论先行（TL;DR）

1. **独立重算完全复现总账**：strict 533/115/115 = **.8225**；pitch-bar 642/6/6 = .9907；pitch+duration 541/107/107 = .8349；rest 74/4/4 = .9487；exact bars 77/88；same ticks 78/88；same note count 88/88；pred 648 = truth 648。逐 bar 与 `gallery_without_tab_aiaomr_events.json` 全部一致（见 §1）。
2. **扣分主因是时值/节奏，不是音高**：115 个错对中 **109 对是“音高对、时值类别/位置错”**，只有 **6 对音高错**。分类为：pitch-only 3、duration-only 9、onset-only 7、duration+onset 93、其他（与 pitch 复合）3。严格 TP 533；若只把时值修对（音高不动），upper bound 也只有 **.9907**（= pitch-bar F1）。
3. **错误高度集中：11 个 bar，其余 77 个 bar 全对**。错 bar = `14, 61, 64, 65, 66, 67, 68, 69, 70, 71, 72`；无跨 bar cascade；648 note 全部存在且各 bar 音数一致（88/88），没有漏音/多音。10 个 bar 总 ticks 错：`14, 64–72`（bar61 只错音高）。
4. **主因排序（115 错对的互斥分账，合计 115）**：
   | # | 原因 | 错对 (FN=FP) | bars | 修好后累计 strict F1* |
   |---|---|---:|---|---:|
   | A | **3:2 三连音未写出**（`3:2` eighth/16th/quarter） | **58** | 66, 67, 68, 71, 72 | 591/648 = **.9120** |
   | B | **5:4 / 6:4 连音未写出** | **44** | 69, 70 | 635/648 = **.9799** |
   | C | **bar14 符梁层级错**（1 拍 8th→16th + 附点 → 360 而非 720，后续 5 音 onset 前移） | **6** | 14 | 641/648 = **.9892** |
   | D | **调号时间线缺失**（bar61 +1、bar65 回 0、bar66 仍 −1） | **5** | 61(2), 65(1), 66(2) | 646/648 = **.9969** |
   | E | **末拍双音被拆到下一拍**（bar64 同谱位 Gb/G + bar65 F♯/G；head6 无符干） | **2** | 64(1), 65(1) | 648/648 = 1.0000 |
   *累计假设：按 A→E 顺序完美修复；每对错对 1 FN + 1 FP，等计数下 `F1=(533+x)/648`，每对 = 1/648 ≈ +.001543。纯诊断上界，不是预测。
5. **对既有报告的 4 处更正**：
   - **tuplet 是 bars 66–72（102 对时序错；+bar66 2 个音高错归 D）**，不是 64–72。**bars 64–65 是 S08 的末拍双音（bar64 G♭3/G3、bar65 F♯3/G3）被拆成两拍（5 个四分拍 / 4800 ticks）**，与 tuplet 无关。
   - **bar14 附点检测正常**（4 个 dot 都检出）；错在 stem2 的 `beam_layers=2`（应为 1）：`dotted 16th 360` 而非 `dotted 8th 720`，导致后 5 音 onset 各 −360。不是“附点读错”。
   - **bar72 的 4 个休止不是附点 8 分**：AI 写的是普通 8 分休止 `480`（onsets 480/1680/2640/3840），truth 是 3:2 的 `320`（onsets 320/1280/2240/3200）；是 tuplet 未写带来的，不是独立 rest bug。rest F1 .9487 全部来自 bar72。
   - **6 个 pitch 错里 5 个是调号时间线缺失，不是 accidental scope**：bar61 F♯→F（缺 bar61 的 +1 调号）、bar65 B→B♭（缺 bar65 回 C）、bar66 B→B♭ ×2（仍停在 −1）。真正涉及临时记号的只有 **bar64 1 个**：同谱位双音 `Gb3(54)+G3(55)` 的 flat 被带到第二个 G 头，输出 54 而非 55。**不要按“4 个 accidental scope bar”立项。**
6. **homr 对比（.9205 vs .8225）**：homr 做对了 3:2 的 16th/8th/quarter（bars 67, 68, 71, 72 全对；bar66 时值对、仅 2 个 pitch 错），只错 5:4/6:4（bars 69, 70）。AIAOMR 比 homr 多 63 个 FN 的分解：**+58（3:2 连音）+10（bar14 6 + bar61 2 + bar65 2）−5（homr 独有的 pitch 错 bars 9/55/75/81/82）**。AIAOMR pitch .9907 > homr .9869（6 vs 9 个 pitch FN），但节奏差距压倒性。
7. **纯 staff vs TAB-assisted（.8225 vs .829）**：**110 个节奏错对（bar14 + 66–72）完全同源，TAB 也全错**；纯 staff 比 TAB 少 5 个 TP（bar61 2、bar64 1、bar65 2）、多 3 个 FP，F1 −.0064。按“错 bar 集合”纯 staff 只多 bar61；按 TP 损失是 5 个（bars64–65 两条路径都错，但错法不同：TAB 是“真值 8 音全中 + 多 1 个重复音 FP”，pure staff 是“音高/onset 错 + FN”）。
8. **修复优先级**：① 3:2 连音（+58 → CF .9120；顺手修 bar72 4 rests → rest F1 1.0）→ ② 5:4/6:4（+44 → .9799）→ ③ bar14 符梁层级（+6 → .9892）→ ④ 调号时间线（+5 → .9969）→ ⑤ 同谱位双音/符干/拆分（+2 → 1.0）。**低收益/不要动**：单独修 pitch 只有 +3（→ .8272）；不要改附点检测器；不要为 bar72 写 rest 特判；不要修 note 数/结构覆盖（已 648/648、88/88）。

---

## 1. 口径与独立复核

脚本：`build/tmp/omr_benchmark/audit_aiaomr/audit_events.py`（只读输入；输出只在 `audit_aiaomr/`）。
它是独立实现：直接读 GP5/truth GP5/homr MusicXML，自己重算 strict/pitch/rest/逐 bar 匹配；`headline_check` 与 `gallery_without_tab_aiaomr_events.json` 全部 `true`。

```powershell
# 复现（仓库根）
.\.venv\Scripts\python.exe build\tmp\omr_benchmark\audit_aiaomr\audit_events.py
```

| 指标 | TP | FP | FN | F1 | 备注 |
|---|---:|---:|---:|---:|---|
| strict note event | 533 | 115 | 115 | **0.8225** | bar+onset+ticks+pitch |
| pitch+bar | 642 | 6 | 6 | 0.9907 | 只看音高/bar |
| pitch+duration（无 bar） | 541 | 107 | 107 | 0.8349 | 发布口径 |
| rest event | 74 | 4 | 4 | 0.9487 | bar72 全错 |
| exact bars | — | — | — | 77/88 | 11 个错 bar |
| same total ticks | — | — | — | 78/88 | 10 个错 bar |
| same note count | — | — | — | 88/88 | 无漏/多音 |
| pred notes / truth | — | — | — | 648/648 | |

结构性事实：bars 中音数全部相等（所以每个错对同时是 1 FN + 1 FP）；**没有跨 bar cascade**（每个错 bar 之后的 bar 都恢复；例如 bar15、bar73 全对）；错误只在 11 个 bar 内。

---

## 2. 逐事件分类与 relaxed matching

### 2.1 分类定义（审计算法）

1. **Stage 1**：每 bar 先做 `(onset, ticks, pitch)` 多重集精确匹配 → 计为 `exact`（严格 TP；保证与发布 strict TP 逐 bar 一致：533）。
2. **Stage 2**：剩余 event 做二分图**最小费用最大匹配**，配对代价按失配签名从小到大：`duration-only(1) < onset-only(2) < duration+onset(3) < pitch-only(4) < pitch+onset(5) < pitch+duration(6) < pitch+onset+duration(7)`。未配上的分别为 FN/FP。
3. 类别含义（配对双方）：`pitch-only`=只 pitch 错；`duration-only`=只 ticks 错；`onset-only`=只 onset 错；`duration+onset`=音高对、onset+ticks 都错；`other`=与 pitch 复合的错（pitch+onset 1、pitch+onset+duration 2）。
4. 局限：在重复音型的 tuplet bar（如 bar68/69/70）里，同音高多次出现，最小费用配对可能把不同组但同 pitch/同 onset 的音配成 `duration-only`（如 bar68 的 2 个）；**逐 event 的标签在多解时不是唯一**，但逐 bar 的 FN/FP、TP、错对总数与根因分账是稳定的。根因以 §4 的分账为准。

### 2.2 结果（AIAOMR keyfix pure staff，648 对）

| 类别 | 对数 | 说明 |
|---|---:|---|
| exact（TP） | 533 | |
| duration-only | 9 | bar14 1、66 1、67 1、68 2、69 1、70 1、71 1、72 1 |
| onset-only | 7 | bar14 5、65 1、71 1 |
| duration+onset | 93 | 全在 tuplets 66–72（66:9, 67:11, 68:22, 69:19, 70:23, 71:2, 72:7） |
| pitch-only | 3 | bar61 2、bar65 1 |
| pitch+onset | 1 | bar64 |
| pitch+onset+duration | 2 | bar66 (B→B♭) |
| **非 exact 错对合计** | **115** | 其中 **pitch-correct-but-time-wrong = 109**，pitch-wrong = 6 |

> 结论：**93 对是“音高对、onset+duration 同时错”**——典型 cascade（前一拍时值错 → 后续所有 onset 平移）；单独放宽 duration 或 onset 只能各救回 9 / 7 个。

### 2.3 relaxed matching F1

| Relaxed 口径 | TP | FP | FN | F1 | 相对 strict 救回 |
|---|---:|---:|---:|---:|---:|
| strict `(bar,onset,ticks,pitch)` | 533 | 115 | 115 | .8225 | — |
| 忽略 duration `(bar,onset,pitch)` | 542 | 106 | 106 | **.8364** | +9（全部 duration-only） |
| 忽略 onset `(bar,ticks,pitch)` | 540 | 108 | 108 | **.8333** | +7（全部 onset-only） |
| 忽略 pitch `(bar,onset,ticks)` | 536 | 112 | 112 | **.8272** | +3（全部 pitch-only） |
| bar+pitch `(bar,pitch)` | 642 | 6 | 6 | **.9907** | +109（所有音高对的） |
| pitch+ticks（无 bar，发布口径） | 541 | 107 | 107 | .8349 | 比上行多 1 个跨 bar 配对 |

解读：
- 只忽略 duration / 只忽略 onset 都只到 .833–.836 —— 因为 93/115 是二者同时错，**不存在“只调一个维度就大幅上升”的空间**。
- 只忽略 pitch 仅 .8272 → **pitch 不是瓶颈**。
- bar+pitch .9907 是“节奏全修好、pitch 不动”的天花板上限；剩下 6 个 pitch 错是唯一无法靠节奏修复的。

---

## 3. Per-bar 表（全部 88 bar 的完整版见 `audit_aiaomr/per_bar_aiaomr_keyfix.csv`）

下面只列 11 个错 bar；**其余 77 bar 全部 exact**：TP=truth notes、0 FN/FP、ticks 相等、rests 全部 TP。错 bar 合计 truth/pred notes = 132/132，TP 17，FN=FP 115。

| bar | section | notes T/P | TP | FN | FP | pitch正确但时序错 | ticks T/A | rests TP/FN/FP | 错类（Stage-2） |
|---:|---|---:|---:|---:|---:|---:|---|---|---|
| 14 | S03 beamed groups | 8/8 | 2 | 6 | 6 | 6 | 3840 / **3480** | 0/0/0 | duration-only 1；onset-only 5 |
| 61 | S08 key/accidentals | 4/4 | 2 | 2 | 2 | 0 | 3840 / 3840 | 0/0/0 | pitch-only 2 |
| 64 | S08 key/accidentals | 8/8 | 7 | 1 | 1 | 0 | 3840 / **4800** | 0/0/0 | pitch+onset 1 |
| 65 | S08 key/accidentals | 8/8 | 6 | 2 | 2 | 1 | 3840 / **4800** | 0/0/0 | pitch-only 1；onset-only 1 |
| 66 | S09 tuplets | 12/12 | 0 | 12 | 12 | 10 | 3840 / **5760** | 0/0/0 | duration-only 1；duration+onset 9；pitch+onset+duration 2 |
| 67 | S09 tuplets | 12/12 | 0 | 12 | 12 | 12 | 3840 / **5760** | 0/0/0 | duration-only 1；duration+onset 11 |
| 68 | S09 tuplets | 24/24 | 0 | 24 | 24 | 24 | 3840 / **5760** | 0/0/0 | duration-only 2；duration+onset 22 |
| 69 | S09 tuplets | 20/20 | 0 | 20 | 20 | 20 | 3840 / **4800** | 0/0/0 | duration-only 1；duration+onset 19 |
| 70 | S09 tuplets | 24/24 | 0 | 24 | 24 | 24 | 3840 / **5760** | 0/0/0 | duration-only 1；duration+onset 23 |
| 71 | S09 tuplets | 4/4 | 0 | 4 | 4 | 4 | 3840 / **4800** | 0/0/0 | duration-only 1；duration+onset 2；onset-only 1 |
| 72 | S09 tuplets | 8/8 | 0 | 8 | 8 | 8 | 3840 / **4800** | **0/4/4** | duration-only 1；duration+onset 7 |

合计校验：TP = 516（77 exact bars）+ 17 = **533**；FN/FP = 115。10 个 tick 错 bar = `14,64,65,66,67,68,69,70,71,72`（78/88 same ticks）；11 个错 bar（77/88 exact）。注意 bar61 ticks 对、只错 pitch。

**tick 级级联只发生在 bar 内，不跨 bar**：assembler 每 bar 从 tick 0 重新起算；bar15/73 等紧邻后 bar 完全正确。

---

## 4. 原因归并与贡献（按主因排序）

### 4.1 互斥分账（合计 = 115 错对，= 115 FN + 115 FP）

| 编号 | 主因 | 错对 | 涉及 bar（对数） | 累计修好的反事实* | 缺失的“因”与证据 |
|---|---|---:|---|---|---|
| A | 3:2 三连音未写 | 58 | 66(10*), 67(12), 68(24), 71(4), 72(8) | +58 → **.9120**；bar72 rests→1.0 | GP5 无 tuplet 标记，AI 用普通 8th/16th/quarter |
| B | 5:4 / 6:4 连音未写 | 44 | 69(20), 70(24) | +44 → **.9799**（在 A 后累计） | 同上 |
| C | bar14 符梁层级 + 附点 | 6 | 14(6) | +6 → **.9892**（累计） | stem2 `beam_layers=2`；不是 dot 错 |
| D | 调号时间线缺失 | 5 | 61(2), 65(1), 66(2) | +5 → **.9969**（累计；bar66 2 需 A 同步修） | skeleton 只识别到 bar63/67 两个调号事件 |
| E | 末拍双音被拆到下一拍（含 bar64 同谱位 Gb/G 的 flat 归属） | 2 | 64(1), 65(1) | +2 → **1.0000**（累计） | head6 无符干→默认四分音符；两拍 2880/3840 |
| | **合计** | **115** | | | |

\* 分账规则：bar66 的 2 个 `pitch+onset+duration` 归 D（pitch 因）；其余 66–72 的时序错归 A/B。bar64 的 1 对（pitch+onset）归 E；bar65 的 `onset-only` 55@3840 归 E，`pitch-only` 59→58 归 D。逐 bar 数与 §3 完全一致。
> 上表反事实均为**累计**（A→E）。**单项单独修**的上界：A .9120、B .8904、C .8318、D 当前时序只 +3 → .8272（bar66 2 个需 A）、E .8241（bar64 需 D+E）。

**严格 F1 近似损失 / 每对**：由于各 bar 音数相等、FN=FP，`F1 = TP/648 = (533+x)/648`。
- 每修好 1 对错对：+1/648 = **+0.001543 F1**（0.1543 个百分点）。
- A 58 → +.0895；B 44 → +.0679；C 6 → +.00926；D 5 → +.00772；E 2 → +.00309。

### 4.2 tuplets：bars 66–72（A + B = 102 对时序错；+bar66 2 个 pitch 错归 D）

truth（`staff_symbols_truth.json` / truth GP5）：
| bar | truth 记谱 | truth ticks/音 | AI 写成 | AI ticks/音 | AI 总 ticks | 时序错对（A/B） |
|---:|---|---:|---|---:|---:|---:|
| 66 | 12× 8th **3:2** | 320 | 12× 普通 8th | 480 | 5760 (truth 3840) | 10（+2 pitch 归 D） |
| 67 | 12× 8th **3:2** | 320 | 12× 普通 8th | 480 | 5760 | 12 |
| 68 | 24× 16th **3:2** | 160 | 24× 普通 16th | 240 | 5760 | 24 |
| 69 | 20× 16th **5:4** | 192 | 20× 普通 16th | 240 | 4800 | 20 |
| 70 | 24× 16th **6:4** | 160 | 24× 普通 16th | 240 | 5760 | 24 |
| 71 | 3× quarter **3:2** + half | 640 / 1920 | 3× 普通 quarter + half | 960 / 1920 | 4800 | 4 |
| 72 | 12× 8th **3:2**（8 note + 4 rest） | 320 | 8th/16th 混合（无 tuplet） | 480/240 | 4800 | 8（+4 rests） |
| **合计** | | | | | | **A 58 + B 44 = 102** |

- **AI 完全没有写出任何 tuplet 标记**：GP5 每个 beat 的 `tuplet` 都是 (1,1)；所有 66–72 的 beat 都是普通时值。
- bar66 证据图像 `audit_aiaomr/bar66_crop.png`：4 组明确 `3` 连音括号；AI 输出 12 个普通 8 分。
- bar71 的 cascade：truth quarters 640 → AI 960，前 3 拍全错；最后一个 half 音高对、ticks 对（1920），但 onset 从 1920 被推到 2880 → onset-only。
- **bar72 的 4 个 rest**：truth onsets 320/1280/2240/3200、ticks 320；AI onsets 480/1680/2640/3840、ticks 480、`dots=False`。即普通 8 分休止（480）而非附点 8 分（720）。**rest F1 .9487 的 4 FN/4 FP 全部来自这里**；修 3:2 连音即同时修好 rest（rest F1 → 1.0）。
- 这 102 对时序错里 93 对是 `duration+onset`（onsets 随累计时值平移），8 对 `duration-only`（如每 bar 首个音/对齐点 onset 相同、仅 ticks 错），bar71 末音为 `onset-only`；全部是**同一根因（未写 tuplet）**的 cascade。

### 4.3 bar14：dotted 8th 被读成 dotted 16th（符梁层级，不是附点）

- truth：4 组 `dotted 8th (720) + 16th (240)`，onsets 0, 720, 960, 1680, 1920, 2640, 2880, 3600。
- AI：`720, 240, 360, 240, 720, 240, 720, 240`；onsets 0, 720, 960, 1320, 1560, 2280, 2520, 3240；总 ticks **3480** vs 3840。
- 直接证据（`evidence.json` / `staff.json` cell14）：
  - **dots 全对**：`dots=[0,2,4,6]`，4 个 dotted 都检出（`dot_count=1`）。
  - stems `beam_layers` = `[1,2,2,2,1,2,1,2]`；期望 `[1,2,1,2,1,2,1,2]`。**仅第 3 个 stem（head2, x=289.5）的 beam_layers 错为 2**（应为 1）。
  - 结果 head2 = `16th + dot = 240×1.5 = 360`，应为 `8th + dot = 720`；后续 5 个音的 onset 全部 −360（`onset-only 5`）；head2 自身同 onset、ticks 360 vs 720（`duration-only 1`）；前 2 个音 exact。
- 贡献：6 对；独立修好 → TP 539，F1 **.8318**；在 A+B 之后修 → **.9892**。
- 更正：先前“bar14 附点”是误读；附点检测无需改，应看**符梁层数**。

### 4.4 调号时间线：6 个 pitch 错中的 5 个（D）

truth 的调号不是“1–62 C、63–66 F、67–88 C”。truth GP5 与图像（`bar61_crop.png` 一个♯、`bar64` 两个♭、`bar65` 还原♮）一致的时间线：

| bar | truth key (GP5) | truth fifths | AI `score_doc` key | 后果 |
|---:|---|---:|---:|---|
| 59–60 | C major | 0 | 0 | — |
| **61** | **G major** | **+1** | **0** | F♯ 被读成 F：**2 个 pitch-only**（truth 54/54 → AI 53/53） |
| 62 | C major | 0 | 0 | 无错（AI 原本就是 0） |
| 63 | F major | −1 | −1 | 正确（唯一被检出的 key glyph，system 17 起点） |
| **64** | **B♭ major** | **−2** | **−1** | 本身未造成错音（E♮/G♭ 都有显式记号）；但属缺失 |
| **65** | **C major** | **0** | **−1** | B♮→B♭：**1 个 pitch-only**（truth 59 → AI 58） |
| **66** | **C major** | **0** | **−1** | B♮→B♭：**2 个**（truth 47 → AI 46，onsets 1280/2240） |
| 67+ | C major | 0 | 0 | 正确（skeleton 在 67 记回 C） |

证据：
- skeleton `signature_glyphs` 仅有 **1 个 key glyph**：`measure 63, fifths -1`；`key_changes = [{63,-1},{67,0}]`。bar61(+1)、bar64(−2)、bar65(0) 均未被识别（key 只在 system 首识别；bar61/64/65 都在 system 中间）。
- AI `score_doc` keys：61–62 = 0，63–66 = −1，67+ = 0。
- bar61 图像只有 key signature 的 1 个♯（首音 G，♯ 在 F 线），没有临时记号；因此 **bar61 的 F♯→F 是调号漏检，不是 accidental scope**。
- bar65 的显式临时记号（♯/♮，`staff.json` 5 个 accidentals）都正确解码（F♯ 54、G♯ 44、F 53 等）；只有未带临时记号的 B 受错误 key −1 影响 → B♭。
- bar66 两个 B 也没有临时记号；AI key 仍是 −1。bar66 图像右侧确实是 3 连音 B♮。
- bar64 的 −2 key 漏检本身不产生 pitch 错；其唯一错音是 §4.5 的 dyad。

贡献：5 对（bar61 2、bar65 1、bar66 2）。**若只修 pitch（key），当前时序不变只能救 bar61 2 + bar65 1 = +3 → .8272**；bar66 的 2 个还要等 tuplet 修好才能变成 TP。与 A/B 一起修则累计 +5 → **.9969**。

### 4.5 bars 64–65：末拍双音被拆到下一拍（E；不是 tuplet）

这两 bar 都是 S08（key signatures/accidentals），truth **没有 tuplet**，4 个四分拍：
- truth：`{43,50}@0, {44,52}@960, {43,50}@1920, {54,55}@2880`；总 3840。
- AI：`{43,50}@0, {52,44}@960, {43,50}@1920, {54}@2880, {54或55}@3840`；**5 个四分拍，总 4800**。

staff 证据（`evidence.json` / `staff.json`）：
- bar64 末拍的两个符头都在 **G3 space（cy=143.5）**（图像上 G♭3+G3，同谱位并排、单 flat 在第一个头前）；bar65 末拍是 **F♯3（head6，cy=158.5，on_line，带 sharp）+ G3（head7，cy=143.5，space）**，两个不同谱位。
- 两 bar 共同点：**只有 head7 有符干**（stem x=642.5 / 609.0，`notehead_indices=[7]`），**head6 没有符干**（`heads_without_stem=[6]`）。
- `collect_events` 把无符干 filled head 单独成事件（时值未知→默认四分音符），于是末拍双音被拆成 2 个 quarter beat（2880 和 3840）——即“5 拍、4800 ticks”的来源。这是 `bar64/65` 共同的核心 bug。
- bar64 还叠加 pitch 错：head6 有 `flat`（Gb3=54），head7 无 accidental（应为 G3=55），但输出两拍都是 54（GP5 都是 `(string2,fret4)`；truth 是 `54+55`）。所以 bar64 末拍是 `pitch+onset` 1 对（truth 55@2880 vs AI 54@3840）；bar65 末拍 `54@2880` 中，`55@3840` 是 `onset-only` 1 对（音高对）。
- 只有 bar64 与“临时记号”有关：单个 flat 在同谱位 dyad 上似乎被复制到了第二个 G 头（输出 G♭+G♭）。**不能确认是通用 accidental scope**：bar65 的 5 个显式 accidental 全部正确（♯/♮ 解码无错，head6 的 F♯ 54 与 head7 的 G 55 音高都对，仅因拆拍使 55 的 onset 变成 3840）；bar64 的 natural/flat（head2/head3）也正确；没有其它 bar 出现 scope 扩散。更准确叫法：**符干漏检 + 无符干 filled head 默认四分 + bar64 同谱位 G♭/G 的 accidental/音高归属**的局部问题。
- TAB-assisted 跑（`staff_gallery`，有 TAB）在 bars64–65 **同样**有 5 拍：beat3 = `{55,54}`（真值正确），beat4 = 多一个 `55` → 9 notes（8 exact + 1 FP），ticks 4800。即 TAB 路径也拆拍，只是多出来的音是 FP、没有 FN。见 §6–§7。
- 贡献：E = 2 对（bar64 1 + bar65 onset 1）。只修拆分（pitch/key 不动）：bar65 的 55@3840 回到 2880 → +1 TP（CF .8241）；bar64 仍需 55 的 pitch 才对；完整修 E + D 对应项 → 1.0。

### 4.6 其他小类 / 不存在的问题

- **没有**其他 onset/duration 错：除 bar14、bars64–65、bars66–72 外，所有 bar onset/ticks 全对。
- **没有**漏音、多音、错 bar 边界、note count 错：648/648，88/88。
- **没有**跨 bar 的 cascade（每个错 bar 后都恢复正常）。
- **没有** tie/slide/stem/clef/时长外的结构问题影响 strict；77 bars 完全 exact。
- **rest**：只有 bar72（4 个，根因=A 的 3:2）；其余 74 个 rest 全对。

---

## 5. 反事实（诊断上界；算法与假设先写明）

**算法**：
- 对任意错误对集合 `S`，假设“完美修复 S 内每一对，其它预测不变、不引入新错误、note 数不变” → `TP' = 533 + |S|`，`FP' = FN' = 115 − |S|`；因等计数 `F1' = TP'/648 = (533+|S|)/648`。
- “timing-only oracle”只计 **pitch-correct 的时序错事件**；pitch 错保留（bar66 的 2 个 pitch 错不会因只修 tuplet 而恢复）。
- “累计”按 A→B→C→D→E 的互斥分账顺序叠加；D 的 bar66 2 个 pitch 需在 A 已修后才能转化为 TP；E 的 bar64 需在 dyad/key 都修好后才能成为 TP。
- **这些是把“如果该类错误被完全修好”换算成 F1 的诊断上界，不是对实际修复收益的承诺**；真实输出仍是 .8225。任何新修复还可能有回归/新 FP，故实际收益只会低于 oracle。

| 场景（反事实） | 修复的错对 | TP' | FP'/FN' | strict F1' | 相对 .8225 |
|---|---:|---:|---:|---:|---:|
| 真实 keyfix 输出 | 0 | 533 | 115 | **.8225** | — |
| A：仅 3:2 tuplets（66/67/68/71/72 时序） | 58 | 591 | 57 | **.912037** | +.0895 |
| A+B：所有 tuplets 时序（66–72，pitch 不动） | 102 | 635 | 13 | **.979938** | +.1574 |
| A+B+C：+ bar14 | 108 | 641 | 7 | **.989198** | +.1667 |
| A+B+C+D：+ 调号（61/65/66；含 bar66 2 pitch） | 113 | 646 | 2 | **.996914** | +.1744 |
| A+B+C+D+E：+ bars64–65 dyad/chord | 115 | 648 | 0 | **1.000000** | +.1775 |
| 仅 bar14 | 6 | 539 | 109 | .831790 | +.0093 |
| 仅 5:4/6:4（69/70） | 44 | 577 | 71 | .890432 | +.0679 |
| 仅 调号（当前时序：bar61 2 + bar65 1） | 3 | 536 | 112 | .827160 | +.0046 |
| 仅 bars64–65 chord 拆分（先不动 pitch/key） | 1 | 534 | 114 | .824074 | +.0015 |
| 单独修全部 6 个 pitch（时序不变） | 3 | 536 | 112 | .827160 | +.0046 |
| 所有时序 oracle（pitch 不动；= pitch-bar 上限） | 109 | 642 | 6 | **.990741** | +.1682 |
| 所有时序 + 所有 pitch（理论全对） | 115 | 648 | 0 | 1.000000 | — |

**Rest 反事实**：仅 bar72 的 4 个 rest 错；修好 3:2 tuplet（A）即 78/78 = rest F1 **1.0**（当前 .9487）。其余 rest 74/74 本来就对。

**“预期收益”的合理口径**：A 的 58 对是最确定、最值钱的；B 的 44 对次之；C/D/E 共 13 对是收尾。若只做 3:2（不像 homr 那样先做 5:4/6:4），F1 上界 .9120，仍低于 homr 的 .9205；再修 C（bar14，+6）→ 597/648 = **.9213** 才超过 homr；A+B 后 .9799 已远超 homr。

---

## 6. 与 homr 对比（homr .9205 / .9869 / 1.0 / 79）

数据源：`build/tmp/gallery_without_tab_bench/homr/page{1,2,3}/page_00X.musicxml`，用 `gallery_without_tab_staff_eval.py::homr_model` 重解析；逐 bar 匹配同 §2 算法。

| 指标 | AIAOMR pure keyfix | homr 0.7.0 |
|---|---:|---:|
| strict TP/FP/FN / F1 | 533/115/115 **.8225** | 596/51/52 **.9205** |
| pitch+bar | 642/6/6 .9907 | 639/8/9 .9869 |
| pitch+duration（无 bar） | 541/107/107 .8349 | 605/42/43 .9344 |
| ignore duration `(bar,onset,pitch)` | 542/106/106 .8364 | 598/49/50 .9236 |
| ignore onset `(bar,ticks,pitch)` | 540/108/108 .8333 | 605/42/43 .9344 |
| ignore pitch `(bar,onset,ticks)` | 536/112/112 .8272 | 607/40/41 .9375 |
| rest | 74/4/4 .9487 | 78/0/0 **1.0** |
| exact bars | 77/88 | 79/88 |
| same total ticks | 78/88 | 75/88 |
| same note count | 88/88 | 87/88 |
| pred notes / truth | 648/648 | 647/648 |

### 6.1 homr 的 9 个错 bar（逐 bar）

| bar | truth/P | TP FN FP | homr 错因（逐事件） |
|---:|---|---:|---|
| 9 | 4/4 | 3 1 1 | pitch-only：truth 48 → pred 49（1） |
| 55 | 4/4 | 3 1 1 | pitch-only：truth 62 → pred 61（1） |
| 64 | 8/7 | 7 1 0 | 漏 1 个音（truth 54@2880 未写）；7 exact；pred 7 notes；ticks 6720（多拍） |
| 66 | 12/12 | 10 2 2 | **3:2 时值正确**；仅 2 个 pitch-only：47→46（B→B♭，onsets 1280/2240） |
| 69 | 20/20 | 0 20 20 | **5:4 未写**：16th 240 vs 192，总 4800 |
| 70 | 24/24 | 0 24 24 | **6:4 未写**：16th 240 vs 160，总 4960；另 1 个 pitch 70→69 |
| 75 | 8/8 | 7 1 1 | pitch-only：truth 41 → pred 42（1）；7 exact |
| 81 | 8/8 | 7 1 1 | pitch-only：truth 74 → pred 72（1） |
| 82 | 1/1 | 0 1 1 | pitch-only：truth 74 → pred 72（1） |

homr 错误预算：**5:4 + 6:4 = 44 FN/FP（bars 69/70）** + **7 个 pitch 错对**（bars 9,55,66×2,75,81,82 = 7；另 bar70 的 1 个 pitch 合并进 24 里）+ **bar64 漏 1 音**（1 FN）→ 52 FN / 51 FP。
homr 的 3:2 全部正确：bars 67, 68, 71, 72 完全 exact；bar66 时值正确（只 2 pitch 错）。bar14 也 exact。rest 1.0（bar72 的 3:2 写对）。

### 6.2 为何 AIAOMR pitch 更高但 strict 低

- **pitch**：AIAOMR 6 个 pitch FN/6 FP（bars 61,64,65,66）vs homr 9 FN/8 FP（bars 9,55,64,66,70,75,81,82）；AIAOMR 高 .0038。但两者都不满 1%。
- **strict 差 63 个 TP（596 vs 533）**，逐 bar 分解如下（AIAOMR FN − homr FN）：

| 分组 | bars | 差（AIAOMR 多出的 FN） | 说明 |
|---|---|---:|---|
| 3:2 tuplet 时值 | 66(10), 67(12), 68(24), 71(4), 72(8) | **+58** | homr 3:2 全对，AIAOMR 全错 |
| AIAOMR 独有非 tuplet 错 | 14(6), 61(2), 65(2) | **+10** | bar14 符梁层级；bar61/65 调号；homr 这三 bar 全对 |
| homr 独有 pitch 错 | 9, 55, 75, 81, 82 | **−5** | homr 各 1 pitch 错、AIAOMR 全对 |
| 共有错 bar | 64(1 vs 1), 66(2 pitch 共有), 69(20), 70(24) | 0 | 64 都错 1；66 都有 2 pitch；69/70 都是 5:4/6:4 |
| **合计** | | **+63** (=115−52) | |

- 直观：homr 把“3:2 连音 + 附点”写对，只栽在 5:4/6:4 和少量 pitch；AIAOMR 把 tuplets 全部写成普通时值，还把 bar14 的符梁层级读错，所以 pitch 再高也救不回 strict。
- **AIAOMR 错而 homr 对的 bar**：14, 61, 65, 67, 68, 71, 72（7 bars；错对数 = 14:6 + 61:2 + 65:2 + 67:12 + 68:24 + 71:4 + 72:8 = 58；另 bar66 也是 AIAOMR 额外多 10 个时序错，但该 bar 双方都有 2 个 pitch 错，按“bar 是否全对”不算 homr 全对）。
- **homr 错而 AIAOMR 对的 bar**：9, 55, 75, 81, 82（5 bars，各 1 pitch；合计 +5 给 homr）。
- **both 错**：64, 66, 69, 70（4 bars；bar69/70 44 对共享 tuplet 错；bar64 各 1；bar66 2 pitch 共享）。
- 所以“结构/覆盖无差”成立：都是 88 bars 左右、648 附近（AIAOMR 648、homr 647）；差距完全在事件级时值，而非漏小节/整体崩坏。

---

## 7. 纯 staff vs TAB-assisted：.8225 vs .829

TAB-assisted 源：`build/tmp/staff_gallery_compare/aiaomr_fix1/review/P/staff_gallery/staff_gallery.gp5`（即 `measure_events.py` / `events.json` 所用；原 `staff_gallery` 带 TAB，truth 同 648 notes/78 rests/88 bars）；pure = keyfix，白掉 TAB 的 `gallery_without_tab`。两条运行用同一 truth、同一匹配算法。

| 指标 | pure staff (keyfix) | TAB-assisted | 差 |
|---|---:|---:|---:|
| strict TP/FP/FN / F1 | 533/115/115 **.8225** | 538/112/110 **.8290** | TP −5，FP +3，FN +5，F1 −.0064 |
| pitch+bar | 642/6/6 .9907 | 648/2/0 .9985 | 2 extra FP in TAB（bars64/65） |
| pitch+duration（无 bar） | 541/107/107 .8349 | 544/106/104 .8382 | |
| rest | 74/4/4 .9487 | 74/4/4 .9487 | 相同 |
| exact bars | 77/88 | 78/88 | 差 bar61 |
| same ticks | 78/88 | 78/88 | 相同（10 bars） |
| same note count | 88/88 | 86/88 | TAB 在 64/65 多 1 音/bar |
| pred notes / truth | 648/648 | 650/648 | TAB +2 notes |

### 7.1 逐 bar 差异（只列不同的 3 个 bar；其余 85 bar 两者逐事件相同）

| bar | pure TP/FN/FP | TAB TP/FN/FP | 说明 |
|---:|---|---|---|
| 61 | 2/2/2 | 4/0/0 | **pure 独有错**：调号 +1 漏检 → F♯→F ×2；TAB 的 pitch 来自品位，不受影响 |
| 64 | 7/1/1 | 8/0/1 | 两条都 5 拍/4800 ticks；pure 8 notes、TAB 9 notes；TAB 末拍 `{55,54}` 真值全中 + 多 1 个 55（FP）；pure 末拍 `{54}@2880,{54}@3840` → truth 55@2880 成 FN；pure 少 1 TP |
| 65 | 6/2/2 | 8/0/1 | 两条都 5 拍；TAB 末拍 `{55,54}` + 多 1 个 55（FP）、pitch 全对；pure 末拍 `54@2880, 55@3840` + B→B♭ → 2 个错对（1 pitch-only + 1 onset-only）；pure 少 2 TP |
| 其余 85 | 同 | 同 | 包括 bar14、66–72（110 个错对完全相同） |

**精确对账**：
- 对“错 bar 集合”：pure 仅多 **bar61**（pure 11 个错 bar vs TAB 10 个）；bars 64/65 两条路径都错（TAB 也不 exact、ticks 也错）。
- 对“严格 TP / F1”：pure 比 TAB 少 **5 个 TP**（bar61 2 + bar64 1 + bar65 2）、多 3 个 FP（bar61 2 + bar65 1）。若只差 bar61，纯 staff 会是 TP536/FP114/FN112 = .8259；实际 .8225，差在 bar64/65 的错法。
- 也就是说：**“纯 staff 额外扣分只有 bar61 的 2 个 accidental”在“错 bar 集合”意义上成立；在“事件/TP”意义上纯 staff 额外损失是 5 个 TP（bar61 2 + bar64 1 + bar65 2）**。原因：bars64–65 TAB 也有 5 拍/多音，但 TAB 把 8 个真值音都写出了（+1 个重复音 FP），pure 丢失了 bar64 的 55、bar65 的 55 onset 与 59 的 pitch。表述时需区分这两种口径。
- **TAB 仍剩的同源 rhythm 问题（同一批 110 个错对：14:6 + 66–72:104）**：
  - bar14：6 对（dotted 8th→dotted 16th，符梁层级）；
  - bars66–72：104 对（A 58 + B 44 的时序错；TAB 的 pitch 来自品位，所以 TAB 的 104 对全部是 pitch-correct 时序错；pure 的 66–72 是 102 个 pitch-correct 时序错 + bar66 2 个 pitch 也错的时序错）。
  - 修 tuplet 仍能救 TAB 的 104 对；修 bar14 救 6 对；TAB 的 .829 不能当作“节奏已好”的基线。
- TAB 的 `.829` 起点比 pure 高，不是因为 TAB 修好了节奏，而是因为它用品位绕过 pitch（bar61/65/66 的 key 问题）且 chords 64/65 的 8 真值音都能写出（多 1 个重复音 FP）。TAB 一样需要修 tuplets/bar14/chord 拆分。

---

## 8. 修复优先级建议（不改代码，只给建议与量化上界）

> 以下收益全部是 §5 的反事实上界（完美修复、无回归、不改 note 数）；实际收益会低于此。

| 优先级 | 动作 | 直接可救错对 | 累计 strict F1 上界 | 备注 |
|---:|---|---:|---:|---|
| **P0** | **3:2 tuplet 识别/写出**（8th/16th/quarter；GP5 duration.tuplet & 时值换算 320/160/640） | **58**（66:10,67:12,68:24,71:4,72:8） | .9120 | 单项最大；同时修好 bar72 4 rests → rest 1.0；建议先做 3:2，覆盖 `3:2` 的全部 3 种音符时值 |
| **P1** | **5:4 / 6:4 tuplet**（bar69 20、bar70 24） | **44** | .9799 | A+B 累计 .9799，远超 homr（.9205）；实现与 3:2 同一 tuplet 通路，只是 enters/times 更多 |
| **P2** | **bar14 符梁层级**：检查 stem2 的 `beam_layers`（2→1）+ 附点联合；不必改 dot 检测 | **6** | .9892 | 当前 dots 4/4 正确；错误是 `16th+dotted=360` 代替 `8th+dotted=720`；修后 5 个 onset 自动归位 |
| **P3** | **调号时间线补全**：system 内 mid-system key signature / 还原号（bar61 +1、bar62 0、bar64 −2、bar65 0），而不是只处理 system 首（63/67） | **5**（61:2, 65:1, 66:2） | .9969 | 5 个 pitch 错全是 key，不是 accidental scope；bar64 的 −2 本身无错音，但补全时间线可避免其它页复发 |
| **P4** | **末拍双音 / 符干漏检 / 拆分**：bars64–65 的末拍 dyad `{54,55}`；head6 无符干→默认四分拍；bar64 同谱位 G♭/G 的 accidental/pitch 归属 | **2**（bar64 pitch、bar65 onset） | 1.0000 | 两条路径都有 5 拍；TAB 多 1 音；pure 音高/onset 错。属低优先收尾；先确认符干分配与“无符干 filled head 默认四分”策略 |
| — | **pitch-only 单修**（当前时序不变） | +3 | .8272 | **低收益**：bar61 2 + bar65 1；bar64/66 的 3 个 pitch 错被时值错掩盖，先修时值才有意义 |
| — | **bar72 rest 特判** | 0（已含在 P0） | — | 不要写 rest 特判：4 个 rest 全是普通 8 分 480 vs 3:2 320；P0 修好即 rest 1.0 |
| — | **附点检测器** | 0 | — | dots 已 4/4；不要动 |
| — | **note 召回/结构、tie/slide、rest 主体** | 0 | — | 648/648、88/88 count、74/74 其余 rest 全对；不要花力气 |

**若只做一件事**：做 3:2 tuplets（P0）。它独占 58/115 错对、含 bar72 rests；单项 CF .9120，且不用碰 pitch/accidental。
**若目标是超过 homr**：P0+P1（全部 tuplets）→ CF .9799；P1 之后 +P2 → .9892。
**不要以“6 个 pitch 事件”为优先**：pitch-bar 已 .9907；即使 6 个全修且时序不动，也只 +3 → .8272；必须先修时值，pitch 的 3 个才能兑现（P3+P4 收尾）。

---

## 9. 局限与更正

### 9.1 局限
1. **反事实全是 oracle 上界**：假设“该 bar/该类错对完美修复，无副作用、无新错误”；真实修复可能引入新 FP/回归，实际成绩不会等于上界；**真实成绩仍 .8225**。
2. **逐 event 分类在多解时不唯一**：重复 pitch 型 tuplet（bar68/69/70）里，最小费用匹配会产生少量 `duration-only`/`onset-only` 的非唯一归属；但逐 bar FN/FP、total ticks、TP、错对总数与根因分账（A–E）不受影响。
3. **truth 是 GP8 导出的 staff_symbols_truth（非独立人工金标）**；pitch 为 MIDI 等值（54 可读 F♯/G♭），无法从 truth 直接区分等音拼写；bar64 的“F♯/G♭”按图像与临时记号读作 G♭。
4. **TAB-assisted 不是同一次运行/同一 commit 的严格“仅多 TAB” ablation**：TAB 运行在较早的 `staff_gallery`（`aiaomr_fix1`，650 pred notes），pure 运行在 `gallery_without_tab`（keyfix `b333d11d`，648）；本审计按相同 truth/相同 parser 对照，并指出 64/65 的 extra-note 差异。如需严格 ablation，应在同一 commit/同一输入只切 `--rows` 重跑；本次按要求未改/未重跑。
5. **homr 的 ticks 统计**在 bar75 出现 15360 的聚合异常（多 voice/chord 展开），不影响其 note-event strict（每音事件按 parser 的 onset/ticks）；本次 homr 结论主要基于事件级匹配。

### 9.2 对既有文档的更正（`gallery_without_tab_aiaomr_keyfix.md` / 任务线索）
| 既有说法 | 审计事实 |
|---|---|
| “bars 64–72 tuplets” | truth tuplets 是 **66–72**；**64–65 是 S08 无 tuplet**，末拍 dyad 拆成 5 个四分拍（4800 ticks） |
| “bar14 附点” | 附点 4/4 检出；错在 **stem2 beam_layers=2→ dotted 16th 360**（应为 dotted 8th 720）；是符梁层级 |
| “bar72 4 个 8 分休止被写成附点 8 分” | AI 写的是 **普通 8 分 480（无 dot）**；truth 是 **3:2 eighth 320**；onsets 也整体平移；rest F1 全来自这里，随 tuplet 修复而恢复 |
| “4 个 accidental pitch bars（61/64/65/66），是否能确认临时记号 scope” | **5/6 是调号时间线**：bar61 +1、bar65 回 0、bar66 仍 −1（F♯→F、B→B♭×3）；仅 **bar64 1 个**涉及同谱位 dyad 的 flat 复制；不是通用 accidental scope |
| “真实调号 bars1–62 C、63–66 F、67–88 C” | truth GP5/图像：**61 G(+1)、62 C、63 F(−1)、64 B♭(−2)、65 C、66 C、67+ C**；keyfix 只捕获了 63 的 key glyph 与 67 的“回 C” change |
| “10 bars 时值合计错（bar14 + bars64–72）” | 正确；但其中 64–65 不是 tuplet，且 66–72 的 102 时序错 = 3:2 58 + 5:4/6:4 44 |

---

## 10. 复现与产物

```powershell
# 仓库根；脚本只读 truth/GP5/dump，写 audit_aiaomr/
.\.venv\Scripts\python.exe build\tmp\omr_benchmark\audit_aiaomr\audit_events.py
# 产物：
#   audit_aiaomr/audit_data.json        全量结果：3 个系统的 overall/逐 bar/错误对/counterfactual/cause partition
#   audit_aiaomr/evidence.json          key timeline、bar14/61/64/65/66/72 staff 证据、bar72 rests
#   audit_aiaomr/per_bar_aiaomr_keyfix.csv  88 bar 全表
#   audit_aiaomr/run.log
#   audit_aiaomr/*_crop.png, zoom_bar64_lastchord.png   审计用图像（来自 keyfix dump/skeleton，只读复制/裁剪）
```

脚本内部复用了：
- `build/tmp/omr_benchmark/measure_events.py` 的 `truth_model / match / prf / gp_duration_ticks`（口径同发布）；
- `build/tmp/gallery_without_tab_bench/gallery_without_tab_staff_eval.py` 的 `homr_model`（homr MusicXML 解析）；
- 输入：`aiaomr_keyfix/gallery_without_tab.gp5`、`aiaomr_keyfix/dump/{staff,skeleton,measure,writers}`、`aiaomr_keyfix.log`、truth GP5、homr MusicXML、TAB GP5（aiaomr_fix1）。

**一句话总结**：AIAOMR 在这页的 .8225 不是音高/符头/结构问题（这些已 .99/648/88），而是 **tuplet 时值（102/115 错对，A 58 + B 44）+ bar14 符梁层级（6）+ 调号时间线（5）+ 末拍 dyad 拆分（2）** 的节奏问题；优先修 3:2 → 5:4/6:4 → bar14 → 调号 → dyad。真实分数保持 **.8225**，上述反事实均为诊断上界。
