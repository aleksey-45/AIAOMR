# 骨架（skeleton）参数参考

按功能组列出骨架层参数：名称、类型、默认值、单位、配置键、来源、说明。`—` 表示不适用或未标注。

## 1. 配置与选项

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `max_pages` | int | 64 | count | skeleton.max_pages | include/aiaomr/skeleton/api.hpp (SkeletonOptions) | 单次输出页数上限 |
| `max_measures` | int | 4096 | count | skeleton.max_measures | include/aiaomr/skeleton/api.hpp (SkeletonOptions) | 全曲显示格上限 |
| `system_sort_printed` | bool | false | — | — | include/aiaomr/skeleton/api.hpp (SkeletonOptions) | false=按输入页序；true=旧滚动视频跨页按行首印刷号排序 |
| `layout_rows` | vector<RowKind> | — | — | — | include/aiaomr/skeleton/api.hpp (SkeletonOptions) | recognition rows/--rows 的已知垂直结构；与 purify systems 冲突时以 purify 为准 |
| `keep_crop_sub_images` | bool | true | — | — | include/aiaomr/skeleton/api.hpp (SkeletonOptions) | 是否在裁片预存 staff_image/tab_image/rows[].image 子图 |
| `polish_system_lines` | bool | true | — | — | include/aiaomr/skeleton/api.hpp (SkeletonOptions) | 消费 purify systems 时在 band 内精修 rows[].lines（±2px） |

## 2. 公共/反复圆点/多位数合并

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `repeat_dot_max_deg` | double | 0.8 | deg | skeleton.common.repeat_dot_max_deg | include/aiaomr/skeleton/api.hpp:295 | 圆点外接框长边上限（deg） |
| `repeat_dot_min_area_deg2` | double | 0.015 | deg² | skeleton.common.repeat_dot_min_area_deg2 | include/aiaomr/skeleton/api.hpp:296 | 圆点连通域面积下限（deg^2；0.015deg²≈6px²@20deg） |
| `repeat_dot_reach_deg` | double | 1.2 | deg | skeleton.common.repeat_dot_reach_deg | include/aiaomr/skeleton/api.hpp:297 | 圆点相对小节线簇的搜索半径（deg） |
| `repeat_dot_row_tol_deg` | double | 0.4 | deg | skeleton.common.repeat_dot_row_tol_deg | include/aiaomr/skeleton/api.hpp:298 | 圆点中心到 1.5/2.5deg 行的容差（deg） |
| `merge_gap_deg` | double | 0.6 | deg | skeleton.common.merge_gap_deg | include/aiaomr/skeleton/api.hpp:299 | 多位数合并：水平间隙（deg） |
| `merge_dy_deg` | double | 0.15 | deg | skeleton.common.merge_dy_deg | include/aiaomr/skeleton/api.hpp:300 | 多位数合并：底边差（deg） |
| `merge_dh_ratio` | double | 0.1 | ratio | skeleton.common.merge_dh_ratio | include/aiaomr/skeleton/api.hpp:301 | 多位数合并：字高差比例 |

## 3. 谱线组与 TAB 配对

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `line_spacing_tol` | double | 0.25 | ratio | skeleton.lines.line_spacing_tol | include/aiaomr/skeleton/api.hpp:307 | 等间距容差（相对中位间距） |
| `tab_spacing_ratio` | double | 1.2 | ratio | skeleton.lines.tab_spacing_ratio | include/aiaomr/skeleton/api.hpp:308 | TAB 弦间距 / 五线间距 下限 |
| `tab_gap_min_deg` | double | 2.0 | deg | skeleton.lines.tab_gap_min_deg | include/aiaomr/skeleton/api.hpp:309 | 五线末线到 TAB 首线的间距下限（deg） |
| `tab_gap_max_deg` | double | 20.0 | deg | skeleton.lines.tab_gap_max_deg | include/aiaomr/skeleton/api.hpp:310 | 同上上限（deg） |

