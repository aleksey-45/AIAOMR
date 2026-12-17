# measure 层只读审计（task-3）

> 范围：`src/measure/**` + `include/aiaomr/measure/api.hpp`（含 tests 拓扑）。规模：生产 11,933 行（`.cpp/.hpp` 11,693 + 模板 `.inc` 240），tests 2,706 行；21 个测试 `.cpp` / 65 个 `TEST_CASE`。
> 方法：逐文件 `read` 回读 + `grep` 交叉核对；只读，**未构建、未跑测试、未联网**。行号均为当前工作区回读值；旧文档与源码不一致单列 §7。未实测的收益均标“预期/待测”。

## 1. 数据流、坐标系与语义

```
CLI run_staff_stage
  read_staff_symbols(crop)  # prepare ink → 模板符头 → refine → 符干→梁→悬空梁补干→符尾→记号/附点→滑线→tie/slur
    └─ 多行（crop.rows 且 row.image 非空）：merge_staff_rows 逐行递归 + 坐标回填
  complete_cross_measure_connectors(crops, symbols)   # 相邻格拼图补跨小节弧
CLI run_measure_stage（staff 先于 measure，staff 结果传入 read_rests）
  read_measure(crop,ctx)：check_line_geometry → scan_tab_digits(band/连通域/候选/并块/字读)
      → detect_block_slides(原图+左右邻域扩展图) → group_columns → evidence
  read_rests(crop,tab,opts,symbols)：rest::find_components(带内 Otsu+去线+碎片合并) → 结构判全/二
      → 模板判四/八/十六/三十二 → merge_template_rests → full_bar → detect_rest_dots
  audit_measure(crop,data,rests,symbols)  # 仅 dump/review；resolve_crop_frame → 4 通道 mask → residual/coverage
  dump → measure.json / staff.json / rests.json+annotations / audit.json
```

- **staff 子域**：`prepare_staff_ink` 产 `ink_float/ink_full/ink_rich/ring_exemption` + 临时记号预检（`staff/symbols/ink.cpp:14-51`）；符头=模板 NCC+半分辨率粗筛+WZNCC/几何救援（`head/`）；再 `refine_noteheads`（线/间吸附、去重、收紧、顶缘过滤）→ `stems_marks`（干→梁→补悬空干→尾→记号/附点→滑线→tie/slur）；多行合并在 `symbols/merge.cpp`。
- **TAB 子域**：`tab_digits` 只读数字；`tab_slides` 独立 Hough 几何，绑定在 `api/tab_slide_binding.cpp`；`tab_glyphs` 16×24 归一 + cosine 双闸。
- **staff↔TAB 关系**：主要耦合是 `read_rests` 的 `tab_clear`（用 `TabColumn.x_ratio` 与 `tab.evidence` 否决与 TAB 重叠的休止候选，`staff/rest/rests.cpp:32-53,267-270`）和休止模板用 `StaffSymbols` 清符头/符干/梁（`rest_template.cpp:151-176`）。**没有**列↔符头对齐、事件计数交叉校验或 tie 语义一致性检查（对齐留给 writers）。因此一侧误检无法被另一侧低成本发现。
- **坐标系/单位**（本层最易踩的隐式约定）：TAB 长度以 `tab_spacing` 为单位，`x_ratio=列中心/裁片宽`（`api.hpp:18-30`、`api/tab_columns.cpp:118-124`），`tab_lines` 相对 TAB 输入图（`api/crop_input.cpp:20-29`）；staff/rest/audit 以 `deg` 为单位，`staff_lines` 相对 staff 行裁片、`tab_lines` 相对 tab 行裁片。
  - **帧不统一**：`read_staff_symbols` 单行输出在 **staff_image 帧**；`read_rests` 在**整个 `crop.image` 帧**（`rests.cpp:110,231-232`）；多行合并后两者都在 **crop.image 帧**（`merge.cpp:40-98`、`rests.cpp:159-177`）。audit 把 `staff_local_box` 偏移同时加到 staff 符号与 rest 上（`audit/audit_frame.cpp:51-54`、`audit_masks.cpp:167-259`），只在“单行+offset=0”时同时正确。
  - audit `hard_structure` 只 mask staff/tab 线与边界（`audit_masks.cpp:131-144`）；加线（ledger line）不在任何结构 mask 内，但符头/符干明确支持谱表外音（`symbols/heads.cpp:104-112`、`head/candidate.cpp:65-70`）。
- **Abstain/失败/证据**：`read_measure` 仅整格不可扫时 abstain（空图/deg/弦数非法是 Error；线位不匹配/扫描不可用是 abstain+warning）；单块不可读/重复弦只进 evidence 原因码（`api/read_measure.cpp:44-120`、`tab_columns.cpp:80-84`）。`read_rests` 缺五线/带过小→abstain，空图/deg/线位非递增→Error，单候选判不准→evidence（`rests.cpp:108-230`）。`read_staff_symbols` **没有 Abstain 通道**：失败返回 Error，读不到只返回空 `StaffSymbols`（`symbols/staff_symbols.cpp:24-103`）。`audit_measure` 对空图/非法 deg 不报错，返回带 `audit_unsupported` warning 的空 audit（`audit.cpp:50-55`）。证据生成一次、dump 序列化、CLI review 直接消费结构体（`cli/review/review_page_build.cpp:78-131`）、audit 又把 evidence 当 mask 原料——这是后文多问题的根源。

