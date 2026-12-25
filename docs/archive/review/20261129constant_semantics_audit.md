# 页面级常量语义审计（2026-11-29）

> 任务：task-67（只读审计）。审计对象：`max_side` 被当页高预算这类“页面级常量语义误用 /
> 注释与代码不一致 / 页面比例与固定 px、deg 混用”的问题。
> 方法：只读 src/include/configs/docs（git grep + 关键函数通读 + 与 dump/config 注释对照）；
> **不修改生产代码/config/tests**。量级为代码路径推断（未做 A/B 计时/精度实验）。
> 基线语境：purify `max_side_px=4096`（`configs/purify.toml:17`），CLI 对 P 类静默提升到 8192
> （`src/cli/pipeline_stages.cpp:94-99`）。

## 0. 结论速览

| ID | 优先级 | 位置 | 一句话 | 覆盖状态 |
|---|---|---|---|---|
| P0-1 | P0 | `include/aiaomr/purify/api.hpp:127`、`configs/purify.toml:16-17`、`docs/spec/purify_spec.md:82,228`、`src/purify/video_flow.cpp:376,398`、`p_flow.cpp:81-90`、`scroll_flow.cpp:28`、`page_finalize.cpp:67` | `max_side_px` 同时是“输入降采样上限”和“输出页最长边”；文档/API 只写后者；P 类需 CLI 静默升到 8192 才能读谱——语义混用的直接证据 | 未覆盖（task-62/65 均未拆分） |
| P0-2 | P0 | `src/purify/stitch/system.cpp:340-342`、`stitch/system_rows.cpp:1263`、`stitch/system_rows.hpp:20` | `max_stitch_height = effective_max_side(max_side_px)`：把“输出图像最长边”当成“拼页高度预算”；两条 stitch 路径各一份 | 部分覆盖：task-65 只改“输入页边界即输出页边界”，同帧内/旧路径仍用 max_side 当页高 |
| P0-3 | P0 | `src/purify/page_finalize.cpp:67-97` | 拼页超过 `max_side` 时**静默整页等比缩小**：无 warning、无最小 deg/最小符号尺寸守卫；与 spec “避免整页缩小”相反 | 未覆盖 |
| P1-1 | P1 | `src/purify/video_flow.cpp:125,146-152` | 注释写“暗比例 >0.5”，代码 `>0.30`；上下各 `height/7` 是页面比例硬假设（标题/播放器带），中部 UI 不受控 | 部分覆盖：task-62 新 `music_roi_trim` 走 spacing 比例，但默认 false，旧 `clean_video_ui` 路径仍用本函数 |
| P1-2 | P1 | `stitch/system.cpp:333-335`、`stitch/system_rows.cpp:1256-1259` | `page_width = min(images.width)`：不同宽度输入静默裁窄，无 warning | 未覆盖 |
| P1-3 | P1 | `stitch/system_internal.hpp:19,26-32` | `kBandGapPx=12`（**task 描述里的 40 与代码不符**；40 是 `restack_test.cpp:28` 测试常量）、`band_extra_top=max(24,6%页高)`、`bottom=max(18,5%页高)`：页面比例/固定 px 留白，未用 staff spacing/线厚 | 未覆盖（task-65 只动页边界） |
| P1-4 | P1 | `src/purify/video_flow.cpp:265,343,507` | `ink_bounds(clean,4)` 固定 4px margin、`max_run=max(6,H/400)`、ROI fallback `bottom-top<H/4`：px 与页面比例混用 | 部分覆盖：task-62 新 ROI 用 spacing 比例（`video_flow.cpp:238,339-341`），但默认关闭，旧路径生效 |
| P1-5 | P1 | `stitch/system.cpp:32-37` | merge seam 用固定 px：`kMergeTopGluePx=6`、`kMergeTailMinPx=8`、`kMergeSplitTopPx=6`、`kMergeMinStripPx=4`、`kVerifyGateRows=40`；V（deg≈13–20px）与 P（deg≈30px+）同一 px 含义不同 | 未覆盖 |
| P1-6 | P1 | `src/purify/system/detect.cpp:18-21,217-237` | 页高比例 + px 下限混用：`kMinBlockGapPx=30`、`kMinPairGapPx=60`、`kMinTopMarginPx=12`、`kMinBottomMarginPx=8`；小 V 帧由 px 下限主导、大 P 页由比例主导；注释“布局路径不用它们”易误读（旧 V 路径仍用） | 未覆盖 |
| P1-7 | P1 | `assessment/*/*/*/manifest.json`、`python/aiaomr_assess/cli.py:206`、`docs/architecture/assessment.md:87`、`assessment/README.md:7` | `frame_order` 只被 python 做“是否声明”检查、C++ 不读；`page_scope` 全仓无读取者，但文档声称“限定参与评分的页/帧” | 未覆盖（task-62/65 用 `preserve_input_pages` 隐式表达顺序） |
| P2-1 | P2 | `docs/spec/purify_spec.md:131` vs `page_finalize.cpp:67-97` | spec 说“超过 max_side 按整页切页，避免整页缩小”，实现是整页缩小（无切页兜底） | 未覆盖 |
| P2-2 | P2 | `src/common/review_annotations.cpp:31`（kMaxReviewSide=4096） | 与 purify 默认 4096、`effective_max_side` fallback 4096 三处同魔法数不同语义 | 未覆盖（review-only） |
| P2-3 | P2 | `src/skeleton/api.cpp:629-630,1089`、`crop/crop.cpp:203`、`meta/timesig_events.cpp:58` | skeleton 像素/比例常量：`kUiBarline*Px=2/3`、`min_gap=max(8,0.7*median_height)`、`clip_header limit=max(4,width/8)`、timesig `margin=max(1,width/5)`；PX floor 与高度/宽度比例混用 | 未覆盖（task-66 只改 staff 线厚） |
| P2-4 | P2 | `src/measure/staff/rests.cpp:354-355` | 全小节 rest 判据用“crop 宽度中心 ±10% crop 宽”：crop 含 header/TAB 边距时中心偏移；属排版假设 | 未覆盖 |
| P2-5 | P2 | `stitch/system_rows.cpp:119,722-723,1819` | `top_strip=max(8,merged_height/4)`、`bottom_strip=max(8,merged_height/8)`、`number_ink/200.0` 固定归一：号行/条带用条带比例 + 固定 px 归一 | 未覆盖（邻近 task-44/65） |
| P2-6 | P2 | `stitch/stitch.cpp:166`、`purify/evidence/dump.cpp:44` | `gap_threshold=max(4,page.width/500)`、`min_area=max(16,page_area/20000)`：页面比例/px 混用（scroll 缝判定/dump 诊断） | 未覆盖 |
| P2-7 | P2 | `include/aiaomr/purify/api.hpp:127,131`、`src/purify/mask/ui.cpp:16,23` | `max_side_px` 与 `max_pages` 并列为“页面上限”但单位不同；ui mask 用 `kEdgeBandFraction=0.20`（上下 20%）视频播放器假设 + `kAnalysisMaxSide=1536` 缩略图分析 | 未覆盖；ui 有 `kOvermaskGuard=0.85` 兜底且 `clean_video_ui` 默认关，风险低 |

