# 小节（measure）参数参考

按功能组列出小节层参数：名称、类型、默认值、单位、配置键、来源、说明。`—` 表示不适用或未标注。

## 1. 配置与选项

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `run_audit` | bool | false | — | — | include/aiaomr/measure/api.hpp (MeasureCellsOptions) | MeasureCellsOptions：是否执行 audit（产品路径默认 false） |

## 2. 审计选项

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `min_uncovered_ratio` | double | 0.06 | ratio | — | include/aiaomr/measure/api.hpp:387 | uncovered_ink warning 阈值 |

## 3. 符头

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `line_tol_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:401 | 符头：谱线容差（deg） |
| `space_tol_deg` | double | 0.22 | deg | — | include/aiaomr/measure/api.hpp:402 | 符头：间位容差（deg） |
| `off_staff_tol_deg` | double | 0.55 | deg | — | include/aiaomr/measure/api.hpp:406 | 合法谱线外符头（上方/下方延伸音）：网格已按边缘间距外推，但外推位附近允许更松容差； 只对“谱线外实心墨证据”够强且离谱外线不超过 max_gap 的候选生效（da_shi cell127/128）。 |
| `off_staff_min_evidence` | double | 0.78 | ratio | — | include/aiaomr/measure/api.hpp:407 | 符头：谱线外谱表最小证据 |
| `off_staff_max_gap_deg` | double | 4.0 | deg | — | include/aiaomr/measure/api.hpp:408 | 符头：谱线外谱表最大间隙（deg） |
| `outer_ring_scale` | double | 1.3 | ratio | — | include/aiaomr/measure/api.hpp:409 | 外圈白环检查：椭圆放大倍数 |
| `outer_ring_white_min` | double | 0.55 | ratio | — | include/aiaomr/measure/api.hpp:410 | 外圈（排除谱线行）白像素比例下限 |
| `dedup_dist_ratio` | double | 0.6 | ratio | — | include/aiaomr/measure/api.hpp:411 | 符头：dedupdist比例 |

## 4. 符干

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `group_x_tol_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:416 | 和弦按符头 cx 分组容差；同组共享一根符干 |
| `length_min_deg` | double | 2.0 | deg | — | include/aiaomr/measure/api.hpp:417 | 符干最小长度；core 过滤和最终 band 各检查一次 |
| `x_right_min_ratio` | double | 0.2 | ratio | — | include/aiaomr/measure/api.hpp:418 | 搜索窗内缘 = 组左 + ratio×组宽（向上/向下共用） |
| `x_right_max_deg` | double | 0.9 | deg | — | include/aiaomr/measure/api.hpp:419 | 搜索窗向左右两侧外扩上限（历史名，左右都用） |
| `width_max_deg` | double | 0.45 | deg | — | include/aiaomr/measure/api.hpp:420 | 符干带最大宽度；超过视为横梁/宽块 |
| `ink_coverage_min` | double | 0.9 | ratio | — | include/aiaomr/measure/api.hpp:421 | 符干沿途暗行覆盖率下限：几乎全墨、不能留空白 |
| `drift_max_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:422 | 各列相对 core（最长）列自由端 y 差；不是 x 漂移 |
| `attach_gap_deg` | double | 0.45 | deg | — | include/aiaomr/measure/api.hpp:423 | 带中心到符头椭圆顶点的最大 x 距离 |
| `gap_deg` | double | 0.15 | deg | — | include/aiaomr/measure/api.hpp:425 | 符干断口容差（deg，相对 staff spacing）：列追踪超过即停止，唯一判定点。 |

## 5. 横梁

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `scan_max_deg` | double | 2.2 | deg | — | include/aiaomr/measure/api.hpp:431 | 从 stem 自由端向符头方向的最大扫描距离 |
| `lead_in_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:432 | 预测 y 到首个暗 run 的允许偏移 |
| `min_width_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:433 | 第一层梁最小宽度（逐 stem 首层计数）；非 build_band 宽度门 |
| `slope_tol` | double | 0.25 | ratio | — | include/aiaomr/measure/api.hpp:434 | 上下边斜率差上限；≥4 个梁厚样本时 adaptive 按梁厚放大 |
| `thickness_min_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:437 | thickness_min/max_deg 是初始厚度门；≥4 个梁厚样本时 adaptive 会覆盖： min 可降到 0.5×量得厚度，max 可升到 1.1×量得厚度。 |
| `thickness_max_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:440 | 视频里 16 分的双梁会糊成一条厚梁（实测 yuai deg21 时 15px≈0.71deg）， 上限留到 0.80 才认得出；粗条/黑块没有两端符干，靠成对判据挡住。 |
| `on_staff_line_tol_deg` | double | 0.1 | deg | — | include/aiaomr/measure/api.hpp:466 | 贴谱线判定：run 中心到任一谱线 y 的距离上限（实测谱线行厚中位 0.05deg、p95 0.118deg，0.10deg≈2× 中位线厚） |
| `on_staff_line_thin_ratio` | double | 1.0 | ratio | — | include/aiaomr/measure/api.hpp:470 | 贴谱线细 run 丢弃：垂直厚度 < 本比例 × thickness_min_deg 的贴线 run 不入层（实测 on-line accepted 无 <1.0×；0.5–1.0× 带是 1–14px 跨线短竖片） |
| `thickness_min_ratio` | double | 1.5 | ratio | — | include/aiaomr/measure/api.hpp:441 | 梁厚/符干宽下限；只卡“梁比符干还薄” |
| `max_stack_gap_deg` | double | 0.6 | deg | — | include/aiaomr/measure/api.hpp:442 | 同一 stem 柱上相邻梁层之间允许的最大间隙 |
| `max_layers` | int | 3 | count | — | include/aiaomr/measure/api.hpp:443 | 最多梁层数；pair 扫描与层计数/灰度补层共用 |
| `attach_tol_deg` | double | 0.15 | deg | — | include/aiaomr/measure/api.hpp:445 | 非源 stem 的 x 认领容差；源 stem 用 max(attach_tol_deg, orphan_tol_deg) 且跳过 y 门。 |
| `attach_band_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:446 | 非源 stem 自由端到梁中心线的 y 容差 |
| `orphan_tol_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:449 | 源 stem x 容差下限 + 无主 band 的源 stem 救援容差；0.25deg≈4.25px@deg17， 对应梁墨从符干右侧起画、x0 右移约 3–4px（pair.cpp assign_stems）。 |
| `max_pair_gap_deg` | double | 15.0 | deg | — | include/aiaomr/measure/api.hpp:451 | 初始最大成对间距；≥2 个间距样本时 adaptive 按 max(option, 1.5×中位间距) 放大。 |
| `min_pair_gap_deg` | double | 0.06 | deg | — | include/aiaomr/measure/api.hpp:453 | 成对符干最小间距（deg）：<1px 视作同一列抗锯齿；按 deg 归一化后 P/V 同一含义。 |
| `stem_width_min_deg` | double | 0.08 | deg | — | include/aiaomr/measure/api.hpp:456 | stem 框宽/deg 统一夹在该区间：pair 用两端框宽，adaptive/merge 用全格框宽中位； stem_px>=1 自带 1px AA 下限，默认 [0.08,0.15]。 |
| `stem_width_max_deg` | double | 0.15 | deg | — | include/aiaomr/measure/api.hpp:457 | 横梁：符干宽度最大（deg） |
| `max_column_gap_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:458 | pair 分列与 merge 的最大列间隙 |
| `min_layer_width_deg` | double | 0.15 | deg | — | include/aiaomr/measure/api.hpp:461 | build_band 默认最小宽度、后续层（layer>0）下限；≥2 个间距样本时 adaptive 可缩到 0.5×中位间距（至少 2px）。 |
| `thickness_layer_tolerance` | double | 0.2 | ratio | — | include/aiaomr/measure/api.hpp:462 | 层归属：偏离该 stem 中位厚度的比例上限 |
| `min_ink_coverage` | double | 0.8 | ratio | — | include/aiaomr/measure/api.hpp:465 | 唯一 coverage 门：polygon 整体墨迹覆盖率下限（逐列两门在 10 个 dev 单元 3583 band 中 无边际贡献，已删）。 |

