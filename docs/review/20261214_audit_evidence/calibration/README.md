# C3 LOO / 扰动 OOD / 消融 / 敏感性 pilot 证据（2026-12-16）

本目录是计划 C3 的**小样本 pilot 实测结果**（不是全量、不是验收门）：脚本在
[`tools/assessment/protocols/`](../../../../tools/assessment/protocols/README.md)，
自动摘要见 [`pilot_summary.md`](pilot_summary.md)，机器结果见同目录 JSON。

本次 pilot 只读生产代码/阈值：**未改 C++、未改 `assessment/thresholds.toml`、未改默认判定**，
不跑真实网络，输入只由 `assessment/` 原图派生到 `build/tmp/c3/pilot/`（原图不改、不合成页）。
按 lead 收尾要求已停止继续扩量；`perturbation` 是**截断 pilot**（`partial=true`），未跑项见 §2。

> **两段证据（before / after）**：§0–§8 是第一次 pilot（旧 exe `5e53c68b…`，无 B6 trace）的记录；
> 2026-12-16 的 B6 trace 续跑（新 exe `f5e5b383…`，4 个 dev 单元 baseline+ablation）见 **§9**，
> 新增 `baseline_b6.json` / `ablation_b6.json`。原 `baseline.json`、`perturbation.json`、`loo.json`、
> `sensitivity.json`、`ablation.json`、`manifest.json` 作为 before 证据**未被覆盖**。

## 0. 身份与可复现性

| 项 | 值 |
|---|---|
| 代码 | `HEAD=9429541`；工作树 dirty（本任务新增 `tools/assessment/protocols/` + 本目录；另含其它 agent 未提交 WIP，**未被本次 exe 编入**） |
| exe | `build/ninja/src/cli/aiaomr.exe` sha256=`5e53c68b952bd7584d09d5b19552e87dbbdffc33cf41e86ba3b4d25e221910dd`，mtime=`2026-12-16T00:19:30`，size=3122688 |
| 种子 | `SEED=20261214`（噪声逐页种子 `sha256(f"{seed}|{unit}|{page_index}|{condition}")[:8]` → `numpy.random.default_rng`/PCG64） |
| 库 | Python 3.10.11、numpy 2.2.6、Pillow 12.3.0 |
| 门槛 | `assessment/thresholds.toml` sha256=`661a2e0d325ffdd3ad0773c9595d3b5f572bea703dd9532df6ce278d7390c73b`（pilot 前后一致，未写入） |
| 身份核对 | baseline 与扰动复跑 baseline 条件的稳定字段逐项一致（`consistent=true`）；exe 前后 sha 一致；每 record 记录输入 sha、CLI 命令、退出码、耗时 |

> `git dirty=true` 是预期状态：本任务新增文件未提交；其它 agent 的 B6/P2-8 WIP 也在工作树中但
> **未进入本次 exe**。因此本报告数字对应上表 exe sha（HEAD 9429541 构建），不是当前工作树重建后的结果。

## 1. 实际执行范围（pilot vs 未执行）

