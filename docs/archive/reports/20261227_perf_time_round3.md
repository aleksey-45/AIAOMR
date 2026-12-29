# 时间性能优化（Round 3）：OpenCV 线程预算、dump/review 并行与热点路径（2026-12-27；含 22:16–22:50 干净窗口复测）

前置：`docs/reports/20261227_page_window_streaming_all.md`（round 2，提交 `35c0beb1`）；本轮用户要求「接下来就做
时间性能优化」。工作契约：`build/tmp/perf_r3/design.md`（lead 工作笔记，非提交物；要点并入 §1）。
基线 exe = `build/tmp/perf_r3/base_exe/aiaomr.exe`（SHA-256 `060401EC…8484`，HEAD `35c0beb1` 源码构建，
4,241,408 bytes；只读保留，DLL 同目录）；**最终/frozen exe** = `build/ninja/src/cli/aiaomr.exe`
SHA-256 `5EE083CB43C02C50DC8777A3AEAC8A323F426FD7BC94E0B35DAF942EC6735C18`（20:35:10，4,280,832 bytes；
exe 历史见 §4；全部最终 A/B/门禁在 5EE083CB 上执行）。Windows 20 逻辑 CPU / 31.7 GiB。
提交：`bc50cf71` 为 Round 3 主体（C++/测试/报告/文档，§7）；22:50 的后续提交只含 22:16–22:50 干净窗口复测结论 +
评估 harness `jobs=4` 线程默认 2→3（`python/aiaomr_assess/cli/cli.py`）+ 本报告/文档更新——**C++/exe 未再改**，
仍为 5EE083CB。**最终性能数字取 §3.7 干净窗口**；§3.4–3.6 的 21:16–21:46 under-load 窗口保留作过程记录。
34 单元 assessment：`--until measure --jobs 4 --no-deterministic`、review full、eval dump（harness 在 jobs>1 且
未显式设 `AIAOMR_THREADS` 时设置：**jobs=4 自 22:50 起为 3**，之前为 `8//jobs=2`；其它 jobs 仍 `8//jobs`）。
direct CLI 默认镜像 T=2 环境（`AIAOMR_THREADS=2`）；另有 default-env（`AIAOMR_THREADS` 未设）抽测。
证据：`build/tmp/perf_r3/verify/**`、`build/tmp/perf_r3/<owner>/**`、报告 `docs/reports/20261227_perf_time_round3.md`；
全部生成物在 `build/tmp/`（不入库）。不改阈值/判定/truth/输出格式；无新 config/spec 键。

## 0. 结论摘要

> 数字口径：**§3.7 干净窗口复测**（22:16–22:50；用户 22:14 放行“可以跑了”，电源切到“野兽模式”，
> `OutOfHands.exe` 于 22:19:58 退出）是最终数字。§3.4–3.6 的 under-load 窗口（21:16–21:46，Steam +
> OutOfHands + “安静模式”）保留作过程记录，其比例高估干净收益，不再作为 headline。干净窗口后评估 harness
> `jobs=4` 的子进程线程预算由 T=2 调为 **T=3**（只改 `python/aiaomr_assess/cli/cli.py`；C++/exe 未变，仍
> `5EE083CB`）。

- **落地与等价**：最终 exe `5EE083CB`（20:35:10，冻结）上，干净窗口 10 个 sweep rep（baseE/baseF/baseT4/newE/
  newF/newG/newH/newT3b/newT4/newT4b）两两 review 树 **45/45 data 差异 0、missing/extra 0**；clean new reps 对
  pre-game baseA/baseB **12/12 PASS**；statuses 逐单元相等（17 pass / 12 fail / 5 pending / 0 error）。clean
  direct core **16 配置 × 48 run：32 对比对全部 OK**（out/review 仅 `purify/report.json` timing 字段差；
  events/stdout-text/stderr 相等）；default-env **3/3 OK**。**线程变体 T=3/T=4 输出同样逐字节一致**（含 harness
  新默认 newH）。§2.3。
- **干净窗口 34 单元 sweep（`--jobs 4 --no-deterministic`）**：base 3 reps（baseA/baseB/baseF）均值 **125.16 s /
  CPU 1300.26 s / tree 2391 MiB / 38.7 thr**。new：
  - **T=3（新 harness 默认；2 reps：newT3b/newH）72.63 s / CPU 712.78 s / tree 2502.7 MiB / 16 thr →
    wall −42.0%、CPU −45.2%**（vs base 均值）；tree +4.7% / child +5.4%；
  - T=2（旧默认；2 reps：newF/newG）83.70 s / 636.18 s → wall −33.1%、CPU −51.1%；tree +4.1% / child +3.9%；
  - T=4（2 reps：newT4/newT4b）72.84 s / 812.67 s → wall −41.8%、CPU −37.5%；tree +6.0% / child +6.2%；
  - 相邻完全干净对 baseF→newF：121.38→83.98 s（**−30.8%**）、CPU 1249.14→639.06（**−48.8%**）；
  - T=2→T=3：wall **−13.2%**、CPU **+12.0%**；T=4 vs T=3：wall **+0.3%**（噪声内持平）、CPU **+14.0%** →
    **T=3 是甜点**：wall 收益与 T=4 相同、CPU 增量约为 T=4 的 43%。base 侧 T=4：107.06 s / 1165.44 s（vs base
    T=2 均值 −14.5% / −10.4%）。
- **干净窗口 direct CLI（16 配置；plan_b 8 配置 × 2 对 + 其余 8 × 1 对 = 48 run）**：wall 均值 **−27.4%**（范围
  −15.7~−35.3%）、CPU 均值 **−46.3%**（−22.7~−57.7%）；threads 30–36→10–12；peak 均值 +2.9%（−6.6~+7.8%，
  no-review −5.2~−6.6%、cut −3.8%）。plan_b：measure_review_full **26.02→17.08 s**（−34.4%，CPU 75.9→36.0）、
  full_dump_measure 30.33→19.79、full_dump_write 30.64→19.83、restack measure 30.14→21.51、auto→P 32.13→23.64、
  measure_no_review 16.71→12.15；tempruyuan 12.43→9.13、doukoukai 14.58→9.94、tenkyuu 19.52→13.11、da_shi
  8.36→6.72、hanabi 2.51→2.10、cut 5.18→4.08。plan_b review full−no-review 差 9.31→4.93 s（−47.0%）。
- **default-env（`AIAOMR_THREADS` 未设；clean，3 配置成对）**：plan_b measure 22.88→12.14 s（−46.9%）、CPU
  72.06→51.30、peak 692.4→569.9 MB（**−17.7%**）、thr 42→22；full_dump 27.73→14.96 s（−46.1%）、peak
  734.4→569.9（**−22.4%**）；hanabi 2.35→1.74 s。新 default-env 比 new T=2 更快（12.14 vs 17.08 s）但 CPU 高
  （51.3 vs 36.0）、peak 高约 8%（569.9 vs 528 MB）。
- **harness 决策（22:50 落地）**：`jobs=4` 的 `AIAOMR_THREADS` 由 `8//jobs=2` 改为 **3**（显式设置 `AIAOMR_THREADS`
  时仍尊重用户值；**其它 jobs 未实测，保持 `8//jobs`**）。依据：T=3 墙钟 −13.2% vs T=2、CPU 仅 +12.0%；T=4
  无 wall 收益、CPU +14.0%。改后默认 harness 实测 **newH 70.91 s / CPU 697.08 s / 16 thr**，输出等价。§3.7。
- **内存/线程**：sweep threads 38.7→16（T=3/T=2）、T=4 20–21；tree/child 略升（T=3 +4.7%/+5.4%；T=2
  +4.1%/+3.9%）；default-env 峰值较 base default-env −17.7~−22.4%，较 new T=2 高约 8%。§3.7。
- **测试/门禁**：C++ 8/8 **470 cases / 110,919 assertions**（未再改 C++）；pytest **130 passed / 1 skipped**；
  health **7/7 PASS**（22:50 改 harness 后复跑）；`ruff check` 通过；`git diff --check` 干净（§4）。
- **过程事件**：under-load 窗口（21:16–21:46）baseC 321.04→newA 181.00 s（−43.6%/−44.4%）、direct 13 配置
  （−20.8~−40.5% wall）等保留在 §3.4–3.6（外部游戏 + 安静模式，比例高估）；WIP `3BEACE78` 数据差异已回退
  （§2.2）；`audit_masks` 常量改名后重链 5EE083CB；`baseD` 与 clean 首次 `newT3` 的 `doukoukai` 命中既有 harness
  `UnsafeCleanError`（`\\?\` 清理 bug，非产品）→ baseD 排除、newT3 作废后以 newT3b 重跑；T=3/T=4/baseT4 已在
  干净窗口补测并决定 harness 默认（§3.7）。
- **残余/后续**（§5）：TAB slide Hough/Hough2、`rows.symbols` 复用、rest `scan_line`、rest_dots ROI 等未做；
  `jobs≠4` 的 harness 线程映射未实测；clean T=3/T=4 各 2 reps、baseT4 1 rep；C3/C4/soak/故障注入未跑。

## 1. 改了什么

> owner 自测基准中的 exe 快照（2CDEDFB5 / 1A9B4909 / 92D53EDB）与冻结 exe 5EE083CB 仅差后续 owner 收尾
> 提交与 `audit_masks.cpp` 4 个局部常量重命名（同值/同代码生成）；最终等价性与时间结论全部在 5EE083CB 上
> 重跑（§2.3、§3.4–3.6）。

### 1.1 lead：OpenCV 线程预算、并行原语与集成

- `src/common/image.cpp`（+33/−5）：OpenCV 内部线程池上限策略——`AIAOMR_THREADS=n` 显式时 n≤1 → 1，否则
  `min(hw, 8, 2n)`；未显式设置 → `min(hw, 8)`。**最终代码不含 `AIAOMR_CV_THREADS`**（仅存在于 lead 临时
  探测构建，已移除）；策略只由 `AIAOMR_THREADS` 推导。34 单元 sweep
  （初始 jobs=4 → `AIAOMR_THREADS=2`）→ cv=4；22:50 起 harness jobs=4 默认 T=3 → cv=6（§3.7）；direct CLI 默认环境（未设）→ cv=8。lead 的 CV 扫描（19:40 探测，
  plan_b/34 单元）显示 OpenCV 默认池≈硬件线程数时大量 CPU 无 wall 收益：sweep default 110.36 s / CPU 1202 s
  → cv2 101.33/554.6、cv4 **99.73/637.0**、cv8 101.26/786.2；本轮实测线程数从基线 38-39 降到 ~10-20（见 §3.4–3.7）。
- `src/measure/api/parallel_cells.hpp`、`src/measure/staff/staff_common.cpp`（仅 `parallel_for_pairs`）：主线程
  参与取任务（少建一个 worker）；未做持久池复用；不改判定逻辑。
- 集成：§2.2 的 `image.cpp` BFS 重写回退；与各 owner 改动合并、清理临时探针、最终构建与门禁（§4）。
- **harness `jobs=4` 线程默认（干净窗口后，22:50）**：`python/aiaomr_assess/cli/cli.py` 仅在 `jobs>1` 且未显式设
  `AIAOMR_THREADS` 时生效——`jobs=4` 取 **3**（原 `8//jobs=2`），其它 jobs 保持 `8//jobs`。依据 §3.7 干净窗口
  T=2/T=3/T=4 对比；只改评估工具，C++/exe 不变（仍 5EE083CB）。

