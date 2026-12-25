# 工具/协议长文件审阅：字体/BLSME 与 C3 评估协议

> 只读审阅；未运行生成命令、未改源码/数据，只写本报告。行号以本次读取时工作树为准（当前有未提交改动）。
> 行数口径：`len(Path(f).read_text(encoding="utf-8").splitlines())`。父任务 prompt 中的 1373/1264/… 是去空行数；本文使用物理行，括号内给出去空行数供对照。
> 依据：`AGENTS.md:47`（文件档位只约束 `.cpp`/独立 `.hpp`；Python 工具不在登记内，一句话能说清职责就不拆）、`docs/archive/plan/20261221_file_merge_plan.md:43-55`（§2.1 粗判）、`tools/assessment/protocols/README.md:121-122,137-139,247-249`（协议自测已删）、`docs/research/font_matrix_study.md:24-40`、`docs/archive/reports/20261223_t01_blsme_assets.md:336-364`。

## 0. 结论先行

- **没有“必须拆”的文件。** 8 个文件都是 dev-only，产品运行链不依赖 Python；行数本身不是档位门禁。
- **唯一明确的混装候选是 `tools/font_templates.py`**：原型生成与“合成验证集 + Python 参考评分器”共处一文件。若 T01/T24 证据仍需可复算，建议把验证/评分半部拆成独立模块（约 630 行）；若确认证据冻结、不再复算，退役验证半部比拆分更省。
- **`tools/assessment/protocols/report.py` 不建议拆，先决定去留。** 它是固定历史证据的 Markdown 渲染器；只读实测当前代码已无法复现已提交的 `pilot_summary.md`（旧 `rescue` schema 与新 `check/placement/template` 口径不一致），继续按行拆只会把漂移扩散。
- **`perturb.py` 先同文件去重**（`run_perturbation` 与 `finalize_partial` 重复汇总逻辑），不要拆模块。
- **`multiscale_grid.py` 先统一故障汇总口径**（`run_grid` 与 `build_summary` 的 crashes 判据不同），不要拆。
- **`font_template_export.py`、`common.py`、`ablation.py`、`loo.py` 均不应拆**；只做小范围去重/死代码清理。

## 1. 调用关系与验证现状

| 文件 | `__main__` | 被谁 import | 仓库测试 | 实际入口/消费者 |
|---|---:|---|---|---|
| `tools/font_templates.py` | L1387-1388 | 无 Python 导入方 | 无 | 独立 CLI；输出 manifest/PNG/validation 目录；`font_template_export.py` 通过文件读取，不是 import |
| `tools/font_template_export.py` | L1472-1473 | 无 Python 导入方 | 无 | 独立 CLI；输出 `.inc`/export manifest；产品 C++ 直接 include 生成的 `.inc`，不依赖 Python |
| `tools/assessment/protocols/report.py` | L955-956 | 无 | 无 | 独立 CLI；读 `docs/archive/review/20261214_audit_evidence/calibration/*.json`，写 `pilot_summary.md` |
| `tools/assessment/protocols/ablation.py` | L822-823 | 无 | 无 | 独立 CLI；读 baseline dump/trace，写 `ablation*.json` |
| `tools/assessment/protocols/multiscale_grid.py` | L739-740 | 无 | 无 | 独立 CLI；`--plan-only` 或跑 CAL-1 网格，写 build/tmp + 单行 summary |
| `tools/assessment/protocols/common.py` | 无 | 8 个协议模块：`report`/`ablation`/`multiscale_grid`/`loo`/`perturb`/`baseline`/`sensitivity`/`transform` | 无 | 共享只读运行/评分适配层；无 CLI |
| `tools/assessment/protocols/loo.py` | L565-566 | 无 | 无 | 独立 CLI；读 baseline/perturbation，写 `loo.json` |
| `tools/assessment/protocols/perturb.py` | L536-537 | 无 | 无 | 独立 CLI；跑扰动/评分，或 `--finalize-partial` 固化 partial |

补充事实：

- `tools/tests`、`tools/assessment/protocols/tests` 均不存在；`protocols/README.md` 明确原 `test_protocols.py`（29 个自测）及 multiscale 自测已随 2026-12-19 清理删除。`python/aiaomr_assess/tests` 未发现 import/调用这些脚本的测试。
- `tools/assessment/protocols/__init__.py` 只有说明，无导出；各脚本用 `try: from common import … except ImportError: from .common import …` 兼容脚本/包方式，但实际入口是直接跑脚本。
- 本次只读核对：3 对 committed `.inc` 与 `build/tmp` 导出**哈希一致**（`clef_acc_template_data.inc`、`head_prototype_data.inc`、`rest_template_data.inc`）；归档的 `clef_acc/manifest.json`、两个原型 PNG 与 build 一致；归档 `validation_digest.json` 与 build 一致（SHA-256 `da5a65fe…`）。这说明字体链的产物当前是可对拍的，但**没有自动化测试在守护**，只能靠重新生成 + 哈希/`--check`。
- `report.py` 内存渲染（不写文件）得到 30,987 字符，已提交 `pilot_summary.md` 为 31,070 字符；差异集中在 §5：已归档 `ablation_b6.json` 仍是 `rescue_markers_observed` / `head.rescue.*` / `per_page.rescue_attempts` 旧 schema，而当前 `report.py` 读 `check/placement/template` 与 `check_attempts`，因此 per-page 列渲染为 `None/None`。这是“先裁决去留”的直接证据。

## 2. 逐文件

### 2.1 `tools/font_templates.py`

**1) 行数、职责、入口/被引用**

- 1388 行（去空行 1264）。
- 职责：从 5 个 BLSME OFL 字体渲染字形，生成 head/rest 与 clef/acc 原型（k-medoids/mean、NCC、LOO、contact sheet、manifest）；clef/acc 还生成合成验证集并用 Python 参考评分器输出 `scores.jsonl` / `validation_summary.json` / `validation_digest.json`。
- 入口：`main()` L1322-1384，`__main__` L1387-1388；无 Python 导入方、无测试；文档入口见 `docs/archive/reports/20261222_blsme_template_generation.md`、`docs/archive/reports/20261223_t01_blsme_assets.md`；产物经文件系统交给 `font_template_export.py`。