| 协议 | 已执行（真实跑通） | 未执行 |
|---|---|---|
| baseline | dev 5 单元：kletka、night_dancer、old_man_and_sea、staff_gallery、hanabi；holdout 3 单元：da_shi_sui_xiong_kou、stay_with_me、yuai | 无（当前语料内） |
| 扰动/OOD | kletka 20/20 条件、night_dancer 20/20 条件、old_man_and_sea 12 条件（baseline + scale×4 + rotate×2 + brightness×2 + contrast×2 + noise_sigma8）；共 **52 records** | old_man 余 8 条件（noise_sigma15、crop×2、shift×2、jpeg×2、screenshot）；**hanabi / staff_gallery / da_shi 全部扰动未跑** |
| LOO | baseline 全量（4 measure + 5 staff 单元；holdout audit 残差）；扰动稳健性/门槛选择用 52 records | holdout accuracy LOO（无可用 truth，见 §5）；hanabi 等未跑；old_man 条件数少于 kletka/night（11 vs 19 个扰动条件），不严格可比 |
| 敏感性 | `[measure]` 10 个门槛 × {0.90,0.95,1.00,1.05,1.10}：baseline 4 measure 单元 + 扰动 46 条有 measure dump 的记录；self-check 通过 | **算法关键阈值决策影响未测**（只做 11 个常量 ±5%/±10% 数值清单）；recognition/purify/writers 门未扫 |
| 消融 | dump 探测：trace 文件/键、staff rescue evidence、`rest_ablation` 实际字符串（旧 exe 无 trace） | 旧 exe 的 rescue/规则 accept→reject、TP/FP/FN、每页预算未执行（见 §4）；B6 续跑后 attempts/hits/逐页已实测，TP/FP/FN 与预算仍不可得（见 §9） |
| 其它 | 协议脚本自测 17 passed；`--finalize-partial` 从 52 条已完成 record 固化 JSON | C1 新 GP5 holdout、S 语料、未见字体/换拍 OOD、DPI 单独条件、全量 assessment、构建/ctest、真实 VLM/网络 |

## 2. 实际执行命令（仓库根，`.venv`）

```powershell
# 1) baseline：exit 0；dev=5 holdout=3；exe_stable=True
.\.venv\Scripts\python.exe tools/assessment/protocols/baseline.py `
    --out-root build/tmp/c3/pilot `
    --result docs/review/20261214_audit_evidence/calibration/baseline.json

# 2) 扰动：到 old_man_and_sea/noise_sigma8 完成（52 records）后按 lead 要求中断，未跑完计划 109 条；
#    partial 已逐条落盘，再用 --finalize-partial 固化（不重跑 CLI）：
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py `
    --out-root build/tmp/c3/pilot --resume `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline.json `
    --result docs/review/20261214_audit_evidence/calibration/perturbation.json
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py --finalize-partial `
    --out-root build/tmp/c3/pilot `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline.json `
    --result docs/review/20261214_audit_evidence/calibration/perturbation.json
#    -> exit 0；records=52 crashes=6 gate_failures=3

# 3) 分析与摘要（不跑 baseline/扰动 CLI）：exit 0；耗时 ~0.6s
.\.venv\Scripts\python.exe tools/assessment/protocols/pilot.py `
    --steps sensitivity loo ablation report manifest

