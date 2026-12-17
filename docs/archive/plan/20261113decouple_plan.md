# 20261113 decouple plan：M1 解耦与文件拆分计划

> 状态：v1.1（2026-11-13，A–E 已执行并验证行为不变）。依据：`docs/archive/review/coupling_review.md`、`docs/archive/plan/m1_coordination.md`、
> `docs/architecture/outline.md`。目标：行为不变地清耦合债、拆多职责文件，为 M2 留干净接口。
> 边界：只拆分，不加功能、不改算法参数、不改 review 产物形态。

## 0. 摘要

层边界无违规（无跨层内部头、无实现互链、OpenCV 未进 public API）。要处理的是单文件多职责与
CLI 对层字段的隐式依赖：`cli/main.cpp`（582 行）、`purify/api.cpp`（527 行）、
`classify/client.cpp`（350）、`prompt.cpp`（358）、`overlap.cpp`（332）、`ui.cpp`（304）、
`common/review.cpp`（269）。耦合债：两个 `dump` 死参数、序列化两处维护、CLI 特判 P 类、
配置键两处维护、`internal.hpp` 渐胖。

顺序：A 清债 → B 拆 CLI → C 拆 purify/api（M2 前）→ D client/prompt、E overlap/ui/review（按触发）。
公共 API 只在 A 改两处：删死参数、P 多页 source id 下沉。

## 1. 现状与判定

允许且保留的依赖：`cli → 各层 public`；`purify → recognition/api.hpp`（INTERFACE，不链实现/curl）；
各层 → `common`；`common` 的 OpenCV 为 PRIVATE。

### 1.1 拆分对象

| 文件 | 行 | 混在一起 | 目标 |
|---|---:|---|---|
| `cli/main.cpp` | 582 | 参数、输入发现、配置、编排、路径、序列化、index | main ≤120 + 6 文件 |
| `purify/api.cpp` | 527 | P/V/S 流程、finalize、warnings、分派 | api ≤100 + 4 文件 |
| `classify/client.cpp` | 350 | curl、请求体、base64、stub、配置 | 4 文件 |
| `classify/prompt.cpp` | 358 | 资产/sha/版本、suffix 模板 | store + render |
| `stitch/overlap.cpp` | 332 | NCC、接缝、拼接、mask 并集 | match + stitch |
| `mask/ui.cpp` | 304 | UI 判据、S 滚动内容区 | ui + scroll_region |
| `common/review.cpp` | 269 | 绘制、legend、缩放、annotations | draw + annotations |

### 1.2 耦合债（先清）

1. `recognition::dump` 的 `image`、`purify::dump` 的 `sources` 均未使用；注释还写着旧的
   page/ before/mask 说明；CLI 仍准备整份原图 span。
2. profile JSON 在 recognition dump 与 CLI 各一份；purify report JSON 只在 CLI。
3. CLI 特判 P 类：逐页调用、覆盖 `index`/`source_id`。
4. TOML 键→options 在 CLI、默认值在层头，两份配置知识；`purify/internal.hpp` 持续变大。

### 1.3 判定标准

两个以上独立变化原因；两个 owner 争抢；依赖 >8 个同层模块头；承载跨层隐式契约；测试无法覆盖
且会频繁改。只"行数略多"不拆（如 288 行的 `recognition/api.cpp`）。

## 2. 原则

行为不变优先，拆分提交不混逻辑改动；先立 oracle 再动刀；公共 API 最小变；一次一件事，
不混格式化/重命名；只在同层内移动，跨层只走 public；测试跟着文件动；单文件单 owner，
并行不 commit；public 头/目录/契约变更同步 docs；不提前拆。

## 3. 验收基线与工具

拆分前（A0）：

```bash
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
python tools/assessment/run_assessment.py --review-root out/baseline_review
```

记录 CTest 3/3、assessment 4/4、review 全文件 sha256、CLI `--json` 事件（去时间/耗时）。

新增 `tools/assessment/normalize_artifacts.py`（stdlib，无新依赖）：JSON 删
`generated_at/run/timezone/exe/duration_ms/durationMs`，路径相对化，`report.units` 按 class/id
排序、checks 按键排序；PNG 直接 sha；输出 `{path: sha256}` + 规范化 JSON 的 sha。允许差异仅
时间/耗时/路径。

每阶段验收：同 §3 三条命令，review-root 用 `out/check_review`，再跑
`normalize_artifacts.py --compare out/baseline_manifest.json`。通过 = CTest 全绿、assessment
4/4、对比仅允许差异；文件指标：`cli/main.cpp` ≤120 行且无 DTO 字段名；`purify/api.cpp` ≤100 行
且不 include 算法实现头；拆出文件 ≤250 行、单变化原因。

## 4. Stage A：清耦合债

### A0 冻结基线

写 `normalize_artifacts.py`，产出 `out/baseline_manifest.json`（out 已 gitignore）；对同一次
运行重复执行输出一致。

