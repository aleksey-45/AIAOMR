# Top 风险与算法结论独立复核（task-7 / verify-audit）

> 只读复核；未改业务代码、未跑全量构建/ctest/真实网络。所有探针写入 `build/tmp/audit/probes/verify/`（命令见各条，脚本/输出同目录）。
> 用了现有 `build/ninja/src/cli/aiaomr.exe`；另外独立实跑了 night_dancer 全链路 `--until write --dump`（10s）与 staff_gallery page1/page2 `--until measure --dump`。
> 源报告（本目录）：`layer_writers.md`、`layer_skeleton.md`、`layer_measure.md`、`layer_cli_recognition_python.md`、`cross_cutting.md`；台账：`evidence_ledger.md`；指标：`metrics.md`。

## 结论表（12 条）

| # | 判定 | 最短证据 |
|---|---|---|
| 1 | **confirmed**（含实跑） | **night_dancer truth 6 条跨小节 tie（bar 13/53/92/94/98/100 beat0）→ 输出 0 条**；`write.done` 恰在 crop 9/35/72/74/78/80 报 6×`tie_dropped`，crop↔展开小节映射正好=13/53/92/94/98/100；`rhythm.cpp:205,296-303,318-334`，`cross_measure.cpp:241-243`，`api.cpp:115-116,223-229` |
| 2 | **conditional**（部分 confirmed；"空拍不清"对 assembler 不成立） | write 探针复现：`tie_after_rest.gp5`=normal-rest-**tie**，`dead_tie.gp5`=normal-dead-**tie**，`empty_tie.gp5` 仅 `incomplete_beat`（validate 均放行）；assembler 休止 `continue` 不清 `previous_notes`（`rhythm.cpp:289-293`），dead 入链（`:28-36,244,355`），但 **空拍在 `:355` 被清空**；现有 truth 无休止后 tie/dead 样本 |
| 3 | **confirmed**（静态 UB；当前语料未触发） | `tab_spacing` 在 `tab_lines.size()==1` 时 `reserve(0)` 后取空 vector `[0]`（`src/measure/tab/digits/band.cpp:20-27`）；`check_line_geometry` 只拒空（`geometry.cpp:33-42`），`read_measure` 只查 `strings>0`（`read_measure.cpp:58-70`） |
| 4 | **conditional**（静态成立；当前语料无非 legacy 多行系统） | `keep_crop_sub_images=dump_crop||review_png_full`（`pipeline_stages.cpp:317`）；合并/逐行入口要求 `!row.image.empty()`（`staff_symbols.cpp:57-61`，`merge.cpp:14-17`，`rests.cpp:125-132`）；`row.image` 仅 keep 时填（`measure_cell_rows.cpp:321-323`）；实测 3 个 P dump 全为 `staff+tab` legacy、measure.rows 为空 |
| 5 | **conditional**（代码真实；现有语料未触发） | 双偏移代码：`audit_frame.cpp:51-54` + `audit_masks.cpp:237-259`；但实测 **137/137** 个 staff/crop 图对宽度相等 ⇒ `staff_local_box.x=0`（staff_gallery p1=22、p2=34、night_dancer=81），legacy 路径 y 恒 0；仅多行/整格切线失败退化成逐行切线时才会触发 |
| 6 | **confirmed**（含实跑计数） | night_dancer `rests.evidence`=412 `rest_near_note`+26 `rest_tab_overlap`+133 `rest_shape_unknown`=**571 个拒绝框**，全被 `audit_masks.cpp:254-259` 填进 symbol mask；拒绝来源 `rests.cpp:240-268,289-310`、`symbols/heads.cpp:62-82,113-117,178-185`；audit 无 slides/加线分支 |
| 7 | **conditional**（erase 机制真实，但**不是** 87 vs 88 的原因） | 87 vs 88：bar 26（6/8，宽 722）被 `measure_split.cpp:370-383` 尾格宽过滤丢弃（横线 run 3075-3079/3797-3801；盒宽 1495/1521/722；722×2<1495）；`clip_header` erase 仅在窄首格（`crop.cpp:305-323`），staff_gallery/kletka 未见触发迹象；print 链 8 条在 pre-WIP 88-cell 快照中已存在（首条 27≠26，印刷号弱锚定/printed=0），与丢格无关 |
| 8 | **confirmed**（机制；"静默"需限定） | 强制探针：purify 输出 7 个 `rows=[tab:5]` 系统；skeleton 报 `E_SKELETON_FAILED: no measure crop produced`，无原因 warning；`find_measure_boxes` 在 `staff_lines.empty()` 直接返回空（`measure_split.cpp:196-197`），`system_plan.cpp:75` 先入 meta、`:96-98` 直接 return；全 TAB 页是"泛化报错"而非成功，混合页才真静默 |
| 9 | **confirmed**（含实测） | `prepare_purify_options` 先 load 再覆盖：`stitch_domain` 恒由默认 `"ordered_sequence"` 覆盖（`pipeline_stages.cpp:68-74`，`options.hpp:49`）⇒ config 键永不生效；P 恒 `enable_denoise=false`、`min_deskew_deg=max(cfg,2.0)`（`:112-118`）；cfgA/cfgB 输出 PNG sha 完全相同（`0ECFF778…`） |
| 10 | **confirmed**（含实测） | night_dancer 同 run：`write.done.lossy_reasons`=8 个对象数组，`run.finished.lossy_reasons`=8（数字）（`pipeline_measure_stages.cpp:399-405,421-427`）；退出码实测 `--until/--class/--rows`→1、`--dump-level`→2、缺必填→106、无子命令→3，与 outline §3 的 3=参数错误不一致（`events.cpp:17-29`，`options.cpp:183-209`） |
| 11 | **conditional / 部分 false-positive** | 重叠属实（`harness_common.py:14-18`：yuai/stay_with_me 同时在 DEV），但 `split_of()` 优先 holdout（`:39-40`），`--split dev` 不含它们，默认单元去重（`harness_cli.py:26`）；holdout **有** `truth/audit_truth.json`（26/16/16 cells）且 da_shi 有 `stitch_truth.json`，harness 正用其评分（`harness_report.py:129-157`；`assessment.md:634-636`）；"无 truth"只对 manifest `"truth": null` 的 GP5/准确率门成立 |
| 12 | **confirmed**（契约违反；影响有条件） | `rhythm_events.cpp:140-142,243` 用 `crop.time_beats/time_beat_type`；skeleton 列为"dump/review 视图、不许下游据此做识别计算"（`skeleton/api.hpp:183-188,215-218`）；assemble 另走 `MeasureData.time_*`→`meta`（`assemble.cpp:293-308`）；但 CLI 把 `crop.time_*` 原样抄进 MeasureData（`measure_cells.cpp:34-35`），故生产链两源相等，分歧只出现在非 CLI/注入调用 |

