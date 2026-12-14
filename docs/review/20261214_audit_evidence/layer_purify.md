# purify 层只读审计（2026-12-14）

范围：`src/purify/**` + `include/aiaomr/purify/api.hpp`。基线：88 个生产文件 / 10,978 行；21 个测试文件 / 2,908 行 / 86 个 `TEST_CASE`。
方法：全部生产 `.cpp` 已通读，关键结论均回读当前源码；测试仅抽查（未逐行审）；未构建、未跑测试、未看图像样本、未做实测计时（性能收益为复杂度估算）。
契约/doc 已核对：`docs/spec/purify_spec.md`、`purify_system_contract_spec.md`、`outline.md`、`AGENTS.md`；旧结论凡与当前代码不符的列在 §7。

## 1. 数据流、职责、单位与关键不变量

```
api.cpp purify(span)
 ├─ P  → p_flow.cpp: orient→measure_page_geometry(→scale)→denoise→deskew→finalize_page
 ├─ V  → video_flow.cpp: prepare_frames(ui_mask/clean_frame_ui)→stitch_plan(stitch_video_frames)
 │        ├─ system_stitch: stitch/system.cpp → ordered(band.cpp/pages.cpp/sequence.cpp/merge.cpp/dedupe) 或 row(system_rows+row/*)
 │        └─ 否则: order_and_dedupe→stitch_sequence（整帧）
 ├─ S  → scroll_flow.cpp: ui_mask→scroll_content_rect→切段→order_and_dedupe(reorder=false)→stitch_sequence
 └─ 统一: apply_system_layout（apply/layout/restack）→ report/dump
```
- 输入尺度：V/S 在 `api.cpp:132-185` 用 `estimate_staff_spacing_px` 估计 deg 后缩放；P 在 `p_flow.cpp:179-238` 用 `measure_page_geometry` 实测。**两套估计器互相独立**（见 P2-5）。
- 单位：页面坐标 px（x 右 y 下，`[x0,y0,x1,y1)`）；`ScoreSystem.deg` = staff 线距 px（仅 TAB 时 `弦距/1.5`、`deg_estimated=true`，`layout.cpp:128-142`）；`merge_confidence`/`layout`/`overlap` 为 0..1 ratio；`PurifyScaleEvent.estimated_deg/target_deg` 名为 deg 实为线距 px，且 V/S 是“预降采样后像素”口径（`api.cpp:111-132`；但 `api.cpp:24` 注释写“原图像素”）。
- 不变量：页面坐标即 image 坐标（裁白边后不单独记 content box，`page_finalize.cpp:269-306`）；`systems` 按 `(page, band.y0)` 升序、`index` 跨页 1..N（`apply.cpp:84-88,167-175`）；band/core 几何见契约 §2。**能被破坏的几处**：band 被 `previous_band_y1` 下压时可能不包含 core（`layout.cpp:182-188`，见 P3-6）；S/整帧路径页切分只保护 `system_origins`（P1-5）；`merged_from` 区间与实际裁剪不一致（P2-9）。

## 2. 分级问题表

### P1 — 高风险（正确性/契约/会静默降级）

