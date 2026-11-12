# 代码审查报告：冗余代码 / 结构 / 注释（2026-11-10）

> 这是**审查报告，不是规范**。与 `docs/spec-v3.md` 冲突时以规格为准。
> 基线：`2bd8dc4`（class-5 整曲 4 帧批次之后）。只读审查：源码、测试、工具与相关文档。
> 方法：4 个分区 reviewer（cli/events/eval、score/locate、score 顶层、L1/L2/kernel/writers）
> + 机械扫描（AST 未引用名、重复函数体、import 图与产品入口可达性、注释引用核对、
> `docs/detectors.md` 登记名使用率）。
> 门禁现状：`tools/code_health.py` 0 违规；`pytest -m "not slow"` 1416 passed / 3 skipped；
> `tools/check_detector_docs.py` 退出 0；`test_layers / test_spec_refs / test_code_budget` 22 passed。

结论先行：**没有越层依赖、没有超预算文件、没有超长函数**；问题集中在三处——
① 事件/提示词/配置的**文字契约与实现不一致**；② 400 行拆分与旧调用迁移留下的
**死代码与重复实现**；③ 阈值类注释**停在旧值**，机械守卫查不出语义漂移。

## 1. 阻断级（契约/红线，先修）

| # | 位置 | 事实 | 建议 |
|---|---|---|---|
| R-01 | `cli/run.py` 的 `run.finished`、`cli/control.py::block`、`events/render.py::_render_run_finished` | 成功路径不发 `gp5`，渲染器 `if not gp5: return None` → human 模式成功时没有"✓ 产物"一行；失败路径的 `run.finished` 不带 `block{stage,error,reason,...}`，只显示"✗ 运行结束（failed）"。spec §10.4 要求 `gp5/seconds/artifacts[]`，失败另有 `block`。事件测试用手工 data 覆盖渲染分支，所以没红。 | 生产端补 `gp5`、`seconds`、`artifacts[]`、失败 `block`；加一条 CLI human 输出端到端断言。 |
| R-02 | `configs/providers/deepseek-flash.toml:6`、`providers/deepseek_flash/caps.py:22`、`measure/read.py::read_systems`、`cli/stage_skeleton.py::stage_skeleton` | 配置注释写"运行时取 `min(本值, caps.max_concurrency)`"，全仓没有任何代码读 `caps.max_concurrency`；`caps` 另有 6 个字段全仓 0 次读取（`supports_vision/image_token_rule/max_side_px/supported_formats/supports_detail_param/peak_hours`）。违反 AGENTS 红线"不许硬编码厂商限制，运行时一律取 min(配置值, caps 值)"。 | 并发统一取 `min(cfg.provider.max_concurrency, provider.caps.max_concurrency)`；未消费的 caps 字段要么接线要么在 spec 标 reserved。 |
| R-03 | `score/locate/class5.py`、`docs/detectors.md`「UI 画像/掩码」行 | `_UI_DARK_ROW_RATIO=0.85` 定义后零引用；`ui_profile` 只做 `gray.mean(axis=1) < _UI_DARK_ROW_MAX`，没有"行覆盖 ≥0.85"判据。代码注释、overlay 的 `why` 文案、detectors.md 都登记了这条不存在的判据。 | 二选一：补逐行覆盖率判据并用上常量；或删常量并把三处文字统一成"仅灰度均值 < 70"。 |
| R-04 | `measure/prompts/correction.md:8,21` | 第 8 行"没有要改的就输出空数组 `[]`"，解析器要的是 `{"corrections":[...]}`；第 21 行"上面六个字段之一"与实际 7 个字段（含 `mute`）不符。照提示词输出会 G3 失败并触发付费重试。 | 改成 `{"corrections":[]}` 与"七个字段"；前缀改动必须升 prompt 版本（correction-3）并同步 spec/AGENTS/detectors。 |
| R-05 | `measure/prompts/structure.md:9` | 提示词允许 `count` 1–999，契约 `StructureBar.count = Field(ge=1, le=64)`；模型按提示词返回 65–999 会被 G3 拒绝并付费重试。 | 提示词收窄到 1–64（保留契约侧安全上限）；升 structure prompt 版本。 |

## 2. 冗余代码（可直接删）

