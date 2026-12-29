# 审计 04：模型调用层、AI 决策边界与 GP5 输出层（旧 Python v0）

> 审计对象：旧 Python v0（现已移出本仓库）。下文所有 `file:line` 均按当时归档内相对路径记录；`spec-x.md:N` 指
> 旧版归档中的 `docs/`。方法：只读代码与文档，未跑全量 pytest、未发真实 API 请求；行数为
> `Get-Content` 计数（等于编辑器行数）。文末 §9 是给 C++ 架构纲要的输入。
>
> 四个问题的答案按任务编号 §1–§8 排列；§7 单列"旧文档与代码不一致"；§8 是 A-01… 问题清单。

## 0. 结论摘要

1. 这层的形状是对的：**唯一 HTTP 入口（providers）→ 唯一模型调用点（measure）→ 闭集决策（route/correction）→
   只吃 IR 的 writer**，分层由 `tests/test_layers.py` 机械守卫，`docs/code-review-2026-11-10.md:109`
   已核实"没有越层 import，`score/` 不 import `providers/`"。
2. 真正需要重写时复刻的是**契约**而不是代码：provider 能力表、四道闸、失败即默认、成本账本口径、
   IR→GP5 唯一换算点。代码里有约 1/3 是 Python 特有的粘合（pydantic/Decimal/PIL/PyGuitarPro），
   不应翻译成 C++。
3. 风险集中在三处：**缓存/幂等三套并存且键不同**、**提示词文案与 schema 两份真相**、
   **GP5 只有 PyGuitarPro 一条实现且 verify 覆盖不到时值合计**。三者都会在 C++ 重写时被放大。
4. GP5 按根 `README.md:11` 走 Python sidecar 是正确取舍：PyGuitarPro 的字段语义没有公开规范，
   自研 writer 前必须先有"sidecar 字节 golden"，否则字节兼容无法验收。

## 1. 模块清单与体量

`providers/`（L1，唯一允许发 HTTP，共 6 文件 508 行）：

| 文件 | 行 | 职责 |
|---|---|---|
| `base.py` | 90 | `ProviderCapabilities`/`ImageInput`/`VisionRequest`/`VisionResponse`/`ProviderError`/`VisionProvider` 协议 |
| `registry.py` | 37 | 名字 → 客户端；惰性 import（HTTP 栈不进 CLI 启动链） |
| `deepseek_flash/caps.py` | 28 | 唯一的能力与价格声明（谷价/峰价/重试次数/图像 token 规则） |
| `deepseek_flash/client.py` | 346 | 请求构造、重试分类、usage 记账、`calls/` 落盘与回放、`StubClient` |
| `deepseek_flash/README.md` | 48 | V-13 要求的接入说明（已踩的 6 个坑） |

`measure/`（L2，所有模型调用，16 文件共 2349 行）：读链 `read.py`(189)+`vision_retry.py`(100)+`schema.py`(84)+
`convert.py`(166)；裁片 `crop_plan.py`(347)+`crop_render.py`(100)+`crop_manifest.py`(36)；
AI 决策 `route.py`(238)+`correction.py`(179)+`text_call.py`(157)；全局事实 `global_facts.py`(173)；
结构 `structure.py`(250)；实验线 `rhythm_review.py`(205)；其余 `align.py`/`prompt_registry.py`。

`writers/`（L4，只吃 IR，共 6 文件 449 行）：`base.py`(38) 的 `Writer` 协议+`Report`+`WriterError`、
`registry.py`(14)、`gp5/writer.py`(323)、`audit.py`(68)（alphaTab 外部审计）。

prompt：`measure/prompts/` 7 个模板（system 18 / structure 16 / skeleton 17 / keysig 15 / route 33 /
correction 28 / rhythm_review 21 行），版本唯一登记在 `measure/prompt_registry.py:5-13`：
`system=p1`、`skeleton=p0`、`keysig=p0`、`structure=p1`、`rhythm_review=rhythm-review-1`、
`route=route-2`、`correction=correction-3`；`version_for()` 未登记直接抛错（`:16-21`），
覆盖性由 `tests/measure/test_prompts.py::test_registry_covers_every_prompt_file` 兜底。
厂商专属 prompt 目录 `deepseek_flash/prompts/` 为空，README 明确"只写差异"（README.md:42）。

## 2. Provider 契约

**接口只有两个方法 + 一个能力对象**：`VisionProvider.caps` 与 `read(VisionRequest) -> VisionResponse`
（`providers/base.py:85-90`）；`DeepSeekClient` 另暴露 `build_request`（`:64`）、`cost_cny(usage, peak)`
（`:170`）、`is_peak(moment)`（`:184`），`StubClient` 只有 `read`（`:285`）。请求/响应都是 frozen dataclass：
请求含 `prompt_prefix`/`prompt_suffix`/`images`/`max_tokens`/`thinking`/`prompt_version`/`schema_version`
（`base.py:48-61`），响应含 `content`/`usage`/`duration_ms`/`retry_count`/`raw`/`cached`（`:64-74`）。

**caps 字段（`caps.py:10-28`，定义在 `base.py:15-36` 的 17 个）**：name/model/supports_vision/image_token_rule(`1024*clamp(P,0.296MP,1.69MP)/1.69MP,floor 180`)/
max_side_px 8192/max_images_per_request 14/max_image_bytes 32MiB/supported_formats 4 种/supports_json_mode/
supports_detail_param/supports_thinking_toggle/max_concurrency 2500/pricing `{miss:1.0,hit:0.02,out:4.0}`/
peak_pricing 双倍/peak_hours/retry_empty 2/retry_http 5。
配置与能力**不重复**：`configs/providers/deepseek-flash.toml` 只留 3 个策略键（并发 16、thinking false、
`max_tokens_rule="400*measures+800"`，`:7-14`），注释明确能力值只在 caps.py。

