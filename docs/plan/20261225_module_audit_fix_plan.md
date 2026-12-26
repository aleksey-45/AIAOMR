# 2026-12-25 模块审计修复计划

- 依据：[20261225_module_audit.md](../reports/20261225_module_audit.md)（52 条发现：阻断 10 / 建议 34 / 需讨论 8）
- 基线：审计时的 `035dd893` + 并行 WIP 已合并为 v0.5.1，实施基线为 HEAD `c8fc942a`（工作树干净）
- 纪律：一次一事、Conventional Commits、最小变更；不改 `archive/`、truth 与原图；`outline.md` 仅在 B10 需要时按授权修改；生成物只写 `build/tmp/` 或 `assessment/review/`
- 前置：**先让当前并行 WIP 落地并重跑基线**（C++ 8 套件、pytest、health 7/7、`git diff --check`），再按本计划分批提交

---

## 1. 已定决议

| 项 | 决议 | 计划动作 |
|---|---|---|
| B3 MusicXML 丢 ghost/slide/dead | **真正编码**；legato/shift 与单侧方向写 warning **不记 lossy**；未配对 pair 记 `slide_unmatched` lossy（strict 拒绝） | §3.1 |
| B4 glyph 模板缩放 | **必须等比缩放**（保留现有实现） | §3.2：只改契约文字 + 补直接测试 |
| B10 purify Unknown→P | **先当 P**（保留现有行为）；已授权按需同步 `outline.md` | §3.3：只改注释与 spec，不改行为 |
| S11 的 px 宽度门 | **UI 竖线只能用颜色判定**，px 宽度门是多余的第二套机制 | §3.4：删 px 宽度门，颜色判据改相对噪声底 |
| S20 的 px | 保留（模板对齐搜索窗/NMS，绑 1px 容差，颜色不适用） | §3.4 末段：只补注释，不改名不登记 |
| S22 拍号兜底删除 | **不管** | 不列入计划 |
| S26 expected manifest sha256 | **删掉** | §3.5：删 17 个清单 + 写方 + 文档 |
| D8 instrument 接受集合 | **unknown 与 clarinet 都允许，其他不改** | §3.6 |
| D5 TAB 弦数 1..7 硬编码 | **按 `string_count` 动态覆盖全部弦** | §2.5 T44 |
| 其余全部条目 | 认可，执行 | §2、§4 |

**决策已全部收齐**，无待确认项；实施前只需跑批次 0 基线。

### 1.1 执行进度

