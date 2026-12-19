# 净化（purify）参数参考

按功能组列出净化层参数：名称、类型、默认值、单位、配置键、来源、说明。`—` 表示不适用或未标注。

> 2026-12-18 台账迁移：`kPBudgetPx`/`kVSBudgetPx`/`kMinLineThicknessPx`/`kMinStaffSpacingPx`/
> `kMinMeasurableStaffSpacingPx` 已作为运营豁免移出 C4 阈值规则（仍保留职责说明）；px 清单
> legacy 59 仍跟踪。`kLineClusterGap` 已删除，线内断口容差改由观测线厚中位数导出。

## 1. 配置与类画像

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `enable_deskew` | bool | true | — | purify.deskew.enable_deskew | include/aiaomr/purify/api.hpp (PurifyOptions) | 是否启用去斜 |
| `enable_denoise` | bool | true | — | purify.clean.enable_denoise | include/aiaomr/purify/api.hpp (PurifyOptions) | normalize 的 3×3 中值去噪；P 类画像关闭 |
| `min_deskew_deg` | double | 0.5 | deg | purify.deskew.min_deskew_deg | include/aiaomr/purify/api.hpp (PurifyOptions) | 常规页去斜的最小角度门；\|angle\| 小于该值不旋转 |
| `max_deskew_deg` | double | 5.0 | deg | purify.deskew.max_deskew_deg | include/aiaomr/purify/api.hpp (PurifyOptions) | 允许去斜的最大角度；超过不旋转 |
| `min_overlap` | double | 0.05 | ratio | purify.clean.min_overlap | include/aiaomr/purify/api.hpp (PurifyOptions) | 拼接搜索的最小重叠比例 |
| `max_ui_cover` | double | 0.40 | ratio | purify.clean.max_ui_cover | include/aiaomr/purify/api.hpp (PurifyOptions) | UI mask 覆盖比例上限；超过记 warning |
| `content_margin` | double | 0.01 | ratio | purify.clean.content_margin | include/aiaomr/purify/api.hpp (PurifyOptions) | 内容框裁切的外扩余量（比例） |
| `min_staff_spacing_px` | double | 20.0 | px | purify.scale.min_staff_spacing_px | include/aiaomr/purify/api.hpp (PurifyOptions) | 输入谱线间距下界；仅 V/S 生效，0 关闭 |
| `max_staff_spacing_px` | double | 30.0 | px | purify.scale.max_staff_spacing_px | include/aiaomr/purify/api.hpp (PurifyOptions) | 输入谱线间距上界；仅 V/S 生效，0 关闭 |
| `max_input_upscale` | double | 2.0 | ratio | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 输入放大的最大倍数（尺度归一化） |
| `max_input_downscale` | double | 2.0 | ratio | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 输入缩小的最大倍数（尺度归一化） |
| `input_max_side_px` | int | 0 | px | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 输入长边预算；0→4096，类画像 P=8192、V/S=5120；显式覆盖 |
| `page_max_side_px` | int | 0 | px | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 输出页长边预算；0→4096，类画像 P=8192、V/S=5120；显式覆盖 |
| `max_pages` | int | 64 | count | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 单次输出页数上限 |
| `source_ids` | vector<string> | — | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | P 多页来源标识；空则自动生成 frame_XXX |
| `stitch_gaps` | bool | false | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 无可信重叠时按输入顺序直接接上；V 类画像开启 |
| `clean_video_ui` | bool | false | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 拼页前裁/抹 UI 条并裁空白边；V 类画像开启 |
| `system_stitch` | bool | false | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 按系统带对齐/去重拼页（优先于整帧拼接）；V 类画像开启 |
| `stitch_domain` | enum | ordered_sequence | — | purify.stitch.stitch_domain | include/aiaomr/purify/api.hpp (PurifyOptions) | 输入域：scan / ordered_sequence / video_row |
| `preserve_input_pages` | bool | true | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | V ordered_sequence：一图一页 |
| `music_roi_trim` | bool | false | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | ordered_sequence：裁/抹 music ROI 外标题/页眉/播放器 UI |
| `declared_staff_lines` | int | 0 | count | — | include/aiaomr/purify/api.hpp (PurifyOptions) | recognition 声明的 staff 线数；0=未声明 |
| `declared_tab_strings` | int | 0 | count | — | include/aiaomr/purify/api.hpp (PurifyOptions) | recognition 声明的 TAB 弦数；0=未声明 |
| `keep_page_mask` | bool | false | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 仅 dump/review 证据；默认不保留页 mask |
| `evaluation_mode` | bool | false | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 评估模式：只告警/降级，置 report.degraded |
| `detect_systems` | bool | true | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 系统行识别开关；显式 false 仅 API/契约测试 |
| `restack` | bool | false | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 按检测到的乐谱行重排页面；需 detect_systems |
| `system_margin_deg` | double | 1.2 | deg | purify.stitch.system_margin_deg | include/aiaomr/purify/api.hpp (PurifyOptions) | core 上下冗余白边（deg 倍数） |
| `mark_margin_deg` | double | 2.5 | deg | purify.stitch.mark_margin_deg | include/aiaomr/purify/api.hpp (PurifyOptions) | core 上方为号行/和弦提示额外留高（deg） |
| `restack_gap_deg` | double | 2.0 | deg | purify.stitch.restack_gap_deg | include/aiaomr/purify/api.hpp (PurifyOptions) | 重排时相邻 band 间空白（deg） |
| `original_png_dir` | string | — | — | — | include/aiaomr/purify/api.hpp (PurifyOptions) | 重排前原页落盘目录；空=不落盘 |
| `kPMinDeskewDeg` | double | 2.0 | deg | — | src/purify/config.cpp:16 | P 类最小去斜角下限（deg） |
| `kPBudgetPx` | int | 8192 | px | — | src/purify/config.cpp:17 | P 类输入/页长边预算（px） |
| `kVSBudgetPx` | int | 5120 | px | — | src/purify/config.cpp:18 | V/S 类输入/页长边预算（px） |
| `enable_denoise` (class P) | class | false | — | — | src/purify/config.cpp (resolve_for_class) | P 类画像强制关闭中值去噪 |
| `min_deskew_deg` (class P) | class | max(config, 2.0) | — | — | src/purify/config.cpp (resolve_for_class) | P 类画像最小去斜角下限 2.0deg |
| `input_max_side_px / page_max_side_px` (class P) | class | 8192 | — | — | src/purify/config.cpp (resolve_for_class) | P 类输入/页长边预算 |
| `stitch_gaps / clean_video_ui / system_stitch` (class V/S) | class | true | — | — | src/purify/config.cpp (resolve_for_class) | V/S 类画像开启系统带拼接与视频 UI 清理 |
| `input_max_side_px / page_max_side_px` (class V/S) | class | 5120 | — | — | src/purify/config.cpp (resolve_for_class) | V/S 输入/页长边预算 |

