# 旧格式清理与行语法扶正计划（2026-12-31）

状态：已实施（2026-12-31）。目标：`score_doc` 只保留当前 schema；`ScoreDocument` 只保留 canonical tracks；`--rows` 逗号形式成为有完整默认语义的正式简写。

验证：assemble 71 cases / 1234 assertions、writers 34 / 493、CLI 70 / 4549 全过；`--rows "staff, tab"` 端到端成功且 row_plan 为 staff:bass/target；`staff,staff` 与 `tab` 退出 3；旧 v2/缺 `system_break_after` 的 score_doc 退出 2；MusicXML 对非法断行显式拒绝；`check_format`、`check_spec_counts`、`git diff --check` 通过；`check_layers` 仅既有 `test_training_export.cpp` 超档。

行数（相对清理前快照，仅 C++ `src`/`include`/`tests`）：生产 71,612→71,149（**−463**）；测试 33,054→33,122（+68，已删重复断言）；合计 **−395**。生产主要减少：validate −223、dump −212、gpif −101；rows +65；musicxml +4（断行校验）。

## 1. `--rows` 简写（flat rows）

- 简写 = 单个未绑定 pattern，恰好一个 kept staff + 任意 tab/number 行；`staff` 默认 `instrument=bass`、自动成为 target；tab 归 target 轨；number 为号行；无 `~`/`;`/`@track`/显式 `*`。
- 允许 `,` `;` `:` `@` `*` 两侧空白；track id 仍不含空格。
- 简写 `staff,tab` 归一化为 `staff:bass*,tab`；`staff,staff`、`tab`、`number` 等无法确定目标的简写直接报错并提示完整语法。
- 完整语法不变：非目标 kept staff 省略 instrument 仍为 unknown；显式 `*` 省略 instrument 仍默认 bass。
- 删除 help/spec/注释/测试名中的 legacy 说法；`pipeline.cpp` 改走 `parse_row_plan`，删除 `parse_rows` 包装（如无其他调用）。

## 2. `score_doc` schema 3

- `schema_version` 2→3；`system_break_after` 设为 required。
- `from_json` 只接受 3；v1/v2/缺失版本显式报错；删除 v1 解析、迁移、旧单轨 JSON 构造与相关测试。
- 同步 `schemas/assemble/score_doc.schema.json`、`--score-doc` help、模块契约与测试。

## 3. 删除无 `tracks` 旧模型

- 目标：`ScoreDocument.tracks` 必须非空；validate、dump、GP7 只走 canonical 一条路径。
- 删除：assemble legacy validate 路径、GP7 `synthesize_legacy` 与 legacy 分支、track_select 空 tracks 分支、dump 旧单轨迁移/合成。
- 保留：`header/measures` target 投影、`legacy_curves`、recognition 旧 flat rows、归档与历史 truth。
- 测试：旧单轨校验改为 canonical 或删除重复用例；`validate_score_test`、`track_model_test`、`write_score_test` 迁 canonical；补 schema/v1/v2 拒绝测试。

## 4. 非目标

- 不改识别算法、阈值、配置、评估语料；不删 `~`/`:`/`@`/`*` 完整语法；不删 no-op CLI 旗标；不改 recognition flat rows 兼容。
- 不新增 fixture、不跑全量 assessment；验证以受影响套件 + 少量真实 smoke 为主。

## 5. 验证与统计

- build assemble / writers / cli；跑 assemble、writers、cli 相关测试。
- `--rows "staff, tab"` 端到端 smoke；`kletka` run + MusicXML + alphaTab 读回；`write --score-doc` 仅接受 schema 3。
- `check_format`、`git diff --check`；报告清理前后生产/测试行数与净行数变化（清理前快照 `build/tmp/cleanup_before/`）。