## 2. 问题分级

### P0（可崩溃/UB，须优先修）
1. **只有 1 根 TAB 弦线时 `read_measure` 触发空 vector 下标 UB。** `check_line_geometry` 只拒绝 `tab_lines.empty()`，随后直接 `tab_spacing(tab_lines)`（`tab/geometry.cpp:33-42`）；`tab_spacing` 对 size=1 构造空 `spacings` 后执行 `spacings[spacings.size()/2]`（`tab/digits/band.cpp:18-28`，即 `spacings[0]`）。`read_measure` 校验 `context.strings>0` 后即进 geometry（`api/read_measure.cpp:58-70`），坏 skeleton 给 1 条线（或 `strings==1`）即为 UB；`scan_tab_digits` 的 size<2 闸在其后（`tab/tab_digits.cpp:24-27`）。单测无 1 线用例。建议：`tab_spacing` 首行 `if (size<2) return 0.0;`，geometry 在 size<2 时直接 Error/Abstain，补 1 线 API 测试。

### P1（行为错误/口径分叉/审计失真）
2. **多行 staff/rests 只在 `row.image` 存在时合并；默认运行（无 dump/review）静默只读首行。** skeleton 仅在 `keep_crop_sub_images = dump || review` 时填 `rows[].image`（`cli/pipeline/pipeline_stages.cpp:316-317`；`skeleton/api/measure_cell_rows.cpp:319-323`）；而 `read_staff_symbols`/`read_rests` 的多行入口都要求 `!row.image.empty()`（`symbols/staff_symbols.cpp:57-61`、`symbols/merge.cpp:14-17`、`rest/rests.cpp:125-132`），于是注释里“行裁片缺席时按 local_box 现裁”的 fallback（`merge.cpp:25-27`、`rests.cpp:142-145`）**在 keep=false 时不可达**：`merge_staff_rows` 不被调用，退回 `staff_input` 只读首个 staff 行；rests 退回整格路径。后果：`staff+staff` 等多行系统在普通 `run` 与 `--dump/--review` 下结果不同。`test_staff_fixture` 的 fixture 未设 `rows/local_box`（`tests/unit/test_staff_fixture.cpp:41-89`），测不到。修复：过滤条件改为 `row.image 非空 || !row.local_box.empty()`（或固定 keep=true 并删现裁分支），补“多行+keep=false”用例。
3. **audit 坐标帧错误：对 rests、以及多行合并 symbols 再加一次 `staff_local_box` 偏移。** rest 框来自 `crop.image`（`rests.cpp:110,231-232`），多行合并后的 staff/rest 框也都是 crop.image 帧；但 `resolve_crop_frame` 把 `staff_local_box.x/y` 当符号偏移（`audit_frame.cpp:42-55`），`build_symbol_shape` 对 symbols、rests、rests.evidence、symbols.evidence **统一**加该偏移（`audit_masks.cpp:167-259`；rest 在 237-244/254-256）。故 `staff_local_box.x≠0`（首格 header/签名切线，`measure_cell_rows.cpp:190-206`）时 rest 被平移两次；多行合并坐标已含每行 local_box，再加首行偏移 → 整体错位（行越多越严重）。CLI review 已显式规避（`review_page_build.cpp:31-36` 注释“多行不能再加 staff_local_box”），说明两个消费方帧约定不一致。audit fixture 明确“不设子图 offset”（`tests/api/audit_test.cpp:63`），无用例能 Catch。修复：audit 统一在 crop.image 帧重算（staff 单行先按 staff_local_box 换算，多行不加），或让结果显式携带坐标帧；补非零 offset+多行 fixture。
4. **audit 的 symbol mask 把“被拒候选证据”和“未检出符号”混为一谈，同时漏掉 staff 滑线/加线。** `build_symbol_shape` 无条件把 `symbols.evidence`、`rests.evidence` 的框填进 symbol_shape（`audit_masks.cpp:254-259`），而其中大量是**拒绝**记录：`notehead_top_edge_fragment`（`symbols/heads.cpp:75`）、`notehead_off_staff`（`symbols/heads.cpp:114`）、`notehead_flat_shape`（`symbols/heads.cpp:180`）、`rest_near_note`/`rest_tab_overlap`/`rest_shape_unknown`/`multi_rest_bar` 等（`rests.cpp:241,253,264,268,303,310,353`）。这些框被当作“已解释墨迹”，直接压低 residual，审计对漏检变得不敏感。另外：`build_symbol_shape` 没有 `symbols.slides` 分支（164-260 无 StaffSlide 循环），hard/soft 也不含滑线；加线不在 hard mask；`detected_symbol_count` 不计 accidentals/dots/slides（`audit_metrics.cpp:57-68`）。后果：滑线/加线稳定贡献 residual（`uncovered_ink` 误报），被拒候选又稳定掩盖 residual（漏报），双向偏差让指标难跨版比较。建议：evidence 增加 accepted/rejected 语义（或只对已产出符号做 mask，诊断框只进 audit 明细），补 slides/ledger 形状 mask；先跑现有 audit fixture 前后对比 `uncovered_ink_ratio`/`explained_coverage`。
5. **闷音 X 类别对所有数字字形开放，与设计说明冲突。** `blocks.cpp:91-94` 对每个候选都传 `allow_mute=true`；而 `tab_glyphs.hpp:42-45` 明确“只有 X 候选带才允许判 mute，普通数字不参与 X 类别，避免 X 抢走数字”。`candidate->x_like` 只在并块/丢噪时用（`candidates.cpp:60-62,152`、`blocks.cpp:74-76,140-142`），分类时未用。风险：X 模板在 0-9 上抢分 → 单字块静默判 `mute=true,value=0`（或 X 候选被判数字）；**无任何 mute/X 单测**，fixture 统计也不含 mute 断言。建议传 `candidate->x_like`，补“X 块为 mute / 数字块不被 X 抢”的 API 测试。
6. **邻域扩展图滑线回填的“贴边”闸对图外斜线恒真，可能把邻格内部滑线绑到本格首/尾块。** `tab_slide_binding.cpp:44-49`：`inside_cell` 失败后只要求 `slide.box.x <= 2 || slide.box.x+width >= image.width-2`。整条落在左邻域条的斜线映射回本格后 `box.x` 为负 → 第一条件恒真；右邻域条同理。而 `filter_segment` 关联块允许水平间隙 ≤`1.2×spacing`（`tab_slides.cpp:110-147`），故邻域内尚未贴边的斜线仍可能被本格边缘数字认领（注释正是要防 bar20 这类误绑，`tab_slide_binding.cpp:10-11`）。建议贴边判据改为“映射框与本格左/右边界带相交”（左：`box.x<=2 && box.x+width>=-2`，右对称），补“斜线完全在 margin 且离边界>2px 时不绑定”的单测。
7. **跨小节 tie/slur 补检的契约与输入不一致。** (a) 读 review 字段：`adjacent` 读 `left.page/system/box/height`（`staff/cross_measure.cpp:123-137`），不在 `MEASURE_ALLOWED_FIELDS`（`tools/check_layers.py:47-61`）；`check_layers` 正则只匹配变量名 `crop|measure_crop|surface`（`tools/check_layers.py:64-66`），`left_crop/right_crop` 漏检，检查全绿却违背 `api.hpp:13-14` 与 skeleton 契约。(b) 选项不生效：`complete_cross_measure_connectors` 无 `StaffSymbolOptions` 入参，内部用默认（`cross_measure.cpp:157-159`）。(c) 输入清理不一致：`stems_marks.cpp:195-206` 先检滑线并从连音弧输入抹掉；cross-measure 直接对 `prepare_staff_ink` 的墨图调 `detect_connectors`（`cross_measure.cpp:224-235`），**没有滑线抹除**，且 `temp.glyph_exclusions.clear()`（216）使系统内拍号变更字形重新进入扫描；`prepare_staff_ink` 还在拼图上重跑整遍临时记号模板扫描（只为拿 `ink_full`，`ring_exemption` 在 connector 里不用），纯浪费。(d) 多行系统：`staff_input` 取首个 staff 行图（`measure_cell_rows.cpp:337-338`），而 `symbols[index]` 可能是多行合并后的 crop.image 坐标，`heads` 与拼图不同帧。(e) 返回 `void`，去重仅按 kind+box 2px（`cross_measure.cpp:259-269`），失败/丢弃无 warning/evidence。建议：用 row 结构/裁片几何判相邻；补 options；复用滑线剔除与 exclusions；跨小节诊断写 evidence；补多行/带滑线用例。