| 位置 | 事实 | 处置 |
|---|---|---|
| `cli/reread.py` 的 `reread_suspects`/`reread_alarms` 及 9 个配套函数（约 230 行） | `src/`、`tests/`、`tools/`、`scripts/` 全部 0 调用；文件头注释称"供历史测试与回退参考"，没有任何测试用它。 | 删除函数与只为它们服务的 import；模块 docstring 去掉"旧盲读保留"一段。 |
| `cli/crops.py::keysig_crop` | 零调用；docstring"调号的窄问题只喂这张图"与"不为一个数字单发小图"红线方向相反。`docs/threshold-audit.md` 仍引用旧名 `src/aiaomr/cli.py::_keysig_crop`。 | 删除；旧审计文档引用另行标注。 |
| `measure/route.py::load_cached_route` | 除定义外全仓 0 调用；docstring 说"给 L3 短路用"，实际 `route()` 内部自己读缓存。 | 删除。 |
| `score/read_merge.py::_note_missing`、`_same_rhythm` | 零调用；`_needs_value` 里 `not any(note.tieFromPrevious ...)` 在 `not beat.notes` 为真时恒真。 | 删两个函数、简化 `_needs_value`。 |
| `measure/correction.py::_FIELDS` | 仅定义一次、无使用；字段闭集由 `Literal[...]` 强制。detectors.md 仍把它登记为出处。 | 删除并让文档改指 `Correction`；或用 `get_args` 派生并真正消费。 |
| `score/geometry_measures.py::ONSET_CLUSTER_DX_DEG` | 零引用；真正的聚类阈值在 `score/verify/onset_anchor.py::_ONSET_CLUSTER_DX_DEG`。detectors.md 把"几何 onset 聚类"登记在无人使用的常量上。 | 删常量、修正 detectors 登记位置与注释。 |
| `score/locate/class5.py::_UI_DARK_ROW_RATIO` | 见 R-03。 | 见 R-03。 |
| `writers/gp5/writer.py::_ticks` | 零调用（时值换算由 `gp.Duration` 完成）。 | 删除。 |
| `score/verify/onset_anchor.py::calibrate_offset` | 只有测试调用；`reconcile` 内联重写了"Δx 样本中位数"。 | 删或让 `reconcile` 复用。 |
| `score/skeleton/read.py::apply_ts_inference`、`apply_header` | 只有测试调用；`read_skeleton` 不调用它们 → IR 的 `timeSignatures/keySignatures` 永远只有 measure 1，P0"中途变化"未接线。 | 接线或删除并在 spec 写成已知限制。 |
| `score/locate/class5.py::UiProfile.covers` | 零调用。 | 删除或注明保留用途。 |
| `score/locate/staff/rest_types.py::RestMark.dots` | 从未被读取或回填；docstring 说"由 Task 8 用 `find_dots(..., rests=...)` 回填"，全仓没有调用点传 `rests=`。 | 删字段 + 改注释，或真正回填。 |
| `score/preprofile.py::_fragment_skew_deg`、`score/rhythm_second_opinion.py::_GeometryJob` | 前者注释"兼容旧签名"但本文件 :311 在用；后者全仓（含 tests）零引用。 | 删别名；前者内联或改注释。 |
| `events/emitter.py::Sink/open_sink`、`events/model.py::STAGES/LEVELS`、`cli/reporter.py::_Tee` | 前两者产品代码零调用（只有测试）；`Reporter` 又自建 `_Tee` 和 auto→human/ndjson 判定。同一落点两套实现。 | 二选一：Reporter 复用 `open_sink`，或删 Sink 一族并改测试。 |
| `cli/run.py` 的 `-v/--verbose`、`--quiet` | 只被 argparse 解析，全仓库无人读取。 | 实现日志级别，或删参数并同步 spec §2.10。 |
| `kernel/errors.py::E_SKELETON_UNREAD`、`ERROR_SEVERITY`、`ERROR_EXIT_CODE`、`cli/control.py::block` | 错误码从未 raise；两张表 src 无消费者（只有测试读）；运行时码→退出码映射另写在 `block()` 的 if 链里，且 `E_SKELETON_UNREAD` 表里是 1、`block()` 走默认 2。 | `block()` 改用 `ERROR_EXIT_CODE.get(code, 2)`；无用的码/表接线或删除。 |
| 小项 | `measure/read.py` 未用 `MeasureRead`；`build_suffix(task, cfg)` 的 `cfg` 未用；`measure/align.py::geometry_strings` 的 `string_count` 未用；`assemble.py` 的 `alarms` 形参进函数就 `del`；`eval/score.py` 未用 `Skeleton`、`Metric.as_dict` 零调用；`measure/read.py` 三连空行。 | 下次改动顺带清。 |

