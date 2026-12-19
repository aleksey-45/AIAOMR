# 小节（measure）参数参考

按功能组列出小节层参数：名称、类型、默认值、单位、配置键、来源、说明。`—` 表示不适用或未标注。

> 范围：本文件是 **measure 层**的参数参考；TAB、staff、rests、audit 都是 measure 内部子模块，
> 不存在独立的 TAB 参数文件或配置段。除顶层配置（1 项）与 audit（8 项）外，参数只有 TAB 与
> staff（含 rests）两类。**下表按“文档条目/默认值槽位”列出，不等于独立参数或可配开关**：
> - TAB：20 个 `MeasureThresholds` 字段 + 14 个 constexpr；
> - staff 符号：93 个 `StaffSymbolOptions` 字段 + 56 个 constexpr；
> - rests（staff 子模块）：9 个全局键 + 12 字段 `RestTypeSpec` 按 7 种类型展开为 84 个默认值槽位
>   + 10 个 constexpr（§11/§17/§24）；
> - 若按独立字段名计（不把 7 种类型的同名字段重复计），rests 是 9+12=21 个配置字段；若按用户
>   可配 TOML 键，rests 当前只有 `[measure.rests]` 的 9 个全局键（`types` 可选，每类 12 个字段），
>   TAB/staff 均为 0。

## 1. 配置与选项

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `run_audit` | bool | false | — | — | include/aiaomr/measure/api.hpp (MeasureCellsOptions) | MeasureCellsOptions：是否执行 audit（产品路径默认 false） |

## 2. 审计选项

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `min_uncovered_ratio` | double | 0.06 | ratio | — | include/aiaomr/measure/api.hpp:362 | uncovered_ink warning 阈值 |