# 4) 自测：17 passed
.\.venv\Scripts\python.exe -m pytest tools/assessment/protocols/tests -q
```

完整重跑/继续跑法与单阶段命令见脚本 README；`manifest.json` 记录 seed、exe、输入/输出 sha、
退出码、耗时与 `coverage`（未执行单元）；原始 dump/扰动图/stdout/stderr 在 `build/tmp/c3/pilot/`
（生成物不入库）。`manifest.json` 本次只覆盖分析 steps（baseline/perturbation 以 `--steps` 跳过并复用），
其 `reused` 字段标明；执行过的组件命令与退出状态以本节为准。

## 3. 真实结果摘要

### 3.1 Baseline（当前 exe，单次跑；deterministic 未跑）

- 4 个有 measure truth 的 dev 单元全部 `content_status=pass`：TAB note 微平均
  **TP=1183 / FP=0 / FN=0 / F1=1.000**（kletka 479/479、night_dancer 346/346、
  old_man_and_sea 111/111、hanabi 247/247）；fabrication=0；measure_coverage=1.0；
  rest 门全过（rest_glyph_f1/cell_exact/coverage=1.0，需休止的 4 单元）。
- 5 个 staff truth 单元全部 pass：head **1894/1894**、hollow **49/49**、head_extra=0、
  counts_mismatch_bars=0、accidental_failed=0。staff_gallery 无 `expected/measure.json`
  （只评 staff，`measure=n/a`）。
- audit 残差（观察项，非门）：unexplained_ink_rate kletka 0.0015、night_dancer 0.0173、
  old_man 0.0084、staff_gallery 0.0381、hanabi **0.2843**（V 视频）；holdout
  da_shi 0.1084、stay_with_me 0.0611、yuai 0.0739。
- 单次 CLI 耗时：kletka 3.04s、night_dancer 7.40s、old_man 2.91s、staff_gallery 6.73s、
  hanabi 2.19s；holdout da_shi 6.68s、stay 6.85s、yuai 4.92s。

### 3.2 扰动/OOD（52 records；固定种子；输入 sha 见 JSON）

- **±2° 旋转在 3 个已测 P 单元全部崩溃**：kletka / night_dancer / old_man_and_sea 的
  `rotate_p2deg`、`rotate_m2deg` 共 6 条 record `exit_code=1`，无 skeleton/measure dump；
  stderr 根因 `E_PURIFY_FAILED: p_staff_spacing_unmeasurable`（staff 5-line group not found）。
  V 单元未跑扰动，不能外推。
- **kletka 另有 3 条未崩溃但门失败**：
  `scale_140`：TAB F1=1.0/fab=0/coverage=1.0，但 `rest_glyph_f1=0.667`、`rest_cell_exact=0.5`；
  `contrast_p10` 与 `screenshot_070_q70`：TAB F1=0.9632（TP=445/479，FN=34）、fabrication=2、
  measure_coverage=0.8923（58/65）、rest 三项失败（0.667/0.5/0.5）。
- night_dancer：17 条非 baseline 有 dump 条件全部 pass（TAB F1=1.0、fab=0、coverage=1.0、
  rest 全过；几何保持条件 staff 全 pass）；仅旋转崩溃。audit unexplained 条件范围
  0.0180–0.0357（baseline 0.0173）。实测慢点：noise_sigma8 52.3s、noise_sigma15 41.9s/次。
- old_man_and_sea（12 条件）：10 条有 dump 条件全部 pass（F1=1.0、fab=0、coverage=1.0、
  rest 全过；几何保持条件 staff pass）；仅旋转崩溃。
- 观察：TAB 内容对噪声/JPEG/亮度/小幅缩放/裁切/平移大多稳定；失败集中在**旋转（purify 崩）**、
  kletka 的**高对比度/截图压缩（漏 34 音 + 2 假音 + 覆盖 0.892）**与**1.4× 缩放（休止门）**。
  `scale_070`、`scale_085`、`scale_115`、brightness/contrast_m10、noise（kletka/night）、crop、
  shift、jpeg 均 pass（kletka/night 已测）。
- 耗时边界（实测，不含图像生成）：52 条 CLI 耗时合计 **422.2s**，其中 night noise 两条 94.2s；
  全量 109 条及新语料耗时未实测，不用估算替代。

### 3.3 LOO 与逐曲最优 vs 全局最优

- **baseline LOO 饱和**：因 4 个 measure 单元 F1 全为 1.0、5 个 staff 单元 head recall 全为 1.0，
  逐曲贡献均为 **0**，LOO 无法区分单元差异；TAB global micro F1=1.0，staff global 1894/1894。
- 扰动稳健性（不含 baseline，条件数 kletka 19/night 19/old_man 11）：
  mean TAB F1 kletka 0.9957（min 0.9632）、night 1.0、old_man 1.0；
  gate 通过率（含崩溃=失败）kletka 73.7%、night 89.5%、old_man 81.8%；
  micro mean F1 0.9983、macro 0.9986。kletka 是唯一负贡献（micro −0.002）的单元；
  old_man 条件子集更少，仅作参考。
- 门槛乘数选择（全部门槛同时 ×k；零门槛乘 k 仍 0）：
  baseline 在 k=0.90/0.95/1.00 通过 **4/4**，k=1.05/1.10 通过 **0/4**（因
  measure_coverage/rest_coverage 门槛=1.0，+5% 即 1.05>1.0）；global/逐曲最优/LOO 均选 k=1.0，
  regret=0，无“逐曲最优≠全局最优”单元。
  扰动条件（52 records，含失败/崩溃）：k=0.90/0.95/1.00 通过 **43/52**（82.7%；有 dump 的记录
  93.5%），k=1.05/1.10 通过 **0/52**；global/LOO/逐曲最优仍全为 k=1.0，regret=0。
  → 在该 pilot 上，±5%/±10% 评估门槛曲面呈阶跃：+5% 触顶全挂、−5%/10% 也不会救回崩溃/严重漏检；
  **不能据此推断算法阈值尖峰/平台**（算法阈值决策影响未测，见 §4）。

## 4. 未执行/阻塞：消融与算法阈值敏感性（不编造）

> 本节是旧 exe（`5e53c68b…`）时点的状态；B6 trace 续跑后的消融实测见 §9。

- **消融未执行**：当前 exe 的 baseline dump 中 `decision_trace` / `rescue_trace` / `rule_id` /
  `rescue_kind` 字段均未出现（trace 文件 0、trace 键 0）；B6 task-48 的 trace WIP 尚未进入构建。
  因此无逐规则 attempts/hits/pages、无每页预算、无 accept→reject 的 TP/FP/FN；`ablation.json`
  `status=unavailable`，不填 0、不猜。
- 现有 dump 可观测：`da_shi_sui_xiong_kou` 有 **38 个** `notehead_score` rescue 标记
  （30 cells、pages 0–8/12；`heads.cpp` 仅对 `candidate.rescued` 写 raw/wz），但 da_shi 无
  staff truth；4 个有 staff truth 的单元 rescue 标记 **0**。`rest_ablation` 记录为
  `unavailable (template matcher is no-op)`（无 A0/A1 variant）。
- 已提供未来输入合同（`ablation.py --trace <json>`；自测覆盖聚合/accept→reject 计算）：
  B6 trace 进入 exe 后，重跑 baseline/ablation 即可产出逐规则命中/页数/预算；
  需要条目带 `truth∈{tp,fp,fn}` 与 `accepted:bool` 才计算 TP/FP/FN。
- **算法阈值敏感性未测**：`sensitivity.json` 只列 11 个关键常量（head NCC/WZ/rescue、
  rest rescue WZ）从源码读出的值及 ±5%/±10% 数值；dump 无候选级 score/decision，且 task-46
  禁止改生产阈值/重建，因此 `status=listed_not_measured`，决策影响为 `not_measured`。

## 5. Holdout 最小 truth 的当前状态（重要）

- `audit_truth`（da_shi 37 标注、stay/yuai 各有）在 P2-8 后 harness **一律 skipped**
  （`audit_candidates_removed`）；只有当前 `audit.json.summary` 的残差可作观察量，不能算 accuracy。
- `da_shi_sui_xiong_kou` 的 `truth/stitch_truth.json` 仍是旧 `V_row` 标注（expected_unique_rows=45），
  但当前 manifest 的 `stitch_domain="ordered_sequence"`（A1 后页序拼接）。harness 原始输出
  row P=1.0 / R=0.0667 / F1=0.125（1/15 关系命中）；`baseline.json.truth_assessment` 标
  `comparable=false`。**这不是算法回归，也不能当准确率**；需要 C1/C2 重新锚定/补 holdout truth。
- stay_with_me、yuai 无 stitch truth。→ 当前 C3 在 holdout 上**没有可用 accuracy 指标**；
  新增 GP5 holdout（C1）仍缺，S 语料无单元。

## 6. 风险与局限

1. 截断 pilot：仅 3 个 P 单元有扰动（其中 old_man 仅 12/20 条件）；hanabi（V）、staff_gallery
   与全部 holdout 的扰动未跑；V/视频域鲁棒性未知。
2. 单 exe、单次跑：deterministic 门未跑；exe 为 HEAD 9429541 构建，未含工作树其它 WIP
   （B6 trace、P2-8 拆分）；重建后需重跑才能代表新代码。无多 exe/多轮重复。
3. 每个扰动条件只有 1 个固定种子的实现（噪声无多 seed 分布）；几何条件不评像素坐标级 staff
   truth；旋转/平移/扩边的填边用原图 border 中位色；扰动是近似，不等于真实手机/视频链路。
4. 门槛敏感性只覆盖 `[measure]` 评估门，且被 1.0/0 门槛的触顶/零容差支配；算法阈值决策影响
   未测，**不可据此声称已排除过拟合**。消融未执行（见 §4）。
5. 无可用 holdout accuracy truth（见 §5）；dev 全 1.0 使 baseline LOO 饱和、无区分力；
   扰动 LOO 条件不全且样本小（3 单元），仅作方向性证据，不能当验收。
6. 输入为 `assessment/` 原图；原图 sha 前后核对未变（`transform.py` 断言 + baseline 记录）；
   未改 `assessment/thresholds.toml`（sha 一致）与任何生产代码。`build/tmp/c3/pilot/` 为生成物。

## 7. 后续

1. B6 trace + 重建 exe 后：`pilot.py --resume`（继续跑缺失扰动）或清空 `build/tmp/c3/pilot`
   后重跑 `pilot.py`；至少重跑 baseline + `ablation.py`，确认 trace/规则命中/预算与 accept→reject
   TP/FP/FN 有真实数字。→ 2026-12-16 已用新 exe 在 4 个 dev 单元完成 baseline+ablation 续跑（§9）；
   扰动未续跑；accept→reject TP/FP/FN 仍缺逐候选 truth。
2. C1 新 GP5 holdout / OOD 新语料到位后：在 `pilot.py` 的 units 参数登记并按 split 分报；
   da_shi stitch truth 需按当前模式重新锚定后再启用。
3. 若要测算法阈值敏感性：需在实验构建中提供参数覆盖/候选 score+decision dump（不改默认值），
   再跑 ±5%/±10% 扫描；当前脚本已预留静态清单与口径。

## 8. 文件

| 文件 | 内容 |
|---|---|
| [`baseline.json`](baseline.json) | 5 dev + 3 holdout baseline：命令/退出码/耗时/输入 sha/指标/harness/truth 评估 |
| [`perturbation.json`](perturbation.json) | 52 records（partial=true）：逐条件输入 sha/dump/指标/崩溃/门失败/一致性；`summary.by_unit` |
| [`loo.json`](loo.json) | baseline TAB/staff/audit LOO、门槛乘数 LOO；扰动稳健性 LOO 与门槛选择 |
| [`sensitivity.json`](sensitivity.json) | 10 个 measure 门 × 5 乘数的 baseline/扰动曲面；11 个算法阈值静态清单；self-check |
| [`ablation.json`](ablation.json) | before：旧 exe trace 探测（缺失）、38 个 da_shi rescue 标记、rest_ablation、未来输入合同 |
| [`baseline_b6.json`](baseline_b6.json) | after：新 exe 在 4 个 dev 单元的 baseline（含 trace dump、输入 sha、命令/退出码/耗时） |
| [`ablation_b6.json`](ablation_b6.json) | after：B6 trace 按 rule_id/单元/页聚合（attempts/hits/passed/accepted、score/阈值/原因）；TP/FP/FN 与预算如实不可得 |
| [`manifest.json`](manifest.json) | 分析 steps/命令/seed/exe sha/输出 sha/耗时/coverage（未执行单元） |
| [`pilot_summary.md`](pilot_summary.md) | 自动生成表格摘要（含逐条件矩阵、LOO/敏感性/消融表） |
| 脚本与自测 | [`tools/assessment/protocols/`](../../../../tools/assessment/protocols/README.md)（`baseline/perturb/sensitivity/loo/ablation/report/pilot/common/transform` + `tests`） |

原始 dump、扰动输入图、stdout/stderr：`build/tmp/c3/pilot/`（生成物；不入库）。未 commit/push。

---

## 9. B6 trace 续跑（after，2026-12-16）：消融 attempts/hits 与限制

本节是 B6 trace 落地后、用新 exe 对 4 个 dev 单元补跑的 **baseline + ablation**；不改变 §0–§8 的
before 记录。只读生产代码/阈值：**未改 C++、未改 `assessment/thresholds.toml`、未改默认判定**，
不跑真实网络；本轮**未重新跑扰动/OOD、未跑 holdout**。

### 9.1 身份、范围与固定输入

| 项 | 值 |
|---|---|
| 代码 | HEAD=`94f4f04`；工作树 dirty（本任务 C3 脚本/文档 + 其它 agent 未提交 WIP；**实测以 exe sha 为准**） |
| exe | `build/ninja/src/cli/aiaomr.exe` sha256=`f5e5b3832d45990187fc0c9d32e5c468ca1b51fc2f55a2719ce3a661f5075c42`，mtime=`2026-12-16T01:09:29`，size=3173376；before exe 为 `5e53c68b…`（不同） |
| 单元 | 4 个 dev：kletka、night_dancer、staff_gallery、hanabi（`--until measure --dump-level core`，class hint，无 AI/网络）；holdout 未跑 |
| 种子/输入 | `SEED=20261214`（本轮只走 baseline 确定性路径做 trace 聚合，未生成扰动）；`assessment/` 原图，逐图 sha256 见 `baseline_b6.json.dev[].inputs` |
| 门槛 | `assessment/thresholds.toml` sha256=`661a2e0d325ffdd3ad0773c9595d3b5f572bea703dd9532df6ce278d7390c73b`（与 before 一致，未写） |
| 新产物 sha256 | `baseline_b6.json`=`1f0ab8de7d34be4c50f73b0c247475054d64a30e9eb3e695ac58bbfb282b2bc7`；`ablation_b6.json`=`7174854fd2e0e87ae3af5dc3b12c858ab5665ea913d5eb7ab7910253b7eabb2a` |
| 改动范围 | 仅 C3：`tools/assessment/protocols/{ablation,baseline,report}.py`、`tests/test_protocols.py`、本 README 与 `pilot_summary.md`；未碰 C++/阈值/C4/P2/rotation |

### 9.2 实际执行命令（仓库根，`.venv`）

```powershell
# 1) 新 exe 的 baseline（4 dev；--holdout-units 显式空列表，仅 C3 子集）
.\.venv\Scripts\python.exe tools/assessment/protocols/baseline.py `
    --dev-units kletka night_dancer staff_gallery hanabi --holdout-units `
    --out-root build/tmp/c3/b6 `
    --result docs/review/20261214_audit_evidence/calibration/baseline_b6.json
# -> exit 0；dev=4 holdout=0 crash_or_nonzero=0 exe_stable=True
#    kletka 3265ms / night_dancer 6692ms / staff_gallery 6261ms / hanabi 2140ms；
#    kletka/night/hanabi measure=pass tab_f1=1.0 staff=pass；staff_gallery measure=None staff=pass

# 2) B6 trace 消融聚合（不再跑 CLI；从 baseline_b6 dump 自动发现 8 个 trace 文件）
.\.venv\Scripts\python.exe tools/assessment/protocols/ablation.py `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline_b6.json `
    --out-root build/tmp/c3/b6 `
    --result docs/review/20261214_audit_evidence/calibration/ablation_b6.json
