# 审计 01：运行时底座（kernel / events / CLI 编排 / eval）

- 审计对象：`archive/aiaomr-python-v0/`，git HEAD `2d9dfb0`（2026-11-12，归档提交）。
- 审阅范围（只读）：`src/aiaomr/{kernel,events,cli,eval}/**`；7 个指定测试文件；`configs/*.toml`；`docs/spec-v3.md` §3.1/§5/§7/§8/§10/§13；`docs/current-state.md` §4/§8/§10/§11；`tools/code_health.py`。
- 方法：全部结论来自本次实读；数字用 PowerShell/Python AST 现数，未跑全量 pytest（专项门禁只跑了 `tools/code_health.py`）。文中路径均相对 `archive/aiaomr-python-v0/`；`file:line` 指该文件的物理行。
- 行数口径：物理行 = 含空行；非空行另行标注。任务背景里的"约 2.6 万行 src"对应**非空行 25,934**，物理行是 **29,940**（176 个 py 文件）。

---

## 1. 模块清单与体量

| 目录 | 文件数 | 物理行 | 职责（代码自述） |
|---|---:|---:|---|
| `src/aiaomr/kernel/` | 5 | 871 | IR/契约/错误码/配置；只依赖标准库、pydantic 与 3.10 读 TOML 的 `tomli`（spec LAY-01 例外） |
| `src/aiaomr/events/` | 4 | 567 | 事件对象、NDJSON 写出、human 渲染；无业务判断 |
| `src/aiaomr/cli/` | 20 | 3,295 | 参数解析 + 阶段编排 + 缓存/预算/交付辅助 |
| `src/aiaomr/eval/` | 2 | 212 | 打分器（4 指标）与尺子自测，未接 CLI |
| 合计（另 `aiaomr/__init__.py` 7 + `__main__.py` 16） | 33 | 4,968 | |

按层看全仓：`providers/` 6 文件 508 行、`measure/` 16/2,349、`score/` 115/21,666、`writers/` 6/449，加上本范围的 4,968 行 = 29,940 行 / 176 文件。**score/ 占 72.4%**，运行时底座只占 16.6%——"底座薄、业务厚"是旧版真实形状。

最重要的 10 个类型/函数（后文反复引用）：

1. `IR`（`src/aiaomr/kernel/ir.py:224`）：L3→L4 唯一交付契约；`SCHEMA_VERSION="3.0"`（:33）、`to_json` 原子写（:263）。
2. `Config` / `load_config`（`src/aiaomr/kernel/config.py:92` / `:153`）：三层合并 + 12 行参数登记表 `_SCHEMA`（:112）。
3. `ErrorCode` / `ERROR_SEVERITY` / `ERROR_EXIT_CODE`（`src/aiaomr/kernel/errors.py:12` / `:33` / `:48`）。
4. `Event` / `Emitter`（`src/aiaomr/events/model.py:57` / `src/aiaomr/events/emitter.py:16`）：NDJSON 一行一条，`_seq` 自增、写后 flush。
5. `HumanRenderer`（`src/aiaomr/events/render.py:128`）：12 个事件名 → 一行摘要。
6. `RunContext`（`src/aiaomr/cli/context.py:19`）：一次运行的**全部**可变状态，38 个字段。
7. `Reporter`（`src/aiaomr/cli/reporter.py:10`）：stdout + `events.ndjson` 双写；同时是动态属性的宿主。
8. `run_command` / `_run_stages`（`src/aiaomr/cli/run.py:124` / `:57`）：唯一的阶段顺序与收尾逻辑。
9. `CostGuard.charge`（`src/aiaomr/cli/budget.py:75`）：单次/累计两道预算闸 + 谷价/峰价双账本。
10. `block()`（`src/aiaomr/cli/control.py:44`）：阻断出口，发 `block` + `run.finished` 并返回退出码。

---

## 2. 运行时数据流：CLI 参数 → RunContext → 10 个 stage

### 2.1 参数与上下文

`build_parser()` 定义 13 个 `add_argument`（`src/aiaomr/cli/run.py:189-207`）：`--input/--class/--song/--out/--provider/--api-key/--format/--until/--strict/--resume/--force/-v/--quiet`。`_new_context`（:39-54）依次：`song = --song or Path(input).stem` → `out_dir = --out or out/<song>` → `load_config_for(args)` → `Reporter(out_dir, fmt)` → 把 `review_threshold`、`guard`、`cost_measures`、`started` 挂到 Reporter → 建 `RunContext`。注意 `--api-key` 在帮助里写"仅测试用"，但 parser 不做"仅 stub 允许"的检查。

`RunContext` 38 个字段里 **25 个弱类型**（`Any` / `list[Any]` / `None`），只有 `song/out_dir/sha/pages/gp5_path/stopped/audit_failed/route_source/stage_ms` 等少数是具体类型（`src/aiaomr/cli/context.py:22-61`）。它同时承担四种职责：CLI 参数、配置、阶段间产物传递、计时器。

### 2.2 stage 顺序与状态传递方式

顺序硬编码在 `_run_stages`（`src/aiaomr/cli/run.py:57-89`）：

```
input → class5_align → class5_stitch → preprocess → locate → route → skeleton
      → read → verify → assemble → write → audit
```