**请求构造（`client.py:64-95`）**：文本与图片都塞进**同一条 user 消息**（V-02）；图片是 base64 data URL
且 `detail` 硬编码 `"original"`（`:82-83`）；`response_format` 固定 `json_object`；prompt 里必须出现字面量
`json` 否则本地直接 `ValueError`（`:68-69`）；图片数/单图字节分别对 caps 校验（`:70-77`）。

**重试分类（`client.py:98-167`）**：

| 情况 | 行为 | 证据 |
|---|---|---|
| `requests.RequestException`（含 DNS/SSL/超时） | 视作 5xx，退避 `min(30, 2^(n-1))` 重试 ≤ retry_http=5 | `:122-128`、`:324-325` |
| 200 但 content 空白 | 重试 ≤ retry_empty=2，第 1 次 1s、第 2 次 3s；修复提示为固定句 | `:150-156`、`:154`、`:328-329` |
| 401/403 | **一次都不重试**，直接 `E_VLM_HTTP` | `:158-159` |
| 429 / ≥500 | 重试 ≤5，优先 `Retry-After` | `:160-166`、`:332-339` |
| 其余 4xx | 立即 `E_VLM_HTTP`，body 截断 300 字进消息 | `:167`、`:341-346` |
| 200 且有内容 | 成功；落盘 `calls/<callId>.{req,resp}.json`（tmp→replace） | `:131-149`、`:236-274` |

**错误码映射**：`ProviderError(code, message)`（`base.py:77-82`），只用于 4 个内核码——
网络/HTTP → `E_VLM_HTTP`（`:105`、`:124`、`:159`、`:162`、`:167`），空返回 → `E_VLM_EMPTY`（`:151`）；
schema 层失败由 L2 折算成 `E_VLM_SCHEMA`（`measure/vision_retry.py:99`、`measure/text_call.py:156`）。
其余错误码（`E_BUILD_*`/`E_AUDIT`/`E_BUDGET_EXCEEDED`）不经过 provider。

**usage/价格口径**：`cost_cny` 用 `Decimal`，`prompt_cache_hit_tokens` 按 hit 价、`prompt_cache_miss_tokens`
（缺失时用 `prompt - hit`）按 miss 价、`completion_tokens` 按 out 价，总和 /1e6 后
`quantize(0.0001, ROUND_HALF_UP)`（`client.py:170-182`）。单测钉死具体金额：
`{1000 miss, 900 out}` → 谷价 `0.0046`、峰价 `0.0092`（`tests/providers/test_client.py:111-118`）。
峰时判定固定北京时间周一至周五 9–12、14–18（`client.py:184-192`），节假日表**不在代码里**——
这个已知缺口没有兜底（`caps.py:25` 只在文案里写"法定节假日除外"）。

**stub / replay 两套机制**（容易混淆，是一个真实风险点）：
1. 生产客户端的**请求体重放**：`_replay_recorded` 要求 `calls/<callId>.req.json` 与
   `.resp.json` 都在，且记录的 `payload`、`promptVersion`、`schemaVersion`、`model` 与本次**逐字段相等**
   （`client.py:202-234`）；命中时 `usage={}`、`cached=True`，调用方据此不计费（`:232-234`）。
   因为 payload 里含被 repair 提示改过的 suffix，**失败重试成功后落盘的记录必然在下次 resume 时 miss 并重发**（见 A-02）。
2. `StubClient` 离线回放：只读 `<replay_dir>/<callId>.resp.json`，取 `content` 或从 `raw` 里抠 content，
   文件缺失 → `E_VLM_HTTP`，空 → `E_VLM_EMPTY`（`client.py:277-308`）；不读 req 文件、不比对 prompt 版本，
   所以 spec §9.4 F-05 要求的"版本不一致必须 WARN 并标 stale"**没有实现**（对照 `spec-v3.md:1156`）。
   测试钩子环境变量 `AIAOMR_TEST_STUB_SLEEP_MS`、`AIAOMR_TEST_STUB_INTERRUPT_AFTER` 也在这里（`:288-294`）。

## 3. measure 流水线

**裁片决策链（`crop_plan.py`）**：系统带 = 五线谱上沿外 2 格 → TAB 下沿外 1 格（常量 `_STAFF_PAD_DEG=2.0`、
`_TAB_PAD_DEG=1.0`，`:35-37`、`:103-112`）→ 先按"连续 index"切段（跳过多小节休止的显示小节，`:115-135`）
→ 段内按 `max_px = target_mp_max*1e6` 与 `max_measures_per_call` 分组（`:65-85`、`:238-251`）
→ 每张裁片按 `target_mp_min` 用 `sqrt(target*1e6/pixels)` 缩放（`:88-100`、`:177`）
→ 第 2 张起左侧拼谱号/调号引用条（`:138-154`、`:173-175`）
→ 宽 <8px 的裁片直接不送（`:167-172`）
→ 产物 `Crop` 强制 `has_clef=True`（`:187-194`），`MeasureTask.callId = f"{page:02d}s{sys:02d}p{part:02d}"`（`:178`）。
配置口径：`target_mp_min = target_mp_max = 1.6`（`configs/default.toml:13-14`，P0 实测不缩放会读错），
`max_measures_per_call = 1`（`:19`；2026-10-23 由 8 改为 1，注释记 "ND 61→76 次，约 +¥0.02–0.03"，`:16-18`）。
`has_clef` 闸门在发送前二次强制：`require_crop` 不含谱号区直接 `ValueError`（`measure/vision_retry.py:35-38`）。

