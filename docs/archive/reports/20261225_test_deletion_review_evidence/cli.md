# CLI 测试删除审阅（`src/cli/tests`）

## 1. 口径 / 范围 / 快照

- **角色**：只读测试审阅员。未修改/删除任何测试或源码，未构建、未运行测试、未做任何 git 操作；只写本报告。
- **范围**：`src/cli/tests` 下全部 C++ 测试，共 12 个含 `TEST_CASE` 的文件（`api/` 11 个 + `unit/paths_test.cpp`）。
  - `test_main.cpp` 只有 Catch main，0 cases；`review_relayout_geometry.py` 是 Python 脚本、`__pycache__/` 是缓存，均不在 C++ 审阅范围。
  - `paths_test.cpp` 混装 paths / review 安全 / provider / T11 rows 四个子域；本报告只判测试价值，不重做长文件拆解（按任务口径）。
- **快照**：2026-12-25 16:17 +08:00（行号以该快照为准）。
  - 合计 **41 cases / 2440 行 / 589 个 REQUIRE|CHECK 源码行**（`test_main.cpp` 另 5 行不计）。
  - **审阅开始后** `review_all_rows_test.cpp` 于 16:14:31 由 1 case 变为 2 cases（新增 task-17「非目标行 rests」回归，10026 字节）；已按新文件计入并保守保留。若之后还有人改动，行号/计数以本快照为准。
  - 快照 SHA256 前 8 位：`AF164223 a5_write_score_contract_test.cpp`；`7D3DF3A5 config_cli_test.cpp`；`0ECF46A0 config_merge_test.cpp`；`8E886FB1 config_schema_test.cpp`；`20CA4655 detect_systems_default_test.cpp`；`18EADAFC event_contract_test.cpp`；`87C36DF4 measure_stage_test.cpp`；`23DB0D4F purify_class_profile_test.cpp`；`0995FB91 review_all_rows_test.cpp`；`CA1C0096 review_publish_test.cpp`；`345AFAD2 write_stage_test.cpp`；`E8B9411F paths_test.cpp`。
  - 工作树有未提交改动且无 git 可对照，无法判断哪些测试/断言属于本轮新改；倾向保守，尤其不对新 task-17 及 12-24/12-25 刚改过的文件提整 case 删除。
- **标准**：AGENTS.md §2.1（测试只守真实行为、不测常量/默认值表/help 文案/纯 helper/内部中间步骤）、§2.7（没有它哪个已观察到的失败会回来）；外部口径沿用同目录 `principles.md`（Delta coverage、测行为不测实现、Lazy/Duplicate/Eager 气味；Fowler/Beck、Kent C. Dodds、Google Testing Blog、Practical Test Pyramid）。测试数量不是目标；删除建议必须同时回答：**断言什么、谁已覆盖、删后什么生产错误会漏检**。
- 统计口径：下文「断言行」指源码中的 `REQUIRE`/`CHECK` 行（循环/每行断言的运行时次数更多）；「行」为物理行，包含被删块中的注释/空行。

**cases 分布**：`paths_test.cpp` 12；`detect_systems_default_test.cpp` 5；`write_stage_test.cpp` 5；`config_merge_test.cpp` 3；`event_contract_test.cpp` 3；`review_publish_test.cpp` 3；`review_all_rows_test.cpp` 2；`measure_stage_test.cpp` 2；`purify_class_profile_test.cpp` 2；`a5_write_score_contract_test.cpp` 2；`config_cli_test.cpp` 1；`config_schema_test.cpp` 1。

---

## 2. 高置信可删 / 可精简

> 结论先行：高置信项全是**块内断言/片段**，共 **0 个整 TEST_CASE**，约 **−46 行 / −25 断言行**。CLI 套件经过前几轮清理后，剩余 case 大多已对应真实 CLI/事件/安全/写路径行为；不建议为凑 cases 数做整 case 删除。