| 任务 | 状态 | 提交 | 验证 |
|---|---|---|---|
| T1（B1）review 清理 song 校验 | 已完成 | `6b400bea` | `aiaomr_cli_tests` 839 assertions 全过；端到端 `--song ...`/`a.`/`NUL` 退出 3 且未删除任何文件 |
| T2（B5）协议脚本默认输出 | 已完成 | `43ca1259` | 默认值改 `build/tmp/c3/results`；`sensitivity.py --result docs/archive/...` 运行期被拒且未写归档 |
| T3（S24）清单路径逃逸 | 已完成 | `a28e2c0c` | pytest 121 passed / 1 skipped；`check_units --strict` ready=19 / dev-only=11；真实语料 discover 30 单元 |
| T4（B2）GP7 默认校验范围 | 已完成 | `242ce5c1` | writers 405 assertions / 26 cases、assemble 1212 / 68 全过；新回归在未修复时 3/4 断言失败（已实测） |
| B3（§3.1）MusicXML 真编码 | 已完成 | `33e48a5a` | writers 429 assertions / 28 cases 全过；notehead/slide 的元素顺序、属性与取值按 MusicXML XSD 内容模型逐项核对；kletka 真实 `.musicxml` 写出 exit 0 |
| T8（S7）MusicXML 原子落盘 | 已完成 | `cd01cd11` | 临时文件被目录占住时写失败且既有目标保持原样；成功时覆盖并清掉临时文件 |
| T7（S6）MusicXML tie 前驱 | 已完成 | `62eca015` | writers 446 assertions / 30 cases 全过；未配对 tie 记 `tie_unmatched` lossy，strict 拒绝且不落盘 |
| T9（S5）越界 ending/barline/repeat | 已完成 | `86e5a130` | assemble 1224 assertions / 69 cases；越界目标记 `repeat_close_unmatched` / `barline_unmatched` / `ending_range_invalid`，界内部分照常落位 |
| T10（S1）+ T11（S2）P 批量非法帧与 `max_pages` | 已完成 | `50190bd5` | purify 1121 assertions / 51 cases；合法-非法-合法产 2 页 + `frame_invalid`；全非法仍 `E_PURIFY_FAILED`；`max_pages=1` 只产 1 页 + `max_pages_exceeded` |
| T12（S8）`write_review` 写失败 | 已完成 | `269ad4bc` | common 23 assertions / 3 cases；annotations 写失败返回 `kToolError` |
| T13（S9）dev-only 缺图仍 pass | 已完成 | `187fa9a0` | pytest 125 passed / 1 skipped；缺图返回 `status="error"` + `smoke.ok=False` 并列出缺失文件 |
| T14（S10）损坏数据退出码 | 已完成 | `bf8ea1d8` | 坏 JSON / 坏编码 / schema 不符 → `_DataError`/`UnitError`（退出码 2），不再落到 1/3 |
| T6（S4）voice 2/3 校验 | 已完成 | `16fe8219` | assemble 1230 assertions / 70 cases；voice 2/3 的 `kEmpty`、带音符休止、时值缺口都进入诊断，文档结束 slide pending 覆盖四个声部 |
| T5（S3）第二声部跨小节 tie | 已完成 | `f9cc4b62` | assemble 1235 assertions / 71 cases；新回归在未修复时 2 断言失败（已实测）；跨格载体改为按 voice 的 `PreviousNotes` |
| §3.3（B10）Unknown→P 文字 | 已完成 | `f81427c5` | `to_purify_class` 注释 + `recognition_spec.md:61` 改为分层表述；`outline.md:80` 本就是 CLI 层，无需改 |
| §3.6（D8）instrument 允许 unknown+clarinet | 已完成 | `47a4b8d3` | schema 已含 clarinet/unknown；`cli_units.py` 与 `check_units.py` 的 `INSTRUMENTS` 加 `unknown`；pytest 126 passed / 1 skipped、`check_units --strict` ready=19 / dev-only=11 |
| §3.5（S26）删除 expected manifest | 已完成 | `2db49728`（+ 模板清单删除） | 删除 14 个已跟踪 `expected/manifest.json`、`_write_manifest` 写方与 `assessment.md` 的 sha256 要求；`make_expected --check` skeleton=16 / measure=16 / failed=0 |
| T15（B7）rest 平移漏 accidentals | 已完成 | `af30aaa1`（与 T16 同提交） | measure 12545 assertions / 121 cases；`shift_symbols_to_crop` 同步平移 accidentals；**无专用回归**（需要带偏移 `staff_local_box` + 已接受临时记号的 fixture） |
| T16（B8）目标行不可读回退 | 已完成 | `af30aaa1` | 声明目标不可读 → `E_MEASURE_FAILED`（新回归）；`validate_target_rows` 比对 `row.staff` 与 `meta.target_staff`；kletka `--until measure` 仍 exit 0（cells=65） |
| T17（B9）head trace 下标 | 已完成 | `a38b9c32` | 存活候选的 `trace_begin` 按被擦区间下调；measure 全绿；**无专用回归**（需要 M74 紧邻和弦 fixture 上的 trace 身份断言） |
| T19（S12）`string_count` 越界 | 已完成 | `533695c9` | recognition 356 assertions / 28 cases、cli 847 / 42 全过；`>12` 在配置期报 `E_CONFIG_ERROR`，4..12 写 hint、1..3 仍忽略 |
| T20（S13）audit 漏 slide_pairs 弧 | 已完成 | `996b6cb2` | measure 12549 assertions / 122 cases；`build_symbol_shape` 补 pair 的斜线与 legato 弧 mask，`detected_symbol_count` 计入 `slide_pairs`；新增不依赖 fixture 的合成回归（4 断言） |
| T22（S15）connector tie 容差 | 已完成 | `515596b5` | 唯一 tie 仅在窗口内没有严格更便宜的非 tie 读法时才优先，否则弃权；measure 全绿（M42 等代价 tie 回归仍过）；**无专用回归、未做真实语料 connector 计数对比**（覆盖缺口） |
| T21（S14）TAB 与 audit 灰度口径 | 已完成 | `225f7ed0` | 两处 `gray_of` 改用 `common::luma_rgb`（BT.601）；measure 12551 assertions / 123 cases；新增非等值 RGB 回归（BT.601=159/142，整数平均会是 120/106）；**评估对比**：assessment/P 24 单元 `--until measure` 前后无状态变化、note/column/rest 计数与准确率指标全同，仅 6 单元 measure dump hash 变化、`plan_b` 的 `tab_slide_notes.actual` 68→72（expected 93，仍 fail） |
| T18（S11）thin 门 | 已完成（最终：删 px 门 + 3×3 闭运算 + 附着判据不短路） | `4e9626ed` + `45732531` + `b8bec302` | 最终形态：删掉 thin px 宽度门（`BarScanSpec.thin_filter_min_width` / `has_wide_run`）；`find_measure_boxes` 在系统带 ROI 做二值 3×3 闭运算（只把闭合新填像素置 0）并重影缝（3px+1px 双小节线→5px 单 run、空心谱线→实心）；单 staff `barline_width` 豁免不再短路 `single_staff_run_has_attachment`（带内有附着也拒——3/4 拍号字形笔画闭后 5px、臂 30–47px 被拒）。P 24：11 变（doukoukai 9→2 failures、135→136 小节；seiza slide 16→17；plan_b slide 72→71；8 单元 hash/audit warnings；gallery_without_tab 及其余 12 同基线）；V 6：stay_with_me 121→120（首格 3px 假格消失），其余一致；无 status 回归；skeleton 6172/72（+T18 回归）；全门禁过 |
| T23（S16）rest 输出框 | 已完成 | `6f81076d` | 整字形连通域路径改用 `best.x/y/w/h` 作 `StaffRest.box`（`x_ratio`/`line_index` 同源），组件 bbox 仅作候选来源；measure 12551 assertions / 123 cases；**评估对比**：assessment/P 24 单元无状态变化、休止/音符计数不变，13 单元 `rests_sha256` 变化、`seiza_ni_naretara` 的 tab_clear 违规框约 1px 位移、`plan_b` 的 `rest_tab_clear` 诊断 5→7（共 190 个输出休止，仍 fail）；**无专用回归**（「合并碎片后 bbox 大于模板」用例待补） |
| T24（S19）header_cut 覆盖率口径 | 已完成 | `6fc27687` | 80% 行覆盖率改按本系统 boxes 并集 x 范围（夹在 content 内）计算，不再用整页 `page.content`；skeleton 6196 assertions / 71 cases；新增短 last-system 回归（未修复时 `row_cut_x=150,0`，已实测失败）；**评估对比**：assessment/P 24 单元无状态与计数变化，仅 `aitsura_zenin_dousoukai` audit warnings 182→183 + rests hash、`doukoukai` rests hash 变化 |
| T25（S21）拍号几何门 | 已完成 | `b8b5575f` | `header_timesig_readable` 在模板读取前要求 `is_timesig_geometry`（`item.split` + 宽高带），不再让非 split 字形/调号簇只凭上下半片过数字模板门就被当拍号并终止 key 链；skeleton 6201 assertions / 72 cases；新增非 split 负例（未修复时返回 true，已实测）；**评估对比**：assessment/P 24 单元报告逐字段一致（无状态/指标/hash 变化） |
| T26（S25）unit id 唯一性 | 已完成 | `0a6ba725` | `check_units.duplicate_unit_ids` 记录首次出现位置并把后续同名单元判 invalid；`make_expected` 的 `iter_units`/`print_cells` 复用同一校验，重复时报错退出而不是静默取第一个；pytest 127 passed / 1 skipped（新增 `P/bass` 与 `P/piano` 同 id 用例）、`check_units --strict` ready=19 / dev-only=11、`make_expected --check` skeleton=16 / measure=16 / failed=0 |
| T27（S27）review_inspect truth 映射 | 已完成 | `0e114b95` | `truth_bars` 同时尝试仓库根相对与单元语料目录相对 `truth.path`，并把顶层 `bars`/`measures` 归一化为同一索引数组（无 `index` 的条目跳过）；pytest 129 passed / 1 skipped（2 个新用例：单元相对 + `measures` 键、仓库根相对） |
| T28（S28）review index 三元键 | 已完成 | `c580bb21` | C++ index 条目写入 `instrument`（取 recognition 观察）并按 `(class, instrument, id)` 查找/创建；assessment 重建根 index 时并入 C++ 写的 group index（三元键优先，其次唯一 `(class, id)`，语料 instrument 为准），`until=write` 不再退回默认阶段；cli 852 assertions / 42 cases、pytest 130 passed / 1 skipped；真实 `--until write --review` 运行验证 group index 含 `instrument` 与 `recognition..write` stages |
| T29（S29）staff review 只画目标行 | 已完成 | `ae603a72` | `StaffStageResult` 新增 `rows`（`read_staff_cells` 的逐 kept staff 行），staff review 在多 staff 行时传入（单行/legacy 仍传 nullptr，行为不变；不写 `context.staff_rows`，保持 measure/write 的 T19B 语义）；cli 854 assertions / 43 cases（新增双谱表用例；修复前 `StaffStageResult` 没有 rows 字段） |
| T30（S30）多 staff 单小节 review 坐标 | 已完成 | `f04bfd03` | `write_single_measure_review` 改为「底图决定偏移」：用 `staff_image` 时偏移 0，用整格 `crop.image`（多行，或 keep=false 无 `staff_image`）时按 `skeleton::staff_frame_offset` 平移；stems/accidentals/dots 一并走 `offset_rect`；cli 858 assertions / 44 cases；新增双行回归（未修复时墨迹落在未平移位置，已实测失败） |
| T31（S31）小写 `--class` | 已完成 | `84c7cb50` | `run_command` 在任何事件/阶段之前把解析成功的 `--class` 归一化为 `"P"/"V"/"S"`（`auto` 原样、非法值仍退出 3）：`run.started` 不再写原始小写，流式净化对 `p` 也生效；cli 862 assertions / 45 cases；新增 `run_cli` 用例（未修复时事件含 `"class":"p"`，已实测失败） |
| T32（S32）`--measure-index` 静默忽略 | 已完成 | `98fc9bd2` | 单小节 staff review 图移出「staff 为 final stage」分支：`review` 开启 + review-level full + 给了 index 就写（staff/measure/write 都会跑 staff 阶段），help 同步声明适用阶段；cli 864 assertions / 46 cases；新增 `--until measure` 用例（修复前不写图） |
| T33（S33）`json_value<int>` 越界 | 已完成 | `cba22dd6` | 整数改走 `json_integer`/`json_unsigned`（64 位读 + `numeric_limits` 校验）：`json_value` 越界回退 fallback，`row_spec_from_json`/`row_plan_from_json` 的 `transpose_semitones` 越界报 input error；范围逻辑放 `src/common/json.cpp`，公共头保持 261/270 非空行；common 32 assertions / 4 cases（新增 INT_MAX+1 / INT_MIN-1 / uint64 边界用例）、recognition 360 / 29（新增越界移调用例），其余层全绿 |
| T34（S34）row_ownership 两行空隙 | 已完成 | `b2fd0263` | `shared_band` 改半开边界（上行 `hi = mid`、下行 `lo = mid + 1`），每个 y 恰好归一行；crop 框余量在切分点裁到 `mid + 1`（相邻框仍不重叠，本行越过中点的自身墨迹不裁）；purify 1124 assertions / 52 cases；新增「兜底块每个像素至少在一行 crop」回归（未修复时 62 px 丢失，已实测）；**评估对比**：assessment/P 24 单元 `--until measure` 前后报告逐字段一致 |
| T39（B4）契约文字 | 已完成 | `b591783c` | `clef_acc_templates.hpp` 物理尺寸注释改为等比配方（宽高共用同一 `scale = deg * 0.5 * (width_deg/src.width + height_deg/src.height)`）并指向 `20261225_uniform_template_scaling.md`；该报告补「后续同步」小节；不改代码/阈值 |
| T38（S23）deg 锁定 API 直接测试 | 已完成 | `71946b14` | `test_glyph_match.cpp` 新增用例：9 个原型在 deg 8/16/20/33.3 下尺寸符合等比配方、宽高比与源一致（取整误差内）、重复调用命中同一缓存、非法 deg（0/负/NaN）返回空；measure 12695 assertions / 124 cases |
| T37（S20）`scan_line_binary` px | 已完成 | `8cceecc6` | 只补注释：±2 搜索窗 / ±3 band / 4px NMS 下限是与 1px Chebyshev 容差绑定的机械量（非「UI vs 墨」判别，颜色不适用）、刻意不登记 C4/px manifest（新增 px 豁免会被 `--strict-evidence` 判违规）、窗口是绝对 px 不随 deg 放大而 NMS 半径随模板宽缩放（下限 4px）；无行为变化，common 32/4、measure 12695/124、`check_px_thresholds --strict` PASS |
| T40（D1）audit 缺 `staff_symbols` | 已完成 | `b242f72e` | 未给该格 staff 符号时不再用空符号跑 audit 并标 `kExecuted`：记 `audit_inputs_missing` warning + 新状态 `kSkippedMissingInputs`；生产路径每格都有符号条目，CLI 行为不变；两个既有用例改为传符号以继续断言 `kExecuted`；measure 12701 assertions / 125 cases、cli 864/46；`src/measure/api/cells.cpp` S→M（301 行） |
| T45（D6）负八度 | 已完成 | `836e4df5` | MusicXML（`musicxml_plan.cpp` 诊断）与 GP7（`gpif.cpp` 投影）都加八度 0..9 校验并 fail loud（`E_WRITE`）；不改 common 的 `midi 0..127` 语义；writers 458 assertions / 32 cases（新增两条用 `pitch_from_midi(12, 7)` 的 B#-1 用例，断言报错且不落盘） |
| T46（D7）非目标行 abstain | 已完成 | `6d50e60c` | 非目标 staff 行的 rest abstain 不再静默隐藏：画行级框（skeleton `MeasureRow.box` 页面帧）并带 `A row<index>:<reason>` 标签，不重复整格框；cli 866 assertions / 46 cases（多行用例新增 abstain 断言） |
| T42（D3）暂定邻头 | 已完成 | `6dd3daa3` | 暂定邻头（`head.gate.ring` 被拒的空心候选）只允许「与已接受符头同和弦列」的候选（x 错位 ≤ 半个头宽之和、y 间隙 ≤ 一个头高），与和弦无关的 ring 失败不再扩大豁免区；measure 12701 assertions / 125 cases（紧邻和弦回收 fixture 不变）、assessment/P 24 单元前后报告一致 |
| T44（D5）TAB 弦数 1..7 | 已完成 | `566f821f` | canonical 校验的 per-string 状态机改为按 `header.string_count` 覆盖全部弦；legacy 校验的 8 槽定长数组改为 map/set 并按同一上界（1..7 行为不变）；assemble 1251 assertions / 73 cases（新增 canonical 与 legacy 的 8 弦用例：跨弦 tie 成立、同拍同弦重复被检出），writers 458 / 32 不变 |
| T43（D4）band 外加线音符 | 已完成（取方案②：记录限制） | `41efdd97` | 按计划的备选路径：契约（`row_ownership.hpp`）、装饰判定注释与 `row_ledger_band_test.cpp` 均写明「只收与 band 连通的 band 外加线音符；与 band 无连通的无符干全音符等按装饰处理、不进裁片」；纯注释、无行为变化，purify 1124 assertions / 52 cases。方案①（放行 `ledger_residual`/`pure_ledger`/厚符头证据）需要「加线音符 vs 装饰」的 measured 判别依据（装饰文字/括线同样有短横 run），未擅自引入 |
| T35（S17）梁贴线细 run 门 | 已完成 | `f1cea764` | 实测（`build/tmp/measure_thresholds/report.md`）5 单元/361 格/869 梁（truth 320 格 756 梁 exact）：真梁厚 1.08–2.35×thickness_min（p50 2.0×）、on-line accepted 无 <1.0×；被跳 0.5–1.0× 共 124 列/92 段（1–14px，≤0.475deg）vs 真梁最短 0.765deg；gate_off 仅 3/869 梁 +1px；合成 M27 关门/0.5× 丢第二层 → 保留 1.0×；提升为 `Beams::on_staff_line_tol_deg=0.10`、`on_staff_line_thin_ratio=1.0`（默认=原行为）并登记两条 derivation；measure 12705/125、[beam] 52/6；exemption 106→108、scan.cpp M→L、test_beam_merge S→M；规则 490→492 |
| T36（S18）`detached_line_min_run` | 已完成 | `40a837f6` | 实测 10 单元/42 页/794 格（44,519 gap 行→609 对象）：54 个被接收全是带 tick 括线（0.573–0.932），非括线 max 0.385，0.4–0.57 空带 → 保留 0.50，命名为 `kDetachedLineMinRunRatio`（整数 floor 语义不变）+ 登记 derivation；边界测试宽 700 349 拒/350 收、宽 701 350 收；skeleton 6205/73、[crop] 13/5；规则 492→493（constexpr 219） |