**全局事实（`global_facts.py`）**：`read_header_facts` 返回 `(facts|None, error|None, usage)`，`HeaderFacts` 的
`timeSignature/keySignature/tempo/tuning/stringCount/title/artist` 全部可空，语义是"没印 ≠ 默认值"（`:30-42`）；
`read_key_facts` 是调号窄图单问题（`:145-172`，注释解释整页数不准升降号）。
**失败不抛给业务层**，`(ProviderError, ValueError)` 一律 `(None, str(exc), {})`（`:141-142`）——usage 在这里被丢弃（见 A-04）。

**contact sheet 结构读（`structure.py`）**：每页把所有系统谱表带按行拼一张，每行左端带谱号引用条，
上沿加 9 格以包住休止计数数字（`:31-33`、`:60-133`），超过 1.2MP 用 LANCZOS 缩（`:113-120`）；
`StructureBar{row,measure,count}` 且 `count ≤ 64`（`:39-52`）；每页最多 2 次尝试、失败原因截断 500 字
（`:182-208`），页间可并行（`:211-250`）。

**小节读（`read.py`）**：一次任务一次调用；`call_with_schema_retry` 的骨架是"构造请求 → provider.read →
逐字段累加 usage → parse，失败换 suffix 重试"（`vision_retry.py:49-100`）。
- **四道闸的落点**：G1 请求约束 = prompt 写 schema + JSON 模式 + 几何提示（`system.md:15-16`，
  suffix 注入小节号/拍号/调号/调弦/`expectedBlockCount`，`read.py:61-108`）；G2 严格 `json.loads`
  （`schema.py:71-78`）；G3 pydantic 形状（`schema.py:28-68`：`fret 0..36`、`string 1..6` 可空、
  `dots 0..2`、非休止拍必须有音，`:49-55`）；G4 业务不变量在验算层，不在 L2（`read.py:3-5`）。
- 重试上限 `_MAX_SCHEMA_ATTEMPTS = 2`（`read.py:29`）；重试只追加**截断 500 字**的错误摘要，
  绝不回贴原文（`vision_retry.py:93`、`schema.py:16,18`）。
- 模型返回的小节号必须与请求逐项相等，否则 `SchemaError`（`convert.py:122-125`）。
- 模型 `pitch` 只作对账（`pitchClaim`），权威音高 = `tuning[string-1] + fret`（`convert.py:43-48`）。
- 多小节休止的计数由 measure 层覆盖模型默认值（`convert.py:159-165`）。
- 并发 = `min(cfg.provider.max_concurrency, caps.max_concurrency)`（`read.py:112-117`），
  `ThreadPoolExecutor`，workers=1 时走串行（`:186-189`）。
- max_tokens 由 `400*measures+800` 解析，无匹配回落 4000（`read.py:37-42`）。

**route 闭集（`route.py`）**：`RouteDecision{inputClass 1..6, pages[]}`，`PageRoute{page, ops, params,
confidence 0..1, reasons}`，`extra="forbid"` + opId 形状正则 `^[a-z][a-z0-9_]*\.[a-z][a-z0-9_]*$`
（`:50-83`）；`_parse_closed` 在 schema 之外再查 `OperationRegistry` 闭集，越界按 schema 失败重试
（`:163-169`）；`allowed_ops` 为空直接 `ValueError`（`:204-206`），权威闭集由 L3 从
`score/route.py:52-79` 的 `_CORE_OPS`（11 个 opId）传入，`_PREPROCESS_OPS`（deskew/lowres）不属于读管线闭集（`:66-71`）；
`preprocess_ops` 由 `PreProfile` 触发，不交给 AI（`score/route.py:90-93`、`spec-v3.md:576`）。
路由**不送图**：`images=()` 由 `text_call.call_with_retry` 固定（`text_call.py:137`）。

**correction 闭集（`correction.py`）**：`field ∈ {duration,dots,rest,string,fret,tieFromPrevious,mute}`，
`value` 按字段二次校验（duration 属闭集、dots 0..2、布尔、string≥1、fret≥0），`extra="forbid"`
（`:44-67`）；输入只含机器事实（`build_correction_facts` 产出 global{stringCount,tuning,fretCount,
clefTranspose,timeSignatures} + 每小节 expectedTicks/unreadable/beats/tabBlocks/alarms，
`score/integrate.py:78-124`），后缀里明确"没有图片，也不含第一次读出的音符"（`:100-107`），
盲读独立性由 `tests/measure/test_correction_prompt.py::test_build_suffix_carries_no_first_read_notes` 钉住。

**失败即默认的代码位置**（两条 AI 入口都在 L3 兜底，L2 只抛结构化错误）：
- `score/ai_router.py:108-111` 干净页短路（0 调用，`source=program`）；
  `:117-123` `RouteError`/`ValueError` → `source=fallback` + warning，**不阻断**；
- `cli/route.py:50-62` 阶段级 `_fallback`（默认路由 + warning）；`:112-127` 的 `stage_route` 捕获除
  `Blocked` 以外的一切异常（注释："路由是旁路，任何异常只回落默认不阻断"）；
- 干净判据：`class==3`、MP 1.6–200、倾斜 ≤1°、彩色 ≤0.003、噪点 ≤0.05、线组置信度 ≥0.5
  （`score/ai_router.py:26-34`、`:56-77`）；
- correction 采纳失败 = 整组拒绝保留原读（`score/integrate_apply.py:260-294`，拒绝原因
  `unknown_measure`/`_apply_group` 给出的 reason）。

## 4. AI 权限边界与成本控制

**边界落地的证据链**：
1. 只有两个 L2 模型调用入口（`measure/route.py`、`measure/correction.py`），`score/` 不 import providers
   —— `spec-v3.md:431`（RD-16）、`code-review-2026-11-10.md:109` 已核实。
2. 模型不能输出 IR：两个入口的 schema 都是 `extra="forbid"` 且只含 opId/字段级修正（`route.py:50-83`、
   `correction.py:40-73`），prompt 明确禁止音符表/坐标/IR（`route.md:18-19`、`correction.md:16`）。