其中 class5_align/stitch 只对 `--class 5` 生效，其余 class 直接 no-op（`src/aiaomr/cli/stage_input.py:111-142`、`:215-252`）。数据传递**只通过 `ctx` 字段**，没有任何 stage 返回值或显式接口：`stage_input` 写 `pages/sha`（`stage_locate.py:195,201`）→ `stage_locate` 写 `pageset/images/profile/printed_chain/numbering_grid`（:281-288）→ `stage_skeleton` 写 `skeleton`（:310）→ `stage_read` 写 `tasks/crop_images/results/reads/tab_facts/geometry_read/read_mode`（`stage_read.py:321-378`）→ `stage_verify` 写 `alarms`（`stage_verify.py:183`）→ `stage_assemble` 写 `ir`（`stage_output.py:39`）→ `stage_write` 写 `gp5_path`（:61）→ `stage_audit` 重写 `ir.build`（:98）。

`--until` 的截停语义**分裂在两处**：`run.py` 里处理 `preprocess/route/verify`（:66-83），各 stage 内部又各自处理 `input/locate/skeleton/read/assemble/write`（`stage_locate.py:219`、`stage_skeleton.py:311`、`stage_read.py:200`、`stage_output.py:40,62`）。读 `run.py` 无法知道某个 stage 会不会自己置 `ctx.stopped`，这是编排层的隐式契约。

### 2.3 动态挂属性清单（旧版最脏的接缝）

| 位置 | 属性 | 写入方 | 读取方（getattr 兜底） |
|---|---|---|---|
| `ctx` 未声明 | `read_evidence` / `parse_summary` / `parse_abstains` | `stage_read.py:206-219` | `stage_verify.py:72,83,88` |
| `Reporter` | `review_threshold` | `run.py:49` | `control.py:99` |
| `Reporter` | `guard` | `run.py:134` | `control.py:68` |
| `Reporter` | `cost_measures`（lambda 闭包 ctx） | `run.py:135` | `control.py:66-67` |
| `Reporter` | `started` | `run.py:138` | `control.py:72-73` |

`RunContext` 的 38 个字段里不含前三个，所以拼错名字不报错、只静默读到默认值；`test_run_context.py` 只锁了 10 个曾登记过的字段（`tests/test_run_context.py:26-34`）。Reporter 之所以被塞 4 个属性，是因为 `block()` 拿不到 `ctx`（`control.py:44-68`），只能反向从 Reporter 取——**控制流依赖被藏进了对象属性**。

---

## 3. 契约

### 3.1 IR v3：schema、校验、原子写

`kernel/ir.py` 是唯一 schema 来源（`extra="forbid"`、`populate_by_name=True`，:36-39）。spec §3.1 的 7 条不变量里，**只有 3 条由模型机械保证**：

| 不变量（spec §3.1:656-662） | 代码是否强制 | 证据 |
|---|---|---|
| `len(tuning)==stringCount` | ✅ | `ir.py:207-213` |
| `tuning` 严格递增 | ✅ | `ir.py:200-205` |
| `timeSignatures/keySignatures/tempos.measure` 严格递增 | ✅ | `ir.py:215-221` |
| `measureCount == len(measures)` | ✅（读入校验/写出计算） | `ir.py:235-252`、`:254-261` |
| `measures[].index` 从 1 连续 | ❌（只有 `ge=1`） | `ir.py:119` |
| 非 rest 小节时值之和 == 生效拍号 | ❌（移到 L3 验算） | `src/aiaomr/score/verify/invariants.py`（不在本范围） |
| `string ∈ 1..stringCount`、`fret ∈ 0..fretCount` | ❌（`Note.string/fret` 无界） | `ir.py:96-107` |

另有两处契约漏洞：`Meta.schemaVersion` 与顶层 `version` 各自独立、无一致性校验（`ir.py:42-47`、`:225`）；`IR.to_json` 先 `.tmp`+`fsync`+`os.replace`（:263-277），而全仓其他 JSON 走 `cli/helpers.py:44-48` 的 `write_text + replace`（**无 fsync**），`.gp5` 走 `writers/gp5/writer.py:249-258`（有 `.tmp`+`os.replace`+失败清理、无 fsync）。也就是说"原子写"有 4 套实现（ir/to_json、helpers、preprocess PNG `cli/preprocess.py:43-47`、writer），保证强度不一致。

### 3.2 错误码与退出码

11 个错误码、3 个级别、8 个退出码登记（`src/aiaomr/kernel/errors.py:12-57`）：`E_INPUT_UNREADABLE/E_NO_SYSTEM/E_SKELETON_UNREAD`→1；`E_VLM_HTTP/E_BUILD_VALIDATE/E_BUILD_ROUNDTRIP/E_AUDIT`→2；`E_BUDGET_EXCEEDED`→3；系统级 `E_TAB_STAFF_MISSING/E_VLM_EMPTY/E_VLM_SCHEMA` 不登记退出码。运行时只用 `ERROR_EXIT_CODE`（`control.py:57`），**`ERROR_SEVERITY` 在 src 里零引用**（只在 `tests/kernel/test_contracts.py:61-85` 断言）——severity 目前是一份"文档化的死数据"，真正决定继续/阻断的是各 stage 的 try/except。由此产生 C-06：系统级码一旦被 `block()` 调用，`ERROR_EXIT_CODE.get(code, 2)` 会兜底成退出码 2。

### 3.3 事件 NDJSON 契约

`Event` 固定 7 个字段（`v/seq/ts/level/stage/event/data`，`events/model.py:56-87`；`seq` 由 `Emitter` 从 1 自增、互斥锁保护、写后 flush（`emitter.py:37-50`）；`ts` = UTC 毫秒 `…Z`（`model.py:38-43`）。`v=1`、`STAGES`（12 个名）与 `LEVELS` 只登记不校验（`model.py:13-35` 的注释明确说"不在写出时强制校验"）。`resolve_format` 的 auto=Tty?human:ndjson（`emitter.py:109-116`）；文件落点永远 NDJSON（`open_sink` :119-133）；`Reporter` 用 `TeeStream` 同写 stdout 与文件（`reporter.py:17-23`）。