# -> exit 0；status=executed trace_files=8 trace_entries=7346 rules=8
#    rescue_evidence=0 accept_reject=not_computed budget=not_declared

# 3) 摘要（旧 §1–§5 内容不变，新增 §5.2 B6 表）
.\.venv\Scripts\python.exe tools/assessment/protocols/report.py `
    --results-dir docs/review/20261214_audit_evidence/calibration `
    --out docs/review/20261214_audit_evidence/calibration/pilot_summary.md

# 4) trace 确定性复核：kletka 第二跑（另一 out-root），逐文件 sha 对比
.\.venv\Scripts\python.exe tools/assessment/protocols/baseline.py --dev-units kletka --holdout-units `
    --out-root build/tmp/c3/b6_det --result build/tmp/c3/b6_det_baseline.json
# -> head_decision_trace/rest_decision_trace/staff/measure/skeleton 两跑 sha 相同

# 5) 协议自测：20 passed（原 17 + B6 trace/空 holdout/report 3 个新用例）
.\.venv\Scripts\python.exe -m pytest tools/assessment/protocols/tests -q
```

原始 dump/stdout/stderr：`build/tmp/c3/b6/`（生成物，不入库）；旧 pilot 产物仍在 `build/tmp/c3/pilot/`。
**不要**用 `pilot.py --steps ablation` 覆盖 before 的 `ablation.json`（它读旧 `baseline.json`）；
B6 结果固定写 `ablation_b6.json`。