## 3. 符头

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `line_tol_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:376 | 符头：谱线容差（deg） |
| `space_tol_deg` | double | 0.22 | deg | — | include/aiaomr/measure/api.hpp:377 | 符头：间位容差（deg） |
| `off_staff_tol_deg` | double | 0.55 | deg | — | include/aiaomr/measure/api.hpp:381 | 合法谱线外符头（上方/下方延伸音）：网格已按边缘间距外推，但外推位附近允许更松容差； 只对“谱线外实心墨证据”够强且离谱外线不超过 max_gap 的候选生效（da_shi cell127/128）。 |
| `off_staff_min_evidence` | double | 0.78 | ratio | — | include/aiaomr/measure/api.hpp:382 | 符头：谱线外谱表最小证据 |
| `off_staff_max_gap_deg` | double | 4.0 | deg | — | include/aiaomr/measure/api.hpp:383 | 符头：谱线外谱表最大间隙（deg） |
| `compact_templates` | bool | false | bool | — | include/aiaomr/measure/api.hpp:386 | M4：模板族聚类开关（8 模板）。 |
| `outer_ring_scale` | double | 1.3 | ratio | — | include/aiaomr/measure/api.hpp:387 | 外圈白环检查：椭圆放大倍数 |
| `outer_ring_white_min` | double | 0.55 | ratio | — | include/aiaomr/measure/api.hpp:388 | 外圈（排除谱线行）白像素比例下限 |
| `dedup_dist_ratio` | double | 0.6 | ratio | — | include/aiaomr/measure/api.hpp:389 | 符头：dedupdist比例 |

## 4. 符干

> Wave 1-A 起 `gap_deg` 是列追踪唯一断口门（`ColumnStroke::max_gap` 与 `ColumnInfo.good` 中的恒真二次检查已删除）；`beam_stem_vertex` 与 `head_stem_vertex` 的重复顶点公式已合并为共用 `head_stem_vertex`（`stem_scan.hpp` 内部接口）。
> Wave 2-A 已删除 `aspect_min`：默认 `length_min_deg=2.0`/`width_max_deg=0.45` 下该长宽比门在常规谱表尺度已被长度/宽度门隐含（仅极小 deg 的 1px 取整边缘可能独立生效），且仓库内无调用方覆写；Wave 2 A/B 10 个 dev 单元输出一致后删除。

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `group_x_tol_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:394 | 和弦按符头 cx 分组容差；同组共享一根符干 |
| `length_min_deg` | double | 2.0 | deg | — | include/aiaomr/measure/api.hpp:395 | 符干最小长度；core 过滤与最终 band 各检查一次 |
| `x_right_min_ratio` | double | 0.2 | ratio | — | include/aiaomr/measure/api.hpp:396 | 搜索窗内缘 = 组左 + ratio×组宽；向上/向下符干共用 |
| `x_right_max_deg` | double | 0.9 | deg | — | include/aiaomr/measure/api.hpp:397 | 搜索窗向左右两侧外扩上限（历史名，左右都用） |
| `width_max_deg` | double | 0.45 | deg | — | include/aiaomr/measure/api.hpp:398 | 符干带最大宽度；超过视为横梁/宽块 |
| `ink_coverage_min` | double | 0.9 | ratio | — | include/aiaomr/measure/api.hpp:399 | 符干沿途暗行覆盖率下限：几乎全墨、不能留空白 |
| `drift_max_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:400 | 各列相对 core（最长）列自由端 y 差；不是 x 漂移 |
| `attach_gap_deg` | double | 0.45 | deg | — | include/aiaomr/measure/api.hpp:401 | 带中心到符头椭圆顶点的最大 x 距离 |
| `gap_deg` | double | 0.15 | deg | — | include/aiaomr/measure/api.hpp:403 | 列追踪唯一断口门：连续空白超过 `max(1px, round(gap_deg×deg))` 即停止 |

## 5. 横梁

> `pair` 的 `0.5×/1.6×` 厚度是预筛，终审在 `build_band` 的 adaptive 厚度门；`attach_tol_deg` 的源 stem 特例与 `0.25deg` orphan 是既有救援策略，不改默认行为。
> Wave 3 已删除 `thickness_cv_max`：过滤后列厚仅保留在 `[0.6, 1.6]×median` 内，CV（标准差/均值）数学上界约 0.5103；原阈值 0.50 只在 `(0.50, 0.5103]` 极窄窗口可触发，10 个 dev 单元 A/B 输出一致后删除。

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `scan_max_deg` | double | 2.2 | deg | — | include/aiaomr/measure/api.hpp:409 | 从 stem 自由端向符头方向的最大扫描距离（逐列沿 y 的扫描窗） |
| `lead_in_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:410 | 预测 y 到首个暗 run 的允许偏移（另加 2px 扫描余量） |
| `min_width_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:411 | 第一层梁最小宽度（层计数 layer=0 终审）；不是 `build_band` 的宽度门 |
| `slope_tol` | double | 0.25 | ratio | — | include/aiaomr/measure/api.hpp:412 | 上下边斜率差上限；≥4 个梁厚样本时 adaptive 按实测梁厚放大（只放大不缩小） |
| `thickness_min_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:415 | 梁厚下限初始值：pair 预筛按 `0.5×` 放宽，`build_band` 终审用 adaptive 值（≥4 个梁厚样本时可降到 `0.5×` 实测厚） |
| `thickness_max_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:418 | 梁厚上限初始值：pair 预筛按 `1.6×` 放宽，`build_band` 终审用 adaptive 值（≥4 个梁厚样本时可升到 `1.1×` 实测厚）；视频里 16 分的双梁会糊成一条厚梁（实测 yuai deg21 时 15px≈0.71deg）， 上限留到 0.80 才认得出；粗条/黑块没有两端符干，靠成对判据挡住。 |
| `thickness_min_ratio` | double | 1.5 | ratio | — | include/aiaomr/measure/api.hpp:419 | 梁厚/符干宽比下限；只卡“梁比符干还薄”，上限由厚度门负责 |
| `max_stack_gap_deg` | double | 0.6 | deg | — | include/aiaomr/measure/api.hpp:420 | 同一 stem 柱上相邻梁层之间允许的最大间隙（pair 逐列取多层时的层间门） |
| `max_layers` | int | 3 | count | — | include/aiaomr/measure/api.hpp:421 | 最多梁层数：pair 扫描建层、层计数与灰度补层共用（Wave 1 起 pair 也按本项动态建层，≤0 关闭 pair 建层；默认 3 行为不变） |
| `attach_tol_deg` | double | 0.15 | deg | — | include/aiaomr/measure/api.hpp:423 | 非源 stem 的 x 认领容差；源 stem 用 `max(attach_tol_deg, 0.25deg)` 且跳过 y 门；无 stem 的孤立带按源 stem 0.25deg 救援 |
| `attach_band_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:424 | 非源 stem 自由端到梁中心线的 y 容差（源 stem 跳过） |
| `max_pair_gap_deg` | double | 15.0 | deg | — | include/aiaomr/measure/api.hpp:426 | 初始最大成对间距；≥2 个间距样本时 adaptive 按 `max(本项×deg, 1.5×中位 stem 间距)`（px）放大 |
| `min_pair_gap_deg` | double | 0.06 | deg | — | include/aiaomr/measure/api.hpp:428 | 成对符干最小间距（deg）：<1px 视作同一列抗锯齿；按 deg 归一化后 P/V 同一含义。 |
| `stem_width_min_deg` | double | 0.08 | deg | — | include/aiaomr/measure/api.hpp:431 | 符干宽档下限：pair/adaptive/merge 统一夹取 `[本项, stem_width_max_deg]`；pair 用两端框宽，adaptive/merge 用全格框宽中位；1px AA 下限由 `stem_px≥1` 自带 |
| `stem_width_max_deg` | double | 0.15 | deg | — | include/aiaomr/measure/api.hpp:432 | 符干宽档上限：pair/adaptive/merge 统一夹取 `[stem_width_min_deg, 本项]`；1px AA 下限由 `stem_px≥1` 自带 |
| `max_column_gap_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:433 | pair 分列与 merge 的最大列间隙（超过即切新带/不合并） |
| `min_layer_width_deg` | double | 0.15 | deg | — | include/aiaomr/measure/api.hpp:436 | `build_band` 默认最小宽度、后续层（layer>0）宽度下限；≥2 个间距样本时 adaptive 可缩到 0.5×中位 stem 间距（至少 2px） |
| `thickness_layer_tolerance` | double | 0.2 | ratio | — | include/aiaomr/measure/api.hpp:437 | 层归属：梁带厚度偏离该 stem 已认领带中位厚的比例上限；超过不计入层数 |
| `min_ink_coverage` | double | 0.8 | ratio | — | include/aiaomr/measure/api.hpp:438 | 三道 coverage 门之整体门：polygon 墨迹覆盖率下限 |
| `min_column_coverage` | double | 0.7 | ratio | — | include/aiaomr/measure/api.hpp:439 | 三道 coverage 门之单列门：单列墨迹覆盖率 ≥ 本项才计入达标列 |
| `min_column_fraction` | double | 0.7 | ratio | — | include/aiaomr/measure/api.hpp:440 | 三道 coverage 门之列占比门：达标列/总列 ≥ 本项；不足则整体 coverage=0 |

## 6. 符尾

> 两项只是 ROI 搜索边界，不是符尾接受阈值；接受常量见 `flag_internal.hpp`/`flag_scan.cpp`/`flag_bays.cpp`（§20）与 `docs/spec/measure_spec.md` §4.3。`detect_flags` 只在 `beam_layers == 0` 的 stem 上运行（`>0` 清零，`<0` 未知跳过）。

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `max_len_deg` | double | 4.0 | deg | — | include/aiaomr/measure/api.hpp:449 | 仅 ROI 边界：从 stem 自由端向符头方向的最大纵向扫描长度（至少 4px）；不是符尾接受阈值 |
| `max_width_deg` | double | 1.5 | deg | — | include/aiaomr/measure/api.hpp:450 | 仅 ROI 边界：从 stem 右侧向外的最大横向扫描宽度（至少 4px）；不是符尾接受阈值 |

## 7. 滑音

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `min_angle_deg` | double | 20.0 | deg | — | include/aiaomr/measure/api.hpp:457 | 斜线与水平线的夹角下限 |
| `max_angle_deg` | double | 75.0 | deg | — | include/aiaomr/measure/api.hpp:458 | 夹角上限（更陡的是符干/小节线） |
| `min_length_deg` | double | 0.45 | deg | — | include/aiaomr/measure/api.hpp:459 | 斜线最小跨度 |
| `min_fill` | double | 0.04 | ratio | — | include/aiaomr/measure/api.hpp:460 | 外接框填充率下限（排除点状噪声） |
| `max_fill` | double | 0.38 | ratio | — | include/aiaomr/measure/api.hpp:461 | 填充率上限（实心字形/圆点） |
| `max_thickness_deg` | double | 0.35 | deg | — | include/aiaomr/measure/api.hpp:462 | 面积/跨度得到的平均厚度上限 |
| `max_residual_deg` | double | 0.12 | deg | — | include/aiaomr/measure/api.hpp:463 | 连通域到拟合直线的最大垂距（排除弯弧） |
| `merge_gap_deg` | double | 0.7 | deg | — | include/aiaomr/measure/api.hpp:464 | 被谱线切断的同一直线段合并间隙 |
| `merge_angle_tol_deg` | double | 8.0 | deg | — | include/aiaomr/measure/api.hpp:465 | 合并时的方向一致性容差 |
| `head_gap_x_deg` | double | 3.0 | deg | — | include/aiaomr/measure/api.hpp:466 | 端点 x 距符头框的水平上限 |
| `head_gap_y_deg` | double | 2.0 | deg | — | include/aiaomr/measure/api.hpp:467 | 端点 y 距符头框的垂直上限 |
| `head_overlap_max` | double | 0.35 | ratio | — | include/aiaomr/measure/api.hpp:468 | 斜线框与符头框重叠上限（超过=符头笔画） |

## 8. 连音弧

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `head_x_tol_deg` | double | 0.9 | deg | — | include/aiaomr/measure/api.hpp:476 | 端点 x 距符头中心的上限 |
| `head_y_tol_deg` | double | 3.0 | deg | — | include/aiaomr/measure/api.hpp:477 | 端点 y 距符头中心的上限 |
| `min_span_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:478 | 两符头/弧的最小水平跨度 |
| `max_span_deg` | double | 8.0 | deg | — | include/aiaomr/measure/api.hpp:479 | 最大水平跨度（V 视频帧音符间距更大；P 扫描少见 >6deg） |
| `max_height_deg` | double | 2.2 | deg | — | include/aiaomr/measure/api.hpp:480 | 弧外接框高上限 |
| `min_thickness_deg` | double | 0.08 | deg | — | include/aiaomr/measure/api.hpp:481 | 弧厚度下限（逐列墨迹数的中位） |
| `max_thickness_deg` | double | 0.3 | deg | — | include/aiaomr/measure/api.hpp:482 | 弧厚度上限（V 视频帧模糊加粗；P 扫描约 0.1–0.15deg） |
| `fill_max` | double | 0.45 | ratio | — | include/aiaomr/measure/api.hpp:483 | 外接框填充率上限（细弧 vs 实心字形） |
| `edge_tol_deg` | double | 1.0 | deg | — | include/aiaomr/measure/api.hpp:484 | 端点 x 距符头框边缘的上限（V 视频弧端常被截短） |
| `min_bow_deg` | double | 0.06 | deg | — | include/aiaomr/measure/api.hpp:485 | 弧顶偏离两端连线的下限（排除直线/谱线） |
| `max_point_step_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:489 | 轨迹平滑性：逐列墨迹均值 y 的相邻跳变上限。 |

## 9. 临时记号

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `width_min_deg` | double | 0.3 | deg | — | include/aiaomr/measure/api.hpp:495 | 临时记号：宽度最小（deg） |
| `width_max_deg` | double | 1.6 | deg | — | include/aiaomr/measure/api.hpp:496 | 临时记号：宽度最大（deg） |
| `height_min_deg` | double | 1.45 | deg | — | include/aiaomr/measure/api.hpp:497 | 临时记号：高度最小（deg） |
| `height_max_deg` | double | 3.2 | deg | — | include/aiaomr/measure/api.hpp:498 | 临时记号：高度最大（deg） |
| `area_min_deg2` | double | 0.03 | deg² | — | include/aiaomr/measure/api.hpp:499 | 临时记号：面积最小（deg²） |
| `aspect_min` | double | 0.15 | ratio | — | include/aiaomr/measure/api.hpp:500 | 临时记号：长宽比最小 |
| `aspect_max` | double | 0.9 | ratio | — | include/aiaomr/measure/api.hpp:501 | 临时记号：长宽比最大 |
| `coverage_min` | double | 0.82 | ratio | — | include/aiaomr/measure/api.hpp:502 | 临时记号：覆盖率最小 |
| `precision_min` | double | 0.78 | score | — | include/aiaomr/measure/api.hpp:503 | 临时记号：精度最小 |
| `score_min` | double | 0.86 | score | — | include/aiaomr/measure/api.hpp:504 | 临时记号：分数最小 |
| `margin_min` | double | 0.02 | score | — | include/aiaomr/measure/api.hpp:505 | 第一名与第二名模板分之差下限 |
| `notehead_dy_max_deg` | double | 0.45 | deg | — | include/aiaomr/measure/api.hpp:506 | 临时记号：符头纵向偏移最大（deg） |
| `flat_dy_max_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:507 | ♭ 字形碗心定位误差比 ♯/♮ 大 |
| `notehead_dx_max_deg` | double | 2.5 | deg | — | include/aiaomr/measure/api.hpp:508 | 临时记号右缘到符头中心的最大距离 |
| `notehead_overlap_max` | double | 0.4 | ratio | — | include/aiaomr/measure/api.hpp:509 | 与符头框重叠比例超过则不候选 |
| `flat_bottom_offset_deg` | double | 0.35 | deg | — | include/aiaomr/measure/api.hpp:510 | ♭ 碗心≈音高：bbox 底边向上该值得到锚点 y |