## 4. 小节切分

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `staff_bar_coverage` | double | 0.9 | ratio | skeleton.split.staff_bar_coverage | include/aiaomr/skeleton/api.hpp:316 | 五线带竖线贯穿率下限（0..1） |
| `tab_bar_coverage` | double | 0.75 | ratio | skeleton.split.tab_bar_coverage | include/aiaomr/skeleton/api.hpp:317 | TAB 带竖线贯穿率下限（0..1） |
| `bar_cluster_gap_deg` | double | 1.5 | deg | skeleton.split.bar_cluster_gap_deg | include/aiaomr/skeleton/api.hpp:318 | 同一小节线的多根竖线合并间距（deg） |
| `min_measure_width_deg` | double | 0.15 | deg | skeleton.split.min_measure_width_deg | include/aiaomr/skeleton/api.hpp:319 | 最小小节框宽（deg；0.15deg≈3px@20deg） |
| `interior_margin_deg` | double | 0.25 | deg | skeleton.split.interior_margin_deg | include/aiaomr/skeleton/api.hpp:320 | 剔除系统首尾竖线的内缩量（deg） |
| `tab_band_trusted_deg` | double | 2.5 | deg | skeleton.split.tab_band_trusted_deg | include/aiaomr/skeleton/api.hpp:321 | TAB 带可信的最小高度（deg） |
| `edge_gap_deg` | double | 5.0 | deg | skeleton.split.edge_gap_deg | include/aiaomr/skeleton/api.hpp:322 | 所选带终点距系统自身右端（两带 run 的 max(last)；无 run 回退页右端）超过该值时补线（deg） |
| `edge_take_deg` | double | 3.5 | deg | skeleton.split.edge_take_deg | include/aiaomr/skeleton/api.hpp:323 | 补线：另一带竖线落在系统右端 ±该容差内才接受（deg） |
| `edge_clear_deg` | double | 2.0 | deg | skeleton.split.edge_clear_deg | include/aiaomr/skeleton/api.hpp:324 | 补线：与已选末条线的净距（deg） |

## 5. 裁片

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `crop_margin_deg` | double | 0.5 | deg | skeleton.crop.crop_margin_deg | include/aiaomr/skeleton/api.hpp:330 | 裁片纵向（上下）外扩，单位 deg；横向不外扩 |
| `boundary_trim_search_deg` | double | 1.6 | deg | skeleton.crop.boundary_trim_search_deg | include/aiaomr/skeleton/api.hpp:331 | 左右边界装饰（小节线/反复圆点）搜索窗，单位 deg |

