# Stitch v2：行身份模型规格与逐输入特判盘点（2026-11-29，Phase 0）

> 目标：停止“每加一首 V 就调一次规则”，把 purify 跨帧拼接从“逐帧/逐输入调参”收敛为
> **统一行身份模型**：fragment 描述 → 完整行权威 → 覆盖证明 → 结构化候选 → 全局分配 →
> 无证据 unmerged。本文是 Phase 0：只盘点 + 规格，不改代码/配置。
> 关联任务：task-33（Phase 1–8 实现落地的现状）、task-37（stitch_truth/eval harness）、
> task-38/39（skeleton/measure 与 audit 的同类盘点，口径互相引用）。

## 1. 背景与问题

当前 `row_mode` 已经能稳定产出 da_shi 17 图的行集合，但实现里仍有一批“为某一首/某一帧数/
某个分辨率”服务的规则。它们的共同特征：

- 参数以 **px / 固定行数 / 固定帧数** 表达，不随 staff spacing（deg）、TAB 弦距、barline
  间距、页面分辨率变化；
- 分支条件以“输入形态”表达（帧数、是否有序、旧路径行数差、相邻帧序号差），而不是以
  “结构证据强度”表达；
- 为单个语料加的 fallback/放宽阈值（da_shi 覆盖 fallback、合成行去重放宽、候选帧窗口等）
  被写死在主路径上；
- 判断依赖 `da_shi`/`hanabi`/`stay`/`yuai` 这类具体单元名或它们的实测数字（注释里直接写
  “dssxk 各行 d1 在 146–168 之间抖动”“hanabi 45→43”）。

这些规则在语料不变时“零回退”，但换分辨率/换滚动步长/换弦数/换 UI 主题就会失效，而且没有
truth 能区分“规则错”与“数据本来如此”。因此 v2 的第一性问题是**行身份（row identity）**：
一帧里的一个 band 观测到底属于哪个真实系统行，以及“完整行 / 覆盖 / 合并 / 未合并”如何由
结构证据而不是历史数字决定。

## 2. 盘点范围与方法

只读扫描（未改任何源码）：

```text
src/purify/stitch/system_rows.cpp   (2029 行)
src/purify/stitch/system.cpp        (807 行)
src/purify/stitch/system_seam.cpp   (492 行)
src/purify/stitch/order.cpp / order.hpp / overlap.hpp / match.cpp / stitch.cpp
src/purify/video_flow.cpp
include/aiaomr/purify/api.hpp, configs/purify.toml
src/purify/tests/**（现有 row_mode 断言）
```

命令：`Select-String … -Pattern 'constexpr|k[A-Z]|da_shi|hanabi|stay|yuai|px|0\.'` 逐文件复核
行号；下表行号对应当前工作树（task-33 提交后）。

## 3. 过拟合点清单

缩写：**风险**＝换分辨率/换语料后可能失效的方式；**替代**＝v2 的统一规则。

### A. 输入形态 / 帧序 / 帧数特判