---

## 逐条展开

### 1. 跨小节 tie 断链 — confirmed（实跑）
- 机制：`build_cell_rhythm` 每个 crop 新建 `previous_notes`（`rhythm.cpp:205`）；首拍 `tie_in` 只有在 `!previous_notes.empty()` 才延续（`:297-302`），否则走 staff 音高普通音；TAB 分支 `previous=-1` 必然 `tie_dropped`（`:318-334`）。而 `complete_cross_measure_connectors` 把跨小节弧挂右格 `tie_in`（`cross_measure.cpp:241-243,254-268`），`validate` 的 `last_fret` 跨小节保留（`api.cpp:115-116,223-229`）。因此跨小节 tie 永远产不出，且 validate 不拦。
- 实跑：`Run-Exe run --input assessment\P\bass\night_dancer\images --out build/tmp/audit/probes/verify/night_dancer --class P --provider stub --no-review --json --dump build/tmp/audit/probes/verify/nd_dump --dump-level full`（exit 0，10s）。`build/tmp/audit/probes/verify/night_dancer.out`：`write.done ... "measures":102 ... "lossy_reasons":[{"code":"tie_dropped","message":"measure 9..."},... 35,72,74,78,80]`（6 条）。
- 对照：`nd_ties.py` 解析 truth 与输出：truth 6 条 tie 全在 `(13,0),(53,0),(92,0),(94,0),(98,0),(100,0)`；输出 **0 条**；`nd_dump/skeleton/skeleton.json` 映射 crop 9/35/72/74/78/80 ↔ 展开小节 13/53/92/94/98/100 完全一致。
- 注意：bar 起点 TAB 印的是 `(3)`（见 `nd_dump/skeleton/measure_9.crop.png`），所以 `note.tied` 与弧 `tie_in` 两条线索都因 `previous_notes` 清空而失败；不只是 `cross_measure` 的问题。若右格首拍走"staff 音高"分支（无 TAB 列），甚至会写成普通音且不计 `tie_dropped`（`:303-308`）。
- 测试缺口：writers 仅测小节内 tie（`rhythm_test.cpp:106-128`）。