3. correction 必过机器不变量才采纳：`apply_corrections` 整组校验后再采纳（`integrate_apply.py:260-294`），
   拒绝原因码与 spec F-05 的清单对应（`spec-v3.md:447`）。
4. **机器值优先**：`stage_verify.py:133` 先整合纠错 → `:171` `apply_machine_values` 用 TAB 机器值覆盖
   fret/digit/pitch → `:174` 全曲只跑一次 `finalize_notes`（去重/tie 重链）；顺序与 F-06 一致
   （`spec-v3.md:448`）。因此 `string/fret/mute` 的 AI 修正只在机器弃权块处真正进入 IR
   （`docs/current-state.md:386` 的真读数：ND reads 63/75 → 66/66）。
5. `tests/measure/test_correction_replay.py` 8 个用例覆盖采纳/拒绝（rest_with_notes、tie_no_evidence、
   paired tied block、mute 有/无 X 证据、越界），且断言"回放不产生调用、不计费"。

**成本控制（`cli/budget.py`）**：单位唯一——人民币/8 小节、谷价、四位小数（`default.toml:23`
`cny_per_8measures = 0.0150`）；`CostGuard.charge` 每次调用先用谷价算 `call_cost`，单次 > 预算即阻断；
累加后按 `budget * ceil(total_measures/8)` 判累计上限（`:89-106`）；分母含多小节休止展开后的条数
（`budget_measure_count`，`:52-59`，避免宽谱面早撞闸）；`cumulative_actual` 记峰价实际花费（`:44-49`、
`:96-97`）。记账点 4 处：`cli/stage_read.py:107-112`、`cli/stage_skeleton.py:212`、`cli/route.py:65-76`
（路由 `cumulative_check=False`，预读阶段没有小节分母）、`cli/reread.py:73`。账本出口
`cli/stage_output.py:86-97` 写 `metrics.json` 的 `cny/cnyPer8/cnyActual`。
`--resume` 不重复付费靠**三套**机制：`calls/` 请求体重放（`client.py:202-234`）、
`measures/<callId>.json` 结果复用（`stage_read.py:77-95`，含"半截缓存当 miss"）、
route/correction 的 `<out>/<cacheDir>/<inputSha>/<version>.json` 信封（`text_call.py:55-102`，
读缓存失败/版本不符一律当 miss）。三者键不同、失效条件不同（见 A-01）。

## 5. GP5 输出层

**三步流水线**：`validate`（结构上能不能表达）→ `build`（PyGuitarPro 对象图）→ 写 tmp 再 `os.replace`
→ `verify`（重新 `gp.parse` 逐拍逐音比对）；任一步失败抛 `WriterError(E_BUILD_*)`（`writer.py:243-276`）。
`validate` 明确**不做音乐正确性判断**（小节时值合计不符只是 A1 报警，`:103-108`）。

**IR → GP5 映射要点**：

| IR | GP5 / PyGuitarPro | 证据 |
|---|---|---|
| `duration` 6 个枚举 | `gp.Duration.whole/half/quarter/eighth/sixteenth/thirtySecond` | `writer.py:23-31`、`:219` |
| `dots=1` | `gp.Duration(..., isDotted=True)`；`dots≥2` validate 拒绝 | `:219`、`:131-133` |
| `rest: true` | `gp.BeatStatus.rest` | `:212`、`:220` |
| 整小节休止 | 一个 `_rest_duration(bar_ticks)` 拍（3/4 用附点二分兜底） | `:88-96`、`:210-214` |
| `note.string` | **`n_strings - IR.string + 1`（唯一换算点）** | `:226`；verify 同式 `:315` |
| 调弦 | `GuitarString(number=i+1, value=tuning[n-1-i])`（IR 低音弦在前 → GP 1=最高弦，列表反转一次） | `:169-176`、`:290` |
| 调号 | `BbMajor` → `gp.KeySignature.BMajorFlat`（`_gp_key_name` 用 `hasattr` 探测候选名） | `:56-77`、`:193-197` |
| 拍号 | `gp.TimeSignature(beats, Duration(beatType))`；缺失按 4/4 + warning | `:80-85`、`:188-192` |
| `tieFromPrevious` | 只给**延音后半**置 `gp.NoteType.tie`，起点不置（否则 PyGuitarPro 回读按 tie 链解析成上一音品数） | `:228-234` |
| `dead_note` 技巧 | `gp.NoteType.dead` | `:231-232` |
| 4 种滑弦技巧 | `SlideType.intoFromBelow/intoFromAbove/outDownwards/outUpwards` | `:33-39`、`:235-238` |
| 其他 techniques | **静默丢弃，不计数**（与 spec §4.3 "丢弃并计数" 不符） | `:235-238` |
| 文本 | `ENCODING="cp936"`；`title/artist/tabber` 逐字段 `encode` 失败即 `E_BUILD_VALIDATE`；build 内再确认一次 | `:21`、`:114-119`、`:202-203` |
| 速度 | 只取 `tempos[0].bpm`，无则 120 | `:167` |

**validate 实际覆盖**：measures 非空、`stringCount == len(tuning)`、三个文本字段可 cp936、每拍时值名已知、
`dots≤1`、非休止拍必须有音、弦号 1..stringCount、品数 0..fretCount、同拍同弦不重复、调号可映射
（`writer.py:103-149`）。**spec 要求但代码没有**：调弦升序检查、`album` 字段、小节数上限（对照 `spec-v3.md:839`）。

**verify**：重解析后比 title/artist/单轨/调弦表/小节数/逐拍 (duration, isDotted)/rest 标记/音符
(string,value) 集合/tie 下标集合（`writer.py:278-323`）；异常一律折成 `E_BUILD_ROUNDTRIP`（`:260-269`）。
**注意**：verify 只比"与 IR 一致"，不验小节 tick 合计——那是 audit 的活。

