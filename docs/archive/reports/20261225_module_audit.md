# 2026-12-25 模块审计报告（当前工作树）

- 日期：2026-12-25（Asia/Shanghai）
- 基线：HEAD `035dd893` + 当前未提交工作树（含大量并行 WIP）
- 性质：**只读审计**。未修改任何源码、测试、配置、truth 或归档；未构建、未运行 C++/pytest、未联网、未使用真实密钥
- 覆盖：`common`、`recognition`+`purify`、`skeleton`、`measure`（staff 与非 staff 两路）、`assemble`+`writers`、`cli`、`python/aiaomr_assess`+`tools`
- 执行方式：8 个独立只读子代理（模型 `ppio/deepseek/deepseek-v4.1-flash-1214`）分模块静态审计，lead 逐条复核高严重度结论
- 结论口径：**只报告有明确代码证据的问题**；每条标注「已复核」（lead 亲自读码或在本机探测）或「待复核」（仅子代理静态证据）

---

## 0. 一页结论

本轮共得到 **52 条**发现：阻断 **10**、建议 **34**、需讨论 **8**。它们集中在五个主题：

| 主题 | 表现 | 代表条目 |
|---|---|---|
| 有损/失败被静默吞掉 | 该报 lossy 或失败的路径只写 warning 或直接跳过，`--strict` 仍通过 | B2、B3、B6、S3、S4 |
| 契约与实现漂移 | 代码行为与 spec/头文件契约不一致，且无 measured 证据 | B4、B7、B10、S11、S12 |
| 受控边界被绕过 | review 清理、Windows 路径折叠、归档目录写入、清单路径逃逸 | B1、B5、S24 |
| 阈值/校准纪律 | 新增内联比例门未登记 C4，px 门未命名未登记 | S17、S18、S20、S21 |
| 审核产物不一致 | 坐标帧、index 键、阶段覆盖在多 staff / instrument 迁移后失配 | S28、S29、S30 |

**最需要先处理的三条**：

1. **B1**：`--review --song ...` 在 Windows 上会把清理目标折叠成整个 review 组目录（已在本机探测确认路径解析行为）。
2. **B2**：GP7 默认写出整条目标轨，但只对目标 staff 做诊断，第二 staff 的空拍/占位不进 lossy，`--strict` 放行。
3. **B5**：评估协议脚本默认把结果写进 `docs/archive`，按默认参数运行即覆盖历史证据。

**健康门实测（本次亲自运行，7/7 通过）**：
`check_layers`、`check_format`、`check_config_defaults`、`check_spec_counts`、`tools/assessment/check_units.py --strict`（ready=19 / dev-only=8）、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`（violations=0）。
即：本报告发现的问题**不会被现有健康门拦住**，它们属于门禁覆盖不到的行为面。

---

## 1. 范围、方法与验证状态

### 1.1 分工

| 子代理 | 范围 | 发现数 |
|---|---|---|
| common | `include/aiaomr/common`、`src/common`、glyph_match WIP | 6 |
| recognition + purify | 两层全部；重点 `purify/crop/row_ownership` WIP | 6 |
| skeleton | 全部；重点 `header_cut`/`measure_cell`/`crop`/`measure_split`/`meta` | 6 |
| measure（staff） | `staff/{beam,head,marks,rest,symbols}` 与 internal 头 | 7 |
| measure（核心） | `api`/`tab`/`audit`/`evidence`/`internal` | 5 |
| assemble + writers | canonical 模型、校验、GP7、MusicXML、JSON 往返 | 8 |
| cli | `core`/`pipeline`/`review`、事件与审核发布链 | 7 |
| 评估工具 | `python/aiaomr_assess`、`tools/assessment`、`tools` 检查器、schema | 8 |

（合计 53 条原始条目；剔除 1 条经复核不成立的判断后为 52 条，见 B1 补充说明。）

### 1.2 lead 复核范围

已亲自读码/探测复核的 9 条：B1、B2、B3（诊断侧）、B4、B5、B6、B7、B10、S1。
其余条目保留子代理给出的文件行号与事实描述，**未做二次验证**，标注为「待复核」。

### 1.3 未做

- 未构建、未运行 C++ 测试或 pytest，因此所有结论均为静态代码 + 文档证据，未做动态复现。
- 未在 Guitar Pro 本体、alphaTab、MuseScore 中做读回验证。
- 未复算 C4 registry 计数与证据预算（沿用 `check_calibration_registry --strict-evidence` 的 PASS 结果）。
- V 类语料与未提交改动未逐文件核验。

---

## 2. 阻断项（10）

### B1｜`--review --song ...` 在 Windows 上把清理目标折叠成整个 review 组

- **位置**：`src/cli/core/paths.cpp:134-147`（`ascii_song_name`）、`src/cli/core/options.hpp:181-191`（`is_safe_path_segment`）、`:243-281`（`is_safe_review_unit_path`）、`:283-300`（`clean_review_unit`）、`src/cli/pipeline/pipeline.cpp:99-113`
- **状态**：已复核（含本机路径探测）
- **事实**：`ascii_song_name` 只替换 `/ \ :`、空格与非 ASCII，保留 `.`；`is_safe_path_segment` 只拒绝 `.`、`..`、控制字符与分隔符。因此 `--song ...` 通过全部校验。Windows 会剥离路径分量的尾随点：本机 `Get-Item 'E:\Workspace\AIAOMR\...'` 返回 `E:\Workspace\AIAOMR\`。
- **影响**：`remove_all(<review_root>/<group>/...)` 实际作用于 `<review_root>/<group>`，**删除整个组的审核产物**。词法校验把它当作严格子路径，受控根检查也通过。语料（`assessment/P`）不受影响，因为 `--review-root` 必须位于 `assessment/review` 或 `build/tmp` 下。
- **修正建议**：`song` 用严格 ASCII allowlist（拒绝尾随点、Windows 保留设备名、`* ? < > | "`）；清理前再断言 `normalize_path(target).parent_path() == normalize_path(root)/group` 且叶名与原 `song` 相同；补 `--song ...` / `--song ....` 回归。
- **补充**：`*`、`?` 对 `std::filesystem::remove_all` 不构成通配风险（文件系统 API 不做 glob），子代理此处判断有误，已剔除。

