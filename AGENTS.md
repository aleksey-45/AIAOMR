# AGENTS.md

AIAOMR：贝斯谱和其他乐谱图片（仅限有音高 TAB/五线谱；**不含打击乐/鼓谱**）→ Guitar Pro 7/8（`.gp`）与 MusicXML 4.0（C++20）。六层单向：`recognition → purify → skeleton → measure → assemble → writers`。每层一个目录 + public API；`cli/` 只编排；`common/` 只放值类型/工具与跨层共享的匹配内核（`common/glyph_match`，含印刷数字单字识别）；Python 仅用于评估/开发工具，产品运行链不依赖 Python。**本文件只留操作摘要，细节以 `docs/` 为准。**

必读：[outline.md](docs/architecture/outline.md)、[module_contracts.md](docs/architecture/module_contracts.md)、[coding_style.md](docs/architecture/coding_style.md)、[threshold_policy.md](docs/architecture/threshold_policy.md)、[assessment.md](docs/architecture/assessment.md)、[build.md](docs/build.md)；待办见 [20261217_remaining_items.md](docs/plan/20261217_remaining_items.md)。

## 1. 现状

- `recognize → purify → skeleton → measure → assemble → writers`；`assemble` 持有 canonical 乐谱模型（`include/aiaomr/assemble/api.hpp`，源码 `src/assemble/{layout,evidence}/`，`assemble_layout`/`validate_score`/模型 JSON+alignment dump）；`writers` 输出 `.gp`（`write_gp7`，统一入口 `write_score`）与 MusicXML 4.0（`write_musicxml`，`run --until write --musicxml` 另写 `<out>/<song>.musicxml`）；measure reader 只收 `MeasureInput`；head/rest 用单一 decision table；P/V/S 画像在 purify；CLI 只传 class/配置。
- truth 为 `truth/<id>.gp`（纯 Python GP7 reader）与 `manifest.truth.type`（`json`/`gp`）；alphaTab 1.9.0（`tools/assessment/gp7_oracle/`，Node，dev-only）仅作读回/旧 truth 转换；格式见 [gp7_format_notes.md](docs/spec/gp7_format_notes.md)。
- 评估：P 28（18 ready / 10 dev-only）= `P/bass` 20 + `P/piano` 3（`parade`/`tempruyuan`/`dancing_line`）+ `P/guitar/plan_b` + `P/clarinet` 4（`viii_get_together` + 3 个 PDF dev-only）；V 11 本地（2 ready / 9 dev-only）= `V/bass` 8 + `V/piano/cut_your_rings` + `V/guitar` 2（TAB-only，dev-only）；S 暂无。评估 CLI 支持 `--set assessment/P[/<instrument>]`/`--instrument`。C3 仅作 dev 回归，不是泛化证明；C4=498（px 规则 0；px manifest legacy 55/55，evidence 预算 55/58 只减不增）。基线数据、逐单元结果与未验证项以 [assessment.md](docs/architecture/assessment.md) 为准。
- 当前快照（2027-01-01，含义 A 重构 + system 断行透传 + 旧格式清理后；数字不是目标）：C++ 8 套件 505 cases / 116,428 assertions（common 17/218、purify 65/1,389、recognition 29/360、skeleton 87/92,356、measure 132/15,829、assemble 71/1,234、writers 34/493、cli 70/4,549），pytest 150 passed / 1 skipped，`check_units.py --strict` ready=19/dev-only=17，`make_expected.py --check` skeleton=16/measure=16/failed=0，health 7/7；`check_calibration_registry --strict-evidence`、`check_px_thresholds --strict`、`check_spec_counts`、`check_format`、`git diff --check` 通过。历史发布与基线见 `CHANGELOG.md` 与 `docs/archive/reports/`（2026-12-25 v0.5.1 旧快照：C++ 397/17,332、pytest 115、ready=19/dev-only=11、C4=490、px legacy 58；已为历史）。
- 离线训练/研究（设计稿，未实现）：研究与训练已迁至同级仓库 `AIAOMR-research`；本仓 `docs/spec/training_spec.md` 仅为迁移指针。产品仓只保留 C++ 运行链、最终模型推理/嵌入权重与显式 glyph/evidence 导出契约（待实现）；产品运行时不依赖 Python/sklearn。训练代码、数据、标签、split、负样本与论文在 `AIAOMR-research`；任务范围（如印刷数字排除拍号、X 为正类）由任务 README 定义。当前产品仓无训练任务/训练产物入库。