## 10. 附点

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `width_min_deg` | double | 0.12 | deg | — | include/aiaomr/measure/api.hpp:516 | 附点：宽度最小（deg） |
| `width_max_deg` | double | 0.62 | deg | — | include/aiaomr/measure/api.hpp:517 | 附点：宽度最大（deg） |
| `height_min_deg` | double | 0.12 | deg | — | include/aiaomr/measure/api.hpp:518 | 附点：高度最小（deg） |
| `height_max_deg` | double | 0.62 | deg | — | include/aiaomr/measure/api.hpp:519 | 附点：高度最大（deg） |
| `area_min_deg2` | double | 0.01 | deg² | — | include/aiaomr/measure/api.hpp:520 | 附点：面积最小（deg²） |
| `area_max_deg2` | double | 0.3 | deg² | — | include/aiaomr/measure/api.hpp:521 | 附点：面积最大（deg²） |
| `aspect_min` | double | 0.55 | ratio | — | include/aiaomr/measure/api.hpp:522 | 附点：长宽比最小 |
| `aspect_max` | double | 1.8 | ratio | — | include/aiaomr/measure/api.hpp:523 | 附点：长宽比最大 |
| `notehead_dx_min_deg` | double | 0.75 | deg | — | include/aiaomr/measure/api.hpp:524 | 附点中心相对符头中心的最小水平距离 |
| `notehead_dx_max_deg` | double | 2.5 | deg | — | include/aiaomr/measure/api.hpp:525 | 临时记号右缘到符头中心的最大距离 |
| `notehead_dy_max_deg` | double | 0.4 | deg | — | include/aiaomr/measure/api.hpp:526 | 附点：符头纵向偏移最大（deg） |
| `line_dot_offset_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:527 | 线上音符：附点在线上方的空间中心 |
| `max_dots_per_note` | int | 2 | count | — | include/aiaomr/measure/api.hpp:528 | 附点：最大附点数每音符 |

## 11. 休止全局

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `band_pad_deg` | double | 0.5 | deg | measure.rests.band_pad_deg | include/aiaomr/measure/api.hpp:566 | 谱表带上下余量 |
| `merge_overlap` | double | 0.35 | ratio | measure.rests.merge_overlap | include/aiaomr/measure/api.hpp:567 | 碎片合并：x 重叠比例下限 |
| `merge_gap_deg` | double | 0.6 | deg | measure.rests.merge_gap_deg | include/aiaomr/measure/api.hpp:568 | 碎片合并：纵向间隙上限 |
| `min_area_deg2` | double | 0.02 | deg² | measure.rests.min_area_deg2 | include/aiaomr/measure/api.hpp:569 | 全局噪声底；每类 area 见 types |
| `min_width_deg` | double | 0.35 | deg | measure.rests.min_width_deg | include/aiaomr/measure/api.hpp:570 | 休止全局：最小宽度（deg） |
| `max_width_deg` | double | 1.7 | deg | measure.rests.max_width_deg | include/aiaomr/measure/api.hpp:571 | 休止全局：最大宽度（deg） |
| `min_height_deg` | double | 0.18 | deg | measure.rests.min_height_deg | include/aiaomr/measure/api.hpp:572 | 休止全局：最小高度（deg） |
| `max_height_deg` | double | 3.6 | deg | measure.rests.max_height_deg | include/aiaomr/measure/api.hpp:573 | 休止全局：最大高度（deg） |
| `tab_pad_deg` | double | 0.55 | deg | measure.rests.tab_pad_deg | include/aiaomr/measure/api.hpp:574 | 下方 TAB 数字窗口外扩 |

## 12. TAB 数字

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `band_pad_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:606 | tab_lines 带上下各放宽（弦距） |
| `block_width_min_deg` | double | 0.25 | deg | — | include/aiaomr/measure/api.hpp:608 | M3 统一比例带（P/V 共用）：宽/高都是 TAB 弦距的倍数；P/V 差异只留成像域处理。 |
| `block_width_max_deg` | double | 0.8 | deg | — | include/aiaomr/measure/api.hpp:609 | 数字块宽带上限（弦距） |
| `block_height_min_deg` | double | 0.68 | deg | — | include/aiaomr/measure/api.hpp:610 | 数字块高带下限（弦距） |
| `block_height_max_deg` | double | 1.0 | deg | — | include/aiaomr/measure/api.hpp:611 | 数字块高带上限（弦距） |
| `block_min_area_deg2` | double | 0.03 | deg² | — | include/aiaomr/measure/api.hpp:612 | 数字块面积下限（弦距^2） |
| `glyph_gap_deg` | double | 0.35 | deg | — | include/aiaomr/measure/api.hpp:613 | 同块多字形合并的最大间隙（弦距） |
| `string_center_max_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:614 | 块中心离最近弦线超过该值不判弦号（弦距） |
| `slide_height_ratio` | double | 0.82 | ratio | — | include/aiaomr/measure/api.hpp:615 | 滑弦斜线剔除：高 < 同弦中位高 x 该比例 |
| `slide_width_ratio` | double | 0.9 | ratio | — | include/aiaomr/measure/api.hpp:616 | 滑弦斜线剔除：宽 < 同弦中位宽 x 该比例 |

## 13. TAB 滑音

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `min_angle_deg` | double | 20.0 | deg | — | include/aiaomr/measure/api.hpp:622 | 斜线角度下限（更小是弦线） |
| `max_angle_deg` | double | 75.0 | deg | — | include/aiaomr/measure/api.hpp:623 | 斜线角度上限（更大是小节线/符干） |
| `min_length_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:624 | 最短斜线长度；Hough 也用它做 minLineLength |
| `max_link_gap_deg` | double | 1.2 | deg | — | include/aiaomr/measure/api.hpp:625 | 斜线到数字块的最大水平间隙 |
| `max_center_dy_deg` | double | 1.5 | deg | — | include/aiaomr/measure/api.hpp:626 | 斜线中心与数字块中心的最大纵向偏差 |
| `self_overlap` | double | 0.5 | ratio | — | include/aiaomr/measure/api.hpp:627 | 线段外接框与数字块重叠比例超过即视为数字笔画 |
| `hough_gap_deg` | double | 0.2 | deg | — | include/aiaomr/measure/api.hpp:628 | Hough 断线间隙（也是 Hough 投票阈值系数） |