**audit 三道路径**：`writers/audit.py::audit` 先查 `node`、`tools/audit.mjs`、alphaTab 候选路径
（`DEFAULT_ALPHATAB` 或 `ALPHATAB_PATH`），任一缺失直接 `{"available": False, ...}` **不起 node**
（`:22-40`）；起 `subprocess.run(timeout=120)`，取 stdout **最后一行** JSON（`:42-60`）；
`audit_passed` = 两项都为 0（`:63-67`）。`cli/stage_output.py:66-117` 把结论分两档：
默认"文件照写 + `audit.failed` warn + `build.audit.failed=true`"，`--strict` 才 `E_AUDIT` 阻断；
不可用不算失败（`failed = available and not passed`，`:70-71`）。合规。

**PyGuitarPro 耦合点（移植时逐个都要替身）**：`gp.Song/Track/GuitarString/MeasureHeader/TimeSignature/
KeySignature/Beat/BeatStatus/Duration/Note/NoteType/SlideType` 的构造语义、`song.newMeasure()` 的 header
顺序、`track.measures[i].voices[0]`、`gp.Duration.quarterTime`、`gp.Duration(value).time`、
`gp.write(song, path, encoding=)` / `gp.parse(path, encoding=)`、字符串编码参数（PyGuitarPro 自己按
`encoding` 编码字符串，这也是 spec E-04 说"不能依赖它的往返验证"的原因）。
PyGuitarPro 的 import 全仓只有 1 处（`writers/gp5/writer.py:14`），这是好消息：耦合面被限制在单文件。

## 6. 测试与实测

**有测试**：provider 客户端 9 个用例（V-08 落盘字段、空返回重试次数、401 不重试、429 重试、
成本四位小数谷/峰、caps 完整性、峰时窗口、stub 回放、记录回放不发网且无需 key，
`tests/providers/test_client.py`）；registry 2 个（未知 provider 不 import client；
`import cli.run` 不拉起 HTTP 栈，`tests/providers/test_registry.py`）；measure 读链 7 个
（弦号换算、小节号不符、无谱号裁片拒送、并发取 min、suffix 注入、tied 块配对、报警复读在末尾）；
prompt 3 个（注册表覆盖、前缀逐字节稳定+版本注入、无真值/指标字样）；
route 6 + replay 2、correction 6 + replay 8、crop_plan 4、gp5 writer 6、audit 2、
score/route 6、score/digit_check 3。
**无测试/弱覆盖**：`is_peak` 只在单测里被调用（`budget.py:44-49` 的 `_actual_cost` 恒按峰价，
谷时也记峰价，`code-review-2026-11-10.md:105`）；`cost_cny` 的 usage 缺失字段路径；
`build_request` 的 `supports_json_mode=False` 分支（无 provider 会走到）；cp936 的
"编不进去"只在 title 上测（`test_non_cp936_title_is_refused`），artist/tabber 未单测；
stage 级 `metrics.json` 字段完整性无断言。

**实测数字（来源 `docs/current-state.md`，非本次复跑）**：P0 13 次调用 ¥0.0324，thinking 开一次 ¥0.0642
（`:427`）；P1 四首约 ¥0.42，单次 ¥0.0025–0.0035（`:428`）；ND 4 页/27 系统/102 小节，冷跑 27.5s，
其中 read 20.83s（`:434`）；全量 pytest 1492 用例 345.8s（`:439`）。预算 0.0150 元/8 小节即按这些数定的
（P0 折合约 ¥0.004/8 小节，余量约 3.75×，`spec-v3.md:1423`）。

## 7. 旧文档与代码不一致（逐条，供 outline 取舍）

| # | 文档说法 | 代码事实 |
|---|---|---|
| D-01 | 新增 provider 只实现 `read_system(crop, hints) -> dict`（`spec-v3.md:399`） | 接口是 `read(VisionRequest) -> VisionResponse`（`providers/base.py:85-90`）；文档这一行整体过时 |
| D-02 | `callId = sha256(stage‖cropSha‖promptVersion‖schemaVersion‖model)` 前 16 位（`spec-v3.md:1086`） | `callId = f"{page:02d}s{sys:02d}p{part:02d}"`（`crop_plan.py:178`），**完全不含版本与哈希**（见 A-01） |
| D-03 | 模型输出必须同时含 `string`、`fret`、`pitch`，缺一即 `E_VLM_SCHEMA`（RD-06，`spec-v3.md:420`） | RD-13（`:428`）禁止模型输出 `string`；代码里 `string`、`pitch` 都可空，只有 `fret` 必填（`schema.py:34-37`）——**spec 内部两行自相矛盾**，代码从 RD-13 |
| D-04 | 空返回重试后"裁片按小节二分再试一次"（V-05，`spec-v3.md:347`） | 没有二分逻辑；`_MAX_SCHEMA_ATTEMPTS=2` 只换 suffix 重发同一张图（`read.py:29`、`vision_retry.py:49-100`） |
| D-05 | 单次调用请求小节数 ≤8（RD-05，`spec-v3.md:419`） | 配置是 1（`default.toml:19`），文档未写"取配置值" |
| D-06 | `tie` → GP5 note type 2（`spec-v3.md:834`） | IR 的 `note.tie` **从不写出**，只有 `tieFromPrevious` 落成 `NoteType.tie`（`writer.py:228-234`） |
| D-07 | `techniques` 未支持项"丢弃并计数"（`spec-v3.md:836`） | 静默丢弃，无计数（`writer.py:235-238`） |
| D-08 | validate 必须查"调弦升序"（`spec-v3.md:839`） | 只查 `stringCount == len(tuning)`（`writer.py:112-113`） |
| D-09 | E-03 逐字段编码 `title/artist/album/tabber`（`spec-v3.md:485`） | 只查 `title/artist/tabber`，IR 无 `album`（`writer.py:114`） |
| D-10 | `metrics.json` 每阶段必须有 calls/retries/emptyReturns/in-out/cached tokens 等 8 类字段（`spec-v3.md:1100-1108`） | 实际只写 stagesMs/measures/calls/alarms/auditFailed/cny/cnyPer8/cnyActual/audit（`cli/stage_output.py:87-97`）；"calls" 还是"成功结果条数" |
| D-11 | 调用次数/首 ≤24（`spec-v3.md:1421`） | `max_measures_per_call=1` 后 ND 实测 76 次（`default.toml:16-18` 注释），**硬指标已不成立** |
| D-12 | fixture 版本不一致必须 WARN 并标 stale（`spec-v3.md:1156`） | 重放版本不符直接 miss 重发，无 WARN（`client.py:221-227`） |
| D-13 | 干净短路只在 `choose_ai_route` 内判（`ai_router.py:108`） | `cli/route.py:88` 先判一次 → `SOURCE_PROGRAM` 分支不可达（`code-review-2026-11-10.md:72` 已记录，未修） |
| D-14 | spec §2.3.1 要求"prompt 字段表与校验模型由同一份代码派生，禁止手写两份"（`spec-v3.md:370`） | prompt 是手写 Markdown，schema 是 pydantic，两份靠人肉同步——历史事故 R-04/R-05 就是这么来的（`code-review-2026-11-10.md:22-23`；**该报告自身的 R-04/R-05 已修**，见其 §9：correction-3、structure p1） |