## 2. 裁切与内容框

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kEdgeBandInkFraction` | double | 0.5 | ratio | — | src/purify/crop/content_box.cpp:16 | 边缘带墨迹比例；边缘连续暗带（黑边/阴影/滚动条）的判据：整行/列过半像素是墨。 |
| `kContentInkFraction` | double | 0.002 | ratio | — | src/purify/crop/content_box.cpp:18 | 内容墨迹比例；内容行/列判据：该行/列墨迹不少于该跨度的 0.2%。 |
| `kMinGlobalInkFraction` | double | 0.0005 | ratio | — | src/purify/crop/content_box.cpp:20 | 最小Global墨迹比例；全图墨迹下限：少于面积 0.05% 视为空白页。 |

## 3. 去斜

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kMinInkFraction` | double | 0.0005 | ratio | — | src/purify/deskew/estimate.cpp:19 | 最小墨迹比例；墨迹像素占比过低的图（空白/纯色）不估角度。 |
| `kMaxInkFraction` | double | 0.6 | ratio | — | src/purify/deskew/estimate.cpp:20 | 最大墨迹比例；墨迹像素占比过低的图（空白/纯色）不估角度。 |
| `kMinScoreGain` | double | 0.02 | — | — | src/purify/deskew/estimate.cpp:22 | 最小分数Gain；找正角后相对 0° 的投影提升下限；低于此认为没有可靠倾斜。 |

