# 第二阶段语义审计：量纲 / 页面比例 / cap / 假契约

- 日期：2026-11-29
- 范围：`src/skeleton/**`、`src/measure/**`、`src/writers/**`、`src/cli/**`、`python/aiaomr_assess/**`、`assessment/**/manifest.json`（第二遍，扩展 purify 之外的层）。
- 方式：**只读**。grep 模式 + 关键文件人工读码；行号为审计时工作树当前值（并行任务可能移动行号）。未跑运行时测量。
- 写作用域：仅本文件（`docs/archive/review/**`）。未改生产代码/config/tests，未 commit。

## 1. 结论摘要

- 第二阶段发现 **P0 5 项、P1 12 项、P2 10 项**。
- 最危险的三类：
  1. **长度当面积**：`flag_scan.cpp:106` 的 `min_area=max(4,0.10*deg)` 与同文件 `:273` 的 `0.04*deg*deg` 自相矛盾；
  2. **class 驱动分支**：skeleton/measure 仍用 `video_scale`/`InputClass` 切换几何口径（skeleton `sort_systems`、meta/tab 阈值），与 M4 起显式 `stitch_domain` 的方向冲突，且 ordered_sequence 页序会被 V 排序覆盖；
  3. **cap 静默丢数据/假契约**：`max_pages` warning 后 `break`、`crop_scaled` 提示“not scaled”但实际不缩放、`max_ui_cover` 只 warning。
- 量纲基线（下文反复引用）：`deg = 谱线间距（长度）`；面积必须是 `deg*deg`；页面比例（`image.width/height * k`）只允许用于**版面分区**，不能用于字形/墨量几何；绝对 px 只允许出现在图像边界/取整保护处，并且必须命名。

## 2. P0（正确性 / 数据丢失 / 契约欺骗）

### P0-1 `flag_scan.cpp:106`：长度当面积（deg 冒充 deg²）
- 位置：`src/measure/staff/flag_scan.cpp:106` `min_area = max(4, round(0.10*deg))`；同文件 `:273` 为 `max(4, round(0.04*deg*deg))`。
- 事实：符尾连通域面积（px²）与 `deg`（长度）比较；deg≈17 时阈值约 1.7 而不是 `deg²` 量级（约 11）。
- 为什么错：面积判据的量纲必须是长度²；同文件另一处已是 deg²，说明遗漏而非有意。
- 量级：V 截图 deg 缩放变化时阈值从 ~2px² 到 ~4px² 抖动；会漏掉小符尾/收进噪声连通域，影响 staff 符尾计数与后续 measure 语义。
- 建议：统一为 `min_area = max(4, round(kFlagMinAreaDeg2 * deg * deg))`；在 `SkeletonThresholds`/measure config 命名 `*_min_area_deg2`。
- 验证：构造 7x7/9x9 连通域在两种 deg 下的通过率；对 da_shi/hanabi staff dump 前后对比 flag 数。
- 覆盖：**未被 task-65/66/68/70/71/72 覆盖**（measure/staff 量纲，本审计新发现）。
- 状态：**只读记录，未改**（按任务）。

### P0-2 `skeleton/api.cpp:1202`：`sort_systems = options.video_scale`（class 驱动跨页排序）
- 位置：`src/skeleton/api.cpp:1202`；`src/skeleton/config.cpp:98` `video_scale` from config；CLI `pipeline_measure_stages.cpp:213-214` 用 `profile.cls == V` 填。
- 事实：P/S 永不跨页排序、V 永远跨页排序。M4 起 purify 已有显式 `stitch_domain`，ordered_sequence 语义是“页序=输入页序”；这里仍按 class 猜测，会把 ordered V 的页内/跨页系统顺序重排。
- 为什么错：同一个“是否按内容排序”语义被两个独立信号控制（class vs stitch_domain），且 class 不是顺序契约；与 task-62/65 的“ordered 页序=输入页序”直接冲突。
- 量级：ordered V 多页输入 → skeleton systems 顺序与输入页序不一致；page_001 复核/翻页定位失效；不改变 systems 总数但改变顺序与 page 归属。
- 建议：由显式 `preserve_input_pages`/`stitch_domain` 决定（输入页序保持时 `sort_systems=false`），`video_scale` 只用于成像域阈值，不参与排序。
- 验证：`--stitch-domain ordered_sequence --preserve_input_pages` 下 skeleton.systems 的 page 字段单调不减、顺序与输入一致；关闭开关时行为回旧。
- 覆盖：**与 task-65（页边界）/ task-70/71（skeleton 接入）相关**，本审计确认该点仍是 class 驱动；task-70/71 若已改，以合并后代码为准。