## 6. 页眉/头部

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `region_ratio` | double | 0.45 | ratio | — | include/aiaomr/skeleton/api.hpp:337 | header 搜索窗宽上限占页剩余宽度比例（0..1） |
| `left_run_min_deg` | double | 1.2 | deg | — | include/aiaomr/skeleton/api.hpp:338 | 系统左边线：谱线行连续暗 run 最小长度（deg；1.2deg≈24px@20deg） |
| `band_pad_deg` | double | 0.7 | deg | — | include/aiaomr/skeleton/api.hpp:340 | 谱带上下各留的 pad（deg） |
| `window_deg` | double | 10.5 | deg | — | include/aiaomr/skeleton/api.hpp:341 | header 字形搜索窗宽（deg） |
| `start_gap_deg` | double | 2.0 | deg | — | include/aiaomr/skeleton/api.hpp:342 | 首个字形离系统左边线的最大间隙（deg） |
| `join_gap_deg` | double | 1.1 | deg | — | include/aiaomr/skeleton/api.hpp:343 | header 字形串内部水平间隙上限（deg） |
| `end_pad_deg` | double | 0.4 | deg | — | include/aiaomr/skeleton/api.hpp:344 | 串右缘外扩 pad（deg） |
| `block_min_area_deg2` | double | 0.02 | deg² | — | include/aiaomr/skeleton/api.hpp:345 | header 墨块面积下限（deg^2） |
| `clef_min_width_deg` | double | 1.2 | deg | — | include/aiaomr/skeleton/api.hpp:346 | 谱号宽/高下限（deg） |
| `clef_max_width_deg` | double | 3.2 | deg | — | include/aiaomr/skeleton/api.hpp:347 | 页眉/头部：谱号最大宽度（deg） |
| `clef_min_height_deg` | double | 3.3 | deg | — | include/aiaomr/skeleton/api.hpp:348 | 页眉/头部：谱号最小高度（deg） |
| `clef_dot_max_deg` | double | 0.9 | deg | — | include/aiaomr/skeleton/api.hpp:349 | 谱号圆点外接框上限（deg） |
| `clef_dot_min_height_deg` | double | 0.2 | deg | — | include/aiaomr/skeleton/api.hpp:350 | 页眉/头部：谱号附点最小高度（deg） |
| `clef_dot_min_area_deg2` | double | 0.015 | deg² | — | include/aiaomr/skeleton/api.hpp:351 | 圆点面积下限（deg^2；0.015deg²≈6px²@20deg） |
| `clef_dot_reach_deg` | double | 1.5 | deg | — | include/aiaomr/skeleton/api.hpp:352 | 圆点搜索窗：谱号右缘起（deg） |
| `key_run_min_width_deg` | double | 0.2 | deg | — | include/aiaomr/skeleton/api.hpp:353 | 调号字形列段宽（deg） |
| `key_run_max_width_deg` | double | 2.2 | deg | — | include/aiaomr/skeleton/api.hpp:354 | 页眉/头部：调号连续段最大宽度（deg） |
| `key_min_height_deg` | double | 1.8 | deg | — | include/aiaomr/skeleton/api.hpp:355 | 调号字形高度带（deg） |
| `key_max_height_deg` | double | 3.0 | deg | — | include/aiaomr/skeleton/api.hpp:356 | 页眉/头部：调号最大高度（deg） |
| `key_max_accidentals` | double | 7.0 | count | — | include/aiaomr/skeleton/api.hpp:357 | 调号升降号数量上限 |
| `barline_like_width_deg` | double | 0.5 | deg | — | include/aiaomr/skeleton/api.hpp:358 | 小节线形字形：宽/高（deg），终止 header 链 |
| `barline_like_height_deg` | double | 4.2 | deg | — | include/aiaomr/skeleton/api.hpp:359 | 页眉/头部：小节线like高度（deg） |
| `item_staff_tol_deg` | double | 0.35 | deg | — | include/aiaomr/skeleton/api.hpp:360 | header 字形必须落在谱表带内的容差（deg） |
| `timesig_run_min_width_deg` | double | 0.55 | deg | — | include/aiaomr/skeleton/api.hpp:361 | 拍号列段宽（deg） |
| `timesig_run_max_width_deg` | double | 2.0 | deg | — | include/aiaomr/skeleton/api.hpp:362 | 页眉/头部：timesig连续段最大宽度（deg） |
| `timesig_min_height_deg` | double | 3.2 | deg | — | include/aiaomr/skeleton/api.hpp:363 | 拍号数字对高度带（deg） |
| `timesig_max_height_deg` | double | 4.2 | deg | — | include/aiaomr/skeleton/api.hpp:364 | 页眉/头部：timesig最大高度（deg） |
| `change_digit_accept` | double | 0.8 | score | — | include/aiaomr/skeleton/api.hpp:365 | 系统内拍号变更事件：数字模板分下限（0..1） |