### B2｜GP7 默认写出整条目标轨，却只统计目标 staff 的损失

- **位置**：`src/assemble/layout/tracks/validate.cpp:837-847`、`src/writers/track_select.cpp:36-46`、`src/writers/gp7/write.cpp:100-173`
- **状态**：已复核（`validate.cpp` 与 `track_select.cpp` 读码确认；`gpif.cpp` 投影范围待复核）
- **事实**：未显式给 `--write-tracks` 时，校验只对 `target_staff` 开 `diagnostics`；而 `track_select` 默认选中的是**整条目标轨**，GP7 投影会写出该轨全部 staff。`write_gp7` 直接使用这份 validation 的 lossy 与 `incomplete_beats`。
- **影响**：双谱表目标轨（钢琴/keys）的第二 staff 若含空小节、`kEmpty` 或时值缺口，会写出空谱表/占位拍，却不进 `lossy_reasons`、不计入 `incomplete_beats`，`--strict` 也通过。
- **修正建议**：让默认校验范围与默认投影范围一致（覆盖目标轨全部 staff）；补「双 staff 目标轨 + 第二 staff 含 `kEmpty`」的默认 GP7 写出回归。

### B3｜MusicXML 静默丢弃 ghost/slide/dead，`--strict` 不拦

- **位置**：`src/writers/musicxml_plan.cpp:247-286`、`src/writers/musicxml.cpp:301-389`；对照 `src/writers/gp7/gpif.cpp:437-445,626-641`
- **状态**：诊断侧已复核（plan 中确实没有 ghost/slide/dead 检查）；写出侧待复核
- **事实**：MusicXML 写前诊断只检查 beat kind、时值与 `written_pitch`；写音符时只处理写谱音高与 tie。`ghost`、`slides`、`NoteKind::kDead` 被当作普通音写出，无 warning、无 lossy。GP7 对同类项有明确 lossy。
- **影响**：MusicXML 输出改变奏法语义，`strict=true` 仍成功，违背「有损即拒绝」契约。
- **修正建议**：按 GP7 的 `ghost_unrepresented`/`slide_unrepresented`/`dead_note_unrepresented` 计入 lossy（或真正编码），并补 strict 回归。

### B4｜glyph_match 的 deg 缩放与头文件契约不一致

