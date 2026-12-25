# C3 LOO / 扰动 OOD / 消融 / 敏感性 pilot 证据（2026-12-16）

> **C1 口径（2026-12-17 起）**：C1＝**扩充测试集**（增加真实单元/GP5 truth/测试覆盖）；
> “是否参与调参”不是准入/纯度门槛，**没有事项依赖 C1 或等待 C1**。旧 holdout 计划已移至
> `docs/archive/review/holdout_plan.md`，不再生效；本文件中的 “holdout” 多为 C3 当时的遗留
> split 命名与历史记录（`HOLDOUT_UNITS` 等），`holdout_audit.py` 只作现有 split 的覆盖/缺口
> 观测，不是准入门（`--strict` 不接入 health、不作前置）。C3 通过只作回归、不能冒充泛化；
> C4 证据、OOD/LOO、删规则等各自补齐所需证据，工程可继续。

> **C4 台账更新（2026-12-18，wave 3 后）**：constexpr 同语义共享去重 4 条、3 条机械/布局量
> 移入豁免；46 条 `unrecorded` 全部定单位（新增 `luma8`/`chroma8`/`luma8^2`/`bool`）；`kMaxLineShiftPx`
> 迁移为等价的 deg 表达，其余 px 中 15 条归 `pipeline_support`、1 条仍为 decision px。wave 1 删除
> `kLineClusterGap`（改由观测线厚中位数），3 条线数/缺失带上限改格式派生，2 条换算/量化量转格式不变量，
> 新增校准参数 0。wave 2 将 15 条 px 支持常量移入机械像素/运营豁免；wave 3 把最后 1 条 decision px 改为纯
> 0.10×measured_width（px 规则 0、px 豁免 19、总 px 19；px 清单 74 条/legacy 59 仍保留）。当前 registry 414 条
> （decision 352 / pipeline_support 62）、calibrated 2 / comment 21 / uncalibrated 391、412 缺 measured；
> manifest 经 `--freeze` 下调。本目录 §CAL-1 的
> 444/420/61 等数字为当时历史记录；当前口径见 `docs/spec/calibration_registry.md` 与
> `docs/plan/20261217_remaining_items.md`。
>
> **2026-12-19 删除**：`tools/assessment/protocols/pilot.py`、`holdout_audit.py`、`reanchor_audit_truth.py`、
> `tools/perf/{run_perf,mem_timeline}.py` 等已删除；本文件与协议 README 里的 `pilot.py` 命令只作历史
> 记录，当前复跑请用 `baseline.py` / `perturb.py` / `sensitivity.py` / `loo.py` / `ablation.py` / `report.py`
> 分步命令（见 `tools/assessment/protocols/README.md`）。

本目录是计划 C3 的**实测证据**（pilot + B6 / 全量扰动续跑；不是验收门）：脚本在
[`tools/assessment/protocols/`](../../../../../tools/assessment/protocols/README.md)，
自动摘要见 [`pilot_summary.md`](pilot_summary.md)，机器结果见同目录 JSON。
> 生成结果 JSON（含 `perturbation_full.json` 等）为入库体积考虑**压缩成单行**；阅读请看本文件/摘要，
> 或用 `jq`/`tools/assessment/protocols/report.py` 解析，重跑脚本可再生成；不要手改这些 JSON。

before pilot（§0–§8）只读生产代码/阈值：**未改 C++、未改 `assessment/thresholds.toml`、未改默认判定**，
不跑真实网络，输入只由 `assessment/` 原图派生到 `build/tmp/c3/pilot/`（原图不改、不合成页）。
按 lead 当时的收尾要求停止扩量，`perturbation.json` 是**截断 pilot**（`partial=true`），未跑项见 §2；
after 的全量扰动续跑（109/109，当前 exe）见 §10。

> **两段证据（before / after）**：§0–§8 是第一次 pilot（旧 exe `5e53c68b…`，无 B6 trace）的记录；
> 2026-12-16 的 B6 trace 续跑（新 exe `f5e5b383…`，4 个 dev 单元 baseline+ablation）见 **§9**，
> 新增 `baseline_b6.json` / `ablation_b6.json`。原 `baseline.json`、`perturbation.json`、`loo.json`、
> `sensitivity.json`、`ablation.json`、`manifest.json` 作为 before 证据**未被覆盖**。
> **第三段（全量扰动续跑，after rotation/A6）**：当前 exe（`d0f91591…`）完成 109 records 全量扰动，
> 见 **§10**，新增 `perturbation_full.json`；`pilot_summary.md` 追加 §7。before 的 8 个结果 JSON
> 与 §0–§9 记录未覆盖。