## 7. 记号（marks）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `bar_coverage` | double | 0.85 | ratio | — | include/aiaomr/skeleton/api.hpp:371 | 结构记号小节线贯穿率下限（0..1） |
| `bar_column_merge_deg` | double | 0.1 | deg | — | include/aiaomr/skeleton/api.hpp:372 | 小节线列合并间隙（deg；0.1deg≈2px@20deg） |
| `repeat_gap_deg` | double | 2.0 | deg | — | include/aiaomr/skeleton/api.hpp:373 | 小节线簇合并间距（deg） |
| `boundary_tol_deg` | double | 0.8 | deg | — | include/aiaomr/skeleton/api.hpp:374 | 线簇中心到 box 右缘的容差（deg） |
| `thick_line_deg` | double | 0.35 | deg | — | include/aiaomr/skeleton/api.hpp:375 | 粗线（终止线）厚度下限（deg） |
| `text_digit_accept` | double | 0.75 | score | — | include/aiaomr/skeleton/api.hpp:376 | 印刷小号数字模板分下限（0..1） |
| `beat_type_digit_accept` | double | 0.87 | score | — | include/aiaomr/skeleton/api.hpp:377 | 拍号数字 verify 分下限（BLSME 产品空间库；P0 真候选标定） |
| `stroke_peak_ratio` | double | 0.6 | ratio | — | include/aiaomr/skeleton/api.hpp:378 | 竖笔列投影峰值比例（0..1） |
| `stroke_merge_deg` | double | 0.1 | deg | — | include/aiaomr/skeleton/api.hpp:379 | 相邻竖笔列合并间隙（deg；0.1deg≈2px@20deg） |
| `stroke_min_width_deg` | double | 0.06 | deg | — | include/aiaomr/skeleton/api.hpp:380 | 竖笔宽度带（deg） |
| `stroke_max_width_deg` | double | 0.4 | deg | — | include/aiaomr/skeleton/api.hpp:381 | 记号（marks）：stroke最大宽度（deg） |
| `stroke_pair_gap_deg` | double | 0.9 | deg | — | include/aiaomr/skeleton/api.hpp:382 | 双笔配对最大间距（deg） |
| `stroke_align_tol_deg` | double | 0.3 | deg | — | include/aiaomr/skeleton/api.hpp:383 | 双笔齐平容差（deg） |
| `text_band_up_deg` | double | 3.4 | deg | — | include/aiaomr/skeleton/api.hpp:384 | 谱表上方文字带：上界（deg） |
| `text_band_gap_deg` | double | 0.5 | deg | — | include/aiaomr/skeleton/api.hpp:385 | 文字带下界距谱线顶（deg） |
| `text_glyph_min_height_deg` | double | 0.45 | deg | — | include/aiaomr/skeleton/api.hpp:386 | 文字字形高度带（deg） |
| `text_glyph_max_height_deg` | double | 1.8 | deg | — | include/aiaomr/skeleton/api.hpp:387 | 记号（marks）：text字形最大高度（deg） |
| `text_glyph_min_aspect` | double | 0.1 | ratio | — | include/aiaomr/skeleton/api.hpp:388 | 文字字形宽/高带 |
| `text_glyph_max_aspect` | double | 1.5 | ratio | — | include/aiaomr/skeleton/api.hpp:389 | 记号（marks）：text字形最大长宽比 |
| `text_glyph_min_area_deg2` | double | 0.005 | deg² | — | include/aiaomr/skeleton/api.hpp:390 | 文字字形面积下限（deg^2） |
| `text_token_gap_deg` | double | 0.35 | deg | — | include/aiaomr/skeleton/api.hpp:391 | 文字 token 内字形间隙（deg） |
| `x_times_back_deg` | double | 5.0 | deg | — | include/aiaomr/skeleton/api.hpp:392 | xN 候选区：末格右缘向左（deg） |
| `x_times_forward_deg` | double | 3.0 | deg | — | include/aiaomr/skeleton/api.hpp:393 | xN 候选区：末格右缘向右（deg） |
| `ending_bracket_min_width_deg` | double | 5.0 | deg | — | include/aiaomr/skeleton/api.hpp:394 | ending 括号宽度下限（deg） |
| `ending_bracket_max_height_deg` | double | 1.2 | deg | — | include/aiaomr/skeleton/api.hpp:395 | ending 括号高度上限（deg） |
| `ending_bracket_min_thin_ratio` | int | 4 | ratio | — | include/aiaomr/skeleton/api.hpp:396 | 括号宽/厚比下限 |
| `ending_bracket_min_lift_deg` | double | 1.2 | deg | — | include/aiaomr/skeleton/api.hpp:397 | 括号中心离谱线顶下限（deg） |
| `ending_hook_min_drop_deg` | double | 0.35 | deg | — | include/aiaomr/skeleton/api.hpp:398 | 端点钩向下最短长度（deg） |
| `ending_hook_max_width_deg` | double | 0.25 | deg | — | include/aiaomr/skeleton/api.hpp:399 | 端点钩横向容差（deg） |
| `ending_pass_search_deg` | double | 2.5 | deg | — | include/aiaomr/skeleton/api.hpp:400 | pass 数字搜索窗宽（deg） |
| `navigation_min_glyphs` | int | 3 | count | — | include/aiaomr/skeleton/api.hpp:401 | 导航候选最少字形数 |
| `navigation_min_width_deg` | double | 2.5 | deg | — | include/aiaomr/skeleton/api.hpp:402 | 导航候选最小 token 宽（deg） |
| `printed_anchor_exclude_deg` | double | 2.0 | deg | — | include/aiaomr/skeleton/api.hpp:403 | 与格首锚点重合的排除半径（deg） |