## 14. 字形分类

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `accept_min` | double | 0.75 | score | — | include/aiaomr/measure/api.hpp:634 | 模板分下限（0..1） |
| `margin_min` | double | 0.02 | score | — | include/aiaomr/measure/api.hpp:635 | 第一名与第二名分差下限（0..1；沿用旧 v0 口径 0.02） |

## 15. 列装配

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `chord_gap_deg` | double | 0.5 | deg | — | include/aiaomr/measure/api.hpp:641 | 相邻数字块中心 x 差 <= 该值（弦距）视为同一列/和弦 |

## 16. 符头（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kHalfHoleRatioMin` | double | 0.25 | ratio | — | src/measure/staff/head/internal.hpp:23 | 半洞比例下限；空心头验收：洞面积占模板椭圆面积的比例区间（二分/全音符分别标定）+ 填洞后覆盖率下限。 |
| `kHalfHoleRatioMax` | double | 0.62 | ratio | — | src/measure/staff/head/internal.hpp:24 | 半洞比例上限；空心头验收：洞面积占模板椭圆面积的比例区间（二分/全音符分别标定）+ 填洞后覆盖率下限。 |
| `kWholeHoleRatioMin` | double | 0.2 | ratio | — | src/measure/staff/head/internal.hpp:25 | 全洞比例下限；空心头验收：洞面积占模板椭圆面积的比例区间（二分/全音符分别标定）+ 填洞后覆盖率下限。 |
| `kWholeHoleRatioMax` | double | 0.48 | ratio | — | src/measure/staff/head/internal.hpp:26 | 全洞比例上限；空心头验收：洞面积占模板椭圆面积的比例区间（二分/全音符分别标定）+ 填洞后覆盖率下限。 |
| `kHollowCoverageMin` | double | 0.8 | ratio | — | src/measure/staff/head/internal.hpp:27 | 空心覆盖率下限；空心头验收：洞面积占模板椭圆面积的比例区间（二分/全音符分别标定）+ 填洞后覆盖率下限。 |
| `kSolidNccMin` | double | 0.72 | score | — | src/measure/staff/head/internal.hpp:30 | 实心NCC下限；家族 NCC 门：实心椭圆模板 / 空心环模板。 |
| `kHollowNccMin` | double | 0.55 | score | — | src/measure/staff/head/internal.hpp:31 | 空心NCC下限；家族 NCC 门：实心椭圆模板 / 空心环模板。 |
| `kHollowCoverageCheckMin` | double | 0.78 | ratio | — | src/measure/staff/head/internal.hpp:35 | 空心覆盖率Check下限；细/淡空心头的填洞覆盖率会略低于硬门（实测 0.78–0.80）；只在这个 0.02 窄带里由 hollow_coverage_narrow 检查放行， 并要求主洞形状是干净的椭圆环（梁隙/旗湾形状不满足，实测 aspect<=2.2、circularity… |
| `kHollowShapeAspectMax` | double | 2.2 | ratio | — | src/measure/staff/head/internal.hpp:36 | 空心形状长宽比上限；细/淡空心头的填洞覆盖率会略低于硬门（实测 0.78–0.80）；只在这个 0.02 窄带里由 hollow_coverage_narrow 检查放行， 并要求主洞形状是干净的椭圆环（梁隙/旗湾形状不满足，实测 aspect<=2.2、circularity… |
| `kHollowShapeCircularityMin` | double | 0.65 | — | — | src/measure/staff/head/internal.hpp:37 | 空心形状圆度下限；细/淡空心头的填洞覆盖率会略低于硬门（实测 0.78–0.80）；只在这个 0.02 窄带里由 hollow_coverage_narrow 检查放行， 并要求主洞形状是干净的椭圆环（梁隙/旗湾形状不满足，实测 aspect<=2.2、circularity… |
| `kHollowMaxHoleAspect` | double | 3.0 | ratio | — | src/measure/staff/head/internal.hpp:39 | 空心最大洞长宽比；梁间/梁端白隙的主洞是细长条/碎边（aspect 3–5、circularity 0.3–0.45）。 |
| `kHollowMinHoleCircularity` | double | 0.55 | ratio | — | src/measure/staff/head/internal.hpp:40 | 空心最小洞圆度；梁间/梁端白隙的主洞是细长条/碎边（aspect 3–5、circularity 0.3–0.45）。 |
| `kWzLineWeight` | double | 0.25 | ratio | — | src/measure/staff/head/internal.hpp:43 | Wz谱线Weight；加权 ZNCC 权重：候选生成仍用 raw NCC 低门 0.35；WZNCC 保留为 off-staff 证据与诊断， 不再作为实心/空心的独立放行分支（B6-2 净删）。 |
| `kSolidCheckNccMin` | double | 0.58 | score | — | src/measure/staff/head/internal.hpp:46 | 实心CheckNCC下限；实心内部墨检查（head.check.solid_interior）：raw≥0.58 且椭圆内部实心墨≥0.85； 离谱线弱模板（raw 更低）只按主族门判定，无独立放行路径。 |
| `kSolidInteriorInkMin` | double | 0.85 | — | — | src/measure/staff/head/internal.hpp:47 | 实心Interior墨迹下限；实心内部墨检查（head.check.solid_interior）：raw≥0.58 且椭圆内部实心墨≥0.85； 离谱线弱模板（raw 更低）只按主族门判定，无独立放行路径。 |
| `kHollowGeometryCheckNccMin` | double | 0.4 | score | — | src/measure/staff/head/internal.hpp:49 | 空心几何CheckNCC下限；空心几何检查入口：raw≥0.40 的空心候选进入 whole_note_geometry 检查。 |
| `kHollowCheckMinMeasuredAspect` | double | 1.2 | ratio | — | src/measure/staff/head/internal.hpp:50 | 空心Check最小Measured长宽比；空心几何检查入口：raw≥0.40 的空心候选进入 whole_note_geometry 检查。 |
| `kHollowCheckMaxMeasuredAspect` | double | 2.6 | ratio | — | src/measure/staff/head/internal.hpp:51 | 空心Check最大Measured长宽比；空心几何检查入口：raw≥0.40 的空心候选进入 whole_note_geometry 检查。 |
| `kSolidCheckRingWhiteMin` | double | 0.3 | — | — | src/measure/staff/head/internal.hpp:53 | 实心Check环白下限；进入内部墨检查的候选外圈白环会被附着墨迹占一部分，用更松下限；WZNCC 已负责结构判断。 |
| `kSolidCheckRingHorizontalWhiteMin` | double | 0.7 | — | — | src/measure/staff/head/internal.hpp:57 | 实心Check环Horizontal白下限；进入内部墨检查的候选还必须满足“横向两侧是白纸”：横梁是横向实心带，梁端/梁体的左右两侧都被墨占满 （yuai M44 的厚梁端头：左 0.67/右 0.52），而真符头两侧是白纸（实测 0.76-1.00）。 |
| `kWholeNoteGeometryMinCoverage` | double | 0.82 | ratio | — | src/measure/staff/head/internal.hpp:62 | 全Note几何最小覆盖率；视频全音符环：带连音弧/低清时 raw NCC 可落到 0.52–0.55，WZNCC 也低，但几何仍是 干净的大椭圆环。 |
| `kWholeNoteGeometryMinHoleRatio` | double | 0.18 | ratio | — | src/measure/staff/head/internal.hpp:63 | 全Note几何最小洞比例；视频全音符环：带连音弧/低清时 raw NCC 可落到 0.52–0.55，WZNCC 也低，但几何仍是 干净的大椭圆环。 |
| `kWholeNoteGeometryMinCircularity` | double | 0.65 | ratio | — | src/measure/staff/head/internal.hpp:64 | 全Note几何最小圆度；视频全音符环：带连音弧/低清时 raw NCC 可落到 0.52–0.55，WZNCC 也低，但几何仍是 干净的大椭圆环。 |
| `kWholeNoteGeometryMaxCentroidFraction` | double | 0.1 | ratio | — | src/measure/staff/head/internal.hpp:64 | 全Note几何最大Centroid比例；候选洞心偏移 ≤ 0.10×measured_width，不再叠加 1.3px 绝对下限。 |
| `kCoarseNccMin` | double | 0.45 | score | — | src/measure/staff/head/scan.cpp:112 | 符头：CoarseNCC下限 |
| `kNccMin` | double | 0.45 | score | — | src/measure/staff/head/scan.cpp:193 | 符头：NCC下限 |
| `kShift` | int | 2 | — | — | src/measure/staff/head/verify.cpp:86 | Shift；在候选附近 ±kShiftPx 内做 WZNCC 局部对齐取最大：matchTemplate 峰值常偏移 1–2px， 直接按峰值位置算会让真符头的内部墨与模板错位、WZNCC 被压低（实测 0.65–0.73）。 |