## 3. 重复实现（应合并，改一处漏一处）

| 重复项 | 位置 |
|---|---|
| `_uniform_spacing` 同构 12 行 | `score/locate/staff/lines.py` ↔ `score/locate/tab/lines.py`；抽到 `locate/preprocess.py`（两带共用 CV 原语） |
| `_infer_deg` / `_measure_of` 逐字复制 | `score/staff/read.py` ↔ `score/staff/rhythm.py` |
| `_isolated_ratio` 逐字复制 | `score/preprofile.py` ↔ `score/route.py` |
| TAB 带几何 + `_BAND_PAD_DEG` 两份 | `score/locate/tab/slides.py` ↔ `score/locate/tab/digit_scan.py::scan_candidates` |
| 文本调用骨架约 150 行同构 | `measure/correction.py` ↔ `measure/route.py`：`*Error.__init__`/`*Outcome`/`load_prompt`/`cache_path`/`_read_cache`/`_write_cache`/重试循环 |
| `_MAX_REPAIR_CHARS = 500` 定义 4 份 + 字面量 500 另 3 处 | `measure/{read,correction,route,structure}.py`、`measure/rhythm_review.py`、`measure/schema.py` |
| `"rhythm-geometry.json"` 三处各定义一次 | `cli/{stage_read,stage_verify,reread}.py`；应统一收进 `cli/geometry_cache.py`。`"preprocess.json"` 同样 2 处 |
| 同一次 run 两套算法读印刷小节号 | `score/skeleton_cv.py::read_printed_measures` 与 `score/locate/staff/numbers.py::read_printed_chain`（需讨论能否统一） |
| A4 永不触发 | `score/verify/invariants.py::check_digit_head`：`digits` 与 `heads` 取自同一批 note，`digits <= heads` 恒真；A4 正例无测试 |
| `quality_of` 原因体系空转 | `score/staff/rhythm_types.py`：生产恒传 `reasons=()`，`_is_blocking` 只在测试直接构造 `MeasureQuality` 时生效 |

## 4. 不合理的结构

| 位置 | 事实 | 建议 |
|---|---|---|
| 6 个文件正好 400 行（预算硬上限） | `cli/stage_read.py`、`measure/crop_plan.py`、`score/integrate.py`、`score/locate/skeleton.py`、`score/locate/staff/numbers.py`、`score/tab/facts.py`：任何新功能都会撞线。 | 动到哪个先拆哪个；优先 `stage_read`。 |
| `cli/stage_read.py::collect_reads` + `cli/run.py` 调用点 | 被无条件调用，正常路径 `ctx.reads` 必非空立即 return；早停时算完也没人消费。docstring 称"空操作防重复覆盖"，但函数体不是空操作。 | 删调用+函数，或改成真正的兜底并写清唯一生效场景。 |
| facade 冻结了已迁走的常量 | `score/locate/staff/heads.py` 一批 `_HEAD_*`（如 `_HEAD_RING_DEG`、`_HEAD_PEAK_WIN_DEG`、`_ONSET_STACK_DX_DEG`）、`beams.py` 同类只作 spec/detectors 锚点，运行时零消费者。 | 逐条核对 spec §5.2：还有契约价值就注明"仅契约锚点"，否则删除。 |
| 阶段名三套 | `events/model.py::STAGES`、`cli/run.py::STAGES`、实际 emit 的 stage（`input/preprocess/route/write/reread` 不在 model 集合；`ingest/adjudicate/build/eval` 从未出现）。 | 收敛成一份并加写出校验。 |
| `cli/bridges.py::collect_tab_facts` | 每次调用 `inspect.signature(read_tab_facts)` 探测固定签名，三个判断恒真；`prepared is None` 时 `derived/machine_labels` 被静默丢弃。 | 去掉反射直接传参。 |
| `score/route.py::OpSpec.requires/fallback` | 声明了前置/回退，运行时从不执行：AI 返回 `read.tab_geometry` 不给 `locate.systems` 仍合法。 | 要么执行，要么删字段。 |
| 干净短路两处 | `cli/route.py` 先判一次，`score/ai_router.py::choose_ai_route` 内部再判 → CLI 的 `SOURCE_PROGRAM` 分支不可达，`clean_reasons` 只有测试读。 | 收敛到单一入口。 |
| `cli/stage_locate.py::_numbering_grid` | CLI 里复刻了 `numbers.py::_structure_checked` 的跨系统小节数对账，reason 写成字面量而非既有常量。 | 对账下沉到 `numbers.py`，CLI 只发事件/落盘。 |
| `cli/context.py::RunContext` | 只写不读字段：`budget`、`tab`、`total_measures`；另有 `profile/preprofile/class5_*/requested_ops/...` 靠未声明动态属性传递。 | 跨阶段要传的补进 dataclass，其余删除。 |
| 测试结构 | `tests/corpus/test_skeleton_cv.py` 缺 `skipif`：缺 `out/tmp/bench-base` 时 5 例直接 `FileNotFoundError`（同目录其他 corpus 测试都 skip）；`tests/test_cli.py` 已 1013 行；`_system` 测试 helper 在 6 个文件里复制。 | 补 skip 守卫；拆 test_cli；抽 tests 公共 helper。 |
| `measure/rhythm_review.py` 实验线 | 218 行（spec §2.4 明写"产品主链不调"），仍有独立 prompt 版本、contracts 类型、测试与 tools，并复制了 `read.py` 的调用/重试骨架。**规格认可的保留，不是缺陷**。 | 冻结或接线二选一；冻结后不再复制新逻辑。 |