### P0-3 `skeleton/api.cpp:1206-1208`：`max_pages` 截断静默丢页
- 位置：`src/skeleton/api.cpp:1206` `if (page_index >= max_pages) { add_warning(“max_pages_exceeded”); break; }`；config `skeleton/config.cpp:96`。
- 事实：达到上限只发 warning，剩余页全部不进 skeleton；`result.pages`/systems/measures 部分产出，无失败状态、无截断标记字段。
- 为什么错：cap 是安全阀，不应变成“部分正确结果”的静默丢数据；下游 measure/writers 无法区分“完整结果”与“被截断结果”，会写出缺小节的 gp5。
- 量级：>`max_pages`（默认 64，V 一图一页后 17 图仍安全，但长谱/滚动语料可超 64）→ 丢整页数据；且只 warning，hard gate 可能读不到。
- 建议：cap 触发时返回 `Error(kLimit)` 或 `Abstain`；或加 `truncated=true` + `emitted_pages/total_pages` 显式字段并要求调用方处理；warning 消息带丢失页数。
- 验证：构造 `pages=cap+1` 输入，断言返回错误/显式截断标记；评估 harness 对截断结果拒绝打分。
- 覆盖：**task-68/70（skeleton/CLI 审计）可能并行覆盖**，本审计给出明确证据；与 task-65 的 stitch 页数变化相关（页数会变多，cap 更易触发）。

### P0-4 `skeleton/measure_cells.cpp:275-278`：`crop_scaled` 假契约（提示缩放但未缩放）
- 位置：`src/skeleton/measure_cells.cpp:275` `if (crop.w/h > thresholds.crop.max_crop_px) add_warning("crop_scaled", "crop exceeds max_crop_px (not scaled in M2)");` 之后无缩放。
- 事实：warning code 叫 `crop_scaled`，消息承认未缩放；crop 继续以原尺寸进入 measure。
- 为什么错：契约字段/警告名与行为不一致；下游按 `max_crop_px` 假设尺寸上限做内存/特征归一化时会踩雷；评估报告会把“已缩放”误读。
- 量级：单格 crop 可能数 MB；大量页时内存/耗时放大；特征尺寸分布不受控。
- 建议：要么真正缩放（并同时记录 `scale`），要么改名 `crop_oversize` 并在文档写明未处理；若保留，加显式 `crop_scale=1.0` 字段。
- 验证：构造超大 crop，检查 warning 与 measure 实际尺寸；harness 读取 `crop_scale`。
- 覆盖：**task-70/71（skeleton/crop 接入）可能并行覆盖**。

### P0-5 `cli/pipeline_measure_stages.cpp:213-214` + skeleton/measure 多处：class 驱动几何口径
- 位置：`pipeline_measure_stages.cpp:213` `measure_context.video_scale = (profile.cls == V)`；消费点 `skeleton/meta/meta.cpp:51-79,151,259,302,383`、`skeleton/system/printed_chain.cpp:13`、`measure/tab/tab_shapes.cpp:29-31`、`measure/tab/tab_digits.cpp:239,268`、`measure/tab/tab_glyphs.cpp:268`。
- 事实：同一套阈值的默认值/fallback 上下限按 class（V 截图）切换（如 `band_pad=max(config,1.2)`、`window=max(config,13deg)`、TAB 括弧形包络 `kVideo*`），P/S 用另一套。
- 为什么错：class 是输入来源标签，不是几何尺度；用 class 代替“实际成像尺度/deg 观测”会在同一 class 内尺度差异大时失效，也与 M4 显式 domain 的收敛方向冲突。
- 量级：V 不同缩放/裁剪的截图用固定 class 阈值；meta 行头/括弧检测误差随缩放变化，影响 clef/tie/paren 读谱。
- 建议：阈值来源改为“观测 deg + 分位”，class 仅决定**是否需要**某条分支（如是否进行 video 成像域归一），不决定具体几何常数；常量进 config 并命名 deg/deg²。
- 验证：对同一页做 0.75x/1.5x 缩放，meta/tab 输出应基本不变（尺度不变性测试）。
- 覆盖：**task-68（review）/70/71（core）可能并行**；本审计列出全部消费点作为清单。

