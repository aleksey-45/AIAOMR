# C3 评估协议脚本（LOO / 扰动 / 消融 / 敏感性）

本目录是 `docs/plan/20261214_architecture_algorithm_plan.md` C3 的**协议脚本与 pilot 工具**。
只读生产代码、生产阈值与 assessment 门槛；不跑真实网络：`common.cli_command` 为每条 CLI 命令
显式传 `--class <P|V|S> --provider stub --stub-path tools/assessment/fixtures/stub/<class>`（class-hint
仍跳过 AI；显式 stub 回放杜绝默认 deepseek/网络）；
扰动输入只从 `assessment/` 原图派生到 `build/tmp/c3/`；不合成页、不改原图、不 commit。

结果与解读见 `docs/review/20261214_audit_evidence/calibration/`（README + `pilot_summary.md` +
`baseline.json` / `perturbation.json` / `loo.json` / `sensitivity.json` / `ablation.json` /
`manifest.json`；B6 续跑新增 `baseline_b6.json` / `ablation_b6.json`；全量扰动续跑新增
`perturbation_full.json`）。原始 dump/扰动图在 `build/tmp/c3/pilot/`，B6 续跑 dump 在
`build/tmp/c3/b6/`，全量扰动 dump/输入在 `build/tmp/c3/full/`（生成物，不入库）。

## 本次实际 pilot 与续跑（2026-12-16）

- baseline：5 dev（kletka、night_dancer、old_man_and_sea、staff_gallery、hanabi）+ 3 holdout
  （da_shi、stay_with_me、yuai）全部完成。
- **before pilot 扰动（截断，保留）**：仅完成 **52 records** —— kletka 20/20 条件、night_dancer 20/20 条件、
  old_man_and_sea 12 条件（baseline + scale×4 + rotate×2 + brightness×2 + contrast×2 +
  noise_sigma8）；按 lead 收尾要求停止扩量，**hanabi / staff_gallery / da_shi 扰动未跑**，
  old_man 余 8 条件未跑。结果由 `perturb.py --finalize-partial` 从
  `build/tmp/c3/pilot/perturbation.partial.json` 固化（`partial=true`，不伪造缺失 record）。
- 分析：`pilot.py --steps sensitivity loo ablation report manifest`（不跑 baseline/扰动 CLI）。
- **B6 trace 续跑（after，2026-12-16）**：新 exe（HEAD 94f4f04 构建，sha `f5e5b383…`）在 4 个
  dev 单元（kletka、night_dancer、staff_gallery、hanabi）重跑 baseline + ablation，
  结果 `baseline_b6.json` / `ablation_b6.json`；旧 pilot 的 `ablation.json` 等 before 证据保留。
  trace attempts/hits 已实测（7346/158），`accept→reject` TP/FP/FN 无逐候选 truth 仍不可得，
  首轮每页预算 `not_declared`；详见 calibration README §9 与 `pilot_summary.md` §5.2。
- **B6-2 规则净删与预算声明（2026-12-16）**：trace 顶层新增
  `rule_budgets:[{rule_id,budget_per_page,budget_source,enforced}]`，只声明保留的 8 条
  具名检查/placement/模板规则（`enforced=false`，observed_max 监控阈值，不改判定）；净删/合并
  10 条（旧名见 `docs/spec/measure_spec.md` §4.2 历史段；helper 真删，行为 guard 保留）。
  `ablation.py` 读取 `rule_budgets` 后 `budget_status=declared`、`budget.enforced=false`、
  逐规则带 `budget_per_page/budget_source/enforced/budget_total_observed`；旧/无声明 trace
  仍 `not_declared`。C6 `checks.budget_status` 同口径（declared/partial/not_declared）。详见
  `docs/spec/measure_spec.md` §4.2 与 B6-2 报告。