### P2（局部逻辑/边界/可读性）
8. **附点填充率闸恒真，等于没写。** `dot_scan.cpp:70-73` 用 `candidate.box.area()/max(1,width*height)`，而 `Rect::area()` 就是 `width*height`（`common/api.hpp`），恒为 1；`DotCandidate` 无真实墨面积字段（`dot_scan.hpp:15-20`）。任何落在尺寸带内的空心小环/标点都能当附点。建议从 `connectedComponentsWithStats` 回传真实面积（或 mask）再算，补“空心环不是附点”单测。
9. **tie/slur 分类对上半谱表有可疑 `>=2` 限制。** `connector_kind` 用 `line_index>=2`/`space_index>=2`（`connector_scan.cpp:185-190`），但合法 on-staff 索引是 line 0..4、space 0..3（`symbols/heads.cpp:120-121`）。上两线/上两间只靠 `|cy 差|<=0.3deg` 判 tie；同线但中心偏差>0.3deg 会误标 slur。当前测试只覆盖合成双头，未覆盖 line 0/1。建议核对是否本意 `>=0`，补上下半谱表 tie 测试。
10. **多行 rests 语义损失。** `read_rests` 多行路径对每行传 `symbols=nullptr`（`rests.cpp:154`）：模板路径因此不清符头/符干/梁（`rest_template.cpp:151-176`），结构路径也无 `overlaps_symbol` 负证据（`rests.cpp:240`）；子裁片无 `staff_local_box`，`full_bar` 退化为行中心±10% 且每行独立 `rests.size()==1`（`rests.cpp:338-357`），合并后不再复核整格唯一性；`tab_clear` 用 `x_ratio*image.width`（`rests.cpp:40-45`）忽略 `tab_local_box` 的 x/宽，且 TAB evidence 框直接与 crop.image 坐标的 rest 框比较（46-51）——首格 TAB 谱号被裁时（`measure_cell_rows.cpp:217-224`）x 有偏移。建议按行提供本行可见符号或明确禁用模板路径，full_bar 合并后重算，补多行+首格用例。
11. **`is_paren_shaped` 的 `thresholds` 未使用，括号/X/块 aspect 常量散落。** `tab_shapes.cpp:11-32` 硬编码括号包络与 0.92 竖笔比，`candidates.cpp:28-29` 硬编码 `kBlockAspectMin/Max`；`api.hpp:608-651` 声称 TAB 阈值“已内聚为默认值”，但这些值不在 `MeasureThresholds` 里，TOML 更不可配（`configs/measure.toml` 只有 rests）。同类散落还有 head/flag/beam/accidental/audit 大量 inline 常量（`head/internal.hpp:20-70`、`flag_internal.hpp:15-19`、`beam/scan.cpp:42-43,103-104`、`staff_symbols_extra.cpp:103,173,226-240`）。spec §430-445 已承认 `StaffSymbolOptions` 无 TOML loader；建议至少把散在 `.cpp` 的常量收进对应 options/internal 头，避免“注释说可配、实际不存在”的假配置。
12. **gray/二值化口径多套并存，且 TAB 未走 `common::gray_pixels`。** outline §1.1 规定全链路唯一灰度口径 `common::gray_pixels`，但 `tab/digits/components.cpp:15-23` 与 `tab/tab_slides.cpp:38-46` 各有一份 `(R+G+B)/3` 整数平均；`common::gray_pixels` 是亮度 Y（`common/image_gray_test.cpp:31-44`）。二值化另有：head Otsu+hysteresis（`ink.cpp:18-37`）、rest 结构带内自定义 Otsu+线行清零（`rest_candidates.cpp:20-56,265-284`）、rest 模板 hysteresis（`rest_template.cpp:144-147`）、rest 附点 Otsu（`rests.cpp:368-370`）、TAB `(min+max)/2`（`band.cpp:44-57`、`tab_slides.cpp:372-385`）、audit hysteresis（`audit.cpp:60-62`）。既违背统一口径，也让 audit 的 ink 与各检测器 ink 不一致。建议统一到 `common::gray_pixels` + per-cell 预处理，行为变化用 fixture 逐字节对比。
13. **重复实现与语义漂移。** 符头 WZNCC 在 `head/verify.cpp:83-142` 与休止 `rest_template_match.cpp:88-151` 各写一份（权重语义相同）；`connector_scan.cpp:36-70` 与 `slide_scan.cpp:17-50` 的 `clamp_rect/blank_rect/expanded/beam_box` 完全重复；`beam_stem_vertex`（`stems_marks.cpp:27-34`）复制 `head_stem_vertex`（`stem_scan.cpp:28-34`）；顶缘梁残片过滤在 `symbols/heads.cpp:124-132` 与 62-82 写两遍；`kPi` 多处各自定义/硬编码（`head_templates.hpp:13`、`stem_scan.cpp:20`、`verify.cpp:24` 等）。建议抽公共工具并钉住逐字节输出。
14. **`merge_bands` 只尝试第一个可合并目标即 `break`**（`beam/band.cpp:280-301`）：若首个候选 `build_band` 失败，不再尝试后续 band；`adaptive` 拒因计数也被合并重试污染。建议按 x 排序后只与相邻带尝试，失败不回退；补“三段梁带两两合并”测试。
15. **`tab_spacing` 对偶数个间距取上中位**（`band.cpp:27`）：7 弦（6 间距）取第 4 个；影响弦距归一阈值。建议与 `rest_template` 中位口径统一或加注释。
16. **`merge_margin_slides` 假设扩展图与左右条同 channels/高度**（`api/crop_input.cpp:40-77`）：未校验 channels 相等，若不同会按错 stride memcpy；高度不足靠 255 预填可接受，但应显式校验并在不一致时跳补检。低概率，防御性加固。