## 17. 休止（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kLineResidueMaxHeightDeg` | double | 0.05 | deg | — | src/measure/staff/rest/rest_candidates.cpp:26 | 谱线残留横条的高度上限（deg 倍数）；`mergeable` 取 `max(1 行, 0.05·deg)`：1 行是 bbox 最小整数行数/光栅量化机械底（deg<20 时 0.05·deg<1px，否则 1px 残条永不判残），deg≥20 逐位不变。 |
| `kLineSnap` | double | 0.3 | — | — | src/measure/staff/rest/rest_candidates.cpp:222 | 休止：谱线Snap |
| `kTemplateOverlapBlockMin` | double | 0.25 | — | — | src/measure/staff/rest/rest_decision.hpp:179 | 模板重叠块下限；---- 模板候选合并 guard：同位置同类型替换、重叠阻断、16/32 钩组压制 ---- |
| `kSamePlaceCenterFraction` | double | 0.5 | ratio | — | src/measure/staff/rest/rest_decision.hpp:180 | SamePlace中心比例；---- 模板候选合并 guard：同位置同类型替换、重叠阻断、16/32 钩组压制 ---- |
| `kContentBoxMinWidthFraction` | double | 0.2 | ratio | — | src/measure/staff/rest/rest_decision.hpp:228 | 内容Box最小宽度比例；---- 整小节休止：全休止、居中、独一、无 TAB 内容；缺内容框回退裁片中心并记诊断证据 ---- |
| `kFullBarCenterToleranceFraction` | double | 0.1 | ratio | — | src/measure/staff/rest/rest_decision.hpp:229 | Full小节中心Tolerance比例；---- 整小节休止：全休止、居中、独一、无 TAB 内容；缺内容框回退裁片中心并记诊断证据 ---- |
| `kMultiRestBarWidthFraction` | double | 0.5 | ratio | — | src/measure/staff/rest/rest_decision.hpp:78 | Multi休止小节宽度比例；---- 结构法候选（全/二休止）具名 guard；失败给首个未过 guard 的 rule/reason/evidence ---- |
| `kMultiRestBarMaxHeightDeg` | double | 2.5 | deg | — | src/measure/staff/rest/rest_decision.hpp:79 | Multi休止小节最大高度角度；---- 结构法候选（全/二休止）具名 guard；失败给首个未过 guard 的 rule/reason/evidence ---- |
| `kDotNoiseMaxDeg` | double | 0.25 | deg | — | src/measure/staff/rest/rest_decision.hpp:80 | 附点噪声最大角度；---- 结构法候选（全/二休止）具名 guard；失败给首个未过 guard 的 rule/reason/evidence ---- |
| `kResponseMargin` | double | 0.0001 | score | — | src/measure/staff/rest/rest_template_match.cpp:236 | Response余量；响应图是 SIMD 近似（整数和只差浮点累加误差），只用来筛掉不可能过的 x； 真正决定 hit 的位置仍用精确 score_at 复算，保证与旧实现逐位一致。 |