契约漂移（AST 实测，方法见 §11）：spec §10.4 列出 **51** 个事件名，代码 `emit` 调用里出现 **55** 个名字，交集 36。**spec 有、代码从不发** 15 个：`adjudicate.call/done`、`alarm.raised`、`build.failed`、`build.validate`、`eval.*`（4）、`input.registered/rejected`、`locate.page/system`、`read.call.failed`、`read.dispatch`、`run.aborted`；**代码发了、spec 没列** 19 个：`class5.stitch.consensus.degraded`、`locate.cached`、`read.check.failed`、`read.class5.cut_consensus/ink`、`read.evidence/parse/relations`、`review.call.started/finished`、`skeleton.cached/failed/started`、`skeleton.multirest_conflict/rejected`、`skeleton.printed_multirest`、`skeleton.structure.page_done`、`stage.started/finished`。human 渲染器注册 12 个 handler，其中 `adjudicate.done/build.failed/build.validate` **永远不会被触发**（`events/render.py:137-150`）。`progress` 事件与 §10.5 的 ≤5 次/秒节流**完全未实现**（全 src 零命中）。

### 3.4 配置三层合并与参数

`load_config(provider, overrides)`（`kernel/config.py:153-228`）顺序：`configs/default.toml` → `configs/providers/<name>.toml`（只许 3 个扁平键，:40-46、:189-197）→ 命令行 overrides；随后做未知键报错（:208-211）、缺项报错（:213-215）、类型强校验（`_coerce` :282-309，显式挡 bool-as-int）、范围校验（`review_threshold ∈ [0,1]`，:128-130）。`repo_root()` 从模块位置向上找 `configs/default.toml`（:141-150），因此**安装后的包离开源码树就找不到配置**。

参数总量：`_SCHEMA` 12 行（`config.py:112-125`），其中 `provider.name` 由 `--provider` 注入（:200），落进 TOML 的实际是 11 个键（default.toml 8 + provider 文件 3）。`configs/thresholds.toml` 是验收阈值的"唯一来源"（`config.py:231-238`），但 eval **不读它**（`src/aiaomr/eval/score.py` 的 import 里没有 `load_thresholds`），唯一读它的是 `tests/kernel/test_config.py:113`——阈值文件目前是"测试锁死的常量表"，不是执行门禁。

---

## 4. 幂等 / 缓存 / resume

**缓存信封**统一为 `{"_cache": {version, keys...}, ...正文}`，读取时缺信封/版本不符/键不符/JSON 损坏一律当 miss（`cli/geometry_cache.py:83-98`）。版本号各自维护：pageset=2、skeleton=2、page-profile=1、printed-chain=2（`geometry_cache.py:31-38`）、class5-align=1、class5-stitch=4（`stage_input.py:31-35`）、文本调用缓存信封 `version:1`（`measure/text_call.py:92-99`）。键的口径不一致：pageset/skeleton 用 `inputSha256 + preprocessKey`，skeleton 额外加 `layoutKey`，画像/号链用 `inputSha256 + layoutKey + version`（`geometry_cache.py:58-61`），几何节奏缓存用 `inputSha256 + timeSignatures + layoutKey`（:148-162），TAB 证据缓存只有 `inputSha256 + layoutKey`（:174-187）。`layoutKey` = pageset 序列化后的 sha256 前 16 位（:41-44）。

**callId 与 spec 不符**：spec §8 说 callId = `sha256(stage‖cropSha‖promptVersion‖schemaVersion‖model)` 前 16 位；实码是 `f"{page_index+1:02d}s{system.id:02d}p{part_index:02d}"`（`src/aiaomr/measure/crop_plan.py:178`），即**版面位置号**，与图内容/prompt/model 都无关。"已付钱的调用不重复付"实际由两层实现：(a) `measure/text_call.py` 的 `<out>/<cacheDir>/<inputSha>/<version>.json` 缓存；(b) `--resume` 时 `stage_read` 读 `out/<song>/measures/<callId>.json` 复用 `MeasureResult`（`stage_read.py:77-95`，损坏当 miss，:88-90）。`calls/` 目录在真实 provider 下是**记录**（`control.py:33-41`），stub 才回放；spec §8.1"命中 calls/ 即复用、不再发请求"在非 stub 路径并不成立。

**resume 的三处隐式约定**：(1) `--resume` 只是布尔，各阶段自己解释（locate/skeleton 缓存甚至不依赖它，普通重跑也命中，`stage_locate.py:182-189`）；(2) `stage_input` 会在幂等命中时**改写** `ctx.args.resume = True`（`stage_locate.py:211-214`），等于运行时篡改 CLI 参数；(3) `--force` 是 `nargs="*"` 的裸字符串（`run.py:204`），不做 choices 校验，各阶段自行字符串匹配（`"locate"`/`"skeleton"`/`"read"`/`"verify"`/`"input"`），写错拼写就静默不生效。`--force` 的"连带下游"语义（spec §7.1.4）在代码里靠各阶段缓存键间接实现，`tests/test_idempotent_rerun.py:110-129` 只覆盖了 locate/skeleton。

---

## 5. 事件 / 日志 / 成本账本

