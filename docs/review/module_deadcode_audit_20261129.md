# 模块内耦合与死代码 / 啰嗦写法审计（2026-11-29）

> 范围：`src/` + `include/` 的生产代码（排除 `tests/`、`third_party/`、`build/`、`archive/`）。
> 口径：静态解析 + 调用图近似；**没有** `compile_commands.json`，因此未跑 clang-tidy/IWYU（见 §1.2）。
> 结论一句话：**层间干净、死代码几乎清完了，但"重复的小工具 + 巨型函数 + 手工反射"还很啰嗦。**

## 0. 摘要

| 维度 | 结果 |
|---|---|
| 生产文件 / 行 | 230 个 `.cpp/.hpp`，36,450 行（另有 2 个模板数据 `.inc`，241 行） |
| 函数定义 / 唯一名 / 调用边 | ≈840 / 649 / 340（唯一名近似） |
| 层间违规 | 0（无跨层内部头、无反向 include，层图无环） |
| **完全死代码** | **1 个函数 + 1 个仅测试用的转发函数 + 4 个死配置项 + 1 个死配置键** |
| 死字段 / 死文件 / 未调用公共 API | 4（全是 3.3 的死配置）/ 0 / 0 |
| 同一工具函数被复制 | `value_of` ×5、`rect_json` ×5、`to_gray` ×4、`Warning` ×3、`binary_ink_hysteresis` ×2、`median_spacing` ×2、补零 ×2 |
| 测试辅助代码重复 | 15 组同名 helper（`has_warning`×6、`blank_page`×5、`plot`×4…），≈250 行 |
| 静默失败 | 8 个公共 `dump()` 返回 `void`，4 处 `(void)` 丢弃 `Result` |
| 格式/检查 | 191 行 >100 字符；无 `.clang-format`/`.clang-tidy`；未开 `/WX` |
| 巨型函数（>300 行） | 9 个，最长 `stitch_systems_rows` 637 行 |
| 长参数（11 个） | 3 个 |

**判断**：上一轮（2026-11-21 单一真相/瘦身）把死代码清得很干净，本轮**不需要"大扫除"**；真正该做的是
**抽 4 类共享小工具（≈−280 行）+ 删 6 处死代码 + 拆 3 个巨函数**。后者不减行数，但决定可读性。

## 1. 方法与局限

### 1.1 做了什么

1. 解析 230 个生产文件，建立 **函数定义表**（列 0 起、非控制关键字的定义），统计每个名字在全仓的
   调用/声明/注释出现；
2. 用"唯一命名函数"建 **近似调用图**（同名重载/成员函数会被丢弃，宁缺毋滥）；
3. 对 6 个公共头提取 496 个字段候选，判"死"的口径是：**除 `api.hpp` 与 `config*.cpp` 外零引用**；
4. 用 12 行滑窗做 **跨文件重复块**检测；用正则扫常见啰嗦写法；按行数/参数个数找巨型函数；
5. 关键条目（死代码、重复、巨函数、长参数）都回到原文确认过行号；聚合数字的误差见 §1.2。

### 1.2 局限（不要把这些当结论）

- 没跑 clang-tidy / IWYU：**未检查未使用 include、未使用参数、未使用局部变量**；这些留给 CI 化之后。
- 调用图是"唯一名"近似：`dump`/`load` 这类泛名被丢弃；跨层边一律不作为结论，层内边只引用有
  include 证据的（如 meta→system）。
- 宏、模板实例化、函数指针（回调）不在图里；"死"= 仓库内静态无引用，不等于链接器视角。
- 没有量化运行时影响（那是 `perf_antipatterns_20261128.md` 的范畴，本文不重复）。

## 2. 模块内耦合

### 2.1 每层总览