## 18. 横梁（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kStaffLineEdgeTolPx` | double | 1.0 | px | — | src/measure/staff/beam/band.cpp:20 | 谱表谱线边缘容差px；谱线竖向光栅在二值图里约 1–2px；梁与谱线贴在一起时 dark_runs_y 会把这段并进 run， 厚度多出 1–2px 而被过厚闸拒。 |
| `kPeak` | float | 0.55 | — | — | src/measure/staff/beam/scan.cpp:42 | 横梁：峰 |
| `kValley` | float | 0.72 | — | — | src/measure/staff/beam/scan.cpp:43 | 横梁：谷 |

## 19. 记号/连线（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kMaxCenterDyDeg` | double | 0.3 | deg | — | src/measure/staff/marks/connector_scan.cpp:32 | 同音高：\|cy 差\| 上限 |
| `kMinChordDxDeg` | double | 0.2 | deg | — | src/measure/staff/marks/connector_scan.cpp:33 | 同和弦：cx 差 <= 该值不算一对 |
| `kRoiPadYDeg` | double | 5.0 | deg | — | src/measure/staff/marks/connector_scan.cpp:34 | ROI 纵向余量（含低音弧底） |
| `kMinFillRatio` | double | 0.45 | ratio | — | src/measure/staff/marks/dot_scan.cpp:19 | 最小填充率比例；圆点填充率下限：实心点（含抗锯齿）墨面积约占 bbox 的 0.55–0.80；空心小环/标点 只有轮廓，fill 明显低于 0.45。 |
| `kMinDotHeadSizeRatio` | double | 0.25 | ratio | — | src/measure/staff/marks/dot_scan.cpp:54 | 最小附点Head尺寸比例；附点相对符头的尺寸下限（自 writers 二次判定下沉）：真附点宽约 0.29–0.45 倍符头宽、 高约 0.35–0.50 倍；梁边碎屑 3×4/3×5px 只有约 0.14–0.19 倍宽，绝对 deg 尺寸带挡不住。 |
| `kExpandPx` | int | 1 | px | — | src/measure/staff/marks/geometry.hpp:21 | Expandpx；符干/符尾/横梁框统一外扩的像素数：覆盖抗锯齿墨边与 1px 取整余量。 |