## 1. P0 详情

### P0-1 `max_side_px` 双语义：输入降采样 vs 输出页上限
**位置/事实**
- `include/aiaomr/purify/api.hpp:127` `int max_side_px{4096};` 无注释；
  `configs/purify.toml:16-17` 注释只写“输出页最长边；超过则等比降采样（不放大）”；
  `docs/spec/purify_spec.md:82,228` 同样只定义“输出页最长边”。
- 实际同时被当**输入降采样**用：
  - `src/purify/video_flow.cpp:376` `max_side = effective_max_side(options.max_side_px)` → `:398`
    `downscale_rgb(rgb.value(), max_side)`（每帧送 UI mask/拼页前的尺度）；
  - `src/purify/p_flow.cpp:30-32,81-90`（P 页缩放上限；并有 `target_tab_band_px` 下界收紧）；
  - `src/purify/scroll_flow.cpp:28,51,82`、`src/purify/normalize/color.cpp:108-121`
    （`downscale_rgb/downscale_gray` 语义即“缩到 max_side_px”）。
- 又被当**输出页上限**用：`page_finalize.cpp:67`、`stitch/system.cpp:340`、
  `stitch/system_rows.cpp:1263`（`max_stitch_height`）。
- CLI 反证：`src/cli/pipeline_stages.cpp:94-99`——P 类若 `max_side_px < 8192` 静默改成 8192，
  注释原因“4096 长边会把五线和印刷号压到 1–3px，骨架无法稳定检测”；而 V/S 仍 4096“避免改变拼页尺度”。
  **同一个用户级参数，P 要更大才有检测质量，V 要更小才有拼页尺寸——语义已经分裂。**