## 4. UI mask

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kDarkGray` | double | 70.0 | — | — | src/purify/mask/ui.cpp:17 | 视为暗像素的灰度上限 |
| `kDarkRowFraction` | double | 0.9 | ratio | — | src/purify/mask/ui.cpp:18 | 整行长暗行 |
| `kUniformStd` | double | 8.0 | — | — | src/purify/mask/ui.cpp:19 | 低方差（固定色/纯色块） |
| `kUniformDarkMean` | double | 170.0 | — | — | src/purify/mask/ui.cpp:20 | 固定深色块的平均灰度上限 |
| `kColoredSpread` | double | 30.0 | — | — | src/purify/mask/ui.cpp:21 | RGB 通道均值差（彩色 UI 条） |
| `kColoredMean` | double | 220.0 | — | — | src/purify/mask/ui.cpp:22 | ColoredMean；UI 检测在缩略图上做；阈值按页面比例给出，避免固定 px 随分辨率失效。 |
| `kEdgeBandFraction` | double | 0.2 | ratio | — | src/purify/mask/ui.cpp:23 | 播放器/页眉常驻区：上下 20% |
| `kEdgeDarkFraction` | double | 0.55 | ratio | — | src/purify/mask/ui.cpp:24 | 边缘暗比例；UI 检测在缩略图上做；阈值按页面比例给出，避免固定 px 随分辨率失效。 |
| `kEdgeDarkMean` | double | 130.0 | — | — | src/purify/mask/ui.cpp:25 | UI mask：边缘暗Mean |
| `kScrollbarEdgeFraction` | double | 0.06 | ratio | — | src/purify/mask/ui.cpp:26 | UI mask：Scrollbar边缘比例 |
| `kScrollbarStd` | double | 15.0 | — | — | src/purify/mask/ui.cpp:27 | UI mask：ScrollbarStd |
| `kScrollbarColorDelta` | double | 25.0 | — | — | src/purify/mask/ui.cpp:28 | UI mask：ScrollbarColorDelta |
| `kMinBandFraction` | double | 0.004 | ratio | — | src/purify/mask/ui.cpp:29 | 连续同类行/列的最小厚度 |
| `kOvermaskGuard` | double | 0.85 | — | — | src/purify/mask/ui.cpp:30 | 覆盖超过该比例视为误检（深色整页） |

## 5. 系统检测与带间距

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kMinRowFraction` | double | 0.25 | ratio | — | src/purify/system/detect.cpp:89 | 最小行比例；视频末行只有半页宽（hanabi 105-107）：固定 0.6 的线行比例会把整行丢掉，后续拼接/裁剪也 就看不到它。 |
| `kRelativeRowFraction` | double | 0.75 | ratio | — | src/purify/system/detect.cpp:90 | Relative行比例；视频末行只有半页宽（hanabi 105-107）：固定 0.6 的线行比例会把整行丢掉，后续拼接/裁剪也 就看不到它。 |
| `kMinResidualRows` | int | 40 | count | — | src/purify/system/detect.cpp:91 | 最小残差Rows；视频末行只有半页宽（hanabi 105-107）：固定 0.6 的线行比例会把整行丢掉，后续拼接/裁剪也 就看不到它。 |
| `kSpacingGapToleranceRatio` | double | 0.05 | ratio | — | src/purify/system/detect/band_spacing.cpp:50 | 间距间隙Tolerance比例；行心取整/缩放会带来抖动：同一线距的 gap 会被拆成相邻整数（如 19/20 各 2 次）。base 选择主路径按“与组首 gap 差 ≤ceil(0.05×组首 gap)”并组（组首为界防链式桥接），取组计数 ≥`min_spacing_gap_count` 的最小 gap 作 base；deg/px 无关的 ratio。 |
| `kDarkThreshold` | double | 170.0 | — | — | src/purify/system/detect/internal.hpp:20 | 暗阈值；V 拼接路径沿用的固定灰度阈值：抽取前就是这个值，改它会改变 V 拼接结果。 |