## 3. P1（高概率错判 / 阈值随尺度漂移）

### P1-1 `skeleton/crop/crop.cpp:83`：页面宽度比例冒充墨量阈值
- 事实：`min_ink = max(2, (x1-x0)/80)` 用“crop 宽 / 80”当行墨迹下限；宽度依赖页面分辨率。
- 为什么错：行空白判定应基于 deg/线厚或行高比例，而不是页面宽度常数除；同一内容不同输出宽度会导致裁切边界变化。
- 量级：宽 1600→min_ink 20，宽 800→10；空白行误判/墨迹行漏判，影响上下 crop snap。
- 建议：`min_ink = max(2, round(kMinInkDeg * deg))`（或用 `k * (x1-x0)` 明确为比例并进 config）；注释写清单位。
- 验证：同一页 0.5x/2x 输出对比 crop 框一致性。

### P1-2 `skeleton/api.cpp:1089`：`min_gap=max(8,0.7*median_height)` 绝对 px 下限
- 事实：行间 gap 判定用 `max(8px, 0.7*中位行高)`；`8px` 是无量纲注释的绝对像素地板。
- 为什么错：deg 缩放后 8px 可能是 0.3deg 或 1deg；小字高/高缩放 V 输入行为不同。行高比例部分本身可接受。
- 建议：下限改 `max(round(kMinGapDeg*deg), 0.7*median_height)`；常量进 skeleton config。
- 验证：构造 0.5/1/2 倍尺度页，gap 判定一致。

### P1-3 `skeleton/api.cpp:1114`：`0.25*(gap_bottom-gap_top)` 页面比例当证据阈值
- 事实：判“跨帧合并证据是否落在空档”用空档高度 25%，无 deg/线数语义。
- 为什么错：空档本身就是版面留白，25% 是拍脑袋比例，随页面高度/分页变化；不是几何证据。
- 建议：改为“与合并 origin 的 band 重叠 ≥ kOverlapDeg*deg”或按系统行高比例并进 config；记录理由。
- 验证：不同页高下同一合并证据的判定稳定性测试。

### P1-4 `measure/staff/rests.cpp:355`：整小节休止“居中”用页面宽度 ±10%
- 事实：`abs(center - image.width/2) <= 0.1*image.width` 判 full-bar rest 居中。
- 为什么错：把版面裁片宽度当几何基准；裁片左右留白变化会改变 center 容差；同一小节在 page/scroll 不同裁剪下可能被判 full-bar 或非 full-bar。
- 建议：容差基于小节内容区（image 的 ink 左右边界或 measure core 宽度）而非整图宽；或改为“相对本小节符号分布中心”的判据，单位写清。
- 验证：对同一 measure 做左右各扩 5%/10% 的 crop，`full_bar` 判定不变。
- 同类：`rests.cpp:263` `features.width_deg >= 0.5*image.width/deg` 是 page 宽度一半（量纲自洽但语义仍是版面比例），建议同样改为内容区宽度。

### P1-5 `measure/audit/audit.cpp` 候选宽度/边缘带混用（部分正确，部分待核）
- 事实：`min_area_px = max(1, kMinCandidateAreaDeg2*deg*deg)` 与 `border_px=kBorderMarginDeg*deg` 量纲正确（可作正面样板）；但 `kMaxCandidateWidthDeg*deg` 与 `area < min_area_px` 同处循环，若 `min_area_px` 被误传为 px（调用方）会退化。
- 为什么列 P1：代码路径依赖调用方传参名/语义，缺类型/单位标注（double px vs deg² 无编译期区分）。
- 建议：用强类型单位（`Deg`, `Deg2`, `Px`）或至少命名后缀 + 注释；审计层输入 `min_area_px` 改 `min_area_deg2`（若可改）。

### P1-6 `src/measure/staff/flag_scan.cpp:106` 已在 P0-1 列；同文件 `:263` 附近 `max_area=width*height*0.55` 是 crop 面积比例（版面），属可接受但应写明“crop 内比例”。
- 建议：注释/常量名 `kMaxAreaCropFraction`。