**风险**：改配置的任一方（检测尺度/输出页尺寸）都会同时改另一方；P/V 基线不可比；
skeleton/measure 的 deg 与像素尺度随该值漂移，绝对 px 阈值（见 P1-5/P1-6/P2-3）含义随之变化。
**量级**：推断——所有输入都会经过一次 `downscale_rgb`；P 类实际输出页可达 8192（2×V），
即 `deg` 相差约 2×，与 P/V 现有 staff 线厚差异（deg 0.059 vs 0.143–0.150，task-66 数据）同量级。
**建议**：拆成 `input_max_side_px`（或 `detect_scale_long_side`）与 `page_max_side_px`；
或输出页上限改由 `max_page_height_deg`（页高 = N×deg）表达；CLI 的 P 类 8192 覆盖删除或改为显式配置。
**验证**：`--dump` 产物 A/B：P/kletka、V/hanabi 逐字节（仅允许 report duration 差异）；
P/V staff.json/measure.json 计数不变；`docs/spec/purify_spec.md` 参数表同步。

### P0-2 拼页高度预算 = `max_side`（两条 stitch 路径各一份）
**位置/事实**
- `stitch/system.cpp:340-342`：
  `const int max_side = effective_max_side(options.max_side_px); const int max_stitch_height = max_side;`
  装页判据 `system.cpp:507-508`：`page.image.height + kBandGapPx + band_height > max_stitch_height` 才 flush；
- `stitch/system_rows.cpp:1263` 同一行写法（行模式），`:2142` 同样判据；
  注释 `system_rows.hpp:20` 直接承认“页高受 max_side_px 限制”。
**风险**：输出页被当成“4096 高的像素画布”，页边界取决于图像最长边而非音乐结构（行高/deg）；
一页可接近 4096 高、宽仅 ~900，页长宽比失真；换分辨率/换 `max_side_px` 会改页切分，
进而改 skeleton 页序/小节号排序语义。
**量级**：推断——da_shi 17 帧若按输入页边界（task-65 目标）本应 17 页；按当前预算可在一页塞多帧
（task-62 归因“page_001 混入后续页行”同源）。
**建议**：页高预算改为结构量（系统带高之和 + 行距 gap，上限 `max_page_height_deg`），
`max_side` 只作最终图像兜底；两处实现合并到 `system_internal` 的公共 `page_budget`。
**验证**：da_shi ordered 页数/每页带数 A/B；P/kletka 不走 system_stitch 应逐字节；
hanabi/stay/yuai 页数变化需解释 + hard gates。
**覆盖**：task-65（in progress）修“输入页边界即输出页边界”，可缓解跨帧装页，但**同帧内仍以
max_side 为高度预算、旧滚动路径不变**；本条的“常量语义”未解。

### P0-3 超 `max_side` 静默整页缩放（无 warning/无最小尺度守卫）
**位置/事实**：`src/purify/page_finalize.cpp:67-97`：`longest > max_side` →
`scale = max_side/longest`，随后 `resize_rgb`、`resize_mask`、seams/origins 同步缩放；
**全程无 warning**（`page_rescaled` 不存在），也无“缩小后 deg/印刷号是否仍可检测”的检查。
且这与 `docs/spec/purify_spec.md:131`“超过 max_side 按整页切页，避免整页缩小”相反
（见 P2-1）。
**风险**：拼页/长图在 finalize 阶段被整体缩小 → 印刷小节号/符头小于 detection 尺度；
下游 skeleton/staff/measure 若含绝对 px 常量（tasks 66 正在改的 staff 线厚、P1-5/P2-3 的 px 常量）
会同时漂移；无 warning 时归因困难（review 图看起来“正常变小”）。
**量级**：推断——仅当 stitch 输出超过 max_side 时触发；ordered 单帧页通常不触发，
但历史 P 长图/跨帧装页可触发（P0-2 相关）。触发时 scale 可低至 0.5 以下。
**建议**：加 warning（code `page_rescaled`，含 scale/原尺寸/deg）+ 最小 deg 守卫
（低于阈值改切页/报错）；或让 finalize 只验证不缩放，缩放由调用方显式决定。
**验证**：构造/复用超限 dump 检查 warning 与 scale；P/hanabi dump 逐字节；audit truth 不回归。