实施中相对原计划的调整：
- T2：`RESULTS_DIR` 拆成 `ARCHIVE_DIR`（只读输入）+ `DEFAULT_RESULT_DIR`（可写输出）+ `reject_archive_output` 守卫；`multiscale_grid` 的 `--summary-json` 也纳入守卫。
- T3：`check_units.py` 不跨包 import（health 解释器是系统 Python，无 numpy/PIL），改为与 `core/unit_paths.py` 同口径的本地副本，并在测试里直接加载脚本验证。
- T4：默认路径选中目标轨**全部 staff**（目标 staff 保持无 prefix 的旧文案与顺序），与 `writers::resolve_write_tracks` 的默认写出范围一致。
- B3：`musicxml_plan.cpp` 因新增滑音布局 378→504 行，`tools/file_size_tiers.py` 由 M 改档 L（职责仍是「写前规划 + 诊断」，按改档处理而非拆分）；完整文档 XSD 校验未做（music21 自带 XSD 引用 `xml:lang` 未 import，lxml 无法加载 schema），改为按 XSD 内容模型核对 `note` 子元素顺序、`notehead`/`slide` 属性与取值。
- T7：tie 布局从 `musicxml.cpp` 移到 `musicxml_plan.cpp`（writer 与诊断共用同一实现，避免两套规则）；新增的 notehead/slide/atomic/tie-unmatched 用例拆到 `src/writers/tests/unit/musicxml_marks_test.cpp`（`musicxml_test.cpp` 回到 L 档内，新文件登记 S 档）。
- T10/T11：只改批量入口 `purify_pages`（与审计口径一致）；CLI 的 P 流式路径 `purify_append` 未改——它对空帧仍在入口报 `kImageInvalid`，且流式不存在「整批已成功页被丢弃」；若后续要让流式也限页，需同时处理 `purify_append` 里对 `sink.pages.back()` 的系统行重排。
- T12：`write_review` 改走共享 `write_text_file`，并给该 helper 在写后补 `flush()` 再判流状态（否则缓冲写失败要到析构才暴露）。
- §3.5（S26）：V 的 2 个本地 `expected/manifest.json`（`assessment/V` 为 ignored 本地语料）按「不改 `assessment/V`」保留未删；`_write_manifest` 已删，后续 `--freeze-measure` 不会再生成新的清单。
- T15/T16 同在 `row_frame.hpp` 且一起验证，合并为一次提交；`src/measure/tests/unit/test_multi_staff_target.cpp` 291→313 行，`file_size_tiers` 由 S 改档 M。
- 覆盖缺口（待补）：T15 的专用回归（偏移 staff 子图 + 已接受临时记号 + 休止候选）、T17 的 trace 身份断言（M74 紧邻和弦 fixture）、T22 的「更便宜非 tie 读法」合成回归与真实语料 connector 计数前后对比、T23 的「合并碎片后 bbox 大于模板」用例。
- T21（S14）会触碰 TAB 判定，按承诺先做了改动前后的语料对比再提交；证据留在 `build/tmp/t20_before/report.json`、`build/tmp/t20_after/report.json` 与 `build/tmp/t20_diff.txt`（生成物，不入库）。`tab_slides.cpp` 的 `gray_of` 是文件内静态副本，未单独加测试，由同一改动与 `plan_b` 滑音计数对比覆盖。
- 进度表编号更正：S12/S13/S14/S15 对应 §2 的 T19/T20/T21/T22（此前误记为 T18/T19/T20/T21；T18 是 S11 thin 门，仍未做）。
- `src/skeleton/tests/unit/header_cut_first_note_test.cpp` 291→330 行，`file_size_tiers` 由 S 改档 M。
- 校准 registry：本会话的源码行号漂移（`tab_slides.cpp` 的 `gray_of` 重写、purify 注释）导致 `check_calibration_registry --strict-evidence` 出现 9 项锚点/计数失败，已用 `tools/calibration_registry.py --build` 重建（`b007e4ff`），未改任何阈值或证据值；重建后 `--strict-evidence` PASS。
- T33：一次 `clang-format -i include/aiaomr/common/api.hpp` 把整文件重排（+40 非空行、越过公共头预算 270），已 `git checkout` 还原后只保留最小改动（+13/−2，261/270）；此后不再对整文件跑 clang-format，只保证改动行 format-clean。
- T41（D2）错位和弦并组：**用户决定删除该任务**（认为审计「共享符干不构成独立附着证据」的理由不成立）。`stems_marks.cpp` 的 `can_merge_staggered` 保持现状，不改判定、不补「一簇无 stem」负例；T41 从 §2 与进度表移除。
- T35/T36（S17/S18 阈值）与 T18（S11 颜色判据）改为**先派发实际测量**（子代理做只测量的调查，报告写到 `build/tmp/measure_thresholds/report.md`、`build/tmp/measure_color/report.md`，生成物不入库），测量结果回来后再决定是否改阈值/登记 C4。**T35/T36 实测已回**：两门现值（1.0× 与 0.50）都被分布支持 → 只做具名 + C4 derivation 登记（见进度表 `f1cea764`、`40a837f6`）；**T18 颜色实测已回**（`build/tmp/measure_color/report.md`）：color-only 被数据否定（V 净化后颜色分支 0 正；删 TAB 2px 门会 da_shi +1 小节且无 warning），实测建议改 deg 相对宽度守卫 → 见 §3.4 实测回执，待用户决策。