## 8. 印刷号

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `band_min_deg` | double | 0.35 | deg | — | include/aiaomr/skeleton/api.hpp:409 | 号底边到谱线上线的位置带（deg） |
| `band_max_deg` | double | 3.0 | deg | — | include/aiaomr/skeleton/api.hpp:410 | 印刷号：带最大（deg） |
| `search_min_deg` | double | 0.2 | deg | — | include/aiaomr/skeleton/api.hpp:411 | 宽搜带（记录位置带外原因用）（deg） |
| `search_max_deg` | double | 3.6 | deg | — | include/aiaomr/skeleton/api.hpp:412 | 印刷号：搜索最大（deg） |
| `anchor_tol_deg` | double | 0.5 | deg | — | include/aiaomr/skeleton/api.hpp:413 | 号中心到小节线的最大水平距离（deg） |
| `glyph_min_height_deg` | double | 0.6 | deg | — | include/aiaomr/skeleton/api.hpp:414 | 印刷号字高带（deg） |
| `glyph_max_height_deg` | double | 1.0 | deg | — | include/aiaomr/skeleton/api.hpp:415 | 印刷号：字形最大高度（deg） |
| `glyph_search_min_height_deg` | double | 0.35 | deg | — | include/aiaomr/skeleton/api.hpp:416 | 宽搜字号带（deg） |
| `glyph_search_max_height_deg` | double | 2.6 | deg | — | include/aiaomr/skeleton/api.hpp:417 | 印刷号：字形搜索最大高度（deg） |
| `glyph_min_aspect` | double | 0.12 | ratio | — | include/aiaomr/skeleton/api.hpp:418 | 印刷号宽/高带 |
| `glyph_max_aspect` | double | 0.9 | ratio | — | include/aiaomr/skeleton/api.hpp:419 | 印刷号：字形最大长宽比 |
| `glyph_min_area_deg2` | double | 0.008 | deg² | — | include/aiaomr/skeleton/api.hpp:420 | 印刷号面积下限（deg^2） |
| `digit_accept` | double | 0.75 | score | — | include/aiaomr/skeleton/api.hpp:421 | 模板分下限（0..1） |
| `digit_margin` | double | 0.05 | score | — | include/aiaomr/skeleton/api.hpp:422 | 第一名与第二名分差下限（0..1） |
| `first_cell_inset_deg` | double | 0.5 | deg | — | include/aiaomr/skeleton/api.hpp:423 | 首格左界内缩（deg） |
| `sort_key_median_ratio` | double | 4.0 | ratio | — | include/aiaomr/skeleton/api.hpp:431 | key > 已知 key 中位数 × 该倍数 → 丢弃 |
| `sort_key_chain_jump_ratio` | double | 6.0 | ratio | — | include/aiaomr/skeleton/api.hpp:432 | 相邻已知 key 跳变 > 中位跳变 × 该倍数 → warning |

