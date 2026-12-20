# 休止参数模型清理：删除 RestTypeSpec 槽位（2026-12-20）

## 背景与决定

- 休止并非统一模板匹配：**whole/half 是线位锚定的小矩形**（结构路径），
  **quarter/eighth/16th/32nd 是模板匹配**；64th 只有枚举，当前无检测产出。
- 原 `RestThresholds::types` 7 类 × 12 字段 = 84 槽位中，只有 whole/half 两行被读取，
  且两行数值完全相同；q/8/16/32 的模板门是 `rest_template_match.cpp` 的字面量，不读槽位。
  因此整套 `RestTypeSpec` / `[measure.rests.types.*]` 是误导性的死配置面，删除。
- whole/half 用 9 个共用小矩形常量；模板接受门显式化为 9 个 constexpr；值均保持原样。

## 改动

### 1. 删除类型槽位

- 删除 `RestTypeSpec`、`RestThresholds::types` 与 `load_rest_options` 的 types 解析/校验；
  `RestThresholds` 只保留 `global` 9 字段。
- `[measure.rests.types.*]` 不再被接受：按未知键返回 `E_CONFIG_ERROR`
  （`unknown config key: measure.rests.types`），不静默忽略。
- `configs/measure.toml` 注释、spec 配置节、exemptions（`RestThresholds::types` 项）与
  C4 的 `measure_unregistered`/`out_of_scope` 同步清理。

### 2. whole/half 小矩形门

`rest_decision.hpp` 新增 9 个共用常量（原 `RestTypeSpec` whole/half 两行值逐项保留）：
`kRectMinWidthDeg=0.8`、`kRectMaxWidthDeg=1.6`、`kRectMinHeightDeg=0.18`、
`kRectMaxHeightDeg=0.60`、`kRectMinFillRatio=0.82`、`kRectMinAspectRatio=1.8`、
`kRectMaxAspectRatio=8.0`、`kRectMinAreaDeg2=0.10`、`kRectMaxAreaDeg2=0.95`。
`fill≤1`、`hooks==0` 为固有/直接条件，不再单列；`hang(top_line=1)` 选 whole，
`sit(bottom_line=2)` 选 half。结构拒收证据 label `type_signature` 更名为 `rect_signature`
（仅该拒收分支的诊断名变化；10 dev 单元无此证据命中，输出逐字节一致）。`RestGlyphDecision`
中写后不读的 `rule_id`/`reason` 字段随后续死代码清理删除；现在只有 evidence kind/label。

### 3. 模板接受门显式化

`rest_template_match.cpp` 新增 9 个 constexpr，替换 `accepts`/`accepts_hook`/
`accepts_low_hook`/`near_gate` 的原有字面量（值不变）：

| 档位 | coverage | precision | score |
|---|---|---|---|
| 普通（quarter/eighth） | `kRestGlyphMinCoverage=0.85` | `kRestGlyphMinPrecisionRatio=0.78` | `kRestGlyphMinScore=0.88` |
| 16/32 额外钩 | `kRestExtraHookMinCoverage=0.90` | `kRestExtraHookMinPrecisionRatio=0.66` | `kRestExtraHookMinScore=0.80` |
| 16/32 最底钩 | `kRestLowHookMinCoverage=0.95` | `kRestLowHookMinPrecisionRatio=0.72` | `kRestLowHookMinScore=0.85` |

64th 仍无检测器，不产出；`RestKind::kSixtyFourth` 仅保留枚举/名称。

## C4 与计数

- 18 个新 constexpr 全部登记 C4，owner=`measure.staff.rest`：
  - 9 个 `kRect*`：rule_id `cal.ce.measure.staff.rest.rest_decision.<name>`，
    selection=`legacy_rectangle_signature_preserved`，derivation 记录“原 whole/half
    RestTypeSpec 两行相同、逐项保留、deg17 等效 px”；
  - 9 个 `kRest*`：rule_id `cal.ce.measure.staff.rest.rest_template_match.<name>`，
    selection 统一为 `legacy_template_gate_preserved`，derivation 仅在源码注释确有实测范围时
    引用（`kRestLowHookMinScore` 的注释没有实测范围，明确只记“旧字面量保留”，不冒充 measured）。
- C4 规则 **419→437**：skeleton 114 + measure 138 + constexpr 167→**185**；
  raw `calibrated 2 / comment_only 19 / uncalibrated 416`；derived **17→35**；
  admission 预算不变：uncalibrated 381 / unmeasured 400 / owner_unassigned 399 /
  selection_unrecorded 399；px 规则 0 + 豁免 19、px legacy 59 不变。