### 9.3 真实结果：attempts / 命中 / 逐页

口径与 `measure_trace`/C6 一致：`attempts` = trace 条目数；`hits = passed 且 accepted`；
`passed` 但 `accepted=false` 的候选另列 `passed_not_accepted`。`page=-1` 用
`skeleton.measures[].page` 回填（4 单元 0 条未知页）。完整逐页矩阵见 `pilot_summary.md` §5.2。

| unit | trace entries | hits | rescue att/hit | override att/hit | gate att/hit | pages |
|---|---|---|---|---|---|---|
| kletka | 241 | 0 | 241/0 | 0/0 | 0/0 | 0–2 |
| night_dancer | 2981 | 36 | 2945/0 | 36/36 | 0/0 | 0–3 |
| staff_gallery | 2381 | 108 | 2251/0 | 70/70 | 60/38 | 0–2 |
| hanabi | 1743 | 14 | 1729/0 | 14/14 | 0/0 | 0–3 |
| **合计** | **7346** | **158** | **7166/0** | **120/120** | **60/38** | — |

| rule_id | kind | attempts | passed | accepted=hits | hit rate | pages (hit) | 主要 reason |
|---|---|---|---|---|---|---|---|
| `head.override.offstaff_tolerance` | override | 120 | 120 | 120 | 1.000 | 4 (4) | `offstaff_tolerance_expanded` |
| `head.rescue.hollow_aspect` | rescue | 5 | 0 | 0 | 0 | 1 (0) | `measured_aspect_out_of_range` |
| `head.rescue.hollow_gate` | rescue | 5 | 5 | 0 | 0 | 1 (0) | `hollow_geometry_rescue_candidate;candidate_not_retained` |
| `head.rescue.solid_interior` | rescue | 2310 | 38 | 0 | 0 | 4 (0) | `raw_below_interior_rescue_floor` 2151；`passed_not_retained` 38 |
| `head.rescue.solid_offstaff` | rescue | 656 | 9 | 0 | 0 | 4 (0) | `interior_ink_below_threshold` 647；`passed_not_retained` 9 |
| `head.rescue.solid_wzncc` | rescue | 2310 | 0 | 0 | 0 | 4 (0) | `wzncc_below_threshold` |
| `rest.rescue.template_wzncc` | rescue | 1880 | 0 | 0 | 0 | 4 (0) | `wzncc_below_threshold` |
| `rest.template.extra_hook_gate` | gate | 60 | 38 | 38 | 0.633 | 2 (2) | `extra_hook_gate_passed` 38 / `extra_hook_gate_failed` 22 |