### 2. 休止/空拍不清、dead 入链 — conditional
- 证实部分：休止分支 `continue` 前不更新 `previous_notes`（`rhythm.cpp:289-293`），之后 `tie_in` 可接到休止前同弦音（`:297-302`）；staff 分支甚至不校验同弦/同品直接整拍复制前音（`:299-302`）。dead：`note_kind` 对 mute 返回 kDead（`:28-36`），`previous_notes=beat.notes` 含 dead；validate 对非 tie（含 dead）更新 `last_fret`（`api.cpp:230-232`），所以 dead 可做 tie 前音。
- 推翻/降级：**"空拍不清"对 assembler 不成立**——空拍 / 无音符事件最终在 `rhythm.cpp:355 previous_notes = beat.notes` 被清空（orphan 空拍同样 `:244`）。只有 validate 对 kEmpty `continue` 不清（`api.cpp:184-195`）。
- write 探针（仅 validate/encode，不经 assemble）：`tie_after_rest.json` → `tie_after_rest.gp5` bytes=1472 lossy=false，解析 beat=(normal,rest,tie,rest)；`dead_tie.json` → `dead_tie.gp5` bytes=1469 lossy=false，beat=(normal,dead,tie,rest)；`empty_tie.json` → `empty_tie.gp5` 仅 `incomplete_beat` warning/lossy，tie 被放行。
- 触发频度未知：现有 truth 中 tie 全部"after note"或"bar-start"（`tie_ctx.py`），**无休止后 tie、无 dead 样本**（measure_spec 也记 mute 无样本）。故列为条件成立：逻辑与 write 复现 confirmed，运行时影响未实测。

### 3. tab_spacing 单线空 vector 下标 — confirmed（静态）
- `tab_spacing`：`spacings.reserve(tab_lines.size()-1)`；size==1 → reserve(0)、循环不执行、`std::sort` 空、`spacings[0]`（`band.cpp:20-27`）越界读，UB。
- `check_line_geometry` 只拒 `empty()`（`geometry.cpp:33-35`），对 size==1 继续走到 `tab_spacing`（`:42`）；`read_measure` 只校验 `context.strings>0`（`read_measure.cpp:58-60`），`scan_tab_digits` 的 `<2` 闸更靠后（`tab_digits.cpp:24-27`）。
- 触发条件：上游给出只有 1 根 TAB 线的 crop（`strings==1` 或裁剪缺线）。当前 4/5 弦语料未见；无 1 线单测。修复最小改动是 `tab_spacing` 首行 `if (tab_lines.size()<2) return 0.0;`。

