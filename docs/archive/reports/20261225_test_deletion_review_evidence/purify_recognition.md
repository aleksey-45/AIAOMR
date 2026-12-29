# purify / recognition 测试删除审阅（`src/purify/tests`、`src/recognition/tests`）

## 1. 口径 / 范围 / 快照

- **角色与约束**：只读测试审阅员。未修改/删除任何测试或源码，未构建、未运行测试，未做任何 git 写操作；只写这份报告。所有结论来自源码与生产调用点静态核对，不是测试通过/失败结果。
- **范围**：`src/purify/tests` 与 `src/recognition/tests` 下所有含 `TEST_CASE` 的 C++ 测试；`test_main.cpp`、`support.hpp`/`test_helpers.hpp`/`system_merge_fixture.hpp` 与 fixture JSON/图片不在删除候选内（helper 只有在删断言后变为无引用时随之清理）。
- **快照**：`HEAD = 7ade3e72`（2026-12-25 15:47 +0800 `docs(reports): add 2026-12-25 long-file split review`）；审阅时工作树未提交：
  - `src/purify/tests/unit/row_ownership_cut_test.cpp` 已修改（`+142/-3`：新增“两行各自对齐竖段不算 shared barline”“brace/header/未决 shared 块不跨行扩界”回归）；`src/purify/tests/unit/row_ledger_band_test.cpp` 为未跟踪新测试。二者按“工作树新/改测试保守”处理，不列删除。
  - `src/recognition/tests` 无工作树改动。
- **源计快照**（排除 `test_main.cpp`；未运行测试，运行期断言数会因循环/表展开高于源计）：

  | 套件 | 含 CASE 文件 | cases | 物理行 | `REQUIRE|CHECK` 断言行 |
  |---|---|---:|---:|---:|
  | `src/purify/tests` | 12 | 50 | 2,882 | 751 |
  | `src/recognition/tests` | 7 | 30 | 1,223 | 309 |

  `purify` cases 分布：`system_layout_test` 15、`purify_systems_api_test` 7、`row_plan_layout_test` 5、`restack_test` 4、`row_ownership_cut_test` 4、`system_merge_test` 4、`purify_rotation_recovery_test` 3、`system_completeness_test` 2、`system_merge_preserve_test` 2、`system_merge_row_test` 2、`page_trim_test` 1、`row_ledger_band_test` 1。  
  `recognition` cases 分布：`serialize_test` 8、`cache_test` 7、`parse_test` 5、`provider_test` 4、`prompt_test` 3、`class_hint_test` 2、`dump_test` 1。  
  AGENTS §1 的 `purify 1038/48` 是旧工作树计数，本次现状多出 `row_ledger_band_test` 与 `row_ownership_cut_test` 新回归，故不拿旧运行时断言总数做验收基线。
- **判据**：AGENTS.md §2.1/§2.7 + `build/tmp/test_deletion_review/principles.md`（delta coverage；测行为不测实现；不测常量/名称映射/默认值表/平凡 helper/库确定性；测试气味只作合并信号；保留真实 bug 回归、输出/序列化/strict/lossy/安全/错误路径/几何边界）。工作树有未提交改动，几何算法默认保守；不按 case 数量或 setup 长度判删。
- **计量约定**：下文“行”为物理行（含被删块内注释/空行）；“断言源行”是源码中 `REQUIRE`/`CHECK` 行；“运行时断言”在循环/表展开处按元素数估算，单独标注。未运行的测试不做“全量删除后 suites 通过”的承诺。

---

## 2. 高置信可删 / 可精简

> **结论先行**：高置信项共 **2 个整 case、约 100 行、约 181 个运行时断言（39 个断言源行）**——其中 `serialize_test` 的“names roundtrip + transposition table”需先把显式覆盖优先级 4 行迁到 `default track layout` 用例再整删；若不做迁移，则只减 1 个 case（`cache_test` 旧 schema 重复例）与约 97 行。高置信部分全部是**名称映射/默认值表镜像、无生产调用者的 helper、重复缺字段 miss 路径、常量/逻辑重复断言**，不包含任何几何算法、旋转救回、restack、行归属或真实错误路径 CASE。

