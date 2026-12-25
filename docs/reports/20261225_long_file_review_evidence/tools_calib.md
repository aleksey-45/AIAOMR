# 长工具脚本审阅：calibration / layers / real signature

- 审阅日期：2026-12-25（Asia/Shanghai），只读架构审阅。
- 工作目录：`E:\Workspace\AIAOMR`。
- 范围：`tools/calibration_registry.py`、`tools/check_calibration_registry.py`、`tools/check_layers.py`、`tools/real_signature_measure.py`；顺带核对 `tools/check_px_thresholds.py`。
- 纪律：只读；除本报告外未修改任何文件；未执行 `--build` / `--freeze` / `--dump`；未做任何 git 操作。只运行了只读检查器，并在内存中调用了 `build_registry`/`render_markdown` 做复算（不写文件）。
- 行数口径：官方 = `len(Path(f).read_text(encoding="utf-8").splitlines())`；括号内为“非空行”口径（即 prompt 给出的 3296/1227/790/623）。
- 适用范围提醒：`tools/file_size_tiers.py` 只登记 `src/**`（385 条 `src/` 路径、0 条 `tools/` 路径），这四个 Python 工具**不受**文件行数档门禁约束；判断依据是职责、依赖与变更成本，不是门禁红线。

## 0. 只读基线（本次审阅的实测证据）

| 文件 | 官方行数 | 非空行 | 字节 |
|---|---:|---:|---:|
| `tools/calibration_registry.py` | 3415 | 3296 | 171,081 |
| `tools/check_calibration_registry.py` | 1283 | 1227 | 62,927 |
| `tools/check_layers.py` | 891 | 790 | 37,525 |
| `tools/real_signature_measure.py` | 681 | 623 | 30,681 |
| `tools/check_px_thresholds.py`（顺带） | 482 | 433 | 21,656 |

只读复核结果（均未写文件）：

1. `calibration_registry.py` 内存复算：`build_registry(root, existing)` 的 `dump_json` 与当前 `tools/calibration_registry.json` 逐字节相等（`True`）；`render_markdown(current_registry)` 与当前 `docs/spec/calibration_registry.md` 逐字节相等（`True`，114,792 chars / 1124 行）。当前 registry：493 条规则（skeleton 136 + measure 136 + constexpr 221）；calibrated 2 / comment_only 35 / uncalibrated 456；constexpr 豁免 109；样本引用 173 行。**说明**：当前工作树有未提交改动，以上是审阅时点工作树的数字（与 AGENTS §1 的 494/222 记录不同）；本报告只按当前树判断拆分，不推断差异成因。
2. `check_calibration_registry.py --strict-evidence`：exit 0，violations=0。输出要点：thresholds 8 groups/136 keys；measure 4 structures/14 groups/136 keys；constexpr 330 occurrences/321 unique names（registered 221 / exempt 109）；sample_refs 173 行（mapped 47 行→37 规则，unmapped 126）；evidence calibrated=2 / comment_evidence=35 / uncalibrated=456；classification decision=431 / pipeline_support=62；admission measured=2 / derived=112 / legacy=379 / new_or_changed=25，所有预算当前值均在基线内（如 uncalibrated 362/362、comment_only 17/17）。
3. `check_layers.py` 默认与 `--strict-submodules`：exit 0。`--verbose`：470 个源文件、14 个公共头、measure 内部 include 边 146 条；公共头预算 7 项（如 skeleton 557/560、writers 83/83）。
4. `real_signature_measure.py`：7 组硬编码输入（`seq_probe`、`t21_probe`、`staff_fixtures`、`p_geometry_perf`、`font_study`、`assessment/P/*/*/expected` 等）在审阅时点全部存在；`build/tmp/real_sig_study/` 有 350,265 字节 JSON、9,098 字节 CSV 和 14 个 preview PNG（14:57–15:04 生成）。未运行该脚本（它会写 `build/tmp`）。
5. `check_px_thresholds.py`：官方 482 行（非空 433），<500，不纳入本次审阅；仅记录它是 `health_px_thresholds --strict` 入口（`cmake/Health.cmake:51`），直接读 `tools/px_threshold_manifest.json` 与 `tools/calibration_registry.json`。

## 1. `tools/calibration_registry.py`（3415 行）

### 1.1 职责与依赖

- 职责：C4 calibration registry 的**生成器 + 被 checker 复用的解析/发现库**，一个 TU 混装四类工作：
  1. 规则发现/解析：skeleton `SkeletonThresholds`（8 组/136 键）、measure 四个阈值结构（4/14/136）、全 `src` + `api.hpp` 的 constexpr 扫描与自动分类、样本引用映射、out-of-scope 汇总；
  2. 证据种子/合并：`MEASURE_DERIVED_SEEDS` 与既有 registry 的 measured/derivation/owner 等人工字段保留；
  3. 人读文档生成：`render_markdown`（9 节，457 行）；
  4. JSON 读写与 CLI：`--inventory`（默认也打印 inventory）、`--build`（写 JSON+md）、`--render`（仅 JSON→md）。
- 只依赖标准库：`argparse/json/re/sys/collections.Counter/pathlib/typing`；无 cv2/numpy，不构建、不访问网络、不跑流水线。
- 依赖方：
  - `tools/check_calibration_registry.py` 以 `cr` 导入，用到 **22 个模块属性**：`SCHEMA_VERSION/REGISTRY_ID/CALIBER_VERSION/SNAPSHOT_DATE/UNITS/STATUS_BY_EVIDENCE/EVIDENCE_STATUSES/SELECTION_METHOD_UNRECORDED/OWNER_UNASSIGNED/THRESHOLD_SOURCE/THRESHOLD_SYMBOL/SAMPLE_NAME_PATTERNS`，以及 `parse_threshold_groups/parse_config_groups/measure_records/measure_rule_lines/parse_out_of_scope/collect_constexpr/collect_sample_references/infer_threshold_unit/infer_constexpr_unit/render_markdown`。这是拆分时的主要兼容面。
  - ctest `health_calibration_registry`（`cmake/Health.cmake:49`，`--strict-evidence`）只直接跑 checker；但 checker 的判定依赖上述 `cr.*` 解析/渲染，**间接依赖本脚本**。
  - `tools/check_px_thresholds.py`、`tools/calibration_evidence.py` 只读 `tools/calibration_registry.json`，不 import 本脚本。
  - `--build/--render/--inventory` 为人工/文档流程调用（AGENTS §2.6/§4、多份报告）；不在 ctest 中，没有生产者自动运行它。
  - 生成物：`tools/calibration_registry.json`（562,693 字节，单行）、`docs/spec/calibration_registry.md`（1124 行）；当前均可由当前树逐字节复现。

### 1.2 结构地图

