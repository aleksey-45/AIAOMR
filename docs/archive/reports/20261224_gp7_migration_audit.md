# GP7 迁移后的代码审计与精简（2026-12-24）

审计对象：迁移提交 `d385cd44`（GP7 writer/MusicXML/CLI/truth 迁移）及随后清理提交。
方法：3 个独立只读审计（GP7 writer/CLI、MusicXML writer/测试、Python truth/oracle/assessment）
+ lead 复核与回归；完整原始报告在 `build/tmp/migration_phase0/audit_{gp7,musicxml,python}.md`
（临时证据，已随 build 临时目录清理）。随后按“行为不变、低风险优先”实施了
`refactor(writers)` 与 `fix(assessment)` 两个提交。

## 1. 结论

- 没有发现 High 级别的“臃肿/愚蠢”阻塞项；GP7 主链路（投影 `gpif.cpp` → GPIF XML
  `gpif_xml.cpp` → ZIP 容器 `zip.cpp` → 原子落盘 `write.cpp`）职责清楚，不建议为压行数硬拆。
- 最值得改的三类：
  1. `musicxml.cpp` 恰好 1000/1000 行（L 档零余量），且混装“结构规划+诊断”与“序列化”；
  2. 写层存在已由 `validate_score`/`validate_gp7_format` 完全覆盖的不可达预校验；
  3. Python/truth 有一处真实口径不一致（expected notes 文本写 960，数据实为 480）与重复解析。
- 不建议为了“短”而删测试或统一语义不同的校验：MusicXML 诊断与 `validate_score` 的
  约 120 行相似逻辑实际口径分叉（非法 slur 跳过 vs error、target 缺席、空小节/voice 计数），
  本轮保留并文档化。

## 2. 已实施

| 项 | 变化 | 收益/风险 |
|---|---|---|
| MusicXML 拆分 | `musicxml.cpp` 1000 → 602；新增 `musicxml_plan.{hpp,cpp}`（67+378 行）承载结构规划/诊断/共享 tick/slur helper；登记 M 档 | 余量 ~400 行；纯搬移，15 个 MusicXML 测试通过，tempruyuan 输出逐字节相同 |
| MusicXML 精简 | `build_measure_ties` 两遍遍历合一；`write_voice` 返回 total 去掉重复时值扫描；key/clef 单双谱表分支统一；删诊断已保证的冗余 guard；未用 include/常量/`vector<bool>` 清理 | 约 −30 行；输出 sha 不变 |
| GP7 不可达预校验 | 删除 `slur_invalid`、fifths 越界、`tracks.empty()`、重复 program 检查、concert 拼写失败分支（共 −37 行）；`gpif_xml.cpp` −2、`gpif.hpp` +1 | `project_gp7` 只做投影；非法 slur/fifths 仍由 validate 以 E_WRITE 拒绝（测试覆盖） |
| CLI 装配路径 | `write_stage.cpp` target 与 all/ids 两分支合并为一条（116 → 106） | 少一个无必要分支；写出字节/错误顺序不变 |
| Python truth 口径 | expected measure notes 的 `ticks_per_beat` 960 → 480（16 个 expected JSON + 16 个 manifest sha 重算） | 修正真实数据/文本不一致；未增字段 |
| GP7 truth 缓存 | `GP7File` 按路径+size+mtime 缓存；结构/measure loader 共享一次 parse | 16 单元 gpif 读取 21→16 次（重复解析 5 个单元消除） |
| Python 死代码 | 删 `MeasureTruth.warnings`、未读 GP7File 字段/不可达 full kind/未用 helper/未用参数；`truth.py` 295→199、`measure_truth_load.py` 418→224；修 read_gp.mjs 版本 API、ties 端点语义注释、legacy converter 注释 | 生产代码约 −12 行；pytest 110 passed |

## 3. 审计发现但本轮不改（明确记录）

- **MusicXML 诊断 vs `assemble::validate_score` 重复**：约 120 行语义分叉，直接替换会改变
  slur/缺席 target/空小节/voice 行为并破坏测试，属后续独立任务。
- **`project_gp7` 长函数（约 450 行）**：可拆 `project_track`/`link_ties`/
  `append_projection_diagnostics`，但净增行数、必须保持 error/warning/lossy 顺序与文案
  逐字不变；本轮保留为后续可读性改进。
- **4 声部契约不一致**：writer/序列化支持 voice 0..3，但 `validate_score` 与上游只产
  0/1；`voice=2/3` 的 normal 空拍会绕过 validate。属正确性缺口（非臃肿），本轮未改。
- **MusicXML 旁路静默与 CLI 可见性**：orphan `kTie` 写成普通音、ghost/dead/slide 仍忽略；
  CLI 只打印 GP7 的 warnings/lossy，MusicXML 独有 lossy 不进 stderr/JSON。属功能缺口。
- **`join`/`join_codes` 三处重复**：每份约 10 行；为共享新增内部头会牵涉 file_size_tiers/
  check_layers，收益小，本轮不新增文件。
- **测试全部保留**：MusicXML 15 case/237 assertions、gp7 6 case、Python 110 passed；
  未为压行数删除行为回归。MusicXML 测试重复 builder 的抽取需跨 gp7_test/共享 fixtures，
  留到下次触及测试时做。
- **`legacy_binary_to_gp7.mjs`**：一次性旧 truth 转换工具，已改为仅 dev-only 并修死 import，
  保留用于复现迁移；不进入评估链。

## 4. 最终验证（提交本轮后）

- C++ 全量 exit 0：common 25/4、purify 1038/48、recognition 533/30、skeleton 769/51、
  measure 12121/97、assemble 1265/71、writers 401/25、cli 823/39（assertions/cases）。
- pytest 110 passed；make_expected --check skeleton=16/measure=16/failed=0；
  check_units --strict dev-only=8/ready=19；ruff 通过。
- `check_format`、`check_layers --strict-submodules`、`check_config_defaults`、
  `check_spec_counts` 通过；发布前（2026-12-25）补齐 tempo BPM 域 `format_invariant`
  登记与 4 条 rest/skeleton 阈值 derivation 后，`check_px_thresholds --strict` /
  `check_calibration_registry --strict-evidence` 通过，health 7/7。
- fresh CLI `tempruyuan --write-tracks all --musicxml`：`.gp` sha `b3e88c3f…`、`.musicxml`
  sha `13b6b2cc…`，与拆分前基线逐字节一致；`aiaomr --version` → `0.5.0`。
- 未验证：Guitar Pro 本体、MusicXML CLI 独有诊断上报/新测试（见上）；Guitar Pro 读回仍以
  alphaTab 1.9.0 / MuseScore 4.7.8 为 oracle。