| # | 位置 | 现状 | 风险 | 替代 |
|---|---|---|---|---|
| A1 | `stitch/order.cpp:18-19` `kFullMatrixLimit=16`, `kOrderWindow=8` | 帧数 >16 时只比较邻近 8 帧，≤16 帧做全矩阵 | 排序质量随帧数跃变；16 是拿当前语料（17 帧）卡出来的 | 用重叠图 + 只对“有重叠边”的帧对建图；图规模由重叠链决定，不用帧数阈值 |
| A2 | `stitch/system_rows.cpp:873-875` `kAllowedGaps=2`, `required=max(1,pairs-2)` | 相邻帧匹配数 ≥ 总对数−2 即判“输入有序” | 允许缺口是**绝对对数**：2 帧输入=允许 0 缺口，17 帧=允许 2 缺口；帧数/滚动步长一变就改变语义 | 用比例/统计量：`matched_ratio >= r`（r 由 eval 标定）且仅当 **recognition 显式声明**有序时才走有序路径；否则按内容图排序 |
| A3 | `stitch/system.cpp:793-807` `kFallbackExtraRows=2` | 旧路径行数 > 行模式行数+2 → 改走行模式 | 阈值 2 是 da_shi “53 vs 45” 特调；行数与分页/行高耦合 | 由 row identity/eval 决定：旧路径输出行集合与权威行集合的 **重复率** 超阈值才回退；或直接不再双跑比较（见 A4） |
| A4 | `system.cpp:780-807`（入口分派整体） | V 默认先跑 `check_input_order` 猜顺序，双跑旧路径+行模式再比行数 | 同一输入的结果依赖“猜”的和另一条路径的结果；双跑使行为不可预测、成本 2× | 由 recognition 契约显式给 `stitch_domain`（`ordered_sequence` / `video_row` / `scan`），purify 不再猜 |
| A5 | `system_rows.cpp:1542` `kLocalFrameWindow=3` | 候选只搜“帧序后继 ≤3 帧” | 滚动步长/帧率变化直接失效（慢滚时真实互补可能隔 4+ 帧；快滚时窗口内全是无关帧） | 用**重叠图**：只在 `overlap_deg >= min_overlap_deg` 的帧对建边，候选=边连通且方向一致的帧对；窗口由重叠链长度决定 |
| A6 | `system_rows.cpp:1560-1567` `frame_order_score = 1.0/0.7`（相邻/隔帧） | 相邻=1、隔 2–3 帧=0.7 | 权重是拍的；对 da_shi 3 条候选有效，不代表通用 | 用重叠行数/deg 或 content NCC 作为连续分数，不用“隔几帧”台阶 |
| A7 | `system_rows.cpp:26` 注释/实现“输出行顺序按首次出现的帧序” | 行顺序依赖输入顺序 | 洗牌输入页内行序变化（虽 skeleton 会重排，但分页/打包先于 skeleton） | 输出行排序用内容键（barline/号行墨迹/content hash），与输入顺序无关 |
| A8 | `stitch/system_seam.cpp:22` `kMaxOverlapBands=3` | 相邻帧最多假设 3 个系统带重叠 | 滚动步长变大/行高变化即错 | 由 overlap 估计得到实际重叠带数，不设上限常量；图边按实测重叠 |
| A9 | `video_flow.cpp` `system_stitch` 分支 | V 跳过 denoise/走专用 UI 清理；旧路径与行模式两套预处理 | P/V 只允许成像域参数差异，但这里出现了流程分叉 | 预处理按 `stitch_domain + imaging profile` 参数化；同一几何模型处理所有域 |
| A10 | `system_rows.cpp:1259-1260` `complete_tab_lines = prior.valid ? prior.tab_lines : max(1, kRowMinTabLines+1)` | 弦数取“完整行众数”或退化为 4 | 5/6 弦贝斯、混合弦数语料会错；声明弦数（recognition `string_count`）没有进入 stitch | 弦数来自 **recognition 契约**（`profile.string_count`）或 row 结构声明，作为 fragment invariant 的一部分 |

### B. 绝对 px / 灰度 / 窗口阈值（未按 deg/线距归一化）