- **位置**：`src/common/glyph_match/binary_f1.cpp:389-392`、`soft_zncc.cpp:169-171`；契约见 `include/aiaomr/common/glyph_templates/clef_acc_templates.hpp:7-8`
- **状态**：已复核
- **事实**：头文件约定渲染尺寸为 `(lround(width_deg*deg), lround(height_deg*deg))`；实现改为两轴等比缩放，比例取 `deg*0.5*(width_deg/src.width + height_deg/src.height)`。源高度同为 112px 而 `height_deg` 各异，平均后两轴都偏离配方（deg=30 时 `treble_clef_0` 实际 81×212，配方 80×216；`bass_clef_0` 实际 86×101，配方 83×104）。
- **影响**：三个 WIP 消费者（`accidental_scan`、`key_match`、`meta_shared`）已改用该 deg 锁定评分，评分几何与 T01 参考配方、既有阈值（clef 0.65/0.45、key 0.80/0.03、accidental verify 0.85）的前提不再一致；偏差可达 3px，超过内核 1px 容差。
- **修正建议**：按契约分别生成两轴尺寸；若确定改为锁定长宽比的等比缩放，必须先更新契约并重跑 T01 分布、重标阈值，不能沿用旧证据合入。

### B5｜评估协议脚本默认把结果写回 `docs/archive`

- **位置**：`tools/assessment/protocols/common.py:68`（`RESULTS_DIR`）、`baseline.py:221,232`（`--result` 默认值 + `write_json`）；同模式见 `perturb.py`、`sensitivity.py`、`loo.py`、`ablation.py`、`report.py`
- **状态**：已复核
- **事实**：`RESULTS_DIR` 指向 `docs/archive/review/20261214_audit_evidence/calibration`，且是 `--result` 的默认值；`tools/assessment/protocols/README.md` 的固定命令同样指向归档。
- **影响**：按默认参数或文档命令运行会覆盖 `baseline.json`、`perturbation.json`、`pilot_summary.md` 等历史证据，违反「生成物只写 `build/tmp/` 或 `assessment/review/`，不改 `archive/`」。
- **修正建议**：拆分只读归档输入（`ARCHIVE_DIR`）与可写结果默认路径（`build/tmp/...`）；显式拒绝 `--result`/`--out` 落在 `docs/archive` 之下。

### B6｜`measure` 阶段把「已声明弦数但 TAB 线为空」降级为「无 TAB 行」

- **位置**：`src/measure/api/cells.cpp:217-221`；对照 `src/measure/api/read_measure.cpp:58-70`、`docs/spec/measure_spec.md:132-133`
- **状态**：已复核
- **事实**：`string_count <= 0 || crop.tab_lines.empty()` 同时走无 TAB 分支，只写 `tab_row_missing` warning，不调用 `read_measure`、不记 `failures`、不置 `read_attempted`。而 spec 明确「0/1 条 TAB 线属 Error `missing_tab_lines`」，独立 reader 也确实报错。
- **影响**：上游 TAB 行/线位失效被伪装成正常无 TAB 格，失败汇总与 `read_attempted` 消失，随后仍会继续跑 rests/audit，可能把整格读空当作成功。
- **为什么需要决策**：混合页（部分系统有 TAB、部分为纯 staff）确实需要「跳过」这条路径；当前条件没有区分「设计上无 TAB 行」与「应有 TAB 但线位缺失」。
- **修正建议**：无 TAB 分支改为依据真实的无 TAB 行条件（检查 `rows` 中是否存在 TAB 行）；已声明 TAB 而 `tab_lines` 为空时进入 `read_measure` 报 `missing_tab_lines`。补 `strings>0 / tab_lines=[]` 的阶段级回归。

### B7｜单行 staff 平移路径没有平移临时记号

- **位置**：`src/measure/staff/rest/rests.cpp:174-181,229-231`、`src/measure/internal/row_frame.hpp:163-181`、`src/measure/staff/rest/rest_template.cpp:335-337`
- **状态**：待复核
- **事实**：`read_rests` 在 `staff_local_box` 非零时用 `shift_symbols_to_crop` 换帧，但该函数只平移 `noteheads/stems/beams`，不平移 `accidentals`；新增的「休止符/临时记号重叠」门拿 crop 帧的 rest 框去比仍属 staff 帧的 accidentals。
- **影响**：在带偏移的既有路径上，与已接受降号重叠的假八分休止符不会被拒；反之真休止符可能被误拒。新门在该分支实际无效。
- **修正建议**：`shift_symbols_to_crop` 一并平移 `accidentals`（及后续被该路径消费的标记）；补 `staff_local_box` 非零的回归用例。