## 3. 耦合、可读性与可简化点

- **对 skeleton `MeasureCrop` 的字段假设**：白名单见 `api.hpp:8-14` 与 `tools/check_layers.py:47-61`。实际还有两处绕过：`cross_measure.cpp:123-137`（见 #7）；`staff_symbols.cpp:38-48` 在 `staff_image/local_box` 均空时用 `crop.tab_lines` 反推 staff 带（字段在名单内，但把 TAB 几何引入 staff 语义，`band_bottom = first_tab_row-2` 的 2px 硬编码）。`read_rests` 读 `crop.staff_local_box` 判 full_bar（`rests.cpp:341-351`），把 skeleton 布局细节变成识别阈值的一部分。
- **audit 对内部结构的依赖**：直接读 `StaffSymbols` 的 ellipse/centerline/ink、`RestData` 的 `hook_boxes/dot_boxes`、`MeasureData.evidence` 的 kind 字符串（`audit/internal.hpp:71-74` 用字符串比较）；新增符号类型必须同步 audit mask，否则静默失真（slides 即一例）。
- **evidence 与 dump/review 的重复**：measure 生成 label/box；review 对 TAB 证据按 kind 再分派颜色/文本（`review_page_build.cpp:126-160`）；`staff_dump` 手写 warning 序列化，未走 `detail::warning_json`（`staff_dump.cpp:186-194`；rest 的 `to_json` 已走，`rests.cpp:416-420`）；`staff.json` 用 `rect_size_to_json`（w/h），其余用 `rect_to_json`（x1/y1）——历史契约，非 bug，但跨文件比对易踩。`audit_dump` 仍序列化恒空的 `by_label/suppressed_by/site_*`（`audit_dump.cpp:56-75,167-194`），与 `candidates_removed=true` 同属兼容壳；建议标 deprecated 或计划移除。
- **可简化**：`read_rests`（`rests.cpp`，459 行）同时承担单/多行、结构/模板/附点/fullbar 四件事；`tab_slides.cpp`（408 行）把 Hough、过滤、边缘补检、墨迹回采混在一个函数；可在不改输出的前提下拆纯函数（`detect_tab_slides` 已有几何单测，可先留 golden）。死字段/死开关：`AuditOptions.min_candidate_area_deg2/max_candidates`（`api.hpp:371-373`）、`Stems.gap_px`（`api.hpp:416`）、`Stems.thickness_max_ratio` 与 `BeamAdaptive.ratio_max`（`band.cpp:168-180` 只用下限；`adaptive.cpp:130-145` 算出的 `ratio_max` 仅进 debug 日志）、`compact_templates` 只有 `scan.cpp:347` 使用而 CLI 永远传默认 `StaffSymbolOptions{}`（`cli/pipeline/staff_stage.cpp:28`）。建议集中标 deprecated 并在下一 schema bump 清理，避免误调；若保留 A/B 开关应提供入口或删。
- **配置分叉**：`load_options` 直接忽略 config 返回默认（`config.cpp:8-12`）；`configs/measure.toml` 说“TAB/模板阈值见 api.hpp 默认值”，但大量阈值不在 api.hpp；`load_rest_options` 支持 `types.<kind>`（`rest_config.cpp:59-70`），TOML 却无 `types` 段（默认只在 `api.hpp:583-591`）。建议要么补全/收敛到一份可枚举参数表（含“不可配”标记），要么注释改成“仅 rests 可配，其余编译期常量”。
- **可读性总体**：注释密度高、多给标定来源与拒因（`beam/adaptive.cpp:15-17`、`head/internal.hpp:37-70`、`connector_scan.cpp:16-27`），对审计友好；主要负担是 200+ inline 常量与同义不同名。建议统一 `common::kPi` 或本层常量头。
- **文件/目录纪律**：无超 500 行文件（最大 `rests.cpp` 459、`rest_template_match.cpp` 427、`tab_slides.cpp` 408）；生产 include 仅 `common/skeleton/measure`（`aiaomr/recognition|purify` 只在 diagnostics 测试 `tests/diagnostics/tab_assessment_test.cpp:21-22`）。`tools/check_layers.py` 的平铺/空壳检查应通过。