| # | 文件:快照行号 | 测试/断言摘要与动作 | 类别 | 已有等价覆盖 / 为什么零增量 | 删除风险与保留条件 | 预计减少 |
|---|---|---|---|---|---|---|
| H1 | `recognition/tests/api/serialize_test.cpp:53-100` | “instrument names roundtrip and transposition table matches plan §3.2”：删 15 个旧乐器名称/parse roundtrip（55-76）、旧表 `default_transpose_semitones`（78-92）、`instrument_is_pitched` 直测（97-99）；**保留 93-96 的 `resolve_transpose_semitones` 显式覆盖优先级**，建议并入 `default track layout` 用例后整删本 case。 | 名称映射 + 默认值表镜像（表驱动） | 真正走行为的边界在别处：`resolve_track_layout`（本文件 171-177 bass 隐式 -12、223-227 other 显式 5、229-232 alto 默认 -9、234-242 sax/other/drums/unknown 拒绝）；`skeleton/tests/unit/multi_staff_target_test.cpp:102,127,131,215,244,256`（bass/guitar -12、vocal/violin 0）；`assemble/tests/unit/assemble_test.cpp:63-85`（bass 调弦）。名称本身是 switch/parse 表镜像；这些断言不检验输出接线，表值写对而 wiring 坏时测试仍绿。 | **低–中**：不再逐项冻结 trumpet/soprano/tenor/baritone 等移调数值与 `soprano` 别名负例；若团队把 §3.2 数值视为必须冻结的领域规格，应保留并改称“领域默认契约”，本次不把它当行为测试。**显式覆盖默认值**（trumpet 显式 3）全仓只在此处，必须保留 93-96或迁移，不能随表一起删。 | 0 case（只删表）/ **−1 case（迁移后整删）**；−41 行（原地）或 **−44 行净删（迁移后）**；−49 运行时断言（−15 断言源行） |
| H2 | `recognition/tests/api/serialize_test.cpp:288-316` | “instrument registry covers…” 中新增 19 件乐器的 `added[]` 表 + 循环：每件 6 条（规范名 roundtrip、pitched、无 TAB、`default_string_count==0`、`default_tuning(v,4)` 为 null）；删 `added[]` 声明与整个循环。 | 注册表/默认值表镜像（19×重复同一规则） | 分支语义已由代表乐器在别处覆盖：`serialize_test` 自身 223-242（alto/other/sax/drums/unknown 经 `resolve_track_layout`）、361-463（keys/bass/guitar/violin 的默认 staff kind 与显式 staff-only 不补 TAB）、465-490（violin+tab 拒绝、drums 拒绝、tab-only 拒绝）；`skeleton/multi_staff_target_test.cpp:239-256`（violin/guitar 目标）。生产面对非 TAB 目标时 `fill_header` 直接清 `string_count=0`/空 tuning（`src/assemble/layout/assemble.cpp:70-110`），`default_string_count`/`default_tuning` 只用于 tab-capable 分支，因此这 19 个非 fretted 乐器的 string/tuning 断言多数不触达用户行为；名称映射是表本身。 | **低–中**：19 个新增乐器的名称与别名不再逐项检查；若名称拼错会在输出/TAB track id 中暴露，但直接表测试只抓“表 typo”，不抓接线。担心名称可保留 2–3 个代表或在 CLI 别名测试覆盖（见 M1）。不删 fretted 块（335-344，见 §4）。 | 0 case / −29 行 / −114 运行时断言（−6 断言源行） |
| H3 | `recognition/tests/api/serialize_test.cpp:346-353` | 删 `default_staves` 的 8 条字面断言（piano/keys=2、organ/harp/electric_piano/violin/guitar=1、unknown=0）。 | 无生产调用者的默认值表 helper | 当前生产 `src`+`include` 中 `default_staves(` **零调用**，仅该测试命中；真正体现“谱表默认”的用户路径是 `default_staff_kinds`（`row_spec.hpp:87-98`，由 `row_plan_from_instruments:340` 使用），已由本文件 361-463 与 `cli/tests/unit/paths_test.cpp:490-543` 覆盖（keys 2 staff、bass 默认 staff+tab、bass/guitar 显式单 staff 不补 TAB、violin 单 staff）。不接线时该 helper 无论如何都不会影响输出。 | **很低**。若未来把 `default_staves` 接入生产，应在接线处用真实行为重测；当前这些断言只能锁表。测试删后是否清 helper 属于源码/文档范围，本报告不建议本轮顺手改。 | 0 case / −8 行 / −8 断言 |
| H4 | `recognition/tests/unit/cache_test.cpp:111-122` | 删 schema `"1"` 的旧缓存 miss 用例；保留 124-136 的 schema `"2"` rows-only 回归用例。 | 重复缺字段 miss 路径（Duplicate/Lazy） | 两个 fixture 都**没有 `row_plan`**：`profile_from_json` 先命中 “missing row_plan object”（`classify/cache.cpp:140-142`），使 `load_cached_profile` 当 miss，再到 `validate_profile` 的 schema 检查（174 → `api.cpp:152-156`）；两例都只断言 `load_cached_profile` 返回 nullopt + 文件内容未改写。schema 1 用例相对 schema 2 没有新增分支；schema version 拒绝本身由 `serialize_test.cpp:39-51` 直接覆盖（cache 两例实际上未走到 schema_version 分支，不能当 schema 校验证据）。 | **低**。删后旧 v1 缓存仍会在同一 missing-row_plan 路径 miss；schema 2 用例保留“旧 rows-only 缓存不静默升级/不改写”的迁移回归。若未来 `profile_from_json` 给缺 `row_plan` 补旧兼容推导，两例才可能分叉，届时再补。 | **−1 case** / −12 行（连分隔空行约 −13 行）/ −4 断言 |
| H5 | `recognition/tests/api/provider_test.cpp:59` | 删 `CHECK(profile.value().schema_version == std::string(recognition::kProfileSchemaVersion))`。 | 常量重复 / 校验已蕴含 | 同 case 第 50 行已 `REQUIRE(profile.ok())`；`recognize` 在返回前 `validate_profile`（`api.cpp:107,113-156`），schema 不等于当前值会直接 `E_VLM_SCHEMA`，且 stub 内部 227 行也校验；`profile.ok()` 成立时此断言恒真。schema 输出字段本身由 `dump_test.cpp:63` 锁。 | **很低**。只删常量镜像，不删 schema 字段序列化契约。 | 0 case / −1 行 / −1 断言 |
| H6 | `recognition/tests/unit/prompt_test.cpp:46` | 删 `REQUIRE(assets.value().version == "recognition-classify-3")`；保留默认目录可解析、`classify.md` 存在、`load_prompt_assets(options).ok()`。 | 硬编码版本字符串 / 资产内容自检 | 该断言只是把 `versions.toml` 的文本再抄一遍；`load_prompt_assets` 已校验 `prefix_sha256`、schema 与 suffix 语法（`store.cpp:96-138`），版本非空/字符串由 required_string 保证。当前版本真正进入用户输出的接线由 `provider_test.cpp:58`（profile.prompt_version）与 `dump_test.cpp:62`（JSON 序列化）覆盖；`prompt_test` 这例只测“默认路径找到文件”，不测版本 bump 行为。 | **低**。bump prompt 版本时不再需要同步改这一行；若有人只改 `versions.toml` 的版本而不更新其它断言，`provider_test.cpp:58` 仍会先红，达到同等约束。 | 0 case / −1 行 / −1 断言 |
| H7 | `purify/tests/api/purify_systems_api_test.cpp:179, 324, 331` | 删 3 条对内部 helper `purify::detail::has_systems(...)` 的直接断言。 | 纯内部 helper 中间步骤（实现镜像） | `has_systems` 只被 `evidence/dump.cpp:170` 用来决定是否写 `systems.json`；其效果已由本文件 324-325（off → 文件不存在）、331-333（on → 文件存在）、334-337（JSON pages/systems）与 183/337 的 `systems.size()` 覆盖。若 helper 误判，文件存在/不存在断言先失败；若 page.systems 构建坏，case1 的 rows/system 断言先失败。 | **很低**。只丢 helper 名和直接返回值；不删 dump 开关/文件/标注契约。 | 0 case / −3 行 / −3 断言 |
| H8 | `purify/tests/unit/system_merge_test.cpp:44` | 删 `CHECK(origin.merge_confidence <= 1.0)`；保留 43 的 `>0` 与 45 的 `<1.0`。 | 逻辑包含重复（Duplicate Assert） | `<1.0` 严格蕴含 `<=1.0`，且 43 行另有下界；合并带非空 `merged_from` 时“应小于满置信”的 45 行是主契约。删 44 后只要 45 成立，44 不可能单独失败。 | **很低**。仅退化为少一条冗余上界。 | 0 case / −1 行 / −1 断言 |