| # | 位置 | 现状 | 风险 | 替代 |
|---|---|---|---|---|
| B1 | `system_rows.cpp:27-37` `kRowCompleteStaffLines=5`, `kRowMinTabLines=3`, `kRowDupContentNcc=.90`, `kRowDupNumberNcc=.82`, `kRowDupClippedContentNcc=.93`, `kPartialBarlineMinMatch=.05`, `kPartialSpacingTolerance=2.5`(px), `kPartialMaxGapRows=140`(行), `kPartialMin/MaxHeightRatio=.70/2.00` | 覆盖/合并的全部主阈值 | NCC 阈值尚可跨语料；但 2.5px/140 行/高度比是 da_shi 行高（~300–390px）下推出来的 | NCC 类保留；几何类改 `deg`：`spacing_tolerance_deg≈0.12`、`max_gap_deg≈7`、高比改 `(line_count, 弦数)` 约束 + `height_ratio` 由 deg 归一 |
| B2 | `system_rows.cpp:154-155` merged 行去重放宽 `.82/.75/.88` | 一对“合并行 vs 完整行”用更低阈值 | 为 da_shi 合成行不被去重而加；会放走真正的重复 | 删除；v2 用统一 identity（内容+号行+barline 序列），合成行必须过与完整行相同的 identity 判据 |
| B3 | `system_rows.cpp:879-948` 浮层抹白：`kMinPanelRows=6`, 暗/亮比例 `.35/.55`，灰度 `80/150-240/170/248` | 行外留白面板识别 | 绝对灰度 + 行数；换主题/换缩放即漏/误伤（历史已误伤 hanabi 黄色高亮） | 移到 UI/overlay 层（`ui_mask`/`clean_video_ui`）处理；stitch 不碰像素；若保留则用 **色度/对比度归一** + 面板覆盖率（与 domain 无关） |
| B4 | `system_rows.cpp:643-662` `page_adaptive_cut`：p80−60 夹 [60,200] | 页级灰度诊断 | 与 skeleton 内部公式耦合的绝对灰度指标；对白纸页恒 195，无信息量 | 删除或改为 dump 诊断字段（不参与任何决定） |
| B5 | `system_rows.cpp:1590-1601` 打分权重 `.35/.20/.20/.15/.10/−.20`，`number_evidence=/200`(px)，`kMinCandidateScore=.32` | 候选排序与门限 | 单语料（3 条候选）拍定；`/200` 是墨迹像素归一，跨分辨率失效 | 权重/阈值进 config + 由 task-37 harness 在 train split 标定；`number_evidence` 改“号行墨迹率（deg² 归一）” |
| B6 | `system_rows.cpp:1571` `ui_ratio > 0.5` | 候选硬过滤 | 绝对比例，主题/遮挡面积不同即错 | 作为连续 penalty（已在打分里），硬过滤仅在 mask 明确无证据时（`mask=255` 比例） |
| B7 | `system_rows.cpp:952-1030` `line_block_ncc`：160 列、span `4×staff_spacing`、pad `.25×spacing`、线行暗占比 35%、`<100` px 放弃 | 覆盖证明 | 列数固定尚可，但 35% 暗行/灰度 200 未归一 | 列数按 `deg` 换算到固定列（如每 deg 8 列）；暗阈值由 Otsu/局部对比归一 |
| B8 | `system_rows.cpp:402-430` barline 检测：灰度 170、整列 85%、宽度 ≤6px、匹配 ±3px | barline x 证据 | 分辨率/线宽变化即失效 | 线宽用 `deg`（`barline_width_deg`）、匹配容差用 `0.1×deg`、暗阈值用局部 Otsu |
| B9 | `system_seam.cpp:17-48` `kLinePixelFraction=.35`, `kBandGapFraction=.095`（帧高比例）, `kBandSampleWidth=160`, `kMinBandScore=.45`, `kContentInkCut=210`, `kContentBlankRun=6`, `kLineClusterGap=3` | 结构化 band 检测（行模式的地基） | band 切分按“帧高百分比”而非行高/deg，视频缩放或单页行数变化会切错 | band/tab 检测统一到“线组 + 线距（deg）”几何；gap 由 staff spacing 倍数表达 |
| B10 | `system_seam.cpp:328-330` 行去重 `kRowDupMaxDegDelta=1.0`(px), height ratio `.85/1.20`；`436` 号行条 `36` 行；`359-360` `160` 列/`24` 行分段 | 行 identity 判据 | 部分已按 deg（1.0px≈0.05deg 实际未归一）；36 行号条按分辨率写死 | 全部 deg 归一：`deg_delta ≤ 0.08×spacing`、号行条 = `2.0×deg` 高、分段高 = `1.2×deg` |
| B11 | `system.cpp:31-49` P2.5 旧路径 18 个常量：`kMergeTopGluePx=6`, `kMergeTailMinPx=8`, `kMergeSplitTopPx=6`, `kMergeMinOverlapRows=8`, `kMergeMinStripPx=4`, `kVerifyGateRows=40`, `kStripMaxLines=2`, `kStripMaxFraction=.35`, `kMergeMin/MaxHeightRatio=.9/1.9`, `kMergeMaxLineResidual=2`(px), `kMergeDegTolerance=1.0`, `kMergeGridMinConfidence=.80`, `kMergePixelFloor=.60`, `kMergeNccWeight=.25` | 旧顺序路径（hanabi/stay/yuai 的逐字节基线） | 全部 px/行数；为 da_shi 的帧缝切半调过；是“有序 V 不变”的硬约束来源 | 保留旧路径作为 frozen legacy（declared `ordered_sequence` domain），v2 不继承这些常量；新域不许引用 |
| B12 | `system_internal.hpp:19,27-33,57` `kBandGapPx=12`、`band_extra_top=24px 或 6%`、`band_extra_bottom=18px 或 5%`、`kRowTopGluePx=6` | 页打包白边/贴边判定 | px 写死；行高/分辨率变化后页内空白比例变 | 改 deg：`band_gap=0.6×deg`、`top/bottom margin=1.2/0.9×deg`；top-glue 由号行位置判定（`mark_rows`）而非 6px |
| B13 | `stitch.cpp:22` `max_stitch_height = max_side*4`；`96` `kGapPx=8`；`166` `gap_threshold=max(4,width/500)` | 整帧拼接（非行模式）兜底 | `×4` 与 `width/500` 都是绝对经验值 | 由页高/deg 上限表达（`max_stitch_pages`），缝阈值按 deg |
| B14 | `video_flow.cpp:51-52` `kMinChroma=24`, `kMinBright=120`；`74-121` `ink_bounds` margin=4、`ink>2`；`126-152` `edge_ui_bounds` 暗比例 >0.30、`top_limit=height/7` | UI/边带清理与内容裁切 | 灰度/色度绝对阈值，换主题（深色播放器/亮色面板）就变 | 归一到 `ui_mask` 的显式 UI 模型（颜色域 + 覆盖率），stitch 不依赖这些裁切结果；裁切改为“内容框 + deg 边距” |
| B15 | `include/aiaomr/purify/api.hpp:116-123,141-143` `min_overlap=.05`, `max_ui_cover=.40`, `content_margin=.01`, `max_side_px=4096`, `target_tab_band_px=76`, `max_pages=64`, `system_margin_deg=1.2`… | 公共配置 | `target_tab_band_px=76` 是 P 实测（config 注释也承认“P 类实测值”）；其余为绝对 px/比例 | imaging 参数保留 px（合规），**判定阈值**全部换 deg/ratio 并进 `[purify.stitch]` 段；`target_tab_band_px` 只作为归一化尺度而非判定阈值 |