| 层 | 模块数 | 层内 include 边 | 跨层 include 边 | include 自包含 | 调用自包含 |
|---|---:|---:|---:|---:|---:|
| common | 1 | 10 | 0 | 1.00 | 1.00 |
| recognition | 4 | 54 | 12 | 0.82 | 0.30 |
| purify | 9 | 151 | 25 | 0.86 | 0.62 |
| skeleton | 5 | 46 | 4 | 0.92 | 0.69 |
| measure | 5 | 97 | 14 | 0.87 | 0.58 |
| writers | 4 | 9 | 10 | 0.47 | 0.24 |
| cli | 1 | 36 | 28 | 0.56 | 0.57 |

"调用自包含"低不代表耦合差：`recognition` 0.30 主要是每条错误路径都调 `common::make_error`；
`writers` 0.24 是只吃上游值类型。**层内耦合要看下面三项**。

### 2.2 四个共享内部头（事实上的"层内 API"）

| 头 | 行数 | 被多少文件 include | 里面是什么 | 评价 |
|---|---:|---:|---|---|
| `src/skeleton/internal.hpp` | 293 | **16** | 灰度/线 run/系统核心/裁片/结构记号/印刷号/header 全放一起 | 层内"总头"，**约 29 个函数声明**（另有 3 个 struct 内联方法） |
| `src/purify/internal/image_ops.hpp` | 57 | **24** | 灰度/GrayImage/缩放/threshold/crop | 小而稳，是好的共享头 |
| `src/purify/internal/page_ops.hpp` | — | 17 | 页级缩放/有效区域 | 同上 |
| `src/measure/staff/staff_common.hpp` | 44 | **14** | 灰度/二值/中位数/谱线掩码/框重叠 | 合理，但被 `audit` 复制而不是复用（见 2.3c） |

结论：层内**没有子模块 API 边界**，共享头就是边界。`skeleton/internal.hpp` 是唯一需要治理的"总头"
（293 行、40 个声明，任何 skeleton 子模块都能拿到全部内部函数）。

### 2.3 三个具体的耦合问题

**(a) purify 存在真实双向依赖：`stitch ↔ system`。**

| 方向 | 位置 | 内容 |
|---|---|---|
| system → stitch | `src/purify/system/detect.hpp:13`（`#include "../stitch/system.hpp"`） | 检测器要用 `SystemBand` 数据模型 |
| stitch → system | `src/purify/stitch/system_seam.cpp`（`#include "../system/detect.hpp"`，调用 `detect_system_bands`） | 拼接要调检测器 |

这是本文唯一确认的**真环**。它还是"抽取留下的疤"：`detect.hpp` 的注释自己写着
"P1 阶段从 stitch/system_seam.cpp 原样抽出"，抽的时候只搬了函数、没搬数据模型，
于是检测器反过来依赖 stitch 的头。修法很小：把 `SystemBand`/线组模型提到 `purify/internal/`
一个中立头，`detect.hpp` 不再 include `stitch/`；`system_seam` 对检测器的调用保留（数据模型下沉即可断环）。

**(b) skeleton 的 `meta` 直接吃 `system` 的内部头（6 个文件）。**

```text
src/skeleton/meta/meta.cpp:10              #include "../system/marks.hpp"
src/skeleton/meta/meta_shared.cpp:9        #include "../system/marks.hpp"
src/skeleton/meta/meta_internal.hpp:7      #include "../system/marks.hpp"   ← 头文件传染
src/skeleton/meta/timesig_events.cpp:12    #include "../system/marks.hpp"
src/skeleton/meta/signature_helpers.cpp:11 #include "../system/marks_common.hpp"
src/skeleton/meta/measure_signatures.cpp:11#include "../system/marks_common.hpp"
```

连 `meta_internal.hpp` 都 include，意味着 meta 的每个编译单元都间接看到 system 的内部实现声明；
调用图上 `meta → system` 约 **23 个调用点**（`ink_band`、`glyph_components` 等）。
这些函数本质是"墨迹/字形几何"，应下沉到 `skeleton/internal.hpp`（或新的 `skeleton/ink.hpp`），
`system` 与 `meta` 同时依赖它，变成单向。

**(c) measure 的 `audit` 复制了 `staff` 的图像工具，而不是复用。**

