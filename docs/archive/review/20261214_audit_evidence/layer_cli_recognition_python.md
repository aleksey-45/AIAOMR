# CLI / recognition / common / Python 工具链 只读审计

> 审计员：cli-audit（task-5）；日期：2026-12-14；**只读**（未改仓库源码；仅本文件与 `build/tmp/audit/probes/cli/` 下 probe 产物；未跑构建/真实网络/git 写操作）。
> 所有结论以当前工作区源码回读为准；"已验证"= 实跑 CLI/脚本或直接读源码行；"潜在"= 当前语料未触发但代码路径成立。

## 0. 范围与实跑证据

- 覆盖：`src/cli`（3482 行）、`src/recognition`（1747 行 + prompts）、`src/common`（1075 行 + `include/aiaomr/common/api.hpp` 276 行）、`python/aiaomr_assess`（8935 行）、`tools/`（5647 行，重点 assessment/perf/checkers）。
- 实跑（读只读脚本 + 单页 CLI probe，产物仅 `build/tmp/audit/probes/cli/` 与 `build/tmp/audit/probes/lead/`）：
  - `python tools/check_layers.py --verbose` → `ok: 409 个源文件…通过`（exit 0）。
  - `python tools/check_spec_counts.py` → `thresholds=114 groups=8 config_options=2 runtime_only=4 keys=24`，两组断言 ok，PASS（exit 0）。
  - `python tools/check_config_defaults.py --quiet` → `checked=53 ok=52 drift=0 skip=1 spec_covered=21/53`，PASS（exit 0）；`skeleton.toml spec_covered=2/24`、`measure.toml 0/9`，stderr 有两条 "未找到匹配的『默认』表格"。
  - `python tools/assessment/check_units.py` → `dev-only=4, ready=5`（P/kletka night_dancer old_man_and_sea staff_gallery、V/hanabi ready）。
  - 关键 probe（`build/ninja/src/cli/aiaomr.exe`，`--class`/`--provider` 见正文）：stub fallback、非法 provider+class、`--dump-level/--review-level/--until/--class/--rows` 退出码、`--dump --dump-level json` 实产物、`--until purify --review` 实产物。
- 未覆盖：未跑 ctest/pytest 全量、未跑 assessment/benchmark 全链路、未逐行读完 parity_report_lib/webui/`check_config_defaults_lib` 内部；`archive/` 仅只读确认存在。

## 1. 编排链与职责（当前真实链路）

```
main → run_cli(options.cpp)
 ├─ load_merged_config(config.cpp): 读 CWD 相对 configs/{recognition,purify,skeleton,measure}.toml + --config(顶层段替换) → 未知键校验
 ├─ run_command(pipeline.cpp): 校验 --until/--class → collect_images(自然序/多文件保序) → song/review_root 清理 → emit run.started
 ├─ recognition+purify(pipeline_stages.cpp): 逐页 decode→recognize(按图 sha 缓存)→(仅 --class 精确 "P" 时)流式 purify_append；否则批量 purify
 │    ├─ recognition: api.cpp 编排；class_hint 直通 / stub / deepseek(request_builder→transport_curl, 重试/schema 解析) → ImageProfile
 │    └─ dump_layer_both: dump_root/<stage>/ 与 review_root/<group>/<song>/json/ 双写
 ├─ skeleton → staff(pipeline_measure_stages.cpp)：staff 逐格并行→complete_cross_measure_connectors
 ├─ measure：逐格并行 read_measure→read_rests→(dump||review 时)audit_measure；按格序回填 cells/audit/事件
 └─ --until write：assemble_layout → native gp5 → review 复制 gp5 → writers dump → write.done/run.finished
Python: run_assessment.py→aiaomr_assess.cli.cli.main → discover/--set/--case → _prepare_{skeleton,measure}(expected+truth 对账) →
  每 unit 调 CLI(--class=unit.cls --provider stub 永不触发 AI) → 解析 --json 事件 + 读 dump JSON → evaluate_* → report.json/md + review 目录 + index.json
```

- Python 评估职责：`cli/*` 编排/取证/检查；`skeleton|measure|staff/*` 读 dump、按 expected/truth 算门与记录项；`report/*` 渲染；`harness/*` 是独立 audit/stitch truth 评测（输入布局 `<root>/<unit>/dump`，与 assessment 的 `<out>/<class>/<id>/dump` **不同**，只能 `--dump-override` 桥接：harness_report.py:25-35、harness_cli.py:19-21）。
- recognition 提示词：`prompts/classify.md`（稳定 prefix）+ `suffix.md`（可变后缀）+ `versions.toml`；store.cpp 校验 prefix sha/schema 版本，suffix 只校验语法。
- common：值类型/Result/Error/Image/Rect/JSON/配置读取/sha256/dump + **人工审核图 ReviewItem/ReviewPage/ReviewDoc/write_review**（common/api.hpp:230-264）。

