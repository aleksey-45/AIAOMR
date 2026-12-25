# skeleton 层只读审计（src/skeleton ≈10.8k 行 + include/aiaomr/skeleton/api.hpp）

> 范围：api/skeleton、system（lines/marks/printed）、meta、measure_split、header_cut、row_detect、measure_cell_rows、config、evidence/dump、tests 拓扑。
> 方法：全量通读当前源码并逐条回读行号；未改业务代码、未构建、未跑 ctest/真实语料；运行 `.venv\Scripts\python.exe tools/check_layers.py --verbose` 通过（exit 0，409 个源文件）。
> 标记说明：**当前**=仍存在；**已过时**=文档/注释与当前实现不符，不代表历史一定错过；"待实跑"=静态可证但触发频度需 P/V 语料确认。

## 1. 数据流与子模块职责

```
CLI/消费方
  └─ build_skeleton (api/build.cpp)
       ├─ 每页：to_gray → flatten_illumination → adaptive_cut            (system/preprocess.cpp)
       │        └─ collect_page_systems (api/page.cpp)
       │             ├─ purify::ScoreSystem → ConsumedSystem（默认，P3）  (page.cpp:67-110)
       │             └─ 旧路径 find_systems                              (system/lines.cpp + lines/{staff,tab,layout}.cpp)
       ├─ 每 system（process_system_plan, api/system_plan.cpp）
       │     ensure_plan_boxes → find_measure_boxes + sanitize_ui_barline_boxes
       │       (measure_split.cpp, api/ui_barline.cpp)
       │     detect_system_header                    (meta/meta.cpp + meta_shared.cpp + timesig.cpp)
       │     detect_structure_marks                  (system/marks/{marks,barlines,ending,navigation}.cpp)
       │     ensure_plan_printed → detect_printed_chain
       │       (system/printed/{chain,number,number_tokens,number_match,count,count_bar,count_templates,
       │                        chain_check,glyph}.cpp)
       │     detect_time_signature_events            (meta/timesig_events.cpp)
       │     cut_system_header                       (api/header_cut.cpp + crop.cpp)
       │     detect_measure_signature_glyphs         (meta/measure_signatures.cpp + signature_helpers.cpp)
       │     build_measure_cell × boxes              (api/measure_cell.cpp + measure_cell_rows.cpp)
       ├─ V 行兜底/排序：recover.cpp + row_detect.cpp（仅 system_sort_printed 或 v_domain 时）
       └─ 收口：normalize_barlines (api/marks.cpp) → propagate_time_signatures → finalize_meta
                 → apply_signature_meta_changes；序列化 api/json.cpp
```

- 模块边界总体清晰：geo/图像原语在 `internal/image.hpp`，headers 判据在 `internal/{header,system_detect,printed,structure_marks}.hpp`，各子域用内部头拆 TU；公共 API 仅 `api.hpp` 值类型 + `load_options/build_skeleton/to_json/dump`。
- `SystemHeader`/`RowHeader` 与 `SystemLayout.rows[]` 的 header 字段是"检测+dump/review"视图；语义真相以 `ScoreMeta.clef/key/time_signatures` 为准（api.hpp:28-30,78-79），当前下游（measure/writers）确实不读这些副本。
- 显示格（`MeasureCrop.index/multi_rest_count`）与展开后物理小节的区分由 writers 负责（`src/writers/score_doc/assemble.cpp:278-365`），skeleton 只保证显示格编号跨页连续、`multi_rest_count` 来自计数/号差。

## 2. 坐标与关键不变量