| ID | 位置 | 问题与证据 | 影响 |
|---|---|---|---|
| P1-1 | `scroll_flow.cpp:79-126` → `page_finalize.cpp:437-464`，`api.hpp:84-85` | S 流程把 `segment_ids`（0..k-1）当 `source_map` 传给 `append_stitched_pages`，`page.source_frames` 得到的是**段号**不是输入帧号；`source_id` 用 `options.source_ids[段号]`，单图多页时第 2 页起回退成 `segment_001…`，多帧 S 时各帧都映射到第 0 个文件名。`dropped_frames += ordered.dropped_frames`（`scroll_flow.cpp:123`）也把“段去重”当“丢帧”。 | S 页 provenance 失真；assessment 无 S 语料（`assessment/` 仅 P/V）与单测，当前无门发现；按 `api.hpp` 契约 `source_frames` 应为输入帧索引。 |
| P1-2 | `pages.cpp:117-130` vs `band.cpp:112-128,232-244`，`pages.cpp:79-83` | cut-plan 用**所有带 gap 的中位数**估算页高（`cut_policy.band_gap_px`），实际渲染 `append_band` 用**逐带** `page_band_gap`（依赖线距、band 高、上一条留白）；且 cut-plan 路径 `allow_page_break=false`（`pages.cpp:83`）跳过页高保护。 | 只要某些带实际 gap > 中位数，渲染页高可超过 `max_stitch_height`；页面无 seams 时只能整页缩放（降质 + `page_scaled`）或触发切页。注释 `pages.cpp:118` 声称“必须同一个值”但未做到。缺不同线距/带高混合的回归用例。 |
| P1-3 | `row_geometry.cpp:218-224,235` vs `system_rows.cpp:80-83` | 帧顶 partial 允许 `staff_lines` 0–3（`system_rows.cpp:82`），但合并要求 `upper_staff_target = min(size, 5-lower.staff_lines)` 且 `upper_staff.size() >= 4`；当 lower 有 2–3 根五线时 target≤3，**永远被 `>=4` 拒绝**；lower=0/1 才可能合并。 | 常见的“帧顶露出 2–3 根五线 + TAB”残行无法走 `row_partial_merged`，只能 unmerged/丢行；这类输入正是行模式目标场景。无 partial 合并单测。 |
| P1-4 | `pipeline_stages.cpp:68-74`、`options.hpp:49`、`options.cpp:137-139` vs `configs/purify.toml:22` | CLI 总是用 `--stitch-domain` 的默认值 `ordered_sequence` 覆盖 `options.stitch_domain`，所以配置文件里的 `[purify.stitch] stitch_domain` 在 CLI 链路**永不生效**（`load_options` 的 config 单测只测了独立调用）。 | 配置键静默失效；同时 `api.hpp:157-164` 仍写“行模式默认开、会自动检测已有序输入回旧路径”，而实际分派纯由 `stitch_domain==kVideoRow`（`system.cpp:93-97`）决定，照文档默认构造 options 不会进行模式。 |
| P1-5 | `page_finalize.cpp:161-191`；`band.cpp:279-285` | 页切分“禁止切进 band”的硬约束只遍历 `page.system_origins`，而 origins 只在 `ref.merging()` 时产生；S 与整帧 V（`stitch.cpp:210` seams）在系统识别之前切页，seam 可能落在系统内部，页边界可把一条系统切成两半。 | S/回退路径“页边界只在系统之间”不成立；S 无评估语料、无切页单测。 |
| P1-6 | `page_finalize.cpp:469-483`、`evidence/serialize.cpp:80-99`、`api.hpp:119-121` | `report.degraded` 只在 `append_stitched_pages` 里计算，该函数只被 V/S 调用（`video_flow.cpp:37`、`scroll_flow.cpp:126`），**P 路径恒为 false**；`to_json` 不序列化 `degraded`；全仓无 CLI/python 消费方（grep 仅 purify 与单测）。另外 `degraded && evaluation_mode` 时无论原因都补发 `ui_cover_degraded`（`page_finalize.cpp:478-481`），单纯 `page_scale_degraded` 也会误报 UI 覆盖。 | 规格 §143-145 与 API 注释承诺的“assessment 把该 unit 视为 degraded、门不静默通过”未落地；`evaluation_mode` 降级门实际不存在。 |

### P2 — 中风险（算法/性能/可维护性，当前有迂回或影响面有限）