- **8 个 rule_id、7346 attempts、158 hits**（总体 2.15%；head 5406/120、rest 1940/38）。
  4 个单元 attempts/hits 与 B6 波次报告一致（kletka 241/0、night 2981/36、staff_gallery 2381/108、
  hanabi 1743/14）。
- **命中全部来自 override/gate**：`head.override.offstaff_tolerance` 120
  （night 36、staff_gallery 70、hanabi 14；kletka 0）+ `rest.template.extra_hook_gate` 38
  （仅 staff_gallery，page0 26/page1 12）。`head.rescue.*` 5286 attempts 与
  `rest.rescue.template_wzncc` 1880 attempts 在 `passed 且 accepted` 口径下 **0 命中**；
  `rest.rescue.template_wzncc` 的 passed 也是 0（score 最高 0.6619 < 阈值 0.82）。
- **52 条 passed 但未保留**：`head.rescue.solid_interior` 38（night 13、staff_gallery 25）、
  `head.rescue.solid_offstaff` 9（night）、`head.rescue.hollow_gate` 5（staff_gallery；同一批 5 个
  hollow candidate 随后 `hollow_aspect` 5 条全部失败）。即它们**通过了救援门但未进入最终保留
  （`candidate_not_retained`）**；不能据此说“救援规则 0 次通过门”，也不能在无 labels 时判定其
  无效/该删。