## 2. 已确认问题（按严重度）

### P0-1 CLI 的 `--provider stub` 默认离线回放在 CLI/assessment 中不可达
- `RecognizeOptions.stub_path` 默认空；`load_stub_response` 空即失败（transport_stub.cpp:49-55）；CLI 无 `--stub-path` 项（options.cpp:104-162），`recognition` 配置 schema 无该键（config.cpp:43-45），`recognition::load_options` 不读它（recognition/config.cpp:16-33）。
- 实测 auto+stub：`recognition.done {"class":"P","confidence":0.0,"provider":"fallback","rows":[]}`，stderr `stub response path is not configured`，随后按 P 继续；即默认离线模式实际是"fallback P"，不是 fixture 回放。
- assessment 永远传 `--class unit.cls`（cli_run.py:59），`--provider stub` 只是陪跑（cli_run.py:61），且 `class_match` 检查与 `--class` 形成**恒真断言**（cli_pages.py:223-224）；recognition AI/stub/缓存链在评估中零覆盖（cli_notes.py:31 自认）。
- 建议：`--provider stub` 缺 stub_path 应报参数错误而非静默 fallback；为 CLI 增加 stub 目录配置/参数；assessment 增加至少 1 个 auto-class stub 单元或改用 manifest truth 回放。

### P0-2 退出码与参数校验四分五裂（与 outline §3「0/1/2/3」不符）
- 实测：`--dump-level nonsense`→2、`--review-level nonsense`→2（options.cpp:187-197）；`--until nonsense`→1、`--class nonsense`→1、`--rows bad`→1（pipeline.cpp:32-43 + events.cpp:26-29）；缺 `--out`→**106**、未知选项→**109**（CLI11_PARSE 直出，options.cpp:183）；无子命令→3（options.cpp:208-209）。
- `--strings 13`/`--fret-count -1`（options.cpp:112,160）无范围校验，直到识别 validate_profile 才报 E_INPUT→1；`--config` 缺文件→E_CONFIG_ERROR→1（config.cpp:171-176）。
- 关键：`--review-group` 帮助写 `single|P|V|S` 但**不校验**（pipeline.cpp:135-136、options.hpp:37），且先执行 `fs::remove_all(review_root / review_group / song)`（pipeline.cpp:73-77）——`--review-group ..` / 含 `..` 可删除 review_root 外目录。Python 的 `_clean(review_root)` 同样无白名单保护（cli.py:348、cli_run.py:108-110）。
- 建议：参数错误统一 exit 3（含 CLI11 映射），业务/IO 错误 1/2；review-group 白名单 + 禁止跳目录；删除前校验 resolved 路径在 review_root 下。

### P1-1 业务判断泄漏进 CLI + 配置多源静默覆盖
- `prepare_purify_options`（pipeline_stages.cpp:59-124）在 CLI 里做类策略：V 默认强开 stitch_gaps/clean_video_ui/system_stitch（:75-79）、P 强设 enable_denoise=false 与 min_deskew_deg≥2.0（:112-118）、P/V/S 输入/页长边 8192/5120（:103-105）、`options.stitch_domain` 按 `--stitch-domain` 默认值强制覆盖 config（:68-74，配置项永远不生效）；`detect_systems` 注释称"配置里逐类打开也算数"（:80-83），但 purify/config.cpp 与 CLI schema 均无该键（config.cpp:48-59）。
- 注释称 `input_max_side_px/page_max_side_px` "或 config 同名键优先"（pipeline_stages.cpp:94-96），但 purify/config.cpp 不读、CLI schema 也不允许；help 写 "V/S 4096"（options.cpp:148,150）实际 5120，api.hpp 注释写 0=4096（purify/api.hpp）。
- 配置加载：`configs/*.toml` 为 CWD 相对路径，缺失静默跳过（config.cpp:156-161）；合并按**顶层段整段替换**（config.cpp:167-179），`--config` 只写一个子键会把该段其它键回退 struct 默认；无"来源标注/最终生效值"可诊断输出。
- 其它 CLI 内规则：多小节/无 TAB 行的 measure 读取契约（measure_cells.cpp:24-30）、cell 失败 warning 码与"整格失败不进 measure.json"（cell_failure.hpp:13-22、pipeline_measure_stages.cpp:248-262）、strict 装配拦截与 lossy 合并（write_stage.cpp:40-58）、metadata 缺省 title（pipeline_measure_stages.cpp:351）。部分已在 outline 授权，但 `tab_row_missing`/`audit_skipped` 等口径属业务契约，宜下沉到 measure 层 API。
- 建议：把类默认/策略移入各层 config 或 options 默认值；CLI 只做显式覆盖与"来源/生效值"日志；配置解析改为深合并并对 base 缺失给出 warning。

