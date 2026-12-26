# 单簧管 `viii_get_together` — SMT-fp 结构 / 耗时（no truth，无 F1）

日期：2026-12-26
单元：`assessment/P/clarinet/viii_get_together`（2 页 5100×6600，600dpi；单簧管 B♭，单谱表；**dev-only，`truth: null`**）
参考结构（**不是 truth**，来自 `docs/spec/gp7_format_notes.md` 迁移记录）：**80 measures / 457 notes / 3 ties / 31 slurs**。
口径：无 truth → 不算 F1/pass；只报结构计数、耗时、定性失败模式。结构口径同 `build/tmp/clarinet_omr/parse_structure.py`（measures / pitched notes / rests / ties / slurs），SMT 侧由本目录 `parse_metrics.py` 从 kern 输出解析。

## 0. 结论

- **SMT-fp 在单簧管单元上不产出可用结构**：输出 39 measures（21+18）vs 参考 80；516 notes（245+271，全列合计）vs 参考 457；rests 109；**bar 切分/拍号/谱表结构都坏**（最多 12 列，35/39 个小节时值 ≠ 4/4 的 3840 tick）。无 truth 所以**不报 F1**。
- 与 `gallery_without_tab` 的 `32g`×67 重复循环**不同**：本单元没有长重复（最长同 token 连跑 2/3；无连续重复小节、无重复小节签名）；它是“有音符但结构碎裂 + 多谱表幻觉 + page2 未收尾”。
- 2 页 GPU 推理 **659.77 s**（282.61 + 377.16 s，load 0.38 s），比 gallery 整页（含 TAB）慢；单簧管单谱表相对 grandstaff 钢琴模型是 OOD。没有为分数/结果调任何参数。

## 1. 重建（build/tmp 被清后）

原 `build/tmp/omr_envs/SMT` 与 `models/smt-fp-grandstaff` 已被清理；本轮在**允许写作用域 `build/tmp/clarinet_omr/smt/` 内**重建最小环境：

| 项 | 值 |
|---|---|
| env | `build/tmp/clarinet_omr/smt/env`（uv venv，Python 3.11.11；torch **2.6.0+cu124**；torchvision 0.21.0+cu124；transformers 4.49.0；numpy/opencv-python-headless/Pillow/scikit-image/loguru/safetensors） |
| 代码 | `antoniorv6/SMT` commit **20d8240c47b4a1851e9a5aa5a0ca3d0ddbc16da8**（codeload zip → `repo/`，复制 `smt_model/` + `data_augmentation/` + `utils.py` 到 `smt/`） |
| 权重 | `PRAIG/smt-fp-grandstaff`（hf-mirror 下载到 `smt/model/`，41.7 MB）sha256 **3B72668235C0519E2258739C736DD97D9E0D4226DBD628EEC7891085A3F4C7E2**（与预期一致） |
| GPU | NVIDIA RTX 3060 Laptop GPU 6 GB，CUDA 12.4，独占运行；load_s = 0.38 s |
| 预处理 | `scale = min(2100/w, 2970/h)`：5100×6600 → **2100×2718**（等比 fit 2100×2970，INTER_AREA）；Grayscale→ToTensor [0,1]，**无 invert**；greedy decode，maxlen 4353 |
| 输入 sha256 | p1 `024e9762…80d2`，p2 `7208f36e…82a8` |

命令（在 `build/tmp/clarinet_omr/smt`）：

```powershell
.\env\Scripts\python.exe run_smt.py        # 推理 → page_001/002.txt + run.json
.\env\Scripts\python.exe parse_metrics.py  # 结构 metrics → metrics.json
```

## 2. 耗时 / 输出（`run.json`、`run.log`）

| page | original | resized | tokens | chars | lines | infer_s |
|---|---|---|---:|---:|---:|---:|
| 1 | 5100×6600 | 2100×2718 | 1647 | 1853 | 174 | 282.61 |
| 2 | 5100×6600 | 2100×2718 | 2580 | 2942 | 342 | 377.16 |
| 合计 | | | 4227 | 4795 | 516 | **659.77 s**（load 0.38 s） |

输出：`page_001.txt`（完整收尾：`= =` + `*- *-`）；`page_002.txt` **未收尾**（末尾是 `.`/`. . .` 空 token，无最终小节线、无 `*-`；tokens 2580 未达 maxlen 4353，说明是提前 `<eos>`/停住而非截断上限）。

## 3. 结构计数（`metrics.json`；kern 所有 tab 列都计为一个 spine）