- **逐页**（无预算，仅观测）：night pages 0–3 hits=3/12/11/10；
  staff_gallery pages 0–2 hits=31/43/34（override 5/31/34 + gate 26/12/0）；
  hanabi pages 0–3 hits=5/2/7/0；kletka pages 0–2 hits=0/0/0。逐页 attempts 见
  `ablation_b6.json.per_page` 与 `pilot_summary.md` §5.2。
- **accept→reject TP/FP/FN：unavailable（`executed=false`, `status=not_computed`）**。B6 trace
  只带 rule_id/passed/accepted/score/threshold/reason，不带逐候选 `truth∈{tp,fp,fn}`；
  `staff.evaluate` 是 count/位置匹配口径，不能给 trace 条目逐条贴标签；C6 calibration 同样 N/A。
  未填 0、未编造。
- **每页预算：`not_declared`**。trace 无 `budget_per_page`/`budget`/`budget_total` 字段；
  B6 第一阶段只观测、无显式预算（与 C6 `budget_status=not_declared` 同口径）；表中为实际
  attempts/hits，不是预算利用率。
- **rest_ablation（`rests.json` A0/A1 变体）仍 unavailable**：C++ 只跑单一 rest 版本；
  这与 rest rescue trace 已可观测是两件事。
- 这 4 个有 staff truth 的单元 `notehead_score` rescue 标记仍为 0（旧 probe 只能看到 da_shi 的
  38 个）；本轮消融数据来自 B6 trace，不来自该标记。