- **stdout vs stderr**：产品代码里没有 logging 配置；`Reporter` 只写事件流（stdout/文件），`run.log` 只在 `control.block()` 写一行（`control.py:58-61`）和 KeyboardInterrupt 写一行（`run.py:174`）。spec §10.2 说 `run.log` 是"stderr 全文"，**实际没有把 stderr 落盘的机制**。
- **human 渲染**：`HumanRenderer` 按事件名分发；`skeleton.done` handler 要 `key/timeSignature/tempo/tuning/stringCount`（`events/render.py:216-233`），而发送端只给了 `title` + `timeSignature`（`stage_skeleton.py:305-308`）→ 只要没有拍号，human 模式**整行 skeleton 摘要不打印**。`verify.done` handler 读 `byRule`（render.py:245-250），发送端从不给 `byRule`（`stage_verify.py:161-166`）→ `A1×4` 一类明细永远缺失。
- **成本**：`Decimal` 四位小数（`_CNY_QUANT`，`budget.py:14-17`）；账本三字段 `cny`（谷价）、`cnyActual`（峰价，provider 不支持 peak 时回退，`budget.py:44-49`）、`cnyPer8 = cny*8/measures`（:25-30）。`CostGuard.charge`：先查单次 `call_cost > budget`（:89-95），再累加，再查累计上限 `budget * ceil(total_measures/8)`（:99-106）；`total_measures` 只在真要调用的分支里设置（`stage_read.py:233,269`；`budget_measure_count` 把多小节休止展开计入分母，`budget.py:52-59`）。
- **记账单位坑**：单次闸拿"一次调用的费用"直接比"每 8 小节预算"（`budget.py:89`）。`max_measures_per_call=1`（`configs/default.toml:19`）时，一次调用只覆盖 1 小节，却要跟 8 小节的额度比；P0 实测单次 ¥0.0025–0.0035 恰好小于 0.0150 所以没炸（`docs/current-state.md:428`），这是**靠数值巧合**而不是靠单位正确。
- **收尾字段双口径**：成功路径 `run.finished` 用 `cny/cnyPer8/cnyActual`（`run.py:154-171`），阻断路径用 `spentCny/spentCnyPer8/spentCnyActual`（`control.py:101-103`），human 渲染器只能 `data.get("spentCny", data.get("cny"))` 兼容两种（`render.py:197`）。`--until` 截停（status=stopped）时 `cost={}`（`run.py:153-158`），**完全不发成本字段**。
- **`run.finished` 结构上不保证恰好一次**：全仓 3 个发送点（`run.py:160`、`run.py:175`、`control.py:83`），没有"已发"标志；`run_command` 只 catch `Blocked` 与 `KeyboardInterrupt`（`run.py:144-147,173`）。任何未预期异常（例如 `make_provider` 抛 `ConfigError`：未知 provider、`--provider stub` 找不到回放目录，`providers/registry.py:36-41`；或 CV 层 OSError）会直接冒泡：**没有 `run.finished`、没有映射后的退出码、只有 traceback**，违反 AGENTS 红线"`run.finished` 全局恰好一次"与 spec §10.7。

---

## 6. 测试与门禁，以及 C++ 等价物

### 6.1 `tests/test_layers.py`（241 行）

用 `ast` 扫 `src/aiaomr/**/*.py` 的所有 import（含相对 import 解析，`_import_targets` :53-76）：

- LAY-01：`kernel/` 只许 `sys.stdlib_module_names` + pydantic/tomli/tomllib/自身（:34,95-107）；
- LAY-02..06：`LAYER_FORBIDDEN` 表 + `LAYER_RULE_ID`（:18-29），任何层 import `eval`/`cli` 报 LAY-06，`__main__.py` 与同层包内 import 例外（:110-118）；
- HTTP 收口：非 providers 层 import requests/urllib3/httpx/aiohttp/http.client/urllib.request 即报（:37,125-129）；
- LAY-07：仅扫 src 树，字面量表只有 `("deepseek","8192","api.deepseek")`（:42,220-231）；spec LAY-07 还点名 `1024`/`0.30`、`configs/providers/` 与 `DEFAULT_PROVIDER`，测试**没覆盖 configs 目录**。
- LAY-08 在 spec 里是"上述规则由本测试用 ast 强制"这条元规则（`docs/spec-v3.md:246`），所以代码里没有独立的 LAY-08 断言是正确的；但这也意味着所有规则靠**一份手写扫描器**，扫描器漏掉的形态（动态 import、`__import__`）无人兜底。

### 6.2 `tools/code_health.py` + `tests/test_code_budget.py`

口径：源文件 ≤400 行、单函数 ≤100 行、注释+docstring/非空行 ≤25%（非空行 <20 不查）、不许跨模块 import/访问私有名（`tools/code_health.py:26-37`）；facade 标记可豁免私有访问（:35-37）；`SKIP_DIRS` 排除 `legacy/`（:45）。本次实跑 `python tools/code_health.py`：**违规 0 条，exit 0**；但 `src/aiaomr/cli/stage_read.py` 正好 400 行、另有 3 个文件 400 行、3 个 398-399 行——**预算已顶格**，再加一行就红。`tests/test_code_budget.py` 用合成文件自检扫描器（8 个测试函数），防止"永远绿灯"。

### 6.3 其余在范围测试

`test_cli.py`（439 行）走 stub 回放端到端，断言事件 seq 连续、`run.finished` 唯一、交付字段集合、退出码 0/2/130、成本账本；`test_events.py`（148 行）锁 NDJSON 一行一条/中文不转义/UTC 毫秒/human 不抛；`test_run_context.py`（50 行）只锁 10 个字段；`test_idempotent_rerun.py`（157 行）锁"普通重跑=resume"与坏缓存；`test_locate_resume.py`（138 行）锁画像/号链缓存键。**没有测试覆盖"未预期异常时 run.finished 仍恰好一次"**，也没有事件目录（catalog）一致性测试。