`src/measure/audit/audit.cpp:57` 的 `to_gray` 与 `staff_common.cpp:17` **逐字节相同**（17 行）；
`audit.cpp:78` 的 `binary_ink_hysteresis` 与 `staff_common.cpp` 里的同名函数也只差局部变量名
（约 45 行，还把 `weak_ratio` 写成默认参数，多了一个隐式入口）。`audit` 与 `staff` 是兄弟模块，
本应共同依赖一个 `measure/detail/image.hpp`，现在是"复制耦合"——改一处必须记得改另一处。

### 2.4 两个"伪环"（不是问题，但会被脚本误报）

- `measure 根 ↔ tab`：`tab/geometry.cpp` include 的是层根叶子头 `../internal.hpp`，不是编排器；
- `recognition 根 ↔ classify`：`classify/*.cpp` include 的是层根 `../log.hpp`。

根目录同时放"编排器（api.cpp）"和"叶子工具（log.hpp/internal.hpp）"，模块归类就会出环。
要消掉统计噪声，把叶子头挪进 `internal/` 子目录即可（纯文件移动，行为不变）。

### 2.5 评级

| 层 | 层内耦合 | 理由 |
|---|---|---|
| common | 低 | 单模块 |
| recognition | 低 | 4 个模块、唯一共享头 `internal` 12 处 |
| purify | **中高** | stitch/system 真环 + 27 个头共用一个命名空间 |
| skeleton | **中高** | 293 行总头 + meta 穿透 system 内部头 |
| measure | 中 | 5 个模块，staff 占 62%，但边界清楚（`detail::staff/rest/headscan` 分命名空间） |
| writers | 低 | 4 个模块，只吃值类型 |
| cli | 中 | 组合根，但 review/dump 组装重复（见 4.4） |

## 3. 死代码

### 3.1 完全死（仓库内 0 引用，含测试）

| 位置 | 内容 | 建议 |
|---|---|---|
| `src/purify/deskew/rotate.cpp:67` | `Result<Mask> rotate_mask_nearest(const Mask&, double)` 20 行，无任何调用 | 删除；若为将来保留，写测试或注明触发条件 |

### 3.2 仅测试使用（生产 0 调用）

| 位置 | 内容 | 建议 |
|---|---|---|
| `src/skeleton/system/printed_glyph.cpp:270` | `text_digit_bitmap(int) { return printed::digit_bitmap(digit); }`，只有 `printed_number_test.cpp:49` 用 | 删转发，测试直接调 `printed::digit_bitmap`（同层内部头可见） |

### 3.3 死配置（用户能改，但没人读）

| 配置项 | 声明 | TOML | 读取处 | 问题 |
|---|---|---|---|---|
| `RestThresholds::Global.line_snap_deg` | `measure/api.hpp:481` | `measure.toml:60` | `rest_config.cpp:85` | 解析后**从未被使用** |
| `center_tol_deg` | `measure/api.hpp:482` | `measure.toml:61` | `rest_config.cpp:86` | 同上 |
| `hook_protrude_deg` | `measure/api.hpp:484` | `measure.toml:63` | `rest_config.cpp:88` | 同上 |
| `hook_row_gap_px` | `measure/api.hpp:485` | `measure.toml:64` | `rest_config.cpp:90` | 同上 |
| `thumbnail_format` | — | `recognition.toml:11` | **全仓无引用** | 连解析都没有，纯僵尸键 |

前四个比"死代码"更糟：**配置文档在骗用户**——改了不生效。要么接上（找到本该用它的判据），
要么从 TOML + struct + parser 三处一起删。`thumbnail_format` 直接删。

### 3.4 "准死"：只进 JSON、无行为影响（保留，但要标注）

- `measure::MeasureData.time_beats/time_beat_type`：由 CLI 从 crop 透传，只有 `measure/api.cpp:333`
  写进 JSON；没有任何读回用于判定。
- `purify::ScoreSystem.clipped_top/clipped_bottom`：`layout.cpp:191-193` 写，只有测试读；
  JSON 里也不导出（`serialize.cpp` 无此字段）。