> **DE-RESCUE 历史名称说明（2026-12-17）**：本目录 §4/§9 与 `ablation*.json`、`baseline*.json`、
> `sensitivity.json`、`pilot_summary.md` 记录的是 DE-RESCUE 之前的实测（按当时状态留存，不改写）。
> 其中 `head.rescue.*`/`head.override.offstaff_tolerance`/`rest.override.tab_unavailable`、
> trace `rescue_kind`、`rescued`、`rescue_attempts/override_attempts/gate_attempts`、
> `rescue_markers_observed` 等旧名称，对应现在的新名称：
> `head.check.solid_interior`/`head.check.hollow_coverage_narrow`/`head.check.whole_note_geometry`/
> `head.placement.offstaff_tolerance`/`rest.check.tab_unavailable`、`check_kind`、`extended`、
> `check_*/placement_*/template_*`、`extended_markers_observed`；`schema_version` 1→2，
> C6 `rescue`→`checks`，`AIAOMR_RESCUE_ABLATION`/`rescue_ablation.py` 已删除。
> 新 exe 的 trace 不再兼容旧字段（不提供 shim）；本目录历史 JSON 只作 before 存档。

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
| 其它 | 协议脚本自测 17 passed；`--finalize-partial` 从 52 条已完成 record 固化 JSON | C1 测试集扩充（真 GP5 单元/覆盖）、S 语料、未见字体/换拍 OOD、DPI 单独条件、全量 assessment、构建/ctest、真实 VLM/网络 |

## 2. 实际执行命令（仓库根，`.venv`）