## 6. 符尾

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `max_len_deg` | double | 4.0 | deg | — | include/aiaomr/measure/api.hpp:475 | ROI：从 stem 自由端向符头方向的最大纵向长度 |
| `max_width_deg` | double | 1.5 | deg | — | include/aiaomr/measure/api.hpp:476 | ROI：从 stem 右侧向外的最大横向宽度 |
| `min_root_area_deg2` | double | 0.015 | deg² | — | include/aiaomr/measure/api.hpp:477 | 根部连通块面积下限（0.015×17²≈4.3px²） |
| `min_ink_area_deg2` | double | 0.042 | deg² | — | include/aiaomr/measure/api.hpp:478 | 拆钩总墨量 / bay 计数入口面积下限 |
| `min_group_area_deg2` | double | 0.028 | deg² | — | include/aiaomr/measure/api.hpp:479 | 清理谱线后总墨量 / 拆钩后每组墨量下限 |
| `min_box_deg` | double | 0.24 | deg | — | include/aiaomr/measure/api.hpp:480 | ROI/根块/bay 最小边长（0.24×17≈4.1px） |
| `min_glyph_width_deg` | double | 0.55 | deg | — | include/aiaomr/measure/api.hpp:481 | 符尾清理后 bbox 最小宽 |
| `min_glyph_height_deg` | double | 0.9 | deg | — | include/aiaomr/measure/api.hpp:482 | 符尾清理后 bbox 最小高 |
| `bay_thickness_min_deg` | double | 0.18 | deg | — | include/aiaomr/measure/api.hpp:483 | 钩间白区厚度下限 |
| `bay_thickness_max_deg` | double | 0.6 | deg | — | include/aiaomr/measure/api.hpp:484 | 钩间白区厚度上限 |
| `bay_mask_max_thickness_deg` | double | 0.18 | deg | — | include/aiaomr/measure/api.hpp:485 | bay 屏障中可穿越细横线厚度上限 |
| `min_barrier_thickness_deg` | double | 0.06 | deg | — | include/aiaomr/measure/api.hpp:486 | bay 围栏厚度下限 |
| `bay_min_area_deg2` | double | 0.04 | deg² | — | include/aiaomr/measure/api.hpp:487 | bay 面积下限 |
| `bay_max_area_fraction` | double | 0.55 | ratio | — | include/aiaomr/measure/api.hpp:488 | bay 面积 / bbox 上限 |
| `bay_min_contact_ratio` | double | 0.1 | ratio | — | include/aiaomr/measure/api.hpp:489 | 接触像素 / 周长下限 |
| `bay_min_barrier_count` | int | 3 | count | — | include/aiaomr/measure/api.hpp:490 | 围栏厚度均值的接触点数量下限 |

## 7. 滑音

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `min_angle_deg` | double | 10.0 | deg | — | include/aiaomr/measure/api.hpp:497 | 斜线与水平线的夹角下限（staff/TAB 统一 10°–75°） |
| `max_angle_deg` | double | 75.0 | deg | — | include/aiaomr/measure/api.hpp:498 | 夹角上限（更陡的是符干/小节线） |
| `min_length_deg` | double | 0.45 | deg | — | include/aiaomr/measure/api.hpp:499 | 斜线最小跨度 |
| `pair_min_length_deg` | double | 1.5 | deg | — | include/aiaomr/measure/api.hpp:502 | 符头对之间的 slide 线最小跨度：实测真 pair（v4/tenshi）1.9–2.8deg；弧端/♯ 残片 这类假 pair 候选 ≤1.3deg。 |
| `min_fill` | double | 0.04 | ratio | — | include/aiaomr/measure/api.hpp:503 | 外接框填充率下限（排除点状噪声） |
| `max_fill` | double | 0.38 | ratio | — | include/aiaomr/measure/api.hpp:504 | 填充率上限（实心字形/圆点） |
| `max_thickness_deg` | double | 0.35 | deg | — | include/aiaomr/measure/api.hpp:505 | 面积/跨度得到的平均厚度上限 |
| `max_residual_deg` | double | 0.12 | deg | — | include/aiaomr/measure/api.hpp:506 | 连通域到拟合直线的最大垂距（排除弯弧） |
| `merge_gap_deg` | double | 0.7 | deg | — | include/aiaomr/measure/api.hpp:507 | 被谱线切断的同一直线段合并间隙 |
| `merge_angle_tol_deg` | double | 8.0 | deg | — | include/aiaomr/measure/api.hpp:508 | 合并时的方向一致性容差 |
| `head_gap_x_deg` | double | 3.0 | deg | — | include/aiaomr/measure/api.hpp:509 | 端点 x 距符头框的水平上限 |
| `head_gap_y_deg` | double | 2.0 | deg | — | include/aiaomr/measure/api.hpp:510 | 端点 y 距符头框的垂直上限 |
| `head_overlap_max` | double | 0.35 | ratio | — | include/aiaomr/measure/api.hpp:511 | 斜线框与符头框重叠上限（超过=符头笔画） |

## 8. 连音弧

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `head_x_tol_deg` | double | 0.9 | deg | — | include/aiaomr/measure/api.hpp:519 | 端点 x 距符头中心的上限 |
| `head_y_tol_deg` | double | 6.0 | deg | — | include/aiaomr/measure/api.hpp:522 | 端点 y 距符头中心的上限：GP8 的 slur/legato 长弧常画在符干/横梁上方，端点可高出 符头中心 5–6deg（v4 bar25 实测 ~5.7deg）；x 仍贴同一符头列（head_x/edge_tol）约束。 |
| `min_span_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:523 | 两符头/弧的最小水平跨度 |
| `max_span_deg` | double | 40.0 | deg | — | include/aiaomr/measure/api.hpp:527 | 最大水平跨度：整小节/半小节长 slur 与 GP8 legato 长弧可横跨 4–8 个符头； v4 stress 实测 legato 弧跨度 13.8deg、整小节 slur 约 28deg，故上限放到 40deg （> 小节宽度上限，仍由端点贴符头/厚度/bow/平滑性门约束，不靠跨度截断长弧）。 |
| `max_height_deg` | double | 6.0 | deg | — | include/aiaomr/measure/api.hpp:531 | 弧外接框高上限：GP8 长 legato 弧/整小节 slur 明显高于短连音弧；v4 stress 实测 legato 弧高约 4.4deg、整小节 slur 约 5–6deg，放到 6.0deg（仍远小于谱表/符干高， 由 bow/厚度/轨迹平滑/端点贴符头约束，不靠高度截断长弧）。 |
| `min_thickness_deg` | double | 0.08 | deg | — | include/aiaomr/measure/api.hpp:532 | 弧厚度下限（逐列墨迹数的中位） |
| `max_thickness_deg` | double | 0.3 | deg | — | include/aiaomr/measure/api.hpp:533 | 弧厚度上限（V 视频帧模糊加粗；P 扫描约 0.1–0.15deg） |
| `fill_max` | double | 0.45 | ratio | — | include/aiaomr/measure/api.hpp:534 | 外接框填充率上限（细弧 vs 实心字形） |
| `edge_tol_deg` | double | 1.0 | deg | — | include/aiaomr/measure/api.hpp:535 | 端点 x 距符头框边缘的上限（V 视频弧端常被截短） |
| `min_bow_deg` | double | 0.06 | deg | — | include/aiaomr/measure/api.hpp:536 | 弧顶偏离两端连线的下限（排除直线/谱线） |
| `max_point_step_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:540 | 轨迹平滑性：逐列墨迹均值 y 的相邻跳变上限。 |