### P1-2 dump/review/annotations/index 三套产出口径漂移
- **review 注释/spec ≠ 实际**：`manual_review.md:72-76,101-105` 与 `manual_review_spec.md:291-293` 承诺 purify 图画 mask/内容框、kind 枚举固定；实际 CLI 的 purify review 只加 seam（review_page_build.cpp:263-268），实测 `--until purify --review` 的 `json/annotations.purify.review.json`：`layer=measure, items=0`；而 `--dump` 路径 purify 自己又写一份 `dump/purify/annotations.json`（layer=purify，含 row_label/system/crop/mask/seam，purify/evidence/dump.cpp:105-181）。两套 builder/命名/内容并存，review 丢掉了 dump 里的 mask/system 标注。
- **layer 字段**：`review_stage_info` 把 purify/skeleton 的 layer 映射成 `measure`（review_index.cpp:70-83），与 spec `manual_review.md:147` 示例 `layer=purify` 和 manual_review_spec:278 枚举冲突；实测 purify review 确实 `layer=measure`。
- **items schema 漂移**：实测 kletka `annotations.measure.review.json` 1783 items 含 `signature_clef/signature_key/signature_time`（各 17/17/1）、`staff_ellipse`、`staff_line` 等；spec 枚举（manual_review_spec.md:291-293）无这些 kind，反而已删除的 `head/stem/dot/note_mapping` 仍在；spec 写 `label` 必填非空（:285）与 `id/page/system/measure` 等字段，实际 write_review 只写 image/kind/bbox/scale/color/label(+confidence/reason)（common/review_annotations.cpp:36-51），大量 label 为空。`signature_*` 未进 items.cpp 分派（items.cpp:142-146 只认精确 `"signature"`），注释"按真实框画"（review_page_build.cpp:56）实际只画文字、无框——属可复核的注释/实现漂移。
- **index 双份且互相矛盾**：C++ 写 `review_root/<group>/index.json`（review_index_root = review_root/group，pipeline.cpp:96、review_index.cpp:108-123），Python 另写 `review_root/index.json`（cli_prepare.py:158-196），且 Python 用**硬编码 stages**（:182-184）`setdefault`，不读 C++ 的 stages。实测：`P/index.json` kletka=`recognition,purify,skeleton,staff,measure,write`，根 `index.json` 同单元=`recognition,purify,skeleton,measure`（缺 staff/write）；根 index 还残留 4 个 V 单元（`status=pass`），而 `report.json` 只有 5 个 P 单元、`units=5`，V 目录 mtime 16:10:18–50 早于 P 目录 16:10:52。说明"跑一次清空 review 根、只有本次产物"（manual_review.md:22-25）并不成立（`_clean` 失败/并发/索引合并仅增不删），且**无一致性校验**（report 与 index 可 split-brain）。
- **Python 与 CLI 重复写 review JSON**：CLI 的 `dump_layer_both` 已把 profile/skeleton/staff/measure/rests 写进 review `json/`（pipeline_stages.hpp:85-107）；Python 又 `copy_skeleton_review/copy_measure_review` + `_copy_if_absent`（cli_run.py:147-181、cli_measure.py:86/126），后者在 CLI 已写时静默跳过旧文件（stale 不报错）。
- **review_inspect**：`resolve_cell` 用 `ROOT / report.truth.path` 再 `json.loads`（review_inspect.py:87-104），但 measure 模式 truth.path 是 unit 相对 `truth/x.gp5`（expected/measure.json），skeleton 模式是 repo 相对 `.gp5`（truth.py:169,290-294），实测传入 repo 相对 .gp5 直接 `UnicodeDecodeError` traceback（exit 1），不是受控错误；mode=measure 时静默走"印刷号/第 N 格"兜底。
- 建议：单一 annotations builder/单一 review JSON 发布点（去掉 CLI/Python 二选一或明确优先级）；`layer` 按 stage 真实值；spec 与 kind 枚举由代码常量生成/测试守护；index 只保留一份（或明确根/分组关系）并校验 units 集合 == report units；`_clean` 失败必须 fail 或留 warning；review_inspect 解析 truth 按类型分支并捕获异常。