| ID | 位置 | 问题与证据 | 影响/建议 |
|---|---|---|---|
| P2-1 | `match.cpp:109-139`；`stitch.cpp:67-68`、`order.cpp:67-75` | `match_vertical(..., refine=true)` 在**全分辨率、全宽**上对最多 `2*ceil(3*scale)+1`（3000px 宽时约 49）个重叠行逐行算完整 `ncc_strip`，每个候选约 `overlap_rows × width`；S 相邻段还会被 `near_duplicate`（coarse+fine）与 `stitch_sequence` **重复调用 3 次**；`stitch_sequence` 每加一帧重算整页 `to_gray(page)`（`stitch.cpp:65`）并重新缩到 384 宽（`match.cpp:78-79`）。 | V 整帧回退/S 是明显热点（复杂度约 O(候选数×W×H) 每对）。见 §5-1/5-2。 |
| P2-2 | `p_flow.cpp:34-166`、`page_finalize.cpp:65-128,325`、`content_box.cpp:46-47` | P 每页多次全分辨率扫描：`measure_page_geometry` 5 个阈值 ×（全图+半图重试），每遍又在 `row_is_line`/带内各扫一次（约 2 次）；`estimate_line_metrics` 与 `find_content_box` 各自再 `to_gray` 整页后缩小。 | 大页 P 预处理可能占主要耗时（spec §9 目标单页 ≤2s）；可合并/先降采样。见 §5-3。 |
| P2-3 | `api.cpp:32-60,118,180,246`；`color.cpp:39-44` | 输入预降采样与 V/S 缩放都用自写 `upscale_bilinear`；降采样时是无抗锯齿双线性，且重复了 OpenCV `resize_rgb`（缩小 INTER_AREA）。 | 大图/降采样有混叠与额外拷贝；见 §5-4。 |
| P2-4 | `api.cpp:404` vs `api.cpp:149-155,178-180`；spec §7.8.1（`purify_spec.md:489-491`） | `estimate_staff_spacing_px` 对 `best_gap > 30` 直接返回 0，而 V/S 下采样分支要 `estimated > max*1.2`（默认 36）；默认参数下 `target=max`、`input_downscaled` 与 `max_input_downscale` **不可达**。高分辨率 V/S（线距 31–60px）被判 unknown 而不归一。`30` 是硬编码，与 `max_staff_spacing_px` 默认值分叉。 | 仅当用户把 `max_staff_spacing_px` 调到 <25 才可能触发下采样；见 §5-5。 |
| P2-5 | `api.cpp:280-408` vs `p_flow.cpp:34-141`；`internal/input_scale.hpp:3` | 两套“staff 线距估计”：api（Otsu+阈值 clamp、最长 run≥0.20W、gap 直方图最高频、gap∈[8,30]）与 p_flow（固定 5 阈值、run≥0.25W、连续等距段 5 线组中位）；`input_scale.hpp` 注释称“供 p_flow 做 P 尺度归一化”，实际 p_flow 不用它。 | 同概念两套口径/阈值/失败语义，维护与回归分叉；`p_flow` 的 `tab_band_ratio` 算了只作诊断（`p_flow.cpp:134-138`）且未输出。 |
| P2-6 | `warnings.hpp:14`、`p_flow.cpp:245` vs `api.hpp:137-138` | 倾斜搜索始终传 `kSkewSearchDeg=15`，不读 `options.max_deskew_deg`；配置把上限调到 >15 时 15..max 的角度永远估不到（且 `deskew_skipped` 分支基于估得角度）。 | 配置语义不完整；注释“必须大于 max_deskew_deg”无任何校验。 |
| P2-7 | `row_geometry.cpp:262-285` | `lower_shift` 在 `upper_tab_count>0` 时用上帧**实际** tab 首弦位置，但“最后一根 TAB 弦位置”校验仍用全局先验 `local_staff_to_tab`（`predicted_last_tab`），二者基准不一致。 | 逐帧布局有抖动时可能误拒可合并的 partial；阈值 `kPartialSpacingToleranceDeg*staff_spacing` 会掩盖或放大。 |
| P2-8 | `system_rows.cpp:137-184`、`row_assembly.cpp:165-237`、`video_flow.cpp:36` | row mode 无条件构建完整 `assembly` JSON（fragments/authoritative/decisions/output_rows/metrics）并常驻 `report.stitch_assembly_json`，而 `dump` 只在 `--json` 时写（`dump.cpp:162-168`）；`api.hpp:116-118` 写“--dump 时写到”，未提常驻构建。 | 非 dump 运行也付 JSON 构造成本与内存；见 §5-6。 |
| P2-9 | `merge.cpp:337-338`+`sequence.cpp:198-199` vs `band.cpp:104-105,167-209`；`row_geometry.cpp:334-336` vs `row_pack.cpp:134-150` | 有序路径 `merged_from` 记录下帧 `[skip, lower_y1)`，但实际渲染下帧切片是 `[merge_skip, resolve_band_crop 的 bottom)`，`lower_y1`（`merge.cpp:258-262`）未参与裁剪；行模式记录下帧 `[0, lower_end)`，实际从 `upper_height - lower_shift` 行才开始用下帧。 | 仅 provenance/诊断不等价，但 skeleton `recover.cpp`、`systems.json`、评估按 `merged_from` 复核时范围与像素不符；测试只验了墨水覆盖（`system_merge_test.cpp:60-61`）。 |
| P2-10 | `row_assembly.cpp:32-62` vs `system_rows.cpp:22` | 行模式输出顺序实际按**内容 hash + 尺寸 + 线数**全局稳定排序，不是注释所称“首次出现的帧序”；页归属也按该序打包。无印刷号的行失去阅读顺序依赖；内容 hash 变化会改变页分配。`api.hpp:157-158` 已声明“行顺序不保证”，`system_rows.cpp:22` 注释过时。 | 评估 video_row 门已放宽页序（`cli_pages.py:99-107`），但契约/注释需统一；见 §7。 |
| P2-11 | `row_coverage.cpp:91-92,277-284`、`system_seam.cpp:224-231`、`row_model.hpp:48`、`row_geometry.cpp:330`、`order.cpp:100-187` | 死变量/死代码：`coverage_min_overlap` 计算后 `(void)`；`find_complete_info` 无调用；`lower_band_preferred` 无调用；`lower_skip` 只写不读；`order_and_dedupe` 的 `reorder=true` 分支所有生产调用都传 false（`scroll_flow.cpp:121`、`stitch_plan.cpp:78`），且无直接单测。 | 增加阅读与维护成本；`reorder` 启发式（周期谱面易错序）实际是潜在但闲置路径。 |
| P2-12 | `row_coverage.cpp:110-230`、`row_pairing.cpp:123-134,201-227`、`seam_dedupe.cpp:166-167,179-215` | 行模式/覆盖/去重存在多处 O(n²) 成对 NCC：`coverage` bottom×top 互补 + partial×authoritative；`estimate_frame_order` 全对；`build_overlap_graph` 全对 `overlap_band_count`；`dedupe_band_sequence` 对每个 ref 线性扫全部已保留行；且每次 `row_content_ncc` 都重新 `column_sample(160)` 两侧样本。 | 帧/行数上升时超线性；预计算 160 列采样、按帧序/邻域剪枝可显著降低（见 §5-7）。 |
| P2-13 | `p_flow.cpp:172-264` | P 顺序：先量线距→缩放→denoise→deskew→finalize。倾斜页在未纠斜时按“连续等距 5 线组”量线距，旋转/缩放又改变检测尺度；参数不当时先量错→错缩放。 | 算法顺序风险；应评估“估角/纠斜后再量线距”（会改 P 基线，见 §5-8）。 |