```powershell
# 1) baseline：exit 0；dev=5 holdout=3；exe_stable=True
.\.venv\Scripts\python.exe tools/assessment/protocols/baseline.py `
    --out-root build/tmp/c3/pilot `
    --result docs/archive/review/20261214_audit_evidence/calibration/baseline.json

# 2) 扰动：到 old_man_and_sea/noise_sigma8 完成（52 records）后按 lead 要求中断，未跑完计划 109 条；
#    partial 已逐条落盘，再用 --finalize-partial 固化（不重跑 CLI）：
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py `
    --out-root build/tmp/c3/pilot --resume `
    --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json `
    --result docs/archive/review/20261214_audit_evidence/calibration/perturbation.json
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py --finalize-partial `
    --out-root build/tmp/c3/pilot `
    --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json `
    --result docs/archive/review/20261214_audit_evidence/calibration/perturbation.json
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

## 5. 遗留 holdout split 最小 truth 的当前状态（历史观察；旧口径已废止）

- `audit_truth`（da_shi 37 标注、stay/yuai 各有）在 P2-8 后 harness **一律 skipped**
  （`audit_candidates_removed`）；只有当前 `audit.json.summary` 的残差可作观察量，不能算 accuracy。
- `da_shi_sui_xiong_kou` 的 `truth/stitch_truth.json` 仍是旧 `V_row` 标注（expected_unique_rows=45），
  但当前 manifest 的 `stitch_domain="ordered_sequence"`（A1 后页序拼接）。harness 原始输出
  row P=1.0 / R=0.0667 / F1=0.125（1/15 关系命中）；`baseline.json.truth_assessment` 标
  `comparable=false`。**这不是算法回归，也不能当准确率**；需按当前模式重新锚定 truth；
  C1 测试集扩充可补真 GP5 单元，但不阻塞其它事项。
- stay_with_me、yuai 无 stitch truth。→ 当前 C3 在遗留 holdout split 上**没有可用 accuracy 指标**；
  C1 测试集尚未补齐真 GP5 单元（S 暂缺）——这是测试集覆盖缺口，不阻塞 C3/C4 等其它事项。

## 6. 风险与局限

1. 截断 pilot：仅 3 个 P 单元有扰动（其中 old_man 仅 12/20 条件）；hanabi（V）、staff_gallery
   与全部 holdout 的扰动未跑；V/视频域鲁棒性未知。
2. 单 exe、单次跑：deterministic 门未跑；exe 为 HEAD 9429541 构建，未含工作树其它 WIP
   （B6 trace、P2-8 拆分）；重建后需重跑才能代表新代码。无多 exe/多轮重复。
3. 每个扰动条件只有 1 个固定种子的实现（噪声无多 seed 分布）；几何条件不评像素坐标级 staff
   truth；旋转/平移/扩边的填边用原图 border 中位色；扰动是近似，不等于真实手机/视频链路。
4. 门槛敏感性只覆盖 `[measure]` 评估门，且被 1.0/0 门槛的触顶/零容差支配；算法阈值决策影响
   未测，**不可据此声称已排除过拟合**。消融未执行（见 §4）。
5. 遗留 holdout split 无可用 accuracy truth（见 §5）；C1 仅扩充测试集、不构成前置；dev 全 1.0 使 baseline LOO 饱和、无区分力；
   扰动 LOO 条件不全且样本小（3 单元），仅作方向性证据，不能当验收。
6. 输入为 `assessment/` 原图；原图 sha 前后核对未变（`transform.py` 断言 + baseline 记录）；
   未改 `assessment/thresholds.toml`（sha 一致）与任何生产代码。`build/tmp/c3/pilot/` 为生成物。

## 7. 后续

1. B6 trace + 重建 exe 后：`pilot.py --resume`（继续跑缺失扰动）或清空 `build/tmp/c3/pilot`
   后重跑 `pilot.py`；至少重跑 baseline + `ablation.py`，确认 trace/规则命中/预算与 accept→reject
   TP/FP/FN 有真实数字。→ 2026-12-16 已用新 exe 在 4 个 dev 单元完成 baseline+ablation 续跑（§9）；
   全量扰动续跑见 §10（109/109，after rotation/A6）；accept→reject TP/FP/FN 仍缺逐候选 truth。
2. C1 新增 GP5 测试单元 / OOD 新语料到位后：在 `pilot.py` 的 units 参数登记并按 split 分报
   （C1 仅扩充测试集，不设准入/前置，不阻塞现有工作）；da_shi stitch truth 需按当前模式
   重新锚定后再启用。
3. 若要测算法阈值敏感性：需在实验构建中提供参数覆盖/候选 score+decision dump（不改默认值），
   再跑 ±5%/±10% 扫描；当前脚本已预留静态清单与口径。

## 8. 文件

| 文件 | 内容 |
|---|---|
| [`baseline.json`](baseline.json) | 5 dev + 3 holdout baseline：命令/退出码/耗时/输入 sha/指标/harness/truth 评估 |
| [`perturbation.json`](perturbation.json) | before：52 records（partial=true）：逐条件输入 sha/dump/指标/崩溃/门失败/一致性；`summary.by_unit` |
| [`perturbation_full.json`](perturbation_full.json) | after：rotation/A6 后当前 exe 的 109-record 全量扰动（4 dev measure×20 + staff_gallery×9 + da_shi×20；逐条件输入 sha/dump/指标/崩溃/门失败；未截断） |
| [`loo.json`](loo.json) | baseline TAB/staff/audit LOO、门槛乘数 LOO；扰动稳健性 LOO 与门槛选择 |
| [`sensitivity.json`](sensitivity.json) | 10 个 measure 门 × 5 乘数的 baseline/扰动曲面；11 个算法阈值静态清单；self-check |
| [`ablation.json`](ablation.json) | before：旧 exe trace 探测（缺失）、38 个 da_shi rescue 标记、rest_ablation、未来输入合同 |
| [`baseline_b6.json`](baseline_b6.json) | after：新 exe 在 4 个 dev 单元的 baseline（含 trace dump、输入 sha、命令/退出码/耗时） |
| [`ablation_b6.json`](ablation_b6.json) | after：B6 trace 按 rule_id/单元/页聚合（attempts/hits/passed/accepted、score/阈值/原因）；TP/FP/FN 与预算如实不可得 |
| [`manifest.json`](manifest.json) | 分析 steps/命令/seed/exe sha/输出 sha/耗时/coverage（未执行单元） |
| [`pilot_summary.md`](pilot_summary.md) | 自动生成表格摘要（含逐条件矩阵、LOO/敏感性/消融表） |
| 脚本与自测 | [`tools/assessment/protocols/`](../../../../../tools/assessment/protocols/README.md)（`baseline/perturb/sensitivity/loo/ablation/report/pilot/common/transform` + `tests`） |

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
    --result docs/archive/review/20261214_audit_evidence/calibration/baseline_b6.json
# -> exit 0；dev=4 holdout=0 crash_or_nonzero=0 exe_stable=True
#    kletka 3265ms / night_dancer 6692ms / staff_gallery 6261ms / hanabi 2140ms；
#    kletka/night/hanabi measure=pass tab_f1=1.0 staff=pass；staff_gallery measure=None staff=pass

# 2) B6 trace 消融聚合（不再跑 CLI；从 baseline_b6 dump 自动发现 8 个 trace 文件）
.\.venv\Scripts\python.exe tools/assessment/protocols/ablation.py `
    --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline_b6.json `
    --out-root build/tmp/c3/b6 `
    --result docs/archive/review/20261214_audit_evidence/calibration/ablation_b6.json