## 9. 临时记号

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `width_min_deg` | double | 0.3 | deg | — | include/aiaomr/measure/api.hpp:546 | 临时记号：宽度最小（deg） |
| `width_max_deg` | double | 1.6 | deg | — | include/aiaomr/measure/api.hpp:547 | 临时记号：宽度最大（deg） |
| `height_min_deg` | double | 1.45 | deg | — | include/aiaomr/measure/api.hpp:548 | 临时记号：高度最小（deg） |
| `height_max_deg` | double | 3.2 | deg | — | include/aiaomr/measure/api.hpp:549 | 临时记号：高度最大（deg） |
| `area_min_deg2` | double | 0.03 | deg² | — | include/aiaomr/measure/api.hpp:550 | 临时记号：面积最小（deg²） |
| `aspect_min` | double | 0.15 | ratio | — | include/aiaomr/measure/api.hpp:551 | 临时记号：长宽比最小 |
| `aspect_max` | double | 0.9 | ratio | — | include/aiaomr/measure/api.hpp:552 | 临时记号：长宽比最大 |
| `coverage_min` | double | 0.82 | ratio | — | include/aiaomr/measure/api.hpp:553 | 临时记号：覆盖率最小 |
| `precision_min` | double | 0.78 | score | — | include/aiaomr/measure/api.hpp:554 | 临时记号：精度最小 |
| `score_min` | double | 0.86 | score | — | include/aiaomr/measure/api.hpp:555 | 临时记号：分数最小 |
| `margin_min` | double | 0.02 | score | — | include/aiaomr/measure/api.hpp:556 | 第一名与第二名模板分之差下限 |
| `notehead_dy_max_deg` | double | 0.45 | deg | — | include/aiaomr/measure/api.hpp:557 | 临时记号：符头纵向偏移最大（deg） |
| `flat_dy_max_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:558 | ♭ 字形碗心定位误差比 ♯/♮ 大 |
| `notehead_dx_max_deg` | double | 2.5 | deg | — | include/aiaomr/measure/api.hpp:559 | 临时记号右缘到符头中心的最大距离 |
| `notehead_overlap_max` | double | 0.4 | ratio | — | include/aiaomr/measure/api.hpp:560 | 与符头框重叠比例超过则不候选 |
| `flat_bottom_offset_deg` | double | 0.35 | deg | — | include/aiaomr/measure/api.hpp:561 | ♭ 碗心≈音高：bbox 底边向上该值得到锚点 y |

## 10. 附点

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `width_min_deg` | double | 0.12 | deg | — | include/aiaomr/measure/api.hpp:567 | 附点：宽度最小（deg） |
| `width_max_deg` | double | 0.62 | deg | — | include/aiaomr/measure/api.hpp:568 | 附点：宽度最大（deg） |
| `height_min_deg` | double | 0.12 | deg | — | include/aiaomr/measure/api.hpp:569 | 附点：高度最小（deg） |
| `height_max_deg` | double | 0.62 | deg | — | include/aiaomr/measure/api.hpp:570 | 附点：高度最大（deg） |
| `area_min_deg2` | double | 0.01 | deg² | — | include/aiaomr/measure/api.hpp:571 | 附点：面积最小（deg²） |
| `area_max_deg2` | double | 0.3 | deg² | — | include/aiaomr/measure/api.hpp:572 | 附点：面积最大（deg²） |
| `aspect_min` | double | 0.55 | ratio | — | include/aiaomr/measure/api.hpp:573 | 附点：长宽比最小 |
| `aspect_max` | double | 1.8 | ratio | — | include/aiaomr/measure/api.hpp:574 | 附点：长宽比最大 |
| `notehead_dx_min_deg` | double | 0.75 | deg | — | include/aiaomr/measure/api.hpp:575 | 附点中心相对符头中心的最小水平距离 |
| `notehead_dx_max_deg` | double | 2.5 | deg | — | include/aiaomr/measure/api.hpp:576 | 临时记号右缘到符头中心的最大距离 |
| `notehead_dy_max_deg` | double | 0.4 | deg | — | include/aiaomr/measure/api.hpp:577 | 附点：符头纵向偏移最大（deg） |
| `line_dot_offset_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:578 | 线上音符：附点在线上方的空间中心 |
| `max_dots_per_note` | int | 2 | count | — | include/aiaomr/measure/api.hpp:579 | 附点：最大附点数每音符 |

## 11. 休止全局

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `band_pad_deg` | double | 0.5 | deg | measure.rests.band_pad_deg | include/aiaomr/measure/api.hpp:602 | 谱表带上下余量 |
| `merge_overlap` | double | 0.35 | ratio | measure.rests.merge_overlap | include/aiaomr/measure/api.hpp:603 | 碎片合并：x 重叠比例下限 |
| `merge_gap_deg` | double | 0.6 | deg | measure.rests.merge_gap_deg | include/aiaomr/measure/api.hpp:604 | 碎片合并：纵向间隙上限 |
| `min_area_deg2` | double | 0.02 | deg² | measure.rests.min_area_deg2 | include/aiaomr/measure/api.hpp:605 | 全局噪声底；每类 area 见 types |
| `min_width_deg` | double | 0.35 | deg | measure.rests.min_width_deg | include/aiaomr/measure/api.hpp:606 | 休止全局：最小宽度（deg） |
| `max_width_deg` | double | 1.7 | deg | measure.rests.max_width_deg | include/aiaomr/measure/api.hpp:607 | 休止全局：最大宽度（deg） |
| `min_height_deg` | double | 0.18 | deg | measure.rests.min_height_deg | include/aiaomr/measure/api.hpp:608 | 休止全局：最小高度（deg） |
| `max_height_deg` | double | 3.6 | deg | measure.rests.max_height_deg | include/aiaomr/measure/api.hpp:609 | 休止全局：最大高度（deg） |
| `tab_pad_deg` | double | 0.55 | deg | measure.rests.tab_pad_deg | include/aiaomr/measure/api.hpp:610 | 下方 TAB 数字窗口外扩 |

## 12. TAB 数字

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `band_pad_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:632 | tab_lines 带上下各放宽（弦距） |
| `block_width_min_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:634 | M3 统一比例带（P/V 共用）：宽/高都是 TAB 弦距的倍数；P/V 差异只留成像域处理。 |
| `block_width_max_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:635 | 数字块宽带上限（弦距） |
| `block_height_min_deg` | double | 0.68 | deg | — | include/aiaomr/measure/api.hpp:636 | 数字块高带下限（弦距） |
| `block_height_max_deg` | double | 1.0 | deg | — | include/aiaomr/measure/api.hpp:637 | 数字块高带上限（弦距） |
| `block_min_area_deg2` | double | 0.03 | deg² | — | include/aiaomr/measure/api.hpp:638 | 数字块面积下限（弦距^2） |
| `glyph_gap_deg` | double | 0.35 | deg | — | include/aiaomr/measure/api.hpp:639 | 同块多字形合并的最大间隙（弦距） |
| `string_center_max_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:640 | 块中心离最近弦线超过该值不判弦号（弦距） |
| `slide_height_ratio` | double | 0.82 | ratio | — | include/aiaomr/measure/api.hpp:641 | 滑弦斜线剔除：高 < 同弦中位高 x 该比例 |
| `slide_width_ratio` | double | 0.9 | ratio | — | include/aiaomr/measure/api.hpp:642 | 滑弦斜线剔除：宽 < 同弦中位宽 x 该比例 |