## 8. 问题清单（A-01…；P0 = 移植前必须定契约，P1 = 会导致重复付费/错误行为，P2 = 整洁性）

| 编号 | 优先级 | 问题 | 证据 | 影响 |
|---|---|---|---|---|
| A-01 | P0 | **三套缓存/幂等并存且键不同**：`calls/` 用 callId(页码系统号)+payload 全等；`measures/` 用 callId 文件；route/correction 用 inputSha+版本目录 | `client.py:202-234`、`stage_read.py:77-95`、`text_call.py:55-102` | `--resume` 语义不可推理；C++ 必须收敛为"一个内容寻址缓存 + 一个调用账本" |
| A-02 | P1 | **重试成功的调用在 resume 时重复付费**：落盘 payload 含 repair 追加文本，回放比对 payload 全等必然 miss | `client.py:112-114`、`:142-148`、`:221-227` | 违反 AGENTS 红线"已经付过钱的调用不许重复付"；C++ 的缓存键必须用**原始请求**而非最终 payload |
| A-03 | P1 | **路由重试耗尽后 usage 被丢弃**：`_make_failure` 显式忽略 usage | `route.py:178-182`、`text_call.py:156-157`、`ai_router.py:117-120`、`cli/route.py:65-76` | 两次付费调用不进账本，违反 RD-16"失败也计入预算" |
| A-04 | P1 | **全局事实失败丢 usage**：`(ProviderError, ValueError)` 一律返回 `{}` | `global_facts.py:141-142`、`:172-173` | 骨架/调号失败调用已付费但不记账；结构读失败路径同理（`structure.py:196-197`）返回已收 usage，**不一致** |
| A-05 | P1 | **caps 6 个字段零消费**：`supports_vision/image_token_rule/max_side_px/supported_formats/supports_detail_param/peak_hours` | `caps.py:14-25`；`code-review-2026-11-10.md:20` | `max_side_px` 不生效（极高系统裁片可能被 API 拒）；`detail` 硬编码 `original`（`client.py:83`） |
| A-06 | P1 | **异常分类过粗**：所有 `requests.RequestException` 当 5xx 重试 5 次，含证书/DNS 这类永久错误；总超时固定 300s | `client.py:122-128`、`:34` | 永久错误白等 ~30s×5；C++ 需按 errno/状态分类 |
| A-07 | P1 | **GP5 只有一条实现且 verify 不比时值合计**：`tie` 从不写出、techniques 静默丢弃、无调弦升序 | `writer.py:228-238`、`:278-323` | 字节兼容与语义覆盖没有第二把尺子（靠 audit，而 audit 可 skipped） |
| A-08 | P1 | **prompt 与 schema 双源**（spec 自己也要求 schema-as-code） | `prompts/correction.md:9-14` vs `correction.py:49-66`；`spec-v3.md:370` | 文案改错 = 付费重试；历史 R-04/R-05 即此类 |
| A-09 | P2 | **writer warning 到不了用户**：`warnings()` 产出"已按 4/4 写出"但 `build.written` 不带 | `writer.py:151-156`、`stage_output.py:58-59`；`code-review-2026-11-10.md:104` | 缺失拍号这类退化静默 |
| A-10 | P2 | **`cnyActual` 名不副实**：`_actual_cost` 恒按峰价，`is_peak` 生产零调用 | `budget.py:44-49`；`code-review-2026-11-10.md:105` | 谷时也按峰价上报，对账口径误导 |
| A-11 | P1 | **cp936 的 500 字截断是"字符"不是"字节"**：Python 按字符切安全 | `schema.py:84`、`vision_retry.py:93`、`client.py:199` | C++ 按字节截断会切碎 UTF-8/GBK 码点，须按码点边界切 |
| A-12 | P2 | **裁片规划的 `pitch` 参数恒为 1.0**：`_split_groups` 的像素估算里 `pitch*pitch` 是死参数 | `crop_plan.py:65-85`、`:134` | 移植时可删；不影响产物 |
| A-13 | P2 | **Stub 与生产落盘格式不对称**：Stub 读 `<dir>/<callId>.resp.json` 的 `content`，生产 resp 只有 `raw`（靠 fallback 抠） | `client.py:295-301`、`:228-229` | 两套 fixture 布局，C++ 应统一成"envelope + body"一种 |
| A-14 | P2 | **eval 指标与 spec 不符**：实现 4 个（对齐/弦品/音高/拍和），spec §9.2 列 8 个 | `eval/score.py:1-7`；`code-review-2026-11-10.md:92` | 重写后评测门要先定指标集再写代码 |
| A-15 | P2 | **HTML/JSON 层的 Python 特性**：`json.loads` 后靠 pydantic；`Decimal` 金额；无 JSON schema 文档 | `schema.py:71-84`、`client.py:170-182` | C++ 需自建 schema 校验或依赖生成式代码 |
| A-16 | P0 | **提示词"稳定前缀"被版本号污染**：`{{promptVersion}}` 在模板里，版本一升前缀字节就变 | `system.md:18`、`read.py:32-34` | 版本升级必然 cache miss 一次；C++ 设计时把版本放**后缀**或放请求元数据 |