- `purify::ScoreSystem.mark_rows`：`layout.cpp:290` 写，测试读，无导出。

这些字段不是错，但**占着公共 struct 的位置**，应加注释"仅 review/测试视图，不参与判定"，
否则下一位读者会以为有人消费。

### 3.5 没发现的问题（同样重要）

- **死字段只有 3.3 的那 4 个**（全是配置项）：496 个公共字段候选里，其余全部有生产引用；
- **死文件 0**：每个 `.cpp` 至少有一个被调用的函数；
- **未调用的公共 API 0**：`api.hpp` 声明的函数全部有生产调用（上一轮瘦身有效）。

### 3.6 第二轮补充：`enable_ai_review` 也是死配置

| 环节 | 位置 |
|---|---|
| 配置键 | `configs/measure.toml:7`（注释还写着"true 时 read_measure 记 warning"） |
| 解析 | `src/measure/config.cpp:57` → `ReadOptions.enable_ai_review` |
| 覆盖 | `src/cli/pipeline_measure_stages.cpp:180`：无条件 `measure_options.enable_ai_review = false;` |
| 唯一读点 | `src/measure/api.cpp:238`（该分支从 CLI 永远不可达） |

这就是"配置项存在、代码有分支、文档说可配"的三方不一致。M3 已经决定 AI 审核不接线，
那就把键 + 字段 + 分支一起删；如果还想留给后续，至少让 CLI 在配置为 true 时**警告**而不是静默覆盖。

### 3.7 `dump()` 系列静默吞错（违反 AGENTS "不静默失败"）

8 个公共 `dump()`（recognition/purify/skeleton/measure×4/writers）**全部返回 `void`**，
内部用 `(void)` 丢弃 `Result`：

```text
src/measure/evidence/dump.cpp:35    (void)detail::write_result_json(...)
src/purify/evidence/dump.cpp:129    (void)common::encode_png(...)
src/purify/evidence/dump.cpp:187    (void)common::write_review(...)
src/purify/evidence/dump.cpp:193    (void)common::encode_png(...)
```

写 PNG/JSON 失败既没有返回值、也没有 stderr 记录。虽然 dump 是 dev/review 路径，
但 AGENTS §2.3 把"不静默失败"列为红线。建议二选一：
`Result<void> dump(...)`（调用方只有 CLI 与测试，改动可控），或至少失败时 `std::cerr` 一行。

### 3.8 格式与检查：规则有、工具没有

| 项 | 现状 | 后果 |
|---|---|---|
| 行宽 >100 字符 | **191 行 / 24 文件**（其中 129 行集中在 `tab_glyph_svg_templates.cpp`、`tab_glyph_templates.cpp` 两个模板数据文件；真实代码约 62 行） | AGENTS §3.2 写 100，无人检查 |
| `.clang-format` | **不存在** | AGENTS §3.7 要求"通过 clang-format"，实际无法执行 |
| `.clang-tidy` / `.editorconfig` | 不存在 | 静态检查无配置 |
| `/WX`（警告即错误） | 未启用，只有 `/W4` | 警告可长期堆积 |
| 命名空间级可变变量 | **0**（脚本确认） | 无隐藏全局状态，是好的 |

结论：**格式/静态检查这条属于"规则存在、工具缺席"**，和配置接线的问题同源——
靠人记，不靠机器。

## 4. 重复与啰嗦（"代码应该简洁"）

### 4.1 同一个工具函数被复制