- **页面坐标**：`PurifiedPage.image`、`SystemLayout.band`、`SystemRow.lines`、`MeasureCrop.box`（见 P1-3）、`MeasureRow.box`、`MeasureCrop.tab_box`、`SignatureGlyph/TimeSigEvent.box`、warnings.where。
- **裁片局部坐标**：`MeasureCrop.image` 原点=实际 crop 框；`staff_image/tab_image/rows[].image` 为子图；`staff_lines/tab_lines` 相对各自 `*_image` 左上角；`rows[].lines` 相对 row image；`glyph_exclusions` 相对 `measure.image`；`local_box` 相对 `measure.image`（api.hpp:174-219，measure 的 `crop_input.cpp`/`audit_frame.cpp` 按此消费）。
- **deg**：`SystemCore.deg`/`MeasureCrop.deg` = 五线间距 px（TAB-only 由 purify 弦距/1.5 换算并置 `deg_estimated`）；五线固定 `kStaffLineCount=5`（api.hpp:230）。
- **行不变量**：`SystemCore.staff_lines/tab_lines` 应等于首个 staff/tab 行的 lines，但需手动同步（page.cpp:82-108、lines.cpp:62-74,105-122）；没有类型/入口校验。`rows` 自上而下。
- **编号语义**：`BarlineMark.measure`/`EndingMark.from/to`/`RepeatMark`/`TimeSignature.measure` = 显示格 index；`MultiRestMark.first_measure`=印刷号（无则 index，api.hpp:133-138）；`MeasureCrop.index` 1 起跨页连续；`SystemLayout.index` 1 起。
- **失败语义**：单系统失败→warning 继续；所有页无 system 或所有格无 crop → `kSkeletonFailed`（build.cpp:194-204）；判不准不猜：header Unknown+warning、printed=0、计数不可读→multi_rest_count=1。
- **P3 兼容门**：只有本次 build 至少一条 `from_purify=true` 才输出 `contract` 与 systems 四字段；纯旧路径逐字节 schema 不变（json.cpp:106-114,220-230；systems_from_purify_test 断言）。

## 3. 分级问题

### P0（正确性/数据完整性，优先处理）

1. **【当前】header 切线在 marks/printed/拍号事件之后才 erase 首格 → 全系统索引失配。**
   `process_system_plan` 先做 `detect_structure_marks`、`ensure_plan_printed`、`detect_time_signature_events`（system_plan.cpp:100-115），再调用 `cut_system_header`（:125）；其 `clip_header` 在窄 header 残余格时会 `boxes.erase(boxes.begin())`（crop.cpp:305-323，尤其 :320-321）。之后：
   - `fill_measure_meta` 用新 `box_index` 取旧 `printed.boxes[box_index]`（measure_cell.cpp:316-330）→ 印刷号整体错位一格、链告警失真；
   - `map_system_marks(result, marks, box_global)`（system_plan.cpp:173）中旧 hits 仍按旧 box 编号，`to_global_box` 对越界返回 0（marks.cpp:17-22）→ 尾部 barline/repeat 静默丢弃或错位；
   - 拍号事件 `measure = first_measure + box_index`（timesig_events.cpp:254,262，检测时仍按旧 box 序号）→ 事件落到错格；header `HeaderRef` 用 cut 后的 `box_global.front()`（system_plan.cpp:189），仅当首格 crop 为空时为 0（见 P1-6）。
   - `header_clipped` 与"跳过左缘装饰裁切"（measure_cell.cpp:114-116,315）会落到新首格。
   静态路径确定；触发条件为 `clip_header` 窄首格分支（注释明确该场景存在，crop.cpp:318-321）。建议：先切 header 再做 marks/printed/事件，或 `clip_header` 不 erase 而标记丢弃并在映射时保持稳定 ID；补一条触发窄首格的 API 测试。**待实跑确认现有语料触发频度。**

2. **【当前】TAB-only / 无 staff 的 system 被静默跳过（0 measures 且无原因 warning）。**
   `find_measure_boxes` 开头 `if (gray.empty() || system.staff_lines.empty()) return boxes;`（measure_split.cpp:196），`process_system_plan` 在 boxes 空时直接 return（system_plan.cpp:96-98，且此前的 `SystemLayout` 已入 meta :75）；但 purify 契约明确允许 TAB-only 页推断出 `rows=[tab]` 且 `deg_estimated=true`（docs/spec/purify_system_contract_spec.md:118-120,126-127）。旧路径 `match_layout_rows` 对纯 tab 也因 `ref<=0` 返回 false（layout.cpp:49-51）。结果：systems 表有该行、measures 无该行、无诊断；全为 TAB-only 时最终报 `no measure crop produced`（build.cpp:201-204）而非定位原因。建议：在 `find_measure_boxes` 允许 tab 带（后半段本有 tab_runs 逻辑）或入口显式 warning/不支持；补 TAB-only API 测试。

### P1（算法/契约/维护风险）

