# M1 耦合与拆分 review

> 状态：v1.0（2026-11-13）。对象：当前 `src/` + `include/aiaomr/`（约 7.9k 行 C++）。
> 问题：有没有"因为耦合而应该拆分"的文件？本文件只做诊断，不改代码。
> 方法：include 图、CMake target 依赖、单文件职责/LOC、公共头契约、重复序列化与死参数检查。

## 0. 结论

- **层边界没有违规**：没有跨层 include 内部头，没有层内直接依赖别的层实现；CMake 也按
  `aiaomr_recognition_api`（INTERFACE）隔离了 purify → recognition 的头依赖。
- 需要拆的不是"层间耦合"，而是 **单文件承担了多个变化原因**（SRP），以及 **CLI/序列化对
  层内字段的隐式契约**。按优先级：
  - P0：`src/cli/main.cpp`（582 行，编排 + 配置 + 序列化 + 路径策略 + review index）。
  - P1：`src/purify/api.cpp`（527 行，P/V/S 三条流程 + finalize + 警告 + 分派）。
  - P1：`src/recognition/classify/client.cpp`（350 行，transport + 请求体/schema + stub + 配置）。
  - P2：`prompt.cpp`（358 行）、`stitch/overlap.cpp`（332 行）、`mask/ui.cpp`（304 行）、
    `common/review.cpp`（269 行）。
- 另有 5 处**不是拆文件、但属于耦合债**的小清理（死参数、重复序列化、CLI 特判 P 类、
  配置键两处维护、internal.hpp 渐胖），建议先清这些，再谈拆文件。

## 1. 边界检查（结论：无违规）

| 依赖边 | 是否允许 | 证据 |
|---|---|---|
| `cli → 五层 public API` | 是（只编排） | `src/cli/main.cpp` 只 include `aiaomr/*/api.hpp` |
| `purify → recognition/api.hpp` | 是（层间只过 public API） | `include/aiaomr/purify/api.hpp`；CMake 链 `aiaomr_recognition_api`（INTERFACE，仅头） |
| `purify/recognition → common` | 是（共享内核） | 各 `src/<layer>/**` 只 include `aiaomr/common/api.hpp` |
| 跨层 internal 头 | **未发现** | `internal.hpp`/`recognize.hpp`/`log.hpp` 只在同层内使用 |
| OpenCV 类型进 public API | **未发现** | public 头只用 `common::Image/Rect`；OpenCV 只在 `.cpp` |
| CMake 隐式耦合 | 可接受 | `aiaomr_common` 的 OpenCV 是 PRIVATE；`aiaomr_purify` 不链接 curl/AI |

测试的耦合是**同层内部测试**：`recognition_api_test`/`client_test` include
`../../classify/client.hpp`、`../../recognize.hpp`。这不算层违规，但意味着拆 `client.cpp`/
`recognize.hpp` 必须同步改测试，成本要算进去。

## 2. 建议拆分的文件（按优先级）

### P0 · `src/cli/main.cpp`（582 行）——最容易继续膨胀

现在一个文件里同时有：

1. CLI11 参数定义与校验（`main`、`run_command` 开头）；
2. 输入发现：图片扩展名、自然排序、song 名 ASCII 化（`has_image_extension`、`natural_less`、`collect_images`、`ascii_song_name`）；
3. 配置：读 TOML、合并 recognition/purify 两节、键→options 映射（`load_merged_config`、`config_value`、`make_recognize_options`、`make_purify_options`）；
4. 编排：逐图 recognize、P 类逐页 purify、V/S 一次 purify、prompt/dump/review 触发；
5. 路径策略：`--out`、`--dump`、`--review-root`、`--review-group` 的目录组合；
6. 序列化：`profile_to_json`、`purified_report_to_json`、事件 JSON；
7. review index.json 的读改写（`update_review_index`）；
8. 退出码/错误事件（`fail`）。

耦合点（证据）：

- 直接知道 recognition/purify 的 DTO 字段并重复序列化：`profile_to_json`（L172）与
  `src/recognition/evidence/dump.cpp` 的 profile 序列化重复；`purified_report_to_json`（L190）
  没有对应的层内实现。
- 直接知道 P 类语义：L482–495 手工逐页调用、覆盖 `index`/`source_id`；这是层内行为，CLI 不该特判。
- 配置键与默认值在 CLI 和 layer 头文件各维护一份（`make_*_options` vs `RecognizeOptions/PurifyOptions` 默认值）。

建议拆分（行为不变）：

```text
src/cli/
  main.cpp            # <=120 行：CLI11 定义 + 分发
  options.hpp/.cpp    # RunOptions + 参数校验
  paths.hpp/.cpp      # 图片发现/自然排序/song 名/时间戳/输出目录策略
  config.hpp/.cpp     # TOML 合并 + 键→options（或下沉到各层，见 §3）
  events.hpp/.cpp     # JSON 事件/错误输出
  pipeline.hpp/.cpp   # run_command 的编排（不碰字段序列化）
  review_index.hpp/.cpp
```