## 2. 工作纪律

### 2.1 最小变更、边界与证据

- 先读相关文档、确认层和写作用域；小步、一次一件可验证的事；不顺手修无关问题。
- 用户没要求时，不扩测试/文档/类型注解/错误处理/重构/抽象；所需最小行为回归仍要写。判断标准：这段代码是否直接服务于本次要求？
- 不猜：判不准返回 `Abstain{reason}`；错误显式 `Result`/`Error`；不静默失败、不吞错。
- **边界防御**：只对真正的外部输入/IO/解码校验；内部调用信任类型和已建立的不变量，不重复校验、不为不可能输入加 guard。只有真实可达故障或证据才加 guard/fallback；否则删除。优先 fail loud，不返回“看似安全”的默认值。
- **测试只守护真实行为**：不写平凡工具（`Rect`/`Result`/`sha256` 等）、常量/名称映射/help 文案/默认值表、纯内部 helper 中间步骤、fixture 数据自检、硬编码规则集合、旧兼容重复场景的测试。已有此类直接删，不压成表驱动。保留：真实 bug 回归、用户可见 API/CLI/输出/序列化/安全/确定性边界。
- 不为“参数更少/代码更短”牺牲准确率或伪造证据；不做过拟合/样本特判。

### 2.6 阈值/px/例外/校准纪律（强制）

- 决策阈值禁用绝对 px/luma/chroma：用 deg、页宽高比例、线距、模板尺度、相对对比、噪声底等；px 只限坐标/索引/连通/抗锯齿等机械量，命名 `*Px` 并注释为什么不是判定。
- 不取失败样本中值/常数；新/改阈值须有 measured 分布或可复核 derivation + owner + selection_method；不伪造分布。C4 `unit` 必须记录。
- `check_calibration_registry --strict-evidence` 是准入门；registry 由 `tools/calibration_registry.py --build` 生成，不手改；变更后 `tools/calibration_evidence.py --freeze` 只允许下调预算。带 `calibrated`/measured 证据的规则不得随意删除。
- px legacy 58 只减不增；新增/修改须在报告列出 rule_id、值、单位、推导/分布、C4 状态、px 例外、验证覆盖与未验证项、生产净行数（`src+include` 非测试）。完整规则见 threshold_policy.md。

### 2.7 反 AI 过度防御（强制）

- 默认最小实现，不“以防万一”堆防御：不加第二套 fallback、重试环、重复校验、通用异常框架、单实现抽象/工厂；不把“更安全/更完整”当理由。
- 新增 guard/fallback/测试前先问：**没有它，哪个已观察到的失败会回来？** 答不出就删。删除优先于压缩/重命名；删后同步文档与计数。涉及删除时，报告要列删了什么/为什么可以删；不要用自己写的 defensive test 证明 defensive code。

## 3. 代码与提交