**2) 结构地图**

| 区间 | 内容 |
|---|---|
| L31-60 | `FONT_FILES`、`CLASSES`（7 类 head/rest）、`CANONICAL_PX`/`INNER_PX`/`RENDER_PX`、`MAX_K`/`MIN_K`、`COVERAGE_TARGET`、`ABBREVIATIONS` |
| L62-104 | `CLEF_ACC_CLASSES`（5 类固定 K）、`CLEF_ACC_REF_DEG`、`SMUFL_STAFF_SPACES_PER_EM`、`CLEF_ACC_SCALES`、`VALIDATION_PAD_PX`、`VALIDATION_CONDITIONS`、`HARD_NEGATIVE_CLASS/SCALES/CONDITIONS` |
| L107-112 | `Glyph` dataclass |
| L115-323 | 共享字形原语：`render_glyph` 115-122、`canonicalize` 125-138、`make_glyph` 141-148、`ncc` 151-152、`pairwise_ncc` 155-159、`set_partitions` 162-182、`medoid` 185-188、`best_partition` 191-205、`build_prototypes` 208-244、`loo_scores` 247-256、`silhouette` 259-279、`candidate_summary` 282-308、`choose` 311-317、`alpha_to_image` 320-323 |
| L326-370 | `write_contact_sheet`（head/rest 接触表） |
| L373-475 | `_ordered_groups`、`_mean_variant`、`select_mean_partition` 386-426、`loo_with_fixed_k` 429-454、`clef_acc_k_candidates` 457-475 |
| L478-606 | `write_clef_acc_contact_sheet` 478-521、`generate_clef_acc_manifest` 524-606；`_pairwise_dist` 609-611 仍属 manifest 侧 |
| L614-1241 | **合成验证与参考评分**：`_sha_seed`、`_render_source_alpha`、`_target_alpha`、`_apply_condition`、`_make_patch`、`_save_gray`、`_load_alpha`、`_tight_observation`、`_load_proto`、`_resample_binary_nearest`、`_score_prototype`、`_bank_scores`、`_classify`、`_stats`、`_group_summary`、`_bank_summary`、`_subset`、`_compact_group`、`_validation_digest`、`generate_clef_acc_validation` 992-1241 |
| L1244-1319 | `generate_head_rest`（head/rest 17 原型） |
| L1322-1388 | `main`：`--suite {head-rest, clef-acc}`、`--out`、`--validation-out`、`--skip-validation`；`__main__` |

**3) 判断：可拆有利（拆出合成验证/参考评分器）；不是“必须拆”**

理由：

- 验证/评分区 L614-1241 约 628 行，占文件 45%；有独立的常量（`CLEF_ACC_SCALES`、`VALIDATION_CONDITIONS`、`HARD_NEGATIVE_*`）、独立输出（images、scores、validation summary/digest）、独立变更原因（T20/T22/T24 阈值证据、退化条件、参考评分器）。`--skip-validation` 也说明它是可选阶段。
- 该段自述为“Python reference model；T02 C++ kernel is authoritative”（L1186-1208），与“生成产品模板资产”是不同性质的职责；混在一起容易把研究评分器误当产品生成逻辑。
- 但：没有测试/导入方，产物就是契约；拆分要新增模块、处理同目录 import/lazy import，并验证大量 PNG/JSON。因此不是“必须”，而是在**需要继续维护验证集**时值得拆。

**4) 若拆：边界、行数、风险、验证**

- 建议边界（两文件，不切 head/rest 与 clef/acc manifest）：
  - 新 `tools/font_clef_acc_validation.py`：搬 L614-1241 的验证/评分函数，加验证专用常量（L75-104 中 `CLEF_ACC_SCALES`、`VALIDATION_PAD_PX`、`VALIDATION_CONDITIONS`、`HARD_NEGATIVE_*`），搬 `hashlib`/`shutil` 依赖；预计 **约 660 行**。
  - `font_templates.py` 保留共享字形原语、head/rest 生成、clef/acc manifest 生成、CLI；预计 **约 730-750 行**。`_pairwise_dist`（L609-611）留给 manifest 侧；`generate_clef_acc_validation` 作为显式 API 被 `main` 调用。
- 行为风险：
  - 循环 import：验证模块需要 `render_glyph`/`make_glyph`/`loo_with_fixed_k`/`alpha_to_image`/`ABBREVIATIONS`/`CLEF_ACC_CLASSES`/`FONT_FILES`/`CLEF_ACC_REF_DEG`/`RENDER_PX`/`SMUFL_STAFF_SPACES_PER_EM`。应在 `main` 内 lazy import 验证模块（或让验证模块独立 CLI），避免顶层互相 import。
  - 路径/相对导入：脚本从仓库根运行，`tools/` 不是 package；新模块与 `font_templates.py` 同目录，直接 `from font_templates import …` 可行，但需固定“从仓库根运行”的约束。
  - 输出字符串/键名/排序/`source` 字段（如 `generator`、`source` 指向 build 路径）不能改；`--skip-validation` 与 stdout 汇总必须保留。
- 验证命令（拆分后，先写 build/tmp 对比，不覆盖归档）：
  - `.\.venv\Scripts\python.exe tools\font_templates.py --suite head-rest --out build/tmp/font_study/templates_split`
  - `.\.venv\Scripts\python.exe tools\font_templates.py --suite clef-acc --skip-validation --out build/tmp/font_study/clef_acc_templates_split`
  - `.\.venv\Scripts\python.exe tools\font_templates.py --suite clef-acc --out build/tmp/font_study/clef_acc_templates_split --validation-out build/tmp/font_study/clef_acc_validation_split`
  - 对比 `manifest.json`、原型 PNG、`validation_summary.json`、`validation_digest.json`、`scores.jsonl` 的 SHA-256；基线可取当前 `build/tmp/font_study/` 和归档 `docs/research/figures/blsme/clef_acc/`。
  - `.\.venv\Scripts\ruff.exe check tools/font_templates.py tools/font_clef_acc_validation.py`