## 2. P1 详情（摘要）

### P1-1 `video_flow.cpp` 边带裁切：注释/代码不一致 + 页面比例硬假设
- `:125` 注释“整行暗比例 >0.5 的连续边带直接裁掉”，实现 `:147,152` 用 `>0.30`；
  `:146` `top_limit = max(1, height/7)`、`:151` `bottom_limit = height - height/7`：固定页面比例，
  假设标题/播放器只占上下 1/7；**帧中部 UI（横幅/弹幕/高亮）完全不受控**（靠 ui mask）。
- 同一文件 `:228` 另一处 UI 判定才用 `dark_fraction > 0.5` 与 `mean < 70`——两个“0.5”容易被读成同一个常量。
- 建议：注释与常量对齐；1/7 改为“检测到的连续暗带长度”而非页高上限（或至少文档化假设）；
  与 task-62 新 `music_roi_trim`（spacing 比例）合并成单一路径后删除旧函数。
- 覆盖：task-62 新路径用 spacing 比例（`:238,339-341`），但默认 false；旧 `clean_video_ui` 仍走此函数。

### P1-2 `page_width = min(images.width)` 静默裁窄
- `stitch/system.cpp:333-335` 与 `system_rows.cpp:1256-1259`：取所有帧最小宽度做输出页宽，
  超出部分直接丢列；无 warning、无“宽度不一致”检测。
- 风险：同曲帧来自不同截图宽度/缩放（或一帧带侧栏）时，右侧内容（小节线/TAB 数字）被静默裁掉，
  skeleton/measure 表现为“缺小节”，且无任何信号。
- 建议：加 warning `frame_width_mismatch`（含 min/max），策略显式三选一（裁到 min/居中 padding/
  统一 resize）；至少 dump report 记录。
- 覆盖：未覆盖（task-65 只改页边界）。

### P1-3 系统带留白/间距：页面比例 + 固定 px
- `stitch/system_internal.hpp:19` `kBandGapPx=12`（**不是 40**；40 只存在于
  `src/purify/tests/unit/restack_test.cpp:28` 的测试夹具）；
  `:26-32` `band_extra_top=max(24, 6%页高)`、`band_extra_bottom=max(18, 5%页高)`。
- 风险：留白随源帧高度比例变化（大图留白更多），gap 是固定 12px 行——**同一拼页在 P/V 尺度下
  留白/行距关系不同**；未用 staff spacing/线厚，V 行模式与 P 旧路径共用，改语料即变。
- 建议：`band_extra_*` 改为 `kExtraLines × spacing`（deg/线距），gap 改 `kBandGapLines × spacing`；
  两值进 configs 并注明适用尺度。
- 覆盖：未覆盖。

### P1-4 `video_flow` 旧清理路径 px/页面比例混用
- `:507` `ink_bounds(clean, 4)` 固定 4px；`:265` `max_run = max(6, image.height/400)`；
  `:343` ROI 合法性 `bottom-top < image.height/4` 页高比例 fallback；`:470`
  `outside ink >= max(200, area/700)` 页面面积比例。
- 风险：同一“内容边界/线候选”逻辑在 P（大图）与 V（截图）里由不同项主导；4px 对 8192 P 页偏小、
  对 4096 V 页偏大；max_run 的 `height/400` 与固定 6 与线厚无关（V 厚线 3px+ 会被当长 run）。