### C. 为个案加的 fallback / 覆盖优先 / 候选特判（建议删除）

| # | 位置 | 现状 | 风险 | 替代 |
|---|---|---|---|---|
| C1 | `system_rows.cpp:1378-1382,1440-1506` “覆盖 fallback”（da_shi 专用） | 为保住 da_shi 45 systems，覆盖证明从“最高优先级”降级为 fallback；有互补半行时优先合成 | 与计划/文档的“完整行权威、覆盖优先”自相矛盾；为让 2 条疑似坏行（staff 半行 + 另一行 TAB）留在输出而写死 | v2：完整行权威 + identity 统一判据；冲突用 **stitch_truth** 判（那 2 条真值若为 duplicate 就应去掉）；不再用 da_shi 数字做规则 |
| C2 | `system_rows.cpp:492-510` “布局先验优先用上帧自己的完整行（dssxk 各行 d1 146–168 抖动）” | 合并 shift 用**上帧**同帧完整行的 staff→tab 距离 | 同帧没有完整行时退化到全局中位数；注释直接引用 dssxk 实测区间 | v2：shift 由候选对自身线 ID 互补 + 线距残差估计；用 **两侧线组**（staff 5 线 / TAB 4 线）联合拟合，允许 `local_layout` 仅作为 prior，不作为唯一来源 |
| C3 | `system_rows.cpp:520-524` `kPartialMaxGapRows=140` 允许“无重叠帧缝” | 允许两帧之间最多 140 行空白 | 140 行是 da_shi 帧高（1440）下的帧缝空隙；换分辨率/行高即错 | 空白补缝长度用 `deg`（如 `≤ 8×deg`）+ 必须落在“行间空白”（无 barline/墨迹投影）才允许 |
| C4 | `system_rows.cpp:27-31` + `system_seam.cpp:436` 号行判据/`1465` barline 覆盖可用性 fallback | `barline_usable=false` 时直接放行覆盖（da_shi 的 barline 检测不稳） | “检测不到 barline”被当成“barline 一致”；别的图 barline 不稳会产生假覆盖 | v2：barline 缺失当 **不确定**（不通过也不证伪），覆盖需要其它 identity 证据（号行 + 内容 + 线 ID）投票；阈值按证据数量 |
| C5 | `system.cpp` 旧路径 `row_duplicate_dropped` 的“merge/prepend/clamp 证据跳过”分支（`system.cpp:680-760` 附近） | 旧路径去重跳过有合并证据的 ref | 证据类型与 v2 不同；旧路径 frozen 可保留，但不能成为新规则 | 旧路径冻结；新 domain 不复用；v2 identity 不依赖“证据类型列表” |
| C6 | `system_rows.cpp:1754-1775` assembly 的“no-number-row”判定：`top_ink > 0` | 顶部条带有一点墨就算“有号行” | 噪声/谱号边缘会被当成号行；无法支撑“号行存在”验收 | v2：号行 evidence = `mark_rows` 内墨迹率（按 deg² 归一）+ 与完整行号行 NCC；纯 `top_ink>0` 删除 |
| C7 | 注释中的单元名/实测数字：`system_rows.cpp:493`(dssxk d1)、`881`(hanabi 高亮)、`881-885`(bilibili 面板)、`1379`(da_shi 45→43)、`2028`(da_shi V 带错配)、`system.cpp:649`(yuai 69-72 号)、`system.cpp:793`(dssxk 53 vs 45) | 规则存在的理由写进注释，等于把语料刻进代码 | 后人难以判断何时该删；新语料触发时无依据 | v2 文档/代码只引用 **归一化几何与证据强度**；个案证据放 `docs/plan` 与 truth，不进主路径注释 |
| C8 | `system_rows.cpp:883-885` + 注释“历史行级抹白误伤 hanabi 黄色高亮” | 因历史事故把清洗限制在“行外留白” | 规则边界由事故史决定，不是模型性质 | 像素清洗移交 UI/overlay 层；stitch 模型不再含“行外/行内”例外 |

### D. 硬编码音乐结构 / 声明缺失