**5) 死代码/重复/数据表可抽离点（只指出）**

- 静态调用图：顶层函数均可从 `main` 到达，未发现不可达函数；没有可删的顶层死代码。
- 重复：
  - `write_contact_sheet` L326-370 与 `write_clef_acc_contact_sheet` L478-521 几乎同构（仅 label 宽、行集合、输出名不同），可抽一个通用接触表 helper。
  - `_pairwise_dist` L609-611 与 `build_prototypes` L212-214、`silhouette` L264-266 的内联距离计算重复。
  - `_mean_variant` L378-383 与 `build_prototypes` mean 分支 L226-230 的零均值/单位方差归一化重复。
  - `select_mean_partition` L392-395 与 L421-425 重复计算同一批 mean prototype。
  - `_load_alpha` L710-711 与 `font_template_export.load_alpha` L168-171、`_render_source_alpha` L627-629 的 alpha 读取/转换重复。
  - `generate_head_rest` L1247-1249 与 `generate_clef_acc_manifest` L525-527 的缺字体检查重复。
  - 两处硬编码 `C:/Windows/Fonts/arial.ttf`（L338-339、L489-490）；dev-only 可接受，但不是可移植实现。
- 数据表：`FONT_FILES`、`CLASSES`、`CLEF_ACC_CLASSES`、`VALIDATION_CONDITIONS`、`HARD_NEGATIVE_*`、`ABBREVIATIONS`。若同时改 `font_template_export.py`，可考虑 `tools/font_asset_data.py` 收口共享字体/类/常量；当前值已冻结、仅两脚本使用，不急于新增模块。
- 退役选项：T24 已落地、归档 digest 与 build 一致。如果确认不再重算 T01/T24 合成证据，**退役验证半部**（保留归档 digest/报告）比拆分更少代码；但 `tools/calibration_registry.py:1522-1633` 仍引用 T01 合成证据，直接删前应先确认复算责任。

### 2.2 `tools/font_template_export.py`

**1) 行数、职责、入口/被引用**

- 1473 行（去空行 1373）。
- 职责：读取 `font_templates.py` 的 manifest + 128×128 mean PNG，生成产品可消费的 head/rest `.inc`（readable + compact 两布局）与 clef/acc `.inc`/export manifest；`--check` 校验 build export 与已安装头文件。
- 入口：`main()` L1422-1469，`__main__` L1472-1473；无 Python 导入方、无测试；文档/复现入口见 `docs/archive/reports/20261223_t01_blsme_assets.md:336-364`；产品 C++ include 其输出（`src/measure/staff/head/head_prototype_data.inc`、`src/measure/staff/rest/rest_template_data.inc`、`include/aiaomr/common/glyph_templates/clef_acc_template_data.inc`）。

**2) 结构地图**

| 区间 | 内容 |
|---|---|
| L42-143 | 常量/数据表：`HEAD_*` 几何、`HEAD_CLASSES`、`HEAD_CLASS_FRAMES`（63-82）、`HEAD_DEPRECATED_SUGGESTED_FRAMES`（85-89）、`HEAD_LEAD_APPROX_FRAMES`（91-95）、`REST_KINDS`（102-107）、`REST_PROPOSAL_ALTERNATIVES`/`REST_PROPOSAL_EVIDENCE`（108-129）、`CLEF_ACC_CLASSES`（134-140） |
| L146-226 | 共享工具：`_lround`、`_sha256`、`_f`、`_bool`、`_write_lf`、`load_alpha`、`ink_bbox`、`mean_source_bbox_deg`、`mean_max_bbox_deg`、`rotated_bbox`、`fit_ellipse_frame` |
| L229-460 | head/rest 记录与构建：`HeadRecord` 229-264、`RestRecord` 267-286、`build_head` 289-368、`_validate_head` 371-389、`build_rest` 392-436、`_validate_rest` 439-460 |
| L463-570 | clef/acc：`ClefAccRecord` 466-495、`build_clef_acc` 498-539、`_validate_clef_acc` 542-570 |
| L573-765 | clef/acc 导出：`_clef_acc_bank_metadata` 573-609、`render_clef_acc_inc` 612-686、`build_clef_acc_export_manifest` 689-765 |
| L768-1081 | head/rest 渲染：`_class_frame_manifest` 768-822、`render_head_inc` 825-903、`render_rest_inc` 906-963、`render_compact_head_inc` 966-1032、`render_compact_rest_inc` 1035-1081 |
| L1084-1244 | `build_manifest`（head/rest export manifest） |
| L1247-1284 | `_file_info`、`_render_variant` |
| L1287-1419 | `_run_head_rest_export` 1287-1359、`_run_clef_acc_export` 1362-1419 |
| L1422-1473 | `main`：`--suite`、`--templates-dir`、`--out`、`--compact`、`--check`、`--install-inc`；`__main__` |

**3) 判断：不应拆；先做同文件精简/共享常量收口**

- 一句话职责成立：“把 BLSME 原型确定性导出为产品 `.inc`/manifest，并校验导出与安装副本一致”。两个 suite 是同一导出的数据变体，不是两个独立工具。
- 拆 clef/acc 的收益有限：head/rest 导出单独仍约 1000 行；拆后还要把 `load_alpha`/`ink_bbox`/`mean_source_bbox_deg`/`rotated_bbox`/`_file_info`/`_write_lf` 等抽成第三个 helper 模块，并处理双 import 路径。没有测试，风险大于收益。
- 产品端 `.inc` 是生成物，`--check` 是最直接的字节级回归门；本次只读哈希已验证 3 个 committed `.inc` 与 build export 一致。应保留该闭环，不要按行拆散渲染器与 manifest 构造。
- 若未来格式改动，优先在文件内抽 helper，而不是按 suite 分文件。

**4) 不拆理由/精简建议**

