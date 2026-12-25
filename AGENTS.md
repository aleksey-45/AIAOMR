# AGENTS.md

AIAOMR：贝斯谱和其他乐谱图片（仅限有音高 TAB/五线谱；**不含打击乐/鼓谱**）→ Guitar Pro 7/8（`.gp`）与 MusicXML 4.0（C++20）。六层单向：`recognition → purify → skeleton → measure → assemble → writers`。每层一个目录 + public API；`cli/` 只编排；`common/` 只放值类型/工具；Python 仅用于评估/开发工具，产品运行链不依赖 Python。**本文件只留操作摘要，细节以 `docs/` 为准。** 最近修订：2026-12-25。

必读：[outline.md](docs/architecture/outline.md)、[module_contracts.md](docs/architecture/module_contracts.md)、[coding_style.md](docs/architecture/coding_style.md)、[threshold_policy.md](docs/architecture/threshold_policy.md)、[assessment.md](docs/architecture/assessment.md)、[build.md](docs/build.md)；待办见 [20261217_remaining_items.md](docs/plan/20261217_remaining_items.md)。

## 1. 现状

- 默认：`detect_systems` 开启，skeleton 只消费 purify systems；legacy `find_systems`/`lines` 已删；`assemble` 拥有 canonical 乐谱模型与拼装（public `include/aiaomr/assemble/api.hpp`；源码 `src/assemble/{layout,evidence}/`；`assemble_layout`/`validate_score`/模型 JSON+alignment dump）；`writers` 为 Guitar Pro 7/8 `.gp`（`write_gp7`，统一入口 `write_score`，源码 `src/writers/gp7/`）与 MusicXML 4.0（`write_musicxml`，CLI `--musicxml` 同次另写 `<out>/<song>.musicxml`）；旧二进制 writer/API/测试已删除；measure reader 只收 `MeasureInput`；head/rest 用单一 decision table；P/V/S 画像在 purify；CLI 只传 class/配置。
- C3：旧 exe `6e0b32b5…`（12-17）基线 109/109、core 66/66、full 154/156（余 2 个低 DPI 格）仅作历史，本次未重跑；B1 测量（21:31 exe）core **65/66**（仅既有 old_man rot0 slide fail）、full 合并覆盖 **135/156**（3 个 fail 均既有；余 21 个 da_shi 条件未重跑，full 未全量重跑，详见 assessment §6.2）。**C3/网格仅作 dev 回归，不是泛化证明。** C4：493 条（skeleton 136 + measure 136 + constexpr 221；calibrated 2 / comment_only 35 / uncalibrated 456；px 规则 0 + 豁免 18；px legacy 58；2026-12-25 按当前工作树 rebuild 后；此前 2026-12-24 为 494 条 / constexpr 222；2026-12-22 BLSME/rest 冻结时为 449 条）。2026-12-21 slide/slur/tie：`slide_pairs`/staff schema 6、writers SlideTo（旧 writer，已随迁移删除）、assessment slide 硬门（night pass；v4 bar23 残留；tenshi 滑门 pass 结构门 fail）。
- 测试：2026-12-19 三轮 TEST-DELETE、小范围收尾及符干/横梁/符尾/休止参数/死代码整理；2026-12-22 删除 2 个高置信度 CASE（cli config 表驱动扫描、recognition dump 确定性）与 pytest oracle 自检 1 例，并补 rest nominal-duration/review-publish/BLSME 回归后 **C++ 252 cases / 14,131 assertions、pytest 82 passed / 0 skipped、health 7/7**（8 个测试套件，含 fixtures env；measure 85 cases/11,879 assertions；assemble 44/442 + writers 21/212）。2026-12-21 `assemble` 提取完成 P0–P3：`src/assemble/{layout,evidence}/`、`aiaomr_assemble_tests`；模型新增 `Measure.clef`/`ScoreDocument.navigations`/`Measure.slurs`（`Note.slur` bool 删）；`validate_score` 只做模型不变量，旧二进制可表示范围校验已随旧 writer 删除；`SlideKind` 为语义枚举、位映射只在旧 writer；当时旧 writer 字节 golden 不变、JSON additive（schema_version 仍 1）。`tools/tests` 与 `tools/assessment/protocols/tests` 已删除，不要重建；测试数量不是目标。**C1＝扩充测试集**，不是准入门。
- 2026-12-21（历史；当时 P 单元仍平铺）bass谱.zip 归档：**当时 11 个 ready P**（7 个 PDF+GP 配对；4 个 GP-only synthetic，其中 `plan_b` 为 6 弦 guitar）+ **3 个 PDF-only dev-only** + `assessment/_unpaired_gp/`（`因为夏日将终` 指法变体、加密的 `君は薔薇`）；truth = alphaTab bass 轨 JSON + `truth/<id>.gp` 结构 truth（2026-12-24 由旧二进制 stub 迁为 GP7，`manifest.truth.type` 为 `json`/`gp`），`display_model` 按 PDF multi-rest 冻结（`black_shout`/`yuushinron` explicit）。B0 基线 11 ready 全 FAIL（deterministic 11/11 pass；主因 slide 召回、rest、skeleton/cell 对齐、合成渲染与多检）；P0 nominal-duration expected 修复后当时 **1 PASS（`moujiki_natsu`）/ 10 FAIL**（旧 P 5 truth 仍 pass，dev-only 3/3 smoke pass）；详见 [assessment.md §7](docs/architecture/assessment.md)。
- 2026-12-21 多小节休止：长横条判据由 `3.5deg` 绝对长度改为 **`0.45 × 去除谱号+调号后的格宽`**（首格 content_left=`RowHeader.clef_key_right`，其余格=box.x；854 格真实 crop 实测：真条 run_ratio 0.653–0.958、负例最大 0.290、V 首格去头后约 0.497；derivation 见 calibration registry）。`moujiki` M62 假 multirest 消除（bar62 恢复读取，note F1 1.0，仅余 rest_fabrication=5）；black/night/old_man/hanabi/da_shi 真多小节条保持不变，yuushinron 假条 `(87,0,9)` 消失。
- 2026-12-21 staff 弧/滑线候选优先重构：`marks/{connector_scan,slide_scan,slide_lines,mark_ink,geometry}`，删除 `slide_pair_scan.*`；整格一次候选笔画 + 端点 x 索引锚定符头，去掉按符头对切 ROI 与全局 ink id 去重，单侧/pair 滑线统一一条路径；新增中心线高度覆盖/纵向行程闸剔除三连音括线与颤音波浪线。`stems_marks`/`cross_measure` 共用去谱线 clean。当时 6 个 staff truth 单元 5 pass + tenshi 既有结构 fail（slide 门 night shift 2/2、tenshi legato 4/4）；当时 18 单元 `staff.done.timings_ms.connectors` 累计 75,700→7,419ms（日志口径，−90.2%）。
- 2026-12-22：BLSME 统计模板替换合成椭圆/rest hook（B1；16 条 new/changed 全 derivation、非 measured；旧模板/hook 分支已删，head 3 proposal + 6 verifier、rest 4 proposal + 7 verifier-only）；P0 rest nominal-duration 修复（`moujiki_natsu` 转 PASS）；staff 性能 S1/S3 落地（BLSME 前快照：11/11 staff SHA 一致、verified 23,534→7,249 = 1.33×、staff 墙钟 −22.0%、cross_measure −28.4%），S2 线程策略 NO-GO；CLI 增 `--dump-level eval`。详见 [B1 结果](docs/archive/reports/20261222_blsme_b1_result.md)、[perf plan](docs/archive/plan/20261221_staff_perf_plan.md)、assessment §6。**当时新基线（HEAD 02e4661）**：11 单元 total 42,972 ms；measure 28.9% / purify 26.0% / staff 21.4%；staff verified/noteheads 8,023/5,404 = 1.48×；下一热点是 measure/rest 读取——见 [perf baseline](docs/archive/reports/20261222_perf_baseline_02e4661.md)。
- 2026-12-24 Guitar Pro 7 迁移：Guitar Pro 默认输出改为 `.gp`（ZIP + `Content/score.gpif`；`write_gp7`/`write_score`，源码 `src/writers/gp7/`）；MusicXML 4.0 为并列主输出（`write_musicxml`；`run --until write --musicxml` 另写 `<out>/<song>.musicxml`；`--write-tracks` 对两种格式同语义）；旧二进制 writer/API/测试已删除。写出路径：`run --until write` → `<out>/<song>.gp`，开发 `aiaomr write --out` 也是 `.gp`。GP7 写层：TAB 轨 String/Fret，非 TAB 轨 pitched-only（Octave/Tone/Midi，实测 MIDI 0..127），Note 级 tie，Beat 级 `<Legato>` slur 链；反复/ending、小节线、导航、ghost/slide/dead 记 lossy（MusicXML 覆盖 repeat/ending/barline/navigation/tempo），写谱 key 冲突记 `key_conflict`；调弦/谱号未知仅 warning；strict 有损即 `E_WRITE` 不落盘。truth 已迁为 `.gp`（纯 Python GP7 reader；旧二进制 truth 兼容层已退役；alphaTab 1.9.0 仅 dev oracle/迁移）。格式见 [gp7_format_notes.md](docs/spec/gp7_format_notes.md)。**2026-12-24 GP7 迁移时点的全 C++ 测试（exit 0，历史）**：common 25/4、purify 1038/48、recognition 533/30、skeleton 769/51、measure 12121/97、assemble 1265/71、writers 401/25、cli 823/39（assertions/test cases）；pytest 110 passed（历史）。**当时健康门**：`check_format`、`check_layers --strict-submodules`、`check_config_defaults`、`check_spec_counts`、`check_units`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence` **7/7 通过**（2026-12-25 发布前补齐 tempo BPM 数值域豁免与 4 条 rest/skeleton 阈值 derivation，并重建 registry；历史）。
- 2026-12-25 发布 v0.5.0：`CHANGELOG.md` 回溯补齐 `v0.1.0`–`v0.4.3` 发布说明与 milestone tag；`v0.1.0` 指向 v0.2.0 前最后一次推送的最新提交 `4928adc2`（2026-11-30 23:19 +08）。README 润色、品牌 logo、致谢（纯 @ 文本）、OMR 五方基准报告与 6 张对比图转正至 `docs/research/omr_benchmark/`；GitHub 简介/topics 同步“贝斯谱和其他乐谱图片（不含打击乐/鼓谱）”。
- 2026-12-25 类先行迁移后现状（当前 HEAD）：评估语料迁至 **`assessment/<class>/<instrument>/<unit>/`**——P 21 = `P/bass` 19 + `P/piano/parade` + `P/guitar/plan_b`；V 6 全在 `V/bass`（本地 ignored）；`_template`/`_unpaired_gp`/`review`/`thresholds.toml` 原位。harness 支持 `--set assessment/P`、`--set assessment/P[/<instrument>]`、`--set assessment/V/bass`、`--instrument bass[,guitar]`（`--case` 仍按 unit id）；manifest.instrument 与父目录不一致、未知 instrument、重复 unit id 报数据错误 2。report 每 unit 带 `instrument`，`summary.by_instrument`/`gate_summary.by_instrument` 按 instrument 分组；review index key 为 `(class,instrument,id)`，out/review 仍为 `<root>/<class>/<unit>`。E2E：`--set assessment/P --until measure` 21 单元 9 pass/12 fail/0 error、`--set assessment/V` 6 单元 4 pass/2 fail，均与迁移前逐 id/status 一致。**当前测试**：C++ **396 cases / 17,205 assertions**（common 20/3、purify 1112/50、recognition 356/28、skeleton 901/62、measure 12406/119、assemble 1212/68、writers 399/25、cli 799/41；assertions/cases）；pytest **114 passed**；`check_units.py --strict` ready=19/dev-only=8；`make_expected.py --check` skeleton=16/measure=16/failed=0。**health**：迁移前/无外部 WIP 时 7/7 通过；当前工作树因并行产品 WIP 实测 **5/7**（`health_format`：`src/common/glyph_match/{binary_f1,soft_zncc}.cpp`、`src/measure/staff/marks/accidental_scan.cpp`、`src/measure/staff/rest/rest_template.cpp`、`src/measure/tests/unit/test_staff_fixture.cpp`、`src/skeleton/meta/{key_match,meta_shared}.cpp` 改动行 clang-format 未净；`health_layers`：`accidental_scan.cpp:13` 跨模块 include、`rest_template.cpp` 361 行 > S 档 300、`test_staff_fixture.cpp` 526 行 > M 档 500（WIP 变动中）；`health_calibration_registry` 已在 2026-12-25 按当前工作树 `--build` 后通过，C4=493 条）。非 assessment 迁移/文档改动，详见 [docs/build.md](docs/build.md) §9 状态注。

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

- 证据：arXiv:2610.24949 发现多余测试/重跑/检查不提高成功率；arXiv:2612.04613 显示 agent 常加未要求的测试/文档/错误处理/重构，1–1.5× 参考规模最好、>10× 明显更差，短提示可减少约 40% 过工程。
- 默认最小实现，不“以防万一”堆防御：不加第二套 fallback、重试环、重复校验、通用异常框架、单实现抽象/工厂；不把“更安全/更完整”当理由。
- 新增 guard/fallback/测试前先问：**没有它，哪个已观察到的失败会回来？** 答不出就删。删除优先于压缩/重命名；删后同步文档与计数。报告也要列删了什么/为什么可以删；不要用自己写的 defensive test 证明 defensive code。

## 3. 代码与提交

- C++20；4 空格；行宽 100；`snake_case`/`PascalCase`/`kPascalCase`；`#pragma once`；值语义/const/RAII；`enum class`；不写魔法数字；注释简短写 why；不批量格式化。
- 分层：禁止 include 其它层内部头；层间只走 API；`cli/` 不放业务；`audit/evidence` 只读；measure 生产代码不出现 `MeasureCrop`；`check_layers --strict-submodules` 守护。
- 文件行数：每个 `.cpp` 与独立 `.hpp` 必须在 [file_size_tiers.py](tools/file_size_tiers.py) 登记 S/M/L/X（300/500/1000/无上限）；对应 cpp 的 `.hpp` 不计。工作时自觉判断**改档**还是**拆分**：一句话能说清职责、改动集中就改档，职责混装才拆；禁止把实现塞进 `.hpp` 或拆成单调用 helper。
- Python 3.10+，只用 `.venv\Scripts\python.exe`；ruff/black；truth 读取用纯 Python GP7 reader（`truth/gp7_truth.py`）；alphaTab 1.9.0（`tools/assessment/gp7_oracle/`，Node，dev-only）用于 `.gp` 读回/旧 truth 转换；评估必须离线 stub（`--provider stub --stub-path ...`），禁止真实网络/密钥。
- 生成物只写 `build/tmp/` 或 `assessment/review/`；不改 `archive/`、`assessment/V/`、truth/原图；不提交 `out/`、`.venv/`、大文件/大 JSON。Conventional Commits，一次一事；提交前跑相关门禁。