| # | 位置 | 现状 | 风险 | 替代 |
|---|---|---|---|---|
| D1 | `kRowCompleteStaffLines=5`（`system_rows.cpp:27`）、`kCompleteStaffLines=5`（`system.cpp:39`）、`kRowMinTabLines=3`（28）、`kCompleteTabStrings=4`（`system_seam.cpp:26`）、`band_completeness` 用 `min(tab,4)`（`system_internal.hpp:35-40`） | 5 线 + 4 弦写死 | 5/6 弦贝斯、不同弦数/行结构直接失效 | 从 **recognition row 声明**（staff/tab/number）与 `profile.string_count` 取声明值；片段 invariant 用“声明 = 实际观测”比较 |
| D2 | `system_rows.cpp:1259-1260` 弦数退化 `max(1,kRowMinTabLines+1)` | 无完整行时默认 4 弦 | 同上 | 声明缺失时 **不猜**：fragment 标记 `tab_count_unknown`，候选需 line-ID 自洽（观测数一致）才配 |

### E. 真正通用、可保留的逻辑（v2 直接继承）

1. **fragment 描述符**：complete / staff_partial / tab_partial + staff/TAB 线组 y + 线数 +
   号行墨迹 + barline x + 内容样本 + quality/ink/UI（task-33 Phase 1，方向正确，参数待归一）。
2. **完整行权威 + union-find 去重**：内容 NCC + 号行 NCC + 结构一致 + 同帧互斥；保留质量最高
   代表（task-33 Phase 2）。
3. **覆盖证明**：线块 NCC + 号行 NCC + barline x（作为证据而非唯一门）。
4. **结构化候选**：只允许 `staff_partial × tab_partial`；同帧/同 band 排除；互补线 ID 必须
   恰好合成 staff=声明、TAB=声明（task-33 Phase 4 的约束本身通用，问题只在“窗口/阈值”）。
5. **全局分配**：Hungarian 最大权 + unmatched dummy（Phase 6 实现通用）。
6. **无证据 unmerged + provenance**：`row_partial_merged/covered/unmerged` + `row_assembly_report`
   （Phase 7/8），供 task-37 truth 对齐。
7. **不做全局像素配准/不恢复 catalog**：已用实验证明不可用（task-30）。
8. **旧顺序路径 frozen**：hanabi/stay/yuai 的逐字节基线，作为 `ordered_sequence` domain 保留；
   新规则不得改动它。

## 4. Top10 过拟合点（按风险排序）

1. **A4/A2/A3 输入形态分派与双跑**：`check_input_order`（绝对缺口 2）+ 旧/新路径双跑 +
   行数差 2 → purify 行为由“猜 + 另一条路径的结果”决定，换语料/帧数即变。
2. **C1 da_shi 覆盖 fallback**：与“完整行权威”自相矛盾，为 2 条疑似坏行写死主路径顺序。
3. **D1 5 线/4 弦 + 声明缺失**：弦数/行结构不来自 recognition 契约，5/6 弦语料必错。
4. **A5/A6 固定候选帧窗口 3 + 台阶 frame_order 分**：滚动步长/帧率一变失效。
5. **B1/B3/B8 barline/浮层/合并的 px 与灰度阈值**：分辨率/线宽/主题一变失效。
6. **B5 打分权重与门限（da_shi 3 条候选标定）**：无 harness 校准，换域即偏。
7. **B2/C4 覆盖/去重为个案放宽**：merged 行去重 0.82/0.75、barline 缺失直接放行 → 假覆盖/假去重。
8. **C6 号行存在=top_ink>0**：无法支撑验收，噪声即过。
9. **A1 帧数 16/窗口 8、A8 重叠带 ≤3**：输入规模常量导致排序/重叠行为在边界跳变。
10. **A7 输出行序=首次出现帧序**：分页/打包顺序依赖输入顺序（洗牌输入下页内行序可能变）。

## 5. 建议删除 / 冻结清单

**删除（v2 主路径不再有）**

- C1 覆盖 fallback 及其注释中的 da_shi 数字（`system_rows.cpp:1378-1382`）。
- B2 合成行去重放宽常量（`154-155`）。
- B4 `page_adaptive_cut`（`643-662`，或降级为纯 dump 诊断）。
- A1/A5/A6 中“帧数/帧序号差”常量（`order.cpp:18-19`、`system_rows.cpp:1542,1560-1567`）。
- C6 `top_ink>0` 号行判定（`1768-1770`），改为号行 evidence。
- C7 注释里的单元名/实测数字（并入 v2 文档与 truth，不留在主路径）。
- C8 行外/行内浮层例外规则（清洗移交 UI 层）。
- D 中 `kRowMinTabLines`/`kCompleteTabStrings=4`/`min(tab,4)` 的“默认 4 弦”退化。

**冻结（保留但不再演化，仅 `ordered_sequence` domain）**

- B11 `system.cpp` P2.5 旧路径全部常量与旧路径去重分支（hanabi/stay/yuai 逐字节基线）。
- A2 `check_input_order` 只作为 legacy domain 的入口开关，且必须由 recognition 声明，
  不再作为“自动猜测”。