### P1-7 `skeleton/meta/meta.cpp:51-56,79,259,302,383`：class 分支覆盖 config 上下限
- 事实：`video_scale ? max(config, 1.2) : config`、`max(config,13deg)` 等；用户调低 config 无效（被 floor 顶住）。
- 为什么错：config 契约被隐藏下限覆盖，无法通过配置收紧 V 行为；且 floor 是绝对 deg（1.2/13）不是相对值。
- 建议：floor 进 config（`*_min_deg`）或在文档写明不可低于；class 分支只选择不同 config 键。

### P1-8 `measure/tab/tab_shapes.cpp:29-31`：V/P 两套硬编码成像包络
- 事实：`min_h=max_w=max_h = video_scale ? kVideo* : kDefault*`；`tab_shapes.cpp:11` 注释“暂按 video_scale 选成像包络，待 shape-based”。
- 为什么错：括弧形包络是几何问题，应由观测 deg/比例导出；两套常数不可配置、不可解释。
- 建议：合并为 `shape_envelope_deg` 常量（min_h/max_w/max_h 均 deg 倍数）+ 允许 config 覆盖；删掉 class 二选一。

### P1-9 `measure/tab/tab_digits.cpp:239,241` / `tab_glyphs.cpp:268`：video_scale 只影响“成像域部分”的注释与实现边界
- 事实：注释称“现在只影响成像域部分”，但 `:268 if (video_scale)` 仍切换 glyph 分类路径；契约与实现不一致（至少注释需要更新，或分支需要统一）。
- 建议：明确“成像域”具体字段；若仅影响 canvas 尺寸就不要用 video_scale 名，改 `imaging_domain`/`source_domain`。

### P1-10 `system_rows.cpp:1819`：`number_ink/200` 绝对像素计数进合并评分
- 事实：`min(1.0, number_ink/200)`；200 是绝对 px 计数，无 deg 归一。
- 为什么错：号行墨迹量随分辨率/deg 变化，200 在不同图上含义不同；影响 partial merge 候选评分（M2/M3 已归一化其他证据，此处漏网）。
- 建议：`number_ink_deg2 = number_ink/(deg*deg)` 或号行墨迹率（0..1），阈值进 config。
- 覆盖：**task-67（stitch 常量系统审计）已明确覆盖**；task-65 注释已记录 band 留白同类问题。本审计只列不重复修。

### P1-11 `skeleton/api.cpp` `sort_systems` 与 CLI class 默认的重复契约（P0-2 同源）
- 事实：CLI `pipeline_stages.cpp:76 video_default = cls==V` 还把 `stitch_gaps/clean_video_ui/system_stitch` 与 class 绑定；M4 已有 `stitch_domain` 显式声明。
- 建议：V 默认值改为由 `stitch_domain` 推出（scan/ordered/video_row 分别设默认），class 只做输入类型提示。

### P1-12 `assessment` manifest 与 C++ 实现的双源契约
- 事实：`python/aiaomr_assess/cli.py:103` 读 `manifest.stitch_domain`，`:223-236` 读 `preserve_input_pages`，`:324 frame_order_checks` 读 `frame_order`；C++ CLI 不读 manifest（`src/cli/**` 无 manifest 解析），必须由 runner 拼 `--stitch-domain/--config`。当前树未找到 `page_scope/eval_scope` 字段（可能已被 task-69 删除）。
- 为什么错：manifest 是“假字段”风险：只被 python 校验/断言，C++ 不消费；一旦 runner 忘传参数，评估结论与 manifest 声明不一致（当前 cli.py 确实会拼参数，但契约靠约定而非单一源）。
- 建议：要么 CLI 支持 `--manifest` 直接用声明字段；要么 manifest 字段删除，评估 runner 打印“声明→实际参数”对照并断言一致。
- 验证：新增 manifest 字段 `stitch_domain` 非法值/缺失时 runner fail；C++ 侧无该字段时 fail-fast。

## 4. P2（可接受但需记录 / 清理）

