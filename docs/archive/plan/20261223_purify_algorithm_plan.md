# 净化算法层优化计划（2026-12-23）

状态：待执行。范围：`src/purify/**`，优先零语义或可证明等价；不改 `include/` 公共 API、不改判定阈值。
前序已完成：
`a7d804a` read_rests 上界裁剪、`14f0255` V tint/ink_bounds、`9c22c68` V 拼接页图/mask、
`2fe1266` V 行匹配 NCC 行统计。本文只讨论**下一步的净化层算法/数据流优化**。

## 0. 现状与目标

最新交替 A/B（原始 `02e4661` → HEAD `2fe1266`，11 单元，3 reps）：
total 21,409→19,513 ms（−8.9%），purify 8,867→7,572 ms（−14.6%）。
当前 purify 占约 38.8%，仍是第一大阶段：V 约 5.70 s，P 约 1.87 s。
V 内部粗分：prepare 约 2.4 s、stitch 约 1.7 s（估）、append 约 0.77 s；P 内部：
stream_clean 约 1.6 s、layout 约 0.29 s。

目标：在不降低任何 11 单元输出质量、不改变 warning/decision 语义的前提下，把 purify
再降低 **15%～25%**（约 1.1～1.9 s），并以完整 purify dump 与 GP5 哈希作硬验收。
本计划优先做“减少重复扫描/重复检测”的融合改动；真正的搜索策略替换（NCC/角度）单独做实验，
必须先拿分布或评估证据，不与融合改动混在一起。

## 1. 原则与统一验收

1. 一次只改一件事，单独提交；每项先临时插桩确认分段收益，再改生产代码。
2. 默认 gate：11 单元 `--until purify --dump --dump-level full` 前后全部文件逐字节一致
   （仅允许 `purify/report.json.duration_ms` 不同）；10 个 write 单元 GP5 SHA 对齐
   `build/tmp/perf_baseline_02e4661/gp5_hashes.json`；必要时补 stay 的 measure dump。
3. 行为变化（若确需）单独列出并取得同意，不能混进“零语义优化”。
4. 计时：同 binary/同窗口 base/opt 交替，3 reps 中位；同时看 CLI `purify` 与相关子项；
   不拿不同轮绝对 ms 直接相加。
5. 门禁：8 个 C++ 测试、pytest 82、health 7/7、format/diff check；不改阈值则不动 px/C4 预算；
   行号变化只允许 `calibration_registry.py --build` 重建，不手改 registry。
6. 不引入新线程池、不加 fallback、不新增防御分支、不扩大测试面。若某项收益 <1.5% 且风险不低，
   记录后放弃，不凑提交。
7. 估计收益只是排序依据，最终以实测为准；低于目标的项不硬留。

## 2. P0：V 共享帧分析（最高收益，先做）

**现状。** `prepare_frames` 对每帧依次做：拷贝/降采样 → `detect_ui_mask`（缩到 1536，建灰度与
RGB 行列统计）→ `whiten_masked` → `wipe_tint_overlays`（整帧 chroma 直方图/candidate）→
`find_content_box`（整帧 `to_gray` 再缩到 2048 + Otsu/投影）→ `ink_bounds`（裁后整帧投影）。
5 个 V 单元当前 prepare ≈2.4 s：tint 0.78、ui_mask 0.58、content_box 0.41、ink_bounds 0.24、
whiten 0.11、copy 0.15。多份整帧扫描彼此不复用，是剩余最大块。

**算法/数据流改法。**
- 在 `frame_prepare`/`clean_frame_ui` 内引入临时 `FrameAnalysis`（内部 struct，不下沉 API）：
  一次生成 RGB 缩略图（用于 UI 行/列统计）与灰度缩略图（用于内容框/墨迹边界），并保留
  行/列墨迹投影；UI mask、content box、ink_bounds 尽量消费同一份数据。