## 4. 算法/性能优化清单（预期收益/风险/验证）

| # | 机会（依据） | 预期收益/风险与验证 |
|---|---|---|
| O1 | **per-cell 图像预处理复用**：同一 `crop.image` 在 rests 内 `to_gray`+二值化 3 次（`rest_candidates.cpp:265`、`rest_template.cpp:144`、`rests.cpp:368`），audit 再 2 次（`audit.cpp:60-62`）；staff 另一张图 2 次（`ink.cpp:18-37`）；TAB 2 次+全图 min/max（`band.cpp:45-57`、`tab_slides.cpp:373-385`） | 去掉多次全图扫描/分配；先只缓存 `gray/binary` 不改算法，`staff.json/rests.json/audit.json` 逐字节对比；再（可选）统一口径跑真实页。风险：统一二值化会改低对比输入，需保留原阈值或 A/B |
| O2 | **staff 线 mask 缓存**：`pure_staff_line_mask` 每次重测线厚并全图扫描，当前在 head（`scan.cpp:349`）、flag（`flag_scan.cpp:197`）、connector（`connector_scan.cpp:205`）、slide（`slide_scan.cpp:182`）、accidental（`accidental_scan.cpp:152`）、dot（`dot_scan.cpp:54`）反复触发；`glyph_ink_without_staff_lines` 又各自 clone | 去掉 6+ 次全图线扫描与线厚估计；预期 staff 单格耗时可观（待 `staff.done.timings` 实测）。风险：各路径输入墨图不同（connector 已去滑线），只能共享线 mask 参数/结果。验证：`staff.json` 对比 + timings A/B |
| O3 | **`GlyphClassifier` 静态化**：每格 `build_tab_blocks` 构造一次（`blocks.cpp:23`），解码 33 张 16×24 模板+L2+5/6 签名（`tab_glyphs.cpp:162-208`）；模板为 const 数据 | 每格省 33×768 hex 解码+计算；共享对象只读、线程安全（`read_measure` 按格并行；`templates_for_deg` 已有先例）。验证：`test_tab_*`+TAB fixture 比对 `measure.json` |
| O4 | **Hough 前二值化/线位复用**：`detect_tab_slides` 重做 min/max+带二值化（`tab_slides.cpp:363-405`），与 `build_tab_band` 重复 | 每格省一次全图 min/max+带扫描。风险：扩展图本身须单独二值；base 复用需改 `TabScan` 暴露 ink。验证：`test_tab_slides`+输出逐字节比对 |
| O5 | **connector 批量连通域**：对每个候选符头对在 ROI 重跑 `connectedComponentsWithStats`+labels（`connector_scan.cpp:232-255`），最坏 O(H²) 次 | 密集和弦格减少重复连通域。风险：整图连通域会让原本被 ROI 切断的候选变成跨多符头大块，行为会变。验证：先记录每格 pair 数/`timings.connectors`，再跑 `test_connector_scan`+fixture 的 connectors 计数/`staff.json` |
| O6 | **audit 只留必要 mask**：`audit_masks` 多次 clone/bitwise/countNonZero 且 `merge_evidence_components` 再跑全图连通域（`audit_masks.cpp:280-322,337-367`）；仅 dump/review 运行 | 导出/审核耗时下降；只做等价重构，`audit_test`+真实 fixture 逐字节比较 `audit.json`，`measure_audit_sum` A/B |
| O7 | **rest 响应/灰度统计复用**：`scan_line` 每次为模板建 `RestResponse`+masks（`rest_template_match.cpp:322-425`）；`rest_weighted_zncc` 两遍扫描重复统计 `dark_count`（88-151）；`find_multi_rests` 逐 x 用 `score_at` 复算 | 收益有限（小图）；改 `near_gate` 阈值易误伤。现有 `test_rest_response` 可作护栏，先做等价重构 |
| O8 | **死读取/死开关清理 + env 缓存**：`compact_templates`、`AuditOptions` 两字段、`ratio_max`、`gap_px`；热循环里逐次 `std::getenv`（`beam/scan.cpp`、`candidates.cpp`、`blocks.cpp` 等） | 代码更短、热路径少 getenv、降低误读。风险：删 API 字段有兼容面（spec 已注明部分）；env 可保留但缓存为 static bool（注意线程安全）。验证：编译+单测 |
| O9 | **合并循环 O(n²) 收敛**：`merge_bands`（`band.cpp:274-304`）、`merge_fragments`（`rest_candidates.cpp:115-133`）、`slide_scan.cpp:292-306` 均“改了重头扫” | 大格减少重复拟合/分配；改顺序可能变合并结果，需保持 left-to-right 语义。验证：加 3+ 带/碎片合并单测并对比 `staff.json`/`rests.json` |
| O10 | **半分辨率模板缓存**：`collect_coarse_candidates` 每次模板循环内 `cv::resize`（`head/scan.cpp:105-109`） | 每格少 16 次小 resize，微不足道；仅等价缓存，`staff.json` 对比 |