---

## 2. 无决策依赖、可直接执行的任务

### 2.1 P0：受控边界（数据丢失/越界）

| 任务 | 位置 | 动作 | 验证 | 风险 |
|---|---|---|---|---|
| T1（B1）review 清理 song 校验 | `src/cli/core/paths.cpp:134-147`、`src/cli/core/options.hpp:181-191,243-300`、`src/cli/pipeline/pipeline.cpp:99-113` | ① 新增 `is_safe_song_segment`：拒绝末字符为 `.`/空格、全点号名、Windows 保留设备名（CON/PRN/AUX/NUL/COM1-9/LPT1-9，含带扩展名形式）、`* ? < > | "`；② `clean_review_unit` 删除前断言 `normalize_path(target).parent_path() == normalize_path(root)/group` 且 `target.filename() == song`；③ 保留现有 `--song` 常规用法（`song.v2` 这类中间带点仍允许） | `aiaomr_cli_tests`（`paths_test` 现有 review 安全用例保持绿）+ 新增 `--song ...` / `--song ....` / `--song NUL` / `--song "a."` 拒绝且不删除任何内容的用例 | 低；只收紧校验，不改正常路径 |
| T2（B5）协议脚本默认输出 | `tools/assessment/protocols/common.py:68`、`baseline.py:221,232` 及 `perturb/sensitivity/loo/ablation/report` 同模式、`tools/assessment/protocols/README.md` | ① 拆成只读 `ARCHIVE_DIR` 与可写 `DEFAULT_RESULT_DIR = build/tmp/...`；② `--result`/`--out` 默认指向 `build/tmp`；③ 显式拒绝落在 `docs/archive` 下的输出路径（参数错误）；④ README 命令同步 | 跑 `baseline.py --help` 与一次 dry-run（`--out-root build/tmp/...`）确认不再写归档；`git status` 确认 `docs/archive` 无改动 | 低；历史归档文件保持原样 |
| T3（S24）清单路径逃逸 | `tools/assessment/check_units.py:66-96`、`python/aiaomr_assess/cli/cli_units.py:90-95,185-188` | 统一一个校验函数：`images[]`/`truth.path` 必须是相对路径、不含 `..`、`resolve()` 后仍在单元目录内、不是软链接逃逸；发现/静态检查/运行期读取共用 | 新增 pytest：`../`、绝对路径、软链接三类清单判 invalid / 拒绝；`check_units --strict` 仍 ready=19 / dev-only=8 | 低；现有清单均合规 |

### 2.2 P0：静默有损（`--strict` 放行）

| 任务 | 位置 | 动作 | 验证 | 风险 |
|---|---|---|---|---|
| T4（B2）GP7 默认校验范围 | `src/assemble/layout/tracks/validate.cpp:837-847`、`src/writers/track_select.cpp:36-46` | 默认（未给 `--write-tracks`）时把 diagnostics 覆盖到**目标轨全部 staff**，与默认投影范围一致 | 新增回归：双 staff 目标轨、第二 staff 含 `kEmpty` → 默认 GP7 写出必须 `incomplete_beats>0` 且 strict 拒绝 | 中；实施前先确认 `gpif.cpp:296-324,403-418` 确实投影整轨全部 staff（审计未复核） |
| T5（S3）第二声部跨小节 tie | `src/assemble/layout/rhythm.cpp:273-282`、`rhythm_align.cpp:305-365` | 跨格携带每 voice 的前驱音符集合（不只 `voice_previous[0]`），目标行与非目标 staff 行都复用 | 新增第二声部跨小节 tie 回归：非 strict 不再报 `tie_dropped`，strict 可通过 | 中；改动落在装配主链，需先冻基线 |
| T6（S4）voice 2/3 校验 | `src/assemble/layout/tracks/validate.cpp:709-754` | 按实际 voice 0..3 分别维护 tie/slide 状态、时值累计与诊断，不再固定两份 voice state | 新增 voice2/3 的 `kEmpty`、rest 带音、时值缺口用例 | 中 |
| T7（S6）MusicXML tie 前驱 | `src/writers/musicxml.cpp:303-318`、`musicxml_plan.cpp:276-286` | tie 布局返回未匹配数量；未匹配按 `tie_unmatched` lossy（与 GP7 一致），strict 拒绝 | 新增 rest 后 tie、错音高 tie 回归 | 低 |
| T8（S7）MusicXML 原子落盘 | `src/writers/musicxml.cpp:579-588` | 复用 GP7 的 `.tmp` + rename + 失败清理（对照 `src/writers/gp7/write.cpp:156-167`） | 新增「目标已存在且写入失败仍保留原内容」回归 | 低 |
| T9（S5）越界 ending/barline/repeat | `src/assemble/layout/assemble.cpp:199-277,383-456` | 建计划后用 `display_indices` 校验目标显示格；缺失项记 `ending_range_invalid` / `barline_unmatched` / `repeat_close_unmatched` | 新增越界记号单测 | 低 |
| T10（S1）P 批量非法帧 | `src/purify/p_flow.cpp:339-374` | 非法帧记 `frame_invalid` warning + `++dropped_frames` 并 continue；仅 `pages.empty()` 时报错（与 V/S 一致） | 新增「合法-非法-合法」三帧回归 | 低 |
| T11（S2）P 路径 `max_pages` | 同上 | 统一执行 `effective_max_pages`，到上限停止产出并记一次 `max_pages_exceeded` | 新增 `max_pages=1` + 两帧用例 | 低 |
| T12（S8）`write_review` 写失败 | `src/common/review_annotations.cpp:77-84` | 改用 `common::write_text_file`（或 `flush()` 后显式判错），失败返回错误 | 新增「annotations 写失败 → `review.write_failed` + 退出码 2」用例 | 低 |
| T13（S9）dev-only 缺图仍 pass | `python/aiaomr_assess/cli/cli_measure.py:172-179` | 改为 `status="error"`/`"fail"`，报告缺失文件清单（对齐 assessment.md「不得 skip 当通过」） | 新增缺图单元回归 | 低；会改变现有汇总数字，属预期 |
| T14（S10）损坏数据退出码 | `python/aiaomr_assess/cli/cli_prepare.py:331-379`、`cli.py:495-553`、`cli_units.py:155-158` | 加载 expected/truth 时把 `OSError`/`JSONDecodeError`/`UnicodeDecodeError`/类型异常统一包装为 `_DataError`（退出码 2）；`discover` 的 `UnicodeDecodeError` 包成 `UnitError` | 新增坏 JSON / 坏编码用例断言退出码 2 | 低 |

### 2.3 P1：契约漂移与静默降级