## 13. TAB 滑音

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `min_angle_deg` | double | 10.0 | deg | — | include/aiaomr/measure/api.hpp:648 | 斜线角度下限（更小是弦线；staff/TAB 统一 10°–75°） |
| `max_angle_deg` | double | 75.0 | deg | — | include/aiaomr/measure/api.hpp:649 | 斜线角度上限（更大是小节线/符干） |
| `min_length_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:650 | 最短斜线长度；Hough 也用它做 minLineLength |
| `max_link_gap_deg` | double | 1.2 | deg | — | include/aiaomr/measure/api.hpp:651 | 斜线到数字块的最大水平间隙 |
| `max_center_dy_deg` | double | 1.5 | deg | — | include/aiaomr/measure/api.hpp:652 | 斜线中心与数字块中心的最大纵向偏差 |
| `self_overlap` | double | 0.5 | ratio | — | include/aiaomr/measure/api.hpp:653 | 线段外接框与数字块重叠比例超过即视为数字笔画 |
| `hough_gap_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:654 | Hough 断线间隙（也是 Hough 投票阈值系数） |

## 14. 字形分类

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `accept_min` | double | 0.75 | score | — | include/aiaomr/measure/api.hpp:660 | 模板分下限（0..1） |
| `margin_min` | double | 0.02 | score | — | include/aiaomr/measure/api.hpp:661 | 第一名与第二名分差下限（0..1；沿用旧 v0 口径 0.02） |

## 15. 列装配

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `chord_gap_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:667 | 相邻数字块中心 x 差 <= 该值（弦距）视为同一列/和弦 |

## 16. 符头（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kHalfHoleRatioMin` | double | 0.25 | ratio | — | src/measure/staff/head/internal.hpp:22 | 空心头洞面积/椭圆面积区间下限（half，沿用 0.25）。 |
| `kHalfHoleRatioMax` | double | 0.72 | ratio | — | src/measure/staff/head/internal.hpp:23 | 空心头洞面积/椭圆面积区间上限（half；BLSME frame 实测 half 原型 .41–.67、真实页 .32–.41；旧 .62 随旧合成 frame 删除，.72 留 margin）。 |
| `kWholeHoleRatioMin` | double | 0.2 | ratio | — | src/measure/staff/head/internal.hpp:24 | 空心头洞面积/椭圆面积区间下限（whole，沿用 0.20）。 |
| `kWholeHoleRatioMax` | double | 0.6 | ratio | — | src/measure/staff/head/internal.hpp:25 | 空心头洞面积/椭圆面积区间上限（whole；BLSME frame 实测 whole 原型 .41–.55、真实页 .38；旧 .48 删除，.60 留 margin）。 |
| `kHollowCoverageMin` | double | 0.7 | ratio | — | src/measure/staff/head/internal.hpp:28 | 空心头填洞覆盖率硬门；BLSME frame 实测真实页 half .72–.87，旧 .80 会漏 .72–.79，B1 放到 .70。 |
| `kSolidNccMin` | double | 0.72 | score | — | src/measure/staff/head/internal.hpp:32 | 实心家族 NCC 门（复核 prototype_score）；B1 沿用旧门 .72（legacy，待 dev/C3 measured 重标）。 |
| `kHollowNccMin` | double | 0.55 | score | — | src/measure/staff/head/internal.hpp:33 | 空心家族 NCC 门（复核 prototype_score）；B1 沿用旧门 .55（legacy，待 dev/C3 measured 重标）。 |
| `kProposalSolidNccMin` | double | 0.53 | score | — | src/measure/staff/head/internal.hpp:38 | 实心 proposal 初筛 NCC 下限；= 内部墨扩展入口 kSolidCheckNccMin .58 − .05，留跨 verifier 余量（只负责召回）。 |
| `kProposalHalfNccMin` | double | 0.5 | score | — | src/measure/staff/head/internal.hpp:39 | 二分 proposal 初筛 NCC 下限；= 家族门 kHollowNccMin .55 − .05，留跨 verifier 余量。 |
| `kProposalWholeNccMin` | double | 0.35 | score | — | src/measure/staff/head/internal.hpp:40 | 全音符 proposal 初筛 NCC 下限；= 几何入口 kHollowGeometryCheckNccMin .40 − .05，留跨 verifier 余量。 |
| `kProposalSolidNccMin` | double | 0.53 | score | — | src/measure/staff/head/internal.hpp:38 | 实心 proposal 初筛 NCC 下限；= 内部墨扩展入口 kSolidCheckNccMin .58 − .05，留跨 verifier 余量（只负责召回）。 |
| `kProposalHalfNccMin` | double | 0.5 | score | — | src/measure/staff/head/internal.hpp:39 | 二分 proposal 初筛 NCC 下限；= 家族门 kHollowNccMin .55 − .05，留跨 verifier 余量。 |
| `kProposalWholeNccMin` | double | 0.35 | score | — | src/measure/staff/head/internal.hpp:40 | 全音符 proposal 初筛 NCC 下限；= 几何入口 kHollowGeometryCheckNccMin .40 − .05，留跨 verifier 余量。 |
| `kProposalSolidNccMin` | double | 0.53 | score | — | src/measure/staff/head/internal.hpp:38 | 实心 proposal 初筛 NCC 下限；= 内部墨扩展入口 kSolidCheckNccMin .58 − .05，留跨 verifier 余量（只负责召回）。 |
| `kProposalHalfNccMin` | double | 0.5 | score | — | src/measure/staff/head/internal.hpp:39 | 二分 proposal 初筛 NCC 下限；= 家族门 kHollowNccMin .55 − .05，留跨 verifier 余量。 |
| `kProposalWholeNccMin` | double | 0.35 | score | — | src/measure/staff/head/internal.hpp:40 | 全音符 proposal 初筛 NCC 下限；= 几何入口 kHollowGeometryCheckNccMin .40 − .05，留跨 verifier 余量。 |
| `kProposalSolidNccMin` | double | 0.53 | score | — | src/measure/staff/head/internal.hpp:38 | 实心 proposal 初筛 NCC 下限；= 内部墨扩展入口 kSolidCheckNccMin .58 − .05，留跨 verifier 余量（只负责召回）。 |
| `kProposalHalfNccMin` | double | 0.5 | score | — | src/measure/staff/head/internal.hpp:39 | 二分 proposal 初筛 NCC 下限；= 家族门 kHollowNccMin .55 − .05，留跨 verifier 余量。 |
| `kProposalWholeNccMin` | double | 0.35 | score | — | src/measure/staff/head/internal.hpp:40 | 全音符 proposal 初筛 NCC 下限；= 几何入口 kHollowGeometryCheckNccMin .40 − .05，留跨 verifier 余量。 |
| `kProposalSolidNccMin` | double | 0.53 | score | — | src/measure/staff/head/internal.hpp:38 | 实心 proposal 初筛 NCC 下限；= 内部墨扩展入口 kSolidCheckNccMin .58 − .05，留跨 verifier 余量（只负责召回）。 |
| `kProposalHalfNccMin` | double | 0.5 | score | — | src/measure/staff/head/internal.hpp:39 | 二分 proposal 初筛 NCC 下限；= 家族门 kHollowNccMin .55 − .05，留跨 verifier 余量。 |
| `kProposalWholeNccMin` | double | 0.35 | score | — | src/measure/staff/head/internal.hpp:40 | 全音符 proposal 初筛 NCC 下限；= 几何入口 kHollowGeometryCheckNccMin .40 − .05，留跨 verifier 余量。 |
| `kHollowCoverageCheckMin` | double | 0.68 | ratio | — | src/measure/staff/head/internal.hpp:43 | hollow_coverage_narrow 窄带检查下限；硬门 .70 下的 [.68,.70) 窄带并要求主洞形状干净（BLSME frame 调整，旧 .78 删除）。 |
| `kHollowShapeAspectMax` | double | 2.2 | ratio | — | src/measure/staff/head/internal.hpp:44 | hollow_coverage_narrow 窄带检查的主洞形状长宽比上限（2.2；梁隙/旗湾形状不满足）。 |
| `kHollowShapeCircularityMin` | double | 0.65 | ratio | — | src/measure/staff/head/internal.hpp:45 | hollow_coverage_narrow 窄带检查的主洞圆度下限（0.65）；要求主洞是干净的椭圆环。 |
| `kHollowMaxHoleAspect` | double | 3.0 | ratio | — | src/measure/staff/head/internal.hpp:47 | 空心最大洞长宽比；梁间/梁端白隙的主洞是细长条/碎边（aspect 3–5、circularity 0.3–0.45）。 |
| `kHollowMinHoleCircularity` | double | 0.55 | ratio | — | src/measure/staff/head/internal.hpp:48 | 空心最小洞圆度；梁间/梁端白隙的主洞是细长条/碎边（aspect 3–5、circularity 0.3–0.45）。 |
| `kWzLineWeight` | double | 0.25 | ratio | — | src/measure/staff/head/internal.hpp:51 | 加权 ZNCC 的谱线行降权：WZNCC 只在 accepted 后供 placement/证据与诊断，不再作为实心/空心放行门（B6-2 净删）。 |
| `kSolidCheckNccMin` | double | 0.58 | score | — | src/measure/staff/head/internal.hpp:54 | 实心内部墨检查（head.check.solid_interior）入口：prototype_score≥0.58 且 frame 椭圆内部实心墨≥0.85；离谱线弱匹配（分数更低）只按主族门判定。 |
| `kSolidInteriorInkMin` | double | 0.85 | ratio | — | src/measure/staff/head/internal.hpp:55 | 实心内部墨检查（head.check.solid_interior）的 frame 椭圆内部实心墨占比下限（≥0.85，且 prototype_score≥0.58）。 |
| `kHollowGeometryCheckNccMin` | double | 0.4 | score | — | src/measure/staff/head/internal.hpp:57 | 空心几何检查入口：prototype_score≥0.40 的空心候选进入 whole_note_geometry 检查。 |
| `kHollowCheckMinMeasuredAspect` | double | 1.2 | ratio | — | src/measure/staff/head/internal.hpp:58 | whole_note_geometry 的实测宽高比下限（1.2；入口 prototype_score≥0.40）。 |
| `kHollowCheckMaxMeasuredAspect` | double | 2.6 | ratio | — | src/measure/staff/head/internal.hpp:59 | whole_note_geometry 的实测宽高比上限（2.6；入口 prototype_score≥0.40）。 |
| `kSolidCheckRingWhiteMin` | double | 0.3 | ratio | — | src/measure/staff/head/internal.hpp:61 | 实心Check环白下限；进入内部墨检查的候选外圈白环会被附着墨迹占一部分，用更松下限；WZNCC 已负责结构判断。 |
| `kSolidCheckRingHorizontalWhiteMin` | double | 0.7 | ratio | — | src/measure/staff/head/internal.hpp:65 | 实心Check环Horizontal白下限；进入内部墨检查的候选还必须满足“横向两侧是白纸”：横梁是横向实心带，梁端/梁体的左右两侧都被墨占满 （yuai M44 的厚梁端头：左 0.67/右 0.52），而真符头两侧是白纸（实测 0.76-1.00）。 |
| `kWholeNoteGeometryMinCoverage` | double | 0.82 | ratio | — | src/measure/staff/head/internal.hpp:69 | 全Note几何最小覆盖率；视频全音符环：带连音弧/低清时 raw NCC 可落到 0.52–0.55，WZNCC 也低，但几何仍是 干净的大椭圆环。 |
| `kWholeNoteGeometryMinHoleRatio` | double | 0.18 | ratio | — | src/measure/staff/head/internal.hpp:70 | 全Note几何最小洞比例；视频全音符环：带连音弧/低清时 raw NCC 可落到 0.52–0.55，WZNCC 也低，但几何仍是 干净的大椭圆环。 |
| `kWholeNoteGeometryMinCircularity` | double | 0.65 | ratio | — | src/measure/staff/head/internal.hpp:71 | 全Note几何最小圆度；视频全音符环：带连音弧/低清时 raw NCC 可落到 0.52–0.55，WZNCC 也低，但几何仍是 干净的大椭圆环。 |
| `kWholeNoteGeometryMaxCentroidFraction` | double | 0.1 | ratio | — | src/measure/staff/head/internal.hpp:73 | 全Note几何最大Centroid比例；相对头宽的偏移上限；不再叠加固定 px 下限（窄符头也按比例判）。 |