### 6.4 这些门禁在 C++ 里如何等价实现（具体）

| 旧门禁 | C++ 等价做法 |
|---|---|
| LAY-01..06 import 扫描 | 每层一个 CMake target（`aiaomr_kernel/providers/measure/score/writers/events/cli`），依赖只写在 `target_link_libraries`；头文件搜索路径只暴露下一层与 kernel；再写 `tools/check_layers.py` 扫 `#include "aiaomr/<dir>/` 前缀（与 CMake 图互相印证） |
| LAY-07 厂商字面量 | 同上脚本加"除 `providers/`、`configs/providers/`、`providers/registry.*` 外不许出现厂商 token"；token 列表放进 `tools/vendor_tokens.txt`，CI 校验生成 |
| 源文件 ≤400 行 / 函数 ≤100 行 | clang-tidy `readability-function-size`（LineThreshold=100）+ 自写 `check_file_size.py`（clang AST 或纯行数）；注释比用 clang 的 comment token 统计或 `cloc --by-file --json` 后处理 |
| 私有名跨模块 | C++ 用 `namespace detail` + 符号可见性（`-fvisibility=hidden`）；门禁脚本禁止 `aiaomr::<layer>::detail` 出现在其他层 |
| IR schema | 单一 `ir.schema.json` + codegen 生成 `struct`/校验器；测试里对每份 golden 跑 schema validate + 反序列化 round-trip；编译期 `static_assert` 锁字段集合 |
| 事件契约 | 事件目录写成 `events.yaml`（name/stage/level/data schema），codegen `enum class EventName` 与 `emit(EventName, json)`；未登记名字无法编译；测试枚举目录逐个 emit 一遍并校验 JSON Schema |
| 代码预算 + 分层 + 事件目录 | 全部挂到 CI 的 `ctest` 与 pre-commit，禁止只靠人 |

---

## 7. 问题清单（按严重度）

### P0

**C-01 未预期异常会吞掉终态事件与退出码**（P0）
证据：`src/aiaomr/cli/run.py:144-147` 只 catch `Blocked`；`run.py:173` 只 catch `KeyboardInterrupt`；`run.py:128-130` 的启动期 `ConfigError` 只往 stderr 打一行、返回 2，此时连 Reporter 都还没建，**没有任何事件**；`stage_read.py:368`、`stage_skeleton.py:222` 的 `make_provider` 可抛 `ConfigError`（`providers/registry.py:36-41`）；CV/写盘异常无人接。影响：违反"`run.finished` 全局恰好一次"（AGENTS:59）与 spec §10.7；GUI 收不到终态。对策：C++ 用 `Result<T>` 全链路传播 + `RunGuard`（RAII，析构时若未发 `run.finished` 则补发 `status=failed/exitCode=2` 并记录内部错误），所有 stage 返回 `expected<StageOutcome, Failure>`，禁止异常穿透。

**C-02 运行状态是无类型的全局可变对象**（P0）
证据：`src/aiaomr/cli/context.py:19-61`（38 字段/25 弱类型）；3 个未声明字段 `read_evidence/parse_summary/parse_abstains`（`stage_read.py:206-219` vs `stage_verify.py:72,83,88`）；Reporter 被塞 4 个属性（`run.py:49,134,135,138` / `control.py:66-99`）。影响：参数拼错静默、阶段耦合不可见、无法做编译期检查。对策：C++ 用 `struct RunOptions`（CLI）、`struct RunState`（每阶段只暴露自己的输入/输出字段，用 `std::optional<T>` 表达"尚未产生"）；阻断出口改为 `Failure` 返回值，删除 `Reporter` 的动态属性宿主角色。

**C-03 事件契约是产品 API，但当前不闭合、不校验、不可回归**（P0）
证据：spec §10.4 51 名 vs 代码 55 名，15 个从不发（`adjudicate.call/done`、`alarm.raised`、`build.failed/validate`、`eval.*`、`input.registered/rejected`、`locate.page/system`、`read.call.failed`、`read.dispatch`、`run.aborted`）、19 个未登记（`stage.started/finished`、`locate.cached`、`skeleton.cached`…）；`stage` 还出现枚举外的 `rhythm_review`（`measure/rhythm_review.py:193,197` 未在 `events/model.py:17-32` 登记）；`run.started` 实际字段是 `class_` 而不是 spec 的 `class`（`run.py:141`）；`read.done.systems` 传的是页数（`stage_read.py:395`）；金额是四位小数字符串（`test_cli.py:118` 断言 `"0.0000"`）而 spec 示例是数字（`docs/spec-v3.md:1184`）。影响：GUI 只能猜字段。对策：C++ 以 `events.yaml` 为唯一目录 + codegen `enum class EventName`/`enum class Stage` + 每个事件一个 `struct Data`（`to_json` 模板特化），`emit` 只接受这三个强类型；目录与 spec 由同一份数据生成，CI diff 即失败。

### P1

**C-04 幂等键与缓存口径是隐式的、分散的**（P1）
证据：callId 是版面位置号（`measure/crop_plan.py:178`）而非 spec §8 的 sha256 组合；7 个信封版本散落在 3 个文件（`geometry_cache.py:31-38`、`stage_input.py:31-35`、`measure/text_call.py:92`）；§4 列出的缓存键有 7 类口径（pageset/skeleton/profile/chain/rhythm/tab/align+stitch/text_call）。影响：换 prompt/model 不必然让旧结果失效（callId 不变、text_call 靠 version 文件兜底，但 `measures/<callId>.json` 只看 callId）。对策：C++ 抽 `struct CacheKey {Sha256 input; Sha256 layout; Sha256 params; Version version;}` + `template<class T> CacheEnvelope<T>` 统一 read/write，版本常量集中一个 header，callId 改成 spec 的哈希并在测试里锁死。