验收：`main.cpp` 不再出现 `PurifiedPage`/`ImageProfile` 字段名；序列化改由层 API 提供
（§3-2）；assessment 4 单元 review/report 输出与当前逐字节一致（或 diff 仅时间戳）。

### P1 · `src/purify/api.cpp`（527 行）——三条流程挤在一个文件

现在包含：

- `finalize_page`（缩放/重算 content/mask/seams，L98）；
- `process_clean_page` + `purify_clean_pages`（P，L154/L239）；
- `purify_video_frames`（V，L297）；
- `purify_scroll_frames`（S，L359）；
- `append_stitched_pages`/`append_warnings`/`to_purify_class`（公共拼装）；
- public 分派与 `dump` 转发（L476–522）。

同时 include 了 12 个内部模块头，任何一条流程改动都要碰同一个文件；M2 skeleton 接入、
V/S 校准都会继续改它。

建议：

```text
src/purify/
  api.cpp              # 公共函数 + class 分派（<=100 行）
  p_flow.cpp           # P 单页/多页流程
  video_flow.cpp       # V 帧序/去重/拼接
  scroll_flow.cpp      # S 长图切段/拼接
  page_finalize.cpp    # finalize_page + append_stitched_pages
  warnings.hpp         # code/message 常量与 add_warning
```

验收：三条流程可分别测试；`api.cpp` 不再 include 具体算法头。

### P1 · `src/recognition/classify/client.cpp`（350 行）——transport 与"请求协议"混在一起

一个文件里同时有：环境变量/配置解析、libcurl 请求、OpenAI 兼容 JSON body、stub 文件读取、
base64、错误映射、`chat/completions` URL 拼接。真正会独立变化的是：HTTP 实现（libcurl/
测试 transport）、provider 协议（DeepSeek/OpenAI 兼容）、stub 回放。

建议：

```text
src/recognition/classify/
  client.cpp           # 只保留 HttpTransport 接口 + request_classification 门面
  transport_curl.cpp   # perform_curl_request
  transport_stub.cpp   # load_stub_response
  request_builder.cpp  # build_request_body/base64/url
  provider_config.cpp  # env/DeepSeekConfig 解析
```

注意：`HttpTransport` 接口是测试注入点，拆分时要保持接口位置（`client.hpp`）稳定，否则
`client_test` 全部要改。

### P2 · `src/recognition/classify/prompt.cpp`（358 行）

职责：文件读取 + `versions.toml`/sha 校验 + suffix 模板解析/渲染 + 默认路径解析。
模板引擎（`parse_placeholders`/`render_suffix_line`/`check_section_balance`）与资产加载
（`load_prompt_assets`/sha）变化原因不同。

建议：`prompt_store.cpp`（加载 + 版本/sha）与 `prompt_render.cpp`（suffix 模板），
`PromptAssets` 留在 `prompt.hpp`。

### P2 · `src/purify/stitch/overlap.cpp`（332 行）

职责：NCC 匹配（`ncc_strip`/`region_ncc`/`match_vertical`）、帧相似度/去重、接缝选择、
拼接画布与 mask 并集。建议拆 `match.cpp`（相似度/重叠估计）与 `stitch.cpp`（拼页/接缝），
`order.cpp` 不动。

### P2 · `src/purify/mask/ui.cpp`（304 行）

职责：UI 检测（长暗行/列、固定色块、滚动条）与 `scroll_content_rect`（S 专用内容区提取）。
后者属于 S 流程，建议移到 `crop/scroll_region.cpp` 或 `scroll_flow` 的辅助文件；UI 检测本身
是一个 cohesive 策略文件，可在新增判据时再按 detector 拆。

### P2 · `src/common/review.cpp`（269 行）+ `common/api.hpp` 的 review 段

`write_review` 同时做：颜色解析、图元绘制、legend/footer、大图缩放、annotations.json 组装、
目录创建。建议拆 `review_draw.cpp`（OpenCV 绘制）与 `review_annotations.cpp`（JSON/缩放），
`write_review` 只做编排。`common/api.hpp` 现在混了 5 组契约（Result/Error、Rect、Image IO、
JSON+配置+sha、Review），暂不急着拆公共头，但如果 M2 再加 review 类型，建议把 review 移到
`include/aiaomr/common/review.hpp`。

## 3. 不是"拆文件"，但属于耦合债（建议先做，低成本）