| 函数 | 份数 | 位置 | 每份行数 | 建议 |
|---|---:|---|---:|---|
| `value_of<T>(json, key, fallback)` | **5** | `measure/config.cpp:22`、`measure/staff/rest_config.cpp:26`、`purify/config.cpp:15`、`recognition/config.cpp:15`、`skeleton/config.cpp:40` | 24 | 上移 `common::json_value<T>`，5 份删除（≈−120 行） |
| `rect_json(Rect)` | **5** | `measure/api.cpp:71`、`measure/evidence/staff_dump.cpp:17`、`measure/evidence/audit_dump.cpp:14`、`skeleton/api_json.cpp:16`、`purify/evidence/serialize.cpp:10`（`content_rect_json`） | 2 | `common::rect_to_json(Rect)` 返回 `Json::array`；同时删掉 4.6 的字符串往返 |
| `to_gray(Image)` | **4** | `purify/normalize/color.cpp:83`、`skeleton/system/preprocess.cpp:16`、`measure/staff/staff_common.cpp:17`、`measure/audit/audit.cpp:57` | 17 | measure 内两份逐字节相同 → 合并到 `measure/detail/image.hpp`；purify/skeleton 各自的表示不同，保留 |
| `binary_ink_hysteresis(gray, ratio)` | 2 | `measure/staff/staff_common.cpp`、`measure/audit/audit.cpp:78` | ≈45 | 与 `to_gray` 一起下沉到 `measure/detail/image.hpp`（顺带去掉默认参数这个隐式入口） |
| `struct Warning{code,message,where}` | **3** | `measure/api.hpp:95`、`skeleton/api.hpp:216`、`purify/api.hpp:91` | 5 | 上移 `common::Warning`，三层 `using` 别名过渡 |
| `median_spacing(centers)` | 2 | `purify/stitch/system.cpp:50`、`purify/system/detect.cpp:317` | 16 | 提到 `purify/internal/` 一份，签名统一为 `std::span<const int>` |
| 补零编号 | 2 | `purify/evidence/dump.cpp:33`（`page_number`）、`purify/page_finalize.cpp:19`（`pad_id`） | 8 | 同一层内合并为一个 `pad_id(int, int width)` |

**为什么值得做**：这些不是"风格洁癖"，而是**同一语义的 N 份实现会独立漂移**。
`value_of` 里对 JSON 类型的容错规则（bool/integral/number + catch）今天五份一样，明天改一份就分叉。

### 4.2 复制的逻辑块（12 行窗口检测）

| 逻辑 | 位置 | 说明 |
|---|---|---|
| 系统带/线组分组 | `purify/stitch/system.cpp:50`、`purify/system/detect.cpp:245`、`:317`、`purify/stitch/system_seam.cpp:490` | 同一套"线中心间距 → 分带"逻辑，4 处近似 |
| 灰度转换 `to_gray` | `measure/audit/audit.cpp:57` 与 `measure/staff/staff_common.cpp:17` | 逐字节相同（见 2.3c） |
| dump 双写 | `cli/pipeline_measure_stages.cpp:90-102` 与 `:290-310` | 同一批 dump 调用写两遍：`dump_root` 一遍、`review_root/<group>/<song>/json` 一遍，只差 `DumpOptions.dir` |

### 4.3 巨型函数与长参数

| 行数 | 函数 | 位置 | 为什么难读 |
|---:|---|---|---|
| **637** | `stitch_systems_rows` | `purify/stitch/system_rows.cpp:1687` | 收集/切半/合并/打包四个阶段 + 灰度惰性缓存 + 局部状态，全在一个栈帧 |
| 483 | `find_template_noteheads` | `measure/staff/head_scan.cpp:276` | 模板扫描 + 复核 + 去重 + 网格吸附 |
| 465 | `stitch_systems_ordered` | `purify/stitch/system.cpp:310` | 与上面同一职责的另一条路径（见 perf 清单 P1：两条都跑） |
| 377 | `read_staff_symbols` | `measure/staff/staff_symbols.cpp:170` | 符头/符干/梁/尾/临时记号/附点/连音弧的顺序编排 |
| 372 | `build_measure_cell` | `skeleton/measure_cells.cpp:91` | 裁片 + header 切 + 行结构 |
| 362 | `audit_measure` | `measure/audit/audit.cpp:283` | 扣线/扣符号/连通域/分类 |
| 325 | `detect_band_header` | `skeleton/meta/meta.cpp:36` | 谱号/调号/拍号三套检测串行 |
| 318 | `load_options` | `skeleton/config.cpp:86` | 百余个键的手工映射（纯样板） |
| 305 | `write_page_review` | `cli/review_page.cpp:599` | 四种 stage 的分支 + 行重排 |