- 建议：margin 用 `线厚/2 or spacing/4`；max_run 用“线厚倍数”；ROI 下限用“≥N 个系统带高”。
- 覆盖：task-62 新 ROI 已按 spacing（`:339-341`），但默认关闭；旧路径在既有 V 单元仍生效。

### P1-5 stitch merge seam 的 px 常量
- `system.cpp:32-37`：`kMergeTopGluePx=6`、`kMergeTailMinPx=8`、`kMergeSplitTopPx=6`、
  `kMergeMinStripPx=4`、`kVerifyGateRows=40`。
- 风险：这些都是“几行/几 px”的几何判据，与 line thickness/deg 无关联；V deg≈13–20px、
  P deg≈30px+，同一 6px 对 V 可能是半行、对 P 是 1/5 行；verify gate 40 行是固定高度窗口。
- 建议：按 deg 或实测线厚表达（如 `kMergeTopGlueLines=0.5deg`），用 task-66 的实测线厚。
- 覆盖：未覆盖（task-66 只改 measure staff 线擦除）。

### P1-6 `system/detect.cpp` 页高比例 + px 下限
- `detect.cpp:18-21` 常量注释说“页高比例阈值的历史下限（抽取前常量）；布局路径不用它们，改用线距倍数”；
  实现 `:217-237` `proportional_margins/gaps` 仍用它们做 `max(px, page_height*fraction)` 下限。
- 风险：页高比例在小帧（V 截图 ~900–1440 高）被 px 下限（12/8/30/60）主导，在大 P 页由比例主导；
  同一配置换分辨率语义变化；注释“布局路径不用”针对另一路径，易误导读者以为这些 px 已废弃。
- 建议：下限改 `max(kMinLines*spacing, page_height*fraction)` 或直接删除 px 下限；
  注释写明“旧 V 路径仍在用”。
- 覆盖：未覆盖。

### P1-7 manifest `frame_order` / `page_scope` 未被生产代码读取
- `assessment/V/*/*/manifest.json` 均声明 `"frame_order": "top_to_bottom"`；C++ 全仓 grep 无读取
  （仅 python `cli.py:206` 检查“是否声明”，作为 `frame_order_declared` 检查项）。
  实际顺序完全由 `images` 数组顺序 + `preserve_input_pages` 决定。
- `page_scope` 只出现在 manifests/docs/template，**无任何代码读取**（python/src 均无）；
  但 `docs/architecture/assessment.md:87` 写“`page_scope` 限定使用哪些页/帧；超出范围的 truth 不参与评分”，
  `assessment/README.md:7` 用 `frame_order` 解释处理顺序 → 文档承诺 vs 实现缺失。
- 风险：用户/后续 agent 以为改 manifest 字段能控制顺序/评分范围，实际无效；truth 可能对全量帧评分。
- 建议：二选一——实现读取（评估侧按 page_scope 过滤 cell；purify 校验 frame_order 与输入顺序一致并告警），
  或从文档/manifest 模板移除该字段并标注“仅前端约定”。
- 覆盖：task-62/65 用 `preserve_input_pages` 隐式表达“输入序=页序”，不消解该字段。

## 3. P2 详情（摘要）

- **P2-1** `docs/spec/purify_spec.md:131` 声称“超过 max_side 按整页切页，避免整页缩小”，
  实现 `page_finalize.cpp:67-97` 是整页缩小（与 P0-3 同一处，文档口径需修正）。
- **P2-2** `src/common/review_annotations.cpp:31` `kMaxReviewSide=4096` 与 purify 默认
  `max_side_px=4096`、`internal/page_ops.cpp:7-11` fallback 4096 三处同值不同义（review 显示上限/
  输出页上限/兜底）；建议至少改名 `kMaxReviewCanvasSide` 并注释。
- **P2-3** skeleton 页/字尺度常量：`src/skeleton/api.cpp:629-630` `kUiBarlineBoundarySearchPx=2`、
  `kUiBarlineLineExcludePx=3`（UI 线搜索窗口，未按线厚）；`:1089`
  `min_gap=max(8, 0.7*median_height)`（系统核心高比例 + 8px floor）；`crop/crop.cpp:203`
  `limit = first.x1() - max(4, first.width/8)`（header 裁除留白，块宽比例）；`meta/timesig_events.cpp:58`
  `margin=max(1, width/5)`（数字宽比例）。属“字形/块尺度 + px floor 混用”，换 P/V 时 floor 主导。