- 配置豁免 surfaces 8→7、fields 305→221（去掉 84 槽位）。
- `RestThresholds` 可解析字段仍 9（全局），measure 138 字段总数不变（槽位原不在 138 内）。

## 验证

- 构建：全量 7 个测试 exe + CLI 重建成功。
- C++：7 个 exe 全过，**222 cases / 13,931 assertions**（`e57efd2` 时 13,948；删 types
  配置断言并补 1 条“已移除 types 按未知键拒绝”回归 −16；后续死代码清理删写后不读字段的
  17 条断言）。assertions 数下降来自删除死字段/断言，测试 case 数不变。
- `pytest`：64 passed；`health`：7/7 全过。
- A/B：10 dev 单元（5 P + 5 V），`--until measure --dump --no-review --json`；
  baseline=`build/tmp/wave4/candidate`，candidate=`build/tmp/rest_cleanup/candidate_deadclean_final`
  （最终 exe sha256 `8187c1c1a9a89e4eb4268462d3093a0f526241ecbae480e8cf6b3ac017a53f4a`；
  `e57efd2` 当时 `candidate_final2` 50/50 结论相同）；
  5 个 core JSON × 10 单元 **50/50 逐字节一致，changed_file_count=0**。
- 未改 px 阈值/px 豁免；`unit=px` 规则仍 0。

## 删除/净行数

- 生产 `src+include` 非测试：槽位清理 `e57efd2` **+88 / −180，净 −92 行**；后续死代码清理
  **+43 / −69，净 −26 行**；相对 `98fc6e6` 累计 **+122 / −238，净 −116 行**。
- 测试：槽位清理 +8 / −51（净 −43 行）；死代码清理 +9 / −19（净 −10 行）。
  `[measure.rests.types.*]` 不再兼容，仓库内无调用方。
- 删掉的槽位均无运行时消费者（q/8/16/32 本来不读；whole/half 值转为常量），
  因而不是用“更短”换准确率。

## 后续死代码清理（2026-12-20，同轮）

- `RestGlyphDecision` 删除写后不读的 `rule_id`/`reason` 字段及全部 `rest.gate.*` 字符串；
  现在只有 `accepted/kind/anchor_line/evidence_kind/evidence_label/content_box_missing`。
  `test_rest_decision` 改为断言 accepted + evidence（kind/label），仍覆盖 guard 顺序。
  这些字段未序列化，10 单元 A/B 50/50 一致。
- `rest_template.cpp::merge_template_rests` 删除 `local_trace` 死回退；唯一生产调用方始终传
  `&data.decision_trace`。
- `rest_config.cpp` 的 `KeySpec` + `find_key` 单字段包装折叠为 `std::array<std::string_view, 9>`
  + `std::find`。
- 删除未用 include：`rest_dump.cpp` `<cstdio>`、`rest_template_match.cpp` `<utility>`、
  `template_match.hpp` `aiaomr/measure/api.hpp`。
- 修正失实注释：`rest_candidates.cpp` 去掉不存在的“孔数”并指向 `rest_decision.hpp`；
  `rests.cpp` 补 16/32 模板产出与 64th 无产出；`api.hpp` 附点/`hook_boxes` 说明；
  `manual_review_spec.md` 休止钩颜色只对应 16/32 额外钩。
- 保留 `RestKind::kSixtyFourth` 与 writer/review 分支：它是公开数据模型/写出兼容项（外部可
  构造，`DurationValue::kSixtyFourth` 独立存在），不是内部死分支；当前检测器仍不产出 64th。
  `hook_boxes` 保留（`rest_dump`/review/audit 消费，16/32 写入）。
- 文档参数表同步：删掉已不存在的 `kCanvasPixels` 行，修正 `kSoftLevels`/rest 行号；全部
  参数表 source 行号重新核对为 0 失配。

## 未验证 / 限制

- 仅跑 10 dev 单元 A/B，未重跑 C3 109、holdout 或多尺度网格；C3/网格结论沿用
  2026-12-19 的 dev 回归结果，不是泛化证明。
- 模板三门按旧字面量保留登记为 derived；只有注释确有范围的项引用其范围，low-hook score
  明确只记 legacy 保留；不是新测的分布，raw 证据仍为 `none`。
- 64th 无检测产出；如未来实现，需要单独路径与阈值。
- 外部若仍写 `[measure.rests.types.*]` 会得到配置错误（有意 fail loud）。

## 复现

```powershell
python tools/calibration_registry.py --build
python tools/check_calibration_registry.py --strict-evidence
python tools/calibration_evidence.py --freeze
python tools/check_config_defaults.py
python tools/check_spec_counts.py
```