## 9. 计数/小节数

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `band_up_deg` | double | 3.3 | deg | — | include/aiaomr/skeleton/api.hpp:438 | 计数带：谱线上线以上（deg） |
| `band_bottom_deg` | double | 0.05 | deg | — | include/aiaomr/skeleton/api.hpp:439 | 计数带下界（deg） |
| `digit_min_height_deg` | double | 1.4 | deg | — | include/aiaomr/skeleton/api.hpp:440 | 计数字形高度带（deg） |
| `digit_max_height_deg` | double | 3.2 | deg | — | include/aiaomr/skeleton/api.hpp:441 | 计数/小节数：数字最大高度（deg） |
| `digit_min_aspect` | double | 0.35 | ratio | — | include/aiaomr/skeleton/api.hpp:442 | 计数字形宽/高带 |
| `digit_max_aspect` | double | 1.05 | ratio | — | include/aiaomr/skeleton/api.hpp:443 | 计数/小节数：数字最大长宽比 |
| `digit_accept` | double | 0.45 | score | — | include/aiaomr/skeleton/api.hpp:444 | 模板分下限（0..1） |
| `hole_centroid_tol` | double | 0.18 | ratio | — | include/aiaomr/skeleton/api.hpp:445 | 最大内孔纵向重心容差（0..1） |
| `bottom_clear_deg` | double | 0.1 | deg | — | include/aiaomr/skeleton/api.hpp:446 | 字形底边离搜索带底边的最小距离（deg；0.1deg≈2px@20deg） |
| `bar_min_coverage` | double | 0.5 | ratio | — | include/aiaomr/skeleton/api.hpp:447 | 多小节休止粗条：行覆盖率下限（0..1） |
| `bar_min_run_ratio` | double | 0.5 | ratio | — | include/aiaomr/skeleton/api.hpp:448 | 粗条：行内最长连续墨迹/格宽下限（0..1） |
| `bar_min_thickness_deg` | double | 0.2 | deg | — | include/aiaomr/skeleton/api.hpp:449 | 粗条：厚度下限（deg）；须明显厚于谱线光栅 |
| `bar_max_glyph_ratio` | double | 0.02 | ratio | — | include/aiaomr/skeleton/api.hpp:450 | 粗条列跨度内除谱线/粗条外的墨占比上限（音符/符干/beam） |
| `bar_row_pad_deg` | double | 0.1 | deg | — | include/aiaomr/skeleton/api.hpp:451 | 谱线行 ±pad 不计入粗条（deg；0.1deg≈2px@20deg） |

## 10. API 边界/UI 竖线/行几何（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kEdgeIgnorePx` | int | 5 | px | — | src/skeleton/api/header_cut.cpp:24 | 边缘Ignorepx；找上/下两个谱带之间整行无墨的分隔行；返回页面 y，-1 表示没有。 |
| `kMaxInkExtendDeg` | double | 12.0 | deg | — | src/skeleton/api/measure_cell.cpp:276 | 最大墨迹延伸角度；超高音符/符梁可能伸出五线带：最多再上下各扩 12 deg 覆盖该小节 x 区间的暗墨迹。 |
| `kMinStaffSpacingPx` | double | 4.0 | px | — | src/skeleton/api/row_detect.cpp:190 | 最小谱表间距px；staff：5 连（窗口最多 7 条）。 |
| `kUiMaskPageCoverageMin` | double | 0.0002 | ratio | — | src/skeleton/api/ui_barline.cpp:110 | 页面 UI mask 覆盖率下限（判定 mask 可用） |
| `kUiMaskBoundaryMin` | double | 0.2 | — | — | src/skeleton/api/ui_barline.cpp:111 | 边界列附近 UI 像素比例下限 |
| `kUiMaskBoxCoverageMin` | double | 0.01 | ratio | — | src/skeleton/api/ui_barline.cpp:112 | 伪格内 UI 比例下限（几何证据之一） |
| `kUiBarlineMaxWidthDeg` | double | 3.0 | deg | — | src/skeleton/api/ui_barline.cpp:22 | 伪格宽上限（dssxk 伪格 1.8–2.4 deg） |
| `kUiBarlineColoredRatio` | double | 0.5 | ratio | — | src/skeleton/api/ui_barline.cpp:23 | 边界列在 system 纵向范围内的彩色暗像素占比 |
| `kUiBarlineMaxGlyphRatio` | double | 0.01 | ratio | — | src/skeleton/api/ui_barline.cpp:24 | 格内除谱线外的墨占比上限 |
| `kUiBarlineChromaMin` | int | 60 | — | — | src/skeleton/api/ui_barline.cpp:25 | 饱和彩色（只认 UI 竖线，不认黑线抗锯齿边） |
| `kUiBarlineLuminanceMax` | int | 170 | — | — | src/skeleton/api/ui_barline.cpp:26 | 同 to_gray 的“暗彩色→墨”阈值 |
| `kUiBarlineGlyphChromaMax` | int | 40 | — | — | src/skeleton/api/ui_barline.cpp:27 | 判“字形墨”的色度上限（视频叠色 chroma 更高） |
| `kUiBarlineGlyphLuminanceMax` | int | 110 | — | — | src/skeleton/api/ui_barline.cpp:28 | 判“字形墨”的亮度上限（叠色残影约 120–180） |