1. **~~两个 `dump` 各有一个死参数~~（已处理，A1，2026-11-13）**：
   - `src/purify/evidence/dump.cpp` 的 `sources` 参数未命名、完全不使用；`include/aiaomr/purify/api.hpp`
     注释仍写"before/after/mask/stitch"与"供 before 对照"（before/mask 已删除）；
     CLI 仍在 `main.cpp:516` 准备并传入原图 span，白占内存/接口噪声。
   - `src/recognition/evidence/dump.cpp` 的 `image` 参数同样未命名、不使用；public 头注释仍写
     "只写文字标签…page_001.png"，实际只写 `page_XXX.profile.json`。
   已删掉 `recognition::dump` 的 image 参数与 `purify::dump` 的 sources 参数，CLI 不再传，
   同步 tests/docs。这是当前最明确的"耦合残留"，也是公共头注释与实现不一致的地方。
2. **profile/report 序列化两处维护**：recognition dump 自己拼 profile JSON，CLI 又有一份
   `profile_to_json`；purify 的 report JSON 只在 CLI。建议在层 public API 增加
   `common::Json to_json(const ImageProfile&)` / `to_json(const PurifiedSet&)`，dump 与 CLI 共用，
   CLI 不再知道字段列表。
3. **CLI 特判 P 类**：`purify(span)` 已能处理 P 多页，但 source_id/index 的赋值语义在 CLI 里手工做。
   建议让 `purify(span)` 接收输入 source ids（或 options 里带），P 多页一次调用返回完整页面；
   CLI 只负责传文件名。这样 CLI 不再依赖"P 是逐页独立"的内部约定。
4. **配置键两处维护**：TOML 键→options 的映射在 CLI，默认值在 layer 头；建议把
   `from_json`/`load_options` 放各层（读 `common::Json` 子表），CLI 只负责定位/合并配置文件。
5. **`purify/internal.hpp` 渐胖**：目前约 2.8 KB 工具集，随流程拆分建议分成
   `internal/image_ops.hpp`（to_gray/downscale/resize/otsu/crop）与 `internal/page_ops.hpp`
   （count_ink/scale_rect/effective_*），避免成为新的"上帝头"。

## 4. 不建议拆 / 暂不拆

- `common/api.hpp`：公共头拆分会影响所有层 include，收益暂时小于成本；先只考虑 review 段。
- `recognition/api.cpp`（288 行）：编排/契约函数较强内聚，等 contract 测试变多再拆。
- `purify/evidence/dump.cpp`、`recognition/evidence/dump.cpp`：单一职责，不拆。
- 测试辅助文件（`synthetic.hpp`/`test_helpers.hpp`）：只服务本层测试，不算生产耦合。
- `ImageProfile` 放在 recognition 公共头：这是有意的层契约（purify 通过 INTERFACE 头消费），
  不是文件拆分问题；如未来 skeleton 也消费更多 DTO，再评估统一放入 `common`。

## 5. 建议执行顺序

1. **先清 §3 的 1–2**（死参数 + 序列化下沉）：小 diff、立刻减少 CLI/层字段耦合，风险低。
2. **拆 `cli/main.cpp`**：纯机械；改前先加一条 CLI 端到端 golden（现有 assessment 可当 oracle），
   拆完保证 4 单元 review/report 不变。
3. **拆 `purify/api.cpp`**：在 M2 skeleton 接入前完成，否则三条流程和 skeleton 适配会继续挤一起。
4. **拆 `client.cpp`/`prompt.cpp`**：在真实 VLM key 可用、provider 需要校准时做。
5. **拆 `overlap.cpp`/`ui.cpp`/`review.cpp`**：按 M5 V/S 校准和 review 需求触发，不提前拆。

每一步都保持 public API 不变（除 §3-1 的删参数），先跑 `ctest` + 4 单元 assessment，
再报告真实输出。
## 6. 处理状态（2026-11-13）

本 review 列出的拆分与耦合债已在 `20261113decouple_plan` 中全部执行，行为保持不变
（干净重建后 CTest 3/3、assessment 4/4、normalize 对比字节一致、CLI matrix 4/4 一致）：

- 死参数：`recognition::dump` 删除 `image`、`purify::dump` 删除 `sources`。
- 序列化：两层新增 `to_json`，CLI 不再有 DTO 字段序列化。
- P 多页：`PurifyOptions.source_ids` + 层内处理，CLI 删除 P 特判。
- 配置：两层新增 `load_options`，CLI 只定位/合并配置。
- 文件拆分：`cli/main`、`purify/api`、`classify/client`、`classify/prompt`、`stitch/overlap`、
  `mask/ui`、`common/review` 均按 §2 建议拆分；`purify/internal.hpp` 拆为
  `internal/{image_ops,page_ops}`。
- 未处理（有意保留）：`common/api.hpp` 的 review 段未外移；`recognition/api.cpp` 未拆。
  触发条件见 decouple plan §7/§10。