## 9. 给新 C++ 架构的输入（建议清单）

**9.1 HTTP / JSON 选型**
- libcurl（easy + share）做 HTTP，nlohmann/json 做 JSON；`curl_global_init` 在 `main` 开头、
  `curl_easy_cleanup` 在退出；连接复用靠 `CURLOPT_SHARE` + `CURLOPT_TCP_KEEPALIVE`。
- 超时拆三个：`CURLOPT_CONNECTTIMEOUT_MS=10'000`、`CURLOPT_TIMEOUT_MS=300'000`、
  `CURLOPT_LOW_SPEED_LIMIT` 防挂死；比旧版单个 300s 更可控（A-06）。
- 禁止 stream 解析（旧版非流式）；响应体上限 32MB 防失控。
- base64 用 `EVP_EncodeBlock` 或自写查表，**不要**为每次调用重建 32MB 字符串；图片字节直接从裁片
  内存 buffer 拼接。
- JSON 数字：金额**绝不用 double**；请求/响应 JSON 保留原始整数。

**9.2 provider 抽象**
- `struct Capabilities { std::string name, model; bool supports_vision; std::string image_token_rule;
  int max_side_px, max_images_per_request; size_t max_image_bytes; std::vector<std::string> formats;
  bool json_mode, detail_param, thinking_toggle; int max_concurrency; PriceTable pricing, peak;
  std::string peak_hours; int retry_empty, retry_http; }`——字段与 `caps.py:10-28` 一一对应，
  缺项由构造校验（`std::optional` 不要用在这里，宁可编译期/启动期报错）。
- `class Provider { virtual const Capabilities& caps() const; virtual Result<VisionResponse, ProviderError>
  read(const VisionRequest&) = 0; }`；**厂商字面量只允许出现在 `providers/deepseek_flash/` 与
  `configs/providers/*.toml`**，用 CMake 的目录+`grep` 测试强制（替代 `tests/test_layers.py`）。
- `VisionRequest` 把 `prefix`/`suffix` 拆成两个字段（A-16）：版本号放 `suffix` 或独立字段；
  request 里带 `prompt_version`、`schema_version`、`call_id`。
- 重试策略独立成 `RetryPolicy`（从 caps 读次数），`classify(status, curl_code) -> {Retry, Fatal, Auth}`
  ——401/403 单独一档，永久网络错误（CURLE_SSL_*、CURLE_COULDNT_RESOLVE_HOST）不重试。
- `min(cfg, caps)` 在 `Provider` 构造处一次性夹紧（并发、图片字节上限、单请求图数），
  运行时不再判断；未消费的 caps 字段**要么接线要么删**（A-05）。

**9.3 AI service（route / correction）**
- 独立模块 `ai/`：`RouteService::decide(PageProfile) -> Result<RouteDecision, AiError>` 与
  `CorrectionService::correct(CorrectionFacts) -> Result<std::vector<Correction>, AiError>`；
  两者只吃 POD，**不含 image 字段**（类型系统强制"不送图"），调用 provider 时用无图重载。
- 闭集：`enum class OpId` 从 `OperationRegistry` 表生成（11 个），correction 的 `field` 用枚举 +
  值域校验函数；JSON 反序列化后**先查闭集再采纳**，与旧版 `_parse_closed` 同序（`route.py:163-169`）。
- 失败语义固定为 `Result`：`AiError{code, message, attempts, usages[]}`，**任何失败都必须把已发生
  usage 交给成本账本**（修 A-03/A-04）；上层只做"回落默认 + warning"，不阻断。
- 缓存键 = `sha256(input_sha256 ‖ version ‖ schema_version ‖ model)`，**不含最终 payload**（修 A-02）；
  缓存条目存"原始请求键 + 响应 + usage"，一次调用只允许一次计费。

**9.4 成本账本（整数微元）**
- 内部单位：**微元（1e-6 元）int64**；`pricing` 存"微元/百万 token"整数：
  miss `1'000'000`、hit `20'000`、out `4'000'000`（对应 1.0/0.02/4.0 元，`caps.py:23`），
  peak 翻倍 `2'000'000/40'000/8'000'000`。
- `cost = (miss*miss_price + hit*hit_price + out*out_price + 500'000) / 1'000'000`（half-up），
  **全整数，无浮点**；上报时再格式化成 4 位小数（`"%lld.%04lld"`）。
- 预算 `cny_per_8measures = 15'000` 微元（0.0150 元）；`per8 = cost * 8 / measures` 用整数除法 +
  显式舍入；累计上限 `budget * ceil(measures/8)`。
- `CostLedger` 接口：`charge(label, stage, usage) -> std::optional<BlockCode>`；单次闸与累计闸分离；
  **所有失败路径也必须 charge**；`peak_actual` 单独字段并按 `is_peak(now)` 判定（修 A-10）。