- **DE-RESCUE（2026-12-17）**：RESCUE-1 的内部消融开关（`AIAOMR_RESCUE_ABLATION`）、
  `src/measure/internal/rescue_ablation.hpp`、`test_rescue_ablation.cpp`、
  `protocols/rescue_ablation.py` 与 `common.run_cli_measure(env_extra=...)` 已删除；协议
  trace 改为 `schema_version=2`、`check_kind`（原 `rescue_kind`）、6 条 rule_id 改名
  `head.check.*` / `head.placement.offstaff_tolerance` / `rest.check.tab_unavailable` /
  `rest.template.extra_hook_gate`。`ablation.py` 的 rule kind 按 `.check.`→check、
  `.placement.`→placement、`.template.`→template 分类；per-page 计数为
  `check_*/placement_*/template_*`；`extended_markers_observed` 等取代旧救援命名。
  历史 `ablation.json` / `ablation_b6.json` 保留旧字段/旧 rule_id 仅作存档；用新 exe 重跑
  baseline 后才会产出新 schema 的 trace。
- **全量扰动续跑（after rotation/A6，2026-12-16）**：当前 exe（`d0f91591…`，HEAD 88e512e 构建）
  完成 **109/109 records**（old_man/hanabi/kletka/night 各 20 条件、staff_gallery 9 个几何保持
  条件、da_shi holdout 20 条件），结果 `perturbation_full.json`；`pilot_summary.md` 追加 §7；
  命令/覆盖/失败/均值见 calibration README §10。P 旋转 6/6 通过（before 6/6 崩溃）；V 旋转
  （hanabi、da_shi）仍 `E_SKELETON_FAILED`；另暴露 hanabi crop/shift/noise/contrast、
  old_man `tab_slide_notes`、staff_gallery contrast_p10/jpeg_q50 等失败，未改生产。
- **`pilot.py --resume` 会继续跑缺失 record**（复用同 exe sha 的已完成 record）；只想重算分析时
  用 `--steps sensitivity loo ablation report manifest`。完整重跑：清空 `build/tmp/c3/pilot` 后运行
  `pilot.py`（不加 `--resume`）。

## 固定命令（仓库根，必须用 `.venv`）

```powershell
# 1) baseline（当前 exe，逐单元跑 measure；5 dev + 3 holdout）
.\.venv\Scripts\python.exe tools/assessment/protocols/baseline.py `
    --out-root build/tmp/c3/pilot `
    --result docs/review/20261214_audit_evidence/calibration/baseline.json

# 2) 扰动/OOD（计划 109 条记录；before pilot 只跑完 52 条后停止，见上一节）
#    协议为每条 CLI 自动传 --provider stub --stub-path tools/assessment/fixtures/stub/<class>
#    （class hint 跳过 AI），不会走默认 deepseek/网络。
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py `
    --out-root build/tmp/c3/pilot `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline.json `
    --result docs/review/20261214_audit_evidence/calibration/perturbation.json

# 2b) after rotation/A6 的全量扰动续跑（109/109；--staff-units/--holdout-units 支持显式空列表，
#     便于分阶段 --resume 补齐）：命令见 calibration README §10.2；结果 perturbation_full.json。
#     dump/输入写 build/tmp/c3/full，不改 before 的 pilot/perturbation.json。

# 中断后可加 --resume 复用同一 exe 已完成 record（out_dir 存在且 exit_code 非 None；timeout 重跑）
# 只固化已完成的 partial（不跑 CLI）：
.\.venv\Scripts\python.exe tools/assessment/protocols/perturb.py --finalize-partial `
    --out-root build/tmp/c3/pilot `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline.json `
    --result docs/review/20261214_audit_evidence/calibration/perturbation.json

# 3) 敏感性（门槛 ±5%/±10%，只读 thresholds.toml）
.\.venv\Scripts\python.exe tools/assessment/protocols/sensitivity.py `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline.json `
    --perturbation docs/review/20261214_audit_evidence/calibration/perturbation.json `
    --result docs/review/20261214_audit_evidence/calibration/sensitivity.json

