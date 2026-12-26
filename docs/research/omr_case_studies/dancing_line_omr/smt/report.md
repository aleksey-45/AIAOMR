# 钢琴 `dancing_line`（The Space）— SMT-fp 结构 / 耗时（no truth，无 F1）

日期：2026-12-26
单元：`assessment/P/piano/dancing_line`（2 页 4959×7017，600dpi；钢琴双谱表，无 TAB；**dev-only，`truth: null`**）
迁移参考（**不是 truth**）：13 systems × 2 staff、**64 measures / 1535 notes**（来自单元 notes / 旧 AIAOMR 迁移记录；page split 未知）。
口径：无 truth → 不算 F1/pass；只报结构计数、耗时、定性。结构口径同 `build/tmp/dancing_line_omr/parse_structure.py`（MusicXML `<measure>` / `<pitch>` / `<rest>` / tie start / chord mark）；SMT 侧由本目录 `parse_metrics.py` 从 kern 输出解析（所有 tab 列 = 独立 spine；`=` 分隔 measure；tick 960=quarter、3840=whole）。

## 0. 结论

- **钢琴是 SMT-fp 的 in-domain，结构质量明显好于本 session 其它单元**：输出规整双谱表（`*clefF4 *clefG2`、`*k[]`、`*M4/4`），**56 measures 全部恰好 3840 tick（4/4）**，无重复循环、无时值溢写。
- **SMT：56 measures / 867 notes / 18 rests / 5 tie-marked tokens / 146 chord events / 381.96 s**。
- 与同单元其它系统对比（`build/tmp/dancing_line_omr/structure_metrics.json`，read-only）：AIAOMR 54 / 868、homr 54 / 872、Audiveris 54 / 867；**SMT 56 / 867 与这三者同量级**。而迁移参考 64 / 1535 与这四个系统都不一致（all systems 54–56 / 867–872）——参考是旧迁移记录、非冻结 truth，**不能据此判 SMT 少 8 小节/少 668 音**；当前四个系统互相一致（SMT 小节 +2、notes = Audiveris 867 / AIAOMR 868−1）。
- 耗时 2 页 **381.96 s**（162.1 + 219.8 s，load 0.27 s，GPU 独占；AIAOMR 3.95s / homr 68.59s / Audiveris 186.2s 为各自 as-shipped）。结束后 nvidia-smi 291 MiB / 0%，GPU 已释放给 oemer。
- 没有为分数/结果改参数；未改 unit/truth/master/src/`build/tmp/dancing_line_omr/` 下其他 agent 文件。

## 1. 环境 / 复用 / 命令

复用 `build/tmp/clarinet_omr/smt`（未重建）：
- env：Python 3.11.11，**torch 2.6.0+cu124**，torchvision 0.21.0+cu124，transformers 4.49.0；RTX 3060 Laptop GPU 6 GB。
- 代码：`antoniorv6/SMT` commit **20d8240c47b4a1851e9a5aa5a0ca3d0ddbc16da8**（`smt_model/`、`data_augmentation/`）。
- 权重：`PRAIG/smt-fp-grandstaff`，sha256 **3B72668235C0519E2258739C736DD97D9E0D4226DBD628EEC7891085A3F4C7E2**。
- 预处理：`scale=min(2100/w, 2970/h)`：4959×7017 → **2099×2970**（fit 2100×2970，等比，INTER_AREA）；Grayscale→ToTensor [0,1]，**无 invert**；greedy decode maxlen 4353。
- 输入 sha256：p1 `00025A7B4E9B…`，p2 `8BB20C4432A1…`（完整值见 `run.json`）。

命令（在 `build/tmp/dancing_line_omr/smt`）：

```powershell
..\..\clarinet_omr\smt\env\Scripts\python.exe run_smt.py        # 推理 → page_001/002.txt + run.json
..\..\clarinet_omr\smt\env\Scripts\python.exe parse_metrics.py  # 结构 metrics → metrics.json
```

## 2. 耗时 / 输出（`run.json`、`run.log`）

| page | original | resized | tokens | chars | lines | infer_s |
|---|---|---|---:|---:|---:|---:|
| 1 | 4959×7017 | 2099×2970 | 1766 | 1907 | 253 | 162.1 |
| 2 | 4959×7017 | 2099×2970 | 2223 | 2571 | 308 | 219.8 |
| 合计 | | | 3989 | 4478 | 561 | **381.96 s**（load 0.27 s） |

两页都正常收尾：page1 末尾 `= =` + `*- *-`；page2 末尾 `= =` + `== ==` + `*- *-`。

## 3. 结构计数（`metrics.json`；所有 tab 列计为 spine）