- 账本落盘为 append-only JSONL（`cost.jsonl`），`metrics.json` 只做汇总，便于对账与断点续跑。

**9.5 prompt registry**
- 单一真相：`prompts/<name>.md` 只存**正文**，版本在 `prompts/versions.toml`；
  CMake 用脚本把 `(name, version, sha256, text)` 生成 `prompts_generated.cpp` 编进二进制
  （避免运行期路径/编码问题），生成时校验 sha 与 toml 一致，不一致编译失败。
- 前缀/后缀分离：模板文件只允许一个变量占位 `{{suffix}}`（或干脆不占位），**版本号不进前缀**（A-16）；
  一条测试断言"同一版本前缀 sha256 与 golden 相等"。
- 换 prompt 版本 = 改 toml + 重生成 + golden 更新，三个动作绑在一个脚本里；测试检查
  每个注册模板都被引用、且无模板含真值/指标字样（沿用 `test_prompts.py` 的三条断言）。
- 把 schema 从 prompt 里"派生"：用 C++ 的 schema 结构生成"字段表"片段注入 prompt，
  避免手写两份（A-08，spec §2.3.1 的原始要求）。

**9.6 GP5 sidecar 协议（阶段性方案）**
- 进程：`aiaomr-gp5-sidecar`（Python + PyGuitarPro），由主进程 `spawn`，**不联网、不读 `calls/`/`crops/`**。
- 传输：stdin 一行 JSON 请求，stdout 一行 JSON 响应，stderr 只放日志（与主进程 stdout 事件流隔离）。
  ```json
  {"protocol":1,"cmd":"write","irPath":"/tmp/ir.json","outPath":"/out/x.gp5","encoding":"cp936"}
  {"protocol":1,"ok":true,"bytes":6633,"measures":102,"roundtrip":"OK","warnings":[]}
  {"protocol":1,"ok":false,"code":"E_BUILD_VALIDATE","details":["title 无法用 cp936 编码"]}
  ```
  IR 走文件路径而不是 stdin（避免大 JSON 管道阻塞）；sidecar **只写 `<outPath>.tmp`**，
  由主进程 `fsync + rename` 完成原子提交（跨进程也满足"先临时文件再改名"红线）。
- 错误码只用 spec §3.3 那 3 个写出码：`E_BUILD_VALIDATE`/`E_BUILD_ROUNDTRIP`/`E_AUDIT`；
  超时 60s，超时/非零退出/无法解析 stdout 一律折成 `E_BUILD_ROUNDTRIP` 并带 stderr 尾部 200 字。
- 握手：启动先发 `{"cmd":"version"}`，校验 `protocol` 与 PyGuitarPro 版本；不匹配直接降级为
  "不写出 + 明确错误"，不要"尽力而为"。
- 幂等：同一 IR + 同一 sidecar 版本必须产出**字节相同**的文件（测试用 sha256 断言）；
  入口带 `--encoding cp936` 固定，禁止依赖 locale。
- 审计仍是独立路径：`audit` 调 `node tools/audit.mjs`，不可用即 skipped（沿用旧语义），
  但**不得**因为 skipped 就跳过 `roundtrip`。

**9.7 原生 writer 的替换接口**
- 先定义与 sidecar 完全同构的 C++ 接口，让两条实现可互换：
  ```cpp
  struct Report { std::string path; size_t bytes; int measures; std::string roundtrip;
                  std::vector<std::string> warnings; };
  class IGp5Writer {
    virtual std::vector<Diag> validate(const IR&) const = 0;
    virtual std::vector<std::byte> build(const IR&) = 0;      // 纯函数，不写盘
    virtual std::vector<Diag> verify(const IR&, std::span<const std::byte>) const = 0;
  };
  ```
  `SidecarGp5Writer` 与 `NativeGp5Writer` 都实现它；上层只依赖 `IGp5Writer`，
  因此"先 sidecar、后原生"只是换一个工厂，不改 CLI/装配。
- 迁移门：先做**字节 golden**——对 `corpus/truth/` 四首 + 合成 IR 样本，sidecar 产出 `.gp5` 存 sha256；
  原生 writer 的目标是"sha256 相同"，做不到就退而求其次"alphaTab audit 的
  `pitchMismatch/barErrors` 相同且 ir.json 往返一致"，并在报告里写明差异。
- 弦号换算只保留一处：`gpString = stringCount - irString + 1`，放在 writer 的一个函数里，
  并用一条测试从 IR 造 4/5/6 弦样本扫全部 (string, fret) 组合（旧版只有
  `test_string_mapping_happens_only_here` 一条，`tests/writers/test_gp5.py`）。
- cp936：C++ 侧用 `WideCharToMultiByte(936)`（Windows）/libiconv（其它平台），
  失败即 `E_BUILD_VALIDATE`；**禁止**替换成 '?'；写出前对 `title/artist/tabber` 逐个试编。

**9.8 明确丢弃**
`rhythm_review.py`（实验线，spec §2.4 明写不进主链）；`cli/reread.py` 旧盲读链（已删）；
`_ticks`/`load_cached_route`/`_FIELDS` 等零调用物（`code-review-2026-11-10.md:29-37`）；
pydantic 的 `extra="ignore"` 宽松语义（C++ 侧应默认"未知字段即错误"，只对厂商响应保留忽略）。

**9.9 必须保留的"契约资产"**
四道闸的顺序与失败处理；失败即默认（AI 只影响"怎么走/改哪个符号"）；机器值优先于 AI 修正；
报价口径（人民币/8 小节、谷价、四位小数、比较一律换谷价）；`calls/` 落盘字段（V-08）；
`Writer` 三步 + 临时文件改名；审计不可用只 skipped 不失败；事件流里
`route.proposed`/`route.decided`/`write.build`/`audit.result` 的字段形状。