## 5. 注释/文档漂移

| 位置 | 事实 |
|---|---|
| `measure/prompts/correction.md` | 空数组写法与"六个字段"（见 R-04）。 |
| `measure/prompts/structure.md` | `count` 1–999 与契约 `le=64` 不符（见 R-05）。 |
| `score/locate/staff/rests.py:53` | 概述写"填充 ≥0.85、宽高比 ≥2.0"，紧接常量是 `0.82`/`1.8`（下行注释已解释放宽）。 |
| `score/locate/staff/flags.py:36` | 概述"最小高 0.30 格"，两行后常量 `_FLAG_MIN_HEIGHT_DEG = 0.50`。 |
| `score/locate/staff/head_templates.py:44` | 注释 whole 宽"1.66–1.72"，紧接表从 `1.60` 起。 |
| `score/locate/tab/glyphs.py::_components` | docstring"返回 (stats, labels)"，实际返回 `(count, labels, stats)`。 |
| `measure/rhythm_review.py:34` | 注释"五线谱末线下方 0.50 格起"，实现是 **TAB 顶线上方** 0.50 格（函数 docstring 自己写对了）。 |
| `score/geometry_measures.py:38` | 注释"与 R-20 `_ONSET_CLUSTER_DX_DEG` 同口径"并在 detectors.md 登记，但本文件根本不聚类。 |
| `events/__init__.py:9` | "`utc_now` 保留绑定以兼容外部调用方"——全仓没有该 import 的调用方，也不在 `__all__`。 |
| `cli/geometry_cache.py` 模块 docstring | 说"每类缓存带版本号"，但 `save_geometry_cache`/`save_tab_geometry` 载荷没有 version 字段（格式改了不会失效）。 |
| `eval/score.py` 模块 docstring | 说"四个指标…§9.2"，spec §9.2 列 8 个；实现的 `alignment` 不在清单里，缺 `system_recall/json_valid/alarm_resolved/structure_change_recall`。 |
| `score/locate/skeleton.py:4` | 模板"由 `out/tmp/t0/gen_templates.py` 离线生成"——该路径在仓库不存在，不可复现。 |
| `docs/threshold-audit.md` | 引用 `src/aiaomr/cli.py` 的 `_header_crop/_keysig_crop`：文件与名字都不存在（现 `cli/crops.py::header_crop`）。 |
| `cli/stage_verify.py::judgements` | `reread/alarmReread` 与 `rereadAdopted=0` 恒为零——spec §10.4 写"兼容保留 0"，**不是缺陷**，但已无生产者，建议在 spec 写明"永久兼容占位"。 |
| 小项 | `staff/__init__.py` 只写"认出五条等距谱线"（包内还有 heads/stems/beams/rests/dots/ties/flags/accidentals/headers/numbers）；`cli/stage_locate.py` 的 `_measure_profile` docstring 说"input 阶段"实际在 locate；`cli/budget.py` "与原实现逐字一致"（单体 `cli.py` 已不存在）；`cli/reread.py` docstring 的 `construct` 符号不存在。 |