| # | 位置（快照行号） | 测试/断言摘要与动作 | 类别 | 证据：删后谁覆盖 / 为什么零增量 | 风险与保留条件 | 预计减少 |
|---|---|---|---|---|---|---|
| H1 | `api/config_schema_test.cpp:22-36` | 删 `bad_purify` + `bad_skeleton` 两组：`cli::validate_config` 与 `purify::load_options` / `skeleton::load_options` 的「失败 + 消息逐字相等」断言；顺手可删无用的 purify/skeleton include。 | 重复分支（CLI loader parity） | `config_merge_test.cpp:146-163` 经 `load_merged_config_from`→`validate_config` 用**完全相同**的 `purify.clean.content_margin="wide"`；`config_merge_test.cpp:178-187` 用 `skeleton.lines.tab_spacing_ratio="wide"` 走同一路径。若 `validate_config` 漏调 purify/skeleton loader，`config_merge_test` 的 `REQUIRE_FALSE(merged.ok())` 会失败。两组无 CLI 独有增量。 | **低**。丢的仅是 CLI 错误与 purify/skeleton loader 错误的逐字相等；字段名/`expected number` 仍由 `config_merge` 锁。**保留** recognition、`measure.rests`、`measure` 三组（见 §4），不能删整文件。 | 0 case / −15 行 / −7 断言行 |
| H2 | `api/write_stage_test.cpp:111-116, 142-148` | 删 `resolve_write_tracks` 的「默认 target → 空选择」与「kIds 且 `track_ids` 为空 → E_WRITE」两个子块。 | 默认值 / 产品不可达的 helper 分支 | `write_stage.cpp:33-35` 是 target 默认返回值；产品两个调用点 `write_stage.cpp:91-97`、`pipeline_measure_stages.cpp:382-388` 都**只在 `mode != kTarget` 时调用** resolver，故 target 分支产品不可达。`parse_write_tracks` 对空文本直接报错（`rows.cpp:363-364`）、`kIds` 必有非空列表；`WriteTrackSelection` 默认就是 `kTarget`（`options.hpp:31-35`），`kIds+空表` 从 CLI 不可达。 | **低**。删的是纯枚举分派/不可达 guard；若未来新调用方直接用默认 selection，需在调用方测。**保留** all/ids 顺序与未知 id 报错（117-141），它们有真实产品路径。 | 0 case / −12 行 / −4 断言行 |
| H3 | `api/config_merge_test.cpp:67, 71-74, 80-82, 87-88` | 删默认值断言：`enable_denoise=true`、`max_pages=64`、`staff_bar_coverage=0.90`、`max_pixels=1200000`、`band_pad_deg=0.5`、`min_overlap=0.05`、`max_deskew_deg=5.0`，以及 loaded-options 侧重复的 `min_overlap`/`enable_denoise`/`max_pages`/`staff_bar_coverage`。保留 64-65、68-69、78-79、85-86 等覆盖值断言；**66 可保留或用 `contains("min_overlap")` 取代**，作为「未覆盖的键仍在 JSON」的深合并证据。 | 默认值表 + 重复断言（Lazy/Duplicate） | 这些值逐字来自 `configs/*.toml` 且与 struct 默认相同（`include/aiaomr/purify/api.hpp:150-155`、`skeleton/api.hpp:166,359`、`recognition/api.hpp:58`、`measure/api.hpp:632`）；`check_config_defaults` 是 TOML/spec/code 三方默认值权威门禁。多数 raw/loaded 断言互相重复（80/81↔66/67、87/88↔72/71）；又因 TOML 默认与 struct 默认相同，若 loader 忽略某键回退 struct 默认仍会通过 → loaded 默认值断言并不防「loader 忽略键」。深合并仍由 `max_ui_cover=0.5` 与 `content_margin=0.03` 同子段保留、以及保留的 66 行证明。 | **低-中**。删后「未覆盖默认键在 JSON 中保留」需要 66 行；overlay 值→loader 的读取仍由 64-65/68-69/78-79/85-86 锁定。若团队额外重视「无 layer config 单测下，loader 读取某个未覆盖键」的映射，可只删 80-82/87-88 的重复 loaded 断言；门禁仍是 `check_config_defaults`。 | 0 case / −10 行 / −10 断言行（66 保留或改 contains，不增行） |
| H4 | `unit/paths_test.cpp:349-355` | 删 `common::legacy_rows(legacy.value()) == {staff,tab,number}` 与 `parse_rows("staff:bass,tab")` 的 flat 返回值断言（保留 334-348 的 legacy 解析断言）。 | 旧 parser 包装 / 重复底层行为 | `legacy_rows` 输出在 `recognition/tests/api/serialize_test.cpp:131,140` 与 `cache_test.cpp:260` 已覆盖；`parse_rows` 唯一消费者 `pipeline.cpp:37` 只看 `.has_value()`，返回值本身未使用（真正 RowPlan 由 `parse_row_plan` 进 options）。有效 `--rows` 仍经 `run_command` 验证：`detect_systems_default_test.cpp` T11 用例 2/4（及用例 5 的负例）会调用 `parse_rows`，若包装破坏新语法会在那里失败。 | **低**。删的是未被产品消费的返回值契约；若担心 `parse_rows` 变成死代码，可下一轮直接删该兼容包装（本轮不动）。 | 0 case / −7 行 / −2 断言行 |
| H5 | `api/config_merge_test.cpp:105-106` | 删与 `config_cli_test.cpp:58-59` 重复的两条提示文案断言：`required default config`、`repository root`。 | 文案重复 | 两处断言的是同一个 `with_default_context` 后缀（`config.cpp:43-47`）；CLI 输出侧 `config_cli_test.cpp:58-59` 仍在断言同样的两句，`config_merge_test.cpp:103-104` 仍断言 `E_CONFIG_ERROR` 与 `recognition.toml` 路径。错误码/路径才是行为契约，修复提示是 UX 文案。 | **很低**。只失去 loader 层（而非 CLI 层）对同一文案的重复锁。 | 0 case / −2 行 / −2 断言行 |