# -> exit 0；status=executed trace_files=8 trace_entries=7346 rules=8
#    rescue_evidence=0 accept_reject=not_computed budget=not_declared

# 3) 摘要（旧 §1–§5 内容不变，新增 §5.2 B6 表）
.\.venv\Scripts\python.exe tools/assessment/protocols/report.py `
    --results-dir docs/archive/review/20261214_audit_evidence/calibration `
    --out docs/archive/review/20261214_audit_evidence/calibration/pilot_summary.md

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

1. **样本小**：只跑 4 个 dev 单元（3 个 P + hanabi V）；未跑遗留 holdout split（da_shi/stay/yuai）；
   C1 测试集尚未补齐真 GP5 单元（S 暂缺）；未跑扰动/OOD（含旋转崩溃是否仍存在未重测）；
   不能外推到未见字体/换拍/视频域。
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

---

## 10. 全量扰动续跑（after rotation/A6，当前 exe；2026-12-16）

本节是 rotation 修复（`47296d4`）与 A6 配置（`e63084a`）之后、用当前 exe 对 C3 扰动的**全量续跑**；
不改写 §0–§9 的 before 记录。`perturbation_full.json` 为 **109 records、未截断**（无 partial 标记），
`pilot_summary.md` 在原 §6 后追加 §7。只读生产代码/阈值：**未改 C++、`assessment/thresholds.toml`、
默认判定**，未跑真实网络；输入仅由 `assessment/` 原图经 `transform.py`（固定 seed）派生到
`build/tmp/c3/full/`。

### 10.1 身份、范围与离线回放

| 项 | 值 |
|---|---|
| 代码 | `HEAD=88e512e`；工作树 dirty（本任务 C3 脚本/文档 + 其它 agent 的 A5/A6-2/A2 WIP，**未被本次 exe 编入**；实测以 exe sha 为准） |
| exe | `build/ninja/src/cli/aiaomr.exe` sha256=`d0f915917436d71d03667252e1cf3283b1d328bf7221d920b0be5a5ddd6e5117`，mtime=`2026-12-16T02:09:27`，size=3214848；运行前后 sha 一致（`exe_stable=true`） |
| 种子/输入 | `SEED=20261214`（噪声逐页种子同 §0）；51 张原图 sha 前后未变；非 baseline 输入全部在 `build/tmp/c3/full/perturb_inputs/` |
| 门槛 | `assessment/thresholds.toml` sha256=`661a2e0d…e0c73b`（与 before 相同，未写入） |
| 离线回放 | 全部 109 条 CLI 命令显式 `--class <P\|V\|S> --provider stub --stub-path tools/assessment/fixtures/stub/<class>`（class hint 仍跳过 AI；**无 deepseek/真实网络**）；本轮用到 P、V 两类 stub 目录 |
| 覆盖 | dev measure：old_man_and_sea、hanabi、kletka、night_dancer 各 20/20 条件；dev staff：staff_gallery 9/9（仅几何保持条件）；holdout：da_shi_sui_xiong_kou 20/20；**未跑单元/条件：无**（109/109，`records[].input` 逐条含输入 sha） |
| 产物 sha256 | `perturbation_full.json`=`167874b4b30f49abbee31c99b74c517315b32ee3327dae947f72aaecdddc59b7`（1,407,595 bytes） |

本轮**未重跑 baseline**：`baseline.json` 仍是 before exe（`5e53c68b…`）的 5 dev+3 holdout；
`perturbation_full.json` 的 baseline 条件与它逐项对拍 `consistent=true`（compared 5 dev 单元：
hanabi、kletka、night_dancer、old_man_and_sea、staff_gallery；mismatches=[]），故可复用。
holdout 仍无可用 accuracy truth（见 §5）。

### 10.2 实际执行命令（仓库根，`.venv`）

分 5 次 `perturb.py` 顺序补齐（`--resume` 复用同 exe 已完成 record；每次把 plan 内全部单元传入，
partial 不丢已完成的 record）：