- 不建议新建 `font_clef_acc_export.py`；如果确实要做，预计 clef/acc 侧约 400-450 行、head/rest 侧仍约 900-1000 行，并新增共享 helper 文件（约 100-150 行），总体文件数增加而主文件未显著变小。
- 同文件精简（可选）：
  - `build_head` L318-326 与 `build_clef_acc` L511-512 的 nibble 行转换可抽 `_nibble_rows(alpha)`。
  - `HeadRecord` L255-264 与 `ClefAccRecord` L485-495 的 `canvas_width`/`canvas_height`/`hex` 重复，可抽 base/mixin（收益小，非必要）。
  - `render_head_inc` L891-899 与 `render_compact_head_inc` L1020-1028 的 class frame 输出块重复；`render_rest_inc` L954-959 与 `render_compact_rest_inc` L1072-1077 的 kind begin/count 块重复。
  - `_run_head_rest_export` L1316-1338 与 `_run_clef_acc_export` L1384-1410 的 check/write 循环重复，可抽 `_check_outputs`/`_write_outputs`。
  - `render_clef_acc_inc` L673-674 连续调用两次 `_clef_acc_bank_metadata(records)`，可复用一次结果。
- 验证（若只做同文件去重）：重新生成到临时目录，与当前 `build/tmp` 导出及 committed `.inc` 做哈希/`--check`；`.\.venv\Scripts\ruff.exe check tools/font_template_export.py`。`--suite clef-acc --check` 校验 build export 与已安装 clef/acc 头文件；head/rest 的 `--check` 只校验 build export（没有安装路径参数）。

**5) 死代码/重复/数据表可抽离点（只指出）**

- 静态检查：顶层名称均被引用，未发现不可达函数；`HEAD_DEPRECATED_SUGGESTED_FRAMES`、`HEAD_LEAD_APPROX_FRAMES`、`REST_PROPOSAL_ALTERNATIVES`、`REST_PROPOSAL_EVIDENCE` 不是死代码，它们只被写入 export manifest（历史/证据字段）；若 manifest 不再需要保留这些历史说明，才可删。
- 跨文件重复：
  - `render_clef_acc_inc` L651-657 内联的字体缩写表与 `font_templates.ABBREVIATIONS` 重复。
  - `SMUFL_STAFF_SPACES_PER_EM`、`CLEF_ACC_REF_DEG`、`REST_BASE_DEG`、`HEAD_CANONICAL_PX` 等常量与 `font_templates.py` 各自维护；类名/字体名也各有一份。
  - `load_alpha`、alpha 读取/裁剪/归一化逻辑与 `font_templates.py` 重复。
- 数据表：`HEAD_CLASS_FRAMES`、历史 frames、`REST_KINDS`、proposal 说明、`CLEF_ACC_CLASSES`。若未来两边要同步改，优先抽共享数据模块；当前冻结，不必为行数抽。

### 2.3 `tools/assessment/protocols/report.py`

**1) 行数、职责、入口/被引用**

- 956 行（去空行 903）。
- 职责：读取固定 C3 证据 JSON，渲染 `pilot_summary.md`；包含 before pilot（§0-§6）与全量扰动续跑（§7）两套固定版式。
- 入口：`main()` L945-952，`__main__` L955-956；无导入方、无测试；被 `protocols/README.md:111-115`、`docs/archive/review/20261214_audit_evidence/calibration/README.md:26-30` 引用。

**2) 结构地图**

| 区间 | 内容 |
|---|---|
| L16-97 | 小工具：`_resolve`、`_load`、`_fmt`、`_pct`、`_table`、`_short_stderr_tail`、`_mean`、`_staff_value_sum`、`_measure_stats` |
| L100-387 | `_render_full_perturbation`：§7.1 身份 114-139；§7.2 覆盖 141-162；§7.3 矩阵/§7.4 F1 汇总 164-227；§7.5/7.6 staff 229-278；§7.7 holdout 280-302；§7.8 旋转核对 304-364；§7.9 崩溃/门失败 366-386 |
| L390-935 | `render_report`：加载 392-398；标题/环境 400-414；§1 baseline 416-480；§2 扰动 482-598；§3 LOO 600-745；§4 敏感性 747-794；§5 消融 796-922；§6 复现 924-935；最后调用 §7 渲染 933-934 |
| L938-956 | `build_parser`、`main`、`__main__` |

**3) 判断：先精简；退役候选（不拆）**

- 不拆：它只有一个职责“把一组固定 JSON 渲染成一篇固定 Markdown”。按 §1-§7 拆文件会让同一份输出契约分散到多个模块，修改一个字段要跨文件同步；没有独立复用价值，也没有测试。`_render_full_perturbation` 只是同一文档的另一波证据，不是独立产品能力。
- 先精简：§2 与 §7 有大量同构表格逻辑（见下），可抽同文件 helper；删除未使用的 `sys`。
- 退役候选：`pilot_summary.md` 是 2026-12-16/17 的历史证据；当前 `report.py` 已与归档 JSON schema 漂移（见 §1 只读实测），不能作为“当前可复现摘要”的可靠入口。若维护者确认历史摘要不再重生成，建议直接退役 `report.py`，保留已提交摘要与 JSON，而不是拆成多个文件；若仍要重生成，先修复 schema 兼容/决定目标版本，再做同文件去重。
- 注意：即使只做去重，当前 `render_report` 的基线应是“改前当前输出”，不是 committed `pilot_summary.md`（两者已不同）；若以 committed 为目标，需先做 schema 修复，不能把 `None/None` 当正常结果。

**4) 不拆理由/若保留的精简边界**

- 可抽（同一文件内，约 100-130 行可净减）：
  - 记录矩阵：§2.3 L520-550 ↔ §7.3 L177-201。
  - staff 表：§2.4 L552-573 ↔ §7.6 L257-278。
  - holdout 表：§2.5 L575-598 ↔ §7.7 L280-302。
  - 失败表：§2.1/2.2 L499-518 ↔ §7.9 L366-386。
  - 可形成 `_render_measure_matrix`、`_render_staff_gallery`、`_render_holdout`、`_render_failures` 四个内部 helper；不新增模块。
- 验证：改前先把当前 `render_report` 输出写到 `build/tmp` 作为基线；改后再渲染到另一个临时文件，做逐字节比较；同时核对 committed 摘要，确认差异只来自既有 schema 漂移而不是本次重构。`.\.venv\Scripts\ruff.exe check tools/assessment/protocols/report.py`。