**高置信合计**：按 H1 迁移 93-96 后整删、H4 删旧 schema 例计：**−2 cases / ≈−100 行 / −181 运行时断言（−39 断言源行）**。若 H1 的 93-96 留在原位不迁移：**−1 case / ≈−97 行 / 断言同上**。  
**执行注意**：H1 迁入 case5 时不要“顺手新增”新的断言组合；只搬 4 行；H2 删除后不要留 `std::pair`/`parse_instrument` 等未用 using；H4 保留的 schema 2 用例不要改掉注释中的“rows only/no row_plan”语义。

---

## 3. 中置信 / 可精简（需定性，不建议当零增量裸删）

| # | 文件:快照行号 | 摘要与建议 | 判断 / 已有覆盖 | 风险 | 预计减少 |
|---|---|---|---|---|---|
| M1 | `recognition/tests/api/serialize_test.cpp:317-323` | alias 映射 7 条：`electric_guitar`/`bass_guitar`→guitar/bass、`french_horn`/`horn`、`contrabass`、`violoncello`、`synth`。 | 属名称映射；但这是全仓**唯一**对 7 个别名的直接断言。canonical 名称在 CLI/JSON 测试覆盖，别名属用户输入（`--rows staff:synth` 等）虽没有 E2E。若团队按“名称映射不测”清，可删；若重视外部输入兼容，保留 2–3 个代表更稳。 | 中低：删后 `horn`→french_horn 等别名回归没有直接守卫。 | −7 行 / −7 断言（0 case） |
| M2 | `recognition/tests/api/serialize_test.cpp:325-333, 354-358` | 新增表内乐器默认移调 9 条 + GM program 5 条直测。 | 是用户最终音高/播放音色的默认值，但当前只是 `default_transpose_semitones`/`default_program` 的**字面表镜像**，未经过真实输出；代表值 bass/guitar/vocal/violin 的移调在 skeleton/assemble 另有行为测试，program 33 在 assemble track 测试有断言。新增表内乐器（piccolo、english_horn/french_horn、clarinet/bass_clarinet、double_bass、contrabassoon 等）的这两块是唯一直接守护。按 §2.1 默认值表纪律可删；若保留，建议明确为“新增乐器默认锚点”，不要留在“registry covers common set”的大表里。 | 中：删后这些乐器的默认音高/音色值漂移只能靠未来 E2E 发现（当前没有）；但保留直测不能证明 wiring 正确。 | 若全删：−14 行 / −14 断言（0 case） |
| M3 | `purify/tests/api/purify_systems_api_test.cpp:195-199` | 旧 flat rows 兼容投影的 5 条默认元数据：instrument unknown、无 track、disposition keep、target false、无 transpose。 | 默认字段镜像；该 case 的旧 flat 投影核心已由 180-193（layout、rows kind/line count）及 200 的 deg 断言覆盖；`row_plan_from_kinds` 的默认值语义在 `serialize_test.cpp:134-141, 102-131` 另有覆盖。 | 低–中：删后若有人给 `row_plan_from_kinds` 设错默认 instrument，这个旧输入兼容断言不再直接抓；但纯默认值测试价值低。 | −5 行 / −5 断言（0 case） |
| M4 | `purify/tests/unit/restack_test.cpp:264, 279` | 删 `json.size()==3`、`item.size()==10` 两条精确对象键数断言。 | 字段镜像/脆性 schema 形状：全部实际字段在 265-297 已逐项断言；size 只额外防“多塞一个键”。若团队要冻结 systems.json 顶层/系统对象的精确键集，保留是合理的 schema 严格性；否则删两条不影响字段语义。 | 低：失去“多余 key 泄漏”检测，现有字段检查不变。 | −2 行 / −2 断言（0 case） |
| M5 | `purify/tests/unit/system_merge_row_test.cpp:51-56` | “同输入重复运行”的确定性复跑：第二次 `run_stitch_rows`，比较页数与逐页高度。 | 不是库确定性，而是行模式自定义算法的重复运行；注释说“页数/页高/行数一致”，实际代码只比页数和页高，比行数更弱。行模式代码使用 `std::sort`/`stable_sort`，没有已知 nondeterminism bug；若把“重跑型断言”统一视为零增量，可删。若想保留防未来容器/匹配 tie 不确定，则保留。 | 低–中：删后若行模式将来引入不稳定排序/并发，输出顺序抖动不被抓。**低优先，我倾向不急删**。 | −6 行 / −2 断言源行（约 −3 运行时，0 case） |
| M6 | `purify/tests/unit/system_completeness_test.cpp:79` | 删 `CHECK(band_more_complete(upper_score, lower_score))` 一条直测；保留 67-78 的“第二帧白边墨更多、小节更少”对抗性前置校验，以及 stitch 的输出/warning 断言。 | 第一段 50-65 已通过 `run_stitch` 结果断言选了 upper（`kept frame 0`）；`band_more_complete` 的 tie 语义在下一 case 82-95 仍有直接单测。79 行只是再报一次 helper 结论，非行为增量。 | 低：只丢重复的 helper 直测；对抗 fixture 的有效性仍由 76-78 锁定。 | −1 行 / −1 断言（0 case） |
| M7 | `purify/tests/unit/restack_test.cpp:115`、`purify/tests/api/purify_systems_api_test.cpp:258`、`purify/tests/api/purify_rotation_recovery_test.cpp:127` | 三处重复的 `CHECK(image.channels == 3)`。可选：保留一处（例如 restack 单测），删另两处。 | 输出 RGB 三通道是真实格式契约，不是纯默认值；但同一不变量跨三层重复。 | 很低：格式契约仍在其余调用点/PNG 编码中覆盖。 | 最多 −3 行 / −3 断言（0 case） |