```powershell
# 自测：stub 强制 + 空 staff/holdout 参数 + 全量报告渲染 → 23 passed
.\.venv\Scripts\python.exe -m pytest tools/assessment/protocols/tests -q

# 1) old_man_and_sea 全 20 条件（先补 pilot 未跑的 8 条件；含旋转）
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py `
    --units old_man_and_sea --staff-units --holdout-units `
    --out-root build/tmp/c3/full `
    --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json `
    --result build/tmp/c3/full/step1_old_man.json
# -> records=20 crashes=0 gate_failures=2 baseline_consistent=True

# 2) --resume 追加 hanabi（V，20 条件）
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py `
    --units old_man_and_sea hanabi --staff-units --holdout-units `
    --out-root build/tmp/c3/full `
    --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json `
    --result build/tmp/c3/full/step2_hanabi.json --resume
# -> records=40 crashes=2 gate_failures=8

# 3) --resume 追加 staff_gallery（P，仅 9 个几何保持条件）
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py `
    --units old_man_and_sea hanabi --staff-units staff_gallery --holdout-units `
    --out-root build/tmp/c3/full `
    --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json `
    --result build/tmp/c3/full/step3_staff.json --resume
# -> records=49 crashes=2 gate_failures=10

# 4) --resume 追加 da_shi_sui_xiong_kou（V holdout，20 条件）
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py `
    --units old_man_and_sea hanabi --staff-units staff_gallery `
    --holdout-units da_shi_sui_xiong_kou --out-root build/tmp/c3/full `
    --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json `
    --result build/tmp/c3/full/step4_dashi.json --resume
# -> records=69 crashes=4 gate_failures=10

# 5) --resume 追加 kletka、night_dancer，写最终结果
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py `
    --units old_man_and_sea hanabi kletka night_dancer `
    --staff-units staff_gallery --holdout-units da_shi_sui_xiong_kou `
    --out-root build/tmp/c3/full `
    --baseline docs/archive/review/20261214_audit_evidence/calibration/baseline.json `
    --result docs/archive/review/20261214_audit_evidence/calibration/perturbation_full.json --resume
# -> exit 0；records=109 crashes=4 gate_failures=13 exe_stable=True baseline_consistent=True

# 6) 重新渲染摘要（before JSON 未动）
.\.venv\Scripts\python.exe tools/assessment/protocols/report.py `
    --results-dir docs/archive/review/20261214_audit_evidence/calibration `
    --out docs/archive/review/20261214_audit_evidence/calibration/pilot_summary.md