### A1 删两个 dump 死参数

- `recognition/api.hpp`：`dump(const ImageProfile&, int page, const DumpOptions&)`；
- `purify/api.hpp`：`dump(const PurifiedSet&, const DumpOptions&)`；
- 改两个 `evidence/dump.cpp`、两个 `api.cpp` 转发、CLI 两处调用、两层 `dump_test`；
- 同步 `recognition_spec.md`/`recognition.md`/`purify_spec.md`/`purify.md` 的 review 段、
  `outline.md` API 段、`m1_coordination.md`、`m1_review.md`。

验收：编译、层测试、assessment、review sha 不变；grep 无过时 before/mask 注释。

### A2 序列化下沉

- `recognition/api.hpp` 增 `common::Json to_json(const ImageProfile&)`；
  `purify/api.hpp` 增 `common::Json to_json(const PurifiedSet&)`；
- 实现放 `src/<layer>/evidence/serialize.cpp`，dump 与 CLI 共用；
- CLI 删 `profile_to_json`/`purified_report_to_json`，事件只做 `{event,data}` 包装；
- 加两层 JSON 字段契约测试。

验收：report/事件除 duration 外与基线一致；新增用例全绿。

### A3 P 多页语义下沉

- `PurifyOptions` 增 `std::vector<std::string> source_ids`（可空，空则自动生成）；
- P 流程用 `source_ids[i]`；V/S 的拼接 source_id 逻辑不变；
- CLI 删除 P 分支与 index/source_id 覆盖，所有 class 一次 `purify(span)`；
- 加 P 多页 source_id 测试；产物不变。验收：CLI 无 `PurifyClass::kP` 分支。

### A4 配置加载下沉

- 两层 public 头增 `Result<XOptions> load_options(const common::Json&, const XOptions&)`，
  只读自己那一节；未知键维持忽略，M2 再收紧；
- CLI 只定位/合并配置文件，删 `config_value`/`make_*_options`；
- 每层加"键覆盖/缺键/坏类型"单测。验收：现有 TOML 下 options 等价。

### A5 internal.hpp 拆分（并入 C6）

拆 `internal/image_ops.hpp`（to_gray/downscale/resize/otsu/crop/count_ink）与
`internal/page_ops.hpp`（scale_rect/effective_*/finalize 声明）；同一提交更新 include，不留两套。

提交边界：A1/A2/A3/A4 各自独立提交，A1 与 A2 不合并；每步留 `out/decouple/<stage>/` 对比。

## 5. Stage B：拆 CLI

B0 CLI oracle：`tools/assessment/run_cli_matrix.py` 覆盖 P 单页、P 多页、V 多帧、
`--until recognition`、`--dump`、`--review` 组合，保存规范化事件与退出码。

| 文件 | 迁入内容 |
|---|---|
| `options.hpp/.cpp` | `RunOptions`、CLI11 定义、参数校验 |
| `paths.hpp/.cpp` | 自然排序、图片发现、song 名、时间戳、输出目录策略 |
| `events.hpp/.cpp` | JSON 事件、`fail`（错误码→退出码） |
| `config.hpp/.cpp` | 配置定位/合并（键映射已在 A4 下沉） |
| `pipeline.hpp/.cpp` | 识别循环、一次 purify、dump/report/review 路径组装 |
| `review_index.hpp/.cpp` | `index.json` 读改写 |

约束：`main.cpp` 只 `CLI11_PARSE` + 分发；`pipeline` 不出现 `ImageProfile`/`PurifiedPage`
字段名；序列化只调层 `to_json`。验收：矩阵对比一致、assessment 4/4、`main.cpp` ≤120 行。

## 6. Stage C：拆 `purify/api.cpp`（M2 前完成）

| 文件 | 迁入内容 |
|---|---|
| `warnings.hpp` | warning code 常量、`add_warning` |
| `page_finalize.cpp` | `finalize_page`、`append_stitched_pages`、source_id 拼接 |
| `p_flow.cpp` | `process_clean_page`、`purify_clean_pages` |
| `video_flow.cpp` | `purify_video_frames` |
| `scroll_flow.cpp` | `purify_scroll_frames` + S 切段 |
| `api.cpp` | `purify_class_name`、单帧重载、span 分派、dump 转发、时长 |

内部声明放 `internal/{p_flow,video_flow,scroll_flow}.hpp`；`api.cpp` 只 include public 头 +
这些声明头，不 include `crop/deskew/mask/stitch` 实现头。A5 同批完成。

验收：`api.cpp` ≤100 行；P/V/S 产物与基线一致；合成 V/S 与 hanabi 行为不变；两跑逐字节确定性。

## 7. Stage D/E：按触发拆