**中置信合计**：若全部采纳约 **−38 行 / −34 断言源行 / 约 −35 运行时断言**，**0 个 case**（M5 建议缓行、M1/M2 取决于团队对别名/领域默认值的口径）。高+中全采纳约 **−2 cases / ≈−138 行 / ≈−216 运行时断言**，其中绝大多数收益来自 H1/H2；不建议为了多减 cases 把 §4 的真实回归卷进来。

---

## 4. 明确保留、容易误删项（及理由）

### recognition

1. **`serialize_test.cpp:39-51` schema 默认/旧版本拒绝**：保留。`validate_profile` 对 v1/v2 的 `E_VLM_SCHEMA` + 消息 `schema_version` 是公共输入边界；`cache_test` 两例实际先在 missing `row_plan` miss，并未真正覆盖 schema 分支，删它会丢“旧 profile 直入被拒”的唯一直接断言。前轮只删了默认常量相等，不代表整例可删。
2. **`serialize_test.cpp:102-132` RowPlan JSON roundtrip、`:134-166` validate_row_plan 边界**：保留。涵盖可选字段省略（binding/track/transpose）、from_json 回读等值、legacy 投影、16/17 行上限、双 target、drop target、空 pattern、重复 binding；均为 cache/profile 外部 JSON 与真实错误路径。
3. **`serialize_test.cpp:168-284` default track layout**：保留整例。名字虽有 “default”，内容是按首次出现分轨、keys/piano 相邻合并、显式 @track/目标默认 bass、显式 transpose、非 fretted/未声明错误、非相邻/三行重复/显式隐式混用/ID 冲突等真正的分组与歧义规则；另承载 H1 迁移来的 93-96。删它会让行为边界只余 CLI/skeleton 的零散断言，尤其 `resolve_track_layout` 的歧义组合无等价覆盖。
4. **`serialize_test.cpp:361-491` 显式 instrument→staves 归一化/拒绝**：保留整例。默认 staff kind、显式 staff 不自动补 TAB、同乐器多 id、3 staff 结构接受、drop 行位置、重复/歧义/非 pitched/tab-only 拒绝都在这；CLI 审阅 M6 也把“默认 staff 行”的覆盖委托给本文件 361-416，不能与 case6 的纯表循环一起删。
5. **`serialize_test.cpp:93-96` 显式覆盖优先级**：不是表值，是“调用者显式量压过乐器默认（trumpet 默认 -2，显式 3 输出 3）”；全仓唯一，必须保留（可原处或迁入 case5）。
6. **`serialize_test.cpp:335-344` fretted 契约（has_tab/string_count/default_tuning）**：倾向保留。bass 4 弦默认调弦另有 `assemble_test.cpp:63-85` 的实际输出断言，但 guitar 6/7 弦的标准调弦与 bass/guitar 缺省弦数只有这里直接守；它属于“真正用到的 fretted 行为默认”，不是 H3 的未接线 helper。若团队决定“连真实用到的默认值表也不直测”，可删这 8 条，但应与未来实际 GP7 输出测试配套而不是裸删。
7. **`provider_test.cpp:58` prompt_version 接线**：保留语义。全仓只有这里断言 stub 路径把默认 prompt 的 version 写进 `profile.prompt_version`（`api.cpp:217-219` → `profile_from_parsed:57`）；`dump_test` 是手填 profile 再查输出，不检验加载接线；`prompt_test:46` 是直接读文件版本，二者不同失败面。硬编码版本确有 bump 维护成本：若要解耦，应改成与 `internal::load_prompt_assets(options)` 的 version 或公共 fixture 比，而不是删整条或改成仅非空；**删除项只有 H6（prompt_test:46）**。其余 provider 用例（stub 文件/目录回落、Unknown 不落缓存、suffix 变更 miss 重请求、无 `.tmp`）都保留。
8. **`dump_test.cpp:37-64`**：保留整例。检查只写 `page_001.profile.json`、不写 png/annotations，及 profile JSON 的字段、值、row_plan、version 透传；`dump_test:62-63` 的 `recognition-classify-3`/`"3"` 是“输入 profile 字段→输出 JSON 字段”的序列化断言，不是默认值自检（对比 H6）。前轮已删 byte determinism case，不再有重复确定性断言。
9. **`cache_test.cpp:124-136` schema 2 rows-only、`:138-162` 原子替换/清 `.tmp`、`:164-171` 损坏 miss、`:173-193` CLI row_plan_hint 覆盖 stub、`:195-209` class_hint 短路、`:211-275` 缓存只存 AI 观察且 CLI plan 不入 key/不覆盖**：全部保留。分别守旧缓存迁移不升级、临时文件清理/单文件、损坏 fail-soft、CLI 覆盖不合并、离线短路与缓存与 CLI 计划解耦这些真实产品/错误路径；`:98` 的 version 只是 fixture 字段（不参与 `validate_profile`），可换中性字符串减少 bump 耦合，但无断言可删。
10. **`parse_test.cpp` 5 例、`class_hint_test.cpp` 2 例、`prompt_test.cpp:11-37` 两例**：保留。`parse_response` 的 Unknown/空 rows、忽略坐标、18 种畸形输入→`E_VLM_SCHEMA`、systems/legacy 双形态、16 行上限/畸形 systems；class hint 的 Unknown 置信度 0 与弦数越界拒绝；prompt 前缀 SHA 不匹配拒绝、suffix 未授权变量拒绝——都是负例/安全/外部输入边界。prompt 默认目录解析（39-45）也保留，只删 H6 版本字面量。