## 6. 行拼接（row）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kMinNumberRowInkRate` | double | 0.002 | ratio | — | src/purify/stitch/row/row_fragments.cpp:46 | 最小数字行墨迹比例；号行是否存在：按“号行条墨迹率”判定（结构证据，噪声不因单点墨迹放行）。 |
| `kPartialBarlineMinMatch` | double | 0.05 | — | — | src/purify/stitch/row/row_geometry.cpp:14 | 局部小节线最小Match；partial 上下合并：竖线 x 对齐得分下限、TAB 弦距容差、至少重叠行数、合并高/参考高区间。 |
| `kPartialSpacingToleranceDeg` | double | 0.15 | deg | — | src/purify/stitch/row/row_geometry.cpp:16 | 局部间距Tolerance角度；跨帧补缝/弦距校验：按 deg（staff spacing）归一，不按固定 px/行数。 |
| `kPartialMaxGapDeg` | double | 8.0 | deg | — | src/purify/stitch/row/row_geometry.cpp:17 | 局部最大间隙角度；跨帧补缝/弦距校验：按 deg（staff spacing）归一，不按固定 px/行数。 |
| `kPartialMinHeightRatio` | double | 0.7 | ratio | — | src/purify/stitch/row/row_geometry.cpp:18 | 局部最小高度比例；跨帧补缝/弦距校验：按 deg（staff spacing）归一，不按固定 px/行数。 |
| `kPartialMaxHeightRatio` | double | 2.0 | ratio | — | src/purify/stitch/row/row_geometry.cpp:19 | 局部最大高度比例；跨帧补缝/弦距校验：按 deg（staff spacing）归一，不按固定 px/行数。 |
| `kRowDupContentNcc` | double | 0.9 | score | — | src/purify/stitch/row/row_model.hpp:29 | 行重复内容NCC；行去重阈值：内容 NCC + 号行 NCC；号行被帧边切掉的一侧只用内容 NCC。 |
| `kRowDupNumberNcc` | double | 0.82 | score | — | src/purify/stitch/row/row_model.hpp:30 | 行重复数字NCC；行去重阈值：内容 NCC + 号行 NCC；号行被帧边切掉的一侧只用内容 NCC。 |
| `kRowDupClippedContentNcc` | double | 0.93 | score | — | src/purify/stitch/row/row_model.hpp:31 | 行重复裁切内容NCC；行去重阈值：内容 NCC + 号行 NCC；号行被帧边切掉的一侧只用内容 NCC。 |
| `kMinCandidateScore` | double | 0.32 | score | — | src/purify/stitch/row/row_residual.cpp:176 | 行拼接（row）：最小候选分数 |
| 内联阈值 | int | 4 | count_px | — | src/purify/stitch/row/row_fragments.cpp:42 | 存量像素计数门（连通/墨迹计数） |
| 内联阈值 | int | 170 | luma8 | — | src/purify/stitch/row/row_fragments.cpp:84 | 内联绝对 luma8 阈值：`dark += row[x] < 170 ? 1 : 0;` |
| 内联阈值 | int | 170 | luma8 | — | src/purify/stitch/row/row_fragments.cpp:91 | 内联绝对 luma8 阈值：`dark += value < 170 ? 1 : 0;` |
| 内联阈值 | int | 170 | luma8 | — | src/purify/stitch/row/row_geometry.cpp:261 | 内联绝对 luma8 阈值：`number_ink += row[x] < 170 ? 1 : 0;` |
| 内联阈值 | int | 170 | luma8 | — | src/purify/stitch/row/row_geometry.cpp:346 | 内联绝对 luma8 阈值：`candidate.meta.top_ink += row[x] < 170 ? 1 : 0;` |
| 内联阈值 | int | 170 | luma8 | — | src/purify/stitch/row/row_geometry.cpp:352 | 内联绝对 luma8 阈值：`candidate.meta.bottom_ink += row[x] < 170 ? 1 : 0;` |
| 内联阈值 | int | 200 | luma8 | — | src/purify/stitch/row/row_pairing.cpp:44 | 内联绝对 luma8 阈值：`dark += image.at(x, y) < 200 ? 1 : 0;` |