**高置信合计**：**0 cases / −46 行 / −25 断言行**（约占本套件行数 1.9%、断言源码行 4.2%）。
**执行注意**：H1 删后 `bad_*` 变量与 include 需一起清理，别留下 unused include；H3 若把 66 改成 `contains`，别把「默认值锁」带到别处。

---

## 3. 中置信 / 可精简（需定性或改写，不建议裸删）

| # | 位置（快照行号） | 摘要与建议动作 | 类别 | 证据/判断 | 风险 | 预计减少 |
|---|---|---|---|---|---|---|
| M1 | `api/review_publish_test.cpp:89-104` | `A9: dump-level eval…` 整 case。**优先改写**：跑一次 `--dump-level eval` 断言实际产物（无 staff/tab/整页图、有 JSON+measure crop）；如不投入改写，可整 case 删除（不补 E2E 时风险见右）。 | 内联谓词 / 枚举映射（实现镜像） | 只断言 `parse_dump_level("eval")`、`dump_level_name`、`dump_crop_images`/`dump_staff_tab_images` 布尔；`dump_crop_images` 等是 `pipeline_stages.hpp:70-76` 7 行谓词，未运行 CLI、未看任何落盘文件；标题「只保留 JSON + measure crop」并未被验证。`--dump-level eval` 是 assessment 常用路径（`tools/assessment/common.py` 等），**唯一**的 flag 语义保护就是这几条断言。 | **中**。直接删：若有人把 `dump_staff_tab_images` 的 `!= kEval` 反成 `==`，eval 会多写 staff/tab 子图，当前无其它测试抓（只影响 dump 体积/性能，不影响识别正确性）。反过来，若把谓词内联重构，现测试会编译失败而行为没变。故「改写为产物断言」最优；无改写预算时倾向**保留**而不是裸删。 | 若整删：−1 case / −16 行 / −8 断言行；若改写：净行数不一定降 |
| M2 | `api/detect_systems_default_test.cpp:113,116,119,120,123,125,126` | A1 的系统 JSON 细节断言：`schema_version==1`、`restacked==false`、`index==1`、`deg≈20`、rows lines 5/4、`missing_rows.empty()`；建议删除，保留 pages/systems 数、rows kind 和文件存在/字节一致。 | 重复下层序列化断言 | 这些字段在 `purify/tests/unit/restack_test.cpp:265-288`（schema/restacked/index/deg/missing_rows/rows lines）与 `purify/tests/api/purify_systems_api_test.cpp:171-202`（默认 detect_systems 的 system/rows/missing_rows）已有强断言；CLI 的独特增量是「不带 flag 也写 systems.json」「显式 flag 字节一致」「`--restack` 落 original/purified 文件」。 | **低-中**。删后 CLI 层不再重复锁 dump JSON 字段；若 purify serializer 与 CLI dump 配置错位（如 dump 传错选项），A1 的 pages/systems/rows kind 与文件存在仍能发现一部分；纯字段级回归由 purify 测。 | 0 case / −7 行 / −7 断言行 |
| M3 | `api/detect_systems_default_test.cpp:234-247`（及 245-246） | `T11 CLI: legacy --rows staff,tab,number…` 的前半 legacy 运行。安全精简：删 245-246（`row_plan.patterns.size()==1`、`rows.size()==3`，parser 已锁）。更彻底：删整段 legacy 运行（234-247），**保留 248-253 的 `--write-tracks` CLI 接受性**；若删整段需保留/加强退出码与 `run.failed` 的负例断言。 | 旧兼容 E2E 重复 parser 覆盖 | legacy comma→单 unbound pattern、16 行上限由 `paths_test.cpp:333-371` 覆盖；flat rows 投影由 T11 用例 2/3 与 recognition `serialize_test.cpp:134-141` 覆盖；有效 `--rows` 经 `run_command` 由 T11 用例 2 覆盖。本段唯一额外是 `number` kind 的 legacy 命令行到 `recognition.done` 的投影；其 parser/序列化均已在下层覆盖。 | **低-中**。整段删除后，CLI 对 legacy `staff,tab,number` 的接受性只能由 parser 单测 + 其它 `--rows` E2E 间接保证；`--write-tracks` 接受性必须保留（否则 CLI 该选项绑定无任何覆盖，见 §4）。 | 整段：−14 行 / −5 断言行；仅 245-246：−2 行 / −2 断言行 |
| M4 | `api/a5_write_score_contract_test.cpp:74-75, 88-89` | A5 首例中删除「`layout.document.navigations.size()==1`」「`layout.lossy_reasons.empty()`」与「`to_json` 文档 JSON 相等」三类断言；保留 `navigation_dropped` 首因/顺序、`empty_measure`、warning、strict 拒绝与字节/文件断言。 | 重复断言（装配层已有）+ 序列化重复 | `assemble/tests/unit/assemble_test.cpp:122-127` 已断言导航保留且装配不记 `navigation_dropped`/不写导航 warning；`to_json(document)` 相等与 `read_bytes(cli_out)==read_bytes(api_out)` 及 `cli_written.bytes==api_written.bytes` 重复（同文档同 writer）。A5 的**独有**价值是 GP7 写层 `navigation_dropped`（只此一处断言 code/message，gp7_test 未测导航）、abstain→`empty_measure`、CLI/API strict 一致——这些保留。 | **低**。仅删重复归因；若 assemble 的行为改动，assemble_test 会先失败。 | 0 case / −4 行 / −4 断言行 |
| M5 | `unit/paths_test.cpp:366-371` | legacy `--rows` 的 16/17 行边界：`joined(16)` 通过、`joined(17)` 失败且消息含 `16`。可删；或降为仅保留 parser 层 `parse_row_plan(joined(17))` 失败（不重测 common 语义）。 | 公共校验重复 | `recognition/tests/api/serialize_test.cpp:143-147` 已断言 16 行通过、17 行拒绝（经 `validate_row_plan`）；parser 自己的 `pattern.rows.size() >= kMaxRowsPerSystem` 预检（`rows.cpp:183-187`）被删后 common 校验仍会拒绝 17。唯一独有是 CLI 错误文案里的 `16`。 | **低**。如果保留产品错误消息中「16」的提示，这条仍有沟通价值；可保留，不属必删。 | 若整块删：−6 行 / −4 断言行 |
| M6 | `unit/paths_test.cpp:496-507, 520-524` | `--instruments` 的 keys/bass/violin 默认 staff 行逐行 kind/行序断言、bass 仅列 staff 不补 tab 断言。建议只删逐行 kind/行序（保留 498/506 隐式 track id、507 target、显式 stave 列表与文本语法/错误表）。 | 默认映射重复（下层已测） | 默认 staves 归一化在 `recognition/tests/api/serialize_test.cpp:361-416` 有完整覆盖（keys 2 staff、bass staff+tab、violin staff、bass staff-only 不补 tab）；`parse_instruments` 真正独有的只是文本语法/隐式 id/target/drop/错误前缀。 | **低**。删后若 parser 把默认 stave 列表填错，属 common 归一化回归会被 serialize_test 挡；若 parser 不再把省略 staves 交给 common 默认，仍由 `keys;bass;violin*` 的行数（5）和隐式 id 部分覆盖。可保留 495 行行数断言。 | 约 −10 行 / −10 断言行 |
| M7 | `unit/paths_test.cpp:432,434,435` | `--rows` 负例表里由 `common::validate_row_plan` 覆盖的 3 条：`staff*,staff*`（两 target）、`~staff*`（drop target）、`staff;@1.2:tab;@1.2:staff`（重复 binding）。可删条目；其余 parser 分支负例（空 token/pattern、未知 kind/instrument、保留乐器限制、绑定语法、track 保留词、尾随文本等）保留。 | 公共校验负例重复 | `recognition/tests/api/serialize_test.cpp:149-165` 已逐项覆盖两 target、drop target、重复 binding；这些条目的 parser 路径最终调用同一 `validate_row_plan`，且循环断言统一锁 `invalid --rows` 前缀，删几条不会损失 wrapper 行为。 | **低**。表里仍有 `tab*`（非 staff target，common 侧未单列）及其它 30+ 条；仅省几行。 | −3 行（循环断言行本身不按条目减少） |
| M8 | `api/detect_systems_default_test.cpp` T11 用例 2/3（183-188、222-223） | 可把逐行 `instrument/disposition` 细节（如 `vocal` drop、`bass` keep、`unknown`、无 `binding`）只留在 paths_test parser 与 recognition cache/serialize；E2E 保留 rows 数组/row_plan patterns/rows 数。 | 逐字段重复（Lazy） | parser 已断言这些字段（`paths_test.cpp:374-413`）；`cache_test.cpp:249-251` 已断言 AI 观察的 `instrument: unknown`、无 `track`、`target:false`。 | **低-中**。E2E 的增量是「CLI 参数→有效 RowPlan→recognition.done/profile dump」这条接线；若删过头只留计数，事件里字段丢失（如 disposition）可能漏。建议保留 1-2 个代表字段（如 first row drop + rows 数组），不要全删。 | 约 −6 行 / −6 断言行 |