### purify

11. **`restack_test.cpp:88-227` 三个 restack 几何用例**：保留。页面顺序堆叠/坐标平移/像素搬运、超 `max_side_px` 只在带间换页不切 band、单带溢出整条保留并产生两条带级+页高 warning（含 message/where）。是用户可见重排输出和溢出边界的核心，不因 setup 长或与 API restack 端到端有部分重叠而删；低层几何与高层文件编号/落盘各有失败面。
12. **`restack_test.cpp:229-298` systems.json 契约例**：保留整例主体。完整验证 dump schema（page/image/restacked/layout/layout_inferred、system band/core/deg/estimated/missing_rows/rows lines/source_page/merged_from/merge_confidence）及无系统页 `layout_inferred=false`；CLI 审阅 M2 删 CLI 重复 JSON 字段时正依赖这里做下层权威。仅 M4 两条 `size()` 字段镜像可选删，不能因「字段多」删整例；前轮已删的两次序列化相等不应再加回。
13. **`purify_rotation_recovery_test.cpp:86-196` 三例**：全部保留。这是 C3 观察到的真实 ±2° 旋转失败回归（真实 `parade` 图派生两角、关闭 deskew 仍明确 `p_staff_spacing_unmeasurable`），第二例守正常页不误入救回、基线尺寸/线距及去斜开关对正常页输出逐字节一致，第三例守白页/单线页救回后仍报明确错误。`on/off image.pixels` 相等是行为不变量（deskew 不应改变可测正常页），不是“同输入重跑库确定性”；不删。setup 读真实图/写 `build/tmp` 是回归所需，不按长 setup 处理。
14. **`system_layout_test.cpp:259-588` 15 例**：全部保留。每个 case 对应不同分支/历史 bug：空声明推断、只声明 staff 丢 TAB、缺行 mismatch、声明全不匹配丢带、拼接页自适应、页底短带（线距交替/纯 staff）、紧邻系统不误并、缺 TAB 弦拼块、TAB-only 推断、两槽/多 staff+TAB 块、无 TAB 1×11 / 2×11 声明与歧义、贴谱线横梁剔除。`inferred` 与 `declared` 两套断言守多条生产路径，不是 Lazy 重复，不按断言多删。
15. **`system_completeness_test.cpp` 两例**：保留。两帧重叠“选小节更完整、不选白边墨更多”是真实 bug 回归；第二例是线结构相同时“虚高小节线/白边 UI 墨”不能互相替换的 tie 决策单测。只 M6 的重复 helper 结论可删，前置对比 67-78 要留，证明 fixture 真能触发旧判据错误。
16. **`system_merge_test.cpp` 前三例 + `system_merge_row_test.cpp` 两例 + `system_merge_preserve_test.cpp` 两例**：保留。跨帧合并保留号行/像素、重复帧去重不合并、无关帧不确定但不丢内容、>6 线粘连 staff 单独成带；行模式乱序归并/去重/partial 覆盖/打包结构、显式 domain 分派旧路径等价、preserve_input_pages 页来源/页序/尺寸与超长帧内切页、空输入/单帧边界。`stitch_assembly.json` 的只读诊断 schema 字段（`system_merge_row_test:58-69`）也被 dump 持久化，是输出契约，不按“字段镜像”删；M5 的纯重跑段是唯一可议项。`system_merge_test:44` 仅删逻辑重复，不删合并/置信度核心。
17. **`row_ownership_cut_test.cpp` 4 例与 `row_ledger_band_test.cpp` 1 例**：全部保留（重点保守）。前者是工作树刚改的 T14 回归：紧凑 gap 的自有低/高音、歌词排除、共享小节线判定（150 连续 vs 170/190 非连续；新增的 170 对齐竖段旧判据会误判）、brace/header/右侧装饰不扩行、未决 shared 仅按行切片、kDrop 参与后移除、legacy 单 staff+TAB 不变；后者是未跟踪新测试：band 外 own 加线音符（上下加线头/ledger）随连通分量入行、band 外分离力度/括线/编号/残墨不得入行。两者场景互补（band 内 gap vs band 外 ledger），不互删；发现可共用的 helper 属重构而非删除目标。
18. **`purify_systems_api_test.cpp` 七例主体**：保留。默认 detect_systems 产物、批量/流式逐字段等价、restack 端到端切页/编号连续/original.png 落盘、流式+restack 明确 `kPurifyFailed`、dump 开关（关时不写 systems.json，开时写文件并带 band/core/staff_box 标注计数）、P 尺度 8→20/40→30/25 保持及不可测失败、绑定不存在页 warning 且 systems 为空。均对应公开 API/文件/错误/边界；只做 H7 与 M3 的小裁。
19. **`page_trim_test.cpp` 1 例、`row_plan_layout_test.cpp` 5 例**：保留。内容框裁边与 seams/band/core/rows/system_origins 平移、`merged_from` 不随裁切平移是几何/坐标契约；行计划单/多 pattern 匹配、~ 与 kept 缺失区别、未绑定歧义、绑定页内 system 与不存在 system 的 warning 均为规则/错误路径。无重复或实现镜像可删断言。
20. **`purify_systems_api_test.cpp:171-202` 的 “detect_systems 默认开启”**：保留（前轮已删 `PurifyOptions{}.detect_systems`/`has_systems(empty_set)` 默认值断言，不应再删整例）；标题里的“默认”只是入口方式，实际断言的是产物 systems/layout/rows/deg/warning 行为。`CHECK_FALSE(page.restacked)` 与 restack 输出标记是用户可见字段，不是孤立默认值表。