| 区间 | 行数 | 占比 | 内容 |
|---|---:|---:|---|
| 1–141 | 141 | 4.1% | docstring（1–38）、import、元数据/状态/单位常量、源路径、`MEASURE_STRUCTURE_SPECS`、`GROUP_RE`/`FIELD_RE`/`CONSTEXPR_RE`/`SAMPLE_REF_RE`、`SAMPLE_NAME_PATTERNS`/`TAG_PATTERNS` |
| 143–372 | 230 | 6.7% | **constexpr 分类/豁免/单位数据表**：4 个豁免 `frozenset`（41/49/7/5 名）、`EXEMPT_DETAILS`（102 条）、`PIPELINE_SUPPORT_MODULE_PREFIXES`（4）、`PIPELINE_SUPPORT_CONSTEXPR_NAMES`（11）、`CONSTEXPR_UNIT_OVERRIDES`（45）、分类常量 |
| 375–413 | 39 | 1.1% | `classify_rule`、`_all_exempt_names`（重复归类即报错）、`rel_path/read_text/write_text` |
| 416–537 | 122 | 3.6% | skeleton 阈值：单位推断、`parse_threshold_groups`（含跨行字段拼回）、`parse_config_groups`、`_comment_block_above` |
| 540–934 | 395 | 11.6% | measure 结构：结构/字段 regex、单位表、`parse_measure_structures`（未登记成员保留）、`measure_records`、`measure_rule_lines` |
| 937–1302 | 366 | 10.7% | 扫描范围、`_constexpr_value`/`_numeric_value`/`infer_constexpr_unit`、`collect_constexpr`、样本名/tag、`_map_sample_line`、`collect_sample_references` |
| 1305–1346 | 42 | 1.2% | `parse_out_of_scope`（未覆盖/部分覆盖文案） |
| 1349–1399 | 51 | 1.5% | evidence 构造（`_empty_evidence`/`_comment_evidence`/`_with_evidence`）与 `_merge_existing` |
| 1402–2502 | 1,101 | 32.2% | **`MEASURE_DERIVED_SEEDS` 数据表**：115 条（72 constexpr + 22 skeleton 阈值 + 21 measure 阈值），每条 3 字段 `{owner, selection_method, derivation}`，平均 9.35 行/条、最长 13 行 |
| 2505–2526 | 22 | 0.6% | `_seed_measure_derivation`、`_value_fingerprint` |
| 2529–2790 | 262 | 7.7% | `build_registry`（含 `description`/`source_of_truth`/`field_notes`/`caliber` 文案与装配） |
| 2793–2808 | 16 | 0.5% | `build_inventory` |
| 2811–3305 | 495 | 14.5% | `_md_cell`…`_table`（2814–2846，约 33 行）+ `render_markdown`（2849–3305，457 行；§1–§9 九节，主体是 `add(...)` 文案/表格） |
| 3308–3415 | 108 | 3.2% | `load_json/dump_json/inventory_summary/main` |

归类合计：纯数据表 + seeds 1,331 行（39.0%）；markdown 文案 495 行（14.5%）；解析/发现/构建/CLI 约 1,589 行（46.5%）。无类；函数约 47 个；最大的两个单一对象是 `MEASURE_DERIVED_SEEDS`（1,100 行）与 `render_markdown`（457 行）。

### 1.3 判断：**可拆有利——先拆纯数据模块；非必须、非紧急**

证据：

- **数据与逻辑确实混装，且数据块占比很高**：`MEASURE_DERIVED_SEEDS`（32.2%）+ 分类/豁免/单位表（6.7%）合计 39.0%。这两类都是纯字面量；解析（约 880 行）、构建（351 行）、文档渲染（492 行）、CLI（105 行）分别承担不同变更原因，却与 1,100 行种子表同处一个 TU。
- **变更模式不同**：最近记录显示 seed 表频繁按 T14/T20/T21/T22/T02/T23 追加/修改（2026-12-25 又补 owner/derivation），豁免/单位表也随参数清理增删；而 `build_registry`、`parse_measure_structures` 等构建核心相对稳定。把数据独立后，“改阈值证据”的 diff 落在数据文件，审阅者不必穿过 2,000 行逻辑；也便于单看 115 条种子的 stale 审计。
- **字节稳定风险低（有实测）**：两张表都只做**按 key 查找**（`_all_exempt_names`、`EXEMPT_DETAILS.get`、`CONSTEXPR_UNIT_OVERRIDES`、`MEASURE_DERIVED_SEEDS.get`），不决定输出顺序；输出的豁免列表来自源码扫描顺序，seeds 只覆盖各规则字段。当前树已实测 `build_registry`→JSON 与 `render_markdown`→md 逐字节可复现；把字面量原样搬走、按名重导出，理论上不改变任何输出字节。若顺手移动 `PIPELINE_SUPPORT_MODULE_PREFIXES`，需保持其字面插入顺序（重叠前缀才受影响）。
- **兼容面可控**：除 checker 外无 importer；checker 通过 `cr.*` 用到的 22 个属性里，被搬走的只有表相关内部名，而 `cr` 只要把搬走的表名重新 import 进自己的命名空间即可保持 `cr.X` 不变。CLI 三模式与生成物格式完全不动。
- **为什么不是“必须拆”**：Python 工具不在行数档门禁内；它是 dev-only、单入口、当前可字节复现、health 7/7 绿；为一个 39% 纯数据的长文件立即大改，收益主要是后续维护，不是修缺陷。若把 render 也一并拆，则会把文档文案与 registry schema 的耦合拆开，增加协调成本，收益低于数据拆分。

### 1.4 若拆：方案、兼容方式与验证

**首选（数据优先，独立一次纯重构）**

- 新文件 `tools/calibration_registry_data.py`（约 1,330–1,370 行）：
  - 搬入：`EXEMPT_CATEGORY_REASONS`、4 个豁免 `frozenset`、`EXEMPT_DETAILS`、`PIPELINE_SUPPORT_MODULE_PREFIXES`、`PIPELINE_SUPPORT_CONSTEXPR_NAMES`、`CONSTEXPR_UNIT_OVERRIDES`、`CLASSIFICATION_DECISION/PIPELINE_SUPPORT`（现 143–372，约 230 行）+ `MEASURE_DERIVED_SEEDS`（现 1402–2502，约 1,101 行）。可选再带 `SAMPLE_NAME_PATTERNS`/`TAG_PATTERNS`/`CONSTEXPR_RE` 等（现 117–141，约 25 行）；不带也不影响拆分目标。
  - 留在主文件：`ROOT`、`SCHEMA_VERSION/CALIBER_VERSION/SNAPSHOT_DATE`、状态/单位/证据 reason 常量、parser/build/render/CLI；不把 `Path`/`ROOT` 搬进数据模块。
  - 主文件减至约 **2,090–2,100 行**（约 −39%）。
- import 兼容：在 `calibration_registry.py` 顶部显式 `from calibration_registry_data import (...)`；脚本直跑时 `tools/` 是 `sys.path[0]`，checker 也在 line 54–56 先插入 `TOOLS_DIR` 再导入 `calibration_registry`，因此数据模块可解析。`cr.<搬走名>` 因已导入本模块命名空间而继续可用（checker 的 `cr.*` 兼容面不变）。不改 CLI 参数、文件路径或输出格式。
- 备选形态（沿用现有 `check_config_defaults_lib/` 先例）：`tools/calibration_registry_lib/__init__.py`（约 8 行）+ `tables.py`（约 250 行）+ `seeds.py`（约 1,110 行）；行为与单文件数据模块完全等价，适合分人维护；不要在两种形态间重复。
- 第二阶段（可选、非首选）：把 `_md_cell`…`_table` + `render_markdown`（现 2814–3305，约 492 行）移到 `tools/calibration_registry_doc.py`（约 500 行），主文件再降到约 1,600 行；需处理 `ROOT / px_threshold_manifest.json` 读取路径与常量来源，并让 `cr.render_markdown` 重导出。收益是拆开“文案生成”与“规则构建”，但 render 与 registry schema 强耦合，建议数据拆分稳定后再做。