- **P2-4** `src/measure/staff/rests.cpp:354-355`：全小节休止 = “休止中心距 crop 宽度中心 ≤10% crop 宽”。
  crop 宽度含 header/TAB 边距、多行系统尺寸时中心偏移；“全休止居中”是排版假设而非 deg 判据。
- **P2-5** `stitch/system_rows.cpp:119,722-723` `top_strip=max(8, merged_height/4)`、
  `bottom_strip=max(8, merged_height/8)`；`:1819` `number_ink/200.0` 固定归一——号行/条带用
  “条带比例 + 固定 px 归一”，行模式跨尺度时漂移（邻近 task-44 M2 的 number_row ink 率，已部分归一）。
- **P2-6** `stitch/stitch.cpp:166` `gap_threshold=max(4, page.width/500)`（滚动拼接缝判定）、
  `purify/evidence/dump.cpp:44` `min_area=max(16, page_area/20000)`（dump 诊断）——页面比例/px 混用，
  诊断用途风险低。
- **P2-7** 页面上限字段不统一：`max_side_px`（尺寸）与 `max_pages`（数量）都叫“上限”；
  config 注释分别写清，但 API 无注释（`api.hpp:127,131`）。另 `mask/ui.cpp:16,23`
  `kAnalysisMaxSide=1536`+`kEdgeBandFraction=0.20`（上下 20% 播放器/页眉假设）有
  `kOvermaskGuard=0.85` 兜底且 `clean_video_ui` 默认关，风险低。

## 4. 与进行中任务的覆盖关系

| 任务 | 状态（写审计时） | 覆盖 | 不覆盖 |
|---|---|---|---|
| task-62（purify 有序 V 前置清理） | completed | music ROI 用 spacing/线厚比例（`video_flow.cpp:238,265,339-341`）、UI profile 抹白；覆盖 P1-4/P1-1 的**新路径** | 默认 `music_roi_trim=false`，旧 `clean_video_ui` 仍走 P1-1/P1-4 旧函数；未拆 max_side（P0-1） |
| task-65（stitch 页边界） | in progress | ordered 输入页边界即输出页边界，缓解 P0-2 的跨帧装页 | 同帧内/旧滚动仍以 max_side 为页高；P1-2/P1-3 未动；P0-1/P0-3 未动 |
| task-66（staff 线擦除 px→deg） | in progress | measure staff 线厚/擦除的 px 常量 | 本清单的页面级/stitch/skeleton 常量（P1-5/P1-6/P2-3）不受益 |
| task-48/50（review 分级/绘制） | completed | review 渲染开销；`review_max_side` 属 review 显示上限 | P2-2 的“4096 同值异义”仍在 |
| 需新任务 | — | R1 拆分 `max_side`（P0-1）；R2 stitch 页高预算改结构量（P0-2）；R3 finalize 缩放 warning/守卫（P0-3）；R4 stitch 宽度不一致 warning（P1-2）；R5 merge/seam/band 常量 deg 化（P1-3/P1-5）；R6 video_flow 旧路径合并/删除（P1-1/P1-4）；R7 frame_order/page_scope 决策（P1-7）；R8 skeleton/measure px floor 清理（P2-3/P2-4） | |

## 5. 未验证 / 边界

- 本审计只读代码与配置，**未做 A/B 或计时**；“量级”均为代码路径推断，不是实测。
- 未穷举全仓所有页面级常量（重点审计 purify/stitch + skeleton/measure 抽样）；`cli/` 的
  `--dump-level/--review-level` 页面产物分级不在本清单范围。
- P0-1 的修法会影响 P/V 输出尺度，属跨层基线变更，需 Lead 决策后再立新任务；本审计不建议直接改。
- `max_side_px` 在 task 描述里称“页面级预算”，实际 P 类经 CLI 提升到 8192 的行为未写入
  config/spec（仅代码注释），也应纳入文档修正。
- 文中行号以审计时工作树为准（task-62/65/66 尚在改动，合并后行号可能漂移）。