**5) 死代码/重复/数据表可抽离点（只指出）**

- 死代码：`import sys`（L6）未使用。
- 重复：上述四组表格；`if baseline:` 在 L403 与 L416 重复；`_resolve` L16-18 与 `ablation.py:63-65`、`loo.py:36-38`、`perturb.py:51-53` 重复（可考虑进 `common`，但非本次拆分）。
- 数据：无模块级大表；主要是内联 Markdown 段落和 §7 的固定标题/口径说明。历史口径文本本身是输出的一部分，不建议抽成“通用文案表”后隐藏语义。

### 2.4 `tools/assessment/protocols/ablation.py`

**1) 行数、职责、入口/被引用**

- 823 行（去空行 768）。
- 职责：扫描 baseline dump 的 trace/规则命中字段，解析 B6 `head/rest_decision_trace.json`（schema 2）与显式 `--trace`，按 rule_id 聚合 attempts/hits/passed/accepted/score/threshold/reason/budget，输出消融 JSON；无 truth 标签时明确不计算 accept→reject。
- 入口：`main()` L808-819，`__main__` L822-823；无导入方、无测试；`protocols/README.md:98-109,133`。

**2) 结构地图**

| 区间 | 内容 |
|---|---|
| L50-60 | `TRACE_FILE_NAMES`、`B6_TRACE_NAMES`、`TRACE_KEYS`、`EXTENDED_EVIDENCE_KINDS` |
| L63-108 | `_resolve`、`_is_int`/`_is_number`、`_load_json`、`_extract_rule_budgets` |
| L111-196 | `_cell_page_map`、`scan_dump` |
| L199-267 | `_extract_entries`、`_entry_is_hit`、`_entry_kind`、`_entry_is_check_marked` |
| L270-432 | `aggregate_trace_entries`（核心聚合） |
| L435-477 | `_accept_reject`（有 truth 标签才计算） |
| L480-522 | `_new_page_bucket`、`_per_page` |
| L525-795 | `run_ablation`：收集 probe、显式/自动 trace、聚合、预算、per-page、结果字典 679-787 |
| L798-819 | `build_parser`、`main`；`__main__` 822-823 |

**3) 判断：不应拆**

- 一句话职责成立：解析并聚合规则命中/预算，产出消融 JSON。`scan_dump`（探测）、`aggregate_trace_entries`（聚合）、`_accept_reject`（可选 TP/FP/FN）是同一协议的不同步骤；拆成模块后每个模块只有一个调用方，属于 AGENTS §2.1 所说的“单调用 helper 不是模块”。
- 823 行并不构成必须拆的规模（Python 工具也不在 C++ 档位登记内）；dev-only，无测试，拆分的 import/验证成本高于收益。
- `run_ablation` 271 行虽长，但主要是结果 schema 组装；可在同文件拆成 `_collect_*`/`_build_result` 子函数，不需要新模块。

**4) 不拆理由/精简建议**

- 不建议拆 `trace_parser.py`/`aggregation.py`/`cli.py`。如果未来有第二个消费者（如 report 直接复用聚合），再抽公共解析模块。
- 同文件小清理：
  - 删除未使用的 `B6_TRACE_NAMES`（L55）；`TRACE_FILE_NAMES` 已包含这两个文件名。
  - `run_ablation` 在 L580 与 L638 对同一 unit 各调一次 `_cell_page_map`（重复读 skeleton.json）；可缓存 `page_map`。
  - `future_contract`/`coverage`/`reason` 等大段输出契约（L679-787）可抽为常量或 `_result_contract`，但这是可读性优化，不是拆分理由。
- 待核对（非拆分结论）：`protocols/README.md:15-16` 写“全部声明 → budget_status=declared”，代码 L662 使用 `any(rule["budget_per_page"] is not None)`。若部分规则声明、部分未声明，全局会报 `declared`；请 owner 确认是“任一”还是“全部”口径。

**5) 死代码/重复/数据表可抽离点（只指出）**

- 死代码：`B6_TRACE_NAMES` L55。
- 重复：`_cell_page_map` 同 unit 读两次（L580、L638）；其余聚合逻辑基本单份。
- 数据：`TRACE_FILE_NAMES`/`TRACE_KEYS` 是解析兼容表；`future_contract` 是输出契约文本；无大 dict 表。若 schema 继续演进，建议把 `future_contract` 与 `TRACE_*` 表放一起，但当前不抽。

### 2.5 `tools/assessment/protocols/multiscale_grid.py`

**1) 行数、职责、入口/被引用**

- 740 行（去空行 691）。
- 职责：固定 CAL-1 多尺度网格（9 个 suite，core 66 / full 156 runs）的规划、原图派生输入、CLI 运行、只读评分、单行摘要。
- 入口：`main()` L706-736，`__main__` L739-740；无导入方、无测试；`protocols/README.md:223-249`、`docs/architecture/threshold_policy.md:75`。

**2) 结构地图**

| 区间 | 内容 |
|---|---|
| L65-108 | `GRID_SCHEMA_VERSION`、`GRID_ROOT`/`DEFAULT_GRID_OUT_ROOT`、`V_UNITS`/`P_UNITS`、`SCALE_AXIS`/`ROTATION_AXIS`、`GRID_SUITES`（86-105，9 个 dict）、`SUITE_BY_NAME`/`CORE_SUITE_NAMES`/`FULL_SUITE_NAMES` |
| L111-216 | `_axis_values`、`_value_label`、`_step_for`、`_step_geometry_preserving`、`_step_identity`、`expand_suite` 182-202、`plan_grid` 205-216 |
| L219-273 | `generate_grid_inputs` |
| L276-313 | `_role_of`、`_cell_fingerprint`、`_stat_block` |
| L316-429 | `build_summary`（按 suite 统计 F1/崩溃/门/audit，生成单行摘要） |
| L432-649 | `run_grid`（plan、resume、生成输入、CLI、score、harness、partial、结果/summary） |
| L652-675 | `plan_only_payload` |
| L678-703 | `_display_source`、`build_parser` |
| L706-740 | `main`、`__main__` |