## 5. 做得好的部分与重构红线

**做得好**：单位归一化意识强（TAB 用 spacing、staff/rest 用 deg，阈值多带实测来源，如 `beam/adaptive.cpp:15-24`、`flag_internal.hpp:15-19`、`head/internal.hpp:37-70`）；失败/弃权分层清晰（整格 abstain vs 单块 evidence；`read_measure.cpp:44-90`、`rests.cpp:205-230`、`MeasureCell.index` 单入口 `api.hpp:681-698`）；`MeasureCell` 把三份子结果按 index 绑定（`api.hpp:676-704`），dump 各自稳定排序+`json_number` 量化，注释明确“键序改动同步 golden”（`api/json.cpp:12-15`）；可解释性充分（拒绝候选/救援分数/原因码保留 evidence，`symbols/heads.cpp:75,114,151-157,180`、`rests.cpp:241-268`、`read_measure.cpp:96-115`）；算法可回滚/可标定（多级 rescue、`test_head_scan_rescue`、`test_rest_response` 钉“响应图==精确 score_at”、`test_beam_merge`、`test_staff_fixture` 真实页计数）；复用做对的地方：临时记号直接复用休止模板（`accidental_scan.cpp:57-59`）、`staff_common` 统一谱线擦除入口、`warning_json` 统一 warning、生产代码无跨层 include。