# 4) LOO（逐曲贡献 + 逐曲最优 vs 全局最优）
.\.venv\Scripts\python.exe tools/assessment/protocols/loo.py `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline.json `
    --perturbation docs/review/20261214_audit_evidence/calibration/perturbation.json `
    --result docs/review/20261214_audit_evidence/calibration/loo.json

# 5a) 旧 pilot 时点的消融探测（旧 exe 无 B6 trace → unavailable；before 证据，保留）
.\.venv\Scripts\python.exe tools/assessment/protocols/ablation.py `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline.json `
    --out-root build/tmp/c3/pilot `
    --result docs/review/20261214_audit_evidence/calibration/ablation.json

# 5b) B6 trace 续跑（新 exe；4 dev 单元；自动发现 dump 内 head/rest trace）
#     baseline：baseline.py --dev-units kletka night_dancer staff_gallery hanabi \
#         --holdout-units --out-root build/tmp/c3/b6 --result .../baseline_b6.json
.\.venv\Scripts\python.exe tools/assessment/protocols/ablation.py `
    --baseline docs/review/20261214_audit_evidence/calibration/baseline_b6.json `
    --out-root build/tmp/c3/b6 `
    --result docs/review/20261214_audit_evidence/calibration/ablation_b6.json

# 6) 摘要（读取 1–5 的 JSON 生成 pilot_summary.md）
.\.venv\Scripts\python.exe tools/assessment/protocols/report.py `
    --results-dir docs/review/20261214_audit_evidence/calibration `
    --out docs/review/20261214_audit_evidence/calibration/pilot_summary.md

# 一键编排（same defaults；manifest.json 记录命令/hash/耗时/退出码）
.\.venv\Scripts\python.exe tools/assessment/protocols/pilot.py --resume
# 只重算分析/摘要/manifest（复用现有 baseline.json + perturbation.json，不跑 CLI）：
.\.venv\Scripts\python.exe tools/assessment/protocols/pilot.py `
    --steps sensitivity loo ablation report manifest