**保留并参数化（v2 主路径）**

- fragment/覆盖/候选/Hungarian/unmerged/provenance 的骨架（E1–E6）。
- NCC 类阈值（内容/号行）作为**无量纲**证据，保留数值位但进 config 与 eval 标定。
- 重叠图、union-find、Hungarian 的算法实现。

## 6. Stitch v2 规格

### 6.1 单位与边界

- **几何单位**：`deg = staff spacing`（px）。所有几何判定用 `deg / 线数 / barline 间距 /
  页面宽高比例` 表达；px 只允许出现在 imaging 参数（缩放、UI 色域）里。
- **域**：`stitch_domain ∈ {scan, ordered_sequence, video_row}` 由 recognition 契约/CLI 显式给出；
  P/scan 不进入行模式；`ordered_sequence` 走 frozen 旧路径；`video_row` 走 v2。
- **禁止**：任何 `if (unit == ...)`、帧号/帧数常量、`da_shi/hanabi` 名字或其实测数字出现在
  判定分支。

### 6.2 Fragment 模型（v2）

```cpp
struct RowFragmentV2 {
    int frame = -1, band = -1;
    FragmentKind kind;                 // complete / staff_partial / tab_partial / unknown
    // 声明（来自 recognition row 结构 + profile.string_count）
    int declared_staff_lines = 0;      // 期望 5（或声明值）
    int declared_tab_strings = 0;      // 声明弦数；未知=0（不猜）
    // 观测（deg 归一坐标，局部）
    std::vector<double> staff_lines_deg;   // 自下而上 ID 1..N 的 y/deg
    std::vector<double> tab_lines_deg;
    std::uint16_t staff_id_mask = 0;       // 观测到的 staff 线 ID
    std::uint16_t tab_id_mask = 0;
    std::vector<double> barline_x_deg;     // x/deg
    // 内容/质量（0..1 归一）
    double content_ncc_ready = 0.0;        // 1D/线块投影可用性
    double number_ink_rate = 0.0;          // 号行墨迹率（deg² 归一）
    double ink_rate = 0.0;                 // 内容墨迹率
    double ui_occlusion = 0.0;             // mask=255 覆盖率
    double quality = 0.0;                  // 由以上加权（权重进 config，eval 标定）
    std::string content_hash;              // 与排序/去重相关，不参与“是否同行”判定
};
```

不变量（违反即 fragment 无效，不参与配对）：

- `staff_id_mask` 的位数 = `declared_staff_lines`（partial 可少，但 ID 必须连续自一端锚定）；
- `tab_id_mask` 位数 ≤ `declared_tab_strings`，且 ID 连续；
- `barline_x_deg` 只包含“整列都墨且宽度 ≈ 线宽”的窄列（线宽/容差按 deg）；
- `kind==complete` ⇒ `staff_id_mask` 全满、`tab_id_mask` 全满、号行 evidence 通过。

### 6.3 Row identity（权威与判等）

两个 complete 观测是同一行 ⇔ 同时满足：

1. 结构：`staff_id_mask/tab_id_mask` 全等（声明一致）；
2. 内容 NCC（线块/全行）≥ `ncc_dup_train`（train split 标定，_不得用 da_shi 标定_）；
3. 号行 NCC ≥ `number_dup_train`，且号行条高度按 deg（`2.0×deg`）；
4. barline 序列：按 deg 容差匹配后 Jaccard ≥ `barline_jaccard_train`。

`union-find` 合并；代表行取 quality 最高；同帧两观测互斥。所有阈值进
`configs/purify.toml [purify.stitch]`，由 task-37 harness 在 train units 上标定，da_shi 只做 test。

### 6.4 覆盖证明（authoritative-first）

partial 的可用线块与权威行对应线块比较：

- staff_partial：staff 块 NCC + 号行 NCC + staff ID 对齐；
- tab_partial：TAB 块 NCC + TAB ID 对齐；
- barline：缺失时视为“不确定”，其余证据投票（不默认放行）。

证据按 `(ncc, number_ncc, id_match, barline_match)` 打分；`score ≥ cover_threshold_train`
→ `row_partial_covered`，不进入候选。**覆盖优先于配对**（除非 stitch_truth/质量证据表明
“该 partial 与权威行并不互为同一行”的冲突，冲突处理规则见 6.6）。

### 6.5 候选与打分（重叠图，无固定窗口）

- 只对 residual partial（未被覆盖）生成候选：`staff_partial × tab_partial`；
- **帧对证据**：两帧的重叠行数（deg）/内容 NCC 构造 `overlap_graph`；候选只允许在
  `overlap_graph` 中方向一致且路径长度 ≤ `k_overlap_path_train` 的帧对上产生；
  不再用“帧序号差 ≤3”；