**中置信合计**：若全部执行（含 M1 整删）约 **−1 case / −60 行**；其中 M3/M5/M6/M7/M8 是「看团队是否想要更薄」的次级裁剪，优先级低于 §2。M1 是唯一建议**先改写再删**的整 case 候选。

---

## 4. 明确保留、容易误删的项（及理由）

1. **`api/a5_write_score_contract_test.cpp` 两个 TEST_CASE 全留（48-151）。** 看似是 writers `write_score_test` 的重复，但：
   - GP7 写层 `navigation_dropped` 的 code/首因/message（`a5:77-78`）+ warning 排序（80-87）**全仓仅此一处**断言（gp7_test 无导航用例；assemble_test:126 只断言装配不记）；删掉就失去「GP7 丢弃导航但 assembler 保留」的唯一回归。
   - 第二例的 `abstain` → 空小节 → `empty_measure`（110-149）是 **Abstain 语义不猜拍/休止** 的唯一链路回归（assemble/writers 的 empty_measure 测试都是直接清空 beats，没有走 Abstain）。
   - CLI `write_score(..., strict)` 的拒绝/不落盘映射只有这里覆盖（write_stage_test 的 strict 用例走 `write_command` 另一条路径）。
   - 保留：字节等价、strict 错误码/文案、`navigation_dropped` 与 `empty_measure` 双源顺序。仅删 M4 的重复装配/序列化断言。