### B8｜目标行不可读时，目标选择退而挑另一条非目标 staff 行

- **位置**：`src/measure/internal/row_frame.hpp:46-75,108-125`
- **状态**：待复核
- **事实**：`target_staff_row_index` 只统计可读行；若带 `row.target=true` 的行因缺线/缺图被过滤，而恰好有一条非目标 staff 行可读，则命中 `staff_count==1,target_count==0` 的 `sole` 回退，把另一条轨的行当目标。`validate_target_rows` 只比较 `row.track`，不核对 `meta.target_staff`。
- **影响**：目标链返回另一条 staff 行的符号/休止；钢琴同轨双谱表在 `target_staff` 指错时仍可通过。属于静默读错轨而非弃权。
- **修正建议**：只要 `rows` 中存在 `target=true` 的 staff 行，它不可读就返回 `E_MEASURE_FAILED`；仅当所有行都无 target 标记时才允许单可读行回退；`validate_target_rows` 比对 `row.staff` 与 `meta.target_staff`。

### B9｜head 重核用旧 trace 下标删除，第二轮会删错或留下矛盾记录

- **位置**：`src/measure/staff/head/scan.cpp:423,437-439,526-544`
- **状态**：待复核
- **事实**：首轮为每个失败候选保存 `trace_begin/trace_count`；若第一轮重核接受了位于两个失败候选之间的候选，其旧 trace 从全局向量删除，后续候选下标整体前移，但 `failed_solids` 中的 `trace_begin` 未重算。第二轮按旧下标擦除，可能不擦除（留下 `accepted=false` 与新 accepted 记录并存）或擦掉属于下一个候选的 trace。
- **影响**：迭代式和弦恢复路径产生自相矛盾的 decision trace，C6/检查命中统计与人工复核证据不可信。
- **修正建议**：不在扫描过程中按可移动下标擦除全局 trace；改为每个候选局部保存，最终按接受的候选重建全局 trace。

### B10｜`purify` 把 `Unknown` 类别静默当 P 处理

- **位置**：`src/purify/api.cpp:27-39`（`to_purify_class`），调用点 `:102/:158/:197`
- **状态**：已复核
- **事实**：`InputClass::kUnknown` 直接返回 `PurifyClass::kP`，而 `recognition::ImageProfile` 的默认 `cls` 就是 `kUnknown`；`docs/architecture/outline.md` 明确 Unknown 不能当 P 用。
- **影响**：绕过 CLI 直接调用公共 purify API 时，未分类的 profile 会被无声地按纯净扫描页处理，走 P 的尺度归一化、去噪与页面流程，无错误、无弃权。
- **修正建议**：`purify`/`purify_owned`/`purify_append` 对 Unknown 返回显式错误；补默认 `ImageProfile` 的 API 测试。

---

## 3. 建议项（34）

### 3.1 有损/失败被静默吞掉