---

## 5. 跨文件 / 跨层重复覆盖

| 行为面 | 分布测试 | 判断 |
|---|---|---|
| profile schema / 旧缓存 | `recognition/serialize_test:39-51`（validate）；`cache_test:111-136`（load miss）；`dump_test:63`（输出）；`prompt_test` 仅正常资产 | **缓存两例实际都走缺 `row_plan` 路径**，相互重复；删 v1 留 v2。schema 校验本身由 serialize 直测保；`prompt_test:46` 是版本字面量，删。 |
| prompt version / schema version | `prompt_test:46`（资产内容）；`provider_test:58`（profile 接线）；`dump_test:62-63`（JSON 输出）；`cache_test:98`（fixture 字段） | 四处不同失败面中，`prompt_test` 重复且是常量自检→删；`provider_test:58` 是唯一 wiring；`dump_test` 是唯一 profile JSON 落盘输出，均保留；`provider:L59` 被校验蕴含→删；`cache:98` 可中性化无断言收益。 |
| instrument 名称/别名/默认值 | `serialize_test:53-100,286-359`（直表）；`serialize_test:168-284,361-491`（行为）；`cli/tests/unit/paths_test.cpp:490-543`（CLI 语法/默认）；`skeleton/tests/unit/multi_staff_target_test.cpp:173-280`（目标默认）；`assemble/tests/unit/assemble_test.cpp:63-85`、`track_assembly_test.cpp`（bass 输出） | 直表 case2/case6 循环可删；行为层全保留。CLI parser 与其文本语法/错误前缀独有，不因与 common 归一化重叠而删；CLI 审阅 M6 明确委托 serialize 361-416，不能删该行为例。 |
| recognition 两个 profile JSON 序列化器 | `dump_test`（`evidence/serialize.cpp:to_json`）；`cache_test` 存读 + `cache.cpp:profile_to_json`；`serialize_test:102-132`（RowPlan JSON） | 两个 serializer 是不同实现/字段用途（dump contract vs cache 持久化/回读），非重复实现；各自保留。 |
| parse / stub / prompt 错误路径 | `parse_test`（响应 JSON 层）；`provider_test`（transport/cache 层）；`class_hint_test`（短路）；`prompt_test:11-37`（资产校验） | 每层错误面向量不同：解析 schema、离线 stub 回落/cache miss、class hint 置信/弦数、资产 SHA/变量。全留；负例不是表驱动“规则集合”。 |
| purify restack / systems.json / CLI | `restack_test:88-298`（几何 + 完整 schema）；`purify_systems_api_test:238-358`（端到端点/原页落盘/dump 文件）；`cli/tests/api/detect_systems_default_test.cpp:94-155`（flag 默认/字节一致/原页路径） | 低层几何、API 端到端编号与文件、CLI flag 接线三层各守不同失败面；全留。CLI M2 删 CLI 重复 JSON 字段正依赖 `restack_test:229-298` 的字段断言，故不删该例；只 M4 size 可选。 |
| purify layout / band / row plan | `system_layout_test`；`row_plan_layout_test`；`system_merge_test:129-152`（>6 线粘连 band）；`system_completeness_test` | 场景/入口不同：空声明/推断、声明↔块匹配、行计划绑定/歧义、粘连块不并邻系统、重复带选择；无整例重叠，全留。 |
| purify 行归属（工作树热点） | `row_ownership_cut_test`（修改）；`row_ledger_band_test`（新增） | band 内 gap 低/高音与共享小节线分段/brace 防扩界 vs band 外加线头入行与分离装饰排除；互补且正处本轮回归，不删。 |
| purify 尺度 / rotation | `purify_rotation_recovery_test`（真实 ±2° 救回/基线字节/不可测错误）；`purify_systems_api_test:360-407`（P 合成页 8/40/25 与 0 失败） | 两者都看 `input_scale_events`，但输入几何、分支（deskew 救回 vs 合成线距阈值）与错误条件不同；保留双份，不把 rotation 的三例合并进 P scale。 |
| purify 页面裁剪/排版 | `page_trim_test`（裁白边/坐标/seams/merged_from）；`row_plan_layout_test`（行 plan）；`purify_systems_api_test:217-236`（batch/stream） | 各不同契约；无重复。 |