**C-05 预算单位混用 + 分母滞后**（P1）
证据：`budget.py:89` 单次费用 vs 每 8 小节预算；`budget.py:99` 累计上限用 `total_measures`，而它只在真要发请求前才赋值（`stage_read.py:233,269`）。影响：不同曲目/裁片粒度下预算闸行为漂移，靠 P0 实测数值巧合不炸。对策：C++ 明确两种量纲类型 `CnyPer8Measures` 与 `Cny`（强类型整数微元），单次闸用"调用可覆盖小节数 × 每 8 小节单价"的换算；`total_measures` 在 `read` 开始即计算并断言 >0。

**C-06 系统级错误码会被兜底成退出码 2，severity 表不参与运行时**（P1）
证据：`control.py:57` `ERROR_EXIT_CODE.get(code, 2)`；`stage_read.py:275-277` 用 `E_VLM_SCHEMA/EMPTY` 调 `block()`；`ERROR_SEVERITY` 在 src 零引用（只有测试用）。spec §3.3/§7 明确系统级只记录不退出。影响：个别系统失败可能被升级成全曲失败；反之 catch-all 的 stage 会把异常吞成 warning，级别语义失效。对策：C++ `Failure` 类型区分 `SystemFailure`（只能记事件/进 judgements）与 `BlockingFailure`（带退出码），`block()` 只接受后者，编译期挡住误用。

**C-07 `--until` / `--force` / `resume` 语义分散且不校验**（P1）
证据：`--until` 处理分裂两处（§2.2）；`--force` 无 choices（`run.py:204`）、各阶段字符串匹配（`stage_locate.py:186,256`、`stage_skeleton.py:293`、`stage_read.py:83`、`reread.py:104`）；`stage_input` 改写 `ctx.args.resume`（`stage_locate.py:214`）。影响：用户写错 stage 名静默无效；`--until` 与 `--force` 组合行为难以推理。对策：C++ `enum class Stage` + `std::set<Stage> force`，CLI 解析即校验；pipeline 统一在 runner 里判断 `until` 与 `force`，stage 不再自审 CLI。

**C-08 `--until`/stopped 收尾事件缺成本字段，成功与失败字段名不一致**（P1）
证据：`run.py:153-158`（stopped 时 `cost={}`）；`run.py:154-171` vs `control.py:101-103` 的 `cny`/`spentCny` 双口径；human 渲染器只能二选一（`render.py:197`）。影响：GUI 在做"提前停止"时无法显示花费；字段名随路径变化。对策：C++ `RunSummary` 单一结构（`money`, `per8`, `actual`, `status`, `exit_code`, `artifacts`, `delivery`），所有收尾路径填同一个 `to_json`。

**C-09 IR 校验不足 + 原子写实现不统一**（P1）
证据：§3.1 表（4/7 不变量强制）；`Note.string/fret` 无界（`ir.py:96-107`）；`Meta.schemaVersion` 与 `version` 独立（`ir.py:42-47,225`）；4 套原子写（§3.1）。影响：坏 IR 能被写出，错误延后到 writer/审计才暴露；断电语义各处不同。对策：C++ IR 校验器覆盖全部 7 条不变量（含跨字段 `stringCount/fretCount`），`schemaVersion` 由 codegen 常量唯一；所有落盘走同一个 `atomic_write()`（fsync + rename，Windows 用 `MoveFileExW(MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)`）。

**C-10 交付置信度阈值有双真相，且靠动态属性同步**（P1）
证据：`cli/delivery.py:21-23` 硬编码 `_DEFAULT_REVIEW_THRESHOLD=0.50` 并注释"必须与 configs 一致"；真值在 `configs/default.toml:36`；阻断路径只能 `getattr(reporter,"review_threshold",None)`（`control.py:99`），拿不到就回退常量。影响：改配置忘改常量会让阻断路径 vs 成功路径给出不同 `needsReview`；无测试锁两者相等。对策：C++ 只保留 `Config.delivery.review_threshold` 一个来源，`Delivery` 计算器必须显式接收 `const DeliveryConfig&`；测试锁"配置改动即影响两条路径"。

### P2

**C-11 事件 stage 名/level 不校验，human 渲染有死分支**（P2）证据：`events/model.py:15-35` 只登记；`render.py:137-150` 的 3 个 handler 永不触发。影响：拼写错误的事件名会静默流过。对策：C++ 编译期枚举（并入 C-03）。

**C-12 配置根依赖源码树，部署模型缺失**（P2）证据：`kernel/config.py:141-150` 从 `__file__` 向上找 `configs/`。影响：打包安装后 `load_config` 直接 `ConfigError`。对策：C++ 配置查找顺序 `--config-dir` > 环境变量 > 可执行文件旁 `share/aiaomr/configs` > 源码树（仅测试）；`thresholds.toml` 同样处理。

**C-13 `eval` 是库但不是门禁，指标/thresholds 未接线**（P2）证据：`eval/score.py` 只实现 4 个指标（alignment/string_fret/pitch_exact/bars_add_up，:105-145）与 `selftest`（:193-211）；spec §9.2 列 8 个指标；`load_thresholds` 无 src 调用方；spec §10.4 的 `eval.*` 事件不存在，§11 也承认无 eval 子命令。影响：验收口径不可执行。对策：C++ 把 `eval` 做成独立可执行（`aiaomr-eval`）读 truth JSON + `thresholds.toml`，输出 §10.4 定义的事件流，并进 CI。