## 17. 休止（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kLineSnap` | double | 0.3 | deg | — | src/measure/staff/rest/rest_candidates.cpp:188 | 休止：谱线Snap（deg） |
| `kLineResidueMaxHeightDeg` | double | 0.05 | deg | — | src/measure/staff/rest/rest_candidates.cpp:26 | 谱线Residue最大高度角度；deg（kletka）。 |
| `kTemplateOverlapBlockMin` | double | 0.25 | ratio | — | src/measure/staff/rest/rest_decision.hpp:144 | 模板重叠块下限；---- 模板候选合并 guard：同位置同类型替换、重叠阻断、16/32 钩组压制 ---- |
| `kSamePlaceCenterFraction` | double | 0.5 | ratio | — | src/measure/staff/rest/rest_decision.hpp:145 | SamePlace中心比例；---- 模板候选合并 guard：同位置同类型替换、重叠阻断、16/32 钩组压制 ---- |
| `kContentBoxMinWidthFraction` | double | 0.2 | ratio | — | src/measure/staff/rest/rest_decision.hpp:194 | 内容Box最小宽度比例；---- 整小节休止：全休止、居中、独一、无 TAB 内容；缺内容框回退裁片中心并记诊断证据 ---- |
| `kFullBarCenterToleranceFraction` | double | 0.1 | ratio | — | src/measure/staff/rest/rest_decision.hpp:195 | Full小节中心Tolerance比例；---- 整小节休止：全休止、居中、独一、无 TAB 内容；缺内容框回退裁片中心并记诊断证据 ---- |
| `kMultiRestBarWidthFraction` | double | 0.5 | ratio | — | src/measure/staff/rest/rest_decision.hpp:46 | Multi休止小节宽度比例；---- 结构法候选（全/二休止）小矩形 guard；失败给首个未过 guard 的 evidence（kind/label） ---- |
| `kMultiRestBarMaxHeightDeg` | double | 2.5 | deg | — | src/measure/staff/rest/rest_decision.hpp:47 | Multi休止小节最大高度角度；---- 结构法候选（全/二休止）小矩形 guard；失败给首个未过 guard 的 evidence（kind/label） ---- |
| `kDotNoiseMaxDeg` | double | 0.25 | deg | — | src/measure/staff/rest/rest_decision.hpp:48 | 附点噪声最大角度；---- 结构法候选（全/二休止）小矩形 guard；失败给首个未过 guard 的 evidence（kind/label） ---- |
| `kRectMinWidthDeg` | double | 0.8 | deg | — | src/measure/staff/rest/rest_decision.hpp:53 | Rect最小宽度角度；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRectMaxWidthDeg` | double | 1.6 | deg | — | src/measure/staff/rest/rest_decision.hpp:54 | Rect最大宽度角度；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRectMinHeightDeg` | double | 0.18 | deg | — | src/measure/staff/rest/rest_decision.hpp:55 | Rect最小高度角度；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRectMaxHeightDeg` | double | 0.6 | deg | — | src/measure/staff/rest/rest_decision.hpp:56 | Rect最大高度角度；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRectMinFillRatio` | double | 0.82 | ratio | — | src/measure/staff/rest/rest_decision.hpp:57 | Rect最小填充率比例；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRectMinAspectRatio` | double | 1.8 | ratio | — | src/measure/staff/rest/rest_decision.hpp:58 | Rect最小长宽比比例；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRectMaxAspectRatio` | double | 8.0 | ratio | — | src/measure/staff/rest/rest_decision.hpp:59 | Rect最大长宽比比例；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRectMinAreaDeg2` | double | 0.1 | deg^2 | — | src/measure/staff/rest/rest_decision.hpp:60 | Rect最小面积Deg2；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRectMaxAreaDeg2` | double | 0.95 | deg^2 | — | src/measure/staff/rest/rest_decision.hpp:61 | Rect最大面积Deg2；whole/half 共用的小矩形结构门：线位 anchor 决定类型（hang/top_line=1 → whole， sit/bottom_line=2 → half）。 |
| `kRestProposalMinCoverage` | double | 0.8 | ratio | — | src/measure/staff/rest/rest_template.cpp:75 | 休止初筛最小覆盖率；proposal 单模板召回门（比 verify 松）；BLSME 数值待 dev 标定，非 measured。 |
| `kRestProposalMinPrecisionRatio` | double | 0.62 | ratio | — | src/measure/staff/rest/rest_template.cpp:76 | 休止初筛最小精度比例；proposal 召回门（比 verify .78 松）；BLSME 数值待 dev 标定。 |
| `kRestProposalMinScore` | double | 0.78 | score | — | src/measure/staff/rest/rest_template.cpp:77 | 休止初筛最小分数；proposal 召回门（比 verify .88 松）；BLSME 数值待 dev 标定。 |
| `kRestVerifyMinCoverage` | double | 0.85 | ratio | — | src/measure/staff/rest/rest_template.cpp:78 | 休止复核最小覆盖率；长休止（quarter/eighth 共享）沿用 .85；16/32 short verify coverage 单列 `kRestShortVerifyMinCoverage=.90`。 |
| `kRestVerifyMinPrecisionRatio` | double | 0.775 | ratio | — | src/measure/staff/rest/rest_template.cpp:79 | 长休止（quarter/eighth 共享）复核最小精度 .775（原 .78）；C3 低 DPI×1.40 真 8th precision .779–.783、同条件假 8th ≈.771；quarter 真 ≥.905、无新 FP；16/32 short 用 .66；dev 观测非 measured。 |
| `kRestVerifyMinScore` | double | 0.873 | score | — | src/measure/staff/rest/rest_template.cpp:80 | 长休止（quarter/eighth 共享）复核最小分数 .873（原 .88）；C3 低 DPI×1.40 真 8th .8756–.878 vs 同网格假 8th .8709；.873 位于两者间（距真 .0026/假 .0021）；quarter ≥.905、无新 FP；16/32 short 用 .80；dev 观测非 measured。 |
| `kRestShortVerifyMinCoverage` | double | 0.9 | ratio | — | src/measure/staff/rest/rest_template.cpp:81 | 16/32 整字形复核最小覆盖率；单列 .90（quarter/eighth 仍 .85）。C3 hanabi rot±2 scale0.70 假 16th winning coverage .851–.884、5 单元真 16/32 最低 .922（staff_gallery 32nd .922、plan_b .937、seiza_ni_naretara .978、moujiki_natsu .987、eternal_flame .980）；dev 观测非 measured。 |
| `kRestShortVerifyMinPrecisionRatio` | double | 0.66 | ratio | — | src/measure/staff/rest/rest_template.cpp:82 | 16/32 整字形复核最小精度比例；沿用旧 extra-hook 门 .66（coverage 单列 `kRestShortVerifyMinCoverage=.90`）。 |
| `kRestShortVerifyMinScore` | double | 0.8 | score | — | src/measure/staff/rest/rest_template.cpp:83 | 16/32 整字形复核最小分数；沿用旧 extra-hook 门 .80。 |
| `kResponseMargin` | double | 0.0001 | score | — | src/measure/staff/rest/rest_template_match.cpp:219 | Response余量；响应图是 SIMD 近似（整数和只差浮点累加误差），只用来筛掉不可能过的 x； 真正决定 hit 的位置仍用精确 score_at 复算，保证与旧实现逐位一致。 |