### P1-3 事件/指标口径问题
- outline §3 写事件 `run.started`、`stage.done`、`run.finished`（outline.md:254）；实际事件为 `recognition.done/purify.done/skeleton.started/skeleton.done/staff.done/measure.started/measure.done/write.started/write.done/review.render/run.failed`（无 `stage.done`）；Python 只消费 `run.finished/run.failed/skeleton.done/staff.done/write.done`。事件无 `schema_version`；`parse_events` 静默跳过非 JSON 行（cli_io.py:13-23）。
- **实测 `review.render` 在 `--review=false` 也发出**：`--dump --dump-level json` 时 purify dump 仍调用 `write_review` 渲染并计数（purify/evidence/dump.cpp:169-175、common/review_draw.cpp:15-38），`finish_event` 只看 `review_ms>0` 就发事件并写 `review_render_ms`（pipeline_stages.cpp:37-44）。实测 purify/skeleton/measure 三次 dump-only run 均出现 `review.render` 事件及 `review_render_ms/review_render_pages`——事件语义与"review=只给人看的审核图"口径不符，也与 dump 计时混在一起。
- `staff.done` 的 `timings_ms` 字段比 outline 多 `beams/flags`（pipeline_measure_stages.cpp:169-182 vs outline.md:255），且与 `counts/cells_ms` 同事件；outline 未同步。
- `--dump-level json` 名不副实：实测仍写 `dump/purify/page_001.purified.png`（约 300 ms 的 `dump` 阶段）与 `annotations.json`；原因同上是 `write_review` 在 `images=false` 时仍落 PNG（common/review_annotations.cpp:25-35），而 skeleton/measure 的 json 级确实不写裁片/整页（实测仅 JSON）。评估的 deterministic 第二跑及部分 staff/dev-only 路径正是 `dump_level="json"`（cli_measure.py:74、cli.py:145），这条"快路径"实际没省掉 purify PNG。
- `--dump-level` 单独使用（不加 `--dump`）完全无效且无提示（options.cpp:186 只认 `count("--dump")`）；`--measure-index` 只在 `--until staff` + `--review-level full` 生效（pipeline_measure_stages.cpp:126-146），`--until measure` 时静默忽略；Python/tools 无任何引用。
- 建议：事件表在代码里定义常量并在 outline/spec 同步；`review.render` 改名/仅在 `--review` 时计数（计数移出 common 全局原子，改由调用方计时）；`--dump-level json` 真只写 JSON；`--measure-index` 移到所有 final-stage 或给出 warning。

### P1-4 recognition 缓存键/重试/协议脆弱点
- **suffix 不参与版本/缓存**：只有 `classify.md` sha 被 versions.toml 校验（prompt/store.cpp:116-130），`suffix.md` 仅语法校验；缓存键只含 prefix `version`/`schema_version`/model/string_count/缩略图版本（cache.cpp:43-59）。改 suffix（宽高提示、page_index 等）不会失效缓存→静默读旧结果。且 `render_suffix(..., std::nullopt)`（client.cpp:67-68）使 `page_index` 永远缺省，suffix 的该段是死功能。
- **缓存存 Unknown**：deepseek 返回 Unknown 时 profile 合法并写缓存（recognition/api.cpp:263-281），CLI 随后以 E_LOW_CONFIDENCE 失败（pipeline_stages.cpp:241-246）；用户清缓存前永远失败。低置信/Unknown 建议不缓存或需显式 `--force`。
- **provider 校验顺序/绕过**：先 load prompt（:185）后校验 provider（:223）；`--class` 时直接跳过任何 provider 校验——实测 `--provider bogus --class P` exit 0、provider=class-hint。`--provider` 非法值应参数期校验。
- **缓存写非原子/共享 tmp**：固定 `key.tmp` + remove+rename（cache.cpp:194-210），并发同图会互相覆盖 tmp；无锁。`load_cached_profile` 的 `Result` 从不返回 Error（错误全变 miss，cache.cpp:156-175）——接口噪声。
- **协议**：`parse_chat_completion` 严格 `choices[0].message.content` 纯 JSON（client.cpp:14-40），不处理 markdown 代码围栏、`finish_reason=length` 截断、`content` 为数组/空；失败直接回落 P（api.cpp:245-254），审计日志只留摘要。重试无退避、无 `Retry-After`（client.cpp:83-121）；curl 无响应大小上限、无 UA（transport_curl.cpp:28-76）。
- **重复/漂移**：profile JSON 有两份实现：`cache.cpp:61-77` 与 `evidence/serialize.cpp:5-21`（字段一致但顺序/校验不同，cache 版本不要求 prompt_version）；`cache_key` 不覆盖 base_url/model 配置来源变更（env 切换端点会用旧缓存）。
- 建议：缓存键加 suffix 内容 hash（或由版本注册表同时守卫 suffix sha）；Unknown 不缓存；provider/--strings 参数期校验；缓存写用唯一 tmp+原子替换；补 markdown/finish_reason 处理用例；合并两份 profile 序列化。