验证命令（只读/临时副本，不改入库生成物）：

```powershell
# 0) 审阅时点已实测的两行 true/true（内存复算，不写文件）
@'
import json, sys
from pathlib import Path
sys.path.insert(0, "tools")
import calibration_registry as cr
root = Path(".").resolve()
old = json.loads((root / "tools/calibration_registry.json").read_text(encoding="utf-8"))
print(cr.dump_json(cr.build_registry(root, old)) == (root / "tools/calibration_registry.json").read_text(encoding="utf-8"))
print(cr.render_markdown(old) == (root / "docs/spec/calibration_registry.md").read_text(encoding="utf-8"))
'@ | .\.venv\Scripts\python.exe -

# 1) 拆后在临时副本上跑 --build（以当前 registry 副本为 existing，保留人工字段）
Copy-Item tools/calibration_registry.json build/tmp/long_file_review/registry.tmp.json
.\.venv\Scripts\python.exe tools\calibration_registry.py --build --registry build/tmp/long_file_review/registry.tmp.json --md build/tmp/long_file_review/registry.tmp.md
Get-FileHash tools/calibration_registry.json, build/tmp/long_file_review/registry.tmp.json, docs/spec/calibration_registry.md, build/tmp/long_file_review/registry.tmp.md -Algorithm SHA256

# 2) 生成物哈希必须分别相等；随后 runner 校验与健康门
.\.venv\Scripts\python.exe tools\check_calibration_registry.py --strict-evidence
.\.venv\Scripts\python.exe -c "import sys; sys.path.insert(0, 'tools'); import calibration_registry as cr; print(len(cr.MEASURE_DERIVED_SEEDS), cr.SCHEMA_VERSION)"
```

- 纯拆分不改变任何 default/unit/规则集合，**不要**顺手跑 `calibration_evidence.py --freeze`，也不要改 `tools/calibration_evidence_manifest.json` 预算；若哈希不等或 strict 变红，说明不是纯搬迁，应先停下来 diff。
- 不要与当前未提交的 registry/md 改动混在同一提交；等 dirty worktree 落地后单独做，便于用 `git diff` 验证生成物零变化。

**行为/字节不变风险：低**

- 风险点：① 重导出遗漏（checker 的 `cr.*` 22 项，尤其 `SAMPLE_NAME_PATTERNS` 及其它留在/移走的常量）；② 若同时移动 regex，`caliber.constexpr.pattern`、`caliber.sample_references.pattern` 会进入生成 JSON，必须保持 pattern 字符串逐字不变；③ 顺手删除 stale 条目会改变“当前输出”吗——本次实测 stale seeds/overrides 无命中，删也不改输出，但会改变数据文件的 diff 主题；建议拆分包不夹带删除，清理另起一次；④ 保持 `PIPELINE_SUPPORT_MODULE_PREFIXES` 字面顺序及豁免表字面内容；⑤ 别把 `ROOT` 搬来搬去导致 px manifest 路径变化（`render_markdown` 当前用 `ROOT/tools/px_threshold_manifest.json`）。
- 不变项：CLI（`--inventory/--build/--render`）、JSON 单行格式（`dump_json`）、md 文本、rule_id/顺序/状态/计数、ctest 入口与 `--strict-evidence` 结论。

### 1.5 死代码 / 重复 / 可删点（只指出）

- **`MEASURE_DERIVED_SEEDS` 4 条 stale（无对应 rule_id，静默不生效）**：`cal.ce.measure.staff.rest.rest_template.kRestProposalMinCoverage`（2180）、`...kRestProposalMinPrecisionRatio`（2189）、`...kRestProposalMinScore`（2198）、`cal.ce.skeleton.meta.meta.kTrebleKeyBandPadDeg`（2390）。115 条中 111 条命中；`_seed_measure_derivation` 找不到规则就 `return`（2506–2508），无告警。现 `src/` grep 这些常量名均无定义（`rest_template.cpp` 现只有 `kRestVerify*`/`kRestShortVerify*`/`kRestAltVerify*`；`kTrebleKeyBandPadDeg` 只在 key-time 报告与 registry seed 中出现）；docs 的 measure 参数表仍在列 `kRestProposalMin*`，文档也有滞后。
- **`CONSTEXPR_UNIT_OVERRIDES` 2 条 stale**：`kLineClusterGap`（344，purify 参数文档记“已删除”）、`kHollowLargeCheckCentroidOffsetMax`（361，threshold_policy 记 wave 3 已删）。与豁免表不同，unit override 没有“未命中即报错”的校验，属无声腐烂位。
- **`PIPELINE_SUPPORT_CONSTEXPR_NAMES`（310–322，11 条）当前完全不可达**：11 个名字全部同时在豁免集合中，而豁免项不会进入 `classify_rule`；唯一调用 `classify_rule` 的循环（2676–2681）只遍历 rules。实测：这 11 个名字没有任何一个出现在 registered rule key；`pipeline_support` 62 条全部来自 module 前缀，0 条来自按名表；`classify_rule` 的按名分支（381–383）从未执行。另 `PIPELINE_SUPPORT_MODULE_PREFIXES` 的 `"common.review.canvas"`（307）匹配 0 条规则（其余 3 个前缀分别命中 1/12/1 个模块）。可作为独立清理：删表 + 按名分支 + 该前缀，预期 classification 仍为 62（需复算验证）。
- **`REGISTERED_AT`（55）** 仅定义、无任何引用（`EFFECTIVE_DATE` 已单独使用）。
- **重复文案**：`PIPELINE_SUPPORT_CONSTEXPR_NAMES` 的 11 条 reason 与 `EXEMPT_DETAILS` 中同名条目逐字重复；若删掉死表，这组重复随之消失。
- 豁免表对“未使用名字”会 `raise`（1134–1136），而 seeds / unit override 没有此保护；这是结构性差异，也是上面 stale 能长期存活的背景（只指出，不要求新增 guard）。

## 2. `tools/check_calibration_registry.py`（1283 行）

### 2.1 职责与依赖

- 职责：C4 calibration registry 的**只读门禁/一致性检查器**。docstring（2–43）列 9 项：
  1. skeleton thresholds 全覆盖 + 与 `check_spec_counts` 同口径（组、键名/顺序、spec 数字、TOML 键/options）；
  2. measure 四结构 / 14 组 / 136 字段全覆盖、source/comment/unit/default、`configs/measure.toml [measure.rests]`、unregistered 与 out_of_scope；
  3. constexpr 每条声明恰好落在规则或豁免、字段与计数一致；
  4. 样本引用逐行一致、保守映射、unmapped 原因、映射计数；
  5. evidence/status/samples 合法且与映射互证；
  6. rule_id 全局唯一、样本 id 唯一、必填字段；
  7. md == `cr.render_markdown(registry)`；
  8. out_of_scope 快照；
  9. `--strict-evidence` 证据准入（CAL-1）：以 `tools/calibration_evidence_manifest.json` 基线为准，预算只减不增、新/改规则必须 measured 或 derivation、px 只减不增。
