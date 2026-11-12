# 测试与语法质量审计（2026-11-10）

> 这是**审计报告，不是规范**；与 `docs/spec-v3.md` 冲突时以规格为准。
> 审计对象：`148af64` 工作树（第 3 批重构后）。**本轮只读，未改任何源码/测试**。
> 方法：AST 全量扫描（测试函数归一化/断言序列/反模式、源码控制流/未用参数/死赋值）、
> 手动抽查、以及公开规范/研究资料对照（PEP 8、Google Python Style Guide、pytest 文档、
> 测试坏味道目录、LLM 生成测试/代码的实证研究）。
> 基线：`pytest -q` → **1535 passed, 35 skipped**（`tests/` 116 文件、1128 个 test 函数、
> 1570 个收集用例、约 3.5 分钟）；`tools/code_health.py` 0 违规；`test_layers/test_spec_refs/
> test_code_budget/test_detector_docs` 28 passed。

## 0. 结论摘要

- **测试按行为看基本不冗余，但"常量归一"后仍能找出重复用例**：函数体逐字节相同的组为 **0**；
  把字面量替换成占位符后有 **20 组 44 例**（其中同文件 15 组），主要是分层守卫/阈值锁的
  "同一段逻辑换参数"；跨文件重复集中在 route/correction 两个 prompt 文件与 corpus/单测各一份
  的字形常量锁。测试套件没有"同一行为被测三遍"的问题，**重复的是脚手架与样板**。
- 真正的冗余在**测试脚手架**：`_system` 在 17–18 个文件各写一份（合计 239 行）、`_page` 15 份
  （119 行）、`_read`/`_block`/`_beat`/`_note`/`_run` 各 5–8 份，七类共约 **538 行**；另有
  **11 份手写假 Reporter + ≥10 份假 Ctx**（可再省 300–400 行），`skeleton()`/tab 夹具/idempotent
  与 locate-resume 的假上下文也各复制多份。
- **源码唯一的红线级问题**：`cli/stage_read.py` 的 measures 缓存 JSON 不是原子写，读侧也不
  容忍损坏文件——违反 AGENTS"所有 JSON 先写临时文件再改名"，`--resume` 遇到半截文件会直接
  崩（详见 §2 第 1 条）。
- 源码语法整体干净：无裸 `except:`、无 `import *`、无可变默认参数、无生产 `assert`、无
  `time.time()`/`datetime.utcnow()`、无 TODO/FIXME；877 个函数 80.2% 参数+返回值全注解。
  剩余问题集中在**复制粘贴的调用骨架、死赋值/未用参数、少量非地道写法**。
- 测试反模式集中在研究里点名的那几类：**Assertion Roulette（705 个多断言无消息测试）**、
  **条件逻辑（131 个，含 108 个非 corpus）**、**Sleepy Test（4 处 `time.sleep`）**、
  **重复断言（10 个测试）**、**异常 oracle 偏弱（69 个 `pytest.raises` 里 46 个只断言异常
  类型、不查 code/message）**。`Magic Number Test` 在本仓是 AGENTS 明文要求（规格数字写死），
  不算坏味道。

## 1. 冗余测试与测试反模式

### 1.1 冗余（可合并/删除）

| # | 位置/规模 | 事实 | 建议 |
|---|---|---|---|
| T-01 | 测试 helper：`_system` 17 份 239 行、`_page` 15 份 119 行、`_read` 8 份 56 行、`_note` 6 份 43 行、`_block` 8 份 37 行、`_beat` 7 份 20 行、`_run` 5 份 24 行 | 同名本地工厂函数在多个测试文件重复；各自有 2–4 个完全相同的最大组，其余只差参数。总计约 538 行测试脚手架 | 上提到 `tests/fixtures/pages.py`/`systems.py`（已有 fixture 目录）或 `conftest.py`，用参数化工厂；可先去重 `_page`/`_system` 两批（约 350 行） |
| T-02 | `tests/measure/test_correction_prompt.py:263` ↔ `tests/measure/test_route_prompt.py:328` | 跨文件 token 相似度 **0.96**：cache 复用、retry 截断、provider 错误三个测试在 route/correction 两边各写一份（text_call 抽出后行为已同源） | 抽成共享 helper（构造 fake provider/断言函数），或 parametrize 两个入口；保留各自 schema 特异的用例 |
| T-03 | 8 对同文件近重复（相似度 0.88–0.93），如 `test_beam_hooks.py:124/138`、`test_dots.py:305/322`、`test_ties.py:133/145`、`test_integrate.py:200/303`、`test_skeleton.py:340/369` | 多数是"正例/反例"共享同一段构造，断言不同——不是重复覆盖，是重复样板 | 把构造部分提成 helper；正反例用 `pytest.mark.parametrize` 两行数据表达，失败定位仍清楚 |
| T-04 | `tests/score/test_geometry_jobs.py:60`、`test_layers.py:163` 等 10 个测试 | 同一测试内出现相同断言表达式（如 `assert instances[0].max_workers == 4` 前后各一次、`assert problems` 两次） | 多为"状态前/后对照"，需人工确认；若是重复校验可删一条，若是刻意可加注释说明 |
| T-05 | `tests/measure/test_measure_numbers.py:44,57` | 测试体内残留 `print()`（调试输出） | 删除；需要排障信息用 `assert ..., 上下文` 或 pytest `-s` 日志 |

### 1.2 测试坏味道（对照 [testsmells.org 目录](https://testsmells.org/pages/testsmells.html)）

| 坏味道 | 本仓证据 | 判断/建议 |
|---|---|---|
| **Assertion Roulette** | 3129 条 `assert` 里仅 **177 条（5.7%）**带消息；**705 个测试**有 ≥2 条断言且全无消息；断言最多的是 `test_accidental_constants_are_locked`（38 条）、`test_full_run_writes_gp5_and_valid_events`（21 条） | pytest 断言重写会打印操作数，影响小于 Java；仍建议：e2e/多断言测试加一句 `assert cond, "阶段/输入上下文"`，或拆成多个测试 |
| **Conditional Test Logic** | **131 个测试**含 `if/for/while`（非 corpus 就有 108 个），如 `test_crop_plan.py:79`、`test_config.py:118`、`eval/test_score.py:46` | 循环遍历固定样本可保留；**带分支改变断言的**应拆成 paramtrize（当前仅 56 处 parametrize / 1128 测试，比例偏低） |
| **Duplicate Assert** | 10 个测试（见 T-04） | 逐条确认后去重或注释 |
| **Eager Test** | 多断言大测试（38/21/18 条断言）+ `test_cli.py` 1317 行 | 断言数 top 的 e2e 测试按阶段拆（locate/read/verify 各一个断言组） |
| **Sleepy Test** | 4 处 `time.sleep`：`measure/test_structure.py:94`、`score/test_rhythm_second_opinion.py:418`、`test_cli.py:522,1149`（0.5s 级） | 3 次重跑均稳定（22 passed/次，1.3–2.2s），但真机负载下仍有抖动风险；用 `threading.Event`/假时钟替换"睡一会儿再放行" |
| **Unknown Test** | 1 个：`tests/eval/test_score.py:42:test_selftest_passes` 无 assert（靠 `selftest()` 内部抛错） | 可接受（selftest 的契约就是"不抛即通过"），但建议加注释说明或断言返回值为 None |
| **Mystery Guest / Resource Optimism** | 26 个测试文件读固定路径（`out/` 产物、fixtures）；已有 9 处 `skipif` + 21 处 `pytest.skip` 守卫，corpus 四曲缺产物已改 skip；唯一未守卫的读取是**测试读自己的源码**（`test_class5_align.py:97`） | 基本可控；新增"读 out/ 的操作"继续沿用 skip 守卫 |
| **Magic Number Test** | 测试里大量写死规格数字（1.6 MP、0.0150 元、0.35 格…） | **不是坏味道**：AGENTS 明文要求"测试直接写死规格里的数字"；这条与 LLM 生成测试的 Magic Number 风险相反，保持 |