## 6. 顺带发现（不在三问范围）

| 位置 | 事实 |
|---|---|
| `measure/read.py::_read_one` | schema 重试两次全失败时 `usage=None`（provider 错误路径也是）；调用方只在 `result.usage` 非空时 `guard.charge` → **已付费调用不进账本**（对照 `measure/rhythm_review.py` 会累加 usage）。 |
| `score/verify/invariants.py::check_pitch_identity` | 直接 `tuning[note.string-1]` 无范围守卫；合成输入可复现 `IndexError`，而 `check_all` docstring 写"不抛异常、不阻断"（A3 本应兜住越界）。 |
| `writers/gp5/writer.py::warnings` | 产出"有生效拍号缺失，已按 4/4 写出"的 warning，但 `build.written` 只发 `path/bytes/roundtrip`，warning 永远到不了用户。 |
| `cli/budget.py::_actual_cost` | `cnyActual` 恒按峰价算（`is_peak` 只有测试调用），谷时也按峰价；预算比较用的 `cny` 是谷价，口径本身符合红线，但 `actual` 名不副实。 |

## 7. 已核实"不是问题"（避免误伤）

- 没有越层 import：`score/` 不 import `providers/`，模型调用只在 `measure/`。
- 3 处 import 环（`cli.budget↔control`、`verify.digit_check↔invariants`、`score.geometry_jobs↔rhythm_second_opinion`）都是函数内延迟 import，注释已说明成因；建议抽公共模块，但不是违规。
- `kernel/errors.py` 的 11 个错误码与 spec §3.3 一一对应（无多无缺）。
- 旧 `structure-review.md` 点名的死别名（`ZERO_COST`、`_window_bounds`、`_Symbols`、`_seed_digit`、`measure/read.py` 旧兼容块）已清理干净。
- `tools/check_detector_docs.py` 只校验"名字存在/值一致"，查不出"登记了但从不使用"——本报告 R-03 与第 2 节两条常量属于这一类。

## 8. 修复顺序

1. **P0**：R-01..R-05；删除 `cli/reread.py` 旧盲读链、`keysig_crop`、`load_cached_route`、`_note_missing/_same_rhythm`、`_ticks`、`_GeometryJob`；`_UI_DARK_ROW_RATIO`/`ONSET_CLUSTER_DX_DEG`/`_FIELDS` 与 detectors.md 对齐；corpus 慢测 skip 守卫；`_read_one` 失败调用计费。
2. **P1**：合并第 3 节重复实现；统一阶段名；补 `run.finished` 字段；删 `Sink`/反射/`OpSpec` 空约束；`RunContext` 字段清理。
3. **P2（第三批已完成主体）**：400 行拆分全部收口（`integrate.py`/`tab/facts.py`/`locate/skeleton.py`/`staff/numbers.py`/`stage_read.py`/`crop_plan.py`，均 facade + 实现模块）；第 5 节注释基本对齐（eval/geometry_cache/staff/`__init__`/stage_locate/budget 已改，历史报告加时间标注）；仍剩：`tests/test_cli.py` 拆分（1013 行）、caps 6 个未消费字段、少量签名级冗余参数。

## 9. 修复进度