### P1-5 common 边界/职责混杂（可读性）
- `include/aiaomr/common/api.hpp` 同时含：错误/Result、几何、JSON、配置 json_value、Warning、Image/编解码、sha256、DumpOptions、**ReviewItem/ReviewPage/ReviewDoc/write_review**、dump 精度契约。审核图是 CLI 专用表现层，却进公共头（并让所有层可依赖 review）；`kLineRowPadPx`（api.hpp:203）是谱线抹除算法常量也放公共头，与"common 只放值类型/Result/Error/Image/Rect/JSON"（AGENTS §3.1）不符。
- `ReviewItem.kind` 为字符串协议 + 多个按 kind 才有意义的 optional 字段（api.hpp:231-247），无枚举/无校验；渲染分派与构造分居 `common/review/items.cpp` 与 `cli/review/*`，已出现 `signature_*` 未分派（见 P1-2）。
- CLI 前向声明 common 内部 `detail::review_render_*`（pipeline_stages.cpp:22-25），用全局进程级原子累计（common/review_draw.cpp:15-16），跨 run 累积、无 reset；`common` 为 CLI 的计时服务。
- `write_review` 先写 PNG 后写 annotations，失败可能留半套（common/review_annotations.cpp:25-60）；`write_single_measure_review` 借 `write_review` 落盘后 `remove("annotations.json")`（review_page.cpp:91-93）——副作用式 API。JSON dump 多为非原子写（common/json.cpp:36-53），只有 gp5/缓存做了临时文件。
- 格式化存量漂移：`common/image.cpp:133` 与 `pipeline_stages.cpp:89` 有语句挤在 `{` 后一行；`check_format` 只查改动行，永不发现（见 P2-1）。
- 建议：把 review 类型/绘制移到 `cli/review`（或独立 `common/review` 非公共头）；review 计时由 CLI 用 StageTimings 包裹；items.cpp 对未知 kind 报错/告警而非静默；`write_review` 改为只出 PNG/JSON 可分别调用。

### P1-6 Python 评估口径/错误处理/真值
- **阈值静默回退 + 死配置**：`load_measure_thresholds` / `load_rest_thresholds` 缺文件/坏 TOML/缺 tomli 时静默回 DEFAULT（measure_dump.py:33-51、rests_dump.py:272-290）；`assessment/thresholds.toml` 的 `[recognition]/[purify]/[skeleton]/[writers]` 段**无任何消费者**（全仓 grep 仅 [measure] 的 tab_* 与 rest_* 被读），`[skeleton] measure_count_exact`、`[recognition] class_accuracy` 等是死门；`TAB_PAD_DEG=0.55`（rests_dump.py:38）复制 `configs/measure.toml tab_pad_deg` 与 C++ 值，改配置不会同步到 `_tab_clear_check`（rests_metrics.py:152）。
- **错误路径不一致**：主入口只包 `_prepare_*` 的 `_DataError`→exit 2（cli.py:365-374、cli_prepare.py:262-306）；run_unit 内 `staff.load_truth` 的 ValueError（staff.py:731-736）、`skeleton.load_dump/DumpError`、`measure.load_measure_dump/MeasureDumpError` 均未捕获（cli.py:156,162-163；cli_measure.py:59,65），会以 traceback 结束、无 report、exit 1，与文档"工具/数据错误=2"和"总写报告"冲突；`_formalize_result` 又把 gate fail 降级为 pass（cli_prepare.py:199-227），仅靠 `gate_status` 留痕。
- **检查/门洞**：
  - `preserve_input_pages` 允许重复帧换缺帧：inputs=3、pages=[0,0,1]、dropped_frames=1 时 `page_frames_complete`（cli_pages.py:123）与唯一性/页序均真——帧 2 实际缺失却通过。
  - `page_semantics` 的 `frame_order_checks` 对 V/S 允许 `frame_order_source: manifest` 直接放行文件名顺序检查（cli_pages.py:195-207）；`video_row` 只查来源可解析/在范围（:99-107）。
  - `run_purify_unit` 用 `all(bool(v) for v in checks.values() if not isinstance(v,list))`（cli_measure.py:244-245），dict/非空字符串恒真；`run_measure_unit` 的 `checks=dict(purify["checks"])` 重复赋值一次（:97 与 :111）。
  - `evaluate_measure` 只统计 expected 范围内的 cell（measure_eval.py:80-88,350-363）：expected 范围外的多检格**不计 fabrication/diff**（如 old_man 截断 scope 外整页）；`tab_column_order` 等为 record；`rests.json` 不参与 deterministic（`canonical_digest` 只 hash measure.json，measure_dump.py:181-190，rests_dump.py:67-68 已注明）。
  - `skeleton_dump.load_dump` 的 `wired` 靠"输出非空"推断接线（skeleton_dump.py:99-116）：合法"全空"会被判 pending，只命中一个 mark 就判 wired；`_scope_measures` 用前 N 格近似 printed_range（skeleton_metrics.py:19-25）；`structure_f1` 对 navigations 不做 in_scope 过滤（:164-169，当前 old_man navigations=null 未触发）。
  - `staff.evaluate` 默认 `accidental_bars=(60,66)`（staff.py:562-565，gallery 专用范围）；无 manifest 时静默用错范围；`hollow_matched` 用第二遍贪心匹配重算（:636-663），与 `_match_heads` 逻辑重复，改一处易漂移；`cell_to_bar` 等长时按顺序 zip（:109-124），长度不等时退回印刷号。