- 结构硬约束：`staff_id_mask ∪ tab_id_mask` = 全幅 ID、`|∪|` 不重叠、barline 序列可匹配、
  合成高 = `declared_staff_lines + declared_tab_strings + 号行` 的 deg 范围；
- 打分（全部 0..1 归一）：`barline_jaccard`、`layout_residual_deg`、`content_ncc`、
  `number_evidence`（deg² 归一）、`quality`、`ui_occlusion`；权重与门限进 config，
  train split 标定；不允许台阶（相邻帧=1.0/隔帧=0.7）这类离散分。

### 6.6 全局分配与冲突

- 候选边权 ≥ `edge_min_train` 才进二分图；Hungarian 最大权 + unmatched dummy；
- 分配后冲突检查：同一权威行/同一帧不能被两对占用；合成行必须过 6.3 identity 与权威行去重；
- **无证据 → unmerged**：`row_partial_unmerged` 带帧/band/缺失块/失败原因（provenance），
  不输出合成行；
- 覆盖与配对的优先级冲突（C1 类）：由 stitch_truth 的“该 partial 的真值身份”裁决；
  实现上先按 6.4 结案，若 stitch eval 显示 overcover（复现率/召回下降），用 truth 修规则，
  而不是给某单元加 fallback。

### 6.7 合成与 seam

- seam（接缝）只在“行间空白/线间空白”出现，宽度按 deg（`seam_blank_deg ≥ 0.2×deg`）；
- 禁止穿过号行/符头/符干/梁：需 measure/staff 层证据时，purify 不使用其输出，只用
  “行内墨迹投影谷 + 线间 blank”近似；不满足 → unmerged；
- 合成行必须满足 6.2 不变量与 6.3 判等，才允许输出。

### 6.8 输出与确定性

- 行顺序用内容键（barline 序列 hash + 号行墨迹 hash + content hash），与输入帧序无关；
- 页打包按内容键排序后打包，页高按 deg 上限（`max_stitch_height_deg`）；
- 同一输入重复运行稳定（除 duration_ms）；洗牌输入输出行集合/页内容一致（顺序可不同，
  但内容键排序后一致）。

### 6.9 dump / 可审计输出

新增 `<dump>/purify/stitch_assembly.json`（schema_version=1，仅 video_row domain）：

```json
{
  "schema_version": 1,
  "domain": "video_row",
  "frames": 17,
  "declared": {"staff_lines": 5, "tab_strings": 4, "source": "recognition"},
  "fragments": [
    {"frame":0,"band":0,"kind":"complete","staff_id_mask":31,"tab_id_mask":15,
     "quality":0.93,"barline_x_deg":[...],"number_ink_rate":0.012}
  ],
  "authoritative_rows": [
    {"row_id":"r12","sources":[{"frame":0,"band":1},{"frame":1,"band":0}],"quality":0.95}
  ],
  "decisions": [
    {"fragment":{"frame":6,"band":3},"decision":"merged",
     "partner":{"frame":7,"band":0},"score":{"barline":0.62,"layout":0.91,...},
     "seam_deg":0.8,"confidence":0.74}
  ],
  "output_rows": [
    {"index":0,"kind":"complete","sources":[{"frame":0,"band":0}],"row_id":"r0"}
  ],
  "metrics": {"fragments":51,"authoritative":43,"covered":5,"merged":2,"unmerged":0,
              "unique_rows":45,"candidate_edges":3}
}
```

warnings 继续保留 `row_partial_merged/covered/unmerged`、`row_assembly_report`
（人类可读摘要），JSON 为机器可读真源。

## 7. 对接 task-37（stitch_truth / eval harness）

### 7.1 truth schema（`assessment/<class>/<instrument>/<unit>/truth/stitch.json`）

```json
{
  "schema_version": 1,
  "unit": "da_shi_sui_xiong_kou",
  "domain": "video_row",
  "declared": {"staff_lines": 5, "tab_strings": 4},
  "rows": [
    {"row_id":"r1","canonical":true,
     "observations":[{"frame":0,"band":0,"part":"complete"}],
     "duplicate_of":null,
     "merge_pairs":[],
     "must_be_unmerged":[{"frame":6,"band":0,"reason":"no_complement"}]}
  ]
}
```

- `part ∈ {complete, staff_partial, tab_partial}`；
- `merge_pairs` 标注真值上应合并的 `{staff,tab}` observation 对；
- `must_be_unmerged` 标注真值上无互补、应保持 unmerged 的 fragment；
- da_shi 只作为 **test/holdout**：标定阈值只能用 P/scan 与其它 V 单元（train split）。

### 7.2 eval harness（`python/aiaomr_assess/stitch.py`）

输入：`dump/purify/stitch_assembly.json` + truth；输出 JSON/Markdown 指标：