- 依赖：标准库 + `calibration_registry as cr`、`calibration_evidence as ce`、`check_spec_counts as csc`（脚本在 54–56 将 `tools/` 插入 sys.path）；无第三方。只读，不写任何文件。
- 调用方：ctest `health_calibration_registry`（`cmake/Health.cmake:49`，`ARGS --strict-evidence`）；AGENTS §4 与报告的人工命令。没有任何 Python 模块 import 它；无文件生成物（输出只有 stdout/stderr 与退出码 0/1/2）。

### 2.2 结构地图

无类、无大 dict；模块常量只有 `EVIDENCE_BASELINE_REL`、`PX_MANIFEST_REL`、`ADMISSION_SECTIONS`（3 项）、`DERIVATION_UNITS`。

| 区间 | 行数 | 占比 | 内容 |
|---|---:|---:|---|
| 1–64 | 64 | 5.0% | docstring（9 项/退出码）、import、sys.path、`cr/ce/csc` |
| 66–127 | 62 | 4.8% | `_load_spec_counts`（临时改 csc globals，finally 还原）、`_same_number`、`_first_difference` |
| 130–190 | 61 | 4.8% | `_check_evidence`：status/samples/distribution/必填字段（非 strict 口径，允许 `n_pos/n_neg >= 0`） |
| 193–255 | 63 | 4.9% | 准入常量 + `_valid_admission_distribution`/`_has_owner`/`_has_selection`/`_rule_derivation`/`_collect_admission_rules` |
| 258–475 | 218 | 17.0% | `run_admission_checks`（纯函数；预算/px 集合/逐条新改/统计） |
| 478–1148 | 671 | 52.3% | `run_checks`：9 项检查 + md 同步 + 统计，顺序 append failures |
| 1151–1283 | 133 | 10.4% | `main`：CLI 参数、捕获异常转 exit 2、打印统计/warn/fail/PASS、exit 1/0 |

`run_checks` 内部 pass 分布（合计约 660 行 + 空行/分隔 ≈ 671）：

| 区间 | 行数 | 占全文 | pass |
|---|---:|---:|---|
| 478–546 | 69 | 5.4% | 读取 registry/md；schema 顶层字段/类型；早期 return 在 517/531/546 |
| 548–573 | 26 | 2.0% | rule_id / 样本 id 唯一性 |
| 575–616 | 42 | 3.3% | 与 `check_spec_counts` 口径对齐（早期 return 580） |
| 618–775 | 158 | 12.3% | thresholds 组/键覆盖、默认值/单位/config_key/comment/source、caliber；每个组/键调 `_check_evidence` |
| 777–854 | 78 | 6.1% | measure 结构/组/字段/未登记/out_of_scope 源 + caliber（解析失败早期 return 782） |
| 856–922 | 67 | 5.2% | constexpr 规则/豁免覆盖、字段/单位/计数 |
| 924–1036 | 113 | 8.8% | 样本引用逐条、mapping/unmapped、证据与映射互证 |
| 1038–1042 | 5 | 0.4% | out_of_scope 快照 |
| 1044–1073 | 30 | 2.3% | 加载 baseline，调用 `run_admission_checks`；strict→fail，否则 warn |
| 1074–1077 | 4 | 0.3% | md == `cr.render_markdown(registry)` |
| 1079–1148 | 70 | 5.5% | 统计汇总、3 条 warn、返回 |

`run_admission_checks`（258–475）：收集规则/基线（266–276）→ 当前计数与 px legacy（277–315）→ 预算比较（317–338）→ px rule_id/豁免集合只减不增（340–357）→ 逐条新/改 vs 基线（359–450）→ stats（452–474）。

### 2.3 判断：**可拆有利——先按 pass 提取函数；文件级分包次选；不先拆数据（没有大表）；非必须**

证据：

- **确是多 pass 混在一个大函数**：`run_checks` 671 行 / 52.3%，从加载到 9 项检查、准入、md 同步、统计连续串行；`run_admission_checks` 218 行 / 17.0% 已经独立出来，说明“按职责抽出纯函数”在本文件内部是可行且已有先例。
- **但各 pass 并非独立领域**：thresholds/measure/constexpr 的 fresh 解析结果在同一处构造，样本互证需要前面得到的 rule_id 映射集合（如 942–949 的 `known_rule_ids`），准入依赖 registry 全量；而且有多处**早期 return**（517/531/546/580/782）与严格的失败追加顺序。把它们拆成返回 `(failures, context)` 的 helper 需要显式传上下文，且必须保留 early-return 语义，否则级联错误数量/顺序会变。
- **没有可“先拆数据”的对象**：除几个小常量外无表；全文件是检查逻辑 + 文案。拆数据无意义，正确切法是“按 pass 拆函数”。
- **没有测试网**：`tools/tests` 已删除，checker 无单测；唯一自动门是 ctest 的 exit code（strict）。失败文案顺序、统计输出是观测面但无人守护；文件级重写风险中，收益主要是可读性/所有权。当前 health 绿，单文件单入口的线性失败收集有合理的一面，不应为拆而拆。

### 2.4 若拆：方案、兼容方式与验证

**最小方案（推荐，保持单文件）**

- 把 `run_checks` 的 pass 提为模块内 helper，保留顺序与 early-return 行为；`run_checks` 退化为约 120–160 行编排 + 共享上下文（可传少量 dict/元组或一个内部 `_Fresh` dataclass；不要引入通用框架）：
  - `_check_thresholds(...)`（含 spec 口径对齐，约 200 行）
  - `_check_measure(...)`（约 90 行）
  - `_check_constexpr(...)`（约 80 行）
  - `_check_sample_references(...)`（约 120 行）
  - `_check_out_of_scope_and_md(...)`（约 15 行）
  - `_summarize_checks(...)`（约 70 行）
  - 加载/schema/唯一性/准入/md 保持入口内或抽为小函数
- 文件净长仍 ~1,280–1,340 行；CLI/import/退出码/输出一个字不改。

**文件级方案（仅在还要扩检查项/需要分工时）**

- `tools/check_calibration_registry_lib/`：`shared.py`（约 120 行：spec_counts、`_same_number`/`_first_difference`/evidence 基础、常量）、`thresholds.py`（约 220）、`measure.py`（约 90）、`constexpr_samples.py`（约 240）、`admission.py`（约 230：run_admission_checks 及 helpers）；入口 `tools/check_calibration_registry.py` 约 340 行（加载/schema/唯一性/汇总/打印/main）。合计约 1,250–1,340 行（含各文件头）。沿用 `check_config_defaults_lib` 的 `from ..._lib... import` 方式；保留 `run_checks`/`run_admission_checks` 两个函数名位于入口或库中，便于临时脚本调用（当前无仓内 importer）。