---

## 6. 汇总与 Top 建议

- **规模**：两套件当前源计 **80 cases / 4,105 物理行 / 1,060 断言源行**（purify 50/2,882/751；recognition 30/1,223/309）；cases 数不是 KPI。
- **高置信（可执行）**：**−2 cases（H1 迁移后整删 + H4 重复 cache 例）/ ≈−100 行 / −181 运行时断言（−39 断言源行）**。其中：
  - **Top 1**：`serialize_test.cpp:53-100` 的 names/transposition 表——最大单块；保留并迁移 93-96 的显式覆盖优先级，其余 15 个名称 roundtrip + 默认移调表 + is_pitched 直测按名称映射/默认表删。**不要连 93-96 一起删**。
  - **Top 2**：`serialize_test.cpp:288-316` 的 19 乐器注册表循环——−114 运行时断言，占全部拟删运行时断言约 63%；规则由 5/7/8 行为例与 skeleton/assemble 代表分支覆盖。不要顺手删 335-344 fretted 块或 361-491 归一化例。
  - **Top 3**：`serialize_test.cpp:346-353` 的 `default_staves` 8 条——生产零引用，纯锁未接线 helper；实际 staff 默认由 `default_staff_kinds` 行为例覆盖。
  - **Top 4**：`cache_test.cpp:111-122` 旧 schema 重复例——与 124-136 同走 missing `row_plan` miss；留 schema 2 rows-only 迁移例即可。
  - **零散必删小项**：`prompt_test.cpp:46` 版本字面量、`provider_test.cpp:59` 被校验蕴含的 schema 常量、`purify_systems_api_test.cpp:179/324/331` 的 `has_systems` 内部 helper、`system_merge_test.cpp:44` 被 `<1.0` 蕴含的 `<=1.0`。