- **正确性/自洽**：`measure_truth_load` 多声部时把所有 voice 合并、跨 voice 维护 `last_note_by_string`（:296-367），tie_out 可能错连；只记 `multi_voice_measures` 警告，不影响 expected 计算。
- 建议：阈值缺失一律 fail 或 warning 并在 report 记 effective thresholds；清理死配置段；TAB_PAD_DEG 从 C++ 配置/one source 导出；所有 unit 运行包统一异常→error 状态+退出码 2；补上重复帧/缺帧、scope 外多检、rests 确定性门。

### P2-1 检查器与工具盲点（实跑+源码）
- `check_layers.py` 头部写"接 ctest label=health"（:1-15），但全仓 CMake/ctest **无任何引用**（grep 0 命中）；只扫 `src/`（:183-195）：`include/aiaomr/*/api.hpp` 不受行数/include 检查；`tests` 完全跳过 include 检查（:191-193）；MeasureCrop 合约是正则 `(crop|measure_crop|surface).field`（:64-66），别名/引用/结构化绑定可绕过；目录/平铺只统计 `.cpp/.hpp`。
- `check_format.py` 只跑 `git diff --base`（:42-64），**未跟踪的新 .cpp/.hpp 不检查**（对比 check_tidy 专门 `ls-files --others`，check_tidy.py:75-101）；无 ruff/black 检查；存量违规（image.cpp:133、pipeline_stages.cpp:89）永远不报；比较全文件 stdout（:100-110）对 clang-format 版本/换行敏感。
- `check_spec_counts.py` 打印 `config_options` 但不与 spec 断言（:115-128），只校验 skeleton 两组数字；key 计数按出现次数（重复键会虚增，:82-91）；不校验 config 键所在 section/子段与 api 归属。
- `check_tidy.py` 默认 report-only 永远 exit 0（:203-210），`--strict` 才门；`skipped` 仅当无 warning/error（:122），分析失败的归类依赖正则；`failed` 与 `errors` 重叠计入 status=error。
- `check_units.py` 只校验 unit 目录相对路径 ASCII（:80），不查 images/truth 相对路径 ASCII、`expected/`、`staff_truth` 文件存在、`stitch_domain`、expected/manifest sha；`eval_scope` 在 manifest 中存在（staff_gallery manifest）但全仓无消费者（dead metadata）。
- `check_gallery_heads_truth.py`/`check_gallery_accidentals_truth.py`/`gallery_time_sig_check.py`：默认 truth 指向**不入库**的 `archive/.../gallery/truth.json`（heads:82-84、acc:116-118、time_sig:30-39）；与 `assessment/P/bass/staff_gallery` 的 `staff_truth`（accidental_bars=[1,88]）重复且口径不同；key/spell/expected_signs 在 `staff.py:40-106`、heads:28-73、acc:32-102 有三份副本；`gallery_time_sig_check` 用 `signatures[first_measure-1]` 未防越界（:141-154），多出小节会 IndexError。
- `normalize_artifacts.py` 的 report 归一化与现 report schema 脱节：DROP_KEYS 无 `out_root/report_paths`（report.json 含绝对临时 out_root，cli.py:452），ZERO_KEYS 只查 duration_ms/durationMs（:26-31），不清 `timings_ms`、`measure_cell_ms`、`review_render_ms` 与 `stderr_tail` 里的 timings → 正常运行也会判 "normalized content changed"（:102-104）。
- `run_cli_matrix.py` 仅 4 个 case（:109-119），`bad_class` 还是重复传 `--class`；不覆盖退出码 2/3、非法参数、`--until write`/`--strict`、`--dump/review-level`；无入库 baseline（默认写 `build/tmp`，:193-199），矩阵不构成回归门。`benchmark.py`/`mem_timeline.py`/`run_perf.py` 各自硬编码 `build/ninja/...exe`（:35/:33/:36），不共用 `core.exe.default_exe()`；`run_perf` 仅采样 root 进程、`cpu_last` 取最后一次采样（run_perf.py:119-131），快进程可得 0；`benchmark` 硬编码 STAGES 与 default_exe 逻辑重复。
- `parity_report_lib/spec_constants.py` 把"当前生产阈值"连同 file:line 与 config 键写死（:14-89），其中 `configs/skeleton.toml:128-129`、`printed_glyph_*` 键已不存在（当前 skeleton.toml 仅 39 行、无该键）→ 报告引用失效；`parity_report.py:107-108` JSON 用 `ensure_ascii=False`，GBK 控制台可能 UnicodeEncodeError（cli/harness 已修成 ensure_ascii=True）。
- 一次性脚本仍在主线目录：`reanchor_audit_truth.py`（自述一次性、硬编码 UNIT_CLASS/路径，:1-50）、`truth_to_score_doc.py`（模块顶层 `import guitarpro`，:25）、`make_expected.py`（`_check_skeleton` 用 `unit/truth/<unit>.gp5`，与 cli 的 manifest.truth.path 解析不一致，:37-38；写 `expected/manifest.json` sha 但全仓无校验消费者，:142-153）。
- 建议：checkers 接入 ctest/CI 并列明覆盖范围；check_format 加未跟踪文件；check_layers 覆盖 include/ 与 python/tools 目录预算；clean 一次性脚本入 `tools/assessment/legacy/`；harness/spec 常量改为从代码/配置读取。