| metric | page1 | page2 | 合计 | 同单元其它系统 / 参考 |
|---|---:|---:|---:|---|
| measures | **29** | **27** | **56** | AIAOMR 54、homr 54、Audiveris 54；迁移参考 64（非 truth） |
| pitched notes | **384** | **483** | **867** | AIAOMR 868、homr 872、Audiveris 867；迁移参考 1535（非 truth） |
| rests | 11 | 7 | **18** | AIAOMR/homr/Audiveris 均 15 |
| tie-marked notes（`[ ] _` token，非对数） | 2 | 3 | **5** | 其它系统 tie_starts：AIAOMR 2 / homr 0 / Audiveris 2 |
| chord events（同 spine 同 onset 多音） | 72 | 74 | **146** | chord_marks：AIAOMR 131 / homr 136 / Audiveris 133 |
| total ticks | 111360 | 103680 | **215040** = 56×3840 | 4/4 的 56 小节；参考 64 小节 4/4 = 245760 |
| total ticks / 960（quarter） | 116 | 108 | **224** | — |
| measures ≠ 3840 ticks | **0 / 29** | **0 / 27** | **0 / 56** | — |
| 输出列数 | 2 列 224 行 | 2 列 239 行；3 列 42 行 | max 3 列（仅 page2 m22/m24/m25） | 参考 2 staff |
| 最长相同 note-token 连跑 | 1 | 1 | 1 | — |
| 连续重复小节 / 重复小节签名 | 0 / 4 对 | 0 / 3 对 | 0 / 7 对 | 非相邻重复（见 §4） |
| note 数/小节范围 | 9–20 | 4–24 | — | — |
| 时值前缀分布 | 8:262, 2:39, 16:30, 4:27, 4.:25, 8.:1 | 8:249, 16:162, 2:36, 4.:24, 4:7, 1:5 | — | — |

- **谱号/调号/拍号**：两页均 `*clefF4`（下谱表/bass）+ `*clefG2`（上谱表/treble）、`*k[]`（C 大调）、`*M4/4` —— 对钢琴双谱表是合理的。
- **spine 归属**：spine1 = bass 谱表（如 `8DL 8dL` 低音 D3/D4 音型，264 notes p1），spine2 = treble 谱表（如 `4f` 和弦，120 notes p1）；p2 spine1 244 / spine2 200 / spine3 39。
- **小节线**：page1 全部 `= =`（29 条）；page2 25 条 `= =`、1 条 `=:|!`（第 1 小节后，反复记号）、1 条 `==`（终止）。

## 4. 定性 / 失败模式

1. **page2 出现第 3 个 spine（额外谱表/声部）**：只在 0-based measure 22、24、25（即第 23/25/26 小节；42 行、39 notes），内容是高音区音型（如 `8DL\t1ddd[\t16ffL` / `. . 16dd` 的 D6-F6）。kern 里每个 spine 通常对应一个 staff（和弦写在同一 spine 同一行），参考是 2 staff，因此多出的第 3 spine 更像**额外谱表幻觉**；内容不是乱码，但无 truth 不能 100% 排除“多声部被拆成第 3 spine”。page1 全部 2 列规范。
2. **tie 记号**：共 5 个 tie-marked note token：
   - page1 m14：`4ccc[`（onset 1920, 960 tick）→ `8cccL]`（onset 2880, 480 tick）= 一条完整 tie（D6）；
   - page2 m08：同型 `4ccc[` → `8cccL]` = 一条完整 tie；
   - page2 m22：`1ddd[`（D6 全音符）**没有闭合的 `]`**（只有开 tie）→ 一个悬空 tie start（全文件无 `ddd]`）。
   AIAOMR/Audiveris 的 tie_starts 均为 2，SMT 有 2 条完整 tie + 1 个悬空 start；homr 0。
3. **小节数**：SMT 56（29+27）比 AIAOMR/homr/Audiveris 的 54 多 2；与迁移参考 64 相差 8。全部 56 小节都是 3840 tick，**没有时长溢出/缺拍**；多 2 小节可能来自反复/续行处细分或 page2 的 `=:|!`/`==` 处理，无 truth 不能定论。
4. **note 数**：867 与 Audiveris 867 完全相同、AIAOMR 868、homr 872；与参考 1535 差 668。**四个系统一致地只有参考的 ~56%**，更像是迁移参考的计数口径（`--write-tracks all` 读回）或旧版识别数量不同，而不是 SMT 单独漏检；无 truth 不判准确率。
5. **重复**：没有退化循环——最长同 token run = 1；无相邻重复小节。非相邻重复小节（0-based 索引）：page1 `[0,4]`, `[2,6]`, `[20,25]`, `[21,26]`（4 对）；page2 `[2,6]`, `[3,7]`, `[10,14]`（3 对）——像乐曲自身的 ostinato/反复段落，不是自回归重复（对照 clarinet/gallery_without_tab 的重复循环）。
6. **未验证**：无 truth（`truth: null`）→ 不能给 F1/音高准确率；chord 内部音高、tie 语义、三声部是否合理均未核验；`=:|!` 反复位置是否真实未知。OOD 程度低（钢琴 in-domain），是本 session SMT 输出最干净的一次。
7. **耗时**：381.96 s（2 页 GPU），比 homr/Audiveris/AIAOMR 慢，但属于模型 as-shipped（无 KV-cache 优化），只作参考。

## 5. 文件

- `build/tmp/dancing_line_omr/smt/page_001.txt`：29 measures / 384 notes / 11 rests / 111360 ticks / 1766 tokens / 1907 chars
- `build/tmp/dancing_line_omr/smt/page_002.txt`：27 measures / 483 notes / 7 rests / 103680 ticks / 2223 tokens / 2571 chars
- `build/tmp/dancing_line_omr/smt/run.json`、`run.log`：耗时、环境、输入 sha256、预处理
- `build/tmp/dancing_line_omr/smt/metrics.json`：逐页结构/时值/列数/重复检测
- `build/tmp/dancing_line_omr/smt/run_smt.py`、`parse_metrics.py`；`report.md`（本文件）
- 复用只读：`build/tmp/clarinet_omr/smt/{env,model,smt_model,data_augmentation}`；未复制/未改
- 未改 `build/tmp/dancing_line_omr/structure_metrics.json`、`report.md`（lead 侧文件）及其它目录；SMT 进程已退出、GPU 已释放。