- **中置信（需团队口径）**：约 **−38 行 / −34 断言源行 / ~−35 运行时断言**，0 cases。优先级低于高置信：M2、M3 才是有实际断言量的两类；M1/M4/M5/M6/M7 是边界/字段/重跑型小裁。M5 重跑确定性、M1 别名、M2 默认移调/program 都不是“零增量”到可以无条件裸删——保留它们分别失去未来不稳定检测、唯一别名样例覆盖、某些新乐器音高/音色值唯一直接守卫；若严格按默认表/重跑型清理口径才删。高+中全采纳：**−2 cases / ≈−138 行 / ≈−216 运行时断言**，不建议为凑更多 cases 动 §4。
- **不要删的底线**：`serialize_test` 102-166、168-284、361-491；provider 4 例主体（仅 L59）与 dump_test；cache 除 H4 外的全部；parse/class_hint/prompt 前两例；purify 三个 restack 行为例与 systems.json 主体；rotation 三例；system_layout 15 例；system_merge/preserve/row/completeness 主体；row_ownership_cut（刚改）与 row_ledger_band（新增）；API batch/stream、restack e2e、dump 开关、P scale、绑定 warning；page_trim/row_plan_layout。它们分别守真实 bug 回归、用户可见 JSON/产物、strict/error/几何边界与当前工作树回归，不能用“数量/长 setup/字段多”当删除理由。
- **执行清单（给后续动手者）**：按上述修改测试后必须重配（增删测试文件/glob 后 CMake reconfigure，AGENTS §4），重跑 purify/recognition 相关 C++ 测试与 health 门禁，并同步 AGENTS 的计数与文档；本报告为只读审阅，未做这些动作，也未声称删除后全绿。