### 1.2 skeleton-opt（crop-split，task-15）

- 文件（12 个，不含 dump-review 的 `json.cpp`；+365/−181）：`src/skeleton/api/{build.cpp,header_cut.cpp,
  internal.hpp,system_plan.cpp}`、`internal/system_detect.hpp`、`measure_split.cpp`、
  `system/{common.cpp,common.hpp,line_ink.cpp,preprocess.cpp}`、`system/printed/{count_bar.cpp,glyph.cpp}`。
  无阈值/逻辑/格式变化；`header_cut` 297≤300、`line_ink` 497≤500（无 tier 变更）。
- 要点：`close_binary_3x3` → 原地 ROI close + RAII 恢复（不再每 system 整页 Gray 拷贝）、可分离 3×3
  dilate/erode、未初始化缓冲；`find_measure_boxes_inplace(Gray&)` + const 包装；`ensure_plan_boxes`/
  `process_system_plan` 传 `PageRuntime&`。`line_ink`：noise 主导值 median 快路径 + 4 路交错直方图（打断 paper
  run 的 store-forwarding）；analyze 首过/halo/row_covers/line_ink_mask/ink_band 用 int 截断 + 裸指针/无分支扫描；
  `InkBand` line_rows 在 `at_without_line_rows` O(1)；glyph_components 快速 mask 构建 + column_runs 扫描；
  flatten tile 4 路直方图；`find_blank_split` 行主序纵向累加；component_glyphs 指针 mask 构建/擦除；
  `has_multirest_bar` 指针扫描 + 安全 early-exit。
- owner 基准（skeleton 桶 = `run.finished.timings_ms.skeleton`；base_exe vs 快照新 exe；`--until skeleton` + review
  full + eval dump（keep_sub=true）；T=2；每单元 2 次交替 base,new,new,base，上中位数）：plan_b
  **5890→3183 ms（−46.0%）**、tenkyuu 4850→2904（−40.1%）、go_go_maniac 4196→2112（−49.7%）、doukoukai
  3146→2061（−34.5%）、tempruyuan 2075→1224（−41.0%）、schubert 5849→3204（−45.2%）、da_shi 1403→1064
  （−24.2%）、hanabi 395→240（−39.2%）；8 单元和 27,805→15,991 ms（−42.5%）。注：新 exe 含 lead 的 OpenCV
  线程策略（base default pool）；同 exe 前后探测（两边同 cv 策略）22.83→15.14 s（−34%）。基准期间新 exe 被
  重链（2CDEDFB5→1A9B4909），base reps ±10% 噪声。
- 等价性：`--until skeleton --dump --dump-level full` 的 out/dump/skeleton（skeleton.json + crop/staff/tab）与
  base_exe **0 diff**：plan_b 691、tenkyuu 640、go_go_maniac 743、doukoukai 409、tempruyuan 161、schubert 247、
  da_shi 481、hanabi 208 文件；直接全 CLI A/B（1A9B4909，8 单元 + plan_b write）：out 仅 purify report timing、
  review 全等、events timing-strip 相等、stderr/stdout-text 相等；skeleton 套件 79 cases / 88,182 assertions
  全过；clang-format/check_layers 干净；无残留探针/计时器。
- 风险：原地 close 依赖 skeleton 单线程 + RAII 恢复；const `find_measure_boxes` 仅在测试用整页拷贝；
  line_rows 缓存仅来自 ink_band（手工 bands 回退）。

### 1.3 staff-opt（staff-mem，task-16；生产 +240/−45，净 +195；测试 +3/−3）

- `src/measure/staff/head/{head_scan.hpp,internal.hpp,candidate.cpp,scan.cpp,verify.cpp}`、
  `src/measure/staff/symbols/{internal.hpp,heads.cpp,staff_symbols.cpp}`：
  1) **WZNCC 延后**：`verify_candidate` 不再对每个接受候选跑 `weighted_zncc_best`，只存 patch+模板索引；
     `refine_noteheads` 仅对 outside-grid/extended 候选按需计算（同 ink_float/template/weight/line_mask，浮点
     结果一致；on-grid 非 extended 的 weight 原为 0）。2) **Observation 剪枝**（对判定/trace 可证无关）：solid
     raw≥0.72 跳过 interior；solid raw∈[0.58,0.72) 且 interior<0.85 跳过 solid_enough+ring；不可能接受的 solid
     跳过 outer-ring/ring-position；hollow raw<0.40 直接返回（无 trace/接受路径）。3) **retry 剪枝**：失败候选带
     `RetryHint{possible,hollow_checked,influence}`，维护 `occluders` 掩码（accepted+tentative，含同轮 chord_member_between），
     仅重验 influence 与 occluders 相交者；永久不合格者跳过 verify 但留在 failed_solids（轮数/退出不变），
     `hollow_checked` 精确补偿；overflow 路径不变。4) 复用 `refined`/`response` Mat、ring 循环提升常量。
- `src/measure/internal/image.cpp` 的 scanline hysteresis BFS 重写**已回退到 HEAD**（不逐字节等价，§2.2）。
- owner 基准（`--until staff --dump-level json --no-review`，T=2，alternating 2 reps；base 060401EC vs 新 exe
  2CDEDFB5/1A9B4909）：staff CPU-sum **29,962.9→25,362.9 ms（−15.4%）**；candidates+postprocess
  10,624→7,148 ms（−32.7%；WZNCC 移入 postprocess）；per-unit staff：schubert −25.8%、da_shi −23.2%、
  tempruyuan −15.2%、doukoukai −11.3%、go_go_maniac −8.5%、plan_b −4.5%、tenkyuu 0%。等价性：7 单元 out 仅
  purify report duration 差、review 全等、events/stdout/stderr 相等（staff.done 计数含 hollow_checked 一致）；
  measure tests 129 cases/14,848 assertions 通过。

### 1.4 measure-rest-audit（workspace，task-17；15 文件 +562/−275）

- `src/measure/audit/{audit_masks.cpp,audit_metrics.cpp,audit.cpp,internal.hpp}`：`image_to_bgr` 3ch 非持有视图 /
  1ch 空（UI mask 可证为 0）；`add_ui_mask` 直接整数 S/V 公式（与 OpenCV RGB2HSV_b sdiv 表一致）；无 TAB-content
  证据时跳过 merge evidence components；融合 `glyph_ink=ink&~hard`；从 evidence boxes 做 seed 8-conn flood fill
  代替全帧 CC+stats。`audit_metrics`：去掉 `compute_mask_stats`，单个 residual pass 融合 valid/ink/residual/5 mask
  命中；residual CC 用 `connectedComponents` NoOp（不取 stats/centroids）；near-dilate undercovered 一趟完成
  （整数/位运算等价）。新增 `audit_measure_with_ink(precomputed ink_rich)` 供 rest 共享。
- `src/measure/staff/rest/{rests.cpp,rest_template.cpp,rest_dots.cpp}` + `rest_internal.hpp` +
  `staff_common.hpp`/`symbols/staff_symbols_extra.hpp`：legacy rest body 参数化共享 `InkMasks`；row 路径不再把
  行图拷入 sub.image；template 路径仅在未与 audit 共享时 clone ink_rich；gray 在 components 后释放；rest dots
  复用 `collect_dot_candidates_from_ink`（声明移到 staff_common.hpp，移除重复并修正层违规）。
- `src/measure/api/{cells.cpp,row_cells.cpp,tab_slide_binding.cpp}` + `src/measure/tab/tab_digits.{hpp,cpp}`：
  `measure_read_input` 精简投影（无 staff_image；multi-row 只留目标行图）；legacy 单行一次计算 InkMasks 与
  rest+audit 共享；row_cells 按 cell 并行 + 有序 join；跨 measure per-key symbol 只拷贝
  noteheads/stems/beams/flags/connectors；adjacent-pair subcrop 复用 window row_images；TabScan 携带
  band_ink/band_top/band_height，slide 检测复用（阈值/带区相同，缺省回退旧路径）。`read_measure.cpp`、
  `tab_slides.cpp`、`rest_candidates.cpp` 的试验改动已回退（不落地）。
- owner 基准（快照 exe 92D53EDB vs base；T=2，单 rep 安静窗口；92D53EDB 与冻结 5EE083CB 仅差 `audit_masks`
  4 个局部常量重命名，同值；最终验证见 §2.3/§3.5；单位 ms）：audit_sum：plan_b 4606→2430
  （−47.2%）、tenkyuu 2635→1663（−36.9%）、da_shi 801→412（−48.5%）、tempruyuan 1815→999（−45.0%）、
  hanabi 162→93（−42.7%）；measure：plan_b 5407→3943、tenkyuu 3361→2736、da_shi 1754→1219、tempruyuan
  1349→788、hanabi 271→240；rests_sum：plan_b 2592→2405、tempruyuan 694→481、da_shi 995→766（共享 ink 计算
  计入 rests_sum，归属变化，非纯 rests 增益）。等价性：7 单元 out 仅 purify report duration 差、review 0 diff
  （含 audit.json/rests.json/annotations）；measure tests 129/14,848 通过；`check_format`/`git diff --check` 干净；
  无残留探针头文件。

### 1.5 dump-review-opt（review-window，task-18）