2. **`api/write_stage_test.cpp:50-101, 151-191` 全留。** 第 1 例是唯一断言产物是 ZIP `.gp`（`PK\x03\x04`，全仓仅此处的 magic assert；gp7_test 只按字符串找 GPIF）；`write_command` 的非 strict 有损 exit0 / strict exit2+不落盘是开发写命令行入口唯一覆盖；T19B e2e 是 GP7 `--write-tracks` 真实写出的唯一测试。`--write-tracks` 的 parser/映射测试只删 H2 两个不可达块，**保留 all/ids/unknown**（e2e 只组装出 1 轨，多轨顺序/未知 id 的 available 文本仍靠它）。
3. **`api/event_contract_test.cpp` 三例全留（56-221）。** 用户可见 JSON 事件契约：`schema_version`、`write.started/write.done` 字段集、`write.failed` 只发 `run.failed`（E_INPUT exit1）、`run.finished`/`review.render`/`review.write_failed` 顺序与 exit2。精确 `keys_of` 键集是声明的 event schema，不是实现细节；改字段属 breaking change，测试应红。上一轮已删「退出码常量表」，现存断言均走真实 `finish_event`/`write_command` 路径。
4. **`api/review_publish_test.cpp:44-87, 106-137` 全留。** review 写入/索引失败必须可见（E_TOOL + `review_errors`/exit2 的另一半在 event_contract），且「单小节 review 只写 PNG、不写平铺 annotations.json」是发布布局契约；`update_review_index` 的 index.json 内容是 review 产物唯一覆盖。只有 M1 的 dump-level 子域另议。
5. **`api/review_all_rows_test.cpp` 两例全留（112-243）。** review 渲染只有本套件覆盖（其它套件都不断言 `write_page_review`/`write_single_measure_review`）；task-8 是「每行用自己 row-local 符号 + `MeasureRow.box` 页面帧」的真实 bug 回归；**task-17 是 16:14 刚加的新测试**（非目标行 rests 用 crop.image 帧、目标行不重复），按「新测试保守」不删不改。其 `has_item` 精确 bbox 断言锁帧坐标，不能当 `equals` 样板删。
6. **`unit/paths_test.cpp:129-239` review root/清理安全两例全留。** 拒绝仓库根/语料目录/`..`/控制根外路径，且断言危险目标**未删任何文件**；这是安全拒绝与副作用边界，优于单纯白名单函数。两个 helper 有真实路径穿越/误删风险。Python `test_cli.py` 的 `_clean` 是另一套 assessment 清理实现，不是重复覆盖。
7. **`unit/paths_test.cpp:114-127` group 白名单保留。** `is_valid_review_group` 是安全路径第一道闸；虽然 `clean_review_unit` 的危险 group 负例覆盖了 `..`/`../P`/`/abs`/`""`/`p`，但**有效 `single|V|S` 的接受只在这里**（没有用这些 group 跑 run_cli 的测试），删整 case 可能放过「合法组被拒」。若要减，仅删与 clean 重复的 `".."`/`"../P"` 两个负例，保留 valid 与大小写/空白/traversal 代表。
8. **`unit/paths_test.cpp:333-458, 490-542` 行语法/--write-tracks/--instruments 的 parser 用例保留。** 这些是 CLI 外部输入的语法边界和负例（畸形拒绝是明确保留项）；`parse_row_plan`/`parse_instruments` 的 grammar 只有本文件覆盖。只按 H4/M5/M6/M7 做局部精简。`--instruments` 是较新语法（paths_test 12-24 mtime），默认保守。
9. **`unit/paths_test.cpp:246-329` provider/stub 校验保留。** 注释已说明坏参数→exit3 的真实 CLI 路径没有自动化测试，helper 语义是唯一覆盖；它锁 `stub` 缺路径/不存在/相对路径、CLI 覆盖 config、非法 provider、deepseek 不需 stub 等真实错误语义，不能因「helper 单测」删。若后续补真 CLI exit3 测试，也应保留 helper 分支测试或另评。
10. **`unit/paths_test.cpp:76-109` 输入排序保留。** `collect_images` 多文件保持给定顺序（V 帧序）是用户可见顺序；目录自然序是 page_1/page_10 排序契约；`natural_less` 的超长数字串断言防 `stoi/stoll` 溢出崩溃。虽然直接测 comparator 略偏 helper，但无等价覆盖替代前不删。
11. **`api/detect_systems_default_test.cpp:94-155, 157-283` 的 T11 E2E 核心保留。** 不带 `--detect-systems` 默认写 systems.json、显式 flag 字节一致、`--restack` 原页落盘是 CLI 独有；T11 用例 2/3 是「CLI `--rows` 覆盖 stub AI / 不传时采用 AI per-system plan」的唯一 `recognition.done`+profile dump 接线断言（recognition `cache_test` 只测层内 plan，不测 CLI 事件/dump）；只按 M2/M3/M8 修剪字段细节。
12. **`api/config_cli_test.cpp` 两个 SECTION 与 `api/config_merge_test.cpp` 的坏 TOML/未知键/坏类型/未知段/标量覆盖子段/部分合法后坏 全留（除 H3/H5）。** 它们是真实 CLI 入口的 exit1/E_CONFIG_ERROR、CLI11 重复 `--config` 接线、以及报错定位语义的唯一覆盖；`config_merge_test` 还是 purify/skeleton loaded-overlay（读覆盖值）的少数覆盖之一（layer config 单测此前已被删）。**不要因为“配置默认值/文案”整文件删。**
13. **`api/config_schema_test.cpp:38-59` 三组保留。** `recognition.max_side_px` 坏类型、`measure.rests.band_pad_deg` 坏类型（layer 侧 `rest_config_test` 有同输入，但 CLI 接线唯一）、`measure.top_pad_deg` 未知键：是 recognition loader 坏类型和 validate_config 调用 measure/rest loader 的唯一测试；删掉会让「CLI 漏校验识别/measure 配置」漏检。
14. **`api/purify_class_profile_test.cpp` 两例全留。** 是 A3「--config 显式键优先于 P/V/S 类画像」的唯一覆盖：`min_deskew_deg` 覆盖、`[purify]` 扁平写法、P 画像 min_deskew 2.0 只在例 1 的 `prepare` 路径；例 2 用 cfgA/cfgB 的 purified.png 字节差证明 `enable_denoise` 用户可观察，且默认 P==显式 false 是类画像回归。不要因「与例 2 重复」删例 1。
15. **`api/measure_stage_test.cpp` 两例全留。** 整格失败进 `measure.done`/`run.finished`/`cell_failures`、stderr 与 `measure_cell_ms` 计数，以及 dump 下 `measure.json`/`audit.json`/`rests.json` 的 audit 跳过/执行语义，均为 CLI 编排与事件映射独有；measure 层测不到这些事件分布。不要因「test 里直接造 skeleton/MeasureResult」判为 fixture 自检。
16. **`unit/paths_test.cpp:460-488` `parse_write_tracks` 的 target/all/ids/畸形负例保留。** CLI `--write-tracks` 语法唯一覆盖；映射/写出由 write_stage 覆盖，但 parser 的列表格式/重复/关键字/target 单词分支只有这里测。
17. **`api/event_contract_test.cpp` 的 `warnings.size()==1`（91 行）保留。** 这锁的是「旧单轨文档缺谱号→GP7 记 warning 但不算 lossy」的用户可见行为；不是默认值表。