## 18. 横梁（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kPeak` | float | 0.55 | score | — | src/measure/staff/beam/scan.cpp:406 | 横梁：峰 |
| `kValley` | float | 0.72 | score | — | src/measure/staff/beam/scan.cpp:407 | 横梁：谷 |

## 19. 记号/连线（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kMaxCenterDyDeg` | double | 0.3 | deg | — | src/measure/staff/marks/connector_scan.cpp:27 | 同音高：\ | cy 差\ | 上限 |
| `kMinChordDxDeg` | double | 0.2 | deg | — | src/measure/staff/marks/connector_scan.cpp:28 | 同和弦：cx 差 <= 该值不算一对 |
| `kMinCenterlineHeightRatio` | double | 0.5 | ratio | — | src/measure/staff/marks/connector_scan.cpp:32 | 连音弧中心线 y 范围/墨迹框高下限；三连音括线高度集中在两端竖钩（moujiki 23 个假 tie 0.34–0.44），已接受 connector 0.56–0.97，取 0.5 分界。 |
| `kMaxTrajectoryVariationRatio` | double | 5.0 | ratio | — | src/measure/staff/marks/connector_scan.cpp:35 | 中心线总纵向行程/纵向范围上限；单拱弧接近范围（已接受 connector ≤3.0），doukoukai 颤音波浪线 10.1，取 5.0 分界。 |
| `kEndpointCostTieRatio` | double | 0.01 | ratio | — | src/measure/staff/marks/connector_scan.cpp:38 | 端点总代价并列容差：0.01deg≈0.24px@deg24；局部符头组合并列时按歧义不输出。 |
| `kMinFillRatio` | double | 0.45 | ratio | — | src/measure/staff/marks/dot_scan.cpp:21 | 最小填充率比例；圆点填充率下限：实心点（含抗锯齿）墨面积约占 bbox 的 0.55–0.80；空心小环/标点 只有轮廓，fill 明显低于 0.45。 |
| `kMinDotHeadSizeRatio` | double | 0.25 | ratio | — | src/measure/staff/marks/dot_scan.cpp:57 | 最小附点Head尺寸比例；附点相对符头的尺寸下限（自 writers 二次判定下沉）：真附点宽约 0.29–0.45 倍符头宽、 高约 0.35–0.50 倍；梁边碎屑 3×4/3×5px 只有约 0.14–0.19 倍宽，绝对 deg 尺寸带挡不住。 |
| `kSameInkOverlapRatio` | double | 0.6 | ratio | — | src/measure/staff/marks/slide_fusion.cpp:23 | Same墨迹重叠比例；slide 框/弧框重合比下限：≥该比例视为同一墨迹（防止把弧片段当 slide 融合）。 |
| `kSameInkToleranceDeg` | double | 0.25 | deg | — | src/measure/staff/marks/slide_fusion.cpp:25 | Same墨迹Tolerance角度；slide 端点/中点到弧折线的距离容差：实测弧端残片 3.6–5.0px（0.25deg≈6px@deg24）。 |
| `kChainXEpsilonDeg` | double | 0.05 | deg | — | src/measure/staff/marks/slide_fusion.cpp:28 | Chain横向Epsilon角度；链上“下一符头在右侧”的坐标 epsilon：0.05deg（deg24≈1.2px），只是 x 顺序比较； 用 deg 比例而非固定 px。 |
| `kPairFaceGapDeg` | double | 2.0 | deg | — | src/measure/staff/marks/slide_scan.cpp:35 | pair 滑线端点距两符头相对面的最大缺口：v4 实测 0–0.6deg、night ~0.7deg；1.33deg 的 ♯ 截断残段也需通过（见 kAccidentalGapDeg），故取 2.0deg；只贴一侧的短碎片缺口 ≥2.7deg。 |
| `kAccidentalGapDeg` | double | 0.5 | deg | — | src/measure/staff/marks/slide_scan.cpp:37 | 距已检出临时记号框该距离以内（0.5deg）的短滑线残段是“被字形截断”，允许短于 pair 最小长度。 |
| `kPairDuplicateOverlapRatio` | double | 0.6 | ratio | — | src/measure/staff/marks/slide_scan.cpp:39 | 同一段墨迹的 pair 候选框重合比下限（多符头容差重叠时只留一条）。 |
| `kSingleExtendDeg` | double | 1.0 | deg | — | src/measure/staff/marks/slide_scan.cpp:32 | 单侧斜线端点只补 1deg 内的缺口（实测 v4 延长量 ≤3px）；旧 4deg 会把小残片走成长假斜线。 |
| `kSlideResidualPercentileRatio` | double | 0.9 | ratio | — | src/measure/staff/marks/slide_lines.hpp:16 | 滑线直线性用 90 分位垂距（抗笔画端部 1–2px 毛刺/临时记号残边）；整格候选共用。 |
| `kStemBridgeDeg` | double | 0.15 | deg | — | src/measure/staff/marks/mark_ink.cpp:16 | 符干框抹除会把横跨符干的弧/长连音线切断（v4 整小节 slur 0→7 被高音符干切成 0→6 与 6→7 两段）：在抹除后的符干框两侧，若同一行在该半径内都有墨，就把中间补回。 |