3. **【当前】`MeasureCrop.box` 实际是 crop 框而非文档所称"网格框"。**
   api.hpp:194 注释与 docs/spec/skeleton_spec.md:63 均称网格框；实际 `fill_measure_meta` 直接写 `cell_crop.box`（measure_cell.cpp:312,351-365），它经过边界装饰裁切、签名/header 左切、纵向扩墨与外扩（crop_cell_image，measure_cell.cpp:269-300），且 `measure.image` 即按该框裁出（:290）。measure 的 fixture 用 `crop.box.y` 还原行线（src/measure/tests/api/audit_test.cpp:60-76），说明外部消费已按"image 原点"假设。当前仍存在契约漂移；review/下游若把 box 当网格框会错位。建议明确为"裁片框=image 原点"，或另加 grid_box/drop 旧描述。

4. **【当前】小节线与反复圆点被两套实现检测，阈值/带不一致。**
   - 切分：`find_measure_boxes` 在 staff 带用 `staff_bar_coverage=0.90`、TAB 带用 `0.75`（measure_split.cpp:234-238,284-285），并优先 TAB 带（:292-305）；Marks 只用 staff 带、`bar_coverage=0.85`（barlines.cpp:223-226）。TAB 带可见而 staff 带不可见的边界会切出格子却没有 `BarlineMark`/反复记号；反之 0.85–0.90 的 staff 竖线 marks 会看到但不会成为 box 边界。
   - 反复圆点/侧别：`measure_split.cpp:15,83-149` 与 `barlines.cpp:19,95-149` 两套实现（各自动 `connectedComponentsWithStats`，一个用 cv::Mat、一个经 InkBand），行位 `{1.5,2.5}` 重复常量，仅靠 `thresholds.common` "同值"约定（api.hpp:236-244）。
   - 建议：抽出共享 barline/repeat 证据（一次列扫描+一次圆点 ROI），至少让 marks 覆盖 split 所选的带与同一阈值；保留 P 门阈值需先冻结基线。

5. **【当前】16×24 数字字形归一化/模板/余弦有两套并行实现。**
   `marks/templates.cpp:26,101-164`（`decode_canvas/normalize_mask/canvas_cosine/digit_templates`）与 `printed/glyph.cpp:28,71-127,130-192`（`decode_hex_bitmap/normalize_glyph/normalize_soft/cosine`）共享同一份 `kTextDigitsHex`（printed/glyph_templates.hpp:14-25），σ=0.8、letterbox 16×24、bit 阈值 0.30 各自重复实现；调用语义不同（marks 的 xN/pass/拍号只取 single threshold；printed 用三粗细变体+margin）。可合并为一个内部字形模块，但须先对 golden 分数/读数做等价回归（当前两套细节并非完全一致）。

6. **【当前】拍号事件/header 的 measure 映射在格被丢弃时错位。**
   除 P0-1 的 erase 外，`build_measure_cell` 返回 false 时空格不占显示格号（measure_cell.cpp:360-361；system_plan.cpp:158-162），但事件仍按 `first_measure+box_index` 计（timesig_events.cpp:254,262）；header 只记 `box_global.front()`，若首格失败则为 0（system_plan.cpp:189）→ header 拍号在 propagate 中永远匹配不到 measure。建议事件在 cell 循环后按 `box_global` 映射（与 marks 一致），header 取首个非 0 measure。

7. **【当前】多行/多 staff 的隐性入口假设与越界风险。**
   - `fill_multi_row_crops` 直接 `lines.back()` / `next_lines.front()`（measure_cell_rows.cpp:266-267），未判空；`consume_purify_system` 仅搬 `score.rows`（page.cpp:82-93），不校验 `missing_rows/layout_inferred/clipped_*` 或空 lines。purify 契约通常不产生空行，但防御性不足（空 vector → UB）。
   - `staff_lines/tab_lines` 与 `rows` 双份存储需人工同步（page.cpp:86-108 甚至先建后清再建；lines.cpp:62-74,105-122），各模块取值不统一（marks 只读 staff_lines；header 读 rows；measure_split 单 staff 用 staff_lines、多 staff 用 rows）。建议提供 `system_staff_rows()` 访问器/入口校验，减少隐式契约。

8. **【当前】repeat/ending/navigation 的若干公开状态永远不会由当前检测器产生（契约漂移/死状态）。**
   `RepeatMark.times=0`（api.hpp:113-117）在 `detect_repeats` 不可读时直接 `continue`（barlines.cpp:329-333），从不产 0；`EndingMark.pass=0`（api.hpp:119-124）在 `ending.cpp:91-93` 被跳过；`NavigationHit` 从未被 push（navigation.cpp:40-44 只产 warning），故 `meta.navigations` 恒空（marks.cpp:64-68 是唯一映射）。这些不影响普通页，但下游/评估若按 api.hpp 语义处理 0 状态会得到"永不出现"的字段。