---

## 5. 与其它套件的重复覆盖对照

| 行为 | 其它套件已有的强覆盖 | CLI 侧真正独特的增量（保留） | 本次结论 |
|---|---|---|---|
| 配置默认值/TOML/spec 一致 | `tools/check_config_defaults` health 门禁三方校验（TOML/spec/code）；`src/measure/tests/api/rest_config_test.cpp` 覆盖 rests 坏类型/未知键 | CLI 深合并/顺序/显式缺文件与坏 TOML、`run_cli` exit1、CLI11 重复 `--config`、validate_config 调各 loader | 删 H3 默认值断言、H5 文案；保留 config_cli/config_merge 错误语义 |
| config 错误语义（purify/skeleton） | `config_merge_test.cpp:146-187` 经同一 `validate_config` 走 purify 未知键/坏类型、skeleton 坏类型 | recognition / measure / rests 的 CLI 接线仅 `config_schema_test.cpp:38-59` | H1 只删 purify/skeleton 两段；保留其余 |
| `systems.json` / restack / 原页 | `purify/tests/unit/restack_test.cpp:229-298`（字段/原页）、`purify/tests/api/purify_systems_api_test.cpp:171-335`（默认 detect_systems、批量/流式、restack 原页） | 不带 flag 的 CLI 默认路径、显式 `--detect-systems` 字节一致、`--restack` 的 `dump/purify/page_001.original.png`/`.purified.png` 位置与事件 | A1 保留文件/字节/事件；M2 删重复 JSON 字段细节 |
| `--rows` RowPlan grammar / 生效计划 | `recognition/tests/api/serialize_test.cpp:134-166,361-491`（validate/instrument 归一化）、`recognition/tests/unit/cache_test.cpp:173-275`（CLI hint 覆盖 AI、cache 不存 CLI plan、AI plan 默认字段）、`purify/tests/...row_plan_layout_test.cpp` | `parse_row_plan`/`parse_instruments` 文本语法与错误前缀（paths_test）；`--rows`→`recognition.done`/profile dump 事件（detect T11）；legacy `parse_rows` 仅用于 pipeline 布尔校验 | 保留 parser 与 T11 接线；H4 删未消费的 wrapper 返回值断言；M3/M5/M7/M8 局部修 |
| lossy / strict / 写层合并 | `writers/tests/unit/write_score_test.cpp:54-141`（装配+写层合并顺序、strict、字节）；`assemble/tests/unit/assemble_test.cpp:87-129`（导航保留、不记 lossy） | GP7 导航 `navigation_dropped`（仅 A5）、`abstain→empty_measure`（仅 A5）、cli::write_score strict 拒绝、`write_command` 有损/严格、GP7 ZIP 魔数、`--write-tracks` 写出 | A5/write_stage 全留（仅 M4 删重复装配断言） |
| `--write-tracks` 轨选择 | writers `musicxml_test.cpp:288-315,443` 已测 `WriteOptions.tracks` 多轨选择（MusicXML）；GP7 侧无多轨选择输出测试 | parser（paths）、CLI 映射 all/ids/unknown 的**顺序/错误**（e2e 只组装出 1 轨）、cli::write_score GP7 单轨写出、CLI 参数接受 | 保留 mapping all/ids/unknown 与 e2e；H2 只删不可达 target/empty；GP7 多轨输出是现有缺口（本轮不建议加测试） |
| review 渲染 / 清理 / index / 失败 | 无；Python `aiaomr_assess/tests/test_cli.py` 是 assessment 的另一套清理实现（不同代码），不是同一函数重复 | 全部 CLI review 行为（write_page_review / write_single_measure_review / update_review_index / clean_review_unit / 事件） | 全部保留（M1 仅 dump-level flag 映射另议） |
| 事件 JSON 契约 | 无；`src/common/tests` 不测 CLI events；Python `test_report_c6` 只吃写好的事件样本 | e2e/直接 `finish_event` 的 schema_version、键集、顺序、退出码 | 全部保留 |
| provider/stub 校验 | 无（`test_assess_recognition_stub.py` 是 Python harness，跑通 stub 流程但不测 CLI 参数错误）；真实 CLI 坏参数 exit3 也无它测 | `resolve_provider_options` 全部分支（helper 语义是唯一覆盖） | 保留 |