兼容方式：CLI 使用路径不变（ctest 继续以同一脚本 + `--strict-evidence` 运行）；`--root/--registry/--md/--evidence-baseline/--px-manifest/--verbose` 语义不变；退出码 0/1/2 不变；`TOOLS_DIR` sys.path 处理保持在入口最前；不得改变 `failures` 追加顺序/早停点、`stats` 字段名（`--verbose` 与打印依赖）。

验证（无单测，必须先留金样）：

```powershell
# 1) 拆前保存完整 stdout/stderr/exit
.\.venv\Scripts\python.exe tools\check_calibration_registry.py --strict-evidence *> build/tmp/long_file_review/ccr.before.txt
.\.venv\Scripts\python.exe tools\check_calibration_registry.py --verbose *> build/tmp/long_file_review/ccr.verbose.before.txt
# 拆后同命令写 .after.txt；两份输出应逐字节相同（含 PASS/WARN/统计行）。

# 2) 故障注入（只动 build/tmp 副本；验证失败文案与顺序不变）
#   - 复制 registry 并把 schema_version 改错 → 旧/新脚本应给同样 FAIL 与 exit 1
#   - 复制 md 并追加一行 → md 同步 FAIL 同样文案
#   - 复制 baseline 并把某预算调低 → --strict-evidence 的 admission FAIL 同样文案
# 3) 健康门
ctest --test-dir build/ninja -R health_calibration_registry --output-on-failure
```

- 纯拆分不触碰既有结论：strict 仍 exit 0、violations=0（本次实测 strict 输出仍打印 3 条 WARN：缺 measured / owner / selection）；**不要**在拆分中修改 admission 判定/预算/`calibration_evidence`，也不要 `--freeze`。
- 行为/字节风险：**中**。不生成字节；风险在失败顺序与早停级联、stats/warn 文案、exit code、`--verbose` 输出。抽取 helper 时保留每个 `if failures: return` 及“先校验再互证”的次序，风险可降到中低。若无法保证金样一致，不如保持单文件。

### 2.5 死代码 / 重复 / 可删点

- `run_checks` 签名里的 `verbose: bool = False`（483）在函数体从未使用；`main` 传入该参数（1188），但 `--verbose` 打印只由 `main`（1257）用自己的 `args.verbose` 控制。可删参数或只保留兼容；无行为影响。
- **分布校验重复**：`_check_evidence`（151–169）与 `_valid_admission_distribution`（206–222）分别校验 `p25/median` 数值、`n_pos/n_neg` 整数、`p25<=median`；前者允许 `>=0`（非 strict 合法），后者要求 `>0`（准入）。可合并为一个带 `positive_required` 参数的 helper，但须保留 strict/non-strict 差异。
- **准入逐条检查重复**：`run_admission_checks` 在“新/改”分支（380–424，含 `applies_to_default`）与“基线内未变”分支（426–450）重复了 measured 分布/owner/selection 与 derived owner/selection 的检查（386–413 与 427–444）；可抽 `_measured_or_derived_problems(rule, ...)`，注意只有新/改分支要求 `applies_to_default == default`。
- `_load_spec_counts` 临时改写 `check_spec_counts` 模块 globals（68–78，finally 还原）：进程内单线程可接受，但不是“纯函数”，未来若并行跑会串；只指出。
- 未发现未引用的顶层 helper/常量（逐项引用统计无孤儿）；`EVIDENCE_STATUSES`、`KNOWN_SAMPLES`、`_first_difference` 等均实际使用。

## 3. `tools/check_layers.py`（891 行）

### 3.1 职责与依赖