| 参数个数 | 函数 | 位置 |
|---:|---|---|
| 11 | `process_system_plan` | `skeleton/api.cpp:786` |
| 11 | `fallback_header_right` | `skeleton/meta/meta_shared.cpp:71` |
| 11 | `detect_connectors` | `measure/staff/connector_scan.cpp:182` |

长参数列表通常说明"缺一个上下文结构体"（如 `PlanContext`/`HeaderWindow`）。不必为每个都建类，
但 11 个参数已经超过人一次能记住的上限。

### 4.4 手工反射：加一个字段要改三处

`measure::StaffSymbolTimings` 有 **13 个字段**，但 CLI 只汇总/上报 **10 个**：

```text
struct 13 个（accidentals/dots/connectors 是后来加的）
pipeline_measure_stages.cpp:117-126   只累加前 10 个
pipeline_measure_stages.cpp:142-151   只写前 10 个键
```

也就是说 `accidentals`/`dots`/`connectors` 的耗时**每格都在测**
（`staff_symbols_extra.cpp:23,30`、`staff_symbols.cpp:543`），**测完就丢**。
这不是"将来会漏"，是已经漏了：改 struct 的人加了字段，改 CLI 的人不知道。
修法二选一：补进求和 + JSON（推荐，`outline.md` §3 的 `staff.done` 字段表也要同步），
或删掉这三个字段停止测量。

加一个计时字段要同时改 struct、求和、JSON 三处，漏一处就静默丢数据。同理：

- `measure.done`（:311-320）与 `run.finished`（:321-331）重复了 9 个字段，两份必须手工同步；
- `staff_symbols` 被遍历了 **3 次**（:63-65 建索引、:103-112 计数、:116-131 求和），本可一趟；
- `symbol_it` 的查找写了 **2 遍**（:232-234 用 `nullptr`、:257-260 用 `kEmptySymbols`），
  建议统一成一个 `const StaffSymbols* find_symbols(int index)`（找不到返回 `kEmptySymbols`）。

### 4.5 CLI 里的业务判断（不只是"编排"）

`src/cli/pipeline_stages.cpp:49-79` 里，`prepare_purify_options` 写死了 P/V 的层内策略：

- V → 强制 `stitch_gaps/clean_video_ui/system_stitch = true`；
- P → `max_side_px` 抬到 8192、`enable_denoise = false`、`min_deskew_deg >= 2.0`。

注释自称"纯编排参数装配"，但这些是**对图像性质的知识**（P 扫描线淡、V 有 UI），属于层策略。
更合适的落点是 `purify` 的 options 默认值/`class` 分支（purify 已经按 class 分流），
CLI 只传 `cls` 和 flag。这与 review 归属计划里的"CLI 只编排"是同一条线。

### 4.6 小毛病（都是一行级）

| 位置 | 问题 | 修法 |
|---|---|---|
| `common/image.cpp:66` | `rect_to_json_string` 返回字符串，两个调用方 `Json::parse` 回来（`review_annotations.cpp:47`、`purify/evidence/serialize.cpp:11`） | 改成返回 `Json`，删字符串版；4.1 的 5 份 `rect_json` 一并消失 |
| `cli/pipeline_stages.cpp:63` | `if (...) {        options.original_png_dir =` 一行两个语句 | 换行 |
| `cli/review_page.cpp:635-640` | 嵌套三目算 `stage_name` | `stage_name(ReviewStage)` 小函数 |
| `cli/review_page.cpp:654-657` | `char name[80]` + `snprintf` | `std::string` + `std::format`/拼接 |
| `cli/pipeline_measure_stages.cpp:256` | `static const measure::StaffSymbols kEmptySymbols;` 空对象当哨兵 | 与 4.4 的查找函数合并，返回指针或 `optional` |
| `measure/api.hpp:484-485` | `RestTypeSpec` 前两项（全/二分休止）**数值完全相同** | 要么删一项，要么注释说明"靠模板区分，参数故意相同" |
| `include/aiaomr/purify/api.hpp:145` | `original_png_dir` 是"落盘路径"混进 options（数据/IO 混在参数里） | 与 dump/review 的路径统一由 CLI 传 `DumpOptions` |