**C-14 门禁覆盖盲区**（P2）证据：LAY-07 不扫 configs（`test_layers.py:220-231`）；`run.finished` 唯一性只测正常/中断两条路径（`test_cli.py:112,176`）；无事件目录测试；`test_run_context` 只锁 10 个字段（`test_run_context.py:26-34`）。对策：见 §6.4 的 C++ 门禁表。

---

## 8. 旧文档与代码不一致（单列）

| # | 文档说法 | 代码事实 | 证据 |
|---|---|---|---|
| D-01 | `current-state.md:226-239` 行数表：kernel 852 / measure 2297 / cli+events+`__main__` 1945 / eval 200，注"2026-10-27 工作树" | 实测 kernel 871 / measure 2349 / cli+events+`__main__` 3885 / eval 212；cli 部分翻倍（新增 P3a/P4 模块） | 本次现数；`docs/current-state.md:226,239` |
| D-02 | `current-state.md:301` 全量 978 用例；`:439` 同文档写 1492 用例 | 文档内部矛盾；本次未跑 pytest，实际收集数未验证（120 个 test 文件 / 588 个 test 函数，参数化会放大） | `docs/current-state.md:301,439` |
| D-03 | spec §8 表：callId = `sha256(stage‖cropSha‖promptVersion‖schemaVersion‖model)` 前 16 位（`spec-v3.md:1086`） | 实际是 `NNsNNpNN` 版面位置号 | `measure/crop_plan.py:178` |
| D-04 | spec §8.1：命中 `calls/` 即复用、不再发请求 | 非 stub 下 `calls/` 只记录；真正的复用是 text_call 缓存 + `measures/<callId>.json` | `control.py:36-41`、`measure/text_call.py:55-57`、`stage_read.py:77-95` |
| D-05 | spec §10.4 事件清单 51 名 + §10.3 说 `STAGES` 与 `cli/run.py::STAGES` 同步 | 实际发 55 名（15 缺/19 多）；`cli/run.py:35` 的 10 个 stage 与 `events/model.py:17` 的 12 个不同：后者 = 前者 + `reread` + `run`，交集 10 | 本次 AST 扫描；`run.py:35-36`、`model.py:17-32` |
| D-06 | spec §10.4 `run.started` data 含 `class`、`configSha` | 实际发 `class_`，且无 `configSha`（全 src 零命中） | `run.py:140-143` |
| D-07 | spec §7.1.1 `block.location` 是对象、`suggestions[]` 有内容 | 实际 `location` 是 out_dir 字符串、`suggestions=[]` 恒空 | `control.py:94-95` |
| D-08 | spec §7.1.3 "默认 18 路并发"（`spec-v3.md:1028`） | `configs/providers/deepseek-flash.toml:7` `max_concurrency=16` | 两处对读 |
| D-09 | spec §10.2 `--color auto\|always\|never`、§10.5 `--progress-interval 200ms`、`progress` 事件 | CLI 13 个参数里没有这两个；全 src 无 `progress` 事件、无节流代码 | `run.py:189-207` |
| D-10 | spec §2.6/§10.6 有 `adjudicate` 阶段与 human 行 | CLI 无 adjudicate 阶段；仅 `events/render.py` 残留 handler | `run.py:35`；`render.py:144,255` |
| D-11 | spec §5 开头"参数从 30 个减到 11 个" | 同一节参数表 12 行（含 `provider.name`）；`_SCHEMA` 12 行 | `spec-v3.md:856,865-878`、`config.py:112-125` |
| D-12 | `current-state.md:285` 参数清单只列 11 键、无 `delivery` | `configs/default.toml` 已有 `[delivery]`（第 12 个 TOML 键组） | `current-state.md:285-288`、`default.toml:33-36` |
| D-13 | spec §3.1 金额示例是数字（cny:0.0047） | 事件/账本里是四位小数字符串 | `spec-v3.md:1184`、`budget.py:20-22`、`test_cli.py:118` |
| D-14 | `tests/test_layers.py` 自称覆盖 LAY-01..06；spec 另有 LAY-07/08 | LAY-07 只扫 src 且字面量表少于 spec；LAY-08 是元规则（无独立断言）——不算错，但文档"LAY-01..08 已落地"容易被误读 | `test_layers.py:42,220-231`、`spec-v3.md:243-246` |

---

## 9. 保留 vs 重写 / 丢弃

**值得保留（C++ 直接抄语义）**
1. NDJSON 事件 = GUI API 的定位（spec §10 的契约思路）；一行一条、seq 连续、ts UTC 毫秒、写后 flush。
2. `Event` 7 字段结构 + `TeeStream`（stdout 与文件同源）+ 文件永远 NDJSON。
3. 错误码表 + 退出码表（0/1/2/3/130）+ "阻断不丢产物、原子写"原则。
4. 配置三层合并（default → provider → 命令行覆盖）、未知键即报错、`min(配置, caps)` 口径。
5. 幂等思路：`inputSha + layoutKey + version` 键 + `_cache` 信封 + 损坏当 miss；`--resume`/`--force` 的恢复语义。
6. 成本账本三口径（谷价/峰价/每 8 小节）与固定 4 位小数；`budget_measure_count` 把多小节休止展开计入分母。
7. human 渲染"只打阶段摘要与最终块、明细进日志"的分层（但事件源要补齐）。
8. 机械门禁思路：分层 import 扫描、代码预算、spec refs、detector docs 双向守卫。