### P2-2 测试/基准与真实链路脱节
- `src/cli/tests` 无任何 `run_cli/run_command/options` 测试（仅 write_stage/write_command/paths/timing/config_defaults），退出码、事件、dump/review 布局、review-group 越界均无单测；`src/common/tests` 无 ReviewItem/write_review/annotations 测试；`src/cli/tests/review_relayout_geometry.py` 只覆盖重排几何。
- `config_defaults_test.cpp` 只测 toml==struct 默认与未知键（:53-120），不覆盖 `--config` 合并/覆盖、"config 键被 CLI 覆盖"、`--stitch-domain` 语义。
- C++ assessment 分支的 Python 测试较多（test_cli/test_measure_*/test_skeleton 等），但 recognition AI/stub/缓存、review annotations schema、report/index 一致性、检查器自身（checker 的 checker）无测试；`tools/` 无 pytest。
- 性能基准：`benchmark.py` 用 `aiaomr_assess --until measure` 子进程测墙钟但只 `max(pass)` 汇总（:232-236）；`run_perf.py` 用临时目录、`--mode plain` 不测 dump/review 成本，硬编码 6 个 case；三条工具（benchmark/run_perf/mem_timeline）指标口径/产物格式各一套，未共享采集层。
- 建议：给 `run_command` 抽可注入 IO 的入口补参数/退出码表驱动测试；给 review 输出加 golden（annotations schema/kind/items 数、index/report 一致性）；checker 自身加自测（构造违规 fixture 断言必报）。

## 3. 优化与简化机会（依据→收益→风险）