### 4.7 测试辅助代码重复（≈250 行）

15 个同名 helper 定义在多个测试文件里：

| helper | 份数 | 说明 |
|---|---:|---|
| `has_warning` | **6** | purify/skeleton/writers 三层的测试各写一遍 |
| `blank_page` | **5** | 造空白页 |
| `plot` | **4** | 画像素 |
| `make_system` | 3 | 造 `SystemBand`/`ScoreSystem` |
| `paint_line` | 3 | 画横线 |
| `make_page` / `make_crop` / `fill_rect` / `draw_staff` / `make_plans` | 2 | 各自复制 |

31 处定义、合计 ≈250 行。测试代码也是代码，也会漂移（`blank_page` 的默认尺寸已经在不同文件里不一致）。
建议建 `tests/support/` 共享头（`image.hpp`/`page.hpp`/`skeleton.hpp`/`measure.hpp`），
各层测试 target 加 include 路径即可；AGENTS §3.4 本来就允许 `tests/fixtures` 跨层共享。

### 4.8 未使用参数 / 未使用 include（抽查）

| 位置 | 问题 | 证据 |
|---|---|---|
| `skeleton/meta/timesig_events.cpp:148` | `detect_time_signature_events(..., bool video_scale, ...)` 的 `video_scale` 在函数体内 0 引用 | 全文件该名字只出现 1 次（参数声明） |
| `skeleton/crop/crop.cpp:197` | `clip_header(..., float deg)` 的 `deg` 在函数体内 0 引用 | 函数体只用了 `header_right`/`boxes` |
| `purify/deskew/rotate.cpp:11` | include `../internal/page_ops.hpp`，文件内 0 个该头声明的符号 | 只用到 `common::` 与 OpenCV |

另有 **41 个"疑似未使用 include"候选**（脚本口径：头的声明符号是否在 including 文件里出现）。
误报率高（类型别名、模板、只用到传递包含的类型），**不要按清单盲删**；要么接 IWYU，
要么逐个手工确认。上面 3 条已人工确认。

## 5. 建议批次（按性价比，不写工期）

| 批次 | 内容 | 预计改动量 | 风险 | 验收 |
|---|---|---|---|---|
| **B1 删死代码** | `rotate_mask_nearest`、`text_digit_bitmap`、4 个 rest 死键、`thumbnail_format` | ≈−50 行 | 极低 | ctest；`--dump` 逐字节一致（删的东西不产出） |
| **B2 common JSON 工具** | `common::json_value<T>` + `common::rect_to_json`；删 5 份 `value_of`、5 份 `rect_json`、字符串往返 | ≈−160 行 | 低（纯头内模板） | 配置单测（键覆盖/缺键/坏类型）全绿；`config_test` 不变 |
| **B3 measure 图像工具** | 抽 `measure/detail/image.hpp`，`audit` 与 `staff` 共用 `to_gray` / `binary_ink_hysteresis` | ≈−80 行 | 低 | staff/audit 单测；dump 一致 |
| **B4 common::Warning** | 3 份同构 struct → 1 份 + 三层 `using` 别名 | ≈−15 行（概念 −2） | 中（动 3 份公共头） | 各层 JSON 字段名不变；API 契约测试 |
| **B5 拆巨函数** | 优先 `stitch_systems_rows`（637）与 `write_page_review`（305，与 review 外移合并做） | 行数不变 | 中 | 行为不变：V/S 拼页与 review PNG 逐字节 |
| **B6 CLI 去重** | `dump_both()`、`push_cell_failure()`、`count_staff_symbols()` 一趟；`measure.done`/`run.finished` 共用 payload；补齐或删掉 3 个 timing | ≈−60 行 | 低 | `--json` 事件字段不变（逐键比对） |
| **B7 测试基建收口** | `tests/support/` 共享 `has_warning`/`blank_page`/`plot`/`make_system`/`paint_line` 等；删 31 处重复定义 | ≈−200 行 | 低（只动测试） | 各层测试全绿；case 数不变 |