| 任务 | 位置 | 动作 | 验证 |
|---|---|---|---|
| T15（B7）rest 平移漏 accidentals | `src/measure/staff/rest/rests.cpp:174-181,229-231`、`src/measure/internal/row_frame.hpp:163-181` | `shift_symbols_to_crop` 一并平移 `accidentals`（及该路径消费的其它标记） | `staff_local_box` 非零的回归用例（假八分休止被拒 / 真休止不被误拒） |
| T16（B8）目标行回退 | `src/measure/internal/row_frame.hpp:46-75,108-125` | 只要 `rows` 存在 `target=true` 的 staff 行，它不可读就返回 `E_MEASURE_FAILED`；仅当无任何 target 标记时才允许单可读行回退；`validate_target_rows` 比对 `row.staff` 与 `meta.target_staff` | 「声明目标不可读 + 另一条可读」失败用例（`test_multi_staff_target.cpp`） |
| T17（B9）head trace 下标 | `src/measure/staff/head/scan.cpp:423,437-439,526-544` | 不在扫描过程中按可移动下标擦除全局 trace；改为每候选局部保存，最终按接受候选重建 | 迭代式和弦恢复路径的 trace 一致性断言 |
| T18（S11）thin 门 | `src/skeleton/measure_split.cpp:243-257,385-386`、`internal/barline_evidence.hpp:44,50`、`measure_split_internal.hpp:19-26`、`:573-601` | **见 §3.4（已定：删 px 宽度门，改颜色判定）** | V/P 集回归 + 颜色判据 C4 更新 |
| T19（S12）`string_count` 越界 | `src/recognition/config.cpp:137-140` | `load_options` 对 `>12` 返回 `kConfigError`（或明确忽略策略并与 `validate_profile` 统一） | 13 / 负数 / 4..12 的 config 测试 |
| T20（S13）audit 漏 slide_pairs 弧 | `src/measure/audit/audit_masks.cpp:166-289`、`audit_metrics.cpp:60-64` | 对 `slide_pairs` 中带 `arc_points` 的弧补 mask（不足两点回退 `arc_box`）并同步计数 | 不依赖 fixture 的单测：只剩 `slide_pairs.arc`、`connectors` 已空时弧墨迹不再计入 residual |
| T21（S14）TAB 与 audit 灰度口径 | `src/measure/tab/digits/components.cpp:15-23`、`tab_slides.cpp:110-117` | 统一调用 `common::gray_pixels`（或共享一次灰度生成） | 非等值 RGB 回归：TAB 墨图与 audit 墨图一致 |
| T22（S15）connector tie 容差 | `src/measure/staff/marks/connector_scan.cpp:294-311` | 先只保留严格最小代价层，再应用「唯一 tie 优先」 | 「tie 比非 tie 贵但仍在容差内」回归 |
| T23（S16）rest 输出框 | `src/measure/staff/rest/rest_template.cpp:155-171,318-325` | 整字形路径用 `best.x/y/w/h` 作为 `StaffRest.box`，组件 bbox 仅作 evidence | 「合并碎片后 bbox 大于模板」用例 |
| T24（S19）header_cut 覆盖率口径 | `src/skeleton/api/header_cut.cpp:137-152`（调用处 `system_plan.cpp:275-276`、`build.cpp:73`） | 按该系统/该带的实际 x 范围计算 80% 行覆盖率（不再用整页 `page.content`） | 短 last-system 用例 |
| T25（S21）拍号几何门 | `src/skeleton/meta/meta_shared.cpp:561-572` | `header_timesig_readable` 保留 `item.split` 与宽高带检查（或只放宽边沿） | 「调号簇/非 split 字形不被读成拍号」负例 |
| T26（S25）unit id 唯一性 | `tools/assessment/check_units.py:100-133`、`make_expected.py:120-129` | `check_units` 记录首次出现位置并判 invalid；`make_expected` 复用同一唯一性校验 | 重复 id 用例（`P/bass` 与 `P/piano` 同 id） |
| T27（S27）review_inspect truth 映射 | `python/aiaomr_assess/review_inspect.py:76-127`、`cli_measure_review.py:10-16` | 同时尝试仓库根相对与单元目录相对 `truth.path`；把 `bars`/`measures` 归一化为同一索引数组 | alphaTab JSON truth 定位测试 |
| T28（S28）review index 三元键 | `src/cli/pipeline/pipeline.cpp:133`、`src/cli/review/review_index.cpp:137-151` | C++ index 增加 `instrument` 并用 `(class, instrument, id)` 查找/创建；统一根 index 与 group index 的写入/合并 | assessment 重建后 `until=write` 保留 `staff/measure/write` stages |
| T29（S29）staff review 只画目标行 | `src/cli/pipeline/pipeline_measure_stages.cpp:101-103`、`staff_stage.cpp:15-23` | 保留 `StaffReadResult.rows` 并传给 staff 阶段 `write_page_review` | 双谱表 `--until staff --review` 图含非目标行 |
| T30（S30）多 staff 单小节 review 坐标 | `src/cli/review/review_page.cpp:45-83` | 多行分支用 `skeleton::staff_frame_offset(crop)` 平移目标符号（或以目标 `staff_image` 为底图） | 多行 `--measure-index N` 回归 |
| T31（S31）小写 `--class` | `src/cli/core/options.cpp:17-27`、`pipeline.cpp:121`、`pipeline_stages.cpp:151` | 解析成功后归一化为 `"P"/"V"/"S"`（或拒绝小写并同步 help） | 事件枚举 + 流式路径用例 |
| T32（S32）`--measure-index` 静默忽略 | `src/cli/pipeline/pipeline_measure_stages.cpp:98-141`、`options.cpp:92-93` | 移出 final-stage 条件，或在非 staff 阶段报参数错误/明确 warning | `--until measure --review --measure-index N` 用例 |
| T33（S33）`json_value<int>` 越界 | `include/aiaomr/common/api.hpp:130-160`、`row_spec.hpp:219-224,471-477` | 转换前用 `int64_t`/`uint64_t` 按 `numeric_limits` 校验，越界回退或报 `E_CONFIG_ERROR` | INT_MAX+1 / INT_MIN-1 / 大 uint64 边界测试 |
| T34（S34）row_ownership 两行空隙 | `src/purify/crop/row_ownership.cpp:1193-1208,1237-1249` | 改半开边界（上行 `hi = mid`、下行 `lo = mid + 1`），保证每个 y 恰好归一行 | 「兜底块每个像素至少在一行 crop 中出现」回归 |

### 2.4 P2：阈值纪律与覆盖缺口

| 任务 | 位置 | 动作 | 验证 |
|---|---|---|---|
| T35（S17）beam 贴线细 run 门 | `src/measure/staff/beam/scan.cpp:267-281,308-314` | 提升为具名、有单位的 options 阈值并登记 rule_id/推导；明确 0.5–1.0× 厚度带是否应丢弃 | 跨 deg/scale 正反例 |
| T36（S18）`detached_line_min_run` | `src/skeleton/crop.cpp:121-144` | 命名并进 registry（多页/多尺度正负分布或结构 derivation） | 「刚过/低于 50%」边界 + 真实长横线负例 |
| T37（S20）`scan_line_binary` px | `src/common/glyph_match/binary_f1.cpp:242-350` | 见 §3.4 末段：只补注释说明机械性质与尺度依赖 | 现有 glyph/rest 测试保持绿 |
| T38（S23）deg 锁定 API 直接测试 | `src/measure/tests/unit/test_glyph_match.cpp` | 断言 9 个原型在多个 deg 下尺寸符合契约、重复调用稳定、非法 deg 返回空 | 与 T39 同批 |
| T39（B4）契约文字 | `include/aiaomr/common/glyph_templates/clef_acc_templates.hpp:7-8` | 见 §3.2 | — |

### 2.5 原「需讨论」项（已定案）

| 任务 | 位置 | 推荐动作 |
|---|---|---|
| T40（D1）audit 缺 `staff_symbols` | `src/measure/api/cells.cpp:269-274`、`include/aiaomr/measure/api.hpp:822-825` | 缺输入时显式跳过并记 `audit_inputs_missing` warning，不标 `kExecuted` |
| T42（D3）暂定邻头 | `src/measure/staff/head/scan.cpp:488-523` | 仅当暂定候选与已接受 hits 同和弦列（同 stem/相邻音级/框相接）才进入豁免 |
| T43（D4）band 外加线音符 | `src/purify/crop/row_ownership.cpp:613-621` | 改为基于特征的装饰判定（先放行 `ledger_residual`/`pure_ledger`/厚符头证据）；若设计上只处理连通音符，则在契约与测试注释中写明已知限制 |
| T44（D5）TAB 弦数 1..7 | `src/assemble/layout/tracks/validate.cpp:528-540,636-647`、`src/assemble/layout/validate.cpp:41-75` | **已定：按 `string_count` 动态覆盖全部弦**——tie/slide 状态与同拍同弦去重不再硬编码 1..7，与 GP7 投影（按 `tuning.size()`）一致；补 8 弦 TAB 回归（跨弦 tie 成立、同拍同弦重复被检出） |
| T45（D6）负八度 | `include/aiaomr/common/pitch.hpp:96-135`、`src/writers/musicxml.cpp:261-266` | 在 MusicXML/GP7 writer 的格式校验里加八度 0..9 检查并 fail loud（不改 common 的 `midi 0..127` 语义） |
| T46（D7）非目标行 abstain | `src/cli/review/review_page_build.cpp:126-130,368-373` | 为非目标行绘制行级 abstain（带行标签，避免重复整格框） |

---

## 3. 需要决策或需先查证的任务

### 3.1 B3：MusicXML 真正编码 ghost / slide / dead

**现状**：`src/writers/musicxml.cpp:348-389` 写音符时只处理写谱音高与 tie；`src/writers/musicxml_plan.cpp:247-286` 的写前诊断只查 beat kind、时值、`written_pitch`。`ghost`、`slides`、`NoteKind::kDead` 被当普通音写出，无 warning、无 lossy，`--strict` 通过。GP7 侧对同类项有 `ghost_unrepresented`/`slide_unrepresented`/`dead_note_unrepresented`（`src/writers/gp7/gpif.cpp:626-642`）。