| # | 机会 | 依据 | 收益 | 风险 |
|---|---|---|---|---|
| 1 | 统一参数错误 exit 3（含 CLI11 映射），参数期校验 provider/strings/review-group | P0-2 实测 1/2/3/106/109 并存 | 脚本/GUI 可依赖；消除删除越界 | 旧脚本若依赖 2/106 需同步文档；低 |
| 2 | `--dump-level json` 真只写 JSON（`write_review` 增加 images 开关或 purify dump 分 JSON/图两步） | P1-3 实测 json 仍写 purified.png，dump≈300ms | deterministic 第二跑/评估快路径省大图写盘；契约一致 | 需核对依赖 purified.png 的检查/黄金图；中 |
| 3 | annotations 单一 builder + 单一 review JSON 发布点，spec 枚举由常量生成 | P1-2 三套口径 | 消除 layer/kind/字段漂移；review_inspect 稳定 | 会改 review 产物字节，需先冻结 golden；中 |
| 4 | 缓存键纳入 suffix hash，Unknown 不缓存，缓存原子写 | P1-4 | 改提示词不再静默复用；Unknown 可重试 | 旧缓存自然 miss（可接受）；低 |
| 5 | 把 review 类型/绘制移出 common 公共头；review 计时由 CLI 包裹 | P1-5 | common 回归基础职责；事件不再误发 | 涉及 include/构建目标调整，需同步 check_layers；中 |
| 6 | 阈值与配置错误显式化：缺失/解析失败 fail 或 warning，清理 thresholds 死段 | P1-6 | 门不可被默认值悄悄替换；减少假基线 | 可能暴露当前依赖默认的单元，需先标定；中 |
| 7 | 统一 exe 解析与 perf 采集层；benchmark/run_perf 共用 | P2-1 | 避免误跑旧二进制；基准可对比 | 改工具 CLI 参数面；低 |
| 8 | 删/归档一次性脚本与 archive 依赖检查；gallery 检查并入 staff_truth 门 | P2-1 | 减少重复逻辑与不可复现脚本 | 需保留 oracle 证据说明；低 |
| 9 | unit 运行统一异常边界（数据/工具→error+exit2+report），`_clean` 失败上报 | P1-6 | 失败可诊断、不 traceback/不误 pass | 需补错误路径测试；低 |
| 10 | report/index 一致性断言 + 清理 review 根失败即 fail | P1-2 实测 split-brain | 杜绝旧 review 混入/报告互斥 | 可能需要处理并发评估（锁/隔离 root）；中 |

## 4. 做得好的部分与重构红线

- 做得好：`Result<T>`/`Error` 与 `Abstain` 分离清晰（common/api.hpp:57-99、measure/api.hpp）；错误码命名统一；`--json` 事件 + stderr 日志分离，review 失败不阻断主流程（manual_review.md:31）；gp5 先写 `.tmp` 再改名；缓存损坏当 miss、不缓存失败（AI 失败）；prompt prefix sha 守卫 + schema 版本拒绝；config_defaults_test 守住 toml/struct 默认值；review stage 名单一表（review_index.hpp:12-27）；assessment 在跑前对账 expected/truth（提前 exit 2）；报告记录 exe sha256、truth/dump hash；offline 守卫 `AIAOMR_RECOGNITION_OFFLINE=1`；dump/review 分级思路正确（只是 json 级有漏写）。
- 红线（改前必须对齐）：不得改变 `measure.json/skeleton.json/staff.json/rests.json/annotations.*.json` 的稳定字段与门名（assessment/expected 依赖）；不得更改 `expected/` 冻结口径与 `truth_scope` 语义；不得让 AI/网络进入默认链路；不得改 `archive/`；不得批量格式化存量；review/annotations 改 schema 前先改 outline/manual_review_spec 并保留旧 golden；删除/移动 review 产物前先确认 Python 检查与新工具兼容。

## 5. 已过时/已修 vs 仍存在 & 未覆盖

- 仍存在（本轮实测/源码确认）：P0-1 stub 不可达；P0-2 退出码分裂与 review-group 未校验；P1-1 类策略/配置覆盖；P1-2 annotations/index/spec 漂移与 review_inspect 崩溃路径；P1-3 review.render 误发、json dump 仍写 PNG；P1-4 suffix 不入缓存键、Unknown 缓存、provider 绕过；P1-5 common 职责混杂与全局原子；P1-6 阈值静默/异常逃逸/检查洞；P2 检查器与工具脱节。
- 已过时/文档漂移（代码已前进或文档未同步）：outline §3 的 `stage.done` 事件名与 staff.done 字段表；`manual_review.md` §3 purify 的"内容框/UI 掩码"与 review spec 的 kind/label 枚举；`options.cpp:101` "M1: recognition + purify" 描述；help 里 V/S 4096 与实际 5120；`check_layers.py` "ctest health"；`parity_report_lib/spec_constants.py` 的 config 行号/键；`gallery_*` 检查被 staff_truth 取代但仍在主线；`normalize_artifacts` 相对当前 report schema 已失真；`purify_system_contract_spec`/`docs/architecture/assessment.md` 中 `check_units` 覆盖范围与 expected/manifest sha 校验未实现。
- 未覆盖/待后续：未执行 C++/Python 测试与全链路 assessment（因此未验证本轮改动是否有测试失败）；未核对 recognition 真实 deepseek 路径（无 key/无网络）；未逐文件审查 `parity_report_lib/{build,collect,metrics}`、`tools/webui`、`check_config_defaults_lib` 内部；`--until write`+`--review` 的 index 写入仅静态回读，未单独实跑。