顺序：B1 → B2 → B3 → B4 → B6 → B7 → B5（B5 最后，因为它最容易引入行为差异）。
其中 B4 与 `20261129review_ownership_plan.md` 的 common 白名单一致（值类型 + 跨 3 层使用）。

## 6. 复核命令

本文的聚合数字来自一次性脚本（口径见 §1.1：列 0 起的函数定义、唯一命名调用图、`api.hpp` 4 空格缩进的
字段候选）。关键条目都可以用下面的命令直接复核：

```powershell
# 1) 完全死函数：全仓只出现一次的名字
Select-String -Path src\*\*.cpp,src\*\*\*.cpp -Pattern 'rotate_mask_nearest'

# 2) 仅测试使用
Get-ChildItem src -Recurse -Filter *.cpp | Select-String -Pattern 'text_digit_bitmap'

# 3) 死配置：TOML 里有、struct 里有、实现里没有
Select-String -Path configs\measure.toml -Pattern 'line_snap_deg|center_tol_deg|hook_protrude_deg|hook_row_gap_px'
Select-String -Path src\*\*.cpp,src\*\*\*.cpp -Pattern 'line_snap_deg|center_tol_deg|hook_protrude_deg|hook_row_gap_px'

# 4) 重复的 JSON 取值模板
Select-String -Path src\*\*config.cpp,src\*\*\*config.cpp -Pattern '^T value_of'

# 5) 超长函数（按文件行数近似）
Get-ChildItem src -Recurse -Include *.cpp | ForEach-Object {
  [pscustomobject]@{ Path = $_.FullName.Substring((Get-Location).Path.Length + 1)
                     Lines = (Get-Content $_.FullName).Count }
} | Sort-Object Lines -Descending | Select-Object -First 20
```

## 附录 A：死代码完整清单

```text
src/purify/deskew/rotate.cpp:67                  rotate_mask_nearest            0 引用
src/skeleton/system/printed_glyph.cpp:270        text_digit_bitmap              仅测试
include/aiaomr/measure/api.hpp:481               line_snap_deg                  仅解析
include/aiaomr/measure/api.hpp:482               center_tol_deg                 仅解析
include/aiaomr/measure/api.hpp:484               hook_protrude_deg              仅解析
include/aiaomr/measure/api.hpp:485               hook_row_gap_px                仅解析
configs/recognition.toml:11                      thumbnail_format               无解析、无引用
```

## 附录 B：重复块位置（12 行窗口，跨文件）

```text
purify/stitch/system.cpp:50 / purify/system/detect.cpp:245,317 / purify/stitch/system_seam.cpp:490
    → 线中心 → 带分组
measure/audit/audit.cpp:57 / measure/staff/staff_common.cpp:17
    → to_gray（逐字节相同）
cli/pipeline_measure_stages.cpp:90-102 / 290-310
    → dump 双写
measure/api.cpp:71 / evidence/staff_dump.cpp:17 / evidence/audit_dump.cpp:14 / skeleton/api_json.cpp:16
    → rect_json
```

## 附录 C：本文没有覆盖、建议后续补的检查

1. **未使用 include**（IWYU）：需要 `compile_commands.json`；建议在 `dev-ninja` preset 打开
   `CMAKE_EXPORT_COMPILE_COMMANDS`，再跑一次 `include-what-you-use`。
2. **未使用参数/局部变量**：MSVC `/W4` 已能报一部分，建议把警告当错误的那一档加进 CI（先清存量）。
3. **重复代码的语义级检测**：本文只做 12 行字面滑窗，跨文件改写（变量名不同）会漏；
   可用 `dupl`/`simian` 一类工具再跑一轮。
4. **运行时死分支**：配置项恒为 false 的分支（如 `enable_ai_review`）是否该整段删除，属产品决策。