- 分两步落地：P0a 先让 `detect_ui_mask` 与 `find_content_box` 复用同一缩略图/灰度统计，
  保持各自窗口与阈值公式不变（注意两者目前分别用 1536/2048，需先验证同图尺寸下的边界等价性）；
  P0b 再把 tint 候选定位接到缩略图/行投影预筛：当前 5 个 V 单元所有帧都有 tint 像素，不能整帧
  跳过，但可利用缩略图的色偏行/列定位到候选带，只对候选带做全分辨率 chroma 精确判定，
  无候选带直接跳过。候选带必须用保守上界（块最大 chroma），不能引入漏检。
- 复用必须限定为“只读派生数据”；flatten/clean 改写像素的步骤仍按原顺序执行，任何在
  tint/wipe 之后计算的统计必须重新取。

**验收。** 11 单元 purify dump（含 page PNG）逐字节一致；V prepare 计时至少 −25%，目标 −35%
（约 −0.6～−0.8 s）；若某个子项边界出现像素级差异，立即拆出回退，不扩大到 UI 阈值改动。

**风险。** 缩略图尺寸/缩放域变化可能改变 UI mask 或内容框 1px 边界；因此先做同尺寸复用，
再做尺寸/窗口统一。风险点集中在 `detect_ui_mask`、`find_content_box` 的投影与 p25/Otsu；
每次只动一项并跑 11 单元全量哈希。

## 3. P1：V stitch 行匹配的搜索与复用

**现状。** 逐行 stats 预计算已把内容/号行 NCC 的重复扫描降下来，但每个 `match_row_bands`
仍对 13 个 shift × 多段计算像素点积；V stitch 临时 profile 中 `match_row_bands` 约 945 ms /
415 次（优化前）。`row_content_ncc_impl` 与 `row_number_ncc_impl` 是 stitch 内最大算法子项；
构建/去重阶段还会重复比较相邻带。

**改法（按风险从低到高拆实验）。**
- P1a 重复 pair 计数：临时记录 `(frame,band)` 匹配键，确认 build 与 dedupe 是否重复调用；
  若重复率明显，增加 per-stitch 的 `RowMatch` 缓存（键必须含 band 内容版本/allow_staff_line_gap），
  只缓存纯函数结果，不改变调用顺序。
- P1b 搜索范围：先统计真实 best shift 的分布（0/±1/±2 的占比），再评估粗到细搜索：
  先 `0, ±2, ±4, ±6`，再在最佳附近补 ±1；或利用 staff line centers 先估 shift 再小范围 NCC。
  这种改动会改变边界歧义时的选择，必须单独评估，不能直接并入 P1a。
- P1c 帧级预对齐：先估计帧间纵向偏移，再限制每条带 shift 范围；若每带偏移分布不稳定则放弃。

**验收。** P1a 零语义，dump/GP5 必须一致，目标 stitch −5%～10%；P1b/P1c 先做离线统计与
held-out 对比，只有准确率不降且 11 单元结构与 GP5 稳定才提交；不为了快而缩 `kMaxRowShift`
或改 NCC 阈值。

## 4. P2：复用系统带几何与内容框结果

**现状。** V 在 stitch 阶段已抽出系统带（`extract_bands`，约 315 ms/5 V 单元）并带有
`SystemBand/SystemOrigin`；但 `apply_system_layout` 又对拼好的页重新做 `detect_page_systems`，
layout 合计约 466 ms（V 177 + P 289）。`append_stitched_pages`/`finalize_page` 还会对每页
做一次 `find_content_box`（P+V 共约 921 ms），与 prepare 阶段的内容框扫描无复用。

**改法。** 
- P2a V layout：把 stitch 的 band y/线位经页面拼接、切页、缩放、内容框裁剪映射后，直接作为
  `apply_system_layout` 的系统几何种子，只对未覆盖/合并/残带做校验，不整页重检测。必须保持
  systems 数量、顺序、band/core、warning 与 systems.json 一致；先对 5 个 V 单元做 dump 对比。