### P3 — 低风险/整洁/注释漂移

- P3-1 `config.cpp:31-67`：`load_options` 对未知键静默回退；未知键校验只在 CLI schema（`src/cli/core/config.cpp:47-59`）。直接调用公有 API 时拼错键无感；`api.hpp:218` 只说“缺键/坏类型回退”。
- P3-2 硬编码灰度阈值分散：`170` 至少 9 处（`detect/internal.hpp:20`、`band_metrics.cpp:24,52`、`row_fragments.cpp:30,116,123`、`row_geometry.cpp:85,303,389,395`、`seam_projection.cpp:15`）；`200`（`seam_dedupe.cpp:107`、`sequence.cpp:166`）；`210`（`frame_cleanup.cpp:91`、`seam_projection.cpp:18`）；`90/70/160`（`frame_cleanup.cpp:142,183`、`music_roi.cpp:33,61`、`ui.cpp:17-30`）。只有布局检测用自适应阈值（`detect.cpp:147`、`line_scan.cpp:90-111`）。
- P3-3 重复实现：barline 检测 3 份（`row_fragments.cpp:19-48`、`band_metrics.cpp:13-42`、`row_geometry.cpp:74-103`）；相邻间距中位数 6+ 份（`layout.cpp:110-125`、`band_spacing.cpp:71-86`、`seam_dedupe.cpp:27-42`、`merge.cpp:39-54`、`system_internal.hpp:48-61`、`row_geometry.cpp:21-32`、`page_finalize.cpp:114-120`）；`kTabLineGapToDeg=1.5`（`layout.cpp:19`）与 `tab_spacing_ratio=1.5`（`detect.hpp:35`）各写一份。
- P3-4 重复阈值常量：`row_model.hpp:29-31`（0.90/0.82/0.93）与 `seam_dedupe.cpp:19-25`（0.90/0.93/0.82/0.95/0.88）同名不同值；同一“缺一根 staff 线的残带”判据在有序路径用 0.95（`seam_dedupe.cpp:368`），行模式用 0.93（`row_dedupe.cpp:114`、`row_residual.cpp:110`、`row_coverage.cpp:169`）。
- P3-5 误导性告警/注释：`layout.cpp:294-298` 把 band 重叠/越界也报成 `system_band_too_short`（“no usable line spacing”）；`row_residual.cpp:347` 硬写 `[1, lower_end)`（实为 skip=0）；`row_pack.hpp:30` 写 `kBandGapPx`（实为 `band_gap_px(band_height)`）；`row_geometry.cpp:270` 注释 `kPartialMaxGapRows`（常量已改 `kPartialMaxGapDeg`）；`api.cpp:24`、`input_scale.hpp:3`、`system_rows.hpp:5-6`、`pages.cpp:118`、`system_merge_fixture.hpp:143` 均过时（另见 §7）。
- P3-6 `layout.cpp:182-188`：`band_y0 = max(0, core_y0-top_extra, previous_band_y1)` 会破坏契约 §2.3 的 `band.y0` 公式；若前一条 band 下沿越过本条 `core_y0`，可出现 `band.y0 > core.y0`（band 不含 core）或直接丢弃本条并误报“无可用线距”。紧排系统/页底残带时需回查。
- P3-7 `api.cpp:71-72`：`InputClass::kUnknown → kP` 静默回落；outline §1.2 说“由 CLI 要求 --class，不静默猜”，CLI 有守卫但公有 API 直接调用会猜。`api.cpp:252-266`：流式 `purify_append` 在 restack 报错前已把页写入 sink（错误非原子）。
- P3-8 页高/内存保护口径不一：整帧 `stitch.cpp:22` 用 `max_side*4`，系统带 `system.cpp:66` 与 `row_pack` 用 `page_max_side`；同一层两套预算。
- P3-9 选项边界被污染：`PurifyOptions` 混入输出路径 `original_png_dir`（`api.hpp:187-188`，`apply.cpp:92-112` 直接写盘）、输入文件名 `source_ids`（`api.hpp:153`）、由 profile 派生的 `declared_*`（`video/stitch_plan.cpp:22-35`）与运行模式开关；`operator==` 对它们做值比较，但缓存键/参数版本语义不清。
- P3-10 spec 漂移：§4.1 称 orient 做 EXIF 转正，`orientation.cpp:7-12` 实际只校验+转 RGB（EXIF 由 `cv::imread` 默认行为承担，`common/image.cpp:116`；`orientation.hpp:4` 自认透传）；§4.3 称内容框用“彩色→白”的检测灰度，但 `find_content_box` 用 BT.601 `to_gray`（`content_box.cpp:46-47`），`detection_gray` 只在 music ROI 用（`music_roi.cpp:15-40`）。