**模型事实**（`include/aiaomr/assemble/api.hpp:41-69`）：
- `NoteKind { kNormal, kTie, kDead }`；`bool ghost`；`std::vector<SlideKind> slides`（同侧可多枚）
- `SlideKind { kShiftSlideTo, kLegatoSlideTo, kOutDownwards, kOutUpwards, kIntoFromBelow, kIntoFromAbove }`
- pair slide 由 `src/assemble/layout/rhythm_align.cpp:368-521` 的 `apply_pair_slides` 校验后**只写在起点音**上（目标音不加标记），校验条件：起点唯一、同弦、目标为后续同弦事件、中间不夹休止/空拍/同弦音、目标为 `kNormal`；tie/dead 起点直接丢弃
- 单侧 in/out slide 由 `rhythm_align.cpp:54-57` 直接映射进模型

**编码方案**（MusicXML 4.0）：

| 语义 | 元素 | 位置 |
|---|---|---|
| dead（闷音 X） | `<notehead>x</notehead>` | `<note>` 内，`<dot/>` 之后、`<staff>` 之前（XSD 顺序：voice → type → dot* → accidental? → time-modification? → stem? → notehead? → staff? → beam* → notations*） |
| ghost（括号音） | `<notehead parentheses="yes">normal</notehead>` | 同上 |
| pair slide（shift/legato） | 起点 `<slide type="start" line-type="solid" number="N"/>`，目标 `<slide type="stop" number="N"/>` | `<notations>` 内（notations 内容是 choice 组，顺序自由） |
| 单侧 out | `<slide type="start" line-type="solid" number="N"/>`（无 stop） | 同上 |
| 单侧 in | `<slide type="stop" number="N"/>`（无 start） | 同上 |

**实现要点**：
1. 在 `src/writers/musicxml_plan.cpp` 新增 `build_part_slides(document, tracks)`（与 `build_measure_ties` 同构），返回 `[measure][staff][beat][note]` 的 slide flags + 未配对计数；配对规则与 `apply_pair_slides` 一致：TAB/有弦位时按**同弦下一个音**，中间不夹 rest/empty/同弦音，目标须 `kNormal`；无弦位信息（纯 pitched 轨）按同 staff+voice 的下一个音。
2. `collect_diagnostics` 用同一结构统计未配对 pair → `slide_unmatched` lossy（strict 拒绝）；已编码项**不再产生** lossy。
3. `write_voice` 增加 notehead 与 slide 输出；slide number 按 part 内递增（与 slur number 同样式）。
4. 写盘前 strict 判定保持不变（`musicxml.cpp:449-454`），因此编码后 `--strict --musicxml` 对含 ghost/slide/dead 的文档应通过。

**已定细节**：
- **legato 与 shift 的区别**：MusicXML `<slide>` 没有 legato/shift 之分 → 两者都写 `<slide>`，加 warning `slide_kind_merged`，**不记 lossy**。
- **单侧 in/out 方向**（downwards/upwards、from below/above）：`<slide>` 无方向属性 → 按上表写 start-only / stop-only + warning `slide_direction_unrepresented`，**不记 lossy**。
- **未配对 pair**：记 `slide_unmatched` lossy，strict 拒绝（与 GP7 的 `tie_unmatched` 一致；编码不了的滑音属于真有损）。

**测试**（`src/writers/tests/unit/musicxml_test.cpp`，沿用现有 `has_warning`/`count_of`/`read_text` 风格）：
- dead → 文本含 `<notehead>x</notehead>`，且无 `dead_note_unrepresented`
- ghost → 含 `parentheses="yes"`
- pair slide → start/stop 同 number，且 `result.lossy == false`
- 单侧 out / in → 只有 start / 只有 stop + 对应 warning
- 未配对 pair → `slide_unmatched` lossy，strict 返回错误且不落盘
- 现有 MusicXML 用例全绿（tie/slur/多 voice/backup-forward 不回归）

**文档**：`docs/spec/gp7_format_notes.md` 与 README「已知限制」补一句「MusicXML 覆盖 ghost/slide/dead；GP7 仍记 lossy」。

**风险**：中。写层改动 + 新配对逻辑；纯 pitched 轨的配对规则是新增语义，需要用现有 writers 测试夹具确认没有误配。

### 3.2 B4：保持等比缩放（只改契约）

**查证结论**：
- 等比缩放是**刻意设计**，不是疏漏：`docs/reports/20261225_uniform_template_scaling.md` 记录了根因（自由拉伸把候选 bbox 的形状缺陷拟合进模板，导致 V/hanabi 4 个符尾误检成 8th rest）、全量 P/V review（formal 24/3 与改前一致，gate 13→14，零回退）、health 7/7、未新增阈值。
- `docs/spec/skeleton_spec.md:241` 已写「`width_deg/height_deg × deg` **等比缩放**并缓存」。
- 唯一过期的是**头文件契约**：`include/aiaomr/common/glyph_templates/clef_acc_templates.hpp:7-8` 仍写 `(lround(width_deg*deg), lround(height_deg*deg))`。
- T01 历史报告（`docs/archive/reports/20261223_t01_blsme_assets.md:107-109,282-283`）记录的是旧的逐轴配方，属归档资料，**不改**。

**动作**：
1. 更新 `clef_acc_templates.hpp:7-8` 注释为实际配方：同一 scale 等比缩放，`scale = deg * 0.5 * (width_deg/src.width + height_deg/src.height)`，并指向 `20261225_uniform_template_scaling.md`。
2. 在 `docs/reports/20261225_uniform_template_scaling.md` 补一句「头文件契约已同步为等比配方」。
3. T38（S23）：为 `clef_acc_*_prototypes_for_deg` / `resample_*_uniform` 补直接测试（多 deg 尺寸稳定、非法 deg 返回空）。
4. **不改**任何阈值、**不改** T01 归档、**不改**三个消费者。

**残留说明**：审计原报告称「阈值前提被破坏」——现有证据（全量 review 零回退 + 阈值未变）不支持需要重标；计划里只保留「若后续出现新失败签名，再按阈值纪律重标」。

### 3.3 B10：保留 Unknown→P（只改文字）

**动作**：
1. `src/purify/api.cpp:27-39` 的 `to_purify_class` 加注释：说明这是**刻意的公共 API 兜底**（未分类 profile 按 P 处理），CLI 侧仍由 `--class`/recognition 守卫。
2. `docs/spec/recognition_spec.md:61`（「Unknown 只表示判不出；不能当 P 用」）改为分层表述：识别层不把 Unknown 当 P；**purify 公共 API 对 Unknown 按 P 兜底**，直接调用方需自行保证已分类。
3. 不改行为、不加测试（避免把可能 revisited 的兜底固化成契约测试）。

**关于 `outline.md`**：`docs/architecture/outline.md:80` 的表述已是 CLI 层（「低置信/未知返回 `Unknown`，由 CLI 要求 `--class`，不静默猜」），与 purify 公共 API 兜底不冲突，**默认无需修改**；若实施时发现需要补充说明，已获授权可改。审计报告把该表述记为 `outline.md:61`，实际位置是 `docs/spec/recognition_spec.md:61`。

### 3.4 S11：UI 竖线改颜色判定，删除 px 宽度门（已定方向）

**你的判断成立，而且项目里已经有颜色判据**：
- `src/skeleton/api/ui_barline.cpp:22-28` 已用色度/亮度区分 UI 竖线与字形墨：`kUiBarlineChromaMin=60`（饱和彩色只认 UI 竖线）、`kUiBarlineLuminanceMax=170`、`kUiBarlineGlyphChromaMax=40`、`kUiBarlineGlyphLuminanceMax=110`；`sanitize_ui_barline_boxes` 要求「窄格 + 边界是彩色 UI 竖线 + 格内无字形墨」三条同时成立才并入相邻真小节，并优先采用 purify 的 UI mask（`kUiMaskPageCoverageMin` 等）。
- `src/purify/mask/ui.cpp:21` 用 `kColoredSpread=30`（RGB 通道均值差）识别彩色 UI 条；`src/purify/video/frame_cleanup.cpp:101-147` 的 chroma 门是**相对噪声底**的（`min_chroma = max(kMinChroma, (9*floor+1)/2)`）。
- 这四个 UI 颜色常量已在 C4 登记（`tools/calibration_registry.py:306,349-352`，unit `chroma8`/`luma8`）。
- 因此 `measure_split.cpp` 的 px 宽度门是**解决同一问题的第二套几何机制**，而且是唯一用绝对 px 做接受/拒绝的一处。

**要删的东西**（都在 skeleton split 侧）：

| 位置 | 内容 |
|---|---|
| `src/skeleton/measure_split.cpp:243-257` | `thin_filter_min_width = 3` + `has_wide_run` 丢窄 run + `thin_right_candidates` 补偿 |
| `src/skeleton/measure_split.cpp:385-386` | TAB 带 `scan_bar_runs(..., 2)` 的 2px 细线门 |
| `src/skeleton/internal/barline_evidence.hpp:44,50` | `BarScanSpec.thin_filter_min_width` 字段与 `scan_bar_runs` 内的细线过滤（marks 本来传 0，字段可一并删） |
| `src/skeleton/measure_split_internal.hpp:19-26` | `thin_right_candidates` 参数与注释 |
| `src/skeleton/measure_split.cpp:573-601` | `staff_thin_right_candidates` 汇入右缘候选 |
| `src/skeleton/tests/unit/measure_split_thin_right_edge_test.cpp` | 只为该补偿存在的测试 |