# -> wrote pilot_summary.md (31070 chars)
```

`--provider stub --stub-path` 由 `common.cli_command` 自动为每条命令生成（class→P/V/S fixture 目录）；
结果 `records[].run.command` 逐条可核对。原始 dump/stdout/stderr、扰动输入：`build/tmp/c3/full/`
（生成物，不入库）；`step1..step4_*.json` 是分阶段中间结果，最终以 `perturbation_full.json` 为准。

### 10.3 结果总览（真实实测）

- **109/109 计划记录**（4 dev measure×20 + staff_gallery×9 + da_shi×20）；`partial` 未置位。
  unit 级：old_man 20、hanabi 20、kletka 20、night 20、staff_gallery 9、da_shi 20。
- **崩溃/非零退出：4**（均 `exit_code=1`、缺 skeleton/measure dump）：
  `hanabi rotate_p2deg/rotate_m2deg`、`da_shi_sui_xiong_kou rotate_p2deg/rotate_m2deg`；
  根因均为 `E_SKELETON_FAILED: skeleton: no system found on any page`（V 类别；不是旧 P 单元的
  purify `p_staff_spacing_unmeasurable`）。
- **门失败（未崩溃）：13** = dev measure 11 + staff_gallery 2（详见 §10.5；逐条见 §7.9）：
  kletka 3（scale_140、contrast_p10、screenshot_070_q70）、old_man 2（shift_y_p8、screenshot_070_q70）、
  hanabi 6（contrast_p10、noise_sigma8、noise_sigma15、crop_in_2px、crop_out_2px、shift_x_p8）、
  staff_gallery 2（contrast_p10、jpeg_q50）。night_dancer 20/20 全过；da_shi 18 条 exit0。
- **输入确定性**：与 before 重叠的 52 个 (unit,condition) 输入 digest **52/52 相同**（噪声/缩放/
  旋转/裁切/平移/JPEG 等固定 seed 变换可复现）；baseline 条件 5/5 单元稳定字段对拍一致。
- **CLI 耗时**（`records[].run.duration_ms` 求和，不含图像生成/评分）：合计 **582.0s**；
  old_man 69.9s、hanabi 51.7s、kletka 71.6s、night 170.1s、staff_gallery 77.8s、da_shi 141.0s。

### 10.4 旋转 ±2° 修复核对（P 6/6；V 仍失败）

| 单元（class） | before（§2） | after（当前 exe） |
|---|---|---|
| kletka（P） | rotate_p2deg / rotate_m2deg：exit=1，purify `p_staff_spacing_unmeasurable` | 2/2 exit=0、measure pass、TAB F1=1.000 |
| night_dancer（P） | 2/2 同上 | 2/2 exit=0、measure pass、TAB F1=1.000 |
| old_man_and_sea（P） | 2/2 同上 | 2/2 exit=0、measure pass、TAB F1=1.000 |
| hanabi（V，dev） | not_run | 2/2 exit=1，`E_SKELETON_FAILED: no system found` |
| da_shi_sui_xiong_kou（V，holdout） | not_run | 2/2 exit=1，`E_SKELETON_FAILED: no system found` |

- **P 单元旋转 6/6 通过**（exit 0、measure gate pass、TAB F1=1.000）；before 的 3 个 P 单元 6/6
  全部崩溃 → rotation 修复在 P 路径的验收成立。
- **V 单元旋转 0/4**（hanabi 2 + da_shi 2）仍失败；根因在 skeleton 找不到 system，**不是**本次
  purify 修复覆盖的 `p_staff_spacing_unmeasurable`；before 未跑 V 旋转，属本轮新暴露的既有边界，
  未在本任务修生产代码。几何变化条件不评像素坐标级 staff truth（`staff=skipped`），与 §2 同口径。

### 10.5 剩余失败条件（after；未改阈值/生产）

- **kletka（3 gate 失败，与 before 相同）**：`scale_140`：TAB F1=1.000（479/479），但
  `rest_glyph_f1=0.667`、`rest_cell_exact=0.5` 门失败；`contrast_p10` 与 `screenshot_070_q70`：
  TAB F1=0.9632（TP=445/479，FN=34，FP=0）、`fabrication=2`、`measure_coverage=0.8923`、
  rest 四项失败（0.667/0.5/0.5）。其余 17 条 pass；几何保持条件 staff truth 9/9 pass。
- **old_man_and_sea（2 gate 失败，均为 pilot 未跑的新条件）**：`shift_y_p8`：
  `tab_slide_notes=0.0` 门失败，TAB F1=0.9955（TP=110/111，FN=1，其余门 pass）；
  `screenshot_070_q70`：`tab_slide_notes=0.6667` 门失败，TAB F1=1.000（111/111）。
  即垂直平移 8px 与 0.7×截图压缩下 **TAB 滑音斜线检出**首先失守；其余（含 noise/JPEG/旋转）
  有 dump 条件全 pass；staff truth 9/9 pass。
- **hanabi（V；2 崩溃 + 6 gate 失败）**：`contrast_p10`：TAB F1=0.9959（2 FN），
  `rest_coverage`、`rest_abstain_rate` 与 staff truth 失败（head 285/303、hollow 13/19）；
  `noise_sigma8`：TAB F1=0.8916（TP=222、FP=29、FN=25）、`fabrication=46`、
  `rest_fabrication` 与 staff truth 失败（head 185/303）；`noise_sigma15`：TAB F1=0.9384
  （TP=236、FP=20、FN=11）、`fabrication=29`、`rest_glyph_f1`、`rest_fabrication` 与 staff truth
  失败（head 148/303）；`crop_in_2px`、`crop_out_2px`、`shift_x_p8` 三条**数字完全相同**：
  TAB F1=0.6723（TP=159、FP=67、FN=88）、`fabrication=67`、`measure_coverage=0.9275`、
  `crop_ok`/`rest_glyph_f1`/`rest_fabrication` 失败。其余：baseline、scale×4、brightness×2、
  contrast_m10、shift_y_p8、jpeg_q80/q50 与 screenshot_070_q70（F1=0.9959）pass；rotate ±2° 见上（崩）。
- **staff_gallery（无 measure truth；7/9 staff pass，2 fail）**：`contrast_p10`：
  head 641/648（缺 7），bar 23 的 sharp 临时记号漏检（`accidental_failed=1`），
  `counts_mismatch_bars=1`；`jpeg_q50`：head 645/648（缺 3，bar 76），`counts_mismatch_bars=1`。
  其余 7 条（含 brightness×2、contrast_m10、noise_sigma8/15、jpeg_q80）pass。
- **night_dancer**：20/20 全 pass（TAB F1=1.000；rest 全过；几何保持条件 staff 9/9 pass）。
- **da_shi_sui_xiong_kou（holdout，V）**：18/20 exit0（2 条旋转崩溃）；exit0 条件 audit
  `unexplained_ink_rate` 0.0495–0.1783（baseline 0.1084）、`explained_coverage` 0.8217–0.9505、
  measures 169–189（baseline 181）；仅有残差/行数观测，**无 accuracy truth**（audit truth skipped；
  stitch truth 为旧 V_row，当前 `ordered_sequence`，raw row 指标不作准确率）。

### 10.6 平均/最差 TAB F1 与 staff truth（after）

| unit | records | measured | crashes | gate failures | mean F1 (all) | min F1 (all) | mean F1 (perturb) | min F1 (perturb) | baseline F1 |
|---|---|---|---|---|---|---|---|---|---|
| **ALL dev measure** | **80** | **78** | **2** | **11** | **0.9841** | **0.6723** | **0.9833** | **0.6723** | 1.000 |
| kletka | 20 | 20 | 0 | 3 | 0.9963 | 0.9632 | 0.9961 | 0.9632 | 1.000 |
| night_dancer | 20 | 20 | 0 | 0 | 1.000 | 1.000 | 1.000 | 1.000 | 1.000 |
| old_man_and_sea | 20 | 20 | 0 | 2 | 0.9998 | 0.9955 | 0.9998 | 0.9955 | 1.000 |
| hanabi | 20 | 18 | 2 | 6 | 0.9355 | 0.6723 | 0.9317 | 0.6723 | 1.000 |

- 口径：`measured` = exit 0 且 measure dump 可评、TAB F1 非空；崩溃不计入 F1；`perturb` 不含
  baseline；gate failures 含 measure 门与 staff truth（同 `summary.gate_failures`）。
- staff truth（仅几何保持条件；其余 skipped）：kletka 9/9 pass（head 4320/4320、hollow 9/9）、
  night_dancer 9/9 pass（3168/3168、45/45）、old_man 9/9 pass（999/999、0/0）、
  **hanabi 6/9 pass**（head 2436/2727、hollow 135/145；fail：contrast_p10、noise_sigma8、
  noise_sigma15）、**staff_gallery 7/9 pass**（head 5822/5832、hollow 216/216；fail：
  contrast_p10、jpeg_q50）。表格见 `pilot_summary.md` §7.5/§7.6。
- da_shi 无 measure truth，不进入上表。

### 10.7 与 before 的一致性与保留核对

- **输入不变/可复现**：与 before 重叠的 52 个 (unit,condition) 输入 digest 全同；51 张
  `assessment/` 原图 sha 与 `baseline.json.inputs` 全同；所有非 baseline 输入位于
  `build/tmp/c3/full/perturb_inputs/` 且文件 sha 与 record 记录一致。
- **baseline 条件稳定**：5 个 dev 单元 baseline 条件与 before `baseline.json` 稳定字段对拍
  `consistent=true`；before 的 3 个 P 单元旋转崩溃在 after 变为 6/6 pass，其余 before 失败
  （kletka scale_140/contrast_p10/screenshot）在 after 复现。
- **before 证据未覆盖**：`ablation_b6.json`、`ablation.json`、`baseline_b6.json`、
  `baseline.json`、`loo.json`、`manifest.json`、`perturbation.json`、`sensitivity.json` 8 个
  JSON 的 sha256 与开工前一致；`README.md` 为**增量更新**（顶部/§8 加索引 + 本节 §10），
  §0–§9 原文保留；`pilot_summary.md` 由 report.py 重新渲染，仅 §5.2 一句更新、§6 加一行、
  追加 §7（旧表/旧数值未改）。
- **本轮改动（仅 C3 范围）**：`tools/assessment/protocols/common.py`（`STUB_ROOT` +
  `cli_command` 强制 `--provider stub --stub-path .../stub/<class>`）、`perturb.py`
  （`--staff-units/--holdout-units` 改 `nargs="*"` 以便分阶段传空）、`report.py`
  （`_measure_stats`/`_render_full_perturbation` 渲染 §7）、`tests/test_protocols.py`
  （+3 用例：stub 命令、空参数、§7 渲染；23 passed）、本 README、`pilot_summary.md`、
  新增 `perturbation_full.json`。**未改** C++、`assessment/thresholds.toml`、生产默认判定、
  C4 registry、A2/A5/A6 源码、before JSON；未 commit/push；未运行构建。

### 10.8 风险、局限与未做

1. **V 单元旋转仍是崩溃**（hanabi、da_shi 共 4 条，`E_SKELETON_FAILED`）：rotation 修复只验收了
   P 路径 6/6；V 路径是既有缺口/新暴露项，需另立任务定位（skeleton 在旋转后无 system）。
2. **V 域脆弱性**（新数据）：hanabi 在 crop±2px、shift_x、noise σ8/15、contrast+10 下 gate 失败，
   crop/shift_x 三条 TAB F1 均 0.6723（可能同一页/系统丢失模式，未确认根因）；P 单元
   old_man 在 shift_y/screenshot 下 `tab_slide_notes` 门失守。这些是真实失败信号，本轮**未调阈值、
   未改判定**。
3. **staff_gallery 光域失败**：contrast_p10 丢 7 头 + 1 accidental；jpeg_q50 丢 3 头。均为小幅
   staff 失败但触发硬门；未定位是阈值/字形/附点还是对齐问题。
4. 单 exe、单次跑；`deterministic` 门未跑（结果 JSON 字段仍 `not_run_single_pass`）；仅做输入
   digest 与 baseline 对拍，未做全量二跑；无多 seed 分布（噪声每条件固定一个 seed）。
5. **LOO/sensitivity 未对全量重算**：`loo.json`/`sensitivity.json` 仍是 before 52-record 版本；
   `ablation_b6.json` 仍是 4 单元 baseline；本轮只更新扰动，不重算 LOO/敏感性/消融。
6. 遗留 holdout split 无 accuracy truth（C1 测试集尚未补齐真 GP5 单元，S 暂缺；测试集覆盖
   缺口，不阻塞其它事项）；da_shi 仅残差/行数观测；
   S 语料、未见字体、换拍、DPI、真实手机/视频链路未覆盖。V/旋转/裁切用原图 border 中位色填边，
   几何条件不评像素坐标 staff truth。
7. `git dirty=true` 含其它 agent WIP（A5/A6-2/A2 等），**未编入当前 exe**；实测身份以 exe sha
   `d0f91591…` 为准，重建后需重跑才能代表新工作树。`build/tmp/c3/full/` 为生成物，不入库。

## CAL-1（2026-12-17）：C4 证据准入 / C1 测试集覆盖 / 多尺度网格

- **C4 证据准入**：`admission_baseline.md`（分层数字与迁移清单）+ `tools/calibration_evidence_manifest.json`
  + `python tools/calibration_evidence.py`；`check_calibration_registry.py --strict-evidence`
  已接入 `health_calibration_registry`（`cmake/Health.cmake`）。当前 444 规则：calibrated 2 /
  comment_only 22 / uncalibrated 420；owner assigned 4 / unassigned 440；px 规则 16 + px 豁免 4
  + px 清单 legacy 61。不编造分布；442 条 legacy 仍未标定。**C4 证据准入只看规则自身证据
  （unit/measured 或 derivation + owner + selection_method），不依赖 C1、不要求 holdout 纯度；
  缺证据按迁移清单继续补即可。**
- **C1 测试集扩充（原 holdout 口径已废止）**：现状覆盖观察 P 0/2、V 0/1、S 0/1（5 个 GP5 truth
  单元全在 dev：P4/V1；`HOLDOUT_UNITS` 的 da_shi/stay_with_me/yuai `truth=null`，仅
  audit/stitch truth；S 暂缺）。旧采集/标注/验收计划已归档
  `docs/archive/review/holdout_plan.md`，不再生效；`HOLDOUT_UNITS`/`holdout_audit.py` 只作
  遗留 split 与覆盖/缺口观测，`satisfied`/`--strict` 仅兼容保留（预期 exit 1，不接入 health、
  不作前置）。**C1 不阻塞任何事项**；未新增/伪造 truth、未改 `HOLDOUT_UNITS`。
- **多尺度网格**：`multiscale_grid.md`（协议/结果/失败项）与 `multiscale_grid.json`（单行摘要）；
  脚本 `tools/assessment/protocols/multiscale_grid.py`（core 66 / full 156 runs，离线 stub，
  结果 records 在 `build/tmp/calibration/multiscale/`）。仍只是 C3 回归，不能据此宣称泛化
  （C1 仅扩充测试集，不构成前置/准入）；未调默认阈值。
  **V-M2 后重跑（GRID-2，exe `fea5e92f…` / HEAD `ecaa779`）**：core 66/66 exit 0、crashes 0、
  gate_failures **8→6**；hanabi rotate −2° 三格 F1 .5385/.5155/.5185→**.9939/.9980/1.0**
  （1.00/1.40 pass；0.70 仅余 rest_glyph_f1/rest_fabrication）；残余 kletka ±2°@0.70（2 格）、
  hanabi noise σ15（3 格）、hanabi m2×0.70 rest（1 格）。p2×2.00 不在 core 轴（task-82 单独探针
  见 assessment §7.4）。`full`（156）本轮**未跑**；明细/失败清单见 `multiscale_grid.md`。