## 3. 耦合

1. **CLI 覆盖层配置**：`pipeline_stages.cpp:112-118` 对 P 强制 `enable_denoise=false`、`min_deskew_deg=max(cfg,2.0)`；`configs/purify.toml:12` 的 `enable_denoise=true` 对 P 无效；V 默认 `system_stitch=true` 时 `frame_prepare.cpp:46` 又跳过 denoise，使该键只对 S/非 system V 生效。类策略活在 CLI，purify 的 config 文件不能完整表达运行行为。
2. **dump/review 隐式契约**：`dump.cpp:68-71,75-101,161-175` 的颜色/kind/文件名、`systems.json` 与 `stitch_assembly.json` 的 schema 散落在 C++；python `harness_stitch.py:35,122-150,170-175` 读 assembly，并在缺失时用正则解析 warning message（`sequence.cpp:355-359`、`row_dedupe.cpp:199-203`、`row_residual.cpp:142-147`、`row_coverage.cpp:256-258`）→ **warning 文案是跨语言契约**，改字会破评估回退。`report.json` 的 `pages[].source_id/source_frames/dropped_frames` 被 `cli_pages.py:69-87,108-138` 当页语义门。
3. **对 recognition**：`profile.rows`（`apply.cpp:78-82`）、`profile.string_count`（`video/stitch_plan.cpp:23-25`）直接驱动布局/行模式；`RowKind` 走 common。方向符合分层，但 `declared_*` 通过 `PurifyOptions` 副本二次传递，属隐式数据通道。
4. **跨子域**：`stitch`↔`system` 共用 `internal/system_band.hpp` 与 `stitch/system_internal.hpp`（同时服务 system、row、system_seam 8 个 TU）；`row_assembler.hpp:82-131` 30+ 公有字段（含 diagnostic-only 状态），RowAssembler 是事实上的 god object；`stitch/system_internal.hpp` 与 `stitch/system/internal.hpp` 名称近似、职责交叠。
5. **StitchDomain 语义分散**：`system.cpp:93-97`、`band.cpp:227-229,296-298`、`pages.cpp:114-115,128-129`、`cut_plan.cpp:59`；`kScan` 在 `stitch_systems` 当 ordered 走（`system.cpp:96`），新增/组合 domain 需同时改 4 处。

## 4. 可读性