### 1.3 测试与实现耦合

- 测试直接 import 私有名 **14 处**：`conftest.py` 的 `_read_symbols`（为提速缓存）、
  `eval/score::_perfect`、`crop_plan::_CropContext/_render_spec_image/_specs_of`、
  `rhythm_second_opinion::_repair_video_tie_flags`、`stage_locate::_printed_chain` 等。
  其中部分是为性能/monkeypatch 缝，可保留；建议在文件头注明"为何必须碰私有名"。
- `monkeypatch.setattr` **110 处**：分布 `second_opinion` 16、`stage_skeleton` 9、
  `stage_locate` 8、`sys` 6、`geometry_jobs` 6。CV 检测器需要注入确定性输入可理解，
  但"只验证替身被调用、不验证输出"的测试要避免（本次扫到 8 个疑似，如
  `test_read.py:135`、`test_geometry_jobs.py:181`）。
- 异常 oracle 偏弱：**69 个 `pytest.raises` 中 46 个只写异常类型、不捕获变量**；
  只有约 20 个同时断言 `code/message/args`（如 `test_correction_prompt.py:251` 系列）。
  这是 [LLM 生成测试实证研究](https://arxiv.org/abs/2610.32548) 点名的"oracle strength
  不均"问题：对 `ErrorCode` 这类结构化错误，应断言 `excinfo.value.code is ErrorCode.X`
  与关键消息片段。

### 1.4 测试文件规模

`test_cli.py` 1317 行，`test_beams.py` 603、`test_integrate.py` 573、`test_read.py` 564、
`test_events.py` 513。建议按"被测模块/阶段"再拆（不影响覆盖率，只提升导航性）。

### 1.5 补充：专项复审（常量归一/假件/oracle）

| # | 位置/规模 | 事实 | 建议 |
|---|---|---|---|
| T-06（阻断） | `tests/test_events.py:395-399` | "空 data 不崩"用例的唯一断言是 `assert line is None or isinstance(line, str)`——renderer 返回任何字符串/None 都通过，等于没测内容；同文件另有 6 处 `assert isinstance(line, str)` 作首断言（84/112/138/332/362/391），紧随其后的 `in`/`startswith` 已蕴含其为 str | 删恒真断言；改成对渲染结果的具体断言（或显式断言 `is None`），6 处 `isinstance` 一并删 |
| T-07 | `tests/measure/test_prompts.py:20-59` vs `test_route_prompt.py:108-124`、`test_correction_prompt.py:82-124` | `LOADERS` 已覆盖全部 7 个 prompt 的"前缀逐字节稳定 + 版本串注入 + json 字面量 + 禁用词"；route/correction 专文件里 4 组用例是逐句复制；`correction.md` 的 `is_file()` 也被 `test_registry_covers_every_prompt_file` 的 glob 集合相等覆盖 | 专文件只保留各自专有契约（字段闭集、suffix 内容、failed-default），通用前缀/禁令归 `test_prompts.py` |
| T-08 | 常量归一后 **20 组 44 例**（同文件 15 组） | 例：`test_layers.py:147/186/195/205`（只差路径/import 串/LAY 码）、`test_code_budget.py:72/79/88`、`test_beam_hooks.py:70/94/108`、`test_dots.py:218/229`、`test_flags.py:112/124`、`test_lines.py:57/64`、`staff/test_read.py:202/214` | 每组并成一条 `pytest.mark.parametrize`（全库仅 56 处 parametrize/1128 测试，密度偏低） |
| T-09 | `tests/score/locate/tab/test_glyphs.py:162` ↔ `tests/corpus/test_staff_glyph_library.py:84` | 同一模块的 3 条常量断言逐字相同，corpus 那份还是 `slow` | 删 corpus 那份；负向 `hasattr` 断言最好换成行为断言（掩码无合成墨迹） |
| T-10 | `tests/score/locate/staff/test_accidentals.py:334-373` | 一个测试平铺 **38 条** `assert _XXX == 值`；同目录 beams/dots/flags/heads/rests/stems/lines 都用 `test_constants_are_locked_to_spec_5_2(name, value)` 参数化；`check_detector_docs.py` 只查名字、不查值，等于阈值有第三份副本 | 改参数化表，或把值锁纳入 `check_detector_docs` 的 `VALUE_SCOPES` |
| T-11 | 11 个文件写假 Reporter（`test_ai_router.py:71/90`、`test_class5_align.py:113/121`、`test_class5_stitch.py:113/121`、`test_measure_chain.py:96/104`、`test_preprocess.py:50/58`、`test_skeleton.py:215/226`、`test_reread_alarms.py:349/357`、`test_cli.py:895/1268`、`test_idempotent_rerun.py:27/35`、`test_locate_resume.py:34/42` 等）；`test_idempotent_rerun.py:57-63` 与 `test_locate_resume.py:61-67` 的 `stage_begin/stage_end` 逐字节相同 | `conftest.py` 加 `fake_reporter` fixture 与 `make_ctx(**fields)` 工厂；两套 CLI 假上下文合成一个 |
| T-12 | `tests/score/test_ai_router.py:181-183`、`tests/measure/test_prompts.py:73`、`test_geometry_jobs.py:122-123,161` | 同一条 `ops == choose_route(...).ops` 断言连写两遍；`assert "pitch" in text` 自称"只作为禁止词出现"却未断言位置；时间戳只断言 `is not None`（时序已由 `timings_ms` 覆盖） | 删重复断言 / 改成禁止句式 / 并进时序比较 |
| T-13 | `test_shapes.py:152-182`、`test_beams.py:455-561`、`test_rests.py:335-347`、`test_heads.py:466`、`test_page.py:219`、`test_crop_plan.py:255` | 测试里重写实现当 oracle（`_reference_segment_slope`/`_reference_merge_similar` 等约 200 行），且从被测模块取阈值常量回用——oracle 与 SUT 共用阈值，等价门可能"一起错" | 保留真图 golden 作等价门；`_reference_*` 加到期日或删除，避免同一改动要改两处 |
| T-14 | `tests/conftest.py:77-128` | `patch_rhythm_symbols` 与 `patch_read_system` 是两份 25 行同构上下文管理器，后者全库仅 1 个消费者 | 合成 `patch_cached(module_name, attr)` 工厂；单消费者的 session fixture 放回使用文件 |
| T-15 | `test_accidentals.py:331`、`test_crop_plan.py:70`、`test_packaging.py:21` | 行为测试夹带私有常量断言/`callable(cli.main)` 这类 import 副产品 | 常量断言集中到参数化 constants 测试，行为测试只断言行为 |

## 2. 源码冗余语法结构与非地道写法

| # | 位置 | 事实 | 建议 |
|---|---|---|---|
| S-01（阻断） | `cli/stage_read.py:68`、`:52-54` | measures 缓存写 `(...).write_text(result.model_dump_json(...))`，**未走临时文件+rename**；同仓 `cli/helpers.py::write_json` 已是原子写并被 8 处使用。读侧 `MeasureResult.model_validate_json(path.read_text(...))` 无 try：崩溃/中断留下半截 JSON 时，`--resume` 直接抛 pydantic 异常而不是 cache miss。违反 AGENTS 红线"所有 JSON 和 `.gp5` 都先写临时文件再改名" | 写用 `write_json`；读按 `geometry_cache._read_json` 口径处理损坏（`OSError/ValueError` → 当 miss 重读）；补一条"损坏 measures 缓存不阻断 resume"测试 |
| S-02 | `measure/correction.py:83-97` ↔ `measure/route.py:93-107` | `CorrectionError.__init__` 与 `RouteError.__init__` 仍逐行相同（13 行：code/message/attempts/usage） | 在 `measure/text_call.py` 里抽公共基类 `TextCallError`，两个子类只留 docstring |
| S-03 | `measure/read.py:115-170` ↔ `measure/rhythm_review.py:144-190` | 两个"一次裁片调用 + schema 重试 ≤2 + usage 累积 + ProviderError 早退"函数 56/47 行、逐段同构（`VisionRequest` 构造、suffix 重问、统一错误码） | 抽公共 helper（入参 prompt/schema/convert），`rhythm_review` 是实验线可直接复用；否则注释交叉引用 |
| S-04 | `measure/read.py:138,165`；`score/geometry_measures.py:100,243`；`score/locate/class5.py:96`；`score/skeleton/read.py:97`；`score/staff/rhythm.py:318`；`staff/headers.py:79`、`lines.py:90`、`tab/glyphs.py:93` | 死赋值/未用解包：`last_error` 只写不读；`height, width = image.shape` 只用 width；`onset_count = len(onsets)` 未用；`_mode()` 返回 `values, counts` 只取 values；6 元组解包 3 项未用等 | 删除死变量；统一用 `_` 前缀标明"故意不用" |
| S-05 | `measure/read.py:14` | `import json` 全文零使用（`json.loads` 在 `measure/schema.py`） | 删除 |
| S-06 | `build_suffix(task, cfg)`、`pair_systems(..., page_width)`、`_suspicion_reasons(..., blocks)`、`_fill_initial(..., cfg)`、`drop_slide_marks(..., spacing)` | 形参在函数体从未使用（AST 扫描 5 处） | 删参或改名 `_page_width` 并在 docstring 说明保留原因 |
| S-07 | `kernel/config.py:281-308` | `_coerce` 用 `if kind is _STR:` 做字符串身份比较（5 段 if/elif）。当前 `_SCHEMA` 恰好引用同一 `_STR` 对象所以能跑，但任何 `.upper()`/字面量赋值都会全部落空 | 改 `==` 或用 Enum + `{kind: coercer}` 分派；`type(v) is int` 保留（有意挡 bool） |
| S-08 | `cli/stage_read.py:201,216`、`cli/stage_skeleton.py:217`、`cli/stage_locate.py:151,253,265,285` | 类别 5 字面量散落（`== 5`），而 `stage_input.py:23` 已有 `CLASS5 = 5` | 统一引用 `CLASS5`（或上提 `cli/helpers.py`） |
| S-09 | `cli/geometry_cache.py:47-54` vs `measure/crop_manifest.py:18-24` | 两个"损坏当没有"读缓存口径不一致：前者只 catch `json.JSONDecodeError`，`exists()` 后 `read_text` 遇 `OSError` 会抛；后者 catch `(OSError, JSONDecodeError)` | 统一 catch `(OSError, json.JSONDecodeError)` |
| S-10 | `score/locate/skeleton.py:68,161` + `skeleton_printed.py` 全文件 | `_this = sys.modules[__name__]` 把 facade 模块当 `const` 参数传入，实现里 `const.TEXT_*` 对 IDE/静态分析不可见（为保 detectors 锚点与防回环而设计） | 抽 `skeleton_const.py` 放常量，facade 继续 re-export（锚点不破），实现模块直接 import 常量模块，删掉整排 `const` 形参 |
| S-11 | 6 处 `(system.y1 - system.y0) / 4.0`：`cli/stage_skeleton.py:180`、`measure/crop_plan.py:105`、`measure/structure.py:79`、`score/rhythm_second_opinion.py:244`、`score/skeleton_cv.py:57,169`；另有 `staffLines` 变体 | "格距 = 谱线上下缘 / 4"无公共入口；`score/staff/grid.py::infer_deg` 已封装同一算法但只有 staff 两个模块用 | 抽 `staff_deg(system)` 公共函数（放 kernel/ 或 locate 可直接 import 的模块，避免 locate→staff 反向依赖） |
| S-12 | 4 处 `del` 参数（`assemble.py:122`、`beam_detect.py:62`、`flags.py:364`、`rhythm_review.py:188`） | 为保住统一签名/monkeypatch 缝，运行时 `del` 消未用告警 | 保留签名但改名 `_system`/在 docstring 标注"只收不发"；`del` 对读者是噪音 |
| S-13 | 1 处反斜杠续行、1 处分号双语句、1 处嵌套三元（`stage_skeleton.py:265-266`） | `read_t0 = time.perf_counter(); timings: dict = {}`；`"count_glyph" if ... else "model" if ... else "pending"` | 拆行/改成显式 if；反斜杠换括号 |
| S-14 | numpy 上的 `len(x) == 0` 7 处（`flags.py:86,174,231,262`、`head_scan.py:113,178`、`beam_geometry.py:209`）；`range(len())` 8 处；`list()/dict()/set()` 21 处 | 非地道但无 bug：numpy 建议 `x.size == 0`；`for index in range(len(peaks))` 后接 `peaks[index]` 可用 `enumerate`；空容器字面量优先 | 按 touched-file 顺手改，不单独开批 |
| S-15 | 54 行 >100 字符（28 个 src 文件）；`test_cli.py` 等测试 35 行 >100 | 项目没有 line-length 门槛（PEP 8 建议 79，Google 80），最高是 `headers.py:3` 135 列、`eval/score.py:152` 124 列；`skeleton.py` 的 hex 模板表是**有意为之** | 若要立规矩：`pyproject.toml` 加 ruff/black（dev-only，按 AGENTS 登记依赖），先只对新文件生效 |
| S-16 | 14 处函数内 lazy import（`cli/bridges.py` 6、`cli/reread.py`、`control.py`、`eval/score.py` 等），其中 5 处无注释 | PEP 8/Google 都要求 import 在顶部；项目为 CLI 启动性能/避免 HTTP 栈与循环 import 刻意延迟 | 保留设计，但给无注释的几处补一句"避免启动链 import/循环依赖"，否则后来者会搬回顶部 |

**有意为之、不应"修"的项**（避免误伤）：`except Exception` + `# noqa: BLE001 - 原因`（18 处，
全部带解释，属 AGENTS 允许的增强层韧性）；`events/emitter.py:131` 的 `open()` 不用 `with`
（`Sink` 自己 owns/close 并有 `__enter__`）；3 处 `is True/is False`（区分 `None`/`False`
的三态判断）；facade 的"未用 import"（re-export）；`providers/.../client.py` 的
`global _STUB_READS`（stub 测试钩子，有注释）；`geometry_jobs` 的进程池单例 `global`
（有 atexit/reset 设计与注释）；Magic Number 类测试（AGENTS 要求写死规格数字）。

## 3. Python 规范对照（PEP 8、Google Style、pytest）

| 规范来源 | 要求 | 本仓状态 |
|---|---|---|
| [PEP 8](https://peps.python.org/pep-0008/) | 行长 79、导入在顶部、避免 `is` 与字面量比较、避免复合语句 | 行长未采纳（54 行 >100）；lazy import 刻意（S-16）；`is False` 仅三态 1 处；复合语句 1 处（S-13）。命名/缩进/空行/import 分组抽查无违规 |
| [Google Python Style Guide](https://google.github.io/styleguide/pyguide.html) | 避免可变全局状态、异常捕获要窄/有理由、默认参数不可变、类型注解、docstring | 全局状态 4 处均有注释与生命周期（进程池/ stub）；异常宽但 18 处 `# noqa` 全带理由；可变默认参数 0；877 函数 **80.2%** 参数+返回值全注解；33 个公开函数缺 docstring（多为 `stage_*` 薄入口） |
| [pytest 文档](https://docs.pytest.org/en/stable/explanation/goodpractices.html) | src layout、`--import-mode`、strict mode、`flake8-pytest-style`、fixture 组织 | 已用 `src/` layout + `pythonpath=["src"]`；**未开 strict mode**（`--strict-markers/--strict-config`），未配 `flake8-pytest-style`；fixture session 缓存设计良好（`nd_cases` 31 次复用）；测试文件按层组织清晰 |
| [测试坏味道目录](https://testsmells.org/pages/testsmells.html) | Assertion Roulette / Conditional / Duplicate Assert / Eager / Sleepy / Mystery Guest 等 | 见 §1.2：前四类存在，Sleepy 4 处，Mystery Guest 有 skip 守卫；Empty/Default/Redundant Assertion/Resource Optimism 基本没有 |

## 4. AI 写这类项目/测试的常见错误 → 本仓对照

研究结论（[LLM 单元测试坏味道 TOSEM 2026](https://arxiv.org/abs/2410.10628)、
[LLM 测试盲区 2026](https://arxiv.org/abs/2610.32548)、
[LLM 生成代码错误研究 ISSRE 2026](https://arxiv.org/abs/2608.00661)）归纳为六类，
本仓对照如下（本仓主体是人/AI 混合开发，按"最容易犯"排序）：

| AI 常见错误 | 研究依据 | 本仓现状 |
|---|---|---|
| 只测 happy path，空/负/边界值覆盖低 | 空/负/空串参数覆盖仅 34.8%/23.8%/38.8%，布尔值 >93%（arXiv:2610.32548） | 有 164 个名字含 empty/invalid/reject/... 的边界测试，且 schema/config 校验完整；但 e2e 与几何测试仍以正向为主 |
| 异常只断言"抛了"不查 code/message（oracle 弱） | 对象返回值/异常的 oracle 明显弱于标量（同上）；错误断言占失败 15.6% | **69 个 raises、46 个只写异常类型**；建议对 `ErrorCode` 补 `code is ...` |
| Assertion Roulette（多断言无消息）与 Eager Test | LLM 生成测试高频坏味道（arXiv:2410.10628） | 705 个多断言无消息测试（§1.2）；pytest 断言重写缓解，但大测试仍难定位 |
| 复制粘贴样板 / 测试坏味道随规模扩散 | 同上：prompt/上下文越大坏味道越多 | 测试 helper 复制约 538 行（T-01）；源码调用骨架 2 处同构（S-02/S-03） |
| 省略输入校验/静默吞错/资源与原子性遗漏 | "often omits basic input validation…"（arXiv:2608.00661） | 校验与错误码体系完整；但 measures 缓存**非原子写**（S-01）正是典型的"可靠性遗漏" |
| 测试依赖真实时间/外部资源（flaky） | Sleepy/Mystery Guest 坏味道 | 4 处 `time.sleep`（3 次重跑稳定）、corpus 依赖 `out/` 但有 skip 守卫；建议去 sleep |

## 5. 修复优先级

1. **P0（红线，建议立刻修）**：S-01 measures 缓存原子写 + 损坏容忍（含 `--resume` 回归测试）。
2. **P1（测试可维护性）**：T-06 删恒真断言与 6 处多余 `isinstance`；T-07 把 prompt 通用用例
   归并到 `test_prompts.py`；T-08 把 20 组 44 例并成 parametrize；T-09 删 corpus 重复常量锁；
   T-11/T-14 上提假 Reporter/假 Ctx 与 patch 工厂（约 −400 行）；T-01 上提 `_page/_system`
   等工厂（约 −350 行）；T-05 删 2 处 debug `print`；4 处 sleep 改 Event/假时钟；46 个裸
   `raises` 中凡是 `ErrorCode` 的补 `code` 断言；T-04 的 10 处重复断言逐条确认；T-13 的
   `_reference_*` oracle 加到期日或删除。
3. **P2（源码整洁）**：S-02/S-03 抽公共错误基类与调用骨架；S-04/S-05/S-06 清死变量/未用
   import/参数；S-07/S-08/S-09 口径统一；S-11 deg 公共函数；S-13 样例行；S-15 可选的
   ruff/black 配置（dev-only，需按 AGENTS 登记）；给 33 个公开函数补 docstring。
4. **不建议动**：§2 末尾"有意为之"清单；Magic Number 测试；facade re-export；宽 except 隔离点。

## 6. 修复批次（2026-11-10 第 4 批，已批准开工）

**范围**：P0 全部 + P1 全部 + P2 的低风险项（明确不做的见下）。

| 批次 | 负责人 | 内容 | 验收 |
|---|---|---|---|
| P0 | Lead | `cli/stage_read.py` measures 缓存改 `write_json` 原子写；读侧损坏/OSError 当 cache miss；新增 `tests/test_measures_cache.py`（损坏缓存 + `--resume` 不崩且重算） | 定向测试 + 全量 `pytest -q` 绿 |
| P1-a | tests-locate-fixtures | `tests/conftest.py` 增 `fake_reporter`/`make_ctx`/`patch_cached`；`tests/fixtures/` 增 `ir.py`、`tab.py`，`pages.py` 增 `staff_page/staff_system`；在 `tests/score/locate/**`、`tests/score/staff/**`、`tests/test_cli.py`、`tests/test_idempotent_rerun.py`、`tests/test_locate_resume.py` 与 11 份假 Reporter 文件里替换复制件；顺带做这些文件的 T-08 参数化、T-04/T-12/T-13 处理 | 相关测试全绿；重复 helper 明显下降；行为断言不删只合并 |
| P1-b | tests-rest-cleanup | `test_events.py` 删恒真断言（T-06）；prompt 专文件去重（T-07）；corpus 重复常量锁删除（T-09）；`test_measures_numbers` 删 print（T-05）；`test_ai_router`/`test_prompts`/`test_geometry_jobs` 小项（T-12）；`test_structure.py`/`test_rhythm_second_opinion.py` 的 sleep 改 Event；域错误 `pytest.raises` 补 `code` 断言；其余文件的 T-08 参数化 | 相关测试全绿；用例数合理变化（合并类减少，断言增强类不变） |
| P2 | src-cleanup | S-02 公共 `TextCallError` 基类；S-04 死赋值；S-05 未用 import；S-07 `_coerce` 身份比较；S-08 类别字面量收口（`stage_read.py` 由 Lead 同批处理）；S-09 缓存读 `OSError` 口径；S-13 分号/三元/反斜杠；顺带 S-14 触及文件的 numpy `len()`/`range(len)` | `code_health` 0、`test_layers` 绿、相关测试绿 |
| 文档 | Lead | 本报告 §7 与 §5 进度、`docs/current-state.md` 更新日志；最终提交拆分 | 文档与代码一致 |

**本批不做（记录理由，避免误伤）**：S-03（read/rhythm_review 调用骨架合并，触及主读链且 rhythm_review 是实验线，另批评估）；S-06（未用参数删除，会改公开签名与测试调用点，需要与测试批次同批做，放第 5 批）；S-10（skeleton `const` 模块传参，需抽常量模块并同步 detectors 锚点）；S-11（跨层 `staff_deg` 公共函数，涉及 kernel 纯数据边界，先设计再动）；S-15（ruff/black 依赖；AGENTS 要求先登记依赖与规范）；T-13 的 `_reference_*` oracle（保留作等价门，先加"到期日/替换计划"注释，不删）。

**状态：已完成（2026-11-10）**。执行结果（每项都是实跑）：

- **P0**：`cli/stage_read.py` measures 缓存改 `write_json`（temp+replace），读侧 `(OSError, ValueError)` 当 miss；
  新增 `tests/test_measures_cache.py` 2 例（损坏缓存 `--resume` 不崩且写回合法 JSON；写入必须走原子 helper）。
- **P1-a**：新增 `tests/fixtures/{fakes,ir,tab}.py`、`pages.staff_page/staff_system`；`conftest.py` 增
  `fake_reporter`/`make_ctx`/`patch_cached`；9 个文件假 Reporter/假 Ctx 与 locate/staff/tab 15+ 文件的
  `_page/_system/_block/_note` 换共享工厂（约 −252 行）；T-08 合并样板（用例数 895→895，断言不减）；
  T-13 的 7 个 `_reference_*` 保留并加"临时 oracle/到期替换"docstring。定向 894 passed / 1 skipped（原 skip）。
- **P1-b**：`test_events.py` 恒真断言改 5 例 parametrize + 删 6 处多余 `isinstance`；route/correction prompt
  各删 3 个与 `test_prompts.py` 重复的通用用例；删 corpus 重复常量锁；删 2 处测试内 `print`；
  `test_prompts` 的 pitch 断言改"只作禁止词"；4 处 `time.sleep` 改 Barrier/Event（同组 3 连跑 22 passed，
  1.3–2.2s→0.5–0.6s）；域错误 raises 补 `code`（providers/writers 各 1 处）；5 组样板合并 parametrize，
  净 −3 例（675→672）。
- **P2**：新增 `measure/text_call.py::TextCallError` 基类（CorrectionError/RouteError 各删 13 行重复构造）；
  清死赋值/未用解包约 10 处（read/rhythm_review 的 `last_error`、geometry_measures、class5、skeleton/read、
  staff/rhythm、headers、lines、accidental_shapes、glyphs）；删未用 `import json`；`_coerce` 的 `is`→`==`；
  cli 类别 5 收口 `CLASS5`（stage_locate 4 处 + stage_skeleton 2 处）；`geometry_cache` 读 catch
  `(OSError, JSONDecodeError)`；`stage_skeleton` 嵌套三元/反斜杠/分号处理；numpy `.size`/`enumerate`
  若干。定向 866 passed / 1 skipped（与改前基线一致）。
- **门禁**：全量 `pytest -q` → **1534 passed, 35 skipped**（2:43；改前 1535/35、3:26）；`code_health` 0 违规；
  `check_detector_docs` 一致；`git diff --check` 干净；import 环仍为 3 个既有延迟环（未新增）。
- **留档未做**：T-02（跨文件 prompt/retry 用例共享套件）、T-04 其余成对断言（状态前后对照，已注释保留）、
  T-13 参考 oracle 替换（已标到期）、`tests/score/test_preprocess.py` 的手写 `_Reporter`（唯一残留）、
  T-08 中 4 组"机械合并会降可读性"的组；S-03/S-06/S-10/S-11/S-15 按 §6 计划留待第 5 批。

## 7. 修复批次（2026-11-10 第 5 批，继续）

**范围**：清第 4 批留档项里安全可做的部分；不碰需要改规范/依赖/跨层的 S-10/S-11/S-15。

| 批次 | 负责人 | 内容 | 验收 |
|---|---|---|---|
| P1-c | tests-locate-fixtures | `test_cli.py` 剩余 2 处 `time.sleep` 改 Event/Barrier；`tests/score/test_preprocess.py` 的 `_Reporter` 换 `FakeReporter`；`tests/score` 根目录与 `tests/measure` 剩余 `skeleton()/beat()/note()/read()` 复制件换 `tests/fixtures/ir.py` 工厂；T-02 把 route/correction 的 cache/force/retry/provider-error 四组重复测试抽共享 helper 或 parametrize；T-08 中剩余安全组（force-bypass/provider-error）合并 | 定向测试绿；行为断言不减 |
| P2-c | measure-textcall | S-03：`measure/read.py::_read_one` 与 `measure/rhythm_review.py::_review_one` 的"构造请求 → 调 provider → usage 累加 → schema 重试/截断错误"骨架抽公共 helper（差异：返回类型/校验函数/suffix/prompt 版本），行为与错误码、usage 记账不变 | `tests/measure` 全绿；`test_layers`/`code_health` 0 |
| P2-d | Lead | S-06：删 5 个未用参数（`measure/read.py::build_suffix` 的 `cfg`、`score/locate/system.py::pair_systems` 的 `page_width`、`score/geometry_measures.py::_suspicion_reasons` 的 `blocks`、`score/skeleton/read.py::_fill_initial` 的 `cfg`、`score/locate/tab/digit_scan.py::drop_slide_marks` 的 `spacing`），同步调用方与测试 | 全量 `pytest -q` 绿；无调用方漏改 |
| 留第 6 批 | — | S-10（skeleton `const` 抽模块，需同步 detectors 锚点）、S-11（跨层 `staff_deg`，涉及 kernel 纯数据边界）、S-15（ruff/black 需登记依赖）、T-13 参考 oracle 替换 | 设计后再动 |

**状态：已完成（2026-11-10）**。执行结果（实跑）：

- **P1-c**：`test_cli.py` 剩余 2 处 `time.sleep` 改 `Barrier`/`Event`（扫描 0 处真实 sleep）；`test_preprocess.py`
  手写 `_Reporter` 换 `make_ctx`/`FakeReporter`；8 个 `tests/score` 文件 IR 构造换 `tests/fixtures/ir.py`
  （扩展 `note(**overrides)`/`Digit` 直传）；T-02 共享断言抽到 `tests/fixtures/text_call.py`
  （`RecordingProvider` + 4 个 helper），route/correction 四对重复用例改调共享 helper；
  T-08 force-bypass/provider-error 组一并共享。目标 15 文件 260 passed / 2 skipped；
  `tests/measure + tests/score` 1276 passed / 3 skipped。
- **P2-c**：新建 `measure/vision_retry.py`（100 行：`require_crop`/`load_crop_image`/
  `call_with_schema_retry`/`VisionCallOutcome`）；`read.py` 211→189、`rhythm_review.py` 218→205，
  错误码/usage 记账/重试次数/RD-04 守卫/历史差异（read 失败回累加 usage、review 失败 usage=None）
  全部原样；`pytest tests/measure ...` 207 passed，`code_health` 0。
- **P2-d**：删 5 个未用参数（`build_suffix` 的 `cfg`、`pair_systems` 的 `page_width`、
  `_suspicion_reasons` 的 `blocks`、`_fill_initial` 的 `cfg`、`drop_slide_marks` 的 `spacing`）
  并同步 src 调用方与 `test_read.py`/`test_digits.py`；read 18 passed、digit 66 passed。
- **门禁**：全量 `pytest -q` → **1534 passed, 35 skipped**（2:33；第 4 批 2:43）；
  `code_health` 0；`check_detector_docs` 一致；`git diff --check` 干净；import 环仍 3 个既有。
- **留第 6 批**：S-10（skeleton `const` 抽模块）、S-11（跨层 `staff_deg`）、S-15（ruff/black 依赖）、
  T-13 参考 oracle 替换。

## 8. 修复批次（2026-11-10 第 6 批，已批准全做）

**范围**：S-10、S-11、S-15（含 ruff 依赖）、T-08 剩余参数化、T-13 参考 oracle。

| 批次 | 负责人 | 内容 | 验收 |
|---|---|---|---|
| S-10 | locate-splits | skeleton 常量抽到 `score/locate/skeleton_const.py`，`skeleton.py` 继续 re-export；实现模块直接 import 常量模块，删除整排 `const` 形参；`detectors.md` 锚点同步到新文件 | `check_detector_docs` 一致；locate/骨架测试绿；facade 旧名仍可取 |
| S-11 | score-splits | 在 kernel 层给"五线谱带格距 = 上下缘 / 4"一个公共入口（优先 `System.deg` 派生属性或 `kernel/contracts.py::staff_deg`），替换 12+ 处散落公式（含 cli/measure/score/class5/skeleton/rhythm 与 `skeleton_cv`），`staff/grid.infer_deg` 复用同一口径 | `test_layers` 绿；相关测试绿；无行为差异 |
| T-08 | tests-rest-cleanup | 重扫"常量归一后函数体完全相同"的剩余组并合并为 parametrize（route/correction 的 force/retry、replay fixture 布局、corpus 真图门等），断言不减 | 定向测试绿；用例数合理减少 |
| T-13 | tests-rest-cleanup（同人） | 逐条审计 7 个 `_reference_*`：有真图/golden 覆盖的删除等价测试，无替代的保留并写"到期/替换计划" | 不减覆盖；报告每条处置 |
| S-15 | Lead | `pyproject.toml` dev extra 加 `ruff==0.17.4`；`[tool.ruff]` 规则 `select=["E4","E7","E9","F","I","UP","B","SIM"]`（不启 E501、不做全仓 format）；登记 `docs/spec-v3.md` §1.4 与 `AGENTS.md`；`ruff check` 修违规（facade re-export 用 per-file-ignore/`noqa: F401` 豁免），补 `tools/lint.py`/文档命令 | `ruff check` 0；全量 pytest 绿；依赖登记三处一致 |

**状态：已完成（2026-11-10）**。执行结果（实跑）：

- **S-10**：新建 [`skeleton_const.py`](src/aiaomr/score/locate/skeleton_const.py)（60 行，42 个常量 + 数字 hex 表），
  `skeleton.py` 400→129 行纯 facade（旧名全 re-export），`skeleton_printed.py` 删除全部 12 个函数的
  `const` 形参、直接 import 常量模块；`docs/detectors.md` 9 处锚点迁到 `skeleton_const.py::`。
  验证：`pytest tests/score/locate tests/score/test_skeleton_cv.py tests/corpus/test_skeleton_cv.py` →
  616 passed / 6 skipped；`check_detector_docs` 一致；gallery 5 页真图新旧实现逐位置相等（279 个位置）。
- **S-11**：kernel 层新 `staff_deg(top, bottom)` + `System.deg` 派生属性（纯计算、不进 pydantic 序列化），
  替换 16 处散落公式（cli/measure/score/class5/page/numbers_chain/rhythm/skeleton_cv/skeleton_printed/grid），
  `max(1.0, ...)`、`/4.0`、`deg<=0` 语义保留；1000 组随机值新旧逐位相等。
  验证：`pytest tests/score tests/test_layers.py tests/test_code_budget.py` → 1123 passed / 3 skipped。
- **S-15**：`pyproject.toml` dev extra 加 `ruff==0.17.4`（MIT，dev-only，不 import、不进 CLI）；
  `[tool.ruff]` target py310、line-length 100、select `E4/E7/E9/F/I/UP/B/SIM`、ignore `B905`、
  14 个 facade 模块 per-file-ignore `F401`、`extend-exclude=[out,tools,scripts]`；登记 spec §1.4 与 AGENTS；
  新增 [`tests/test_lint.py`](tests/test_lint.py)（装了 ruff 则必须 0 违规，未装 skip）。
  `ruff check src tests` → **All checks passed**；全量 pytest 绿。
- **T-08**：重扫后合并 2 组（replay fixture 布局 2→1 条 parametrize 共 15 例；corpus beam/dot 真图门 2→1 条
  parametrize），6 组经判断不合并并留下理由（force-bypass/provider-error 已由共享 helper 单点维护、
  corrupt-cache 无孪生、版本信封/专有 prompt/常量锁语义不同）；用例数不变。
- **T-13**：7 个 `_reference_*` 逐条处置：有真图/golden 覆盖的 6 个（beams 4、rests 2）连同等价测试删除
  （约 −242 行、−10 例），heads 的 `_reference_local_maxima` 保留并写明"临时 oracle/替换计划"（无真图覆盖）。
- **门禁**：全量 `pytest -q` → **1521 passed, 35 skipped**（2:39；用例 −13 来自 T-13 删除的等价测试）；
  `code_health` 0；`check_detector_docs` 一致；`git diff --check` 干净；`ruff check src tests` 0；
  import 环仍 3 个既有。
- **留档**：`tools/`/`scripts/` 的一次性脚本暂不纳入 ruff（配置里 exclude，后续可单批）；
  其它无遗留。

## 9. 修复批次（2026-11-10 第 7 批：砍测试与死代码）

**依据**（本轮先查资料再动手）：

- 多断言本身不是坏味道：Assertion Roulette 的两个成因是 **Eager Test（一个测试塞了多个用例）** 与
  **断言无消息/断言彼此相似**（[Stack Overflow: multiple assertions are fine](https://stackoverflow.blog/2022/11/03/multiple-assertions-per-test-are-fine)，
  [testsmells.org](https://testsmells.org/pages/testsmells.html)）。因此**不按“一条测试只能一条断言”硬砍**，
  砍“重复验证/隐含断言/实现细节断言/不可达输入”的断言，保留“多结果但同一行为”的断言。
- 测试套件冗余可在保持覆盖的前提下删除：搜索式测试套件削减（TSR）的核心是“测试对缺陷的区分能力”，
  等价/被更强测试覆盖的用例可去（[IET Software TSR 综述](https://digital-library.theiet.org/doi/full/10.1049/sfw2.12104)）。
- LLM 生成测试的两个典型浪费：**重复样板/过度防御**、**只测实现细节或恒真**；
  研究同时指出“空/负/边界与异常 oracle”才是弱项（[LLM 测试坏味道](https://arxiv.org/abs/2410.10628)、
  [LLM 测试盲区](https://arxiv.org/abs/2610.32548)）。所以**优先删重复/防御性/实现细节测试，
  不删边界、错误码、golden、不变量与幂等测试**。

**砍测试的判定规则**（每条删除必须能回答“删了以后谁还覆盖这个失败模式”）：

1. 删除**死代码的测试**：生产路径不调用的函数（本轮 `apply_ts_inference`/`apply_header`，仅测试调用）。
2. 删除**被更强测试完全覆盖的重复用例**：golden/真图/端到端已覆盖、且单测只验证同一结果的实现细节包装。
3. 删除**不可达/过度防御输入**的测试：只有内部调用、类型/契约保证不会传入的畸形输入；公开 API 的
   schema/错误码测试保留。
4. 合并**Eager Test**：一个测试跨多个行为时拆出/删掉重复行为；同一行为的多结果可保留多断言。
5. 删**隐含断言**：`assert x is not None` 后紧跟 `assert x.field == ...`、`isinstance` 后再用类型方法、
   同一状态重复断言、只验证“没崩”的弱断言。
6. 保留清单（**不允许删**）：`tests/test_layers.py`、`test_code_budget.py`、`test_spec_refs.py`、
   `test_detector_docs.py`、`test_lint.py`、`tests/test_measures_cache.py`、`tests/corpus/**` 的真图/golden、
   A1–A5 不变量、错误码/预算/幂等/resume/原子写、CLI 事件契约、schema 严格性、AI 权限边界。

**目标（本轮验收线）**：

| 指标 | 当前 | 目标 |
|---|---|---|
| test 函数 | 1096 | **≤ 900（−18%）** |
| 测试物理行 | 23384 | **≤ 19500（−17%）** |
| assert 总数 | 3063 | **≤ 2350（−23%）** |
| 收集用例 | 1521 | **≤ 1300** |
| 源码行 | 23193 | 死代码删除（`apply_ts_inference`/`apply_header`、`assemble(alarms)`、`geometry_strings(string_count)`） |
| 门禁 | — | 全量 pytest 绿；`ruff check src tests` 0；`code_health` 0；detectors/spec/layers 绿 |

**分工**：

| 批次 | 负责人 | 作用域 |
|---|---|---|
| 测试瘦身 A | tests-rest-cleanup | `tests/test_cli.py`、`tests/test_events.py`、`tests/kernel/`、`tests/providers/`、`tests/measure/`、`tests/eval/`、`tests/writers/`、`tests/tools/`、`tests/score/` 根目录（不含 locate/staff、test_skeleton） |
| 测试瘦身 B | tests-locate-fixtures | `tests/score/locate/`、`tests/score/staff/`、`tests/score/test_skeleton.py` |
| 死代码 + 文档 | Lead | `score/skeleton/read.py`（删未接线函数）、`score/assemble/assemble.py`、`measure/align.py`/`convert.py` 及对应测试；§9 结果与 current-state |

**结构简化原则（2026-11-10 追加，用户要求"简单 > 复杂"）**：

1. **不新增层级/抽象**：本轮不新建测试目录、不拆大文件、不引入新的 helper 模块；能原地删/合并就原地做。
2. **测试按行为组织，不按实现细节**：同主题小测试文件（<60 行、同目录、无独立夹具）合并进更大的同主题文件；
   不为了“一个文件一个被测对象”保留薄文件。目标测试文件数下降，而不是上升。
3. **源码只做“减”**：不新增 facade/中间层；已存在但总行数 <400 的拆分（如 `integrate.py`+`integrate_facts.py`、
   `tab/facts.py`+`facts_scan.py`、`cli/crops.py`+`stage_input.py`）在后续结构批评估合并；本批先删死代码
   （`apply_ts_inference`/`apply_header`、`assemble(alarms)`、`geometry_strings(string_count)`）。
4. **判断标准**：每加一层必须能回答“删掉它会多出什么具体问题”；回答不出来就合并掉。

**状态：已完成（2026-11-10）**。实际结果（真实数字）：

- **测试**：test 函数 **1096 → 903（−17.6%）**，assert **3063 → 2504（−18.2%）**，
  测试物理行 **23384 → 20727（−11.4%）**，收集用例 **1556 → 1318（−15.3%）**，测试文件 123 → 121。
  - 达标：函数/断言/收集数（“砍掉许多”）；**未达**原定“行 −17%、assert −23%”——原因是保留的
    golden/契约/错误码/幂等/不变量测试与 fixtures/helper 行仍在，且新增了工具测试；这两项留第 8 批。
  - A（非 locate）：函数 504→404（−19.8%）、行 10056→8507（−15.4%）、assert 1493→1188（−20.4%）；
  - B（locate/staff）：函数 396→291（−26.5%）、行 7479→6209（−17.0%）、assert 990→716（−27.7%）。
  - 删除依据按 §9：死代码（`apply_ts_inference`/`apply_header` 测试）、实现细节（缓存字段/并行等价/
    mock 次数）、被 replay/golden 覆盖的不变量单测、内部不可达输入、重复场景与隐含断言；同主题薄文件
    `test_head_templates.py`/`test_audit_precheck.py` 合并、`test_bench_songs.py` 删除。
  - **可回滚的争议删除**：三态 route 的 10 参数表、crop_plan 5 条内存/并行实现细节、CLI warm-read 不渲染、
    parallel-skeleton 串行等价、reporter==sink 等价值——若后续发现属 golden 级，恢复。
- **源码死代码**：删 `score/skeleton/read.py::apply_ts_inference`/`apply_header`（生产零调用）、
  `assemble(alarms)` 参数、`geometry_strings(string_count)`；src 行 23193 → 23140。
- **工具化**：新增 `tools/scores.py`（213 行，stdlib-only：`dump/audit/truth/gallery/degrade/glyphs/check`，
  `--list`/`--dry-run`，node 缺失中文报错）、`tools/samples.py`（128 行静态核对 JSON/manifest/GP 魔数/密钥）、
  `tests/tools/test_scores.py`（12 用例，不依赖 node）；真实执行 `python tools/scores.py --list` 与
  `python tools/scores.py check` 均退出 0。
- **AGENTS.md**：补“工具”节、ruff/lint、简单>复杂、测试价值与删测试规则、fixtures 优先；
  多 agent 写作用域改为“以共享任务板 `write_scopes` 为准”，删掉过期的任务 1/2/3 固定表。
- **门禁**：全量 `pytest -q` → **1285 passed, 33 skipped**（2:22）；`ruff check src tests` 0；
  `code_health` 0；`check_detector_docs` 一致；`git diff --check` 干净。
- **第 8 批候选**（若继续瘦）：`tests/test_cli.py` 仍约 1070 行、剩余 golden 重叠用例、
  `_reference_local_maxima`、`tests/tools/` 的 dev-only 覆盖；结构上可评估合并
  `integrate.py+integrate_facts.py`、`tab/facts.py+facts_scan.py`、`cli/crops.py+stage_input.py`。

## 10. 修复批次（2026-11-10 第 8 批：激进瘦身测试）

**判断**：第 7 批只砍到 −17.6% 函数/−18.2% assert，用户认为不够。本批按“**保留失败模式，不保留实现细节**”继续大幅删：
目标不是覆盖率好看，而是保留**少数高价值门**（golden/契约/错误码/幂等/不变量/分层/原子写），其余测试一律视为可删候选。

**目标（硬验收线）**：

| 指标 | 当前 | 目标 |
|---|---|---|
| test 函数 | 903 | **≤ 500（−45%）** |
| assert | 2528 | **≤ 1300（−49%）** |
| 测试物理行 | 20727 | **≤ 11500（−45%）** |
| 收集用例 | 1318 | **≤ 720（−45%）** |

**保留门（不许删）**：

1. `tests/test_layers.py`、`test_code_budget.py`、`test_spec_refs.py`、`test_detector_docs.py`、`test_lint.py`；
2. `tests/corpus/**` 全部真图/golden（本批不动）；
3. 每个关键失败模式至少 1 条：错误码路径、预算阻断、幂等/resume、原子写、`run.finished` 恰好一次、
   schema 严格性、AI 路由闭集/失败默认、A1–A5 不变量、class-5 实验的 resume/缓存；
4. 公开 API 的边界/拒绝（保留少量代表，不按参数穷举）。

**允许整文件删除（dev-only/实验线）**：

- `tests/tools/test_check_glyphs.py`、`tests/tools/test_check_rhythm_review.py`、`tests/tools/test_compare_tab.py`
  （只测 `tools/review/` 人工审核脚本，不参与产品路径）；
- `tests/score/locate/staff/test_head_templates.py`（已于第 7 批合并，如仍存在则删）；
- `tests/eval/test_score.py` 可压到 ≤2 条（eval 尚未接 CLI）。

**分工与 scope 目标**：

| 批次 | 负责人 | 作用域 | 目标 |
|---|---|---|---|
| 瘦身 A | tests-rest-cleanup | 非 locate/staff/corpus/verify 的 tests | 函数 ≤260（现 510）、行 ≤5800（现 11938）、assert ≤700（现 1498） |
| 瘦身 B | tests-locate-fixtures | `tests/score/locate/**`、`tests/score/staff/**`、`tests/score/verify/**`、`test_skeleton.py` | 函数 ≤160（现 330）、行 ≤3300（现 7087）、assert ≤380（现 837） |
| 文档/整合 | Lead | 指标复算、§10 结果、current-state、提交、全量门禁 | 全量绿 + 目标达成 |

**具体削法**：每个测试文件先列“它唯一能抓的失败模式”；能由 golden/上层 e2e/其它测试覆盖的整条删；
参数穷举/实现细节/缓存字段/mock 次数/内部不可达输入/重复会话直接删；同文件同主题合并成 1–3 条；
`test_cli.py` 压到 ≤10 条；每个 CV 检测器文件只保留“真图 golden 或 1 条合成正例 + 1 条负例”。
删掉的测试不做“注释保留”，直接删；需要追溯看 git。

**状态：已完成（2026-11-10）**。实际结果：

| 指标 | 第 7 批末 | 第 8 批末 | 变化 | 目标 |
|---|---|---|---|---|
| test 函数 | 903 | **358** | **−60.4%** | ≤500 ✓ |
| assert | 2528 | **1171** | **−53.7%** | ≤1300 ✓ |
| 测试物理行 | 20727 | **12006** | **−42.1%** | ≤11500（差 4%，新工具测试+corpus 保留） |
| 收集用例 | 1318 | **635** | **−51.8%** | ≤720 ✓ |
| 测试文件 | 121 | **117** | −4 | — |

- 瘦身 A：函数 510→194、行 11938→5489、assert 1498→699、收集 585→222；整文件删 3 个 dev-only
  审核工具测试 + 删空的 `test_preprofile.py`；`test_cli.py` 31→10、`test_events.py` 19→6、kernel 26→10、
  measure 103→44、score 根 218→80、writers 16→8、tools 12（`test_scores.py` 保留）。
- 瘦身 B：函数 330→77、行 7087→3180、assert 837→254、收集 673→312；每个 CV 检测器只留
  “真图 golden / 1 正例 + 1 负例 / 常量锁表”，保留门（beams 5 裁片、rests 31 窗格、flags GP8、dots 裁片、
  ND pitch 51 音、class5 真帧、`_reference_local_maxima` 等价门）逐一在位。
- 保留门自检：错误码/退出码、预算量化+双账本、幂等/resume、IR 原子写、`run.finished` 恰好一次、
  schema 严格、AI 边界、A1–A5/A7/A9/A8；`test_layers/code_budget/spec_refs/detector_docs/lint/measures_cache` 未动；
  `tests/corpus/**` 未动。
- **代价与风险（明确接受）**：覆盖率显著下降，很多实现细节/参数边界不再有独立单测，靠真图 e2e/golden 兜底；
  争议删除（class5 真图 4→1、CLI human 渲染、geometry 物化、预算超限 e2e 原本就缺）可按需从 git 恢复。
- **门禁**：全量 `pytest -q` → **604 passed, 31 skipped**（2:24）；`ruff` 0；`code_health` 0；
  `check_detector_docs` 一致；`scores.py check` 0。
- **下一批（结构调整，非测试）**：合并 `integrate.py+integrate_facts.py`、`tab/facts.py+facts_scan.py`、
  `cli/crops.py+stage_input.py`（总行数 <400，可减 3 个模块）；清 `-v/--quiet`/caps 未消费字段/剩余 `del` 参数。

## 11. 修复批次（2026-11-10 第 9 批：结构简化 / 去死参数）

**原则**：用户要求“项目结构简单 > 复杂、代码量能少就少”。本批只做**合并与删除**，不新增抽象：

1. `score/integrate.py` 收回 `integrate_facts.py`（两文件合计 <400 行）；`integrate_apply.py` 保留。
2. `score/tab/facts.py` 收回 `facts_scan.py`（合计 <400 行）；`facts_cache.py` 保留，只改 import。
3. `cli/crops.py` 的 `header_crop` 并入 `cli/stage_input.py`，删 `crops.py`。
4. 删两处 `del system` 形参（`locate/staff/beam_detect.py`、`flags.py`）及调用点/测试引用。
5. 同步 spec §1.5 目录树、`docs/current-state.md` 结构行、facade import/测试 mock 目标；保留 `__all__`/旧导入名。

**验收**：合并后文件均 <400 行；全量 `pytest -q` 绿；`ruff check src tests` 0；`code_health` 0；
`check_detector_docs` 一致；无新增 import 环；`git diff` 只减不增（除必要 import 调整）。

**不做（2026-11-10 决定，避免误删设计契约）**：

- **caps 6 个未消费字段不删**：`ProviderCapabilities.supports_vision`/`image_token_rule`/`max_side_px`/
  `supported_formats`/`supports_detail_param`/`peak_hours` 是 spec §2.3.2 的能力声明契约（“新增 provider
  必须填满”），分别对应准入检查、成本预估、裁片尺寸、编码选择、裁片策略、峰谷价；当前实现走了简化路径
  （client 只消费 `supports_json_mode`/`max_images_per_request`/`max_image_bytes`/`model`/pricing/retry/
  `supports_thinking_toggle`），但它们不是“死代码”。删字段 = 改 spec + 打破 provider 接口契约；正确做法是
  后续按规格接线（会增代码）或先改规格，不能在本批“减代码”里顺手删。
- **两处 `del system` 不删**：`locate/staff/beam_detect.py::candidate_mask` 与 `flags.py::find_flags` 的
  `system` 是为统一检测器入口签名/调用点保留的兼容缝，函数体确实不用（注释已说明谱线行/窗口由别的输入
  决定）；删它只省 4 行但要改调用点与测试，收益不值。若未来要整洁，可改名 `_system` 并删 `del`（保留位置）。
- `-v/--quiet` 是 spec §7.1 要求的 stderr 级别参数，当前只解析未消费；删它会违反规格，留“按规格接入”任务。

**状态：已完成（2026-11-10）**。执行结果：

- `score/integrate_facts.py`（118 行）并入 `score/integrate.py`（29→138 行）；`integrate_apply.py` 只改注释；
  17 个旧名经 `integrate.py` 仍可取，AST 逐定义等价，`git grep integrate_facts -- '*.py'` 无残留。
- `score/tab/facts_scan.py`（201 行）并入 `score/tab/facts.py`（33→230 行）；`facts_cache.py` 223→221 行，
  改延迟 import 避免 re-export 循环；`test_facts_memo.py` 只改 1 行 import；`facts.read_tab_facts` 同一函数。
- `cli/crops.py`（40 行）的 `header_crop` 并入 `cli/stage_input.py`（231→265 行），`stage_skeleton` 改 import，
  删 `crops.py`；无循环 import、无残留引用。
- 结果：减 **3 个模块**；`integrate`/`facts`/`stage_input` 均 <400 行；`pytest` 全绿、ruff 0、code_health 0、
  detectors 一致、无新增 import 环。
- **未做（决定保留）**：caps 6 个未消费字段（spec §2.3.2 契约）、2 处 `del system`（统一检测器签名兼容缝）、
  `-v/--quiet`（spec §7.1 要求，当前未消费）；理由见本节前面。

**状态**：完成（2026-11-10）。

## 12. 复现方式

- 测试统计/近重复/坏味道：本轮用一次性 AST 脚本扫描（脚本不入库，`out/_review/` 已忽略）。
- 源码反模式：`grep`/AST 复扫命令见上表；机械门槛用 `tools/code_health.py` 与
  `tests/test_layers.py`、`tests/test_code_budget.py`。
- 研究资料：PEP 8 / Google Style / pytest 文档 / testsmells.org / 三篇 arXiv 论文（链接见正文）。