### 9.4 一致性 / before 保留核对

- **行为未变**：4 个单元在新旧 exe 下的 baseline 稳定评分逐项相同（measure gate/tab TP/FP/FN/F1、
  measured、staff status/values/checks、audit summary、skeleton 计数）；dump 逐文件 sha 对比：
  仅新增 2 个 trace 文件，`purify/report.json` 仅 `duration_ms` 不同，其余文件字节全同。
- **trace 确定**：kletka 第二跑（`build/tmp/c3/b6_det`）的 head/rest trace、`staff.json`、
  `measure.json`、`skeleton.json` 与第一跑 sha 相同。
- **before 证据未覆盖**：`baseline.json`、`perturbation.json`、`loo.json`、`sensitivity.json`、
  `ablation.json`、`manifest.json` 的 sha256 与开工前快照一致；`pilot_summary.md` 只在原 §5 后
  追加 §5.2 并在 §6 加一行路径，旧表未改；本 README 为增量更新。

### 9.5 未覆盖 / 风险 / 仍缺数据

1. **样本小**：只跑 4 个 dev 单元（3 个 P + hanabi V）；未跑 holdout（da_shi/stay/yuai）、C1 新
   GP5 holdout、未跑扰动/OOD（含旋转崩溃是否仍存在未重测）；不能外推到未见字体/换拍/视频域。
2. **无逐候选 labels**：不能算 accept→reject 的 TP/FP/FN、rescue 的精确率/召回率或“删掉某规则
   会漏多少”；0 命中不等于无贡献（52 条 passed 未保留、且可能被其它候选覆盖）。需要独立
   逐候选 correctness 标签（如 truth 头/休止符与 trace candidate 的匹配或人工标注）+ 预算声明，
   才能做严格消融（C4/C6 calibration 的前置）。
3. **无预算**：B6 未声明每页预算；逐页 attempts/hits 只能作为未来预算分位的观测基线，不能
   声称已超预算或预算安全。
4. 单 exe、单次确定性运行；无多 seed/多轮分布；`git dirty` 含其它 agent WIP（未编入 exe）；
   本轮只对 kletka 做了 trace 两跑一致性复核，其余 3 单元单次。
5. 阈值敏感性/LOO/扰动结论仍是 before（旧 exe）结果；本轮未重算。B6 trace 不改变评估门槛或
   算法阈值。