- 注释总体“写为什么”、契约引用清晰；但 `system_rows.cpp:22`、`api.hpp:157-164`、`system_rows.hpp:5-6`、`system_merge_fixture.hpp:143` 与实际分派/排序不一致，易误导后续改动（见 §7）。
- 大文件拆分已做（row_*、system/*、video/*），但 `row_assembler.hpp` 的公开面过大、阶段函数与 diagnostic 状态混在一起；`RowAssembler` 的测试缝价值高，重构时宜保留行为、收窄接口。
- 边界处大量“近似重复的常量与 helper”（§P3-2/3/4）是当前最大的可读性/漂移成本来源。

## 5. 优化清单（依据 → 收益 / 风险 / 验证）

1. **`match_vertical` refine + S 重复匹配**（`match.cpp:109-139`；`stitch.cpp:67-68`；`order.cpp:67-75`）：refine 在 49 个候选行上做全宽全高 NCC；改为行前缀和/积分图精确算，或在小列子集/半分辨率上 refine；S 段在 dedupe 与 stitch 间复用同一 `OverlapMatch`。收益：refine 是 V 回退/S 的主要热点，预计 3–20×；风险：浮点求和顺序/候选集改变会改 `rows/score`，需保 exact 或重新冻基线；验证：构造 S 长图 fixture 对比 rows/score/seams 与两跑确定性。
2. **`stitch_sequence` 增量灰度/局部匹配**（`stitch.cpp:65`；`match.cpp:78-79`）：缓存 page 灰度，只对重叠所需底部区域降采样匹配（注意 `min_rows` 依赖 `short_side`，直接裁会影响阈值）。收益：O(n²) 灰度/缩放到 O(n)；风险：中（会改匹配窗口）；验证：现有/新增 `stitch_sequence` 单测 + S 语料。
3. **P 页预处理单扫描化**（`p_flow.cpp:45-87,143-166`；`page_finalize.cpp:325`；`content_box.cpp:46-47`）：每个阈值先建一次二值 mask/行计数；`estimate_line_metrics`/`find_content_box` 先降采样 RGB 再转灰；`measure_page_geometry` 对同一行只扫一次。收益：P 大页预计 2–5×；风险：阈值/半图重试与 `page_tests` 数值可能变化；验证：`purify_systems_api_test.cpp:357-435` + P 评估回归。
4. **降采样质量与去重**（`api.cpp:32-60,118,180,246`）：用 `resize_rgb`（缩小 INTER_AREA）替换手写双线性降采样，保留手写仅用于放大或直接全用 OpenCV。收益：混叠减少、代码减少；风险：像素级 golden 变化；验证：`input_scale_events` 测试 + 视觉/评估重冻。
5. **V/S 尺度估计器统一并对齐上限**（`api.cpp:280-408`、`p_flow.cpp:34-141`、`api.cpp:404`）：合并为一份行投影 + 线组/直方图工具；`best_gap` 上限改读 `options.max_staff_spacing_px`（或允许 >30 交给下采样分支）；修 `input_scale.hpp` 注释。收益：消除两套口径、让高分辨率 V/S 可归一；风险：改变 V/S 尺度判定→需重跑 V 基线；验证：补 V/S scale-event 单测（当前只测 P，`purify_systems_api_test.cpp:357-413`）。
6. **row assembly JSON 按需构建**（`row_assembly.cpp:165-237`、`system_rows.cpp:260`）：加 `dump`/诊断开关（或 CLI 传入），默认只留 warning 摘要；评估回退已支持 warning 解析。收益：省 CPU/内存；风险：`eval_harness`/`stitch_truth` 依赖 assembly，须保持 schema 与 `--dump` 输出一致；验证：`python/aiaomr_assess/tests/test_eval_stitch.py`、`test_eval_harness.py`。
7. **行模式/去重缓存与剪枝**（`seam_dedupe.cpp:166-167`；`row_coverage.cpp:110-230`；`row_dedupe.cpp:71-148`；`sequence.cpp:363-404`）：按行预计算 160 列样本与内容 hash；`dedupe_band_sequence` 仅比较同号行/相邻帧候选；`build_overlap_graph` 只对 order 邻域调用 `overlap_band_count`。收益：17–50 帧输入下 NCC 次数可降一个量级；风险：去重/配对结果可能有边界差异；验证：现有 `system_merge_row_test`、`system_merge_page_group_test`、`system_merge_test` + 行模式语料。
8. **P 的 deskew/量尺顺序**（`p_flow.cpp:172-264`）：先做粗倾角估计/纠斜再量 5 线组，或至少在估角后用同一旋转角校正 `source_deg`。收益：倾斜扫描的缩放准确性；风险：改变 P 全量基线；验证：新增倾斜页测试（当前所有测试 `enable_deskew=false`，`purify_systems_api_test.cpp:101`、`page_finalize_scale_test.cpp:48`、`page_mask_test.cpp:77`）。
9. **小项**：`count_ink` 提供 rows-only（`color.cpp:213-234`，`stitch.cpp:148-152` 只用 rows）；`estimate_line_metrics`/`find_content_box` 共享一次降采样（P2-2）；`order_and_dedupe` 的 reorder 路径若无计划就删除并同步 `order.hpp` 注释。

## 6. 做得好的部分（重构时不要破坏）

- **确定性纪律**：无 rand、无 `unordered_*` 依赖迭代序；排序/并列规则明确；测试断言两跑稳定（`restack_test.cpp:290`、`purify_systems_api_test.cpp:229`）。
- **共享页收口**：`finalize_page`/`crop_page_to_content` 统一处理 image/mask/seams/system_origins/systems 平移与缩放，`translate_system` 被裁白边与 restack 复用；对应测试在 `page_trim_test`、`page_mask_test`、`restack_test`。`split_by_seams` 先切页后缩放、且拒绝切进 band（有序路径）的方向是对的。
- **失败语义明确**：P 测不到 5 线组直接 `kPurifyFailed`（不输出未归一化巨页）；V/S 坏帧告警跳过；`max_pages`/`max_stitch_height` 有显式上限与 warning；行模式“宁可 unmerged 不硬拼”。`errors` 与 `warnings`、`Abstain` 的分层遵守 outline。
- **系统行契约**：`ScoreSystem` 字段/单位/`deg` 口径/声明严格配对在 `purify_system_contract_spec.md` 与 `layout.cpp` 一致；`system_layout_test` 覆盖声明/推断/缺行/丢块/TAB-only/紧邻系统等 12 例；`deg` 保留 0.1（`layout.cpp:21,130-138`）稳定 diff。
- **完整度取舍与回归**：用“线数→裁切→完整小节数→小节线数→左右端覆盖”替代 `top_ink` 的取舍（`band_metrics.cpp:109-131`）有针对性回归（`system_completeness_test`、`system_merge_page_group_test`）；`page_group` 保证替换内容版本不挪页（`sequence.cpp:388-392`，有测试）。
- **cut_plan 纯函数 + 自检不变量**：`cut_plan.cpp:87-101` 校验连续覆盖与页高；`cut_plan_test` 7 例；`system_merge_*` 验证 preserve/legacy 语义。
- **证据/诊断**：schema_version、稳定的 `systems.json`/`stitch_assembly.json`、warning 带 `where` 选项、dump 不写 before/mask（符合 spec）；`dump.cpp:143-146` 只在 JSON review 叠系统标注、纯图保持轻量。
- **行模式保守性**：线距归一阈值、Hungarian 代替贪心、线网格对齐、显式 decisions/warnings（merged/covered/unmerged）与来源帧/band 审计；这是后续调参的护栏。
- **边界与规模守卫**：`effective_*` 夹取（`page_ops.cpp`）、`input_max_side` 预降采样避免二次缩放（`api.cpp:162-168`）、`stitch_height_limit`/`max_pages_exceeded`/`restack_band_overflow` 均显式告警。

## 7. 文档/契约漂移与旧结论核对（当前仍存在）

- 仍存在：`api.hpp:157-164`（行模式“默认开+自动顺序检测回旧路径”）≠ `system.cpp:93-97`（显式 domain 分派）；`system_rows.hpp:5-6`、`system_merge_fixture.hpp:143` 同源漂移。
- 仍存在：`system_rows.cpp:22`（行序按首次出现帧序）≠ `row_assembly.cpp:32-62`（内容 key 全局排序）。`api.hpp:157-158` 已是新口径，应以它为准。
- 仍存在：spec §4.1 orient 做 EXIF ≠ `orientation.cpp:7-12` 透传（当前靠 `cv::imread` 默认转正）；spec §4.3 检测灰度 ≠ `content_box.cpp:46` 的 BT.601；spec §7.8.1 称 `deg∉[8,30]→0` 与实现一致，但 `max_staff_spacing=30` 使下采样分支不可达（P2-4）。
- 仍存在：spec §3.2/契约 §4 称 V 拼接用 `detect_system_bands`（页高比例 gap）；实际 `extract_bands`/`extract_bands_structured` 都调 `detect_system_bands_by_spacing`（`system_seam.cpp:131,153`），`detect_system_bands`/`build_bands_by_gap`/`make_band`/`group_line_blocks`/`proportional_gaps` 仅测试 fixture 使用（`system_merge_fixture.hpp:184`、`system_detect_test.cpp:55,92,106,109,180`）→ **旧路径是生产死代码**（`detect.cpp:126-143`、`band_gap.cpp:17-106`），但 spec 仍称其为 V 拼接路径。
- 仍存在：`api.hpp:116-118` 说 assembly JSON “--dump 时写到”，实际 row mode 无条件构建（P2-8）。
- 已过时/已修（不要重复报）：M4 已用 `stitch_domain` 显式声明取代“按文件名/帧数猜”；P 不再依赖 recognition 页级尺度估计（`p_flow.cpp:176`）；`degraded` 单测与 `evaluation_mode` 警告在 purify 内已实现（但未接 assessment，见 P1-6）；P2.5 合并/窗口化/带状拼接均有对应测试。

## 8. 测试拓扑与未覆盖范围

- 拓扑：`tests/test_main.cpp` + `tests/api/*`（2 文件：config、systems API）+ `tests/unit/*`（13 文件）+ `system_merge_fixture.hpp`；`CMakeLists.txt:5-29` glob 递归并排除 `tests/`；无 `tests/fixtures` 目录（宏已定义）。86 个 `TEST_CASE` 集中在：`system_layout`(12)、`system_detect`(8)、`cut_plan`(7)、`system_merge_page_group`(7)、`restack`(6)、`video_trim`(5)、`config`(4)、`page_finalize_scale`(4)、`system_merge_preserve`(4)、`API systems/restack/scale`(8)，其余为 merge/prepend/trim/mask/completeness/row 小用例。质量总体好：真实失败模式（残带、缺弦、页序、贪心/替换、不变量）而非实现细节。
- 未覆盖（按风险排序）：
  1. **S/scroll_flow 全路径**：无单测、无 `assessment/S/` 语料；`stitch_sequence`、`order_and_dedupe`、`match_vertical` 无直接测试 → P1-1/P1-5/P2-1 无护栏。
  2. **deskew**：所有测试 `enable_deskew=false`；无 ±2° 恢复用例（spec §8 声称有）；无 orientation 0/90/180/270 用例。
  3. **row mode 关键阶段**：`coverage`、`plan_partial_merge`、`merge_residual_candidates`/Hungarian、`dedupe_rows` 无直接单测；`assessment/V` 4 个 unit 全是 `ordered_sequence`，row mode 无评估语料；P1-3 因此未被发现。
  4. **V/S input_scale 事件**：只有 P 事件测试（`purify_systems_api_test.cpp:357-435`）；`input_downscaled/unknown` 与 `max_input_upscale/downscale` 未测。
  5. **`mask/ui.cpp`**、`serialize.cpp::to_json`、`dump.cpp` 纯图分支、P 多页/流式页面图等价（现仅比 systems/宽度/警告，`purify_systems_api_test.cpp:198-229`）。
  6. **P1-2/P2-12 的混合线距/带高/多帧压力用例**缺失。
- 本审计未覆盖：测试源码逐行、`common`/`recognition` 内部、图像/评估语料、构建与运行验证、实际耗时测量；性能收益为代码复杂度估算。`python tools/check_layers.py` 未能运行（沙箱拒绝子进程管道），未获取工具输出。

## 9. 建议优先确认的 5 条

1. **P1-1** S 页 `source_frames/source_id` 用段号：`scroll_flow.cpp:79-126` → `page_finalize.cpp:437-464`；先补 S 最小 fixture/单测再修。
2. **P1-2** cut-plan 用中位 gap、渲染用逐带 gap：`pages.cpp:117-130` vs `band.cpp:112-128,232-244`；可能页高超限并触发整页缩放。
3. **P1-3** 行模式 partial 合并对 lower staff 2–3 根线恒拒绝：`row_geometry.cpp:218-224,235` vs `system_rows.cpp:80-83`。
4. **P1-4 + P1-6** 配置/契约静默失效：`pipeline_stages.cpp:68-74` 覆盖 `stitch_domain`；`degraded` 仅 V/S 且不序列化/无消费方（`page_finalize.cpp:469-483`、`serialize.cpp:80-99`）。
5. **P2-1** V 回退/S 的 `match_vertical` 全分辨率 refine 热点与重复匹配：`match.cpp:109-139`、`stitch.cpp:65-68`、`order.cpp:67-75`（优化前先建 S/整帧回归基线）。