**结论**：CLI 与下层确实有重复（A1 的 systems 字段、T11 的 RowPlan 字段、A5 的装配断言、config_merge 的默认值），但这些重复多集中在「字段级/默认值级」；CLI 的接线（默认 flag、事件、dump 路径、退出码、strict/abstain/导航、review）不可由下层替代。删除只做字段/默认值/不可达分支级，整 case 保留为主。

---

## 6. 汇总与 Top 建议

**数字（快照 16:17）**：12 个含 case 文件 / **41 cases** / 2440 行 / 589 个断言源码行。

- **高置信可删**：0 个整 TEST_CASE；**−46 行 / −25 断言行**（H1 15 行/7 断言、H2 12 行/4 断言、H3 10 行/10 断言、H4 7 行/2 断言、H5 2 行/2 断言）。调整后约 41 cases / 2394 行 / 564 断言行。
- **中置信可精简**：1 个整 case 候选（M1 `review_publish` dump-level，−16 行；建议先改写为产物 E2E）；其余 M2-M8 合集约 −60 行、−0 cases（按需取用）。
- **不建议整 case 删除**：A5 ×2、write_stage smoke/lossy/strict/T19B e2e、event_contract ×3、review_all_rows ×2（含新 task-17）、review_publish 其余 2 例、paths 安全/provider/collect、detect A1 核心/T11 E2E、purify_class_profile ×2、measure_stage ×2。即 CLI 测试仍以契约/回归为主，不宜为行数/数量继续大砍。