## 11. 裁片/加线（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kLedgerMaxGapDeg` | double | 6.0 | deg | — | src/skeleton/crop.cpp:128 | 加线最大间隙角度；加线锚定：谱线外的细长水平墨迹（ledger line）是“有谱线外音符”的直接证据。 |
| `kLedgerPadDeg` | double | 1.0 | deg | — | src/skeleton/crop.cpp:129 | 加线外扩角度；加线锚定：谱线外的细长水平墨迹（ledger line）是“有谱线外音符”的直接证据。 |
| `kLedgerMinWidthDeg` | double | 1.15 | deg | — | src/skeleton/crop.cpp:130 | 加线最小宽度角度；加线锚定：谱线外的细长水平墨迹（ledger line）是“有谱线外音符”的直接证据。 |
| `kLedgerMaxWidthDeg` | double | 3.0 | deg | — | src/skeleton/crop.cpp:131 | 加线最大宽度角度；加线锚定：谱线外的细长水平墨迹（ledger line）是“有谱线外音符”的直接证据。 |
| `kLedgerMaxThicknessDeg` | double | 0.2 | deg | — | src/skeleton/crop.cpp:132 | 加线最大厚度角度；加线锚定：谱线外的细长水平墨迹（ledger line）是“有谱线外音符”的直接证据。 |

## 12. 小节签名窗口（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kSignatureWindowDeg` | double | 6.0 | deg | — | src/skeleton/meta/measure_signatures.cpp:23 | 签名窗口角度；逐小节签名字形（调号/谱号/拍号）： - header 的谱号/调号/拍号由 meta.cpp 检测，这里只把它的字形框转成 SignatureGlyph； - 系统内小节线后的换调/换谱号/换拍号在本文件逐格扫描、记录字形框，供 measure_cells… |