### 3.7 完成标准

1. 验收完成、测试红→绿；未做/未验证项明确；未越出作用域；未改 archive/outline。
2. health 7/7 及 `check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`git diff --check` 通过（2026-12-25 发布准备时健康门 7/7 通过；当前并行 WIP 期间实测见 §1 现状）；可 `--dump`，错误/弃权路径有测试。
3. 报告含真实命令/结果、阈值/证据/C4/px 状态、验证覆盖、未验证项、生产净行数。

## 4. 常用门禁

- 构建：`cmake --preset dev-ninja`；重配/中文 VS 依赖用 `tools/configure_dev.ps1`；VerifyGlobs 卡住时用本地 `build/tmp/audit/scripts/{gen_noglob.py,build_p1_parallel.py}`；**不并发构建**；增删测试后必须重配。
- C++ 测试：`build/ninja/src/{common,cli,measure,skeleton,assemble,writers,purify,recognition}/*_tests.exe`；真实 fixture 需 `AIAOMR_STAFF_FIXTURE_DIR=build\tmp\staff_fixtures`、`TMP/TEMP=build\tmp\temp`、PATH 含 `build/ninja/src/cli`。
- Python：`$env:PYTHONPATH="python"; .\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q`
- health 7 项：layers / format / config_defaults / spec_counts / units / calibration_registry / px_thresholds。
- 评估：C3/C4 显式 stub，结果只写 `build/tmp/...`；C3 只作回归；C4 `--build`→`--strict-evidence`→`--freeze`；多尺度 `tools/assessment/protocols/multiscale_grid.py`。文档见 `docs/architecture/*`、`docs/spec/*_spec.md`、`docs/spec/{purify,skeleton,measure}_parameters.md`；待办 `docs/plan/20261217_remaining_items.md`。