# 从零全量：删除 build/tmp/c3/pilot 后去掉 --resume
```

脚本退出码：0 = 数据收集/分析完成（单元级 CLI 退出码记录在结果 JSON 的 `run.exit_code`，
非 0 会进入 `summary.crashes`；不会因模型/算法失败而让脚本伪装成“通过”）；异常/缺输入非 0。

自测（合成小 fixture，不读/改 assessment 语料）：

```powershell
.\.venv\Scripts\python.exe -m pytest tools/assessment/protocols/tests -q
```

## 文件

| 文件 | 职责 |
|---|---|
| `common.py` | 路径/种子/哈希/CLI 只读调用（`run --until measure --dump`；强制 `--provider stub --stub-path tools/assessment/fixtures/stub/<class>`）、`score_run`（复用 `evaluate_measure` / `staff.evaluate` / audit summary）、harness 封装、崩溃清单、门槛方向判断 |
| `transform.py` | 20 个固定条件的确定性图像变换 + 噪声种子派生 + 输入 sha/尺寸记录；只写 `build/tmp/c3` |
| `baseline.py` | 5 dev（GP5 measure/staff truth）+ 3 holdout（audit/stitch 最小 truth）baseline；记录 exe/git/输入 sha/退出码/耗时 |
| `perturb.py` | 逐 (unit, condition) 生成输入 → 跑 CLI → 评分 → 记录；`--resume`；`--staff-units/--holdout-units` 可显式为空（分阶段补跑）；baseline 条件与 `baseline.json` 对拍 |
| `sensitivity.py` | `[measure]` 10 个门槛 × {0.90,0.95,1.00,1.05,1.10} 的 baseline/扰动曲面；关键算法阈值只做 ±% 数值清单（不测决策影响） |
| `loo.py` | TAB/staff/audit 逐曲微平均 LOO 与贡献；门槛乘数逐曲最优 vs 全局最优 vs LOO 选择（baseline + 扰动）；扰动稳健性 LOO |
| `ablation.py` | 探测 dump 中 trace/rule_id/扩展判定标记；解析 B6 `head/rest_decision_trace.json`（schema 2，cells[].decision_trace[] + 顶层 rule_budgets，page 回填）与通用/规则表/显式 `--trace`；按 rule_id/单元/页聚合 attempts/hits/passed/accepted/score/阈值/原因/预算；rule kind 按 `.check.`/`.placement.`/`.template.` 前缀（check/placement/template）；无 truth 标签时禁用具名检查后的 accept→reject TP/FP/FN 明确 not_computed；有 rule_budgets → budget_status=declared（observed_max，enforced=false），无声明标 not_declared；旧 dump → unavailable |
| `report.py` | 纯函数渲染 `pilot_summary.md`；有 `perturbation_full.json` 时追加 §7（覆盖/F1 均值最差/旋转核对/staff/holdout/失败清单） |
| `pilot.py` | 一键编排 + `manifest.json`（命令、seed、exe sha、输入/输出 sha、退出码、耗时） |
| `tests/test_protocols.py` | 30 个自测：门槛边界、LOO/最优选择数学、零门槛不变性、trace 聚合、B6 trace/page 回填/hit 口径、B6-2 rule_budgets 声明口径、空 staff/holdout 参数、强制 stub 回放命令、变换确定性/方向/原图不变、报告骨架/B6/§7 全量渲染 |

## 固定条件（`transform.py::CONDITIONS`）

`baseline`、`scale_070/085/115/140`、`rotate_p2deg/m2deg`、`brightness_m10/p10`、
`contrast_m10/p10`、`noise_sigma8/15`、`crop_in_2px`、`crop_out_2px`、
`shift_x_p8`、`shift_y_p8`、`jpeg_q80/q50`、`screenshot_070_q70`（共 20）。

- 噪声：`SEED=20261214`，逐页种子 `sha256(f"{seed}|{unit}|{page_index}|{condition}")[:8]`
  → `numpy.random.default_rng`（PCG64）；同环境同参数重复生成字节一致。
- 尺寸/裁剪/平移/旋转：PIL；平移为整数像素切片（内容不插值）；旋转/扩边用原图 border 中位色填充；
  `jpeg_q*` 写真实 `.jpg`（单次编码）；`screenshot_070_q70` 为 0.70x→JPEG q70→解码→放大回原尺寸。
- `geometry_preserving=True` 的条件（baseline/亮度/对比度/噪声/JPEG）才评像素坐标级 staff truth；
  几何变换条件（缩放/旋转/裁切/平移/截图压缩）的 staff truth 标 `skipped`，只评 measure 内容指标。
- 原图 sha 在生成前后核对未变；所有条件输出在 `build/tmp/c3/pilot/perturb_inputs/`。

## 评分与口径

- 评分复用 `aiaomr_assess`：`measure.evaluate_measure`（tab_note_f1/fabrication/
  measure_coverage/rest_*/crop_ok/fatal_free）、`staff.evaluate`、`audit.json.summary`、
  harness `evaluate_audit/evaluate_stitch`。本包不重新实现读谱或阈值。
- `--until measure --dump`（class hint）与 assessment 的 `--until write --dump-level core`
  在 kletka 对拍时 measure/skeleton/staff/rests/audit dump **逐字节一致**；purify/report.json
  仅 `duration_ms` 不同。baseline 单跑，`deterministic` 门标 `not_run_single_pass`（报 pending），
  `content_status` 忽略 deterministic，其余 gate 与 assessment 同口径。
- LOO：TAB 以 `(cell,string,fret)` 多重集 TP/FP/FN（`evaluate_measure` 同口径）做微平均；
  staff 以 head/hollow/counts/accidentals 做微平均；贡献 = global − leave-one-out。
- 逐曲最优 vs 全局最优：全部门槛同乘 k∈{0.90,0.95,1.00,1.05,1.10}；单元通过 = 全部可用门
  在 k 下通过；global optimum 最大化通过单元数/通过率；逐曲最优 = 该曲通过的 k 中最近 1.0；
  LOO 在其余曲上选 k 再作用于留出曲。零门槛（fabrication=0 等）乘 k 仍为 0，标 invariant。
- 门槛敏感性只改**内存中的评估乘数**，`assessment/thresholds.toml` 未被写入。
- 算法关键阈值（head 具名检查等 7 个）只从源码只读列出 ±5%/±10% 数值；决策影响未测
  （dump 无候选级 score/decision、task-46 禁止改生产代码/重建）→ `not_measured`，不声称尖峰/平台。

## 已知边界 / 未执行（pilot）

- **before pilot 扰动截断（保留）**：仅 kletka/night_dancer 全 20 条件、old_man 12 条件；
  hanabi（V）、staff_gallery、全部 holdout 扰动与 old_man 余 8 条件未执行；LOO 稳健性条件数不等
  （19/19/11）。**after 全量续跑已完成 109/109**（`perturbation_full.json`，见 calibration README
  §10）：P 旋转 6/6 通过；剩余失败为 V 旋转（hanabi、da_shi `E_SKELETON_FAILED`）、hanabi
  crop/shift/noise/contrast、kletka scale_140/contrast_p10/screenshot、old_man
  `tab_slide_notes`（shift_y/screenshot）、staff_gallery contrast_p10/jpeg_q50。LOO/sensitivity/
  ablation 未对全量重算（仍为 before/B6 版本）。
- **遗留 holdout split（`HOLDOUT_UNITS`，历史命名）无可用 accuracy truth**：`audit_truth` 在 P2-8 后一律 skipped；
  `da_shi_sui_xiong_kou` 的 `stitch_truth.json` 仍为旧 `V_row` 标注，但 manifest 已改为
  `ordered_sequence`（A1 后页序拼接），harness raw row 只有 1/15 命中（recall 0.067），
  已在 `baseline.json.truth_assessment` 标 `comparable=false`，**不作准确率**。holdout 仅作
  audit 残差与扰动观测；C1 测试集尚未补齐真 GP5 单元（S 暂缺），这是测试集覆盖缺口，
  不是其它事项的前置/阻塞（C1＝扩充测试集；旧 holdout 计划已归档，不再生效）。
- **消融**：before（旧 exe）dump 无 `decision_trace`/`rule_id`/`rescue_kind`（历史名）→ `ablation.json`
  `unavailable`，仅 da_shi 38 个 `notehead_score` 标记；B6 续跑（新 exe，4 dev 单元）后
  `ablation_b6.json` 已聚合 8 个 rule_id / 7346 attempts / 158 hits 与逐页观测。
  `accept→reject` 的 TP/FP/FN 仍不可得（trace 无逐候选 truth 标签）；B6 首轮每页预算
  `not_declared`，B6-2 后 trace 带 `rule_budgets`（保留 8 条，observed_max，enforced=false）
  → `budget_status=declared`；`rest_ablation`（A0/A1 变体）仍 unavailable。未编造数字。
- **DPI**：管线按像素处理（无 DPI 输入/用途），不另设 DPI 条件；由 `scale_*` 覆盖分辨率变化。
- **OOD 新语料**（未见字体/换拍/新多小节版式）未执行（需补充测试单元/覆盖；C1 测试集扩充可承接，
  但不是前置/阻塞）；现有语料均 4/4 拍，
  多小节休止已有 night_dancer 8 / old_man 8 / hanabi 16（baseline 实测）；换拍 0 覆盖。
- C++ 重建/ctest、真实 VLM/网络、全量 assessment、holdout 真值重锚定均不在本任务范围。

## 后续接入

1. B6 trace 已接入：`ablation.py` 自动发现 `staff/head_decision_trace.json` 与
   `measure/rest_decision_trace.json`（cells[].decision_trace[]；page=-1 用
   `skeleton.measures[].page` 回填），也支持通用 `decision_trace.json`/规则表与显式 `--trace`。
   DE-RESCUE 后为 schema 2：`check_kind`（原 `rescue_kind`）、6 条保留 rule_id 按
   `head.check.*`/`head.placement.*`/`rest.check.*`/`rest.template.*`；历史 before dump
   （schema 1）不再兼容，仅作存档。
   B6-2 起 trace 顶层 `rule_budgets` 声明保留规则预算（`budget_per_page/budget_source/
   enforced`）；`ablation.py` 读取后设置 `budget_status/declared` 与规则级
   `budget_total_observed`。预算为 observed_max 监控阈值，非判定门；旧 trace 无该键时
   仍 `not_declared`。
   B6 续跑用 `ablation.py --baseline baseline_b6.json --out-root build/tmp/c3/b6 --result
   ablation_b6.json`（不要覆盖 before 的 `ablation.json`）。trace 若带
   `truth∈{tp,fp,fn}` + `accepted:bool` 才会计算 accept→reject 的 TP/FP/FN；B6 当前不带，
   因此 `not_computed`。聚合结果不会把缺失字段补 0。
2. C1 新增 GP5 测试单元 / 新 OOD 语料加入 `assessment/` 后，在 `pilot.py` 的 `--dev-units` /
   `--holdout-units` 对应位置登记（`holdout` 仅为遗留 split 命名；是否参与调参不是门槛）；
   `split_of` 自动分开；若 truth/模式变化，更新 `common.stitch_truth_status` 的可比性判定前
   先重新锚定 truth。C1 仅扩充测试集，不设准入/前置，没有事项等待 C1。
3. 若 C4 registry 提供 rule_id↔阈值→候选 score 的 dump 映射，可在 `sensitivity.py` 增加
   候选级重判（不改生产阈值）；当前仅门槛曲面是实测。

## CAL-1 多尺度网格（2026-12-17）

`multiscale_grid.py`：固定 `V_rotate_x_scale` / `P_rotate_x_scale` / `V_noise_x_scale`（core 66 runs）
与 contrast / JPEG / screenshot / 模拟 DPI / P 光度（full 156 runs）；轴值固定为 scale
{0.70,1.00,1.40}、rotation {-2°,0,+2°}、noise σ{8,15}、contrast {0.90,1.10}、jpeg q{50,80}、
screenshot(0.70,q70)、dpi {150,200}（300dpi 基准模拟）。每个 cell 先非 scale 轴后 scale；
输入只从 `assessment/` 原图派生到 `build/tmp/calibration/multiscale/`，强制
`--provider stub --stub-path tools/assessment/fixtures/stub/<class>`；不改原图/不调默认阈值。
完整 records 只写 `build/tmp/`；单行摘要写
`docs/review/20261214_audit_evidence/calibration/multiscale_grid.json`，解读见同目录
`multiscale_grid.md`。固定矩阵是 C3 回归，不能据此宣称泛化；C1 只是扩充测试集（真实单元/
GP5 truth/覆盖），不设准入门；旧 holdout 采集计划已归档到
`docs/archive/review/holdout_plan.md`（不再生效）。

```powershell
# 只打印固定计划（不跑 CLI）
.\.venv\Scripts\python.exe tools/assessment/protocols/multiscale_grid.py --plan-only
# core（66 runs；固定 stub；结果 build/tmp，单行摘要入库）
.\.venv\Scripts\python.exe tools/assessment/protocols/multiscale_grid.py `
    --suite core --out-root build/tmp/calibration/multiscale `
    --results build/tmp/calibration/multiscale/multiscale_grid.results.json `
    --summary-json docs/review/20261214_audit_evidence/calibration/multiscale_grid.json
```

自测：`pytest tools/assessment/protocols/tests -q`（新增 multiscale 5 项：固定 plan 计数/轴、
identity/geometry 标记、生成确定性/原图不改、摘要聚合、`--plan-only`）。C3 的
`CONDITIONS`/`perturbation_full.json` 口径不变（仍 20 条件）。

另：`holdout_audit.py` 只读盘点 C1 测试集覆盖/缺口（遗留 `HOLDOUT_UNITS` split 命名）：
当前 P=0/2 V=0/1 S=0/1（5 个真 GP5 truth 单元全在 dev：P4/V1；S 暂缺）、`satisfied=False`；
`satisfied`/`--strict` 仅兼容保留、`--strict` 预期 exit 1，**不是准入门、不接入 health、
不作任何事项的前置**。旧 holdout 采集/验收计划已归档到 `docs/archive/review/holdout_plan.md`，
不再生效；C1＝扩充测试集，不阻塞任何事项。