**重构红线**：修 TAB/mute/坐标帧前先补失败用例，不允许只调阈值/换算而不加回归（P/V 标定敏感）；`measure/staff/rests/audit.json` 的 schema、键序、浮点量化是 writers/assessment/review 的跨层契约，改结构必须同步 `docs/spec/measure_spec.md`、schema、golden 并保留兼容字段；不得把 staff 内部头/OpenCV 类型暴露到 public API；新符号类型必须同步 audit mask、dump、review 三处（slides 即反例）；不要为了删 `keep_crop_sub_images=false` 路径而丢掉现裁 fallback——修 #2 应让两条路径等价，而不是把 dump-only 行为当基线。

## 6. 测试拓扑与缺口（当前）

- 目标：`aiaomr_measure` + 默认 `aiaomr_measure_tests`（unit+api 全进一个可执行）；`aiaomr_measure_diagnostics` 在 CMake 中 `DISABLED TRUE` 且 diagnostics 源不进默认 target（`src/measure/CMakeLists.txt:13-36`）——`tab_assessment_test.cpp` 实际只能手动构建运行。
- 真实页 fixture 全 env-gated：`AIAOMR_STAFF_FIXTURE_DIR`（`test_staff_fixture.cpp` 6 用例、`test_rest_response.cpp`、`audit_test` 1 用例）、`AIAOMR_MEASURE_AUDIT_FIXTURE_DIR`（audit_test 3 用例）；无 env 时 `SUCCEED` 跳过。默认 `ctest` 绿不等价于真实页回归。measure 测试目录无 `fixtures/`；`tests/` 顶层无引用 measure 的 C++ 跨层测试；Python 侧评估在 `python/aiaomr_assess/{measure,staff,tests}`（本审计未逐行覆盖）。
- 强覆盖：TAB 括号/“1”区分、滑音几何与绑定、符头救援/空心/全音符、梁自适应/合并、符尾湾、连音弧几何闸、跨小节 tie 挂右格、audit 像素统计与确定性、staff dump schema/双跑一致、cells 聚合顺序。
- 关键缺口（对应上文）：1 条 TAB 线；多行+`keep_crop_sub_images=false` 的 staff/rests/audit；非零 `staff_local_box/tab_local_box` 的 audit 坐标；滑线/加线/被拒 evidence 的 audit 指标；mute/X 与数字被 X 抢；邻域 margin 滑线；rest 多行+首格 tab 偏移；connector 上半谱表；`cross_measure` 新路径。多数可用现有 fixture + 小型结构测试补，无需合成真实页。

## 7. 过时/已修项与文档漂移（不要按旧文档报缺陷）

- **已修/当前设计**：`ReadOptions.enable_ai_review` 已从代码删除（计划 `docs/archive/review/20261201stupid_code_audit.md:244` 记录），outline §1.5:105 仍写它——以代码为准；`ReadOptions` 现只有 thresholds（`api.hpp:653-656`）。四/八的形态学钩族已删，四/八/十六/三十二改由模板产出（`rests.cpp:272-273`、`rest_template.cpp:15-17`）；64 分仍未做（`kSixtyFourth` 仅有枚举/名称映射/配置键名：`api.hpp:127`、`rest_candidates.cpp:329,343`、`rest_config.cpp:60`；measure 内无生产者）——AGENTS“64 分待做”准确，`api.hpp:6` 把 64 列进已支持属过时。audit 的 uncovered candidate/site 是 task-80 主动删除，`candidates_removed=true`、`AuditOptions.min_candidate_area_deg2/max_candidates` 仅兼容保留（`measure_spec.md:288-306,345-346`）；不要当“漏实现”，可当 deprecated 清理候选。旧计划 `sub.box = row->box`（`docs/archive/plan/20261121single_source_plan.md:242`）在当前 `merge.cpp`/`rests.cpp` 已不见。
- **当前仍存在的文档漂移**：
  - `api.hpp:723` 写 `staff.json schema_version=4`，实际 5（`staff_dump.cpp:212`、`staff_dump_test.cpp:145`、`measure_spec.md:245`）。
  - `api.hpp:119` “附点不在本期”已过时：`StaffRest.dotted/dot_count/dot_boxes` 与 `detect_rest_dots` 已实现（`rests.cpp:367-371`、`rest_dots.cpp`）。
  - `measure_spec.md:65` 写“mute 当前无样本、恒 false”，与同文档 §4 的 X 分类（126-128）及代码冲突；§7:398 同样过时。
  - `measure_spec.md:11,407` 说“不做跨小节连音/五线谱 tie 弧未接入”，但 `cross_measure.cpp`/`connector_scan.cpp` 已接入；§7:395 说“附点休止不产出”，但 `rest_dots.cpp` 已产出。
  - `measure_spec.md:53` 的 `MeasureContext.video_scale` 已不存在（`api.hpp:113-117` 只有 strings/time_*；M3 统一几何）。
  - `measure_spec.md:183` 写 WZNCC 相对门 `×0.85`，代码是 `0.80`（`head/verify.cpp:194-197`）；`measure_spec.md:177` 写候选生成 raw NCC 低门 `0.35`，代码是 `0.45`/粗筛 `0.45`/回全分辨率 `<0.50` 拒（`head/scan.cpp:103,167,180`）——需确认以哪版标定为准并同步（含 `head/internal.hpp:37-45` 注释）。
  - `outline.md:106-107,109` 仍写“逐拍时值/休止→连音”“多行按 rows 逐行读并合并”作为当前步骤；当前 TAB 只做数字/滑音（`read_measure.cpp:11-13`），多行合并受 #2 的 keep 开关限制；AGENTS §1.4“节奏暂停”与实现一致。
  - `measure_spec.md:393-394` 称临时记号 `notehead_index=-1` 表示右侧符头漏检，当前 `associate_accidentals` 只输出已关联项（`accidental_scan.cpp:279-286`），代码不会产出 -1；属旧语义。