- 职责：层间契约与代码健康静态检查（只读，不构建/不联网）。docstring（2–37）列六类：
  1. 跨层 include 方向（`aiaomr/`、`src/`、`include/aiaomr/`、相对/绝对路径，引号/尖括号、`\` 归一化）；
  2. measure 输入契约：`MeasureCrop`/`MeasureRow` 字段白名单 + 正则变量/别名/指针/`rows[]` 链路扫描，越界/豁免/仅写提示；
  3. 公共头 `include/aiaomr/*/api.hpp` 非空行预算；
  4. 单文件行数档：`src/**/*.cpp` 与独立 `.hpp` 必须且只能登记在 `file_size_tiers.FILE_TIERS` 的 S/M/L/X；
  5. 目录结构（平铺源文件 ≤15、无单文件空壳子域、Python 根模块 ≤15，只读 sink 例外）；
  6. 二级模块边界（measure 内部 include 白名单、全层 evidence/audit 只读 sink、未登记即 fail-closed）。
- 依赖：`file_size_tiers`（仅行数档，line 46）+ 标准库；无第三方。只读，无文件输出。
- 调用方：ctest `health_layers`（`cmake/Health.cmake:41`，无参数，默认即严格模式）；AGENTS 要求人工跑默认 + `--strict-submodules`；`--strict-submodules` 为兼容保留的 no-op（36、867–871）。没有被其他 Python 模块 import；无单测（`tools/tests` 已删）。

### 3.2 结构地图

3 个 dataclass：`SubmoduleScan`（278–280）、`ContractScan`（477–481）、`CheckReport`（768–776）。策略表集中在文件头与各节前，单块都不大（合计约 150–200 行）。

| 区间 | 行数 | 占比 | 内容 |
|---|---:|---:|---|
| 1–128 | 128 | 14.4% | docstring、import、`ALLOWED_LAYER_INCLUDES`、`MEASURE_ALLOWED_FIELDS`、`MEASURE_ROW_ALLOWED_FIELDS`、`CONTRACT_EXEMPTIONS`、`PUBLIC_HEADER_BUDGETS`、include regex |
| 130–167 | 38 | 4.3% | 路径 helpers：`_read_text/_parts/_rel/layer_of/public_layer_of/_in_tests` |
| 170–227 | 58 | 6.5% | `_include_error`（39 行）、`check_includes` |
| 229–412 | 184 | 20.7% | 二级模块/只读 sink：`MEASURE_SUBMODULES`、`MEASURE_SUBMODULE_ALLOWED`、`MEASURE_SHARED_SOURCES`、`READ_ONLY_SINKS`、`measure_submodule`、`_resolve_same_layer_include`、`_sink_inbound_allowed`、`check_submodule_boundaries`（59 行） |
| 415–443 | 29 | 3.3% | `check_public_header_budgets` |
| 446–657 | 212 | 23.8% | MeasureCrop/MeasureRow 契约扫描：regex/状态表、`_strip_noise`、`_expr_kind`、`_collect_owners`、`_walk_chain`、`_scan_accesses`、`analyze_measure_contract` |
| 660–761 | 102 | 11.4% | 行数档/目录/Python 布局：`_header_companion_cpp`、`_line_tier_registrations`、`check_line_limit`、`check_directory_layout`、`check_python_layout` |
| 764–891 | 128 | 14.4% | `CheckReport`、`collect_checks`、`_print_verbose`、`main` |

按检查族找落点（数据表在文件头统一声明，故这里是功能归属而非严格行数切分）：

| 检查族 | 数据/常量 | 逻辑 | 大致规模 |
|---|---|---|---:|
| 跨层 include | 53–62、124–127 | 173–226 | ~100–115 行 |
| measure 契约扫描 | 66–96 | 448–657 | ~245 行（27%） |
| 公共头预算 | 98–122 | 418–443 | ~52 行（6%） |
| 行数档/目录/Python | `file_size_tiers` import | 663–761 | ~105 行（12%） |
| 二级模块/只读 sink | 232–274 | 283–412 | ~184 行（21%） |
| 路径 helpers + 汇总/CLI | — | 133–167、764–891 | ~166 行（19%） |

### 3.3 判断：**可拆有利——按检查族拆 `check_layers_lib/`；当前不紧急；不按“先拆数据”切**

证据：

- **六个独立检查项混装在一个 891 行 TU**，且函数边界已经天然分开（`check_includes`、`check_submodule_boundaries`、`check_public_header_budgets`、`analyze_measure_contract`、`check_line_limit`、`check_directory_layout`、`check_python_layout`）。新增/修改任一检查族都要在同一文件里找落点；measure 契约扫描本身是一个独立的小型静态分析器（212 行，占 24%），与层 include/预算/目录布局几乎无耦合；`file_size_tiers` 只被行数档用，是很干净的切缝。
- **先拆数据不合适**：数据块（白名单、预算、子模块白名单、sink 表、regex）合计约 150–200 行，且每条都与检查逻辑一一对应；单独拆成 `rules.py` 仍需被所有检查导入，收益小于按家族拆；真正让文件长的是逻辑（契约扫描 212 行、子模块 184 行、多个 check + 编排）。
- **为何不“必须拆”**：891 行在工具脚本里不算失控；所有检查已被组织为短函数；当前 6 项全绿且没有 importer；拆文件会增加 import/包（`__init__.py`）与路径 helper 共享，却没有减少总行数；没测试时需依赖输出金样。若没有实际改动需求，维持单文件是合理选择。建议的触发条件是：下一次要加检查项、改子模块/契约规则或做检查器分摊时顺手拆，而非现在为长度单独动刀。

### 3.4 若拆：方案、兼容方式与验证

**目标形态（按检查族；沿用 `check_config_defaults_lib/` 先例）**

| 新文件 | 预计行数 | 内容 |
|---|---:|---|
| `tools/check_layers.py` | 约 180–200 | `CheckReport`、`collect_checks`、`_print_verbose`、`main`；imports 从 lib 取检查函数 |
| `tools/check_layers_lib/__init__.py` | 约 10 | 包说明 + `ROOT = Path(__file__).resolve().parents[2]` |
| `tools/check_layers_lib/paths.py` | 约 70 | `_read_text/_parts/_rel/layer_of/public_layer_of/_in_tests` |
| `tools/check_layers_lib/boundaries.py` | 约 330–370 | include 方向 + 二级模块/只读 sink + 公共头预算（**或**预算归入 layout） |
| `tools/check_layers_lib/contract.py` | 约 250–270 | measure 字段白名单、regex、`ContractScan`、扫描器、`analyze_measure_contract` |
| `tools/check_layers_lib/layout.py` | 约 160–180 | `file_size_tiers` import、行数档/上限、目录/Python 布局 |

合计约 1,010–1,070 行（比 891 多约 15–20%，来自各文件头/import；单文件最大约 370 行）。也可先只抽 `contract.py`（最小第一步，约 250 行）验证流程，再按需抽 boundaries/layout。若想少一个文件，把 paths 并入 boundaries（或 rules）即可，不必强上 5 个模块。

依赖边界：`layout` 需要 `READ_ONLY_SINKS`（判 sink 目录例外），该表可放 `boundaries` 或公共常量模块；`boundaries`/`contract` 用 `paths`；`collect_checks` 在入口按原顺序调用各族；`file_size_tiers` import 移入 `layout.py`（唯一使用点）。

兼容方式：

- 入口仍是 `tools/check_layers.py`；ctest 命令（`python <repo>/tools/check_layers.py`）不变；`--verbose`、`--strict-submodules`（no-op 兼容）不变。脚本直跑时 `tools/` 是 `sys.path[0]`，`from check_layers_lib...` 可解析（与 `check_config_defaults.py` 同法）。
- 保留 `collect_checks(root=ROOT)` 的公开调用形态（便于临时脚本以临时 root 做故障注入）；保留退出码 0/1；`--verbose` 文本和错误 stderr 的顺序是观测面。
- 新包在 `tools/` 下，不进入 `check_python_layout`（只管 `python/aiaomr_assess` 根模块）与 `check_directory_layout`（只管 `src`）；不触发任何门禁计数。

验证：

```powershell
# 1) 拆前采集默认 + verbose 的 stdout/stderr/exit
.\.venv\Scripts\python.exe tools\check_layers.py --verbose *> build/tmp/long_file_review/layers.verbose.before.txt
.\.venv\Scripts\python.exe tools\check_layers.py *> build/tmp/long_file_review/layers.default.before.txt
# 拆后同命令写 .after.txt；应逐字节相同。审阅时点基线：exit 0；verbose 为
#   470 源文件 / 14 公共头 / 146 条 measure 内部 include 边 / 公共头预算 7 行。

# 2) 结构化报告对比（不落盘，可选）
.\.venv\Scripts\python.exe -c "import sys; sys.path.insert(0,'tools'); import check_layers as cl; r=cl.collect_checks(); print(r.errors, r.budget_rows, r.exemption_rows, r.write_only_rows, r.stale_exemptions, r.submodule_edge_count, r.source_count, r.header_count)"