| # | 位置 | 事实与影响 | 建议 |
|---|---|---|---|
| S1 | `src/purify/p_flow.cpp:339-374` | P 批量流程中一帧非法即 `return appended.error()`，此前已 append 的页随局部 `set` 一起丢弃；V/S 路径已按 `frame_invalid` + `dropped_frames` 跳过，三者行为不一致（已复核） | P 批量入口先校验，非法帧记 warning 并 continue，仅 `pages.empty()` 时报错；补「合法-非法-合法」回归 |
| S2 | `src/purify/p_flow.cpp:339-374` | P 路径完全不消费 `max_pages`（默认 64），输出页数无上限也无告警；只有 V/S 收口使用 `effective_max_pages` | 统一执行 `effective_max_pages`，到上限停止产出并记一次 `max_pages_exceeded` |
| S3 | `src/assemble/layout/rhythm.cpp:273-282`、`rhythm_align.cpp:305-365` | 跨格只回写 `voice_previous[0]`，第二声部跨小节 tie 的前驱在下一格再次为空，合法延续音被降为普通音并报 `tie_dropped`；验证器本身为第二声部保留了 state | 跨格携带每 voice 的前驱集合；补第二声部跨小节 tie 回归 |
| S4 | `src/assemble/layout/tracks/validate.cpp:709-754` | 存在非零 voice 时只遍历 `voice < 2`，voice 2/3 的拍不进入 `validate_beat`：`kEmpty` 不计 incomplete、时值合计不检查、rest 带音不报错，而 GP7 投影接受 0..3 | 按实际 voice 0..3 分别维护状态与诊断；补 voice2/3 回归 |
| S5 | `src/assemble/layout/assemble.cpp:199-277,383-456` | `collect_repeat_alternatives`/`collect_barline_plan` 不校验显示格是否存在；越界的 ending、double/final 小节线、右端反复结束项完全消失且无 warning/lossy | 建计划后用 `display_indices` 校验，缺失项记 `ending_range_invalid`/`barline_unmatched`/`repeat_close_unmatched` |
| S6 | `src/writers/musicxml.cpp:303-318` | 找不到 tie 前驱时只不生成 tie 标记，仍把当前音放进前驱集合；既不报错也不计数（GP7 有 `tie_unmatched`） | tie 布局返回未匹配数量，按模型错误或 `tie_unmatched` lossy 处理；补 rest 后 tie、错音高 tie 回归 |
| S7 | `src/writers/musicxml.cpp:579-588` | 以 `ios::trunc` 直接写目标文件，无 GP7 的 `.tmp` + 原子改名；写失败时原 `.musicxml` 已被截断 | 复用 GP7 的临时文件 + rename + 失败清理流程 |
| S8 | `src/common/review_annotations.cpp:77-84` | `write_review` 只检查 annotations 文件是否打开，不检查写入是否成功、不 flush，返回成功 stats；磁盘满时留下截断 JSON 而 `review_errors` 为空、退出码 0 | 改用 `common::write_text_file` 或 `flush()` 后显式判错 |
| S9 | `python/aiaomr_assess/cli/cli_measure.py:172-179` | dev-only 单元缺图时返回 `status="pass"`（`smoke.ok=False`），与 assessment.md「缺 truth/图片标 incomplete，不得 skip 当通过」矛盾 | 改为 `error`/`fail`，报告缺失文件清单 |
| S10 | `python/aiaomr_assess/cli/cli_prepare.py:331-379`、`cli.py:495-553`、`cli_units.py:155-158` | 损坏的 expected/truth/manifest 被归类为退出码 1（普通 gate failure）或 3（参数误用），而不是约定的工具/数据错误 2 | 加载 expected/truth 时把 `OSError`/`JSONDecodeError`/`UnicodeDecodeError` 统一包装为 `_DataError` |

### 3.2 契约与实现漂移

| # | 位置 | 事实与影响 | 建议 |
|---|---|---|---|
| S11 | `src/skeleton/measure_split.cpp:243` vs `docs/spec/skeleton_spec.md:387-395` | 代码统一 `thin_filter_min_width = 3`，spec 仍写「单 staff 3 / 多 staff 2」。多 staff 系统内部 2px、已过 coverage/core 的真小节线会被丢掉，相邻小节可能并成一格（已复核） | 恢复多 staff 2px 门并补 2px 内部分界测试；若确定改 3px，同步 spec 并给 measured 正负证据 |
| S12 | `src/recognition/config.cpp:137-140` vs `api.cpp:123-125` | `load_options` 对 `configured_strings >= 4` 一律写入 hint、无上限；`validate_profile` 只接受 0 或 4..12。`string_count=13` 通过配置校验，随后每次 `recognize` 都以 `E_INPUT_ERROR` 失败 | `load_options` 对 `>12` 返回 `kConfigError`；补 13/负数/4..12 的 config 测试 |
| S13 | `src/measure/audit/audit_masks.cpp:166-289`、`audit_metrics.cpp:60-64` | 符号 mask 只遍历 `connectors` 与 `slides`，不遍历 `slide_pairs`；而 `slide_fusion.cpp:270-341` 已把弧几何移入 `pair.arc_*` 并从 `connectors` 删除，导致已接受的 legato 弧墨迹被算作 residual | 对 `slide_pairs` 中带 `arc_points` 的弧补 mask 并同步计数；补不依赖 fixture 的单测 |
| S14 | `src/measure/tab/digits/components.cpp:15-23`、`tab_slides.cpp:110-117` | TAB 自行用 `(R+G+B)/3` 灰度，audit/staff 用 `common::gray_pixels`（亮度 Y）；非等值 RGB 裁片上两者墨图不同，residual 偏差且阈值对通道权重敏感 | 统一调用 `common::gray_pixels`；补非等值 RGB 回归 |
| S15 | `src/measure/staff/marks/connector_scan.cpp:294-311` | 「容差内唯一 tie」时直接选 tie，即使存在 `cost == best_cost` 的非 tie 读法；注释说「等代价优先 tie」，实现是「容差邻域优先 tie」 | 先只保留严格最小代价层再应用 tie 优先；补「tie 更贵但在容差内」回归 |
| S16 | `src/measure/staff/rest/rest_template.cpp:155-171,318-325` | 整字形路径用组件 bbox 作为 `StaffRest.box`，而 `score_at_centered` 已返回实际匹配矩形；碎片合并会放大 bbox，影响附点搜索窗口与重叠阻断 | 用 `best.x/y/w/h` 作为输出框，组件 bbox 仅作 evidence |