**应重写/丢弃**
1. `RunContext` 单一大对象 + 动态属性 + Reporter 宿主动态属性（C-02）。
2. 异常作为控制流（`Blocked` + 未捕获异常路径）（C-01）。
3. `callId` 位置号（C-04）、散落的缓存版本常量、5 种缓存键口径。
4. 事件名/字段双口径（`cny`/`spentCny`、`class_`/`class`）、stopped 路径缺成本（C-03/C-08）。
5. spec 里从未实现的 `adjudicate` 阶段、`progress` 节流、`eval` 子命令、`run.aborted`（要么补实现、要么从 spec 删除）。
6. `--from`/`eval` 层同包 import 例外、LAY-07 手写扫描器（换成生成式 token 表）。
7. `ERROR_SEVERITY` 这种"文档化但不参与运行时"的表（C-06）。

---

## 10. 对 C++ 新架构的接口建议（给 survey.md 的输入）

**目录/目标**：`cpp/src/aiaomr/{kernel,providers,measure,score,writers,events,cli,eval}/`，每层一个 CMake target，target 依赖 = 唯一的分层门禁；`tests/` 按层镜像；`tools/checks/{layers,event_catalog,budget}.py` 进 CI。

**state**（替代 RunContext）：
```cpp
struct RunOptions { std::filesystem::path input; InputClass cls; std::string song;
                    std::optional<path> out; ProviderName provider; ... };
struct RunState {                       // 只放跨阶段产物，字段可用性由阶段类型表达
  std::optional<PageSet> pageset; std::optional<Skeleton> skeleton;
  std::optional<ReadSet> reads; std::optional<IR> ir;
  std::optional<path> gp5; std::optional<AuditResult> audit;
  CostLedger ledger; StageTimings timings; std::vector<Alarm> alarms;
  PipelineStatus status{NotStarted};
};
// 每个阶段：expected<StageOutcome, Failure> run(RunState&, const StageDeps&);
```
禁止 `std::any`/裸 `void*`；阶段函数签名只列它真正读写的字段（`LocateStage(RunOptions, InputSet) -> expected<PageSet, Failure>`），由 `Pipeline` 组装。

**pipeline**：
```cpp
enum class Stage { Input, Preprocess, Locate, Route, Skeleton, Read, Verify, Assemble, Write, Audit };
struct Pipeline { RunOutcome run(RunOptions, EventSink&); };  // 内部持有 RunGuard
class RunGuard {  // RAII：保证 run.finished 恰一次，异常也补发
 public: ~RunGuard() { if (!finished_) sink.emit(EventName::RunFinished, FailureData{InternalError, 2}); }
};
```

**event**：`events.yaml` → codegen `enum class EventName`、`enum class Stage`、每个事件 `struct`；`Event{uint32_t v; uint64_t seq; TimePoint ts; Level level; Stage stage; EventName name; nlohmann::json data;}`；`EventSink` 抽象（NdjsonSink/FileSink/HumanSink/TeeSink）；`seq` 由 sink 唯一持有；金额用 `int64_t` 微元（1e-4 元）序列化为固定 4 位字符串。

**config**：`config_schema.inc`（name/type/default/range/group）+ toml++ 解析；合并顺序 default→provider→CLI override；未知键 = `ConfigError`；同时生成 spec §5 的 Markdown 表，CI 对比"代码表 vs spec 表"保证一份真相；配置根支持 `--config-dir`/install share。

**error**：`enum class ErrorCode` + `struct ErrorMeta {Severity severity; std::optional<int> exit_code;}` constexpr 表；`Failure` 分 `SystemFailure`/`BlockingFailure`（C++ 类型区分，C-06 编译期解决）；`block()` 只接 `BlockingFailure`。

**cache/idempotency**：`CacheKey{Sha256 input, layout, params; Version version}` + `atomic_write()` 单一实现 + `CacheRegistry` 集中版本号；`callId = sha256(stage‖cropSha‖promptVersion‖schemaVersion‖model)[:16]`（回 spec）；`--resume` 由 pipeline 统一遍历产物，不由 stage 自己解释。

**eval**：独立 `aiaomr-eval` 可执行，读 truth + `thresholds.toml`，输出 `eval.*` 事件，进 CI。

---

## 11. 未验证 / 存疑

1. **未跑 pytest**：测试数（978/1492/1093 等）均来自文档，互相矛盾；本次未验证实际收集用例数，只数了 120 个 test 文件、588 个 `test_*` 函数。
2. **事件名统计方法**：Python `ast` 扫 `*.emit(...)` 调用的字符串实参 + spec §10.4 反引号名。已人工核对 `emit(STAGE,...)` 这类变量实参（preprocess/route）会漏计，故把回调式 `emit("read","read.call.started")` 计入；若存在 f-string 拼名或外部注入名字，统计会漏。`review.call.*` 来自 `measure/rhythm_review.py`，属实验线、产品主链不调。
3. **"run.finished 不恰好一次"是结构性风险，不是已复现缺陷**：正常/Blocked/中断三条路径有测试，未预期异常路径未写测试；未注入故障复现。
4. **callId 是否会导致跨输入误复用**：位置号 + pageset 键（inputSha+preprocessKey）理论上能挡住不同输入；但 `measures/<callId>.json` 自身不带 inputSha，若目录被人为混用/复用会读到旧结果——未实测。
5. **真实模型路径未验证**：无 API key，所有推断来自 stub 回放与代码阅读；`calls/` 记录/回放契约只在 stub 测试覆盖。
6. **文档行数表**（D-01）差异可能部分来自 2026-10-27 之后新增模块，非笔误；此处只陈述"文档与当前工作树不符"。
7. `tools/code_health.py` 本次实跑结果：0 违规（exit 0），但扫描器本身对"类型逃逸/动态属性"无检查能力，不能当作 C-02 的守卫。