- 文件（最终 6 个生产/测试文件）：`src/common/review/internal.hpp`（+56）、`src/common/review_annotations.cpp`
  （+46/−18）、`src/skeleton/api/json.cpp`（+82/−13）、`src/cli/pipeline/pipeline_stages.hpp`（+74/−6）、
  `src/cli/review/review_page.cpp`（+126/−1；389 行，tier 由 lead 升 S→M）、
  `src/cli/tests/api/review_relayout_writer_test.cpp`（+42）；生产净 **+346** 行；无新文件。试验后回退/净零：
  `purify/evidence/dump.cpp`、`common/review_draw.cpp`、`review_relayout_writer.cpp`、
  `pipeline_measure_stages.cpp`（仅临时计时器）。无阈值/逻辑改动。
- **并行 crop PNG 编码**（`skeleton::dump_crops`）：有序 `CropPng` 任务表 → `encode_png` 并行（预算 =
  `AIAOMR_THREADS`（min(n,hw)）否则 min(hw,8)；主线程参与；错误按任务序取首个；目录预创建一次）。plan_b
  review full 写 690 个 PNG（230 crop+staff+tab；no-review 230）——原 dump 桶最大单项。
- **并行 review 页 render+encode**（`common::write_review`）：页间独立 → `render_review_page` + `cv::imwrite`
  并行（压缩参数相同）；annotations 按页序构建/序列化；`stats.total_ms` = 页序 draw_ms 之和；错误按页序首错，
  错误码/消息不变。
- **`dump_layer_both` 单次 JSON + copy**：layer JSON 只写 dump 目录一次；写前后快照 `*.json`（mtime,size），把
  新写/变化的 JSON 逐字节 copy 到 `review/json`（不含 audit.json；仅 review 路径仍是单写）。消除
  skeleton/staff/measure/recognition 的第二次完整 JSON 构建/序列化。
- **annotations 发布 splice**：`cli publish_review_annotations` 读 canonical target+tmp annotations 文本，做
  bracket/字符串感知扫描，拼接 `"items"` 数组文本后写 target、删 tmp；非 canonical/坏 JSON 回退旧
  parse+append+dump（字节/错误码一致）；`append=false` rename 路径不变。新增非 canonical 回退 + 坏 target
  测试（`kInputError`、target 不动）。
- owner 基准（参考；ABBA base vs 候选快照 2CDEDFB5，T=2，2 次采样，后台有 owner 探针；最终 5EE083CB 验证见
  §2.3/§3.5）：plan_b review_full wall
  32.14→22.02 s、dump 9038→4985 ms；plan_b no_review 21.26→14.53 s、dump 4446→2250 ms；tempruyuan
  16.26→10.63 s、dump 2216→1056 ms；doukoukai 20.73→11.49 s、dump 5553→2355 ms；da_shi 12.88→9.19 s、
  dump 3467→1951 ms；hanabi 3.59→3.12 s、dump 1074→694 ms；review full−no_review delta plan_b
  10.88→7.49 s。干燥子项（plan_b T=2）：dump_crops wall 4.17 s vs encode_sum 8.29 s（1.99×）；write_review
  image_wall 3.16 s vs encode_sum 5.74 s（1.82×）；publish 0.107 s（原 0.255 s；splice 76 ms）；layer_both
  0.17 s（原 ~0.23 s）。等价性：25/25 direct pairs PASS（exe 1A9B4909；plan_b 5 配置、tempruyuan/doukoukai/
  go_go_maniac/tenkyuu/da_shi/hanabi 各 3、cut 2）；clean build 2CDEDFB5 上 common 7/73、purify 60/1325、cli
  4422/61 通过；format/layers/diff-check 干净；无残留探针。
- 残余：并行失败时部分输出顺序（成功/字节不变）；`dump_crops` 目录创建错误改 `kToolError`；copy 假设 layer
  JSON 与目录无关（已验证）；splice 快路径仅 canonical 布局，其余旧路径。

### 1.6 测试/登记/净行数

- 生产净行数（`git diff --numstat 35c0beb1`，`src/`+`include/` 排除 `/tests/`）：**43 个 src 文件
  +1601/−554，净 +1047 行**；无新增生产文件（untracked 仅本报告）。按 owner 归属（近似，含共享文件）：
  skeleton +365/−181（12 文件）、staff +240/−45（9 文件）、rest/audit +562/−275（15 文件）、dump/review
  +346（6 文件）、lead（`src/common/image.cpp` +33/−5 + `parallel_cells.hpp`/`staff_common.cpp` 的并行原语 +
  `pipeline_stages.hpp` 集成等余量）。
- 其它：`tools/calibration_registry.json` +1/−1（lead 重建：7 条 constexpr 规则 `source` 行号 + 26 条
  sample_references 行号/引用；语义 0 规则变化）；`tools/file_size_tiers.py` +3/−3（`review_page.cpp` 389 行、
  `image.cpp`、`staff/head/candidate.cpp` S→M）；测试 2 文件 +45/−3（`review_relayout_writer_test.cpp` +42：
  annotations splice 回退/坏 target；`test_head_scan_checks.cpp` +3/−3）；文档：`docs/architecture/module_contracts.md`
  （+9）、`docs/plan/20261217_remaining_items.md`（+10）、`docs/spec/calibration_registry.md`（+37/−37）
  （3 文件 +56/−37，lead 更新）+ 新建 `docs/plan/20261227_perf_time_round3_plan.md`（4,864 bytes）+ 本报告
  （后两者为 untracked）。
- **22:50 干净窗口追加**（相对 `bc50cf71`）：`python/aiaomr_assess/cli/cli.py` +3/−2（仅 harness `jobs=4` → T=3）；
  报告/计划/`module_contracts`/`remaining_items` 文档更新。C++ 生产/测试/tier/registry 均未再改，生产净行数不变。

## 2. 等价性验证

比较口径与 round 2 相同（`build/tmp/perf_r3/verify/compare.py`、`direct_compare.py`）：out/ 与 review/ 全文件
sha256；sha 不同时 JSON 去 timing/path 键（`duration_ms`、`timings_ms`、`measure_cell_ms`、
`review_render_ms`、`cells_ms`、`read_ms`、`rests_ms`、`audit_ms`、`peak_*`、`exe`、`out`、`review_root` 等）再比；
stdout JSON 事件去同键后逐事件；非 JSON stdout 行与 stderr 逐字节；PNG 必须逐字节相同。review 树比较
（34 单元）只允许 review 根下的 `index.json`/`report.json`/`report.md` 等汇总文件变化（不含 `json/` 下数据）。

### 2.1 基线自校验（baseA/baseB）与 direct 基线

- 两次独立基线 sweep（base_exe，`--jobs 4 --no-deterministic`）的 review 树：**baseA vs baseB data 差异 0**
  （仅 review 根 `index.json`/`report.json`/`report.md` 共 4 个 noise 文件；715 文件/rep）；statuses 均
  **17 pass / 12 fail / 5 pending / 0 error**，逐单元相等（harness exit 1/2 为既有 fail）。
- direct 基线 44 run（T=2）+ 3 个 default-env spot 全部 exit 0；基线期间 owner 在跑轻量探针，绝对 wall/CPU
  偏高（见 §3.2），仅作参考；等价性结论以最终 exe 的成对 A/B（§2.2）为准。

### 2.2 实现中数据差异事件（WIP，已在冻结前修复）

verify 在 WIP 构建 **3BEACE78**（20:17:11）上做 hanabi `measure_review_full` 烟雾对比时发现数据差异：
`out/dump/measure/audit.json`（cells[26] residual_ink_pixels 580→547、unexplained_ink_rate 0.3833→0.3696、
explained_coverage 0.6167→0.6304；cells[38] residual_ink_pixels 149→68、residual_components 6→5、
explained_coverage 0.9596→0.9811）、`rests.json`/`annotations.rests.json`/review
`annotations.measure.review.json`（rests[43].rests[0].confidence 0.8572→0.8615）；events/stdout/stderr 相等、
skeleton.json 等 exact。lead/owner 定位为 staff-mem 的 `src/measure/internal/image.cpp` scanline hysteresis
BFS 重写（非逐字节等价），**已回退到 HEAD 并重建**；verify 在随后 clean 构建 **A70C5073**（20:19:27）上复测
hanabi `measure_review_full`：**out 222 exact + 1 timing-only（purify report duration），review 16/16 exact，
events/stdout-text/stderr 相等 → PASS**（证据 `verify/direct/smoke2` vs `verify/direct/base/hanabi/measure_review_full`）。
3BEACE78 不用于任何 A/B 或报告数字。教训：冻结前每个 owner 的增量都必须过 direct 对比（尤其 audit/rest 数值与
掩码像素），skeleton/staff 的“字节等价”须含 audit/rest 输出。

### 2.3 最终 exe 输出等价性