- C++20；4 空格；行宽 100；`snake_case`/`PascalCase`/`kPascalCase`；`#pragma once`；值语义/const/RAII；`enum class`；不写魔法数字；注释简短写 why；不批量格式化。
- 分层：禁止 include 其它层内部头；层间只走 API；`cli/` 不放业务；`audit/evidence` 只读；measure 生产代码不出现 `MeasureCrop`；`check_layers --strict-submodules` 守护。
- 文件行数：未登记的 `.cpp` 与独立 `.hpp` 默认 S（300）；只有 M/L/X（500/1000/无上限）需要显式登记在 [file_size_tiers.py](tools/file_size_tiers.py)，对应 cpp 的 `.hpp` 不计；未登记文件超过 300 行须登记 M/L/X 或拆分。改档还是拆分：一句话能说清职责、改动集中就改档，职责混装才拆；禁止把实现塞进 `.hpp` 或拆成单调用 helper。
- Python 3.10+，只用 `.venv\Scripts\python.exe`；ruff/black；truth 读取用纯 Python GP7 reader（`truth/gp7_truth.py`）；评估必须离线 stub（`--provider stub --stub-path ...`），禁止真实网络/密钥。
- 生成物只写 `build/tmp/` 或 `assessment/review/`；不改 `archive/`、`assessment/V/`、truth/原图；不提交 `out/`、`.venv/`、大文件/大 JSON。Conventional Commits，一次一事；提交前跑相关门禁。
- 推送：远程有 `hust`（`ssh://git@git.hust.edu.cn:32022/U202612431/aiaomr.git`）与 `origin`（`git@github.com:aleksey-45/AIAOMR.git`）；**所有 push 必须两边一起**（如 `git push hust master && git push origin master`），不得只推一边；推后核对两个远程的 `master` 指向同一提交。

### 3.7 完成标准（按变更类别）

先定类别：**A 行为变更**（算法、阈值/px、输出/事件/CLI 参数、序列化、错误/弃权语义改变）；**B 纯结构重构**（只移动/合并/拆分/改名，不改可执行行为）；**C 文档/纯注释**（只改 docs 或 C++ 注释）。不确定时按 A；声称 B 但输出/基线有差异，按 A 补齐证据。类别写进报告首行。

1. 三类共同：验收完成、未越出作用域、未改 archive/outline、未做/未验证项明确；报告给真实命令/结果。
2. **A**：health 7/7 及 `check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`git diff --check` 通过；受影响测试红→绿，可 `--dump`，错误/弃权路径有测试；涉及阈值/px 新增或修改时按 §2.6 与 threshold_policy 列证据。报告含阈值/证据/C4/px 状态（仅涉及阈值/px 时展开，否则写“未改阈值/px，C4 不适用”）、验证覆盖、未验证项、生产净行数。
3. **B**：门禁同 A；受影响测试前后全过；涉及写出/编排路径时给最小行为等价基线（如代表性产物 sha 前后一致）；不新增结构测试（测试改动仅限 include/路径等机械适配）。报告写搬运内容、行为等价证据、测试结果、生产净行数；阈值/C4/px 写“未改（C4 不适用）”。
4. **C**：`check_format`（改 C++ 时）与 `git diff --check`，doc 链接检查如适用；不跑构建/测试。报告写改动与检查结果，不要求净行数、阈值/C4/px。

## 4. 常用门禁

- 构建：`cmake --preset dev-ninja`；重配/中文 VS 依赖用 `tools/configure_dev.ps1`；VerifyGlobs 卡住时用本地 `build/tmp/audit/scripts/{gen_noglob.py,build_p1_parallel.py}`；**不并发构建**；增删测试后必须重配。
- C++ 测试：`build/ninja/src/{common,cli,measure,skeleton,assemble,writers,purify,recognition}/*_tests.exe`；真实 fixture 需 `AIAOMR_STAFF_FIXTURE_DIR=build\tmp\staff_fixtures`、`TMP/TEMP=build\tmp\temp`、PATH 含 `build/ninja/src/cli`。
- Python：`$env:PYTHONPATH="python"; .\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q`
- health 7 项：layers / format / config_defaults / spec_counts / units / calibration_registry / px_thresholds。
- 评估：C3/C4 显式 stub，结果只写 `build/tmp/...`；C4 `--build`→`--strict-evidence`→`--freeze`；多尺度 `tools/assessment/protocols/multiscale_grid.py`。文档见 `docs/architecture/*`、`docs/spec/*_spec.md`、`docs/spec/{purify,skeleton,measure}_parameters.md`；待办 `docs/plan/20261217_remaining_items.md`。