### 4. 多行 + keep_crop_sub_images=false — conditional
- `keep_crop_sub_images = dump_crop_images(run) || review_png_full(run)`（`pipeline_stages.cpp:317`）；普通 run（无 dump、无 review）为 false，`--dump-level json`/`--review-level minimal` 也是 false。
- 多行（非 legacy，即 `rows` 不是恰好 `[staff,tab]`，`measure_cell_rows.cpp:401-407`）时，`row.image` 只在 keep 时填（`:321-323`）；`read_staff_symbols` 只要看到任一 staff 行 `!row.image.empty()` 才调 `merge_staff_rows`（`staff_symbols.cpp:57-61`，`merge.cpp:14-17`），否则走单行路径：`staff_input` 取首个 staff 行（`crop_input.cpp:9-18` + `staff_local_box`/`staff_image`）。rests 同样要求 `!row.image.empty()` 才进多行合并（`rests.cpp:125-132`），否则退回整格单行路径（用 `crop.image` + 首行 `staff_lines`），即 rest 不是"只看首行"而是"整格图 + 首行线位"，同样与 keep=true 不同。
- 语料实测：staff_gallery（p1/p2）、night_dancer 全部为 legacy `staff+tab`，`measure.rows` 落盘为空（`measure_cell_rows.cpp:159-230` 不填 rows）；三个 P dump 的 systems 行类型均为 `staff+tab`。故当前 P 语料不触发；V 多行/钢琴双谱表未验证。

### 5. audit 双加 staff_local_box — conditional（现有语料未触发）
- 代码真实：`resolve_crop_frame` 取 `staff_local_box.x/y`（`audit_frame.cpp:42-55`）；`build_symbol_shape` 把同一偏移加到 symbols **和 rests/rests.evidence/symbols.evidence**（`audit_masks.cpp:167-236,237-259`）。而 rests 的 box 在 `crop.image` 帧（`rests.cpp:110,314-327`），多行合并后的 symbols/rests 也已是 `crop.image` 帧（`merge.cpp:40-98`，`rests.cpp:159-177`）。
- 但触发面被源报告高估：对 137 个已观测 cell 做 `staff.png` 与 `crop.png` 宽度比对（`widthcheck.py`），**全部相等** ⇒ legacy 路径 `staff_local_box.x=0`（`staff_local_box.y=0` 由 `measure_cell_rows.cpp:205-206` 固定）；staff_gallery 首格虽有 header 裁切/签名裁切，但整格切线成功后 `boxes[0].x` 同步右移，`local_box.x` 仍为 0。只有"整格切线失败→逐行切线"（fallback/签名 cut 未成功）或多行系统（逐行 header 切线）时 `local_box.x≠0`；多行系统当前语料未出现。
- 相关：CLI review 已按多行规避（`review_page_build.cpp:31-36`）。建议保留为待补测试项，而不是"当前 P 输出已偏移"。

### 6. audit 把 rejected evidence 当已解释墨迹 — confirmed
- `build_symbol_shape` 无差别填 `rests.evidence`（`audit_masks.cpp:254-256`）与 `symbols.evidence`（`:257-259`）。这些 evidence 大量是拒绝记录：`rests.cpp:240-268,289-310`（`rest_near_note`/`rest_tab_overlap`/`rest_shape_unknown` 等，push 后 `continue`）；`symbols/heads.cpp:62-82,113-117,178-185`（`notehead_top_edge_fragment`/`notehead_off_staff`/`notehead_flat_shape`）。evidence 结构无 accepted/rejected 字段。
- night_dancer 实测（`summarize_nd2.py`）：`rests.evidence` = 412+26+133 = **571** 个拒绝框；staff.evidence 该曲为空。全部进入 symbol mask。audit summary：`symbol` mask 均占 0.3822、`explained_coverage=0.9845`、`unexplained=0.0155`；81 个 warning 全为 `mask_blindspot`(76)+`audit_skipped_multi_rest`(5)。方向上只会压低 residual（漏报），不是双向中的"抬高"。
- 同一 `audit_masks.cpp` 无 StaffSlide/加线 mask（无 `slides` 分支；`build_hard_structure` 仅 staff/tab 线与边界），故滑线/加线会稳定进 residual（反向偏差）。建议只把已产出符号进 mask 或给 evidence 加 accepted 语义，并补 slides/ledger。