**3) 判断：不应拆；先统一故障汇总口径**

- 一句话职责成立：固定矩阵的可重复回归协议。`GRID_SUITES` 只被本协议使用，没有第二消费者；拆数据模块/规划模块会为单调用增加 import，收益低。
- 协议脚本是独立 CLI，无测试；拆 `plan.py`/`runner.py`/`summary.py` 会把同一份 task/record schema 分散，且 `plan_only` 与 `run_grid` 共用 plan 数据，改动需同步多处。保持在 740 行内更可控。
- 真正值得先做的是**消除 `run_grid` 与 `build_summary` 的重复故障计算**：两者目前可能给出不同的 crash 数。

**4) 不拆理由/精简建议**

- 同文件去重：
  - `run_grid` L577-593 用 `crash_list(records)`（`common.py:628-653`，包含 `expects_measure` 缺 measure dump 的判据）生成 `result["summary"]["crashes"]`；`build_summary` L338-364 自己重算，只查 skeleton/exit/timeout，未查 `expects_measure`/measure dump。若 skeleton 在、measure 缺失，两个 summary 的 crashes 会不一致。
  - 建议抽 `_record_failures(records)`（或把 `run_grid` 已算出的 crashes/gate_failures 传入 `build_summary`），保证 `multiscale_grid.results.json.summary` 与 `multiscale_grid.summary.json.totals` 同口径。
- 验证：`.\.venv\Scripts\python.exe tools/assessment/protocols/multiscale_grid.py --plan-only`（应仍为 core 66 / full 156；只读不写文件）；改后跑一次小规模/完整网格到 `build/tmp`，对比 `results.summary` 与 `summary.totals`；`.\.venv\Scripts\ruff.exe check tools/assessment/protocols/multiscale_grid.py`。
- 注意：当前 `build/tmp/calibration/multiscale/multiscale_grid.results.json` 不存在，只有归档单行摘要；完整结果需重跑，不能仅靠现有摘要验证。

**5) 死代码/重复/数据表可抽离点（只指出）**

- 死代码：未发现不可达顶层函数。
- 重复：上述 crash/gate 汇总（L338-364 与 L577-593）；`_axis_values` 每次调用新建 dict（小）。
- 数据表：`GRID_SUITES`（9 个 suite 的 name/scope/units/axes/purpose）和轴值映射是固定矩阵数据；只服务本协议，可抽但当前不建议。`_cell_fingerprint` 的字段集合是摘要契约的一部分，改动需与归档摘要对拍。

### 2.6 `tools/assessment/protocols/common.py`

**1) 行数、职责、入口/被引用**

- 719 行（去空行 626）。
- 职责：C3 协议共享的只读运行/评分适配层：路径与默认单元、哈希/JSON/时间、git/exe 信息、`UnitInfo`、CLI 命令构造与运行、measure/staff/audit 评分包装、harness 行、崩溃清单、truth 可比性、门槛方向判断。
- 入口：无 `main`/`__main__`；被 8 个协议模块 import（见 §1）；无测试。它是库，不是脚本。

**2) 结构地图**

| 区间 | 内容 |
|---|---|
| L26-77 | 路径（`ROOT`/`ASSESSMENT`/`PYTHON_DIR`）、`sys.path`、`SEED`、`PROTOCOL_SCHEMA_VERSION`、`CLASSES`、默认单元/输出根、`STUB_ROOT` |
| L80-145 | `utc_now`、`sha256_bytes/file/json`、`read_json`/`write_json`、`git_state`、`exe_info`、`library_versions` |
| L148-209 | `UnitInfo`（属性含 split/stitch_domain/rows/staff truth/expected/truth 路径）、`find_unit`、`load_units` |
| L212-258 | `input_hashes`、`thresholds_info`、`ensure_under`、`reset_dir` |
| L261-363 | `_cli_env`、`cli_command`（强制 class hint + 离线 stub）、`display_command`、`run_cli_measure` |
| L366-426 | `_short_metric`、`_numeric`、`metric_measured`、`compute_tab_counts` |
| L429-460 | `_staff_summary` |
| L463-615 | `score_run`（measure/staff/audit/skeleton 评分汇总，153 行） |
| L618-653 | `harness_rows`、`crash_list` |
| L656-695 | `stitch_truth_status`、`audit_truth_status` |
| L698-719 | `gate_passes`、`__all__`（38 项） |

**3) 判断：不应拆（共享适配层）；若评分继续增长再评估 `scoring.py`**

- 这是唯一有多调用方的模块（8 个 import），属于 merge plan §2.1 所说“稳定共享协议、多调用方的内部接口，可以留独立文件”。拆成 `common.py` + `scoring.py` 看似清晰，但：
  - `baseline`/`perturb`/`multiscale_grid` 3 个使用评分的脚本会新增 import；其他脚本虽不直接用 `score_run`，但 `common` 仍是统一入口，拆后还要维护两套导入样板；`tools/` 不是 package，脚本入口约束更脆。
  - 没有测试，`common` 的评分口径是全协议共同基线，拆后更难保证一致。
  - 719 行未到需要强拆的规模；当前改动集中在评分时，整文件改比跨文件改更直接。
- 未来边界（仅备选）：若 `score_run` 继续增长或出现非协议消费者，可把 `compute_tab_counts`/`metric_measured`/`_staff_summary`/`score_run`（约 250 行）抽到 `scoring.py`；`common` 保留路径/单元/CLI 运行。现在不做。

**4) 不拆理由/精简建议**

- 保留单一 `common.py`；最多加文件内分区注释，不按行拆。
- 可清理：`HOLDOUT_UNITS` 从 `aiaomr_assess.harness.harness_common` 导入并放进 `__all__`，但仓库内无消费者（只在本文件出现）；若没有外部脚本依赖，可删导入与 `__all__` 项，或明确作为兼容再导出保留。
- 可考虑把 4 个脚本重复的 `_resolve(path_text)` 收进 `common`（report/ablation/loo/perturb 各 3 行）；这是减少重复，不是拆文件。
- 验证：`ruff`；对 8 个 import 方做 import/`--help` 冒烟；如改 `score_run`，需用同一 baseline dump 对拍 `baseline.json` 的 `scores` 字段（当前 `build/tmp/c3/pilot` 未见 baseline.json，需从归档结果或重跑取得）。