### 3.3 阈值与校准纪律

| # | 位置 | 事实与影响 | 建议 |
|---|---|---|---|
| S17 | `src/measure/staff/beam/scan.cpp:267-281,308-314` | 新增「贴谱线细 run 跳过门」用 `thin_limit = thickness_min_px * slope_factor`（约为预筛带的 1.0×），会吞掉 0.5–1.0× 厚度带的贴线细梁；`0.10×deg` 与系数均为函数内字面量，未进 C4 registry | 提升为具名、有单位的 options 阈值并登记 rule_id/推导；补跨 deg/scale 正反例 |
| S18 | `src/skeleton/crop.cpp:121-144` | 新增决定性门 `detached_line_min_run = max(2, (x1-x0)/2)`（格宽一半），依据只有 `build/tmp` 中单页正例（未提交、无负例分布），未登记 C4 | 命名并进 registry，补「刚过/低于 50%」边界与真实长横线负例 |
| S19 | `src/skeleton/api/header_cut.cpp:137-152`（调用处 `system_plan.cpp:275-276`、`build.cpp:73`） | 新增「谱线行」掩膜用整页宽计算 80% 覆盖率（实参是 `page.content`），短行系统不触发，旧 bug 在这些页上仍在；新测试的 content 宽恰等于所画谱线宽 | 按该系统/该带的实际 x 范围计算覆盖率；补短 last-system 用例 |
| S20 | `src/common/glyph_match/binary_f1.cpp:242-350` | 命中搜索固定 `y±2px`、band `±3px`、NMS 下限 `4px`，直接决定命中/合并，却未 `*Px` 命名、未登记 C4/px manifest | 改为模板宽高的函数并做多尺度回归；若保持 legacy，则命名并登记 owner/legacy 状态 |
| S21 | `src/skeleton/meta/meta_shared.cpp:561-572` | 新 `header_timesig_readable` 不再检查 `is_timesig_geometry`；任何非 split 字形/调号簇只要上下半片过数字模板门就会被当拍号并终止 key 链 | 至少保留 `item.split` 与宽高带检查；补「调号簇不被读成拍号」负例 |
| S22 | `src/skeleton/meta/signature_helpers.cpp:532-555` | WIP 删掉 `detect_timesig_region_right` 像素兜底；谱号/调号已读但拍号读不出的行，header 切线只到谱号/调号，拍号字形留在首格 crop；spec §3.2 仍承诺结构兜底 | 用「上下各一数字块、中心对齐、有横缝」的结构证据做受限兜底；补 unreadable-time 的 header 裁切回归 |
| S23 | `src/measure/tests/unit/test_glyph_match.cpp:237-325` | 新的 deg 锁定 API（`*_for_deg`、`resample_*_uniform`）全仓无直接测试；尺寸偏差（B4）不会被现有测试发现 | 断言 9 个原型在多个 deg 下的尺寸等于契约配方、结果稳定、非法 deg 返回空 |

### 3.4 评估工具与数据边界