### P2（局部缺陷/魔数/安全边角）

9. **【当前】`glyph_exclusions` 未裁剪到 image 内。** measure_cell.cpp:333-346 计算了交集 `left/top/right/bottom` 仅用于相交判定，却 push `event.box` 原框相对 `box` 的坐标；部分重叠时 x/y 可负、右/下越界。measure `fill_rect` 会 clamp（src/measure/audit/audit_masks.cpp:40-50），故不崩溃，但 JSON/审核可能给出图外框。应 push `{left-box.x, top-box.y, right-left, bottom-top}`。
10. **【当前】header_right 有两套公式。** `meta.cpp:333-343` 用 `role_right+end_pad`（`role_right` 可含 `timesig_right` 区域检测，:292-301，及多 staff fallback）；`header_cut.cpp:166-184` 重算 `min(max_header_right, glyph_right+end_pad)` 再 `safe_cut`，注释称同源（:176-177）。当 `time_box` 为空但区域检测命中、或 fallback 参与时两者可不同，单/多 staff 处理也不同（:136-158 vs :159-218）。属隐藏分叉，建议单一 proposal 函数。
11. **【当前】同语义空白列回退窗不一致。** `header_cut.cpp:132,193` `max_back=max(40,3deg)`（40px 硬编码，不随 deg 缩放）；`measure_cell.cpp:178-181,208` 用 `0.25deg` pad、`0.6deg` max_back、`2deg` extend；`header_cut.cpp:39` 注释写"贯穿 ≥85%"而 :72 代码为 70%（spec:56 也是 70%）。建议统一并让注释跟随常量。
12. **【当前】legacy 单 staff/单 TAB 切分失败路径丢 slide 邻域。** 失败时只 warning+整格/tab_box 视情况设置（measure_cell_rows.cpp:232-248）；`measure.tab_box` 为空时 `attach_slide_margins` 直接 return（:366-369），measure 的跨格滑音检测失去左右邻域；`keep_crop_sub_images=false` 时 `tab_local_box` 也可能为空而回退 `crop.image`。已有 `score_split_no_blank` 告警，属降级路径但应在 review/dump 标注。
13. **【当前】`max_measures` 达到上限后每个后续系统各报一次 warning。** system_plan.cpp:152-155 只在当前 system 的循环头 `break` 并 warning，后续 system 仍会再次进入并重复报同一 warning；无全局一次提示。建议在 build 级记一次并停止后续系统。
14. **【当前】`repeat` 归并启发式可能吞掉真实首小节。** `measure_split.cpp:345-349` 对第二簇（`index==1`、≥3 簇、簇内≥2 run 且右侧有反复圆点）直接跳过；系统首真小节若以 `|:` 结尾会被并入前一格边界，而 marks 仍按边界框判归属。属已知启发式，需在带 `|:` 首小节样本上回归（当前无针对性测试）。
15. **【当前】ending 括号跨系统断开。** `ending.cpp:62-63` 用 `box_containing`（common.cpp:310-319，x≥末格右缘归末格）把括号限制在本系统；跨行 volta 的两段各缺一端钩，会整条丢失。属 M2 已知边界，未在 spec 显式列出。
16. **【当前】`warnings.where` 不序列化（跨层不一致）。** skeleton `to_json` 只输出 `code/message`（json.cpp:288-295），`SkeletonWarning.where` 丢失；而 purify（src/purify/evidence/serialize.cpp:73-79）与 measure（src/measure/api/json.cpp:18-23）都输出 `where`。review/评估无法从 skeleton.json 复现告警框；补字段需评估 schema_version 与下游兼容。
17. **【当前】`crop_scaled` 名不副实。** measure_cell.cpp:295-298 超过 `kMaxCropPx=6144` 只告警 "(not scaled in M2)"，实际未缩放；code 名易误导下游按已缩放处理。
18. **【当前】多小节休止的边界口径。** 计数只在 `has_multirest_bar` 成立后才读（printed/chain.cpp:34-50），V 浅灰粗条/计数仍只走页级 cut（spec:94-95 自认未接入）；`count_digit` 读成 >1 就直接当 `multi_rest_count`（measure_cell.cpp:319-321），与印刷号差只在 `has_bar` 保护下做 backfill（chain_check.cpp:54-78），不一致时仅 warning（:102-110）。号差≈真值但粗条未命中时宁可少报（更保守），可接受但需在评估中区分"漏多小节休止"与"号链断"。
19. **【当前】旧路径行检测默认要求 ≥6 条横线。** lines.cpp:25-40 与 :84 的循环条件 `index + staff_lines < runs.size()` 使无 `--rows` 的纯五线页（5 线）报 `no_system`；只有 `layout_rows` 全 staff 时走 staff-only 分支（:29-34,43-46）。P3 规范路径由 purify 提供 rows，故主要影响 legacy/混合页回退。
20. **【当前】dump 与 review 的证据通道不完整。** `dump()` 只写 `measure.crop.png` 与首 staff/tab 子图（json.cpp:306-333）；多行系统的 `rows[].image` 不导出，`keep_crop_sub_images=false` 时 `staff_image/tab_image` 为空却无提示；JSON 也不含 `local_box`。review 依赖 CLI 从内存 `SkeletonResult` 另画，`measure_*` 图像/JSON 无法完整复现多行结构（measure audit fixture 已暴露该重建方式，audit_test.cpp:60-93）。
21. **【当前】大量检测魔数游离于 `SkeletonThresholds` 之外。** 部分按 spec 属"检测器内部常量"，但无集中清单/注释索引，调参需全仓 grep：`measure_cell.cpp:121`（重复圆点 trim +0.8）、:276（扩墨 12deg）；`crop.cpp:128-132`（加线几何）；`header_cut.cpp:24,72,132`（5px/70%/40px）；`row_detect.cpp:36,190,222`（0.7/4px/10%）；`recover.cpp:36,61-62`（0.7/0.25）；`ui_barline.cpp:22-28,110-112`（UI 彩度/亮度/覆盖率）；`timesig_events.cpp:240-241`（4/6deg 窗）。建议在 skeleton_spec 或 internal header 集中登记（不改行为）。