### 7. clip_header erase 与 87 vs 88 — conditional；**归因于尾格过滤，不是 erase**
- erase 机制静态属实：`cut_system_header` 在 marks/printed/拍号事件之后（`system_plan.cpp:100-126`）；`clip_header` 在 `first.width*5 < boxes[1].width` 时 `boxes.erase(begin)`（`crop.cpp:305-323`）；之后 `fill_measure_meta` 用新 `box_index` 取旧 `printed.boxes`（`measure_cell.cpp:316-330`）、`map_system_marks`（`system_plan.cpp:173`，`marks.cpp:17-22`）、拍号事件按旧 box 编号（`timesig_events.cpp:254,262`）都会错位。触发条件是"窄首格"（注释所指拍号数字被切成窄条）。
- **staff_gallery 87 vs 88 另有原因**：`skel_gallery` 23 systems/87 cells。系统 9（page2 第 2 行）实际有 bar 24/25/26：柱扫描（`colscan.py`，page_002 staff y862..985、tab y1098..1236）得竖线 run `59-63, 1555-1558, 3075-3079, 3797-3801`，滤波前盒宽 ≈1495/1521/**722**；`measure_split.cpp:370-383` 以"尾格宽×2 < 中位数"丢掉 722 的 bar 26（722×2=1444<1495）。之后 `clip_header` 把首格左缘从 61 裁到 174，得 bar 24 box [174..1536]，与 JSON 一致。
- 证据链：`printed_chain_broken` 8 条为 pre-existing（pre-WIP 88-cell 同 8 条，首条 27≠26）；truth bar 26（6/8）丢失；印刷 27–29/输出第 26–28 格读成 4/4；truth bar 30 的 3/4 提前到输出第 29 格；后续拍号整体前移一格（下一个 6/8 在 truth bar 49/输出第 48 格，12/8 在 truth bar 83/输出第 82 格）（skeleton `time_signatures` 无 bar26）。`printed_chain_broken` 8 条由印刷号弱锚定/printed=0 引发，非尾格丢失后果，亦非索引错位。
- 结论：clip_header erase 在 staff_gallery/kletka 无触发迹象（首格 printed 均>0、`staff_local_box.x=0`；erase 会把系统首格换成旧第二格并取到旧 printed[0]）。87 vs 88 应标"measure_split 尾格宽启发式丢真小节"，并作为新发现加入 backlog；erase 仍是条件性缺陷，需补窄首格测试或在现有语料中寻找触发样例。

### 8. TAB-only system 被跳过 — confirmed（机制）
- 强制探针（`probe_tabonly.bat`）：`aiaomr run --input assessment\P\bass\kletka\images\page_001.png --out build/tmp/audit/probes/verify/tabonly --class P --provider stub --rows tab --detect-systems --until skeleton --no-review --json` → exit 1，`run.failed {"code":"E_SKELETON_FAILED","message":"skeleton: no measure crop produced"}`。
- `probe_tabonly2.bat`（`--until purify --dump`）显示 purify 合法产出 7 个系统，全部 `rows=[('tab',5)]`；skeleton 的 `find_measure_boxes` 第一行 `if (gray.empty() || system.staff_lines.empty()) return boxes;`（`measure_split.cpp:196-197`）令 boxes 空；`process_system_plan` 已先 push `layout` 到 `meta.systems`（`system_plan.cpp:75`）再 `if (boxes.empty()) return;`（`:96-98`），无 warning。`build.cpp:194-204` 只在"无 system"时拼 warnings；"无 measure"只给泛化消息。
- 修正措辞：整页 TAB-only 时不是"静默成功"，而是以泛化 E_SKELETON_FAILED 失败且不给出根因；混合页（部分系统有 staff、部分为 TAB-only）才会真正静默跳过。现有语料未见 TAB-only 系统（观测三份 dump 全为 staff+tab）。

### 9. CLI 覆盖 config — confirmed
- `prepare_purify_options` 先 `purify::load_options(config)`（`pipeline_stages.cpp:61`），随后 `stitch_domain` 无条件按 `run.stitch_domain_arg` 赋值（`:68-74`）；该参数默认 `"ordered_sequence"`（`options.hpp:49`）且无"是否显式传入"判断 ⇒ `configs/purify.toml` 的 `stitch_domain` 永不生效。
- `cls==P`：`options.enable_denoise=false` 无条件（`:114`）；`min_deskew_deg=max(cfg,2.0)`（`:117`）——cfg 的 0.5 被抬到 2.0，≥2.0 的 cfg 值仍生效（所以"min_deskew 被覆盖"只在 <2.0 时成立）。V 还强开 `stitch_gaps/clean_video_ui/system_stitch`（`:75-79`）；`keep_page_mask` 被 CLI 改写（`:87`）。
- 实测：lead 的 cfgA（denoise=true,min_deskew=0.5）与 cfgB（false,4.0）在 P 页上输出 PNG sha 均 `0ECFF778…`、report 相同；与"denoise 被强制 false"一致（min_deskew 4.0 因页面无倾斜未体现）。
- 附带：`--config` 为顶层段整段替换而非深合并（`config.cpp:167-179`）；`configs/*.toml` 相对 CWD，缺失静默跳过（cli 审计 P1-1）。

### 10. 事件 lossy_reasons 不一致 + 退出码 3 契约 — confirmed
- 实跑 night_dancer：`write.done` 的 `lossy_reasons` 是 8 个 `{code,message}` 对象（`pipeline_measure_stages.cpp:399-405`）；同 run `run.finished` 的 `lossy_reasons` 是 `8`（`:421-427`）。`write` 子命令同样数组（`write_command.cpp:63-69`）。两者含义不同（数组 vs 计数），且 outline 只提 `write.done` 暴露 lossy（outline:139-140），未定义该字段双口径。
- 退出码实测（`probe_exit.bat`，exit 文件在 `verify/exit_*.txt`）：无子命令→3；`--until bogus`→1、`--class bogus`→1、`--rows bogus`→1；`--dump-level bogus`→2；缺 `--input`→106、缺 `--score-doc`→106；`write --score-doc 不存在`→1。outline §3:256 写"3=参数错误"，实际仅"无子命令"为 3；参数错误分散在 1/2/106（`events.cpp:17-29`，`options.cpp:183,187-197,208-209`，`pipeline.cpp:32-43`）。CLI 审计实测未知选项=109，与此一致。
- 另：`--strict` 失败走 kWriteFailed→2，符合 2=写出失败；但"参数错误=3"契约整体不成立。

### 11. HOLDOUT/DEV 与 truth — 重叠 confirmed，但"无 truth 的样本外指标"不成立
- 重叠属实：`HOLDOUT_UNITS=(da_shi_sui_xiong_kou,stay_with_me,yuai)`、`DEV_UNITS=(kletka,night_dancer,old_man_and_sea,staff_gallery,hanabi,parade,yuai,stay_with_me)`（`harness_common.py:14-18`）。
- 但当前不污染：`split_of` 对 HOLDOUT 优先（`:39-40`），`--split dev` 跳过 yuai/stay；`harness_cli` 默认 `dict.fromkeys(HOLDOUT+DEV)` 去重（`harness_cli.py:26`）；因此 `--split dev` 实际 6 个单元，`--split all` 不重复计数。重叠是清单自相矛盾/后续误用风险，不是当前口径错误。
- "无 truth"只对 GP5 truth 成立：三首 manifest 为 `"truth": null` 且无 `truth.gp5`，所以不在 assessment 9/9 准确率硬门（`assessment.md:49`）；但三首均有 `truth/audit_truth.json`（da_shi 26 cells、stay/yuai 各 16 cells），da_shi 另有 `truth/stitch_truth.json`；harness 用 `audit_truth_path`/`stitch_truth_path` 读取并评分（`harness_report.py:129-157`），docs 6.4.7 也给出 holdout 的 truth sha/anchor/指标表（`assessment.md:634-636`）。
- 因此证据台账"holdout 仅 smoke / 没有带 truth 的样本外指标"是**误读**：holdout 的 audit/stitch 指标是 truth-anchored 的样本外指标（只是 audit truth 规模小、非 GP5 note 级）；建议表述为"holdout 无 GP5 准确率 truth，但 audit/stitch 有最小 truth 且被 harness 使用"。

### 12. writers 读 crop.time_* 违反 skeleton 契约 — confirmed（影响有条件）
- 契约：`skeleton/api.hpp:183-188` 把 `time_*` 与 `box/page/system/printed/multi_rest_count/header_clipped/tab_box` 列为"dump/review 视图，不许下游据此做识别计算"；`:215-218` 明确 `time_*`。writers 在 `rhythm_events.cpp:140-142`（`bar_ticks_for_crop`）与 `:243`（full-bar rest）直接读 `crop.time_beats/time_beat_type`；`rhythm.cpp:143-148` 在 0 时回落 3840。assemble 则优先 `MeasureData.time_*`，再 `meta.time_signatures`（`assemble.cpp:293-308`），形成双源。
- 真实影响限定：CLI 构造 `MeasureContext` 时把 `crop.time_beats/time_beat_type` 原样传入（`measure_cells.cpp:34-35`），故 `MeasureData.time_*` 与 crop 相等；skeleton 的 `crop.time_*` 又在 `propagate_time_signatures` 中由同一 effective time 写入（`marks.cpp:194-195`），meta 也由它派生（`:201-212`）。所以当前产品 CLI 不会出现"crop 4/4、data 3/4"的分歧；该分歧只在非 CLI 调用/手工注入或未来拆分字段时出现。
- 补充点：writers 还读同被列为 view-only 的 `crop.box`（页面 x 换算，`rhythm_events.cpp:42-58`）与 `multi_rest_count`（`rhythm.cpp:149`、`assemble.cpp:282`）；skeleton 把 writers 合法需要的 `box`/`multi_rest_count` 与不合法需要的 `time_*` 混成一张"view-only"清单，说明**契约本身需要拆**（writers 审计 P1-2 也提到），不能只修 time_*。

---

## 补充反例/新发现（复核过程中所见）

1. **measure_split 尾格过滤丢真小节**（见 #7）：`measure_split.cpp:370-383` 用"尾格宽 < 中位宽/2"丢尾格；staff_gallery 的 bar 26（6/8、窄小节）被丢，truth bar 26 的 6/8 丢失、其后拍号整体前移一格。属独立于 clip_header 的新问题，建议列为 P1 并补"窄尾小节"金丝雀。
2. **`--no-review` 仍发 `review.render`**：night_dancer 命令带 `--no-review --dump`，输出仍有 `review.render` 事件与 `run.finished.review_render_ms=17.748`（dump 路径内部渲染了 review），与 cli 审计 P1-3 一致；说明 review/dump 口径仍混。
3. **`write` 探针只覆盖 validate/encode**：`aiaomr write` 不经 `assemble_layout`，所以 tie_after_rest/dead/empty 探针证明的是写层校验放行；运行时 tie 链问题以 night_dancer/静态为准（#1/#2）。
4. **staff_gallery 的 `measure.rows` 在 JSON 中为空**（legacy pair 不填 rows，`measure_cell_rows.cpp:159-230`），而 dump 的 `measure.crop/staff/tab.png` 仍导出；依赖 `rows` 的审查/回归对 legacy 系统看不到行结构（与 skeleton 审计 P2-20 一致）。

**总评**：6 个原始报告里，1/6/9/10/12 的核心结论经独立复核成立（1/6/9/10 还有新实跑证据）；2 需降级并纠正"空拍"表述；4/5/7 是真实条件性缺陷但当前 P 语料未触发，且 7 的 87 vs 88 归因应改为尾格过滤；8 需把"静默"限定为混合页/无根因 warning；11 的"无 truth 的样本外指标"是误读，应改为"无 GP5 truth，但 audit/stitch 有最小 truth 并被 harness 评分"。