**删掉后的行为**：
- 2px 真小节线不再被丢 → 右缘补线不再需要 `thin_right_candidates`，`split_extend_runs_to_right_edge` 只用普通 run。
- 彩色 UI 竖线仍会成为候选小节线，但 `sanitize_ui_barline_boxes`（颜色 + purify UI mask）会把由此切出的窄伪格并回相邻真小节——这正是它已有的职责（`ui_barline.cpp:18-21` 记录了 da_shi cell181/150/154 这类案例）。
- spec 的「单 staff 3 / 多 staff 2」分歧随之消失。

**必须补的颜色侧工作**：
1. 颜色判据要从**绝对** chroma8/luma8 改成**相对噪声底**（对齐 `frame_cleanup.cpp` 的做法），否则把颜色当成唯一判据会放大绝对阈值的尺度风险；改完按 `threshold_policy.md` 更新 C4（`--build` → `--strict-evidence`），新/改规则需 measured 或 derivation。
2. 灰度 UI 线（低色差的进度条/高亮框）现在没有 px 门兜底：需要确认 V 语料里的 UI 线是否都是彩色的；若存在灰色 UI 线，颜色判据必须补一个**相对对比/暗度**分量（仍不用 px 宽度），并给 measured 正负分布。
3. V 集回归：`da_shi_sui_xiong_kou` 等 UI 线案例 + 全量 `--until measure --formal`，确认没有新增伪小节。

**风险**：中高。删门后候选小节线变多，依赖 `sanitize_ui_barline_boxes` 兜底；必须先跑 V 集与 P 集回归再合入。

**实测回执（2026-12-26，`build/tmp/measure_color/report.md`，子代理只测量）——原方向被数据否定，待决策**：
- V 6 单元 67 帧细 UI 线**不是全彩**：da_shi 播放头是饱和蓝（chroma 107–196），其余 5 单元是低对比青灰（chroma 11–62）；另有灰度 UI 竖线：stay/yuai 纯黑 letterbox（已裁）与 **da_shi p9 1px 灰残边**（x=1701，RGB 185/185/185、chroma≈0、TAB 覆盖率 0.98）。
- purify 的 `wipe_tint_overlays` 先跑：V 净化图最大 chroma 仅 59（< `strong_chroma=60`）、`page.mask` 全 0 → `sanitize_ui_barline_boxes` 的**颜色分支在 V 上是死代码**（0 正、0 合并、0 warning）；当前 V 的兜底来自 purify wipe，不是颜色回退。
- **删 TAB 2px 门会真实回归**：唯一被它丢的 V run 就是 da_shi p9 的 1px 灰残边；删门后它单独成簇，把 measure 84 切成 25.5deg / 38.9deg 两个宽带 → **da_shi 160→161 小节**，两框都 >3deg 所以 sanitize 根本不看、也无 warning。颜色/对比度分不出它：灰度 luma 185 落在墨 p90–p99（172–186）、对比 0.275 落在墨 p90–p99。
- P 侧：3 单元 430 条 staff run 里 `width<3` 的 80 条**全在小节框内部（符干）**，0 条是真小节线（真线 3–5px = 0.125–0.2deg）。
- 备选（实测支持）：**deg 相对宽度守卫** `kThinRunMinWidthDeg ≈ 0.095–0.10deg` 替换 2px/3px 门——V 1px 残边 0.049–0.0625deg、2px 真线最小 0.105deg、P 真小节线 0.125–0.2deg → 0.10 能丢残边、保全部 2px 真线；不新增 px。颜色判据可另按相对噪声底相对化（`min=max(8,(9f+1)/2)`、`strong=max(60,2min)`，干净页等价旧 60/170；删 4 条 px legacy 58→54），但它在 V 上仍是 0 正，解决不了灰残边。
- **决策点**：① 接受「deg 相对宽度守卫替换 px 门」（偏离 §3.4 的 color-only，但满足 policy 且修掉唯一回归）② 保留 px 门不动、记录限制 ③ 仍按原方向 color-only（已知会 da_shi +1 小节，不推荐）。待用户拍板。
- **原型实测（2026-12-26，未提交；临时改 `measure_split.cpp` 的 `thin_filter_min_width` 两处字面量后跑全量）**：
  - 变体 ①「staff 3px / TAB 2px 都换成 `round(0.10deg × deg)`」：V 6 单元逐项不变（da_shi 160 等）；**P 24 单元有 7 个大面积回归**（black_shout、doukoukai、eternal_flame、moujiki_natsu（pending→fail）、parade_yorushika、seiza_ni_naretara、tenkyuu）：它们在 deg 29–30.5 下 TAB 2px 真小节线 = 0.066–0.069deg < 0.10 → 被 3px 门丢掉 → 小节切分错乱（moujiki 156→144 小节；tab_note_f1 大面积跌、fabrication 飙升）。**0.10deg 守卫对 TAB 带不可行**。
  - 变体 B「只把 staff 3px 门换成 0.10deg，TAB 2px 保留」：P 24 单元与基线**逐字段一致**（0 changed units）；V 不变。patch 留 `build/tmp/t18_proto_variantB.patch`（未提交）。
  - 要同时丢掉 V 1px 残边（≤0.0625deg）并保住 deg30 的 2px 真线（≥0.0667deg），deg 阈值窗口只有 (0.0625, 0.0667] 的 0.004deg，过于脆弱、不建议。
  - 至此可选：**B（部分去 px：staff 门改 deg，TAB 2px 保留）** 或 **② 保持现状**；color-only 与 0.10deg 全量守卫均被数据否定。等用户拍板。
- **「颜色提前」实测（2026-12-26，已提交 `4e9626ed`）**：用户提议「把颜色提前」→ 在 purify `wipe_tint_overlays` 的非噪声路径先认强彩暗像素（UI 核心），再把与其 8 邻接的 tint 像素（chroma≥min_chroma，含浅色抗锯齿边：da_shi p9 原帧 x=1713 RGB 153,162,185、chroma 32、minc 153）一并抹白（旧规则把它去色成 (185,185,185) 灰竖线）。净化页 da_shi p9 x=1701 变 255；V 6 单元 measures/status 与基线一致（160/69/120/121/131/83）。
  - 在此之后**删 TAB 2px 门**：V 6 单元仍与基线一致（V 唯一 1px run 已消失）；**但 P 回归**（staff 门保留也如此）：doukoukai（tab_note_f1 0.545→0.234、fabrication 395→669）、seiza_ni_naretara（54 处差异）、plan_b（slide 72→71）、12 单元 hash 变化。
  - **删 staff 3px 门**（连同 TAB 门）：gallery_without_tab pass→fail（heads missing=3）；恢复 staff 门后该单元恢复 → staff 门仍被需要。
  - 结论：**两道 px 门在 P 上仍必需**；颜色提前只能消掉 V 的灰残边，不能替代宽度门。T18 收尾 = purify 颜色提前落地 + px 门保留（有 P 回归证据、原方向「删 px 宽度门」被实测否定）。
- **统一 2px 门 + 附着判据（用户决定，2026-12-26，`45732531`）**：把 staff 3px 门也改为 2px（两道门统一，只丢 1px 线）→ V 不变；P 只剩 gallery_without_tab pass→fail（2px 符干 x=1487–1488 成候选，而 `single_staff_run_has_attachment` 没拦住）。原因：附着判据跳过谱线 ±0.25deg（±8px@30.5）的行，而该二分音符符头最宽的「弧臂」行 y=774–777（臂 19–24px > arm_limit 18px）距谱线 771 只有 3–6px、全被跳过；窗外行臂长 ≤12px。实测谱线光栅行 2–3px 厚（771/772、711/712、678/680/681、802/803）→ `line_pad` 改 `max(2, round(0.08deg))`（±2px）→ 符头弧臂行被看见、2px 符干以「有附着」被拒 → gallery_without_tab 恢复 pass。2px 门下 `thin_right_candidates`（≥2px 被 3px 门删才需要）成死代码，随 `measure_split_thin_right_edge_test.cpp` 一并删。**结果：V 6 单元与 P 24 单元均与基线逐字段一致（0 changed units）**；skeleton 6160/71；门禁全绿。
- **最终形态（2026-12-26，`b8bec302`）：删 2px 门 + 3×3 闭运算 + 附着判据不短路**——在「closing + 不短路」已验证（P 11 变、gallery 回基线、doukoukai 9→2）的基础上，把两道 2px thin 门连同 `BarScanSpec.thin_filter_min_width`/`has_wide_run` 一并删掉（实测：删门后与保留 2px 门的 P/V 报告**逐字段一致，0 diff** → 门已成死条件）。3×3 闭运算（`find_measure_boxes` 入口、系统带 ROI、二值，只把闭合新填像素置 0）并掉重影缝；`single_staff_run_has_attachment` 不再被宽度豁免短路（`width_bypass` 参数删）。全量：P 24 → 11 单元变（doukoukai 9→2 failures、135→136 小节；seiza slide 16→17；plan_b slide 72→71；8 个 hash/audit warnings；gallery_without_tab 及 12 同基线）；V 6 → stay_with_me 121→120，其余一致；无状态回归。新回归用例（`measure_split_staff_bands_test.cpp` [t18]）：3px+1px 缝+1px 闭后 500..504（divider 502）、5px 宽度带内带 45px 臂的 run 被拒；skeleton 6172/72。另：+3 个 clarinet dev-only 单元（`64262900`：swan_lake_waltz / rosen_aus_dem_sueden / schubert_symphony_no3，P 24→27、dev-only 11→14）。**