| # | 位置 | 事实与影响 | 建议 |
|---|---|---|---|
| S24 | `tools/assessment/check_units.py:66-96`、`python/aiaomr_assess/cli/cli_units.py:90-95,185-188` | `images[]`/`truth.path` 只做 `unit / rel` + `is_file()`，未拒绝 `..`/绝对路径，也未校验 `resolve()` 后仍在单元目录内；软链接同样可绕过 | 统一校验相对路径、无 `..`、`resolve()` 位于单元目录内；发现/静态检查/运行期共用 |
| S25 | `tools/assessment/check_units.py:100-133` vs `cli_units.py:180-184` | `check_units` 不检查 unit id 全局唯一，运行器对重复 id 直接以退出码 2 拒绝；`make_expected.py:120-129` 静默取第一个匹配 | `check_units` 记录首次出现位置并判 invalid；`make_expected` 复用同一唯一性校验 |
| S26 | `tools/assessment/check_units.py:29-97`、`make_expected.py:151-162`、`measure_truth_build.py:127-133` | `expected/manifest.json` 的 sha256 无消费方，`expected_version` 每次冻结都被硬编码为 1；expected 被改动不会被 `--strict` 或 `--check` 发现 | `check_units` 校验清单哈希；`--freeze-measure` 保留/递增版本号 |
| S27 | `python/aiaomr_assess/review_inspect.py:76-127`、`cli_measure_review.py:10-16` | `review_inspect` 用仓库根解析 `truth.path` 且只读 `doc["bars"]`，而 measure JSON truth 顶层键是 `measures` 且路径是单元相对；`truth_bars()` 返回空，定位退回 printed 或第 N 格，可能截错小节 | 同时尝试两种相对基准并归一化 `bars`/`measures`；补 alphaTab JSON truth 定位测试 |

### 3.5 审核产物与 CLI 一致性

| # | 位置 | 事实与影响 | 建议 |
|---|---|---|---|
| S28 | `src/cli/pipeline/pipeline.cpp:133`、`src/cli/review/review_index.cpp:137-151` vs `docs/spec/manual_review_spec.md:57-58` | C++ index 根为 `review_root/review_group`，只按 `class`/`id` 查找，不写 `instrument`；规范要求三元键 `(class, instrument, id)`。assessment 重建后 `until=write` 会退回默认阶段，丢失 `staff/measure/write` | C++ index 增加 `instrument` 与三元键；统一根 index 与 group index 的写入/合并路径 |
| S29 | `src/cli/pipeline/pipeline_measure_stages.cpp:101-103`、`staff_stage.cpp:15-23` | staff 阶段给 `write_page_review` 传 `staff_rows=nullptr`，丢弃了 `read_staff_cells` 已返回的全部 kept staff 行；多 staff 曲目的 `page_001.staff.review.png` 只有目标行 | 保留 `StaffReadResult.rows` 并传入 staff 阶段 review |
| S30 | `src/cli/review/review_page.cpp:45-83` | 多行分支以 `crop.image` 为底图但 `dx=dy=0`，而目标 `StaffSymbols` 属 row-local 帧；`--measure-index N` 在双谱表上整体偏移 `staff_local_box` 原点 | 用 `skeleton::staff_frame_offset(crop)` 平移目标符号，或以目标 `staff_image` 为底图 |
| S31 | `src/cli/core/options.cpp:17-27`、`pipeline.cpp:121`、`pipeline_stages.cpp:151` | 接受小写 `--class p/v/s`，但事件里写原始值（违反事件枚举），且只对精确 `"P"` 启用流式净化 | 解析成功后归一化为 `"P"/"V"/"S"`，或拒绝小写并同步 help |
| S32 | `src/cli/pipeline/pipeline_measure_stages.cpp:98-141`、`options.cpp:92-93` | `--measure-index` 只在 staff 为 final stage 时生效，`--until measure/write` 下静默忽略且退出码 0；help 未声明该限制 | 移出 final-stage 条件，或在非 staff 阶段报参数错误/明确 warning |
| S33 | `src/common/api.hpp:130-160`、`row_spec.hpp:219-224,471-477` | `json_value<T>` 对整型只判类型后 `get<T>()`，nlohmann 直接 `static_cast`，越界整数静默截断（如 `jpeg_quality = 4294967296` → 0） | 转换前用 `int64_t`/`uint64_t` 按 `numeric_limits` 校验，越界回退或报 `E_CONFIG_ERROR` |
| S34 | `src/purify/crop/row_ownership.cpp:1193-1208,1237-1249` | `shared_band` 让上行取 `hi = mid - 1`、下行取 `lo = mid + 2`，`mid` 与 `mid+1` 两行像素不属于任何行 crop（已复核） | 改为半开边界（上行 `hi = mid`、下行 `lo = mid + 1`）保证每个 y 恰好归一行；补「兜底块每个像素至少在一行 crop 中」回归 |

---

## 4. 需讨论（8）