| metric | page1 | page2 | 合计 | 参考（非 truth） |
|---|---:|---:|---:|---:|
| measures（`=` 分隔） | 21 | 18 | **39** | 80 |
| pitched notes（所有列） | 245 | 271 | **516** | 457 |
| rests | 53 | 56 | **109** | —（AIAOMR 89 / homr 66 / Audiveris 83） |
| total ticks（3840=whole, 960=quarter） | 86600 | 69280 | **155880** | 80×4/4 ≈ 307200（参考可能含变拍，仅量级） |
| total ticks / 960（quarter 数） | 90.2 | 72.2 | 162.4 | ≈320（4/4 假设） |
| measures ≠ 3840 ticks | 19 / 21 | 16 / 18 | 35 / 39 | — |
| chord events（同 spine 同 onset 多音） | 26 | 10 | 36 | —（ref chord_marks 34） |
| tie-marked notes（`[ ] _` 标记的 note，非 tie 对数） | 26 | 8 | 34 | 3 ties（参考） |
| slurs | 不表达（kern 输出无 slur token） | — | n/a | 31 |
| 输出列数 | 2 列 88 行；1 列 11；3 列 29；4 列 15；5 列 3；6 列 2；8/9/10/12 列各 1–2 | 2 列 113；1 列 10；3 列 **180**；4 列 13；5/6/7/9 列 1–3 | **>2 列共 255 行**；max 12 列 | — |
| 最长相同 note-token 连跑 | 2 | 3 | — | 无重复循环 |
| 连续重复小节 / 重复小节签名 | 0 / 0 | 0 / 0 | 0 | — |

- 参考结构对照（同目录 `../report.md` 的其他系统）：AIAOMR 80 measures/456 notes、homr 66/472、Audiveris 75/449；**SMT 39/516 是唯一 measures 不到参考一半的系统**（且 note 数 +13%，靠碎裂多列堆出来）。
- 时值分布（note token 前缀）：page1 以 8 分音符为主（150/245，另有 25 个 16 分、21 个 half、11 个 quarter、10 个 whole 等）；page2 以 16 分音符为主（135/271，另有 106 个 8 分）。节奏被明显简化/误读。
- 输出元信息：两页均 `*clefG2` + `*k[f#c#g#d#a#]`（G 谱号、5 个升号 = B 大调；对 B♭ 单簧管写谱是合理调号，说明谱号/调号读对）；拍号 page1 `*M4/4`、page2 `*M2/4`（**没有后续变拍**，而参考 80 小节所在乐曲有变拍/多段，不可靠）。

## 4. 失败模式（定性）

1. **多谱表幻觉（最严重）**：单簧管是单谱表，但 SMT-fp 输出 1–12 个 tab 列；page1 有 54 行 >2 列（含 1 行 12 列），page2 有 **201 行** >2 列（3 列占 180 行）。只读前两列会漏掉大量音符（page1 前两列 187 notes，全列 245 notes；page2 全列 271），说明模型把单线旋律拆进 3+ 个“声部/谱表”。这与 grandstaff 钢琴训练域有关（单簧管 OOD）。
2. **小节切分/时值错**：21+18=39 小节 vs 参考 80；`measure_ticks` 极不稳：
   - page1 `[3840, 15840, 3520, 3720, 3120, 3040, 3840, 3360, 5760, 2640, 5760, 2880, 2880, 3360, 7680, 3360, 1920, 3360, 2880, 1920, 1920]`（15840 ≈ 4.1 个小节、7680 ≈ 2 小节）；
   - page2 `[1920, 1920, 3600, 2160, 3360, 3120, 3840, 2880, 3360, 3920, 3680, 3840, 4080, 6720, 6720, 6480, 5760, 1920]`。
   总时长 155880 ticks ≈ 162 个 quarter，仅约参考（4/4 假设 320 quarter）的 **51%**。
3. **page2 未正常终止**：无 `*-`、无最终小节线，末尾 `. .`/`. . .` 空 token；page1 有 `*-`。
4. **没有重复循环**：与 `gallery_without_tab`（page1 `32g`×67、5 measures）不同；本单元是“结构碎裂但非退化循环”。仍不可用。
5. **拍号/变拍**：page2 开头 `*M2/4` 后无变化；p1 `*M4/4`。参考 80 小节里已知 AIAOMR 有 20 个小节时值不符/变拍丢失，SMT 更严重。
6. **OOD 说明**：单簧管 B♭ 移调单谱表 vs 模型训练的全页钢琴 grandstaff；输出能读对谱号/调号与部分音高，但 bar/时值/谱表结构不稳定。无 truth 不做音高正确率结论。

## 5. 文件

- `build/tmp/clarinet_omr/smt/page_001.txt`（1647 tokens / 1853 chars / 21 measures / 245 notes / 53 rests / 86600 ticks）
- `build/tmp/clarinet_omr/smt/page_002.txt`（2580 tokens / 2942 chars / 18 measures / 271 notes / 56 rests / 69280 ticks；未收尾）
- `build/tmp/clarinet_omr/smt/run.json`、`run.log`：耗时、环境、输入 sha256、预处理
- `build/tmp/clarinet_omr/smt/metrics.json`：逐页结构/时值/列数/重复检测
- `build/tmp/clarinet_omr/smt/run_smt.py`、`parse_metrics.py`；`env/`、`model/`、`repo/`（最小重建，均在本作用域内）
- `build/tmp/clarinet_omr/smt/report.md`：本报告
- 未改 unit/truth/master/src；未写 `build/tmp/clarinet_omr/` 下其他 agent 文件（`report.md`、`structure_metrics.json`、`figures/` 等）。SMT 进程已退出、GPU 已释放。