- `row_precision/recall/F1`：输出行 ↔ truth canonical 行（按 observation 集合匹配，不按顺序）；
- `merge_precision/recall`：输出 merged 对 ↔ truth `merge_pairs`；
- `unmerged_correctness`：truth `must_be_unmerged` 中正确 unmerged 的比例 + 误 unmerged；
- `duplicate_leakage`：输出中同一 truth 行出现 >1 次的数量（v1 的 da_shi 2 条疑似 duplicate
  会在此暴露）；
- `coverage_accuracy`：covered 决策 ↔ truth（observation 属于同 canonical 行）；
- 归一化指标：`stitch_site_rate`、`explained_coverage`（与 audit v3 口径一致）。
- holdout：unit-level 划分，da_shi 测试集；训练/标定只用其它单元；报告写
  `split: train|test` 与阈值版本。
- 失败模式：缺 dump/truth → `pending` 记录，不 fail（与 task-37 设计一致）。

### 7.3 与 task-37 的接口约定

- task-37 提供：truth 目录/schema、harness CLI/API、holdout 门；本 v2 提供
  `stitch_assembly.json` schema 与 warning codes；两者版本化（schema_version）并做兼容测试；
- v2 阈值标定流程固定为：train split 标定 → da_shi test 只读 → 不允许按 da_shi test 回调
  阈值（防止再次过拟合）。

## 8. 迁移步骤（分阶段，每阶段独立验收；代码改动需 lead 确认）

- **M0（本 Phase 0）**：清单 + 规格 + truth/harness 接口（本文）。验收：评审通过。
- **M1**：`stitch_assembly.json` dump + `python/aiaomr_assess/stitch.py` harness + truth schema
  样例（task-37 负责 harness；本层提供 dump）。验收：P/hanabi 现有 dump 可生成 assembly；
  eval 在 da_shi 现有输出上跑出 baseline（预期 duplicate_leakage 暴露 2 条疑似坏行）。
- **M2（identity 归一）**：fragment 描述符换 deg/声明值；identity/覆盖用归一阈值 +
  config `[purify.stitch]`；删除 C1/B2/C6。验收：da_shi test 指标不下降；hanabi/stay/yuai
  逐字节不变；P 不变；unit 名不出现在 src。
- **M3（候选/分配归一）**：重叠图候选替换固定帧窗口；打分权重/门限由 train 标定；
  删除 A5/A6/B5。验收：candidate_edges 与 merge_precision 报告；P/hanabi/da_shi 不退化。
- **M4（入口显式域）**：`stitch_domain` 从 recognition/CLI 传入；删除 `check_input_order`
  猜测与双跑（A2/A3/A4）；旧路径仅 `ordered_sequence`。验收：hanabi/stay/yuai 逐字节不变；
  da_shi 走 video_row；无猜测路径。
- **M5（标定与 holdout）**：train split 标定全部 `_train` 阈值；da_shi test 只读评测；
  指标进 assessment/CI。验收：v2 阈值记录在 config/spec；holdout 指标稳定。
- **M6（清理）**：删除所有废弃常量/fallback/debug；`grep -rn "da_shi\|hanabi\|stay\|yuai"`
  `src/purify/stitch` 为 0；spec/plan 更新。验收：purify tests/check_spec_counts/构建全过；
  全量 assessment 由 Lead 跑。

## 9. 验收（v2 完成标准）

1. `src/purify/stitch` 中不存在单元名/帧数/帧号特判；所有判定阈值以 `deg/线距/barline/
   比例` 表达（config 单位标注）。
2. `stitch_assembly.json` 稳定、可 diff；`row_assembly_report` 与之字段一致。
3. task-37 harness：行 P/R/F1、merge P/R、unmerged correctness、duplicate_leakage 有
   train/test 报告；da_shi holdout 指标 ≥ 当前实现（45 rows/0 unmerged/6 pages 为参考基线，
   2 条疑似 duplicate 由 truth 决定去留，指标必须解释变化）。
4. 旧 `ordered_sequence`：hanabi/stay/yuai purify/skeleton 逐字节不变；P/hanabi skeleton/
   measure 不变。
5. purify tests 全过；check_spec_counts PASS；构建通过；不 git commit（按任务约束）。

## 10. 风险与回滚

- 风险：归一化阈值一次难标定 → 先做 M1（dump+harness+baseline）、M2 只换单位不换规则，
  保证每步可回退；
- 风险：truth 标注成本 → 先小集（da_shi 17 图 rows/merge pairs/unmerged + P/hanabi 抽样），
  由 task-37 负责；
- 回滚：v2 走 `video_row` 新入口，旧路径 frozen；任一阶段回归则回滚该阶段 commit；
- 禁止：为过 da_shi 再开个案 fallback；禁止恢复全局坐标/catalog；无证据必须 unmerged。