### 已过时/注释与实现漂移（不改行为，但应清理）

- **V 视频尺度放宽已无代码分支，但注释/spec 仍称有**：meta.cpp:76-77 写"按视频尺度放宽 12%"但直接用 `thresholds.header.clef_min_height_deg`；spec:128 称 ×0.88；spec:86 称 header 窗口 13deg，但代码 `window_deg` 默认 10.5、grep 无 13.0 分支；spec:196 反而写"V 不再有 video_scale 分支"。`loose_start` 注释称仅 V（meta_shared.cpp:115-118），但唯一调用处恒传 `true`（meta.cpp:56），参数已退化为常量。若 V 语料仍依赖这些放宽，可能是行为回归；仅凭注释无法判断，**待 hanabi 实跑确认**。
- **marks.hpp:8-10** 称分格边界上的 `|:` box 表示"边界左侧格（api 需 +1）"；实际 `barlines.cpp:255-260` 已在检测层把归属写成 `left_hit[boundary+1]`，api 的 map_system_marks 仅按 box 映射（marks.cpp:39-47），注释已过时。
- **印刷号 V 兜底注释与测试名声称了未实现/未断言的行为**：`api.hpp:367-370` 称"按列墨谷拆粘连"；`number_tokens.cpp:17,35` 同；但当前只有局部阈值+连通域合并，无拆粘连代码；`printed/internal.hpp:5`/`number_match.cpp:9` 的"视频粗体 4→1 纠正"也不存在。`printed_number_test.cpp:95` 名为"浅灰号靠局部阈值读出"但只断言基线（:104-108），:113 名为"粘连…按列墨谷拆开后读出"却只断言基线为 0（:123-126）、不验证读出结果。若该能力仍需保留，属**覆盖缺口+注释/标题漂移**；否则应删除相关注释与误导测试名。
- **config 契约文字**：config.cpp:3-7 称嵌套段含 `common/lines/split/crop marks/printed/count/video` 且与 toml 一一对应；实际只加载 common/lines/split/crop + 2 options（:55-106），无 header/marks/printed/count/video；`video` 段不存在。api.hpp:233 与 :408（"158 键"）是旧配置面描述；spec §4（:191-194）已改为 24 键，但 spec §7（:243-244）又要求"新增阈值同时加键与消费者"并称"坏类型报错"，与 §4（:193-194 内部常量；:198 坏类型回退默认）及 config_test（:75-88 断言回退默认）矛盾。当前真实口径：TOML 24 键；Header/Marks/Printed/Count 仅 C++ options 可改（api.hpp:279-396）。
- **规范文件名/旧实现**：spec:77,89 引用 `printed_chain.cpp/printed_number.cpp/printed_count.cpp/crop/crop.cpp/api.cpp/system/marks.cpp`，与当前拆分布局（system/printed/*、system/marks/*、api/*、crop.cpp）不符；仅指引价值。
- **其它小项**：`meta_shared.cpp:168` `(void)deg`（header_items 参数未用）；meta.cpp 注释编号从 1/2/3 直接到 5（meta.cpp:322）；`timesig_events.cpp:39` `x - last > 0` 在此循环中恒真（冗余条件）。

## 4. 耦合与可读性

- **对 purify 的依赖是窄接口**：只消费 `PurifiedPage.image/mask/systems/system_origins` 与 `ScoreSystem.band/deg/deg_estimated/rows/merged_from/merge_confidence`（page.cpp:67-110、recover.cpp:57-102、ui_barline.cpp:114-163）；未读 `core/missing_rows/layout_inferred/clipped_*/mark_rows`。窄是优点，但也意味着 purify 的"缺行/推断行/仅 TAB 行"语义没有在 skeleton 入口被显式承接（见 P0-2、P1-7）。
- **对 measure 的契约面**：`check_layers.py:47-66` 用白名单强制 measure 只读 13 个 `MeasureCrop` 字段；skeleton 侧实际填充的字段与白名单基本对齐；但真实读取还要经 `tab_input`/`staff_input`（measure/api/crop_input.cpp:9-39）落回 `crop.image`/`local_box`，因此 skeleton 必须保证：`image` 原点=crop box、`*_local_box` 与 `rows[].local_box` 在 `keep_crop_sub_images=false` 时完整、`tab_lines` 相对 `tab_image`。`fill_legacy_pair_rows`/`fill_multi_row_crops` 各自维护这些偏移，出错成本高（现有 `crop_ledger`/`systems_from_purify` 测试覆盖不足）。
- **对 writers 的契约**：barline/ending/repeat/拍号均按显示格 index，与 writers 的展开逻辑（assemble.cpp:278-365）一致；`MultiRestMark.first_measure` 明确是印刷号且 writers 不使用（只用 `crop.multi_rest_count`），语义隔离清楚。
- **内部头拉 OpenCV 导致测试重复声明**：`printed/chain.hpp` 含 `<opencv2/core.hpp>`；测试为拿 `digit_bitmap` 或调用 `has_multirest_bar/validate_printed_chain` 只能 include 带 OpenCV 的头或在测试里手写声明（multirest_test.cpp:18-26、internal/printed.hpp:38-41 注释）。手写声明有签名漂移风险（编译器不会校验跨 TU 原型一致）。
- **大函数/集中逻辑**：`meta.cpp::detect_band_header`（:39-353，约 315 行，含谱号/调号/拍号/切线四段内嵌逻辑与重复的 Union 框代码 :236-263）、`measure_signatures.cpp::scan_row`（:44-251）、`measure_split.cpp::find_measure_boxes`（:191-385）、`measure_cell_rows.cpp::fill_multi_row_crops`（:251-363）是主要可读性热点；`build.cpp` 的排序/非排序两条路径重复 process_system_plan 循环（:87-114 vs :159-192）。单文件均 <500 行，check_layers 行数门通过。
- **重复的"取 staff 行"循环**：meta.cpp:375-381、timesig_events.cpp:164-169、measure_signatures.cpp:30-42 三处各自实现；`filled M`/框并集代码在 meta.cpp 重复两次；可抽 `staff_row_refs(SystemCore)` 与 `union_rect`。
- **模块内注释质量总体好**（解释为什么、引语料样本），但"V/旧实现"历史注释未随净化层统一清理，形成多份互相冲突的口径（见上节）。建议一次注释清理，不改行为、不同步改 spec 除外。

## 5. 性能/算法优化清单

| 机会 | 依据 | 预期收益 | 风险 | 验证 |
|---|---|---|---|---|
| 延迟计算 header fallback：只有角色法失败/多 staff 才跑 `fallback_header_right` | meta.cpp:55-57 每 staff 行先整段 ink_band+connectedComponents，随后又建 band/items | 每 system 少 1 次 header 区连通域与墨带；V 多 staff 更明显 | 低（需保证 fallback 结果时序不变） | 对比 skeleton.json 与 review 图逐字节；记录 timings |
| `detect_endings` 复用 `text_glyphs` 已算的连通域 | marks.cpp:40 与 ending.cpp:45 对同一 text_band 各跑一次 `glyph_components` | 每 system 少 1 次连通域（文字带小，收益中低） | 低 | 同上 + 现有测试 |
| `ink_extents` 每页缓存并传给 tolerant row 检测 | row_detect.cpp:192 每次调用全页 O(W·H)；recover.cpp:74-75 每个 gap 调用一次；lines.cpp:41 已算过一次 | 减少全页扫描次数（P 大页/多 gap 可见） | 低 | 输出逐字节一致 + 微基准 |
| `mask_page_coverage` 每页算一次或先做 O(1) 短路 | ui_barline.cpp:162-163 每 system 扫整页 mask；V/keep_page_mask 页 mask 与 image 同尺寸 | 多 system 页按 system 数倍减少 mask 扫描 | 低-中（须保持 mask 可用判据一致） | P6 无 mask 输出不变；V dump 对比 |
| 共享 barline/repeat 证据（P1-4 同源化） | 当前 split 与 marks 两套列扫描+反复圆点连通域 | 去重一次列扫描；结构/切分口径一致 | 中-高（P 门对阈值敏感） | 先收集两套结果差异样本，再分阶段合并；P 门与 structure_f1 回归 |
| 合并两套 16×24 字形栈（P1-5） | 同模板同归一化，两套 hex 解码/余弦 | 减重复代码，便于统一调参 | 中（浮点/缩放细节可能改变边界分） | 对现有指标/样例分数做等价 diff |
| `resolve_signature_cuts` 避免重建整行 line 向量 | measure_cell.cpp:225-231 每格拼全部行线；仅签名格需要 | 极小（代码清晰度为主） | 低 | 单元/输出回归 |
| `sort_system_plans` 在 `filter_system_plan_keys` 中预排序一次 | row_detect.cpp:327 再排一次，随后 build.cpp:151 又排 | 极小（可并到一次） | 低 | system_sort/filter 单测 |

> 不建议把 `staff_bar_coverage/tab_bar_coverage` 或 `common.repeat_dot_*` 当性能调参直接改默认；P 门和结构准确率依赖这些冻结口径。

## 6. 做得好的部分与重构红线

**做得好：**
- 公共 API 只暴露值类型与 `Result<T>`；内部头/依赖方向清晰，`check_layers.py` 通过（409 文件），MeasureCrop 字段用白名单强制；`SkeletonOptions` 运行期权与 TOML 配置分离，嵌套子段+旧扁平 fallback+坏类型默认值有 7 条测试。
- 安全裁切意识强：`safe_header_cut` 只在空白列下刀（crop.cpp:10-48），`clip_header` 有限幅（:311-312），`snap_vertical_crop_to_blank`/`snap_split_to_blank` 不把墨切在行外，且异常路径都有 warning，不静默猜。
- 失败语义大体诚实：无 barlines→单整格+warning（measure_split.cpp:330-334,352-356）、空 crop→warning、header/keys/printed 判不准→Unknown/0+warning、`score_split_no_blank`/`header_cut_unsafe`/`signature_crop_unsafe`/`crop_boundary_ink` 可追踪。
- 重复/结尾/导航采用"宁缺勿滥"：ending 需括号+双钩+pass 三证（ending.cpp:42-94）；navigation 只 warning；repeat 栈配对不强行闭合（marks.cpp:94-133）。
- V 域兜底有明确语料依据与单测（浅灰号/粗条厚度归一化/行模式恢复/排序插值/UI 假小节）；P3 purify 消费契约有条件字段和兼容测试；preprocess 光照归一在均匀纸底时零改动（preprocess.cpp:99-106），保证 P 页稳定。
- 引用/回读方便：多数魔数都有 deg 语义注释与实测样本来源；证据结构（BoxPrinted/Token/CountReading）字段齐、便于诊断。

**红线（不应在重构中破坏）：**
1. 不要无条件改 `MeasureCrop` 字段语义/坐标系（image 原点=实际 crop 框；`rows[].lines` 相对 row image；`tab_lines` 相对 tab image；`glyph_exclusions` 相对 image），measure 白名单与 audit fixture 依赖它们。
2. 不要改纯旧路径 `skeleton.json` 的字段集合/默认输出（P3 `contract` 仅在 from_purify 时输出；dump_schema_test/回归门依赖）。
3. 不要去掉"空白列才切/宁可不裁"的安全约束，也不要把原语 `line_runs/adaptive_cut/flatten_illumination` 的尺度无关判据换成像素固定阈值。
4. 不要为消重复而强行统一 split 与 marks 的判定阈值而不先冻结 P/V 基线；先收集差异，再分阶段同源化。
5. 不要删除 `kStaffLineCount=5` 的固定语义或把 `rows` 行顺序改成非声明顺序。
6. 不要恢复已移除的 V 分支逻辑前先确认 purify 归一化已承担其职责；注释与行为二选一，不要继续两套口径。

## 7. 测试拓扑与盲点

- 已覆盖（直接断言）：config 7 条（nested/flat/bad type/unknown）、dump_schema 2 条（空结果与 1 系统字段）、time_signature_propagation 6 条（注入 HeaderRef/事件）、systems_from_purify 6 条（build_skeleton 合成页、legacy 开关、polish、contract JSON）、行排序/过滤 12 条（sort 6 + filter/recover 6）、TAB 线恢复 5 条、illumination 3 条、multirest 5 条、printed_number 3 条、tab clef 3 条、crop ledger 3 条。
- **无直接测试**（grep 测试目录 0 命中）：`find_measure_boxes`、`detect_barlines/repeats/endings/navigation`、`detect_system_header`、`detect_measure_signature_glyphs`、`cut_system_header`/`clip_header`、`resolve_signature_cuts`、`trim_boundary_decorations`、`sanitize_ui_barline_boxes`、`fill_measure_rows`（含多行）、`normalize_barlines`、`dump()` 写盘、`keep_crop_sub_images=false`、异常/畸形输入路径。`build_skeleton` 仅 systems_from_purify_test 直接调用（合成页，6 例）；time_signature_propagation_test 只测注入，未断言 marks/printed/header 端到端结果。
- **断言强度问题**：printed_number_test 的"浅灰读出/粘连拆开"两例只断言基线为 0，不验证目标读数（:95-129）；multirest_test 用前置声明代替内部头（:18-26）；`dump_schema_test` 只测 `to_json` 字段存在，不测 `dump()` 写文件、不测 `warnings[].where`、不测 `rows[].box` 与图像对齐。
- **跨层 fixture 依赖**：measure audit fixture 从 `skeleton.json`+`measure_N.crop.png` 重建 `MeasureCrop`，用 `crop.box.y` 与 system rows 反推行线（src/measure/tests/api/audit_test.cpp:42-80）；这使 skeleton.json 字段（box 语义、systems.rows、deg）成为事实输入契约，却未被 skeleton 测试锁住。
- 关键未测失败模式：P0-1 窄首格 erase、P0-2 TAB-only、P1-4 TAB-band 边界、P1-6 空格/header 映射、P2-15 跨系统 ending、`keep_crop_sub_images=false` 的 measure 现裁路径。

## 8. 未覆盖范围与验证限制

- 未运行构建/ctest/CLI/P/V 语料/assessment；所有运行时触发频度（尤其 P0-1 的 `clip_header` 触发、V 尺度注释是否回归）均未实测。
- 未审计业务外文件：`src/cli` 对 skeleton 的编排、`tools/check_format.py`/`check_spec_counts.py` 与 skeleton 的适配、`src/purify` 的 ScoreSystem 内部实现、`src/measure`/`src/writers` 的内部算法（仅按接口/消费点抽查）。
- 性能仅做静态复杂度/重复扫描分析，无耗时数据；未运行 perf 脚本。
- 安全/越界只做静态阅读，未做 fuzz/异常输入实验；`fill_multi_row_crops` 空行 UB 未实测构造。
- 源码行号基于当前工作树；报告归档于 `docs/archive/review/20261214_audit_evidence/layer_skeleton.md`（原写于 `build/tmp/audit/`），未改动任何业务文件。