**5) 死代码/重复/数据表可抽离点（只指出）**

- 无顶层死函数；`HOLDOUT_UNITS` 为“仅再导出、无消费者”的候选清理项。
- 重复：`_resolve` 在 4 个协议脚本重复；`_mean` 在 report/loo 各自实现；`_short_metric`/`metric_measured` 与 `aiaomr_assess` 的评估逻辑有意保持同口径（并有 self_check），不是可随意删除的重复。
- 数据：默认单元表 L73-77、`__all__`；无大 dict。若抽 `scoring.py`，`__all__` 需同步，属于未来选项。

### 2.7 `tools/assessment/protocols/loo.py`

**1) 行数、职责、入口/被引用**

- 566 行（去空行 519）。
- 职责：对 baseline/perturbation 做 TAB/staff/audit 的 leave-one-out 贡献与扰动稳健性；对全部门槛乘数 k 做逐曲/全局/LOO 选择。
- 入口：`main()` L550-562，`__main__` L565-566；无导入方、无测试；`protocols/README.md:91-95,133`。依赖 `sensitivity.GATE_DIRECTIONS`/`MULTIPLIERS`（L27、L33）。

**2) 结构地图**

| 区间 | 内容 |
|---|---|
| L36-68 | `_resolve`、`_mean`、`_median`、`_min`、`_micro`、`_measure_units` |
| L71-128 | `tab_loo` |
| L131-184 | `staff_loo` |
| L187-209 | `audit_loo` |
| L212-232 | `_composite_pass`、`_gate_specs`、`_select` |
| L235-307 | `gate_selection_baseline`（baseline 的逐单元通过/LOO k 选择） |
| L310-405 | `gate_selection_perturbation`（记录级通过率/LOO） |
| L408-499 | `robustness_loo` |
| L502-539 | `compute_loo`（结果组装） |
| L542-566 | `build_parser`、`main`、`__main__` |

**3) 判断：不应拆**

- 一句话职责成立：对 C3 结果做 LOO 与门槛乘数选择分析。`tab_loo`/`staff_loo`/`audit_loo` 是同一输出 JSON 的不同指标段；`gate_selection_*` 与 `robustness_loo` 共享 `_composite_pass`/`_select`/`_measure_units`。
- 两个 gate selection 函数虽相似，但一个按“单元是否全过”计分、一个按“记录通过率”计分，不能为去重强行合并；拆成两个文件会让 `compute_loo` 的结果 schema 跨文件。
- 566 行，无死函数；独立 CLI，无测试。拆分的收益主要是文件更短，不是边界更清晰，符合“不应拆”。

**4) 不拆理由/精简建议**

- 保持单文件；不拆 `metric_loo.py`/`threshold_selection.py`。若未来出现第二个消费者，再抽纯函数。
- 小清理：删除未使用的 `import sys`（L17）；`_resolve` 与 common 的统一见 §2.6；`_mean` 等与 report 的小重复可不处理。
- 验证：`ruff`；用同一 baseline/perturbation 重算并对比 `loo.json` 的 `baseline`/`perturbation` 数值字段（排除 `generated_at`/`git` 等）。当前归档 `loo.json` 存在，可作为字段级基线。

**5) 死代码/重复/数据表可抽离点（只指出）**

- 死代码：未使用的 `sys`。
- 重复：`_resolve`、`_mean`；`gate_selection_baseline` 与 `gate_selection_perturbation` 的选择/LOO 结构相似但语义不同，不建议合并。
- 数据：无大表；`definition` 文本是输出的一部分。

### 2.8 `tools/assessment/protocols/perturb.py`

**1) 行数、职责、入口/被引用**

- 537 行（去空行 503）。
- 职责：按 (unit, condition) 生成扰动输入、跑 CLI measure、只读评分、记录 partial，并汇总 crashes/gate failures/baseline 对拍；`--finalize-partial` 从 partial 固化结果。
- 入口：`main()` L507-533，`__main__` L536-537；无导入方、无测试；`protocols/README.md:69-83,131`。

**2) 结构地图**

| 区间 | 内容 |
|---|---|
| L51-83 | `_resolve`、`_condition_list`、`plan_tasks` |
| L86-128 | `_baseline_fingerprint`、`_baseline_consistency` |
| L131-133 | `_derive_baseline_fingerprint_doc`（未被调用） |
| L136-364 | `run_perturbation`：resume 165-177、循环 182-281、crash/gate 283-299、by_unit 300-316、结果 318-364 |
| L367-481 | `finalize_partial`：读 partial 378-385、crash/gate 386-401、by_unit 402-418、结果 428-476 |
| L484-504 | `build_parser` |
| L507-537 | `main`、`__main__` |

**3) 判断：先精简（不拆）**

- 一句话职责成立：跑/固化 C3 扰动协议。`run_perturbation` 与 `finalize_partial` 共享同一 record 格式和 summary 口径；它们之间的重复是**函数级重复**，应抽同文件 helper，而不是拆模块。
- 拆分 `runner.py`/`summary.py` 只会制造单调用模块，且 `finalize_partial` 与 `run_perturbation` 都要用 summary 逻辑，拆后反而更容易不一致。

**4) 不拆理由/精简建议**

- 抽同文件 helper（预计减少约 50-70 行重复）：
  - `_gate_failures(records)`：L284-299 与 L387-401 重复。
  - `_by_unit(records, crashes)`：L300-316 与 L402-418 重复。
  - `_used_conditions(records)`：L321-323 与 L419-421 重复。
  - `_conditions_payload(used_conditions)`：L349-353 与 L460-464 重复。
  - `_partial_parameters(...)` 与结果公共字段（`generated_at`/`git`/`thresholds`/`parameters`/`summary`）可按需抽；注意 `finalize_partial` 的 `exe_ref`/`partial`/`partial_reason`/`role_units` 与 run 不同，不要过度合并。