1. `skeleton/crop/crop.cpp:63` `neighbor_gap=max(2, 0.5*deg)`：2px 是取整保护（可接受），注释应写“px 仅防 0”。
2. `skeleton/crop/crop.cpp:163` 同类 gap 取整下限。
3. `measure/staff/rests.cpp:263` 页面比例阈值（见 P1-4 同类）。
4. `purify/video_flow.cpp:403`、`scroll_flow.cpp:62`：`max_ui_cover` 超限只 warning、mask 仍参与拼页/缩放；`page_finalize.cpp:382-394` 仅在 evaluation 模式追加 degraded warning。建议把“超限策略”写进 spec 并给显式开关。
5. `skeleton/meta/meta.cpp:51` 的 floor 1.2/13.0 与 config 冲突（见 P1-7）。
6. `measure/audit/audit.cpp:891` 正确模式（deg²）可推广为全仓模板；建议在 `common` 提供 `area_deg2_to_px2` 帮助函数。
7. `skeleton/system/printed_chain.cpp:13` 注释“所有单位都是 deg=谱线间距。video_scale=…”存在 class 混入单位说明，建议拆成两段：单位定义 + 成像域分支。
8. `measure/config.cpp:111-121` `video_scale.*` 配置组是 class 驱动的 config 形状；建议命名 `source_domain.*` 或把两组常数改为单组 + 观测 deg 缩放。
9. `skeleton/config.cpp:154-155,239-240,290-291` 中 `*_deg2` 命名正确——与 P0-1 的 `min_area`（无单位）对照，说明命名规范已在部分文件落实，应统一。
10. writers：grep 未发现明显 `deg/px`/页面比例混用（`src/writers/{gp5,score_doc,evidence}` 以逻辑单位/tick 为主）；未逐文件通读，不能声称“无问题”（见未验证）。

## 5. 量纲 / 比例 / cap 判据（建议写进 outline/spec）

- 长度：`*_deg`（deg=谱线间距）；面积：`*_deg2 = deg*deg`；不得用 `deg` 直接当面积。
- 页面比例（`image.width/height * k`、`/80`、`/200`）只用于**版面分区/裁片边界**；不得用于字形尺寸、墨量、符号计数。
- 绝对 px：仅允许“图像边界保护/取整保护/协议字段”，必须命名 `_px` 且注释说明为什么不能用几何单位。
- 阈值来源：优先观测 deg/deg² + 分位；config 键带单位后缀；class (`P/V/S`) 只能决定分支开关，不决定几何常数。
- cap：任何 `max_*` 截断必须显式（Error/Abstain 或 `truncated` 字段），不允许 warning + break 的静默部分结果。

## 6. 覆盖关系（与并行任务/既有审计）

| 本审计项 | 覆盖/交集 | 说明 |
|---|---|---|
| P0-2/P0-5/P1-7~P1-9 class 驱动（skeleton/measure） | **task-68（review）**、**task-70/71（core 接入）** | 推测按其 scope 覆盖；本审计给出消费点清单，以合并后代码为准 |
| P0-3 max_pages 截断 | task-68/70/71 | 同上；page 数受 task-65 preserve_input_pages 影响（页数变多） |
| P1-10 `number_ink/200`、band 留白 | **task-65（已注释记录）** + **task-67（stitch 常量系统审计）** | 本审计不重复修；task-67 应统一归一 |
| P0-4 crop_scaled | task-70/71（crop/measure 接入） | 若已改，合并后复核 |
| P1-12 manifest/domain 双源 | **task-69（dev-assess）** + task-53/65（domain/preserve 契约） | manifest 字段由 assess 侧维护 |
| page 边界/尺寸语义（cut/stitch） | **task-65**（preserve_input_pages、max_side 结果上限）、**task-72**（cut-plan 模型） | 本审计只列 cross-layer 用法，不重复 |
| 常量/死代码/几何 parity | 既有 `docs/archive/review/20261129constant_semantics_audit.md`、`geometry_parity.md`、`module_deadcode_audit_20261129.md`、`perf_*` | 本文件是第二阶段补充；重叠项以先出报告为准，不重复计 P 级 |
| `flag_scan.cpp:106`（deg 当面积） | **无既有任务覆盖**（本审计新发现） | 建议单开 measure/staff 修复任务 |

## 7. 未验证 / 限制

- 只读审计，未运行单测/评测；行号是当前工作树值（task-70/71/69 并行改动中，合并后可能漂移）。
- writers 未逐文件通读（只做 grep + 目录抽样），不能排除 writers 内的单位问题。
- `measure/**` 全量 `max_pages`/cap 未找到（可能由 skeleton cap 唯一承担）；若其他层有 cap 未命名（如 `break` 后静默），需补充 grep。
- assessment manifest 的 `page_scope/eval_scope` 在当前树未找到（可能已被 task-69 处理），未核对历史 commit 差异。
- 量级估计基于 deg≈17px、页宽 1600-2560 的常见输入；不同语料下需实测确认。