## 7. 系统缝合/去重

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kBandPadTopSpacings` | double | 3.5 | deg | — | src/purify/stitch/system/band.cpp:31 | 带外扩顶部Spacings；印刷小节号在五线上方约 1-2 个线距；五线外的加线高音/超高符梁可能更高。 |
| `kBandPadBottomSpacings` | double | 1.5 | deg | — | src/purify/stitch/system/band.cpp:32 | 带外扩底部Spacings；印刷小节号在五线上方约 1-2 个线距；五线外的加线高音/超高符梁可能更高。 |
| `kBandPadMinSpacings` | double | 0.5 | deg | — | src/purify/stitch/system/band.cpp:33 | 带外扩最小Spacings；印刷小节号在五线上方约 1-2 个线距；五线外的加线高音/超高符梁可能更高。 |
| `kPageBandGapSpacings` | double | 4.0 | deg | — | src/purify/stitch/system/band.cpp:36 | 页带间隙Spacings；页内系统间空白（相对 staff 线距）的下限：约 4 个线距，保证“系统之间”明显宽于“系统内 staff→TAB”，否则后阶段按间隙分带会把两条系统并成一条。 |
| `kMergeMinConfidence` | double | 0.8 | score | — | src/purify/stitch/system/merge.cpp:26 | 合并置信度下限（契约 §5.1 初值） |
| `kStripMaxFraction` | double | 0.35 | ratio | — | src/purify/stitch/system/merge.cpp:30 | 缺失带高占上帧高的上限 |
| `kMergeMinHeightRatio` | double | 0.9 | ratio | — | src/purify/stitch/system/merge.cpp:31 | 合并带高 / 参考带高 的合理区间 |
| `kMergeMaxHeightRatio` | double | 1.9 | ratio | — | src/purify/stitch/system/merge.cpp:32 | 合并最大高度比例；以下像素余量全部按线距/带高缩放，不再写死 px。 |
| `kMergeDegTolerance` | double | 1.0 | ratio | — | src/purify/stitch/system/merge.cpp:33 | 两侧线距中位数容差（整数取整会抖 0.5px） |
| `kMergeGridMinConfidence` | double | 0.8 | score | — | src/purify/stitch/system/merge.cpp:34 | 线网格残差归一化后的置信度下限 |
| `kMergePixelFloor` | double | 0.6 | — | — | src/purify/stitch/system/merge.cpp:35 | 灰度 NCC 只作内容一致性下限（不作对齐） |
| `kMergeNccWeight` | double | 0.25 | ratio | — | src/purify/stitch/system/merge.cpp:36 | NCC 在置信度里的权重（结构为主） |
| `kRowDupMaxDegDelta` | double | 1.0 | deg | — | src/purify/stitch/system/seam_dedupe.cpp:15 | 行重复最大角度Delta；---- 行模式与旧路径重复行去重共用的行级判据 ---- 去重判据里“行结构一致”的容差。 |
| `kRowDupMinHeightRatio` | double | 0.85 | ratio | — | src/purify/stitch/system/seam_dedupe.cpp:16 | 行重复最小高度比例；---- 行模式与旧路径重复行去重共用的行级判据 ---- 去重判据里“行结构一致”的容差。 |
| `kRowDupMaxHeightRatio` | double | 1.2 | ratio | — | src/purify/stitch/system/seam_dedupe.cpp:17 | 行重复最大高度比例；---- 行模式与旧路径重复行去重共用的行级判据 ---- 去重判据里“行结构一致”的容差。 |
| `kRowDupContentNcc` | double | 0.9 | score | — | src/purify/stitch/system/seam_dedupe.cpp:19 | 行重复内容NCC；同一行的内容/号行 NCC 门槛；号行不可用时内容要求更严格。 |
| `kRowDupContentWithoutNumberNcc` | double | 0.93 | score | — | src/purify/stitch/system/seam_dedupe.cpp:20 | 行重复内容Without数字NCC；同一行的内容/号行 NCC 门槛；号行不可用时内容要求更严格。 |
| `kRowDupNumberNcc` | double | 0.82 | score | — | src/purify/stitch/system/seam_dedupe.cpp:21 | 行重复数字NCC；同一行的内容/号行 NCC 门槛；号行不可用时内容要求更严格。 |
| `kRowDupClippedContentNcc` | double | 0.95 | score | — | src/purify/stitch/system/seam_dedupe.cpp:23 | 行重复裁切内容NCC；帧边残带缺一根 staff 线时证据更弱：号行必须可用且分数更高，内容也更严。 |
| `kRowDupClippedNumberNcc` | double | 0.88 | score | — | src/purify/stitch/system/seam_dedupe.cpp:24 | 行重复裁切数字NCC；帧边残带缺一根 staff 线时证据更弱：号行必须可用且分数更高，内容也更严。 |
| `kRowDupClippedPhasePx` | int | 3 | px | — | src/purify/stitch/system/seam_dedupe.cpp:25 | 行重复裁切Phasepx；帧边残带缺一根 staff 线时证据更弱：号行必须可用且分数更高，内容也更严。 |
| `kRowNoiseSmoothHalfSpanPx` | int | 2 | px | — | src/purify/stitch/system/seam_dedupe.cpp:28 | 行噪声平滑半跨度px；C3-noise 行样本平滑核半宽（5×5 盒式）：噪声方差压到 1/25，仍为固定 px 核、未随 deg/scale 推导；PX-1 记 legacy_fixed_kernel（见 PX-1 清单），待按线距/尺度迁移。 |
| `kDarkThreshold` | double | 170.0 | — | — | src/purify/stitch/system/seam_projection.cpp:16 | 暗阈值；---- P2.5 跨帧合并的行结构工具（系统带无重叠时用）---- |
| `kLineRowPeakFraction` | double | 0.5 | ratio | — | src/purify/stitch/system/seam_projection.cpp:20 | 线行门 = 整帧行投影观测峰值 × 该比例（derived：derivation + owner=stitch + selection_method；不再固定 0.35×页宽，也无 px）；`line_centers` 与 `count_line_rows` 共用 |
| `kContentInkCut` | int | 210 | — | — | src/purify/stitch/system/seam_projection.cpp:22 | 内容墨迹裁切；行内容检测阈值比谱线阈值宽：视频高亮会把谱线压到 170–210 灰，只认 < 170 会漏线。 |
| 内联阈值 | int | 170 | luma8 | — | src/purify/stitch/system/band_metrics.cpp:19 | 内联绝对 luma8 阈值：`dark += sample.at(x, y) < 170 ? 1 : 0;` |
| 内联阈值 | int | 8 | count_px | — | src/purify/stitch/system/band_metrics.cpp:20 | 存量像素计数门（连通/墨迹计数） |
| 内联阈值 | int | 170 | luma8 | — | src/purify/stitch/system/band_metrics.cpp:43 | 内联绝对 luma8 阈值：`dark += gray.at(x, y) < 170 ? 1 : 0;` |
| 内联阈值 | int | 200 | luma8 | — | src/purify/stitch/system/seam_dedupe.cpp:170 | 内联绝对 luma8 阈值：`dark += image.at(x, y) < 200 ? 1 : 0;` |
| 内联阈值 | int | 2 | count_px | — | src/purify/stitch/system/seam_projection.cpp:113 | 存量像素计数门（连通/墨迹计数） |
| 内联阈值 | int | 200 | luma8 | — | src/purify/stitch/system/sequence.cpp:166 | 内联绝对 luma8 阈值：`dark += upper_gray.at(x, y) < 200 ? 1 : 0;` |

> 线行聚类：`line_centers` 先按连续暗行成线，线内小断口的容差取**观测线行厚度中位数**；
> 不再使用固定 `kLineClusterGap=3px`。seam 线行门改为**整帧行投影观测峰值 × `kLineRowPeakFraction=0.5`**；
> 内容块顶先跳过**至多一档观测线距**的前导空白，进入内容块后**首个空行即停**（不再使用
> `kContentBlankRun=6`，线距取调用方已有 `lower_spacing`/`prior.staff_spacing`）。

## 8. 拼接规划

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kBlankVariance` | double | 4.0 | — | — | src/purify/stitch/match.cpp:14 | 灰度方差 < 4 视为“空白带” |
| `kMinReorderGain` | double | 0.05 | — | — | src/purify/stitch/order.cpp:21 | 最小ReorderGain；链式顺序相对原顺序的最小提升（NCC 单位），低于此认为歧义、保持原顺序。 |
| `kDuplicateOverlap` | double | 0.98 | ratio | — | src/purify/stitch/order.cpp:23 | Duplicate重叠；去重：重叠比例 > 0.98 且匹配分数够高才丢弃后帧。 |
| `kDuplicateCandidate` | double | 0.95 | — | — | src/purify/stitch/order.cpp:24 | Duplicate候选；去重：重叠比例 > 0.98 且匹配分数够高才丢弃后帧。 |
| `kDuplicateScore` | double | 0.85 | score | — | src/purify/stitch/order.cpp:25 | Duplicate分数；去重：重叠比例 > 0.98 且匹配分数够高才丢弃后帧。 |
| `kMinStitchScore` | double | 0.75 | score | — | src/purify/stitch/overlap.hpp:18 | 最小Stitch分数；低于此认为匹配不可信（避免无关帧被拼上）。 |