## 8. 未覆盖与未验证

- 未运行任何 build/ctest/诊断/真实页评估，**所有性能收益均为预期**，无实测 ms；`staff.done.timings` / `measure_rests_sum` / `measure_audit_sum` 可作后续 A/B 入口（`pipeline_measure_stages.cpp:169-182,264-265`）。
- 未覆盖：`rest_template_data.inc`、`accidental_template_data.inc`、`tab_glyph_templates.cpp` 模板数据标定/来源；`rest_candidates.cpp` 的 Otsu 与全部 hooks 阈值；`flag_bays` 白区几何标定；`audit_masks` 各常量对真实页敏感度；`beam` 阈值组合；`tools/check_layers.py` 完整扫描逻辑（仅核对 measure 契约段）；`src/cli` 全部 review 渲染坐标（只抽查 `staff_frame_of`）；Python `aiaomr_assess` 的 measure/staff 评估实现。
- 未读取/核对图像 fixture（无 dump 样本可看；按只读约束未生成/未跑 CLI）。文中“可能/风险”均基于代码路径与现有测试缺口，需按 §4 方法在真实 fixture 上确认。

## 9. 最重要 5 条（给 lead 的摘要）

1. **P0 `tab_spacing` 单线越界 UB**：`tab/digits/band.cpp:18-28` + `tab/geometry.cpp:33-42` + `api/read_measure.cpp:58-70`；1 根 tab 线即读空 vector。加 guard + 1 线 API 测试。
2. **P1 多行合并被 `keep_crop_sub_images` 绑死**：`symbols/staff_symbols.cpp:57-61`、`symbols/merge.cpp:14-17`、`rest/rests.cpp:125-132` 要求 `row.image`，而默认运行 `row.image` 为空（`cli/pipeline/pipeline_stages.cpp:316-317`）；fallback 注释不可达，普通 run 与 `--dump/--review` 结果不同。补“多行+keep=false”用例。
3. **P1 audit 坐标双偏移**：`audit/audit_frame.cpp:51-54` 的 `staff_local_box` 偏移同时加到 crop.image 帧的 rests（`rest/rests.cpp:110,231-232`）与多行合并符号（`symbols/merge.cpp:40-98`）上（`audit_masks.cpp:167-259`）；review 已显式规避（`cli/review/review_page_build.cpp:31-36`）。补非零 offset 用例。
4. **P1 audit mask 语义失真**：`audit_masks.cpp:254-259` 把所有 `symbols/rests.evidence`（含拒绝候选）当已解释墨迹；同时未 mask `StaffSymbols.slides`、加线（`audit_masks.cpp:164-260`、`audit_metrics.cpp:57-68`）→ residual 双向偏差。先定义 accepted/rejected evidence，再补 slides/ledger mask。
5. **P1 闷音 X 无候选门控**：`blocks.cpp:91-94` 对所有候选 `allow_mute=true`，违背 `tab_glyphs.hpp:42-45`“仅 X 候选带”的设计；可致数字被判 `mute`（或 X 被判数字），且无 mute 单测。改传 `candidate->x_like` 并补测。（紧随其后：#6 margin 滑线贴边闸恒真 `api/tab_slide_binding.cpp:44-49`；#7 cross-measure 契约/清理不一致 `staff/cross_measure.cpp:123-137,157-159,216,224-235`。）