## 20. 符号装配（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kBayThicknessMinDeg` | double | 0.18 | deg | — | src/measure/staff/symbols/flag_bays.cpp:207 | Bay厚度最小角度；白区厚度按 deg 归一：真符尾钩间白区实测约 0.33–0.42deg（P deg17 与 deg30 一致）。 |
| `kBayThicknessMaxDeg` | double | 0.6 | deg | — | src/measure/staff/symbols/flag_bays.cpp:208 | Bay厚度最大角度；白区厚度按 deg 归一：真符尾钩间白区实测约 0.33–0.42deg（P deg17 与 deg30 一致）。 |
| `kMinInkAreaDeg2` | double | 0.042 | deg² | — | src/measure/staff/symbols/flag_internal.hpp:15 | 12px |
| `kMinGroupAreaDeg2` | double | 0.028 | deg² | — | src/measure/staff/symbols/flag_internal.hpp:16 | 8px |
| `kMinBoxDeg` | double | 0.24 | deg | — | src/measure/staff/symbols/flag_internal.hpp:17 | 4px |
| `kBayMaxThicknessDeg` | double | 0.18 | deg | — | src/measure/staff/symbols/flag_internal.hpp:18 | 3px |
| `kMinBarrierThicknessDeg` | double | 0.06 | deg | — | src/measure/staff/symbols/flag_internal.hpp:19 | 1px |
| `kFlagMinAreaDeg2` | double | 0.015 | deg² | — | src/measure/staff/symbols/flag_scan.cpp:108 | 符尾最小面积Deg2；面积阈值必须按 deg^2 归一（M-74：原 0.10*deg 是长度当面积）。 |
| `kTopEdgeBandDeg` | double | 3.3 | deg | — | src/measure/staff/symbols/heads.cpp:46 | 顶部边缘带角度；顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过 kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。 |
| `kTopEdgeAboveStaffMarginDeg` | double | 0.25 | deg | — | src/measure/staff/symbols/heads.cpp:47 | 顶部边缘Above谱表余量角度；顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过 kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。 |
| `kTopEdgeMaxHeightDeg` | double | 0.8 | deg | — | src/measure/staff/symbols/heads.cpp:48 | 顶部边缘最大高度角度；顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过 kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。 |
| `kTopEdgeMinAspect` | double | 1.3 | ratio | — | src/measure/staff/symbols/heads.cpp:49 | 顶部边缘最小长宽比；顶缘梁残片几何（deg 单位）：候选在谱表上方、框顶落在裁片顶边界带内（距裁片顶 y=0 不超过 kTopEdgeBandDeg），且是贴顶扁条（高<0.80deg、宽高比>1.30）。 |
| `kRefineMinAreaDeg2` | double | 0.028 | deg² | — | src/measure/staff/symbols/staff_symbols_extra.cpp:113 | Refine最小面积Deg2；面积阈值按 deg^2 归一（M-74：原固定 8px^2；0.028deg^2 在 deg≈17 时≈8px^2）。 |
| `kHollowMinWidthDeg` | double | 1.05 | deg | — | src/measure/staff/symbols/staff_symbols_extra.cpp:22 | 空心最小宽度角度；空心符头实测墨环宽度区间（deg）：现有 P/V 真实二分/全音符最小 1.12、最大 2.05； 高音八分音符的符尾湾（符干+符尾围出的竖长白隙）虽能过空心模板与洞闸，但剥掉谱线后 墨环宽只有 0.92–0.95（宽/高 0.76–0.83），不是符头。 |
| `kHollowMaxWidthDeg` | double | 2.05 | deg | — | src/measure/staff/symbols/staff_symbols_extra.cpp:23 | 空心最大宽度角度；空心符头实测墨环宽度区间（deg）：现有 P/V 真实二分/全音符最小 1.12、最大 2.05； 高音八分音符的符尾湾（符干+符尾围出的竖长白隙）虽能过空心模板与洞闸，但剥掉谱线后 墨环宽只有 0.92–0.95（宽/高 0.76–0.83），不是符头。 |

## 21. 其他 staff（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kCrossMaxSpanDeg` | double | 20.0 | deg | — | src/measure/staff/cross_measure.cpp:25 | 跨两格的弧跨度大于单格 max_span |
| `kAdjacencyTolPx` | int | 2 | px | — | src/measure/staff/cross_measure.cpp:26 | 相邻格左右边界允许的像素重叠/间隙下限 |
| `kAdjacencyTolDeg` | double | 1.2 | deg | — | src/measure/staff/cross_measure.cpp:27 | 像素间隙上限（deg）；skeleton 的 measure box 间有栏距 |
| `kMaxLineShiftPx` | int | 8 | px | — | src/measure/staff/cross_measure.cpp:28 | 两格谱线纵向错位的绝对下限 |
| `kMaxLineShiftDeg` | double | 4.0 | deg | — | src/measure/staff/cross_measure.cpp:29 | 谱线纵向错位上限（deg） |