- **2026-11-10（本报告落库同批，P0 第一批已修）**：
  - 契约：`run.finished` 补 `gp5`/`seconds`/`artifacts[]` 与失败 `block{}`，中断改 `aborted`（配 `test_cli` 的 ndjson + human 断言）；
  - 红线：并发统一 `min(cfg, caps)`（`measure/read.py::concurrency_limit`），read/rhythm_review/skeleton 共用；
  - 计费：schema 重试失败时累加 usage 回 `MeasureResult`，已付费调用不再漏账（`tests/measure/test_read.py` 已锁）；
  - 提示词：correction 升 `correction-3`（输出形状/字段数文案）、structure 升 `p1`（count 1–64），spec §2.12/§4.2、AGENTS、detectors 同步；
  - 死代码：删 `cli/reread.py` 旧盲读链（约 230 行）、`keysig_crop`、`load_cached_route`、`collect_reads`、`_note_missing/_same_rhythm`、`writer._ticks`、`_GeometryJob`/`_fragment_skew_deg`；`_UI_DARK_ROW_RATIO`/`ONSET_CLUSTER_DX_DEG`/`_FIELDS` 删除并同步 `docs/detectors.md`；
  - 测试：corpus 四曲基线缺产物改 skip；门禁 `code_health` 0、`check_detector_docs` 一致、`pytest -m "not slow"` 1441 passed / 3 skipped。
- **2026-11-10（第二批：第 3 节重复实现 + 阶段名）**：
  - `_uniform_spacing` 抽到 `score/locate/preprocess.py::uniform_spacing`（五线谱/TAB 共用）；
  - `_infer_deg`/`_measure_of` 抽到 `score/staff/grid.py`（read/rhythm 共用）；
  - `_isolated_ratio` 收进 `score/preprofile.py::isolated_ratio`，`score/route.py` 复用；
  - TAB 带几何抽到 `score/locate/tab/digit_scan.py::band_geometry`，`slides.py` 复用并删掉自己的 `_BAND_PAD_DEG`；
  - 500 字重试截断与重试分隔句收进 `measure/schema.py::MAX_REPAIR_CHARS`/`REPAIR_SUFFIX`（read/correction/route/structure/rhythm_review 共用）；
  - `rhythm-geometry.json`/`preprocess.json` 文件名收进 `cli/helpers.py`（read/verify/reread/preprocess 共用）；
  - 阶段名收敛：`events/model.py::STAGES` 改成实际发出值，spec §8.2/§10.3 同步，加"CLI `--until` ⊆ 事件 stage"断言；
  - `score/route.py` 的 `preprofile` 转出面精简（删 8 个无消费方 import，保留测试/契约仍引用的 4 个名字），顺带清掉 `measure/structure.py` 未用 `Config`。
- **2026-11-10（第三批：并行收口，6 个写作用域互不重叠的 agent 完成）**：
  - L2 文本调用骨架 `measure/text_call.py`（缓存信封 + 重试 ≤1 + usage 累积），correction/route 各留 schema/后缀/错误类型，缓存 JSON 逐字节不变；
  - 事件落点合一：`Reporter` 复用 `events.open_sink`/`TeeStream`/`resolve_format`，删掉 `_Tee` 与第二套格式判定；
  - `OpSpec.requires/fallback` 真正执行（缺前置按注册表补齐、`read.model_all` 按 fallback 回落、pre-locate op 非法；补全/回退进 reasons/warnings，fallback 时 confidence 0.5）；
  - `RunContext` 删只写字段 `budget/tab/total_measures` 与无用动态写（`preprofile/class5_profile/numbering_conflicts/class5_merge_info`），跨阶段属性登记为带默认值字段；`--format auto` 只在 `events.resolve_format` 一处解析；
  - 400 行拆分全部收口：`score/integrate.py`(24) + `integrate_facts/apply`、`score/tab/facts.py`(28) + `facts_scan/cache`、`score/locate/skeleton.py`(161) + `skeleton_printed/templates`、`staff/numbers.py`(135) + `numbers_chain`、`cli/stage_read.py`(273) + `geometry_evidence`、`measure/crop_plan.py`(347) + `crop_render`；旧名 facade re-export、`_UPPER` 常量留原文件；
  - 注释对齐：rests/flags/head_templates/dots/glyphs/rhythm_review 的阈值/返回值/抹白起点注释按实际代码修正；skeleton 模板生成路径注释不再引用不存在的 `out/tmp`。
- **仍未修（低优先，非阻塞）**：R-02 的 caps 6 个未消费字段（`supports_vision/image_token_rule/max_side_px/supported_formats/supports_detail_param/peak_hours`）；`measure/align.py::geometry_strings` 的 `string_count`、`measure/read.py::build_suffix` 的 `cfg`、`assemble.alarms` 等签名级冗余参数；`threshold-audit.md`/`structure-review.md` 属历史报告，已加时间标注，不再逐行刷新。