- 死代码/冗余：删除 `_derive_baseline_fingerprint_doc` L131-133（无调用）；删除函数内重复的 `import json` L167（模块顶层已 import）。
- 验证：`.\.venv\Scripts\ruff.exe check tools/assessment/protocols/perturb.py`；现有 `build/tmp/c3/{pilot,full}` 未见 `perturbation.partial.json`（已核对），不能直接跑 `--finalize-partial`；可用现有 `perturbation_full.json` 的 `records` 造临时 partial 到 `build/tmp`，分别跑改前/改后 `--finalize-partial`，对拍 `summary`（crashes/gate_failures/by_unit/baseline_consistency）与 `parameters`；或重跑最小 `--units kletka --conditions baseline` 子集。

**5) 死代码/重复/数据表可抽离点（只指出）**

- 死代码：`_derive_baseline_fingerprint_doc`；嵌套 `import json`。
- 重复：上述四组汇总逻辑；`_baseline_fingerprint` 与 `multiscale_grid._cell_fingerprint` 字段集合相似但用途不同（前者含 `measured`、后者含 `measure_available` 等），不建议为“像”而合并。
- 数据：`_condition_list` 依赖 `transform` 的条件表；`parameters`/`summary` 是输出契约；无大表。

## 3. 汇总表

| 文件 | 物理/非空行 | 一句话职责 | 入口/引用 | 判断 | 下一步 |
|---|---:|---|---|---|---|
| `tools/font_templates.py` | 1388 / 1264 | BLSME head/rest、clef/acc 原型生成；clef/acc 合成验证与参考评分 | `__main__`；无 import 方/测试；输出供 export 按文件读取 | **可拆有利**（验证/评分半部） | 需复算则拆出约 630 行验证模块；否则退役验证半部 |
| `tools/font_template_export.py` | 1473 / 1373 | 把原型导出为产品 `.inc`/manifest，并提供 `--check` | `__main__`；无 import 方/测试；产品 C++ include `.inc` | **不应拆**（先精简） | 保留单文件；抽 nibble/check/frame helper；共享常量可选 |
| `tools/assessment/protocols/report.py` | 956 / 903 | 将固定 C3 证据 JSON 渲染为 `pilot_summary.md` | `__main__`；无 import 方/测试；历史证据文档 | **先精简；退役候选** | 先裁决是否还重生成；不拆；保留则同文件去重 |
| `tools/assessment/protocols/ablation.py` | 823 / 768 | 解析 trace 并聚合规则命中/预算/可选 TP-FP-FN | `__main__`；无 import 方/测试；README | **不应拆** | 删 `B6_TRACE_NAMES`、缓存 page map；核对 budget 口径 |
| `tools/assessment/protocols/multiscale_grid.py` | 740 / 691 | CAL-1 固定多尺度网格的规划/运行/摘要 | `__main__`；无 import 方/测试；README/threshold_policy | **不应拆**（先精简） | 统一 `run_grid` 与 `build_summary` 的 crashes/gate 口径 |
| `tools/assessment/protocols/common.py` | 719 / 626 | C3 协议共享的只读运行/评分适配层 | 无 `__main__`；8 个模块 import；无测试 | **不应拆** | 保持；清 `HOLDOUT_UNITS` 再导出；评分增长再评估 `scoring.py` |
| `tools/assessment/protocols/loo.py` | 566 / 519 | LOO 贡献与门槛乘数选择分析 | `__main__`；无 import 方/测试；README | **不应拆** | 删未用 `sys`；保持 |
| `tools/assessment/protocols/perturb.py` | 537 / 503 | 扰动运行/评分/partial 固化与汇总 | `__main__`；无 import 方/测试；README | **先精简** | 抽 summary helper；删死 helper 与重复 import；不拆 |

## 4. Top 建议

1. **先裁决 `report.py`（不拆）。** 当前内存渲染与 committed `pilot_summary.md` 不一致，且归档 `ablation_b6.json` 是旧 `rescue` schema；在 schema 未统一前，拆分只会扩大漂移。若历史摘要不再重生成，直接退役；若保留，先修复/明确目标 schema，再做同文件表格 helper 去重。
2. **`perturb.py` 同文件去重。** 抽 `_gate_failures`/`_by_unit`/`_used_conditions`/`_conditions_payload`，删除 `_derive_baseline_fingerprint_doc` 与嵌套 `import json`。这是低风险、约 50-70 行的净简化，不需要新模块。
3. **`multiscale_grid.py` 统一故障汇总。** 用同一 helper 计算 `results.summary` 与单行 summary 的 crashes/gate failures，避免 `expects_measure` 口径差；先跑 `--plan-only` 确认 66/156 不变，再对拍 summary。
4. **`font_templates.py` 视证据复算需求二选一。** 需保留 T01/T24 复算：把 L614-1241 + 验证常量拆到 `font_clef_acc_validation.py`（约 660 行），`font_templates.py` 降至约 730-750 行；不再复算：退役验证半部，保留归档 digest/报告。两者都比继续把参考评分器混在产品模板生成脚本里好；不要拆 head/rest 与 clef/acc manifest。
5. **`font_template_export.py` 保持单文件。** 仅做 helper 去重与共享常量收口；每次改动以重新生成 + `--check`/哈希为准，不要按 suite 拆成多个渲染文件。
6. **`common.py`/`ablation.py`/`loo.py` 保持。** `common` 是 8 个调用方的共享适配层，当前不拆；`ablation`/`loo` 是单协议分析，无死函数（仅 `B6_TRACE_NAMES`、`sys` 等小清理）。若 `common.score_run` 再增长，再单独评估 `scoring.py`。

## 5. 本次未做/边界

- 未运行任何生成/评估命令；字体产物只做了只读哈希对比，未验证重新生成后的完整字节一致性（拆分后必须补）。
- 未运行 C++ 测试/健康门；本次结论基于源码结构、静态调用图、文档与只读文件对比。仓库没有覆盖这些脚本的自动化测试，验证只能靠输出对拍 + `ruff`。
- 行号/行数为本次读取快照；若并行工作树继续改动，请以复核时为准。
- 除本报告外未修改源码/数据；未执行 git 操作。