## 22. TAB（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kMinGraySpan` | int | 8 | — | — | src/measure/tab/digits/band.cpp:14 | 最小Gray跨度；TAB 数字块的弦带准备：弦距估计 + 裁片自身二值化 + 连通域。 |
| `kBlockAspectMin` | double | 0.2 | ratio | — | src/measure/tab/digits/candidates.cpp:28 | 块长宽比下限；尺寸带的 deg 字段本身就是“TAB 弦距的倍数”，P/V 共用。 |
| `kBlockAspectMax` | double | 1.6 | ratio | — | src/measure/tab/digits/candidates.cpp:29 | 块长宽比上限；尺寸带的 deg 字段本身就是“TAB 弦距的倍数”，P/V 共用。 |
| `kMuteOverDigitMarginMin` | double | 0.1 | score | — | src/measure/tab/tab_glyphs.hpp:28 | MuteOver数字余量下限；X 相对最佳数字的最小领先分：P/V 实测（16 个真 X、4215 个数字分量）X-数字分差 真 X 为 0.192–0.250、数字最高 -0.130；取 0.10 落在间隔内，两侧各留 ≥0.09 余量。 |
| `kParenMinHeightDeg` | double | 0.8 | deg | — | src/measure/tab/tab_shapes.cpp:11 | Paren最小高度角度；括号判据：统一一套 deg 包络，不按 P/V 切换；括号应窄而高。 |
| `kParenMaxHeightDeg` | double | 1.6 | deg | — | src/measure/tab/tab_shapes.cpp:12 | Paren最大高度角度；括号判据：统一一套 deg 包络，不按 P/V 切换；括号应窄而高。 |
| `kParenMaxWidthDeg` | double | 0.35 | deg | — | src/measure/tab/tab_shapes.cpp:13 | Paren最大宽度角度；括号判据：统一一套 deg 包络，不按 P/V 切换；括号应窄而高。 |
| `kParenMaxColumnInkRatio` | double | 0.92 | ratio | — | src/measure/tab/tab_shapes.cpp:15 | Paren最大列墨迹比例；括号是弧线，没有贯穿全高的竖笔；品数字 "1" 是竖笔（单列墨迹高度≈全高）。 |
| `kEdgeBandPx` | int | 2 | px | — | src/measure/tab/tab_slides.cpp:232 | TAB：边缘带px |
| `kEdgeTouchPx` | int | 2 | px | — | src/measure/tab/tab_slides.cpp:269 | 边缘Touchpx；(block_index, side) → 该侧最长的一条；同长保留先出现者（Hough 顺序确定）。 |
| `kMinGraySpan` | int | 8 | — | — | src/measure/tab/tab_slides.cpp:30 | 最小Gray跨度；弦距）； - 角度 20°–75°、长度 ≥0.5 弦距；线段外接框与某数字块重叠 > self_overlap 视为数字笔画剔除； - 关联数字块：中心 \|dy\| ≤1.5 弦距、水平间隙 ≤1.2 弦距，取间隙最小者； - 从左到右看 y 变小=up；s… |
| `kHoughMinLengthRatio` | double | 0.3 | ratio | — | src/measure/tab/tab_slides.cpp:34 | Hough最小长度比例；Hough 的 minLineLength 只是“检测辅助”下限：滑音线常被一串横向弦线截断成两段， 用 0.5 弦距当 Hough 下限会漏（实测 old_man_and_sea cell 11 `8` 右侧的 `\` 就漏）， 真正的 0.5 弦距长度闸… |
| `kMinHoughVotes` | int | 8 | count | — | src/measure/tab/tab_slides.cpp:35 | 最小HoughVotes；Hough 的 minLineLength 只是“检测辅助”下限：滑音线常被一串横向弦线截断成两段， 用 0.5 弦距当 Hough 下限会漏（实测 old_man_and_sea cell 11 `8` 右侧的 `\` 就漏）， 真正的 0.5 弦距长度闸… |
| `kInkTrackHalfWidthDeg` | double | 0.18 | deg | — | src/measure/tab/tab_slides.cpp:37 | 墨迹Track半宽度角度；沿 Hough 线回采墨迹折线时，在预测 y 上下搜索的半宽（弦距）。 |

## 23. 审计（constexpr）

| 参数 | 类型 | 默认值 | 单位 | 配置键 | 来源 | 说明 |
|---|---|---|---|---|---|---|
| `kBorderMarginDeg` | double | 0.1 | deg | — | src/measure/audit/internal.hpp:22 | 图像边界硬 mask 宽度（deg 归一化） |
| `kSoftLineBandPx` | double | 2.0 | px | — | src/measure/audit/internal.hpp:23 | 线中心两侧软带半径（降权，不删除） |
| `kContentZoneStaffDeg` | double | 1.6 | deg | — | src/measure/audit/internal.hpp:24 | 谱表上下扩展：有效字形行区带 |
| `kContentZoneTabDeg` | double | 1.5 | deg | — | src/measure/audit/internal.hpp:25 | TAB 行区上下扩展（有效字形行区带） |
| `kBeamMaskPadDeg` | double | 0.1 | deg | — | src/measure/audit/internal.hpp:27 | 横梁Mask外扩角度；beam 形状 mask 的膨胀 = 线宽比例（替代固定 px pad/尾部延长）。 |
| `kMaskSuspiciousSymbolRatio` | double | 0.6 | ratio | — | src/measure/audit/internal.hpp:29 | MaskSuspiciousSymbol比例；mask 覆盖异常阈值（发给 mask_blindspot）。 |
| `kMaskSuspiciousTotalRatio` | double | 0.9 | ratio | — | src/measure/audit/internal.hpp:30 | MaskSuspicious总比例；mask 覆盖异常阈值（发给 mask_blindspot）。 |

## 24. 休止类型表（RestThresholds::types）

`include/aiaomr/measure/api.hpp:578`，7 行 `RestTypeSpec`，字段顺序如下（单位：deg / deg² / 比例 / count）：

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
| kNeighborX | {-1, 0, 1, -1, 1, -1, 0, 1} | — | src/measure/internal/image.cpp:54 | 8 邻域 x 偏移表（算法定义） |
| kNeighborY | {-1, -1, -1, 0, 0, 1, 1, 1} | — | src/measure/internal/image.cpp:55 | 8 邻域 y 偏移表（算法定义） |
| kMaxCoarsePeaks | 64 | count | src/measure/staff/head/scan.cpp:113 | 符头粗筛候选峰值上限（性能限制） |
| kStaffLineCount | 5 | count | src/measure/staff/rest/rests.cpp:25 | 五线谱固定 5 条谱线（格式不变量） |
| kNoEvidence | static_cast<std::size_t>(-1) | — | src/measure/staff/symbols/heads.cpp:41 | 证据下标哨兵值 |
| kPi | 3.14159265358979323846 | — | src/measure/staff/symbols/stem_scan.cpp:20 | 圆周率常量（数学常量） |
| kMaxGlyphsPerBlock | 2 | — | src/measure/tab/digits/blocks.cpp:18 | TAB 数字块最多 2 字形（记谱表示上限） |
| kCanonicalWidth | 16 | — | src/measure/tab/tab_glyphs.cpp:33 | 字形归一化画布 16×24（表示格式） |
| kCanonicalHeight | 24 | — | src/measure/tab/tab_glyphs.cpp:34 | 字形归一化画布 16×24（表示格式） |
| kCanvasPixels | static_cast<std::size_t>(kCanonicalWidth) * static_cast<std::size_t>(kCanonicalHeight) | — | src/measure/tab/tab_glyphs.cpp:35 | 字形画布像素数 = 宽×高（表示格式） |
| kSoftLevels | 63.0 | — | src/measure/tab/tab_glyphs.cpp:38 | 软模板 6-bit 量化满量程 63（表示格式） |
| kGlyphClassCount | 11 | count | src/measure/tab/tab_glyphs.hpp:24 | TAB 字形类别数 11（表示格式） |
| kMuteLabel | 10 | — | src/measure/tab/tab_glyphs.hpp:25 | TAB 闷音标签 10（表示格式） |
| kGlyphCanvasWidth | 16 | — | src/measure/tab/tab_glyphs.hpp:4 | TAB 字形画布 16×24（表示格式） |
| kGlyphCanvasHeight | 24 | — | src/measure/tab/tab_glyphs.hpp:5 | TAB 字形画布 16×24（表示格式） |