## 20. 符号装配（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kTopEdgeBandDeg` | double | 3.3 | deg | — | src/measure/staff/symbols/heads.cpp:46 | 顶部边缘带角度；顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过 kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。 |
| `kTopEdgeAboveStaffMarginDeg` | double | 0.25 | deg | — | src/measure/staff/symbols/heads.cpp:47 | 顶部边缘Above谱表余量角度；顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过 kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。 |
| `kTopEdgeMaxHeightDeg` | double | 0.8 | deg | — | src/measure/staff/symbols/heads.cpp:48 | 顶部边缘最大高度角度；顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过 kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。 |
| `kTopEdgeMinAspect` | double | 1.3 | ratio | — | src/measure/staff/symbols/heads.cpp:49 | 顶部边缘最小长宽比；顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过 kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。 |
| `kRefineMinAreaDeg2` | double | 0.028 | deg² | — | src/measure/staff/symbols/staff_symbols_extra.cpp:113 | Refine最小面积Deg2；面积阈值按 deg^2 归一（M-74：原固定 8px^2；0.028deg^2 在 deg≈17 时≈8px^2）。 |
| `kHollowMinWidthDeg` | double | 1.05 | deg | — | src/measure/staff/symbols/staff_symbols_extra.cpp:22 | 空心最小宽度角度；空心符头实测墨环宽度区间（deg）：现有 P/V 真实二分/全音符最小 1.12、最大 2.05； 高音八分音符的符尾湾（符干+符尾围出的竖长白隙）虽能过空心模板与洞闸，但剥掉谱线后 墨环宽只有 0.92–0.95（宽/高 0.76–0.83），不是符头。 |
| `kHollowMaxWidthDeg` | double | 2.05 | deg | — | src/measure/staff/symbols/staff_symbols_extra.cpp:23 | 空心最大宽度角度；空心符头实测墨环宽度区间（deg）：现有 P/V 真实二分/全音符最小 1.12、最大 2.05； 高音八分音符的符尾湾（符干+符尾围出的竖长白隙）虽能过空心模板与洞闸，但剥掉谱线后 墨环宽只有 0.92–0.95（宽/高 0.76–0.83），不是符头。 |
| `kSlideEraseHalfWidthDeg` | double | 0.5 | deg | — | src/measure/staff/symbols/stems_marks.cpp:29 | 滑音Erase半宽度角度；擦除滑线中心线窄带的半宽（deg）：约等于滑线实测墨厚量级，避免削到邻近的 legato 弧。 |

## 21. 其他 staff（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kCrossSpanFactorRatio` | double | 2.0 | ratio | — | src/measure/staff/cross_measure.cpp:26 | Cross跨度Factor比例；跨两格补检的弧跨度上限 = 单格 max_span_deg 的 2 倍（弧可横跨两格，单格上限只管一格）。 |
| `kAdjacencyTolDeg` | double | 1.2 | deg | — | src/measure/staff/cross_measure.cpp:28 | 像素间隙上限（deg）；skeleton 的 measure box 间有栏距 |
| `kMaxLineShiftDeg` | double | 4.0 | deg | — | src/measure/staff/cross_measure.cpp:29 | 谱线纵向错位上限（deg） |