**Top 建议（按性价比排序）**

1. **先做 H1 + H3**：`config_schema_test.cpp:22-36`（purify/skeleton 的 CLI-loader 逐字 parity 已被 `config_merge` 同路径覆盖，零增量）与 `config_merge_test.cpp` 的默认值断言（与 `check_config_defaults`/struct 默认/raw-vs-loaded 三重重复）。这是与上轮 f32acc1d「config 默认值/表驱动」最同类的残留，合计 −25 行。
2. **再做 H4 + H2**：`paths_test.cpp:349-355`（`legacy_rows` 输出已被 recognition 测，`parse_rows` 返回值不被产品消费）与 `write_stage_test.cpp:111-116,142-148`（target/空 ids 两个分支产品不可达）。合计 −19 行，风险最低。
3. **H5 顺手清理**：`config_merge_test.cpp:105-106` 的提示文案留给 `config_cli_test.cpp:58-59` 一处断言即可。
4. **`review_publish_test.cpp:89-104` 二选一**：有预算就改成「跑 `--dump-level eval` 后断言实际落盘产物」的真行为测试（最优，也补上唯一缺口）；不打算改写则建议保留现状而非裸删——它是 assessment 常用 eval 开关的唯一保护，当前断言虽实现镜像但能抓 flag 反转。**这是唯一有讨论价值的整 case 候选**。
5. **其余中置信只做“不伤绿”的局部修剪**：M4（A5 装配/序列化重复断言，−4）、M2（A1 JSON 细节，−7）、M6（`--instruments` 默认映射重复，−10）可随后处理；M3/M5/M7/M8 优先级低，保留也无害。完成后再以“重配后构建 + cli_tests”验证（本次未运行），并同步 `docs`/计数（如按仓库惯例）。