## 9. 视频帧清理

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kSolidRunMinPageFraction` | double | 0.1 | ratio | — | src/purify/video/frame_cleanup.cpp:255 | 视频帧清理：实心连续段最小页比例 |
| `kMinChroma` | int | 8 | — | — | src/purify/video/frame_cleanup.cpp:46 | max-min 通道差：低于它认为是灰/白 |
| `kMinBright` | int | 120 | — | — | src/purify/video/frame_cleanup.cpp:47 | 最小通道：低于它认为是墨迹 |
| `kStrongChroma` | int | 60 | — | — | src/purify/video/frame_cleanup.cpp:48 | 深色高饱和：不透明彩色 UI（播放头/进度条） |
| `kMinNoiseSamplePixels` | std::size_t | 4096 | — | — | src/purify/video/frame_cleanup.cpp:53 | 小图样本不足以估噪声底，沿用常数门 |
| `kLineRowFraction` | double | 0.15 | ratio | — | src/purify/video/music_roi.cpp:74 | 谱线行比例；末行可能只有 1-3 个小节，谱线不足页宽的一半（hanabi 105-107 约 43%）。 |
| 内联阈值 | int | 210 | luma8 | — | src/purify/video/frame_cleanup.cpp:159 | 内联绝对 luma8 阈值：`if (common::luma_rgb(pixel, image.channels) < 210) {` |
| 内联阈值 | int | 2 | count_px | — | src/purify/video/frame_cleanup.cpp:170 | 存量像素计数门（连通/墨迹计数） |
| 内联阈值 | int | 70 | luma8 | — | src/purify/video/frame_cleanup.cpp:206 | 内联绝对 luma8 阈值：`if (common::luma_rgb(pixel, image.channels) < 70) {` |
| 内联阈值 | int | 128 | luma8 | — | src/purify/video/frame_cleanup.cpp:252 | 内联绝对 luma8 阈值：`luma_at(x, y) < 128 ? uint8_t{1} : uint8_t{0};` |
| 内联阈值 | int | 220 | luma8 | — | src/purify/video/frame_cleanup.cpp:390 | 内联绝对 luma8 阈值：`if (strip[offset] != 0 \|\| luma_at(x, y) >= 220) {` |
| 内联阈值 | int | 90 | luma8 | — | src/purify/video/frame_cleanup.cpp:460 | 内联绝对 luma8 阈值：`if (luminance < 90) {` |
| 内联阈值 | int | 40 | chroma8 | — | src/purify/video/frame_cleanup.cpp:463 | 内联绝对 chroma8 阈值：`if (maxc - minc > 40) {` |
| 内联阈值 | int | 70 | luma8 | — | src/purify/video/frame_cleanup.cpp:471 | 内联绝对 luma8 阈值：`if (mean < 70.0 && dark_fraction > 0.5) {` |
| 内联阈值 | int | 4 | chroma8 | — | src/purify/video/frame_cleanup.cpp:79 | 内联绝对 chroma8 阈值：`bool noisy = noise_floor_chroma >= 4;` |
| 内联阈值 | int | 5x5 | px | — | src/purify/video/frame_cleanup.cpp:85 | 存量固定像素平滑核（cv::blur 5x5） |
| 内联阈值 | int | 40 | chroma8 | — | src/purify/video/music_roi.cpp:29 | 内联绝对 chroma8 阈值：`if (maxc - minc > 40) {` |
| 内联阈值 | int | 160 | luma8 | — | src/purify/video/music_roi.cpp:33 | 内联绝对 luma8 阈值：`if (luminance < 160) {` |
| 内联阈值 | int | 160 | luma8 | — | src/purify/video/music_roi.cpp:61 | 内联绝对 luma8 阈值：`row_dark[static_cast<std::size_t>(y)] += row[x] < 160 ? 1 : 0;` |

## 10. 页面流程/收口

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kMinMeasurableStaffSpacingPx` | double | 5.0 | px | — | src/purify/p_flow.cpp:23 | 最小Measurable谱表间距px；P 与 V/S 共用 PurifyOptions 的 staff 间距上下界；P 在页内实测后落到该区间。 |
| `kGeometryThresholds` | int | [150, 170, 190, 205, 215] | — | — | src/purify/p_flow.cpp:26 | 几何阈值；页内几何的灰度阈值梯；几何失败后的回退估角复用同一组阈值（从高到低：先取墨迹更全的）。 |
| `kMinLineThicknessPx` | double | 1.0 | px | — | src/purify/page_finalize_internal.hpp:28 | 最小谱线厚度px；缩放后的最小可检测尺度（估算值；低于此值标 degraded，不静默继续）。 |
| `kMinStaffSpacingPx` | double | 8.0 | px | — | src/purify/page_finalize_internal.hpp:29 | 最小谱表间距px；缩放后的最小可检测尺度（估算值；低于此值标 degraded，不静默继续）。 |

## 11. 全局/警告

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kSkewSearchDeg` | double | 15.0 | deg | — | src/purify/warnings.hpp:14 | Skew搜索角度；倾斜搜索范围必须大于 max_deskew_deg，否则无法判定“超过上限不转”。 |
| `kFallbackSkewThresholds` | int | [215, 205, 190, 170, 150] | — | — | src/purify/warnings.hpp:17 | FallbackSkew阈值；倾斜回退的多阈值估计梯度（由高到低：先取墨迹更全的）。 |
| `kScrollSplitOverlap` | double | 0.2 | ratio | — | src/purify/warnings.hpp:19 | ScrollSplit重叠；S 切段重叠：落在 [min_overlap, 0.40] 内，保证拼接搜索能覆盖。 |

## 附：非判定常量（豁免）

| 名称 | 值 | 单位 | 来源 | 说明 |
|---|---|---|---|---|
| kAnalysisMaxSide | 2048 | — | src/purify/crop/content_box.cpp:14 | 分析用降采样长边上限（性能限制） |
| kAnalysisMaxSide | 1600 | — | src/purify/deskew/estimate.cpp:17 | 分析用降采样长边上限（性能限制） |
| kCoarseStep | 0.25 | — | src/purify/deskew/estimate.cpp:23 | deskew 粗搜索步长（搜索参数，非判定阈值） |
| kMidStep | 0.05 | — | src/purify/deskew/estimate.cpp:24 | deskew 中搜索步长（搜索参数，非判定阈值） |
| kFineStep | 0.01 | — | src/purify/deskew/estimate.cpp:25 | deskew 细搜索步长（搜索参数，非判定阈值） |
| kZeroAngleDeg | 1e-6 | deg | src/purify/deskew/rotate.cpp:17 | 数值保护 epsilon（角度≈0 不旋转） |
| kMaxMaskRegions | 24 | — | src/purify/evidence/dump.cpp:20 | evidence dump mask 区域上限（输出限制） |
| kFrameLabelX | 4 | — | src/purify/evidence/dump.cpp:21 | evidence dump 帧标签布局 |
| kFrameLabelY | 48 | — | src/purify/evidence/dump.cpp:22 | evidence dump 帧标签布局 |
| kFrameLabelWidth | 48 | — | src/purify/evidence/dump.cpp:23 | evidence dump 帧标签布局 |
| kFrameLabelHeight | 32 | — | src/purify/evidence/dump.cpp:24 | evidence dump 帧标签布局 |
| kMaxSourceIdLabel | 60 | — | src/purify/evidence/dump.cpp:25 | evidence dump 标签长度上限（输出限制） |
| kRowLineThickness | 1 | — | src/purify/evidence/dump.cpp:31 | evidence dump 行线宽（输出布局） |
| kAnalysisMaxSide | 1536 | — | src/purify/mask/ui.cpp:16 | 分析用降采样长边上限（性能限制） |
| kAnalysisMaxSide | 1024 | — | src/purify/page_finalize_internal.hpp:71 | 分析用降采样长边上限（性能限制） |
| kSampleWidth | 384 | — | src/purify/stitch/match.cpp:13 | 拼接匹配采样宽（采样/性能） |
| kFlatVariance | 1e-6 | — | src/purify/stitch/match.cpp:15 | 数值保护 epsilon（方差≈0 判平） |
| kMaxRefineRows | 3 | count | src/purify/stitch/match.cpp:16 | 拼接精修半径（搜索范围） |
| kOrderSampleWidth | 96 | — | src/purify/stitch/order.cpp:16 | 页序比较采样宽（采样/性能） |
| kFullMatrixLimit | 16 | — | src/purify/stitch/order.cpp:18 | 页序全矩阵比较的页数上限（性能限制） |
| kOrderWindow | 8 | — | src/purify/stitch/order.cpp:19 | 页序邻域窗口（性能限制） |
| kRowCompleteStaffLines | 5 | count | src/purify/stitch/row/row_model.hpp:26 | 行配对假设的 staff 线数 5（格式不变量） |
| kRowMinTabLines | 3 | count | src/purify/stitch/row/row_model.hpp:27 | 行配对假设的 TAB 最少 3 弦（格式不变量） |
| kInf | 1 << 20 | — | src/purify/stitch/row/row_pairing.cpp:233 | 页序匹配代价哨兵值（无穷大） |
| kMaxVerifyCandidates | 4 | count | src/purify/stitch/row/row_pairing.cpp:83 | 页序校验候选数上限（性能限制） |
| kMaxGraphDistance | 2 | — | src/purify/stitch/row/row_residual.cpp:175 | overlap graph 搜索距离上限（搜索参数） |
| kCompleteStaffLines | 5 | count | src/purify/stitch/system/merge.cpp:29 | 完整 staff 行 5 线（格式不变量） |
| kRowSampleCols | 160 | — | src/purify/stitch/system/seam_dedupe.cpp:235 | 行去重采样列数（采样/性能） |
| kSegmentRows | 24 | count | src/purify/stitch/system/seam_dedupe.cpp:236 | 行去重分段行数（采样/性能） |
| kMaxRowShift | 6 | — | src/purify/stitch/system/seam_dedupe.cpp:237 | 去重行移搜索上限（搜索范围） |
| kNumberStripRows | 36 | count | src/purify/stitch/system/seam_dedupe.cpp:306 | 号条采样行数（采样/性能） |
| kMaxRowShift | 6 | — | src/purify/stitch/system/seam_dedupe.cpp:350 | 去重行移搜索上限（搜索范围） |
| kBandSampleWidth | 160 | — | src/purify/stitch/system_seam.cpp:17 | 拼接带采样宽（性能/采样） |
| kMaxOverlapBands | 3 | — | src/purify/stitch/system_seam.cpp:18 | 拼接重叠带上限（性能限制） |
| kStaffLineCount | 5 | count | src/purify/internal/system_band.hpp:13 | staff 固定 5 线（格式常量） |
| kCompleteTabStrings | 4 | count | src/purify/internal/system_band.hpp:14 | TAB 固定 4 弦（格式常量） |
| kMinStaffLines | 3 | count | src/purify/internal/system_band.hpp:15 | 至少 3 线 = 5−2（由格式常数派生） |
| kMinTabLines | 3 | count | src/purify/internal/system_band.hpp:16 | 至少 3 弦 = 4−1（由格式常数派生） |
| kMaxMissingStaffLines | 2 | count | src/purify/internal/system_band.hpp:17 | 缺失带最多 2 线 = 5−3（由格式常数派生） |
| kTabLineGapToDeg | 1.5 | deg | src/purify/system/layout.cpp:19 | TAB 弦距→staff 线距的固定换算系数（格式关系） |
| kDegRoundScale | 10 | deg | src/purify/system/layout.cpp:21 | deg 保留 1 位小数的量化尺度（输出精度） |
| kPageLabelWidth | 3 | — | src/purify/system/apply.cpp:24 | 页标签编号宽度（输出布局） |
| kMinPageSidePx | 8 | px | src/purify/warnings.hpp:21 | 输入页边长合法性下限（流程保护，不是检测阈值） |