- P2b 内容框：stitch page 的 `append_stitched_pages` 已知来源 band 的纵向范围，内容框可先由
  band 范围推导，再由 `find_content_box` 仅验证/修正；或在 prepare 缓存每帧内容框，page 只需
  合并。任何简化都要以实际像素裁剪结果不变为前提；若 1px 边界变化，单独列出并评估。
- P2c 共享灰度：`PreparedFrames` 考虑保留一张缩小灰度（或 stitch 所需缩略图），供
  `extract_bands` 使用，避免每帧重复 `to_gray`；注意内存峰值和 clean 后像素一致性。

**验收。** P2a 期望 layout −30%～50%（约 0.15～0.25 s），P2b 期望内容框合计 −25%～40%
（约 0.25～0.4 s）；都必须通过 full purify dump 与 GP5 哈希。若 systems 顺序/band 有任何差异，
先停在分析，不提交。

## 5. P3：P 页面几何与去斜搜索

**现状。** P 侧 purify 约 1.87 s：`process_clean_page` 约 1.6 s，其中 finalize/content_box 约
466 ms、deskew estimate 约 308 ms、geometry 约 308 ms、resize 约 290 ms、orient 约 202 ms；
layout 约 289 ms。P 页面少但单页大，适合做“多阈值/多角度一遍扫描”的算法优化。

**改法。**
- P3a `measure_page_geometry`：当前最多 5 个阈值逐次整页扫描（失败再半尺寸重试）。先统计
  实际页面在哪个阈值命中（当前早停比例），再评估：一次行扫描同时维护多个阈值的行暗 run；
  或先用更便宜/threshold-independent 的行投影判定，失败才回退完整多阈值。保持 5 阈值顺序与
  结果完全一致是首要约束。
- P3b `estimate_skew_deg`：当前 121 个粗角度 + 22 个精修。先收集真实页面的 angle/score 分布，
  评估粗到细（步长 0.5→0.125）或更小缩略图；只有角度误差与旋转后内容边界不退化才改。
- P3c 共享几何：`orient/geometry/deskew/finalize/layout` 之间复用灰度与缩略图；先做只读统计，
  避免为了共享重排语义顺序（flatten/denoise/rotate 会改动像素）。

**验收。** P 侧 purify 目标 −15%～25%（约 0.3～0.5 s）；P 的页面像素/内容框/deskew 结果必须
与基线一致；若改变角度或阈值命中，单独提交并附分布与失败样本，不算零语义优化。

## 6. 执行顺序与里程碑

1. **M0**：对当前 purify 重新做一次细粒度插桩（现有 profile 是 tint/stitch 改动之前），
   确认 P0 各子项与 P3 的当前耗时；保存前后对照到 `build/tmp/purify_perf_next/`。
2. **M1（P0）**：V 共享帧分析；先同尺寸复用，再 tint 候选带预筛；每次 11 单元全量哈希。
3. **M2（P1a）**：统计重复 pair、必要时加 match 缓存；P1b 做离线 shift 分布，后决定。
4. **M3（P2）**：先 P2a V layout seed，后 P2b 内容框；每项单独提交。
5. **M4（P3）**：P 多阈值/角度搜索；先统计分布，再动代码。
6. 全部完成后做一次 11 单元完整 `--until write` A/B 与阶段汇总，更新报告；未达标项记录并撤掉。

## 7. 不做与保留

- 不改 UI mask 的 1536、内容框的 2048、NCC 的 `kMaxRowShift`/`kSegmentRows`、P 几何阈值、
  去斜 min/max 角度来“凑时间”。
- 不做跨帧/跨页并行作为默认方案；如算法优化后仍不达标，再单独做线程矩阵实验（需测 CPU/墙钟、
  内存峰值与输出顺序，参考 staff S2 的 NO-GO 教训）。
- 不把 `purify` 的结果下沉给 skeleton/measure；层间只走已有 public API。
- 不新增兼容 fallback、不扩测试；性能改动的等价性优先用现有 11 单元 dump/GP5 与已有测试证明。