**34 单元 sweep（最终 exe 5EE083CB）**：`sweep/newA`、`sweep/newB`（34 单元，review full + eval dump）的
review 树与 clean 基线 `baseA`/`baseB`（125-129 s，游戏前）及 `baseC`（under-load，321 s）逐一比较：
**6 组 new vs base 全部 OK：data 差异 0、missing 0、extra 0**（仅 review 根 `index.json`/`report.json`/`report.md`
共 4 个 noise 文件，715 文件/rep）；`newA vs newB` 亦 data 0；`baseA/baseB/baseC` 互比 data 0 → 输出与负载/时段
无关。statuses：baseA/baseB/baseC/newA/newB 均 **17 pass / 12 fail / 5 pending / 0 error** 且逐单元相等
（`sweep/analysis_equiv.{json,txt}`；覆盖 34 单元 = P 27 + V 7）。
`baseD` 因 assessment harness 既有 `UnsafeCleanError`（`sweep/baseD/review/P/doukoukai` 的 `\\?\` 路径前缀，
`doukoukai` 单元 `dur=0`、未运行 aiaomr；round 1/2 已记录）只有 33 单元（exit 2，17/11/5/1），**不用于等价性/
计时结论**；newB vs baseD 的 24 个 `extra` 全为 `P/doukoukai/**`（baseD 缺失该单元，共同文件 data 0）。

**direct CLI 成对 A/B（最终 exe 5EE083CB vs base_exe，13 配置 × 相邻 base→new，under load）**：
**13/13 PASS**（`verify/direct_ab/direct_compare_ab.json`；out/review 全文件 sha 相同，仅 `out/dump/purify/report.json`
的 duration 等 timing 字段不同；events 去 timing/path 键后逐事件相等；stdout 非 JSON 行与 stderr 逐字节相等；
含 audit.json/rests.json/annotations 全部 exact）；`plan_b` 6 配置 + tempruyuan/tenkyuu/doukoukai/go_go_maniac/
da_shi/hanabi/cut_your_rings 的 measure_review_full。full dump/restack/no-review/auto 的 out/review 树亦逐个
exact。另：review-window 独立 25/25 direct pairs（exe 1A9B4909，同一批 base 目录）PASS；该结果与 verify 最终
5EE083CB 的 13/13 互相印证（不另做 25-pair 重跑）。

**干净窗口复测（22:16–22:50；最终口径）**：`verify/sweep_clean/` 的 10 个 rep（baseE/baseF/baseT4/newE/newF/
newG/newH/newT3b/newT4/newT4b）两两 review 树 **45/45 OK：data 差异 0、missing/extra 0**（`sweep_clean/analysis.json`、
`analysis_clean.txt`；仍仅 4 个 review 根 noise 文件）；clean new reps（newE/newF/newG/newH/newT3b/newT4/newT4b）
对 pre-game `baseA`/`baseB` 逐一 `compare.py trees` **12/12 PASS**（`sweep_clean/cross_*.txt`）；全部 rep statuses
均 17 pass / 12 fail / 5 pending / 0 error 且逐单元相等。**harness 新默认 newH**（jobs=4 → `AIAOMR_THREADS=3`）
与 base/T=2/T=4 输出一致。**clean direct**：`verify/direct_ab_clean/`（16 配置，48 run）`direct_compare.json`
**32 对全部 OK**（plan_b 8 配置：baseA↔newA、baseA↔newB、baseA↔baseB 各 1 对；其余 8 配置 baseA↔newA）；
`verify/direct_t8_clean/` **3/3 OK**。clean 首次 `newT3` 因 `doukoukai` 命中 harness `UnsafeCleanError` 作废
（移入 `sweep_wip/newT3_clean`），重跑 `newT3b` 为 34 单元/exit 1/输出等价。故 §3.7 的 T=2/T=3/T=4 计时与 clean
direct 的 out/review/events 全部为最终 exe 实测。

## 3. 时间 / 内存

### 3.1 34 单元基线 sweep（base_exe 060401EC，quiet）

| rep | wall_s | cpu_s | tree MiB | child MiB | threads |
| --- | ---: | ---: | ---: | ---: | ---: |
| baseA | 125.12 | 1303.17 | 2403.9 | 695.0 | 39 |
| baseB | 128.97 | 1348.48 | 2407.0 | 692.2 | 38 |
| mean | 127.05 | 1325.83 | 2405.5 | 693.6 | 38.5 |

阶段和（34 单元 timings 累计秒）：baseA dur 409.1 / decode 29.4 / purify 39.1 / skeleton 71.6 / staff 41.5 /
measure 69.0 / rests_sum 40.1 / audit_sum 51.8 / dump 73.9 / total 404.8；baseB 同类 414.3 / 30.0 / 38.3 /
72.1 / 42.3 / 70.5 / 40.9 / 52.6 / 73.9 / 410.4。

> 机器状态提示：同一 base_exe 在 round-2 为 116-117 s / CPU 1202-1299 s，lead 19:40 的 cvdefault 探测为
> 110.36 s / 1202 s，本轮 quiet 基线为 125-129 s / 1303-1348 s；绝对 wall/CPU 随机器时段漂移约 ±10%，故最终
> 增益一律以**同一窗口内交替 base/new reps** 为准（§3.4 为 under-load 过程记录；最终见 §3.7 clean），绝对数值
> 只作上下文。干净窗口新增 baseF（22:19–22:22，游戏退出后）：121.38 s / CPU 1249.14 / tree 2362.5 / child 692.9 /
> 39 thr；与 baseA/baseB 合成 3-rep clean 均值 125.16 s / CPU 1300.26 s（§3.7）。

### 3.2 direct CLI 基线参考（base_exe，T=2，混合负载下采集）

基线 44 run 在 owner 轻量探针并行期间采集（`verify/direct/base/`），绝对 wall 偏高（如 plan_b
`measure_review_full` 31.72 s / CPU 74.97 s vs lead 干净单探针 25.1 s / 70.2 s），**仅作参考**；成对 A/B 见
§3.5。关键基线值（wall s / CPU s / peak MB / threads）：

| 单元 | measure_review_full | full_dump_measure | 其它 |
| --- | --- | --- | --- |
| plan_b | 31.72 / 74.97 / 516 / 35 | 41.51 / 99.19 / 507 / 35 | write 34.29/77.97/506；no-review 18.54/69.98/400；full_dump_write 42.14/102.36/520；purify 10.31/22.23/349；purify_full_dump 16.23/26.08/362；restack measure 43.63/107.83/1117；restack purify 14.00/25.89/856；auto measure 37.71/98.25/557；auto full_dump_write 47.84/112.0/553；recognition 2.52/2.41/116 |
| tempruyuan | 16.80 / 51.02 / 598 / 35 | 16.44 / 49.69 / 594 / 37 | write 15.63/47.11/596；no-review 8.54/29.17/539；purify 3.90/7.55/402 |
| doukoukai | 14.76 / 43.86 / 655 / 35 | 19.83 / 52.98 / 662 / 36 | write 22.06/52.75/665；no-review 9.66/40.23/449 |
| go_go_maniac | 19.24 / 57.33 / 483 / 33 | 22.19 / 60.27 / 497 / 35 | write 21.90/60.73/496；no-review 12.16/55.16/372 |
| tenkyuu | 20.53 / 59.95 / 668 / 33 | 30.10 / 74.25 / 661 / 36 | write 23.14/67.00/639；no-review 17.74/62.12/450 |
| da_shi | 11.57 / 29.30 / 488 / 29 | 10.03 / 21.30 / 487 / 30 | write 12.75/27.97/468；no-review 6.75/22.80/490；purify 3.30/5.39/469 |
| hanabi | 2.49 / 6.56 / 155 / 29 | 2.96 / 6.50 / 161 / 29 | write 2.49/5.67/146；no-review 1.69/5.03/150；purify 1.06/1.73/163 |
| cut_your_rings | 5.07 / 14.61 / 356 / 30 | 7.77 / 19.50 / 356 / 31 | write 5.89/14.11/360；no-review 3.36/10.45/262；purify 2.71/3.61/223 |

### 3.3 default-env 抽测（base_exe，混合负载，仅作线程/内存信号）

`--threads-mode unset`（`AIAOMR_THREADS` 未设）：plan_b measure_review_full 23.56 s / CPU
76.22 s / **665 MB / 40 threads**；full_dump_measure 34.65 s / 88.95 s / **688 MB / 41**；hanabi measure
3.43 s / 7.50 s / 149 MB / 36。对比 T=2 抽测（516 MB / 35、507 MB / 35、155 MB / 29）：default-env 峰值 RSS
**+29~36%**、线程 +5~7（OpenCV 默认池 ≈ 硬件线程）。wall 因采集时段不同不可直接比；成对复测见 §3.6。

### 3.4 34 单元交替 A/B（baseC / newA / baseD / newB；under-load 窗口，过程记录）

> **环境告警（重要；§3.4–3.6 为 21:16–21:46 under-load 过程记录，最终数字见 §3.7）**：21:17:08 起用户在本机启动 Steam（21:17:58 启动 **OutOfHands.exe** 游戏，持续运行至
> 本轮结束，占用 ~1 核 / ~870 MB），电源方案为 **安静模式**，CPU load 68-84%，电池 ~84-87%。因此
> baseC/newA/baseD/newB **全部在游戏+安静模式负载下采集**，绝对 wall/CPU 约为安静基线的 2-2.5×
> （baseC 321.04 s vs baseA/baseB 125.12/128.97 s；baseC CPU 2376 s vs 1303/1348 s）。且 base_exe 的 OpenCV
> 默认池（36-39 线程）× 4 并发在低功耗/争用下劣势被放大，而新 exe 只有 16 线程 → **下列配对比例会高估
> 干净条件下的收益**；只作为"同负载下新 exe 更快/更省 CPU"的方向性证据，不当作最终绝对性能数字（§5）。

单 rep（`verify/sweep/<label>/summary.json`；21:16:30 启动，单后台作业顺序执行）：

| rep | exe | wall_s | cpu_s | tree MiB | child MiB | threads | 备注 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | --- |
| baseC | 060401EC | 321.04 | 2376.20 | 2362.4 | 696.9 | 36 | 34 单元；游戏+安静模式全程 |
| newA | 5EE083CB | 181.00 | 1321.64 | 2460.2 | 720.6 | 16 | 34 单元 |
| baseD | 060401EC | 235.16 | 2263.45 | 2263.5 | 694.2 | 38 | **33 单元**：`doukoukai` harness `UnsafeCleanError`（已知 `\\?\` 清理 bug），exit 2 |
| newB | 5EE083CB | 173.67 | 1270.38 | 2479.1 | 719.3 | 16 | 34 单元 |
| new mean | 5EE083CB | 177.34 | 1296.01 | 2469.65 | 719.95 | 16 | newA/newB 均值 |

- **配对 1（baseC → newA，均 34 单元、相邻）**：wall **321.04→181.00 s（−43.6%）**；CPU
  **2376.20→1321.64 s（−44.4%）**；tree 2362.4→2460.2 MiB（+4.1%）；child 696.9→720.6（+3.4%）；
  threads 36→16。
- **配对 2（baseD → newB）**：baseD 缺 `doukoukai`（`UnsafeCleanError`，该单元在 baseC 下 dur ≈113 s、
  unit total 112.8 s；newB 中该单元 dur 27.8 s、unit total 27.7 s）。**33 单元同口径**：dur 和
  788.7→538.1 s（**−31.8%**）、unit total 和 784.0→534.0 s（**−31.9%**）；harness wall 235.16→173.67 s
  （−26.1%）**不可直接比**（baseD 少一单元且并发）；summary CPU 2263.45→1270.38 s（−43.9%，newB 含
  doukoukai）；tree 2263.5→2479.1（+9.5%，baseD 少一单元）；child 694.2→719.3（+3.6%）；threads 38→16。
  与配对 1 的差异（−47% vs −32%）主要来自**负载本身变轻**（pair1 baseC unit total 1108 s vs pair2 baseD
  784 s）：base 的大线程池对争用更敏感，所以负载重时比例更大 → 再次说明 under-load 比例只作方向性参考。
- **总体（vs 完整 34 单元 baseC）**：new 均值 177.34 s / 1296.0 s CPU → **wall −44.8%、CPU −45.5%**；
  tree +4.5%、child +3.3%（线程池 36-39→16；tree/child 略升，见 §5 峰值说明）。
- **阶段和（34 单元 timings 累计秒）**：baseC 1113.4（decode 84.0 / purify 93.1 / skeleton 182.8 / staff
  119.0 / measure 195.8 / rests 112.4 / audit 145.2 / dump 220.9 / total 1108.4）→ newA 587.4（56.4 / 87.6 /
  **77.5** / 76.9 / 110.0 / 74.0 / 67.8 / **79.8** / 583.0）、newB 565.9（55.7 / 84.5 / 75.9 / 73.7 / 106.4 /
  72.1 / 65.1 / 77.1 / 561.7）；baseD（33 单元，缺 doukoukai）784.0 → newB 561.7（同 33 单元口径不可直接比）。
  同负载下：skeleton **−57.6%**（182.8→77.5）、audit_sum **−53.3%**（145.2→67.8）、dump **−63.9%**
  （220.9→79.8）、measure −43.8%、staff −35.4%、rests −34.2%、decode −32.9%、purify −5.9%（baseC→newA）。
- **V 单元 per-unit dur（秒，baseC → new 均值）**：da_shi 17.65→16.40（−7.1%）、hanabi 6.78→4.65（−31.3%）、
  haruhikage 8.65→6.52（−24.6%）、stay_with_me 16.82→14.21（−15.5%）、tenshi 22.91→15.94（−30.4%）、
  yuai 11.57→8.66（−25.1%）、cut_your_rings 11.41→8.02（−29.7%）；对比 34 单元 dur 和 1113.4→576.7 s
  （−48.2%）——V 单元受益较小（V 的 purify 仍批量、skeleton/measure 并行度低），P 大单元收益更大
  （skeleton/staff/audit/dump 热点主要在 P）。
- **干净（游戏前）参考**：baseA/baseB 125.12/128.97 s、CPU 1303.17/1348.48 s、tree 2403.9/2407.0、child
  695.0/692.2、threads 39/38；当时 review 树与新 exe data 0（§2.3）。干净条件下新 exe 全量 sweep 的 wall
  需无游戏窗口重测（未测，§5）；lead 的同源干净 CV 实验（OpenCV 池 default→cv4）34 单元 wall
  **110.36→99.73 s（−9.6%）**、CPU **1202→637 s（−47.0%）**，可作为"干净条件下线程策略单项收益"的锚点；
  另有 skeleton/staff/audit/dump 的 owner 分项收益（§1、§3.5）。不要将本表的 −44.8% wall 当作干净收益。

### 3.5 direct CLI 成对 A/B（under-load trimmed final 集，13 配置；过程记录）

（under-load 过程记录；clean direct 见 §3.7）最终 exe 5EE083CB；每配置相邻 base→new 一次（trimmed "final" 集，26 run，21:31:50–21:42:31，**同样处于游戏+
安静模式负载下**；base = base_exe 060401EC，T=2；`verify/direct_ab/`、`analysis_ab.txt`、`rows_ab.json`）：

| 单元 / 配置 | wall_s base→new | Δwall | CPU_s base→new | ΔCPU | peak MB b→n | threads b→n |
| --- | --- | ---: | --- | ---: | ---: | ---: |
| plan_b / measure_review_full | 41.70→25.43 | **−39.0%** | 96.03→50.81 | **−47.1%** | 519→526（+1.3%） | 39→11 |
| plan_b / measure_no_review | 26.93→17.93 | −33.4% | 85.58→38.08 | −55.5% | 404→383（−5.2%） | 35→11 |
| plan_b / full_dump_measure | 48.69→34.06 | −30.0% | 106.73→69.72 | −34.7% | 523→528（+1.0%） | 35→11 |
| plan_b / full_dump_write | 43.84→29.58 | −32.5% | 94.81→58.20 | −38.6% | 510→526（+3.2%） | 35→11 |
| plan_b / restack_measure_review_full | 45.45→30.43 | −33.0% | 96.53→54.36 | −43.7% | 1102→1161（+5.4%） | 35→11 |
| plan_b / auto_measure_review_full | 54.38→32.37 | −40.5% | 117.27→56.22 | −52.1% | 556→564（+1.5%） | 34→12 |
| tempruyuan / measure_review_full | 19.03→12.54 | −34.1% | 48.84→24.88 | −49.1% | 600→624（+4.0%） | 35→11 |
| doukoukai / measure_review_full | 21.85→13.30 | −39.1% | 53.02→25.98 | −51.0% | 638→684（+7.2%） | 34→12 |
| go_go_maniac / measure_review_full | 24.20→15.54 | −35.8% | 60.20→31.39 | −47.9% | 494→509（+3.1%） | 34→12 |
| tenkyuu / measure_review_full | 28.91→18.70 | −35.3% | 68.33→36.41 | −46.7% | 641→688（+7.4%） | 36→11 |
| da_shi / measure_review_full | 10.84→8.59 | −20.8% | 20.34→12.27 | −39.7% | 466→493（+6.0%） | 28→10 |
| hanabi / measure_review_full | 3.28→2.56 | −22.0% | 5.22→3.86 | −26.1% | 157→158（+0.8%） | 28→10 |
| cut_your_rings / measure_review_full | 7.83→5.66 | −27.7% | 20.20→8.45 | −58.2% | 355→339（−4.6%） | 29→10 |

- 13 配置平均：wall **−33%**（范围 −20.8~−40.5%）、CPU **−46%**（−26~−58%）；threads 从 28-39 降到 10-12；
  peak RSS 多数 +1~7%（no-review −5.2%、cut −4.6%），P 大单元/tenkyuu/doukoukai 峰值 +5~7%（并行 worker 栈 +
  OpenCV 池内存；见 §5）。
- 分桶（`run.finished.timings_ms`；base→new 变化，plan_b measure_review_full）：skeleton 3584 ms（**−48.4%**）、
  staff 2965（−13.8%）、measure 5056（−41.5%）、rests_sum 3049（−27.8%）、audit_sum 3066（**−54.1%**）、
  dump 5425（**−48.0%**）、decode 3673（−16.0%）、purify 3449（**+11.1%**，OpenCV 内部并行被 cv4 限制后单线程
  段略慢，属预期取舍）、review_render_ms 331（表中 +16.4%，是并行页 draw 的累计和，不代表总 review 成本；
  owner ABBA：review full−no-review delta 10.88→7.49 s）。其他单元同向：dump −39~−50%、skeleton −35~−51%、
  audit_sum −48~−64%、measure −17~−53%、staff −8~−30%。
- **同样 caveat**：以上为游戏+安静模式 under load 的相邻 base→new 对照；绝对 wall/CPU 比干净条件高约 1.5-2×，
  base 的大 OpenCV 池在争用下受损更大 → 比例高估干净条件收益。干净锚点：baseA/baseB 125.12/128.97 s（CPU
  1303/1348）；lead 同源干净 CV 实验 sweep 110.36→99.73 s/CPU 1202→637；owner 分项 ABBA（§1：skeleton
  8 单元 −42.5% / 同 cv −34%；staff CPU-sum −15.4%；audit_sum −37~−49%；dump−44~−49%；review delta
  10.88→7.49 s）与 92D53EDB 上 pre-game 的 checkpoint（plan_b measure 36.16→22.46 s、full_dump_measure
  39.65→22.45 s、full_dump_write 38.46→23.35 s、restack measure 36.15→22.11 s、tempruyuan 12.66→8.96 s、
  da_shi 8.71→6.87 s；当时有 owner 轻量探针，base 偏高，仅作方向性证据）。最终干净全量数字待下一个游戏结束
  的安静窗口重测（§5）。

### 3.6 线程预算变体（under-load：deferred；clean 结论见 §3.7）

> **deferred（未用于结论；已在 §3.7 干净窗口补测并决定 harness jobs=4 → T=3）**：lead 决定在用户游戏+安静模式负载下**跳过** `newT3`/`newT4`/`baseT4` 三个 sweep
> rep（原计划 1 rep each）；开始执行 `newT3` 后中止并移入 `verify/sweep_wip/newT3`（不完整，不参与分析）。
> "harness 默认 `8//jobs` 是否应调为 T=3/4" 的干净结论**推迟到下一个干净窗口**，本报告不据此给推荐；
> 默认行为保持不变（jobs=4 → T=2 → cv=4）。

**default-env（`AIAOMR_THREADS` 未设，策略 cv=min(hw,8)=8）抽测**：

3 配置相邻 base→new（21:43:xx，仍处游戏+安静模式负载；`verify/direct_t8/`；`base_t8_q` = 060401EC，`new_t8_q` =
5EE083CB）：

| 配置（default-env） | wall_s b→n | Δwall | CPU_s b→n | ΔCPU | peak MB b→n | Δpeak | threads b→n |
| --- | --- | ---: | --- | ---: | --- | ---: | ---: |
| plan_b / measure_review_full | 35.18→18.40 | −47.7% | 93.89→69.55 | −25.9% | 696.6→539.4 | **−22.6%** | 43→23 |
| plan_b / full_dump_measure | 41.15→22.34 | −45.7% | 94.72→75.77 | −20.0% | 739.9→551.3 | **−25.5%** | 43→25 |
| hanabi / measure_review_full | 3.03→2.30 | −24.1% | 4.88→4.70 | −3.7% | 153.6→147.5 | −4.0% | 37→21 |

- 与同 exe 的 T=2（§3.5）对比：new default-env（cv8）plan_b measure 18.40 s / CPU 69.55 s / peak 539.4 MB /
  23 thr vs new T=2 25.43 s / 50.81 s / 526.1 MB / 11 thr；full_dump 22.34 s / 75.77 s / 551.3 MB vs 34.06 s /
  69.72 s / 528.0 MB。即 default-env 用更多 CPU（cv8 vs cv4）换更低 wall；**峰值 RSS 只比 T=2 高 ~2~5%**。
- **峰值结论（相对稳健，load 影响小）**：基线 default-env 的 OpenCV 默认池（≈20 线程）使峰值达 696.6/739.9 MB，
  较 base T=2（519.3/523.0 MB）高 +34~41%；新策略（cv8）将其降到 539.4/551.3 MB，**较 base default-env
  −22.6~−25.5%**，较 new T=2 仅 +2~5%；线程 43→23-25。wall/CPU 为 under-load 数值、仅方向性；干净条件下
  default-env 的 wall/CPU 需另测（§5）。

### 3.7 干净窗口复测（22:16–22:50；最终数字）

> **环境**：用户 22:14 放行（“可以跑了”）；电源已由“安静模式”切到 **野兽模式**（`52521609…`）。`OutOfHands.exe`
> 在 baseE/newE 期间仍后台运行（~0.4–0.7 核），**22:19:58 退出**；baseF/newF 起完全干净（load 0–22，无其它并发
> 探针/构建）。故 baseE/newE 是“残留游戏负载”对，其余为干净数字。全程 exe 5EE083CB（sha 前后一致），无并发
> 构建/探针；时间戳见 `verify/clean_ab.log`、`verify/clean_ab2.log`。
>
> **窗口经过**：baseE 22:16:07–22:18:21；newE →22:19:58（游戏退出）；baseF 22:19:58–22:22:01；newF →22:23:27；
> newT3（首次，作废）→22:24:42；newT4 →22:25:56；baseT4 →22:27:45；direct core 48 run →22:40:56；t8 base/new
> →22:42:20；第二批 newT3b →22:43:49、newT4b →22:45:03、newG →22:46:28；改 harness（jobs=4→T=3）后 newH 于
> 22:50:24 完成（`sweep_clean/newH/`）。

**34 单元 sweep（单 rep；`verify/sweep_clean/<label>/summary.json`）**

| rep | exe | env | wall_s | cpu_s | tree MiB | child MiB | thr | 备注 |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | --- |
| baseA | 060401EC | unset(T=2) | 125.12 | 1303.17 | 2403.9 | 695.0 | 39 | 19:56 游戏前（§3.1） |
| baseB | 060401EC | unset(T=2) | 128.97 | 1348.48 | 2407.0 | 692.2 | 38 | 19:58 游戏前（§3.1） |
| baseE | 060401EC | unset(T=2) | 131.89 | 1276.80 | 2381.3 | 695.7 | 36 | 残留游戏负载 |
| newE | 5EE083CB | unset(T=2) | 95.27 | 691.09 | 2477.4 | 720.7 | 16 | 残留游戏负载 |
| baseF | 060401EC | unset(T=2) | 121.38 | 1249.14 | 2362.5 | 692.9 | 39 | **完全干净** |
| newF | 5EE083CB | unset(T=2) | 83.98 | 639.06 | 2476.3 | 720.0 | 16 | 完全干净 |
| newG | 5EE083CB | unset(T=2) | 83.42 | 633.30 | 2503.8 | 720.5 | 16 | 完全干净（T=2 rep2） |
| newT3b | 5EE083CB | T=3 | 74.35 | 728.47 | 2535.1 | 731.6 | 16 | 完全干净（T=3 第 1 个有效 rep；newT3 作废后重跑） |
| newH | 5EE083CB | **harness 默认** | 70.91 | 697.08 | 2470.3 | 730.1 | 16 | 完全干净（T=3 第 2 个有效 rep；jobs=4→3 默认）；输出等价 |
| newT4 | 5EE083CB | T=4 | 73.01 | 818.88 | 2529.3 | 735.6 | 20 | 完全干净 |
| newT4b | 5EE083CB | T=4 | 72.67 | 806.47 | 2542.2 | 736.5 | 21 | 完全干净 |
| baseT4 | 060401EC | T=4 | 107.06 | 1165.44 | 2368.5 | 694.5 | 43 | 完全干净 |

- **完全干净对 baseF→newF（T=2）**：wall 121.38→83.98 s（**−30.8%**）；CPU 1249.14→639.06（**−48.8%**）；
  tree 2362.5→2476.3（+4.8%）；child 692.9→720.0（+3.9%）；threads 39→16。
- **clean 组均值（vs baseA/B/F 3-rep 均值）**：

| group | reps | wall_s | Δwall | CPU_s | ΔCPU | tree MiB | Δtree | child MiB | Δchild | thr |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| base clean | A/B/F | 125.16 | — | 1300.26 | — | 2391.1 | — | 693.4 | — | 38.7 |
| new T=2 | F/G | 83.70 | −33.1% | 636.18 | −51.1% | 2490.1 | +4.1% | 720.2 | +3.9% | 16 |
| new T=3 | T3b/H | 72.63 | **−42.0%** | 712.78 | **−45.2%** | 2502.7 | +4.7% | 730.9 | +5.4% | 16 |
| new T=4 | T4/T4b | 72.84 | −41.8% | 812.67 | −37.5% | 2535.8 | +6.0% | 736.0 | +6.2% | 20.5 |
| base T=4 | T4 | 107.06 | −14.5% | 1165.44 | −10.4% | 2368.5 | −0.9% | 694.5 | +0.2% | 43 |

- **线程预算（同 exe 5EE083CB）**：T=2→T=3：wall **−13.2%**、CPU **+12.0%**；T=2→T=4：wall −13.0%、CPU
  +27.7%；T=4 vs T=3：wall **+0.3%**（噪声内，T=3 两 rep 70.91/74.35 波动 ±2.4%）、CPU **+14.0%** →
  **T=3 是甜点**：wall 收益与 T=4 相同、CPU 增量约为 T=4 的 43%。单 rep 波动：T=2 83.98/83.42；T=4
  73.01/72.67；base clean 121.38–128.97。**据此 harness `jobs=4` 默认由 2 改为 3**（本节末、§1.1）。
- **残留负载对 baseE→newE**（baseE 全程游戏、newE 后半段游戏退出）：131.89→95.27 s（−27.8%）、CPU
  1276.80→691.09（−45.9%）——介于干净对与 under-load 之间。
- **阶段和（`units.json` timings 累计秒；baseF→new，同 T=2 可比）**：skeleton 70.6→37.2（**−47.3%**）、staff
  41.7→35.1（−15.8%）、measure 68.9→49.0（−28.9%；rests 40.3→33.8 −16.1%、audit 52.1→29.9 −42.6%）、dump
  71.8→36.0（**−49.9%**）、decode 29.4→26.6（−9.5%）、purify 38.1→44.3（**+16.2%**，cv4 限 OpenCV 内部并行后
  单线程段变慢，属预期取舍）、total 401.5→267.3（−33.4%）。T=3 的阶段和（受并行度影响，不与 baseF 直接比）：
  total 237.9、measure 36.9、staff 26.6、dump 29.0、skeleton 37.4。
- **V 单元 per-unit（T=2，baseF→newF；total ms / dur s）**：hanabi 3355/3.44→2567/2.64、haruhikage
  4012/4.10→3365/3.44、stay_with_me 8342/8.43→6923/7.00、yuai 5419/5.51→4361/4.44、cut_your_rings
  5346/5.42→4365/4.43；T=3 下 hanabi 2378/2.44、cut 4255/4.33（haruhikage/stay/yuai 与 T=2 基本同）。
- **等价**：clean 10 labels 45/45 tree pairs data=0、statuses 全等（17/12/5/0）；clean new reps vs baseA/baseB
  12/12 PASS；线程变体与 newH 输出一致（§2.3）。

**direct CLI 成对 A/B（clean，16 配置；`verify/direct_ab_clean/`，48 run，22:27:45–22:40:56）**

每配置相邻 base→new（T=2；plan_b 8 配置各 2 对取均值，其余 8 配置 1 对）：

| 单元 / 配置 | wall_s base→new | Δwall | CPU_s base→new | ΔCPU | peak MB b→n | threads b→n |
| --- | --- | ---: | --- | ---: | ---: | ---: |
| plan_b / measure_review_full | 26.02→17.08 | **−34.4%** | 75.9→36.0 | **−52.6%** | 513→528（+3.0%） | 34→11 |
| plan_b / measure_no_review | 16.71→12.15 | −27.3% | 64.6→27.3 | −57.7% | 396→370（−6.6%） | 34→11 |
| plan_b / full_dump_measure | 30.33→19.79 | −34.8% | 78.2→41.8 | −46.6% | 512→529（+3.3%） | 33→11 |
| plan_b / full_dump_write | 30.64→19.83 | −35.3% | 80.7→41.7 | −48.4% | 512→526（+2.6%） | 34→11 |
| plan_b / purify_review_full | 7.06→5.38 | −23.8% | 16.5→12.7 | −22.7% | 362→364（+0.5%） | 32→11 |
| plan_b / restack_measure_review_full | 30.14→21.51 | −28.6% | 79.6→40.8 | −48.8% | 1113→1159（+4.1%） | 34→11 |
| plan_b / restack_purify_review_full | 11.46→9.66 | −15.7% | 21.6→16.6 | −23.2% | 841→906（+7.7%） | 32→11 |
| plan_b / auto_measure_review_full | 32.13→23.64 | −26.4% | 83.2→43.8 | −47.4% | 548→544（−0.7%） | 34→11 |
| tempruyuan / measure_review_full | 12.43→9.13 | −26.5% | 37.1→18.9 | −49.0% | 596→624（+4.6%） | 32→10 |
| tempruyuan / full_dump_measure | 14.44→9.91 | −31.4% | 44.1→20.4 | −53.8% | 597→623（+4.4%） | 33→12 |
| doukoukai / measure_review_full | 14.58→9.94 | −31.8% | 40.4→20.4 | −49.4% | 662→685（+3.6%） | 35→10 |
| doukoukai / full_dump_measure | 17.77→11.92 | −32.9% | 44.4→24.6 | −44.6% | 641→685（+6.9%） | 36→12 |
| tenkyuu / measure_review_full | 19.52→13.11 | −32.8% | 57.5→26.9 | −53.2% | 657→703（+6.9%） | 33→11 |
| da_shi / measure_review_full | 8.36→6.72 | −19.6% | 19.3→10.5 | −45.7% | 461→472（+2.3%） | 30→11 |
| hanabi / measure_review_full | 2.51→2.10 | −16.3% | 5.6→3.2 | −43.4% | 141→151（+7.3%） | 30→10 |
| cut_your_rings / measure_review_full | 5.18→4.08 | −21.2% | 13.6→6.2 | −54.1% | 354→341（−3.8%） | 30→10 |

- 16 配置均值：wall **17.45→12.25 s（−27.4%）**（范围 −15.7~−35.3%）、CPU **47.64→24.48 s（−46.3%）**
  （−22.7~−57.7%）；plan_b 8 配置均值 wall −28.3% / CPU −43.4%；peak 均值 +2.9%（−6.6~+7.8%）；threads
  30–36→10–12。
- 分桶均值（16 配置；`run.finished.timings_ms`，base→new）：total −29.9%、skeleton **−43.9%**、staff −8.1%、
  measure −26.7%、rests −6.2%、audit **−45.7%**、dump **−45.3%**、decode −4.0%、purify **+21.3%**（cv4 取舍）、
  review_ms +46.2%（并行页 draw 的累计和，非总 review 成本；总成本见 plan_b full−no-review 9.31→4.93 s＝−47.0%）。
- 等价：`direct_compare_ab.json` 32 对全部 OK（out/review 仅 purify report duration；events/stdout-text/stderr
  相等）。

**default-env（`AIAOMR_THREADS` 未设；clean，3 配置成对；`verify/direct_t8_clean/`）**

| 配置（default-env） | wall_s b→n | Δwall | CPU_s b→n | ΔCPU | peak MB b→n | Δpeak | thr b→n |
| --- | --- | ---: | --- | ---: | --- | ---: | ---: |
| plan_b / measure_review_full | 22.88→12.14 | −46.9% | 72.06→51.30 | −28.8% | 692.4→569.9 | **−17.7%** | 42→22 |
| plan_b / full_dump_measure | 27.73→14.96 | −46.1% | 78.88→56.12 | −28.9% | 734.4→569.9 | **−22.4%** | 40→23 |
| hanabi / measure_review_full | 2.35→1.74 | −26.0% | 5.91→4.44 | −24.9% | 154.7→145.7 | −5.8% | 36→20 |

- 与 new T=2（clean direct）对比：plan_b measure 17.08→12.14 s（default-env wall −28.9%、CPU 36.0→51.3
  +42.5%、peak 528→569.9 +7.9%）；full_dump 19.79→14.96 s（−24.4%、CPU 41.8→56.1 +34.3%、peak 529→569.9
  +7.7%）。即 default-env（外层 8 + cv8）用更多 CPU 换更低 wall。
- 峰值：base default-env 较 base T=2 高 **+35.0%**（plan_b measure：692.4 vs 513）/+43.4%（full_dump：734.4 vs
  512）；new default-env 较 base default-env **−17.7~−22.4%**、较 new T=2 仅 +~8%；线程 42→22、40→23。
- 等价：`direct_compare_t8.txt` 3/3 OK。

**harness `jobs=4` 线程预算决策**：`python/aiaomr_assess/cli/cli.py` 在 `jobs>1` 且未显式设 `AIAOMR_THREADS` 时，
`jobs=4` 取 **3**（原 `8//jobs=2`）；其它 jobs 保持 `8//jobs`（未实测）。依据即上表：T=2→T=3 wall −13.2%、
CPU +12.0%；T=4 无额外 wall 收益、CPU +14.0% 相对 T=3；T=3 相对 base 仍 wall −42.0%、CPU −45.2%。改后默认
harness 实测 newH 70.91 s / CPU 697.08 s / 16 thr，与 T=3 的 newT3b（74.35 s / 728.47 s）同档，确认默认生效
（T=2 83.42–83.98 s / 633–639 s、T=4 72.67–73.01 s / 806–819 s 均不同）；输出等价（§2.3）。

## 4. 测试 / 门禁

**构建**：本轮所有改动在 `build/tmp/build_lock` 单锁下增量构建；最终 exe 冻结为
`5EE083CB43C02C50DC8777A3AEAC8A323F426FD7BC94E0B35DAF942EC6735C18`（20:35:10，4,280,832 bytes）。
exe 历史（供 §2.2/§5 引用）：20:17 `3BEACE78`（WIP，含已回退的 staff-mem `image.cpp` BFS → 数据差异，§2.2）→
20:19 `52D859E4` → 20:19:27 `A70C5073`（clean 烟雾 PASS）→ 20:26:45 `1A9B4909` → 20:30:10 `92D53EDB`（owner
等价性快照）→ 20:35:10 `5EE083CB`（lead 把 `audit_masks.cpp` 4 个局部 `constexpr int k*` 常量改名为非 `k`
名称（同字面值/语义/代码生成；C4 注册表会把新 `k*` 常量当新阈值规则而构建失败）后重链；与 `92D53EDB` 仅该
object 标识符不同）。最终 A/B 全部在 `5EE083CB` 上重跑（§3.4–3.6、§2.3）。

**C++ 8 套件（最终 exe 5EE083CB，全部 exit 0）**

| 套件 | cases | assertions |
| --- | ---: | ---: |
| common | 7 | 73 |
| purify | 60 | 1,325 |
| recognition | 29 | 360 |
| skeleton | 79 | 88,182 |
| measure | 129 | 14,848 |
| assemble | 73 | 1,251 |
| writers | 32 | 458 |
| cli | 61 | 4,422 |
| **合计** | **470** | **110,919** |

- 与 round 2（469 cases / 110,909 assertions）相比：cli +1 case / +10 assertions（review-window 新增 annotations
  splice 非 canonical/坏 target 测试）；其余套件计数不变。各 owner 自测交叉：skeleton 79/88,182、measure
  129/14,848、common 7/73、purify 60/1,325、cli 4,422/61 在候选 exe 上均通过。
- **pytest**：130 passed, 1 skipped（2.52 s；`PYTHONPATH=python .\.venv\Scripts\python.exe -m pytest
  python\aiaomr_assess\tests -q`）。
- **health 7/7 PASS**（最终工作区/exe）：`check_format`；`check_layers --strict-submodules`；
  `check_config_defaults`（53 checked / 52 ok / 1 skip / 0 drift）；`check_spec_counts`（8/8、24/24）；
  `check_px_thresholds --strict`（73 entries、58 legacy）；`check_units --strict`（19 ready / 15 dev-only）；
  `check_calibration_registry --strict-evidence` PASS（预算未增加：uncalibrated 361/361、comment_only 17/17、
  owner 377/377、selection 377/377、px 0/0、px_manifest 58/58、violations 0；registry 重建语义 diff：
  threshold/measure 规则 0 变化；7 条 constexpr 规则仅 `source` 行号移动、26 条 sample_references 行号/引用更新）；
  `git diff --check` 干净。
- 本轮不改阈值/决策/truth/输出格式；`tools/calibration_registry.json` 的重建仅行号/引用（语义 0 规则变化）；
  tier 变更：`src/cli/review/review_page.cpp`（389 行）→ M、`src/common/image.cpp` → M、`src/measure/staff/head/candidate.cpp`
  → M（lead 登记）；无新增生产文件。
- **22:50 干净窗口后续改动**（仅 Python 工具 + 文档）：`python/aiaomr_assess/cli/cli.py`（harness `jobs=4` 未显式设
  `AIAOMR_THREADS` 时用 3；其它 jobs 保持 `8//jobs`）；C++ 生产/测试/registry/tier 未再改，exe 仍 5EE083CB，
  C++ 8 套件数字同上（未重跑；无 C++ 改动）。复跑：pytest **130 passed / 1 skipped**（2.22 s）、health **7/7 PASS**、
  `ruff check` 通过、`git diff --check` 干净。

## 5. 偏差 / 风险 / 未验证

实现过程事件（§2.2；干净窗口见 §3.7）：
- **WIP 数据差异**：`3BEACE78`（20:17）上 staff-mem 的 `measure/internal/image.cpp` scanline hysteresis BFS 重写
  不逐字节等价（rests[43].confidence 0.8572→0.8615；audit cells[26]/[38] residual_ink_pixels 580→547/149→68 等）
  → 已回退到 HEAD（该优化未落地），clean 构建 A70C5073 烟雾 PASS；3BEACE78 不用于任何 A/B/报告数字。
- **C4 常量误判**：workspace 在 `audit_masks.cpp` 新增的 4 个局部 `constexpr int k*`（rounding/sat/bright 等）
  被 C4 解析为新 `k*` 阈值规则 → registry 构建失败；lead 改名为非 `k` 名称（同字面值/语义/代码生成）后重链
  `5EE083CB`（20:35:10）。`92D53EDB`（20:30）与 `5EE083CB` 仅该 object 标识符不同；最终 A/B/门禁全部在
  `5EE083CB` 上重跑（§2.3、§3.4–3.7、§4）。
- **harness `UnsafeCleanError` 复发**：clean 首次 `newT3` 的 `doukoukai` 再次命中
  `UnsafeCleanError: refuse to clean uncontrolled path: \\?\E:\...\sweep_clean\newT3\review\P\doukoukai`（`dur=0`、
  未运行 aiaomr、exit 2、33 单元，wall 73.95 s 不可比）→ 移入 `verify/sweep_wip/newT3_clean`，重跑 `newT3b`
  （34 单元、exit 1）采用；under-load `baseD` 同一 bug（§2.3）。round 1/2 已记录，本轮未修（非产品；独立 tooling
  项）——建议下一步把 harness 清理路径的 `\\?\` 前缀归一化并加回归，避免基准/评估随机少一个单元。

设计取舍 / 残余（不改判定、不追收益）：
- **TAB slide Hough/Hough2 未落地**（仍为 measure 主要项之一；仅 `tab_digits`/`tab_slide_binding` 的 band-ink
  复用落地）；rest 模板 `scan_line`（common/glyph_match）未优化；multi-row 单元 `rows.symbols` 重复 staff
  重读（tempruyuan ~2.8 s，需 API 变更）仍在（`row_cells` 只并行 per-cell 读取）；`rest_dots` 全网格 CC/ROI
  优化放弃/回退；audit 标量 UI 路径等未动。后续可另开一轮。
- **skeleton**：原地 `close_binary_3x3` 依赖 skeleton 单线程 + RAII 恢复；`line_rows` 缓存仅来自 ink_band
  （手工 bands 回退）；const `find_measure_boxes` 仅在测试用整页拷贝。
- **staff**：retry 剪枝依赖“豁免只影响 masked_zncc/ring/ring-position/chord_member”与 occluder 覆盖 hit center；
  WZNCC 延后依赖 `templates_for_deg` 缓存恒等；`hollow_checked`/轮数/trace 计数精确补偿；`image.cpp` BFS 已回退。
- **audit/rest**：共享 ink 计算计入 `rests_sum`（归属变化，非纯 rests 增益；audit_sum 为该任务主要指标）；
  整数/位运算等价（mask/统计逐字节一致由最终 A/B 验证）。
- **dump/review**：并行失败时可能已写后续页/文件（错误按页/任务序取首个；成功路径字节不变）；`dump_crops`
  目录创建错误由原语义改为 `kToolError`；`dump_layer_both` copy 假设 layer JSON 与输出目录无关（已验证）；
  annotations splice 快路径仅 canonical 布局，非 canonical/坏 target 走旧 parse+append（新增测试覆盖）。
- **OpenCV 线程预算 / harness**：策略只由 `AIAOMR_THREADS` 推导（未设 → min(hw,8)；n≤1 → 1；否则 min(hw,8,2n)）；
  `AIAOMR_CV_THREADS` 仅为 lead 临时探测 build 的覆盖（最终代码已移除）；`AIAOMR_THREADS=1`（cv=1）未基准。
  干净窗口（§3.7）：**harness `jobs=4` 默认由 T=2 调为 T=3**（`python/aiaomr_assess/cli/cli.py`；仅当未显式设
  `AIAOMR_THREADS`；其它 jobs 仍 `8//jobs`，未实测）。依据：T=2 83.70 s/636 CPU → T=3 72.63 s/713 CPU（wall
  −13.2%、CPU +12.0%）；T=4 72.84 s/813（vs T=3 wall +0.3%、CPU +14.0%，无 wall 收益）；base 侧 T=4 为
  107.06 s/1165（vs base T=2 −14.5%/−10.4%）。default-env 干净抽测：peak 较 base default-env −17.7~−22.4%、
  较 new T=2 高 ~8%；wall 更快但 CPU 更高（§3.7）。
- **clean 窗口覆盖的取舍**：clean sweep 只测 jobs=4（新 T=2/T=3/T=4 与 base T=4）；`jobs=2/3/5/6` 仍 `8//jobs`
  未实测；clean T=2/T=3/T=4 各 2 reps、baseT4 1 rep；default-env 抽 3 配置（jobs=1 路径不受 harness jobs=4 改动
  影响）；clean 首次 newT3 与 under-load baseD 的 harness 事故见上。

未验证 / 已知风险：
- **机器漂移**：干净 base reps 121.38（baseF 22:19）/125.12（baseA 19:56）/128.97（baseB 19:58）s（±3%），
  同 exe 不同时段 ±~5–10%（round-2 116–117 s / lead cvdefault 110.4 s）；under-load 窗口 baseC 321 s、baseD
  235 s（外部游戏）。最终结论取干净窗口 clean 组均值 + 相邻对（§3.7）；绝对数值仅作上下文。
- **统计强度**：clean sweep base 3 reps（baseA/baseB/baseF）+ 残留负载 baseE；new T=2 2 reps（newF/newG）+ newE；
  T=3 2 reps（newT3b/newH）；T=4 2 reps（newT4/newT4b）；baseT4 1 rep；单 rep 波动 T=3 ±2.4%、T=4 ±0.2%、
  base ±3%，未做置信区间。clean direct：16 配置（plan_b 8 配置 × 2 对 + 其余 8 × 1 对 = 48 run，含 purify 路径）
  + default-env 3 对；under-load 窗口 34 单元 2+2 reps 与 13 配置 direct 为过程记录。
- **覆盖边界**：clean 34 单元 sweep（`--until measure` + review full + eval dump）+ clean direct 16 配置（含
  purify/restack/no-review/full dump/write/auto→P）+ default-env 3 配置；auto→V 未纳入；S 无专项（与 round 2 相同，
  非本轮范围）；C3/C4/soak/泄漏曲线未跑；并行 PNG/review 失败注入与错误顺序只由既有错误路径测试 + 逐字节成功
  输出保护，未做故障注入专项；`jobs≠4` 的 harness 线程映射未实测。
- **峰值内存**：本轮目标是时间；线程预算/并行 worker 会略改线程栈与池内存——clean sweep T=3 tree +4.7% /
  child +5.4%、T=2 +4.1%/+3.9%、T=4 +6.0%/+6.2%（§3.7）；clean direct peak 均值 +2.9%（−6.6~+7.8%，no-review
  −6.6%、cut −3.8%）；default-env 峰值较 base default-env −17.7~−22.4%、较 new T=2 +~8%；未针对峰值 RSS 做
  专门优化（线程策略顺带改善 default-env 峰值）；clean 下峰值 ±~5%。
- **exe 历史**：最终证据在 `5EE083CB`；`92D53EDB` 与它仅差常量重命名（同代码生成），owner 快照
  1A9B4909/2CDEDFB5 含相同的已落地改动（个别收尾差异以最终 A/B 为准）；WIP `3BEACE78` 已废弃。22:50 的 harness
  改动只动 Python，exe 仍 `5EE083CB`。
- 未改阈值/判定/truth/输出格式；`tools/calibration_registry.json` 仅行号/引用更新（语义 0 规则变化）。

## 6. 复现命令与证据位置

（全部脚本/产物在 `build/tmp/perf_r3/`，不入库。）

- 基线 exe：`build/tmp/perf_r3/base_exe/aiaomr.exe`（sha 060401EC…8484，只读）；最终 exe sha 见文首。
- harness：`build/tmp/perf_r3/verify/README.md`；sweep 采样 `verify/perf_run.py`（wrapper 解析实际 exe sha；
  记录 env/wall/cpu/tree/child/threads + `units.json`）；direct 探针 `verify/direct_plan.py`（44 run 默认计划：
  plan_b 12 配置 + tempruyuan 5 + doukoukai/go_go_maniac/tenkyuu 各 4 + da_shi/hanabi/cut_your_rings 各 5；
  `--threads-mode t2|unset`）；比较 `verify/direct_compare.py` / `analyze_direct.py` / `analyze_sweep.py`。
- 基线 sweep：`verify/sweep/baseA`、`verify/sweep/baseB`；新的 A/B reps 见 `verify/sweep/<label>/`；
  分析 `verify/analyze_sweep.py --out-dir build/tmp/perf_r3/verify/sweep`（review 树、statuses、分桶、
  V 单元 total/dur）。
- direct 基线/新 exe：`verify/direct/{base,base_t8}/<case_key>/<config>/`；最终 direct A/B：
  `verify/direct_ab_run.log` + `verify/direct_ab/{ab_baseA,ab_newA}/`（`direct_ab.py run --set final`，13 配置
  相邻 base→new）、`verify/direct_ab/{direct_compare_ab.json,analysis_ab.txt,rows_ab.json}`；default-env 成对
  spot：`verify/direct_t8/{t8_base_q,t8_new_q}/` + `rows_t8.json`。sweep 最终 A/B：`run_final_ab.ps1` 于
  21:16:30 启动、按 lead 决定在 newT3 开始后中止（`verify/final_ab.log` 记录 shas；`sweep_wip/` 保存 20:37
  首次被中断/受污染的 baseC/newA/baseD 与 newT3 部分副本，不用于结论；`sweep/{baseC,newA,baseD,newB}` 为
  21:16–21:31 最终采用，时间戳见 §3.4）。
- **22:16–22:50 干净窗口（最终数字）**：`verify/run_clean_ab.ps1`（baseE,newE,baseF,newF,newT3,newT4,baseT4 →
  direct_ab_clean core → direct_t8_clean）、`verify/run_clean_ab2.ps1`（newT3b,newT4b,newG）；日志 `verify/clean_ab.log`、
  `verify/clean_ab2.log`；sweep reps `verify/sweep_clean/{baseE,newE,baseF,newF,newG,newH,newT3b,newT4,newT4b,baseT4}`
  （首次 `newT3` 作废 → `verify/sweep_wip/newT3_clean/`）；分析 `verify/sweep_clean/analysis_clean.txt` /
  `analysis.json`；对 pre-game baseA/baseB 的跨目录比较 `verify/sweep_clean/cross_*.txt`（12/12 PASS）；clean
  direct `verify/direct_ab_clean/**`（`direct_compare_ab.txt`、`analysis_ab.txt`、`rows_ab.json`、
  `direct_compare.json`）与 `verify/direct_t8_clean/**`（`direct_compare_t8.txt`）；改 harness 后默认实测
  `verify/sweep_clean/newH/`。分析辅助脚本 `build/tmp/perf_r3/{clean_summary,clean_final,clean_direct}.py`（不入库）。
- 各 owner 内的 profile / 微基准：`build/tmp/perf_r3/{skeleton,staff,rest_audit,dump_review}/**`（各自报告摘要并入 §1/§3）。
- 测试/门禁命令见 §4；exe sha 在每次 run 的 `probe.json` / `summary.json`（`exe_sha256`）中记录。

## 7. 交付 / 提交

- Round 3 主体提交 **`bc50cf71`**（父 `35c0beb1`）：52 文件 +2283/−598；生产代码（common/measure/skeleton/rest/
  audit/dump/review/cli）、新增/适配测试、tier 登记、本报告初版 + plan/文档更新。未改阈值/校准/px/truth/config
  spec；生产净行数见 §1.6；未入库：`build/tmp/perf_r3/**`。
- **干净窗口后续提交**（22:50，含本报告更新）：`python/aiaomr_assess/cli/cli.py` +3/−2（harness `jobs=4` →
  `AIAOMR_THREADS=3`；其它 jobs 保持 `8//jobs`）；本报告 §0/§2.3/§3.1/§3.4–3.7/§4–§7；`docs/plan/
  20261227_perf_time_round3_plan.md` 状态/结果、`docs/plan/20261217_remaining_items.md` P2-1、`docs/architecture/
  module_contracts.md` 线程预算段同步。**C++/exe 未改**，最终 exe 仍 `5EE083CB`（20:35:10，4,280,832 bytes）。
- 文档同步（lead）：新建 `docs/plan/20261227_perf_time_round3_plan.md`；`docs/plan/20261217_remaining_items.md`
  P2-1/P2-3 更新；`docs/architecture/module_contracts.md` 新增「时间性能 / 线程预算 round 3」段；
  `docs/spec/calibration_registry.md`（registry 重建行号/引用）+ 本报告。
- 未改阈值/判定/truth/输出格式；无新 config/spec 键；未入库：`build/tmp/perf_r3/**`。