## 22. TAB（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kBlockAspectMin` | double | 0.2 | ratio | — | src/measure/tab/digits/candidates.cpp:67 | 块长宽比下限；尺寸带的 deg 字段本身就是“TAB 弦距的倍数”，P/V 共用。 |
| `kBlockAspectMax` | double | 1.6 | ratio | — | src/measure/tab/digits/candidates.cpp:68 | 块长宽比上限；尺寸带的 deg 字段本身就是“TAB 弦距的倍数”，P/V 共用。 |
| `kMinGraySpan` | int | 8 | luma8 | — | src/measure/tab/tab_digits.hpp:23 | 最小Gray跨度；TAB 弦带二值化所需的最小灰度跨度（max-min）；数字块与滑音斜线检测共用的带准备门槛。 |
| `kMuteOverDigitMarginMin` | double | 0.1 | score | — | src/measure/tab/tab_glyphs.hpp:28 | MuteOver数字余量下限；X 相对最佳数字的最小领先分：P/V 实测（16 个真 X、4215 个数字分量）X-数字分差 真 X 为 0.192–0.250、数字最高 -0.130；取 0.10 落在间隔内，两侧各留 ≥0.09 余量。 |
| `kParenMinHeightDeg` | double | 0.8 | deg | — | src/measure/tab/digits/candidates.cpp:18 | Paren最小高度角度；括号判据：统一一套 deg 包络，不按 P/V 切换；括号应窄而高。 |
| `kParenMaxHeightDeg` | double | 1.6 | deg | — | src/measure/tab/digits/candidates.cpp:19 | Paren最大高度角度；括号判据：统一一套 deg 包络，不按 P/V 切换；括号应窄而高。 |
| `kParenMaxWidthDeg` | double | 0.35 | deg | — | src/measure/tab/digits/candidates.cpp:20 | Paren最大宽度角度；括号判据：统一一套 deg 包络，不按 P/V 切换；括号应窄而高。 |
| `kParenMaxColumnInkRatio` | double | 0.92 | ratio | — | src/measure/tab/digits/candidates.cpp:22 | Paren最大列墨迹比例；括号是弧线，没有贯穿全高的竖笔；品数字 "1" 是竖笔（单列墨迹高度≈全高）。 |
| `kInkTrackHalfWidthDeg` | double | 0.18 | deg | — | src/measure/tab/tab_slides.cpp:33 | 墨迹Track半宽度角度；沿线段回采墨迹折线时，在预测 y 上下搜索的半宽（弦距）。 |
| `kSlideContinuationMaxDeg` | double | 2.5 | deg | — | src/measure/tab/tab_slides.cpp:34 | 滑音Continuation最大角度；沿斜率追踪截断斜线的最大延伸（弦距）：night 3—6 连音滑线从 Hough 端点续到对侧数字 实测 1.95 弦距；2.5 弦距覆盖且到弦距边界即停。 |
| `kHoughMinLengthRatio` | double | 0.3 | ratio | — | src/measure/tab/tab_slides.cpp:107 | Hough最小长度比例；Hough 的 minLineLength 只是“检测辅助”下限：滑音线常被一串横向弦线截断成两段， 用 0.5 弦距当 Hough 下限会漏（实测 old_man_and_sea cell 11 `8` 右侧的 `\` 就漏）， 真正的 0.5 弦距长度闸… |
| `kMinHoughVotes` | int | 8 | count | — | src/measure/tab/tab_slides.cpp:108 | 最小HoughVotes；Hough 的 minLineLength 只是“检测辅助”下限：滑音线常被一串横向弦线截断成两段， 用 0.5 弦距当 Hough 下限会漏（实测 old_man_and_sea cell 11 `8` 右侧的 `\` 就漏）， 真正的 0.5 弦距长度闸… |

## 23. 审计（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kBorderMarginDeg` | double | 0.1 | deg | — | src/measure/audit/internal.hpp:22 | 图像边界硬 mask 宽度（deg 归一化） |
| `kContentZoneStaffDeg` | double | 1.6 | deg | — | src/measure/audit/internal.hpp:24 | 谱表上下扩展：有效字形行区带 |
| `kContentZoneTabDeg` | double | 1.5 | deg | — | src/measure/audit/internal.hpp:25 | TAB 行区上下扩展（有效字形行区带） |
| `kBeamMaskPadDeg` | double | 0.1 | deg | — | src/measure/audit/internal.hpp:27 | 横梁Mask外扩角度；beam 形状 mask 的膨胀 = 线宽比例（替代固定 px pad/尾部延长）。 |
| `kMaskSuspiciousSymbolRatio` | double | 0.6 | ratio | — | src/measure/audit/internal.hpp:29 | MaskSuspiciousSymbol比例；mask 覆盖异常阈值（发给 mask_blindspot）。 |
| `kMaskSuspiciousTotalRatio` | double | 0.9 | ratio | — | src/measure/audit/internal.hpp:30 | MaskSuspicious总比例；mask 覆盖异常阈值（发给 mask_blindspot）。 |

## 24. 休止类型表（RestThresholds::types）

`include/aiaomr/measure/api.hpp:573`，7 行 `RestTypeSpec`，字段顺序如下（单位：deg / deg² / 比例 / count）：

| 休止类型 | width_min_deg | width_max_deg | height_min_deg | height_max_deg | fill_min | fill_max | aspect_min | aspect_max | area_min_deg2 | area_max_deg2 | hooks_min | hooks_max |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| whole | 0.8 | 1.6 | 0.18 | 0.6 | 0.82 | 1.0 | 1.8 | 8.0 | 0.1 | 0.95 | 0 | 0 |
| half | 0.8 | 1.6 | 0.18 | 0.6 | 0.82 | 1.0 | 1.8 | 8.0 | 0.1 | 0.95 | 0 | 0 |
| quarter | 0.35 | 1.4 | 2.0 | 3.6 | 0.15 | 0.55 | 1.3 | 6.0 | 0.08 | 2.0 | 0 | 0 |
| 8th | 0.35 | 1.2 | 1.4 | 2.4 | 0.2 | 0.65 | 1.0 | 3.5 | 0.08 | 1.7 | 1 | 1 |
| 16th | 0.5 | 1.4 | 1.6 | 2.8 | 0.2 | 0.65 | 1.0 | 4.0 | 0.1 | 2.35 | 2 | 2 |
| 32nd | 0.6 | 1.6 | 1.8 | 3.2 | 0.2 | 0.65 | 1.0 | 4.5 | 0.15 | 3.05 | 3 | 3 |
| 64th | 0.7 | 1.8 | 2.0 | 3.6 | 0.2 | 0.65 | 1.0 | 4.5 | 0.2 | 3.85 | 4 | 4 |

## 附：非判定常量（豁免）

| 名称 | 值 | 单位 | 来源 | 说明 |
|---|---|---|---|---|
| kSoftLineBandPx | 2.0 | px | src/measure/audit/internal.hpp:23 | audit 软带半径 2px（仅残差审计降权，非判定阈值） |
| kNeighborX | {-1, 0, 1, -1, 1, -1, 0, 1} | — | src/measure/internal/image.cpp:62 | 8 邻域 x 偏移表（算法定义） |
| kNeighborY | {-1, -1, -1, 0, 0, 1, 1, 1} | — | src/measure/internal/image.cpp:63 | 8 邻域 y 偏移表（算法定义） |
| kAdjacencyTolPx | 2 | px | src/measure/staff/cross_measure.cpp:27 | 相邻格边界 ±2px 坐标重叠/间隙容差（机械边界） |
| kMaxCoarsePeaks | 64 | count | src/measure/staff/head/scan.cpp:113 | 符头粗筛候选峰值上限（性能限制） |
| kShift | 2 | — | src/measure/staff/head/verify.cpp:86 | WZNCC 局部对齐搜索半径 ±2px（模板匹配机械搜索窗） |
| kExpandPx | 1 | px | src/measure/staff/marks/geometry.hpp:21 | 几何检查 ROI 外扩 1px 抗锯齿 padding（机械量） |
| kStaffLineCount | 5 | count | src/measure/staff/rest/rests.cpp:27 | 五线谱固定 5 条谱线（格式不变量） |
| kNoEvidence | static_cast<std::size_t>(-1) | — | src/measure/staff/symbols/heads.cpp:41 | 证据下标哨兵值 |
| kPi | 3.14159265358979323846 | — | src/measure/staff/symbols/stem_scan.cpp:19 | 圆周率常量（数学常量） |
| kMaxGlyphsPerBlock | 2 | — | src/measure/tab/digits/blocks.cpp:18 | TAB 数字块最多 2 字形（记谱表示上限） |
| kCanonicalWidth | 16 | — | src/measure/tab/tab_glyphs.cpp:33 | 字形归一化画布 16×24（表示格式） |
| kCanonicalHeight | 24 | — | src/measure/tab/tab_glyphs.cpp:34 | 字形归一化画布 16×24（表示格式） |
| kSoftLevels | 63.0 | — | src/measure/tab/tab_glyphs.cpp:36 | 软模板 6-bit 量化满量程 63（表示格式） |
| kGlyphClassCount | 11 | count | src/measure/tab/tab_glyphs.hpp:24 | TAB 字形类别数 11（表示格式） |
| kMuteLabel | 10 | — | src/measure/tab/tab_glyphs.hpp:25 | TAB 闷音标签 10（表示格式） |
| kGlyphCanvasWidth | 16 | — | src/measure/tab/tab_glyphs.hpp:4 | TAB 字形画布 16×24（表示格式） |
| kGlyphCanvasHeight | 24 | — | src/measure/tab/tab_glyphs.hpp:5 | TAB 字形画布 16×24（表示格式） |
| kEdgeBandPx | 2 | px | src/measure/tab/tab_slides.cpp:309 | TAB 滑线贴边边界带 ±2px（吸收抗锯齿/取整误差） |
| kEdgeTouchPx | 2 | px | src/measure/tab/tab_slides.cpp:346 | TAB 滑线 Hough 端点贴边容差 ±2px（端点取整） |