D（真实 VLM key 可用时）：`client.cpp` → `transport_curl.cpp`/`transport_stub.cpp`/
`request_builder.cpp`/`provider_config.cpp`（`HttpTransport` 接口与 `client.hpp` 位置不变）；
`prompt.cpp` → `prompt_store.cpp`（加载/版本/sha）+ `prompt_render.cpp`（suffix 模板）。
验收：59 cases 全绿、prefix sha/`versions.toml` 不变、零网络。

E（V/S 校准或 review 变化时）：`overlap.cpp` → `match.cpp` + `stitch.cpp`；`ui.cpp` →
`ui.cpp` + `crop/scroll_region.cpp`；`review.cpp` → `review_draw.cpp` + `review_annotations.cpp`。
验收：合成测试不变；review PNG/annotations sha 不变。

## 8. 测试、风险与回滚

测试：层内单测覆盖拆出文件；CLI 矩阵对比；每阶段 assessment 4 单元；同输入两跑
image/mask/content/annotations/review PNG 逐字节一致；零网络；空图/坏图/无内容/低重叠/
max_pages 等坏路径仍被覆盖；case 数不少于 common 11 / recognition 59 / purify 46。

| 风险 | 对策 |
|---|---|
| public 头改签名打断调用方 | 编译器 + grep 双查；同提交改 CLI/tests/docs |
| 序列化/顺序变化 | 先加契约测试；normalize 对比；字段名固定 |
| CLI 拆分引入行为变化 | B0 oracle；只移动不重写；逐项 diff |
| 文件移动破坏 include | 同提交更新；先移动后改逻辑 |
| 流程拆分改变算法/配置默认值 | 只搬函数不改参数；配置单测覆盖键覆盖/缺键/坏类型 |
| 阶段并行冲突 / 拆完更碎 | A 完成后才开 B/C、同文件单 owner；按触发做 D/E、每文件一句职责 |

回滚：每阶段独立提交，整段 revert；A1/A3 的 public 头变更单独提交；回滚后重跑 ctest +
assessment 确认回到基线，不留半拆分状态。

## 9. 文档与提交

同步：`outline.md` API 段、recognition/purify 的 spec 与架构 review 段、manual_review 两件、
`m1_coordination.md`（写作用域）、`coupling_review.md`（标已处理）。

提交用 Conventional Commits，如 `refactor(recognition): remove dead image param from dump`、
`refactor(cli): split main into modules`、`refactor(purify): split class flows`。提交前跑本层测试；
并行期不 commit。

## 10. 开放问题

`to_json` 放各层唯一 public 头（倾向）还是新 `serialize.hpp`；A3 用 `PurifyOptions.source_ids`
（倾向）还是新 `PurifyInput`；CLI 矩阵是否进 CI 由 Lead 定；D/E 触发见 §7。

## 11. 执行清单（全部完成）

- [x] A0 `normalize_artifacts.py` + 基线；A1 删两 dump 死参数；A2 `to_json` 下沉；
      A3 `source_ids` + P 多页下沉；A4 `load_options` 下沉；A5 `internal.hpp` 拆分
- [x] B0 `run_cli_matrix.py`；B1–B6 options/paths/events/config/pipeline/review_index
- [x] C1–C6 warnings/page_finalize/p_flow/video_flow/scroll_flow/api 收口
- [x] D1–D2 client→transport/request/config，prompt→store/render
- [x] E1 overlap→match/stitch；E2 ui→ui/scroll_region；E3 review→draw/annotations
- [x] 收尾：coupling_review 状态、m1_coordination、本 plan 结果

## 12. 执行结果（2026-11-13）

实际拆分后的目录（与计划一致）：

```text
src/cli/{main,options,paths,events,config,io,pipeline,review_index}.{cpp,hpp}
src/purify/{api,p_flow,video_flow,scroll_flow,page_finalize,warnings}.{cpp,hpp}
src/purify/internal/{image_ops,page_ops}.{hpp,cpp}
src/purify/stitch/{order,match,stitch}.cpp
src/purify/crop/{content_box,scroll_region}.cpp
src/purify/mask/{ui,overlay}.cpp
src/recognition/classify/{client,transport_curl,transport_stub,request_builder,
                          provider_config,prompt_store,prompt_render}.cpp
src/common/{review_draw,review_annotations}.cpp
```

关键结果：

- `src/cli/main.cpp` 只剩入口一行；`purify/api.cpp` 只做分派（P/V/S 在各自 flow）。
- 公共 API 新增 `to_json`/`load_options`（per layer）、`PurifyOptions.source_ids`；
  `dump` 死参数删除。
- 验证（干净重建后）：CTest 3/3；assessment 4/4；`normalize_artifacts --compare` 与拆分前
  基线无差异（仅时间/路径）/ 字节一致；CLI matrix 4/4 一致。
- 测试数量：common 11 / recognition 65 / purify 53 cases（新增 serialize/config/source_ids 用例），合计 129 cases / 971 assertions。

未做/后续：真实 VLM key smoke（环境无 key）；CLI 矩阵是否进 CI 由 Lead 决定。