# 3) 健康门
ctest --test-dir build/ninja -R health_layers --output-on-failure
```

更强的回归（无现成单测时建议）：在 `build/tmp` 造临时 root，用 `collect_checks(tmp_root)`（或拆后的等价入口）分别注入六类故障——越界 include、MeasureCrop 越界读、公共头超预算、未登记行数档、平铺超限、子模块越界/只读方向违规——确认拆前/拆后报错集合与文案一致；不要改工作树。

行为/字节不变风险：**低–中**。不生成任何持久字节；health 只看 exit code。风险在：① `collect_checks` 的检查顺序/错误 append 顺序（当前：目录→Python 布局→公共头预算→子模块→逐文件行数/include/契约→公共头 include→stale 豁免），任何重排都会改 stderr/verbose；② `ROOT` 计算（入口 `parents[1]`，包 `parents[2]`）与 `_rel` 默认 ROOT 的配合；③ `--strict-submodules` 若被误删会改 CLI 兼容；④ 行数档 import 若放进入口再转传，无行为风险但耦合回入口。保持顺序与 ROOT 等价即可。

### 3.5 死代码 / 重复 / 可删点

- **`MEASURE_SHARED_SOURCES` 含已不存在的文件**：`src/measure/staff/rest/rest_template_match.cpp`（261 行）在现树不存在（`src/measure/staff/rest/` 仅 `rest_template.cpp`、`rest_candidates.cpp` 等）；该映射永远不会命中，属 stale 表项。另一条 `src/measure/staff/marks/dot_scan.cpp` 存在且有效（`measure_submodule` 先查 `MEASURE_SHARED_SOURCES` 再走 `staff.marks` 路径分支，故它被判为 `shared`）。删除 stale 项对当前检查输出无影响（无“表项未命中即报错”机制）。
- **`--strict-submodules` 为纯兼容 no-op**（36–37、867–871）：不改变行为，保留即可，不应误当死参数删除而破坏 CLI 兼容；AGENTS 仍写它作为人工命令。
- **include 扫描重复两遍**：`collect_checks` 逐文件调 `check_includes`（812–813、829），`check_submodule_boundaries` 又独立遍历全 `src` 并重跑 `INCLUDE_RE`（360–411）。前者查跨层方向，后者查同层 measure 白名单 + sink 方向，语义不同；重复读取/正则只是机械成本（470 文件量级），不建议盲目合并，注意两处对齐。
- `CONTRACT_EXEMPTIONS = {}`（96）目前为空，配套的 exemption 行/未命中提示分支（645–652、831–835、848–851、856–859）当前不会产出数据；机制按注释为后续保留，属“休眠但有意”，非死代码；不要求删。
- 未发现未引用顶层函数/常量（逐项引用检查无孤儿）；`MEASURE_SUBMODULES` 的 11 个名字、`MEASURE_SUBMODULE_ALLOWED` 的键与可产出模块一致；`READ_ONLY_SINKS` 的 5 个目录都存在。

## 4. `tools/real_signature_measure.py`（681 行）

### 4.1 职责与依赖

- 职责：CP5-C 真实页签名阈值研究脚本（dev-only，一次性测量/汇总，不改产品/模板/truth/expected）。测量 `skeleton.meta.signature_glyphs` 中已接受的 key 候选（tight bbox、宽高 deg、fill、到 top staff line 的偏移、BLSME key/rest 原型参考分、右侧 head-like 组件 gap/dy/形态）；对照 `night_dancer`/`tenshi` 的 true key cluster 及 `parade`/`aitsura`/`go_go` 的 header run 扫描；输出 JSON+CSV 供 T29 阈值决定。
- 依赖：`cv2`、`numpy`、`PIL.Image`（重 dev 依赖）+ 标准库；不 import 产品 Python 包/`python/`，不访问网络，不构建。只写 `--out`（默认 `build/tmp/real_sig_study`）。
- 调用方：无。无 Python importer、无 CMake health、无测试、无产品链引用；唯一引用是报告 `docs/reports/20261224_real_signature_data.md`（§1、§11 链接工具与产物），该报告又被 `docs/reports/20261224_key_time_fix.md`（T29）引为测量主线。T29 报告状态为“最终”；`key_time_fix` 已按 CP5-C 数据落地调号/拍号修复。
- 运行：`python tools/real_signature_measure.py [--out DIR]`；当前代码 main 仅写 `real_signature_measure.json` 与 `key_candidates.csv`。

### 4.2 结构地图

无类；15 个函数全部仅在本文件内被引用（`_f1/_load_prototypes/_template_scores/_measure_candidate/_measure_true_source/_scan_header_runs/_summarize/main` 各 1 次调用，其余 helper 2–14 次）。内联数据/硬编码参数 1–112 行（16.4%）。

| 区间 | 行数 | 占比 | 内容 |
|---|---:|---:|---|
| 1–112 | 112 | 16.4% | docstring（1–19）、import、ROOT/路径、研究参数（`INK_THRESHOLD=160`、`LINE_PAD_PX=2`、head 尺寸/fill/dy、`ATTACHED_GAP_DEG=1.2`）、`TRUE_SOURCES`（51–64，2 项）、`HEADER_SCANS`（67–103，5 项）、`KEY_BBOX_OFFSETS`（107–112） |
| 115–166 | 52 | 7.6% | 小 helper：`_read_json`、`_staff_row`、`_load_page`、`_clean_staff_lines`、`_canonical`、`_f1` |
| 169–195 | 27 | 4.0% | `_load_prototypes`、`_template_scores` |
| 203–243 | 41 | 6.0% | `_right_components`（30 行）、`_pick_head`（9 行） |
| 246–323 | 78 | 11.5% | `_measure_candidate`（单候选全量几何/模板/位置归位） |
| 331–394 | 64 | 9.4% | `_measure_true_source`（night/tenshi true key cluster） |
| 402–449 | 48 | 7.0% | `_scan_header_runs`（parade/aitsura/go_go header run） |
| 457–553 | 97 | 14.2% | `_range` + `_summarize`（min/median/mean/max、attached 分组、模板 kind/offset 分桶等） |
| 556–681 | 126 | 18.5% | `main`：遍历 `seq_probe` 单元 → 候选 → true sources → header scans → 组装 payload（含 method 文案/参数）→ 写 JSON/CSV → 打印 4 个计数 |

### 4.3 判断：**先精简或退役；不应拆**

证据：

- **一次性研究，消费者为零**：任务 CP5-C/task-28 已按报告“已完成”，T29 已落地；工具无 importer、无 health、无测试、无产品链依赖；唯一引用来自一篇已完成报告。它的价值是“证据存档/可追溯”，不是持续运行的研究平台。
- **拆了只会给一次性脚本增加包/import 负担**：15 个函数都在本文件内使用、按一次管线线性调用（`_load_prototypes` → 候选/true/header → `_summarize` → 写 JSON+CSV）；没有跨任务复用的 API 边界。内联数据（TRUE_SOURCES/HEADER_SCANS/KEY_BBOX_OFFSETS ~70 行）也不是值得独立维护的数据表。681 行本身可读、函数短（除 main 122 行/`_summarize` 90 行外均 ≤78 行），拆分不会降低理解成本。
- **可复算性依赖临时工作区，不是入库资产**：输入全在 `build/tmp/`（`seq_probe`、`t21_probe`、`staff_fixtures`、`p_geometry_perf`、`font_study` 原型与 `assessment/P/*/*/expected`）；它们现在存在，但属 build/tmp 中间产物，无版本保证。更具体地，`go_go` 的 skeleton 已改指 `t21_probe` 而 purify 仍用 `p_geometry_perf`，跨两批实验混用；重跑很难作为稳定回归或长期证据。
- **文档—代码已有漂移**：报告 §1/§11 把 `build/tmp/real_sig_study/preview/*.png` 列为工具输出，但当前脚本全文没有 preview 写入（`preview` 无匹配；main 仅写 JSON+CSV）；14 个 preview PNG 的 mtime（14:57–15:04）早于 JSON/CSV（15:08），说明是前版/临时片段产物。继续维护它要同步这类历史文案，不值得。
- **重依赖**：cv2/numpy/PIL 是可选研究依赖；不是 health/产品运行链必需。留一个单文件做历史复现可以接受，但拆包会把它变成“看起来长期维护”的模块，反而增加负担。

### 4.4 若不拆：退役/归档方案与边界

- 建议顺序：**先标记为一次性并退役**。二选一：
  1. 从 `tools/` 移出归档（例如随报告归档；仓内现无 `tools/assessment/legacy/`，是否新建目录由 lead 定），保留 `docs/reports/20261224_real_signature_data.md` 与 `build/tmp/real_sig_study/*` 作为证据；同步修正报告 §1/§11 的链接/“工具输出”表述（preview 非现脚本产物）。
  2. 若近期 T30/T31 仍需复算证据，**保留单文件但冻结**，在 docstring 补“one-off；输入为历史 build/tmp 中间产物”，不再扩功能；不要拆。
- 不拆的理由：单文件就是它的自然形态（脚本即证据方法）；无复用、无消费者、无测试；拆分后没有行为收益，只有 import/包维护成本。
- 若决定保留运行路径：`$env:PYTHONPATH="python"` 其实非必需（脚本不 import `python`）；运行会写 `build/tmp`，应只在确认需要复算时跑；期望计数（报告记录）`units=9 candidates=60 true_sources=2 header_scans=5`。本次未运行（只读要求），且运行前应确认上述 7 组输入仍在。
- 无论去留，**不建议**为其新增测试/health/import 对接。

### 4.5 死代码 / 重复 / 可删点（只指出）

- **报告与脚本不一致**：`docs/reports/20261224_real_signature_data.md` §1/§11 声明的 preview PNG 输出不在当前 `main` 里；`preview/*.png` 是一次性遗留文件。退役时一并标注/修正。
- **硬编码输入跨实验批次**：`HEADER_SCANS` 的 `go_go` 两项 skeleton 用 `build/tmp/t21_probe/...`，purify 用 `build/tmp/p_geometry_perf/final2_dumps/runs/P/go_go_maniac/dump/purify`；同一次测量混了两个中间目录。`TRUE_SOURCES` 的 tenshi skeleton 也用 `t21_probe`、purify 用 `purify_perf_next`；一旦任一目录被清/重建，脚本要么返回 `available: false`，要么拿到不同版本输入。属可复现性债，退役/归档时随报告注明。
- **研究参数没有单一来源（重复/裸魔数）**：`right_window_deg=11` 在 `_right_components`（208，`11 * deg`）与 payload 的 `method`（607）各写一次；head 过滤参数虽有 `HEAD_*` 常量（43–48），`_pick_head` 用常量、payload 用换算后的结构，尚可；但 `residual <= 0.20`（291–292）、连通域 `area < 20`（219）、闭运算 `(5,3)`（214）、绝对灰度 `INK_THRESHOLD=160`（41，方法 payload 也写）等均裸写。一次性脚本可不修；保留时只需在 docstring 标注“研究参数、非生产阈值”。
- `KEY_BBOX_OFFSETS` 中 `("bass","flat")`/`("treble","flat")` 等位置值、method 文案里的 `"1px-tolerant binary F1"`、`note` 等均为手工写的 “measured” 口径；不参与产品；无死函数/未用 import（`argparse/csv/json/statistics/Counter/cv2/np/PIL` 均有用）。

## 5. `tools/check_px_thresholds.py`（顺带核对）

- 官方 482 行（非空 433），**<500**，按指示不纳入本次审阅，仅一句：它是 `health_px_thresholds --strict` 入口（`cmake/Health.cmake:51`），只读 `tools/px_threshold_manifest.json` 与 `tools/calibration_registry.json`；不在本次四文件拆分讨论中。

## 6. 汇总表

| 文件 | 官方行数（非空） | 结构概况 | 判断 | 建议动作 / 优先级 |
|---|---:|---|---|---|
| `tools/calibration_registry.py` | 3415（3296） | seeds 32.2% + 分类/单位表 6.7% = 39.0% 纯数据；markdown 14.5%；解析/构建/CLI 46.5% | **可拆有利：先拆纯数据**；非必须 | 当前 dirty worktree 落地后，独立纯重构：`calibration_registry_data.py` ~1,330–1,370 行（或 `_lib/{tables,seeds}`），主文件 ~2,090；哈希+strict 验证。**第一优先**（收益最大、风险最低） |
| `tools/check_calibration_registry.py` | 1283（1227） | `run_checks` 52.3% 含 9 个 pass；`run_admission_checks` 17.0%；main 10.4%；无大表 | **可拆有利：先拆 pass 函数**；文件级分包次选 | 保持单入口；下次改检查逻辑时把 run_checks 抽成 5–6 个 helper（or `_lib`）；无单测 → 先存 stdout 金样 + 故障注入；`--strict-evidence`/exit/顺序不变。**第二优先（仅按需）** |
| `tools/check_layers.py` | 891（790） | 6 项独立检查 + 编排；契约扫描 27%、子模块 21%、路径+汇总 19%；表小块 | **可拆有利：按检查族拆**；当前不紧急 | 下次加检查项/改规则时拆 `check_layers_lib/{paths,boundaries,contract,layout}` + 入口约 190 行（合计 ~1,010–1,070）；先只抽 contract 亦可；verbose/错误顺序金样。**第三优先** |
| `tools/real_signature_measure.py` | 681（623） | main 18.5% + summarize 14.2% + 硬编码数据 16.4%；15 函数全私有 | **不应拆；先退役/归档** | T29 已落地、0 消费者/测试/health；保留报告与 build/tmp 产物；若继续留到 T30/T31 则单文件冻结；修正报告 preview 输出表述。**优先清理，不排重构** |
| `tools/check_px_thresholds.py` | 482（433） | — | <500，不纳入 | 仅记录为 health_px 入口/读两份 JSON |

## 7. Top 建议

1. **先拆 `calibration_registry` 的纯数据**（seeds + 豁免/单位表）——它是唯一一个数据表占到 39% 且仍在活跃增改（seed 表 115 条、多条 stale）的长文件；数据搬移对生成字节风险最低、可逐字节验证。先不要动 parser/build/render/checker；render 的进一步提取（~492 行）作为第二阶段可选。
2. **`real_signature_measure.py` 不做任何拆分，优先退役/归档**：T29 已最终落地，脚本无 caller；保留报告与 `build/tmp/real_sig_study` 产物，修正报告里 preview 的归属；若 T30/T31 还要复算则文件原样冻结。
3. **`check_layers.py` 在下次需要改/加检查时按检查族拆**：先 `contract.py`（~250 行）或直接四模块 `lib`；用默认/`--verbose` 输出与结构化 `collect_checks` 金样守住顺序；不先拆它的策略表。
4. **`check_calibration_registry.py` 保持单文件单入口**：把 `run_checks` 按 pass 抽 helper 即可；文件级 `_lib` 只在还要扩检查项时做；没有单测，任何拆改都必须先存 stdout 金样并做故障注入，strict 语义/早停/顺序不要动。
5. **stale/死项另起一次清理提交**（不要与拆分混）：`MEASURE_DERIVED_SEEDS` 4 条 stale、`CONSTEXPR_UNIT_OVERRIDES` 2 条 stale、`PIPELINE_SUPPORT_CONSTEXPR_NAMES` 整表 + `classify_rule` 按名分支 + `common.review.canvas` 前缀（当前 0 命中；pipeline_support 62 全来自其它前缀）、未用 `REGISTERED_AT`、`MEASURE_SHARED_SOURCES` 的 `rest_template_match.cpp`、`run_checks` 未用 `verbose` 参数、两处分布校验重复。均可独立验证“输出不变”（内存复算 + strict），但不要夹带进结构重构。
6. **节奏与顺序**：当前工作树有未提交的 registry/md 改动且 health 7/7 绿；上述均为 dev-only 工具的可选维护，不是修红门。建议先让当前改动落地并提交，再按“数据拆分（calibration_registry）→ 退役 one-off → 按需拆 checkers”的顺序，每次只做一件、各自用哈希/金样验证；纯拆分不跑 `--freeze`、不手改生成物。