**S20（`scan_line_binary`）保持原判**：那里的 px 是模板对齐搜索窗与 NMS 去重（绑在 1px Chebyshev 容差上，`glyph_match.hpp:112-132`），不是「UI vs 墨」的判别，颜色不适用。结论仍是机械量；由于新增 px 豁免会被 `--strict-evidence` 判违规（`check_calibration_registry.py:350-356`），本轮只补注释说明其机械性质与尺度依赖，不改名、不登记。

### 3.5 S26：删除 expected/manifest.json（已定）

**范围（已核实）**：
- 17 个 `assessment/**/expected/manifest.json`。
- 写方：`tools/assessment/make_expected.py:151-162` 的 `_write_manifest` 与唯一调用点 `:189`；模块 docstring `:14` 提到「更新 expected/manifest.json 的 sha256」。
- 读方：**无**。`python/aiaomr_assess/tests/test_expected_tracks.py:70` 读的是**单元** manifest；`make_expected --check` 只做 expected↔truth 内容对账；`check_units.py` 不读 `expected/`。（`docs/reports/20261225_test_deletion_review_evidence/python.md:29` 记录的 sha256 对账断言已不在当前测试里。）

**动作**：
1. 删除 17 个 `expected/manifest.json`。
2. 删除 `_write_manifest` 与 `:189` 调用点，更新 `make_expected.py:14` docstring。
3. 文档同步：`docs/architecture/assessment.md:61`（「`expected/` 若存在，文件齐全且 sha256 记入 `expected/manifest.json`」）与 `:172`（重冻流程里的 manifest sha256 步骤）改为不再要求 manifest。
4. **不动** `expected/measure.json` 里的 `expected_version` 字段（`measure_truth_build.py:132` 硬编码 1）与 `schemas/assessment/manifest.schema.json:192-195` 的单元 manifest `expected_version` 属性——它们是另一份元数据，删除会改写 16 个已冻结 expected 载荷。
5. `docs/archive/**` 里提到 manifest sha256 的历史报告不改。

**验证**：`pytest python/aiaomr_assess/tests -q` 全绿；`check_units --strict` 仍 ready=19 / dev-only=8；`make_expected.py --check` 仍 skeleton=16/measure=16/failed=0；`git status` 确认只删了 17 个 manifest + `make_expected.py` + `assessment.md`。

**残留（需你知晓）**：`docs/architecture/assessment.md:54` 仍写「`expected_version` 每次重冻 expected 递增」，而实现硬编码 1 且无消费方——本轮不改行为，建议后续单独处理（要么删字段，要么接上递增）。

### 3.6 D8：instrument 允许 unknown 与 clarinet

**现状**：
- schema（`schemas/assessment/manifest.schema.json:36-44`）枚举 `bass/guitar/piano/unknown`，**缺 clarinet**。
- 代码（`python/aiaomr_assess/cli/cli_units.py:25`、`tools/assessment/check_units.py:14`）`INSTRUMENTS = ("bass", "piano", "guitar", "clarinet")`，**缺 unknown**；未知 instrument 目录/声明 → 运行器退出码 2、`check_units` 判 invalid。

**动作（只改这两处，其他不动）**：
1. schema `instrument.enum` 增加 `"clarinet"`（保留 `unknown`）。
2. `cli_units.py:25` 与 `check_units.py:14` 的 `INSTRUMENTS` 增加 `"unknown"`。
3. **不改** `rows.maxItems`（保持 16，不动 `check_units` 的 ≤8）、不改 `docs/architecture/assessment.md`、不改 schema 的 description 文字。

**验证**：`check_units --strict` 仍 ready=19 / dev-only=8；新增用例：`instrument="unknown"` 与 `instrument="clarinet"` 的清单均通过 schema 与 `check_units`；未知 instrument（如 `drums`）仍被拒。

---

## 4. 批次与提交顺序

| 批次 | 内容 | 理由 |
|---|---|---|
| 0 | 等并行 WIP 落地；重跑基线（C++ 8 套件、pytest、health 7/7、`git diff --check`）并保存输出 | 避免与 WIP 互相覆盖 |
| 1 | T1、T2、T3（受控边界） | 数据丢失/越界优先；改动面小、回归易写 |
| 2 | T4、T7、T8、T5、T6、T9、T10、T11、T12、T13、T14（静默有损与错误分类） | 直接影响 `--strict` 可信度 |
| 3 | B3（§3.1，含 D-a/D-b/D-c 决策）+ T7 关联的 MusicXML 写层改动 | 同一写层，合并成一次 MusicXML 提交更清晰 |
| 4 | T15–T27（契约漂移与静默降级） | 逐项独立提交 |
| 5 | T28–T34（审核产物一致性） | 依赖 instrument 迁移与多 staff 现状 |
| 6 | T35、T36、T38、T39 + §3.4（删 px 宽度门、颜色判据相对化）+ T37（S20 只补注释） | 阈值类改动需要证据；删门需要 V/P 回归 |
| 7 | T40–T46（需讨论项取推荐方案） | 逐项独立提交 |
| 8 | §3.3（B10 文字）、§3.6（D8） | 纯文档/白名单，可随时插入 |

**提交纪律**：每个任务一个提交；不夹带无关清理；涉及阈值/px 的提交必须在报告里列 rule_id、值、单位、推导、C4 状态与验证覆盖。

---

## 5. 每批验证

```powershell
# 构建与相关测试（不并发构建；增删测试后必须重配）
cmake --preset dev-ninja
cmake --build --preset dev-cli -j 20
cmake --build --preset dev-measure-tests -j 20
$env:AIAOMR_STAFF_FIXTURE_DIR = "$PWD\build\tmp\staff_fixtures"
ctest --test-dir build/ninja -R "aiaomr_(writers|cli|measure|skeleton|assemble|purify|common|recognition)_tests" --output-on-failure

# Python
$env:PYTHONPATH = "python"
.\.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q

# 门禁
ctest --test-dir build/ninja -L health --output-on-failure
.\.venv\Scripts\python.exe tools\assessment\check_units.py --strict
git diff --check
```

- 涉及写出层（B3、T4、T7、T8）时额外做 `.gp`/`.musicxml` 读回（alphaTab 1.9.0 dev oracle），确认新元素不影响读回。
- 涉及 purify/skeleton/measure 判定（T10、T11、T15–T25、T34）时按需跑 `--until measure --formal` 的 P 集回归，结果只写 `build/tmp/`。
- 涉及阈值（T35、T36）时按 `threshold_policy.md` 走 C4：`calibration_registry.py --build` → `check_calibration_registry.py --strict-evidence` → `calibration_evidence.py --freeze`（只允许下调预算）。
- 涉及 §3.4（删 px 宽度门）时必须跑 V 集 UI 线案例（`da_shi_sui_xiong_kou` 等）与全量 `--until measure --formal`，并复核 `sanitize_ui_barline_boxes` 的合并行为；颜色阈值相对化后重跑 C4 三步。
- 涉及 §3.5（删 expected manifest）时确认 `pytest`、`check_units --strict`、`make_expected.py --check` 三项均不受影响。

---

## 6. 边界与不做

- **不做**：S22（拍号像素兜底删除）；不改 `docs/archive/`、`docs/architecture/outline.md`、truth 与原图；不重建 `tools/tests`、`tools/assessment/protocols/tests`；不为「更安全」加第二套 fallback。
- **保留**：`expected/measure.json` 的 `expected_version` 字段与单元 manifest schema 的同名属性（§3.5 第 4 点）；S20 的 px 字面量只补注释、不改名不登记（新增 px 豁免会被 `--strict-evidence` 判违规）。
- **未复核项**：B7、B8、B9 与 S1–S34 中未在审计报告标注「已复核」者，实施前先读码确认行号与事实。
- **本计划未验证**：所有动作均基于静态代码与文档；未构建、未运行测试。实施前先跑批次 0 基线。