| # | 位置 | 议题 | 取舍 |
|---|---|---|---|
| D1 | `src/measure/api/cells.cpp:269-274`、`include/aiaomr/measure/api.hpp:822-825` | 未传 `staff_symbols` 时仍以空符号完成 audit 并标记 `kExecuted` | 缺输入应报错/跳过并记 warning，还是允许部分审计但显式标注缺口 |
| D2 | `src/measure/staff/symbols/stems_marks.cpp:107-126` | 错位和弦并组在「一侧无独立符干」时仍接受，共享符干不构成独立附着证据 | 召回 vs 误合并：是否要求两簇各自锚定同一 stem |
| D3 | `src/measure/staff/head/scan.cpp:488-523` | 任何因 `head.gate.ring` 被拒的空心候选都无条件成为暂定邻头，豁免区对所有剩余候选生效 | 是否要求暂定候选与已接受 hits 同和弦列 |
| D4 | `src/purify/crop/row_ownership.cpp:613-621` | 「不触原 band 即装饰」会丢弃与 band 无连通的 band 外加线音符（无符干全音符等） | 是否改为基于特征的装饰判定；或明确记录为已知限制 |
| D5 | `src/assemble/layout/tracks/validate.cpp:528-540,636-647` vs `src/writers/gp7/gpif.cpp:465-466` | 校验状态机硬编码 TAB 弦 1..7，GP7 投影按 `tuning.size()` 接受 8 弦及以上 | canonical TAB 是否限定 ≤7 弦：限定则显式 `E_WRITE`，允许则按 `string_count` 动态覆盖 |
| D6 | `include/aiaomr/common/pitch.hpp:96-135`、`src/writers/musicxml.cpp:261-266` | `pitch_from_midi(12, 7)` 得到 `B#-1`，`pitch_valid` 通过，MusicXML 写出 schema 不允许的八度（XSD 限 0..9） | 格式域校验放 common 还是各 writer |
| D7 | `src/cli/review/review_page_build.cpp:126-130,368-373` | 非目标行固定不画 abstain，非目标行休止读取失败在 review 中静默隐藏 | 为非目标行绘制行级 abstain，或明确记录「review 只显示目标链 abstain」 |
| D8 | `schemas/assessment/manifest.schema.json:36-55` vs `cli_units.py:25`、`check_units.py:57-62`、`assessment.md:24,52` | schema 允许 `instrument=unknown`（运行器拒绝）、拒绝 `clarinet`（代码接受）；`rows.maxItems` 16 vs 检查器 ≤8 | 统一为 `{bass,piano,guitar,clarinet}` 与 `rows ≤ 8`，或明确各自口径 |

---

## 5. 建议修复顺序

1. **先堵数据丢失与越界**：B1（review 清理）、B5（归档写入）、S24（清单路径逃逸）。三者都是「受控边界被绕过」，修复面小、回归易写。
2. **再堵静默有损**：B2、B3、S3、S4、S6。共同点是 `--strict` 会放行实际有损的输出，直接影响产品可信度。
3. **澄清契约漂移**：B4、B6、B10、S11、S12。需要在「改代码」与「改契约 + 补证据」之间做选择，不建议顺手改行为。
4. **补阈值登记**：S17–S22。按 `threshold_policy.md` 补 measured 分布或可复核 derivation，再谈行为调整。
5. **修审核产物一致性**：S28–S32。instrument 迁移与多 staff 支持后，review 产物已不能反映真实读取范围。
6. **其余建议项**按模块下次触及时处理，避免与当前 WIP 混在同一提交。

---

## 6. 未验证项与残余风险

- 全部结论基于静态代码与文档；**未构建、未运行测试**，因此不排除存在编译失败或已被现有测试覆盖的相反证据。
- 「待复核」条目（B7、B8、B9 与 S1–S33 中未标注已复核者）依赖子代理给出的行号与事实，动手前应先读码确认。
- 多 staff、8 弦 TAB、voice 2/3、第二 staff 空拍等场景在现有测试中覆盖不足，修复时需要先补真实行为回归，而不是只改实现。
- 本报告不评价 `docs/reports/20261225_long_file_review.md` 已给出的长文件拆解结论；两者范围不同（该报告聚焦文件职责，本报告聚焦行为正确性与契约）。
- 本报告未修改任何文件；如需据此动工，建议先让当前并行 WIP 落地，再按 §5 顺序单独提交。