## 13. 系统预处理/印刷号（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kLineMinRunFraction` | double | 0.5 | ratio | — | src/skeleton/system/preprocess.cpp:178 | 谱线最小连续段比例；线行判据必须与采样尺度无关：行覆盖率是图像统计量，重采样会改变斜梁横切行的灰度， 同一阈值在 deg17（P 旧缩放）与 deg30（P 归一化后）下含义不同；而“最长水平连续暗段 ≈ 整行”是几何性质——真谱线/弦线水平且连续，斜梁的横切行只有很短一段。 |
| `kUnambiguousBarThicknessDeg` | double | 0.6 | deg | — | src/skeleton/system/printed/count_bar.cpp:185 | 无歧义小节厚度角度；很厚的实心粗条（≥0.6deg，约 12px）自带排他性：音符/符干/beam 不可能形成横跨整格、 实心 12px+ 的黑条，所以这类粗条只看跨度/填充率，不再做字形墨检查（真实多小节休止条 实测 0.65–0.85deg，落在这一档）。 |
| `kBarMinThicknessLineMultiple` | double | 3.0 | ratio | — | src/skeleton/system/printed/count_bar.cpp:85 | 小节最小厚度谱线Multiple；粗条厚度门 P/V 共用：≥3× 实测谱线光栅厚度（deg），并夹在合理区间内—— 下限防 1px 淡线把粗条门降到噪声级，上限防极糊成像把真实多小节休止条整类拒掉。 |
| `kBarMinThicknessFloorDeg` | double | 0.15 | deg | — | src/skeleton/system/printed/count_bar.cpp:86 | 小节最小厚度Floor角度；粗条厚度门 P/V 共用：≥3× 实测谱线光栅厚度（deg），并夹在合理区间内—— 下限防 1px 淡线把粗条门降到噪声级，上限防极糊成像把真实多小节休止条整类拒掉。 |
| `kBarMinThicknessCapDeg` | double | 0.5 | deg | — | src/skeleton/system/printed/count_bar.cpp:87 | 小节最小厚度Cap角度；粗条厚度门 P/V 共用：≥3× 实测谱线光栅厚度（deg），并夹在合理区间内—— 下限防 1px 淡线把粗条门降到噪声级，上限防极糊成像把真实多小节休止条整类拒掉。 |
| `kLongBarMinRatio` | double | 0.45 | ratio | — | src/skeleton/system/printed/count_bar.cpp:94 | 长横条比例下限：最长连续墨迹 / 去除谱号+调号后的格宽（首格 content_left=RowHeader.clef_key_right）；替代 3.5deg 绝对长度（实测真条 run_ratio 0.653–0.958，假候选行最大 0.290，V 首格去头后约 0.497，取 0.45；详见 registry derivation）。 |
| `kTemplateBlurSigma` | double | 0.8 | — | — | src/skeleton/system/printed/glyph.cpp:28 | 旧 tab/glyphs.py::_BLUR_SIGMA |

## 附：非判定常量（豁免）

| 名称 | 值 | 单位 | 来源 | 说明 |
|---|---|---|---|---|
| kMaxCropPx | 6144 | px | src/skeleton/api/measure_cell.cpp:15 | 裁片尺寸上限（保护限制） |
| kRepeatDotRows | {1.5, 2.5} | count | src/skeleton/internal/barline_evidence.cpp:12 | 反复圆点所在行位 {1.5, 2.5}deg（记谱格式） |
| kWidth | 16 | — | src/skeleton/system/common.hpp:73 | 16×24 字形画布宽（表示格式） |
| kHeight | 24 | — | src/skeleton/system/common.hpp:74 | 16×24 字形画布高（表示格式） |
| kFlattenTilePx | 64 | px | src/skeleton/system/preprocess.cpp:30 | 预平铺 tile 尺寸（性能参数） |
| kFlattenMinSpread | 8 | — | src/skeleton/system/preprocess.cpp:31 | 预平铺最小灰度跨度（性能/保护参数） |
| kFlattenTargetPaper | 250 | — | src/skeleton/system/preprocess.cpp:33 | 预平铺目标纸白灰度（性能参数） |
| kFlattenMinPaper | 180 | — | src/skeleton/system/preprocess.cpp:34 | 预平铺纸白灰度下限（性能参数） |
| kCanvasWidth | 16 | — | src/skeleton/system/printed/chain.hpp:34 | 印刷号画布 16×24（表示格式） |
| kCanvasHeight | 24 | — | src/skeleton/system/printed/chain.hpp:35 | 印刷号画布 16×24（表示格式） |
| kCanvasPixels | kCanvasWidth * kCanvasHeight | — | src/skeleton/system/printed/chain.hpp:36 | 字形画布像素数 = 宽×高（表示格式） |
| kPrintedMaxDigits | 4 | — | src/skeleton/system/printed/chain.hpp:40 | 印刷小节号最多 4 位（格式限制） |
| kCountMaxDigits | 2 | — | src/skeleton/system/printed/chain.hpp:41 | 多小节休止计数最多 2 位（格式限制） |
| kMaxBackfilledCount | 99 | count | src/skeleton/system/printed/chain_check.cpp:53 | 印刷号回填数量上限（保护限制） |
| kSamples | 16 | count | src/skeleton/system/printed/count_bar.cpp:27 | 粗条测厚均匀采样数（测量协议，不是判定阈值） |
