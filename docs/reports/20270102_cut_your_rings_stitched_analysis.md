# cut_your_rings_stitched：调号/伪小节诊断与修复（2027-01-02）

类别：**A（skeleton 行为变更：treble 调号 header 读取修复；上一提交的 `skeleton.split.min_measure_width_deg` 5deg 下界见 §3–4）**。

## 1. 单元与复现

- 单元：`assessment/P/piano/cut_your_rings_stitched`（`487e8813`，dev-only，truth=null；3 页、15 个完整双谱表系统；`instruments=piano:staff,staff*`）。
- 手工运行必须带 `--instruments 'piano:staff,staff*'`（缺了会 `E_SKELETON_FAILED target_ambiguous: 2 kept bass staff rows`）：

```powershell
build/ninja/src/cli/aiaomr.exe run --input assessment/P/piano/cut_your_rings_stitched/images --out build/tmp/cut_your_rings_stitched_run/out --class P --provider stub --stub-path tools/assessment/fixtures/stub/P --instruments 'piano:staff,staff*' --review-root build/tmp/cut_your_rings_stitched_run/review --json --until write --review --review-level full --dump --dump-level eval
```

## 2. 谱号/调号：诊断、最终修复与残留

### 2.1 诊断

- **谱号没有问题**：15 系统 × 2 行 = 30 个谱号全部正确（treble/bass，`clef_explicit=true`，review 标注 conf=1.0）。
- **实图调号**：15 个系统的高音、低音谱表都是 **3 个升号**（F♯/C♯/G♯）；低音谱表 15/15 读出 3♯。问题只在高音（目标）谱表与 header 链：修复前 sys1 读成 `1b`（fifths=-1）；sys2/7/9/10 读成 `2#`；sys6/sys13 为 `K?`（`key_explicit=false`，行级 effective 继承上一系统的 3♯，但 `meta.key_changes` 被记成 `fifths=0`）；sys6/10 的低音 header 也出现 `K?`。首版全量 write 有 `key_conflict` **20 个小节**，初始 key 为 `fifths=-1`（该数字含当时尚未丢弃的 3px 伪小节）。
- **根因 A：高音 G♯ 被 header 带顶截断，补带看不到残片**。base band 顶 = 顶线 − `band_pad_deg(0.7)`；treble G♯ 中心在 `-0.5deg` 槽位、顶伸到约 `-1.6deg`。G♯ 被截到 `key_min_height_deg=1.8` 以下时，补带循环按高度跳过该碎片；F♯ 列只把 band 顶抬到 F♯ 顶，G♯ 仍被截（中心/槽位下移）→ 模板/线位门不过 → 只读出 F♯+C♯。
- **根因 B：adaptive cut 下谱线抗锯齿残墨把调号/拍号/谱表上方字样粘成宽块**。本单元 cut=195，`line_spans` 只覆盖谱线核心，其上下 1–2 行浅灰仍是 ink；`column_runs` 只按 `line_rows`（spans）忽略列，残墨把字形桥接：sys1 把 key+4/4 合成一个宽块（→ 1b）；sys6 把截断的 G♯ 与旁边列段粘成宽块（→ `K?`）；sys1 的 F♯ 上方残墨行还把字形撑高到 4.62deg（> `key_max_height_deg=3.0`）。

### 2.2 最终修复（仅 treble 启用新口径；低音保持旧行为）

- `meta_shared.cpp::header_items` 增加 `refine` 参数：treble 行 `glyph_top/glyph_bottom` 按连续墨行段过滤孤立 halo 行（`<0.2deg`）；`run` 取 bits 最长连续段（调号模板/槽位/高度用）；`raw` 保留忽略线带后的全部墨行范围（谱号高度/`clef_box` 用）。`refine=false`（bass、`scan_row`、`timesig_events`）恢复旧口径：字形/run = 全部墨行范围，不做过滤与收窄。
- `system/common.cpp::column_runs(strict_from_x)`：treble 在谱号右缘之后使用严格列连通——**单行且紧邻谱线行**的墨是抗锯齿 halo，不算列连通；多行墨柱或非贴线墨保留。halo 列仅当与多行/非贴线 core 列相邻时才保留（1px 的 glyph 间 halo 缝不拆真实 ♯ 簇；跨大空隙的 halo 桥断开，key 不再与 4/4/谱表上方字样粘成宽块）。
- `meta.cpp`（treble）：补带前先按严格列重建 items；补带向上扫描允许约 `0.1deg` 浅缝；已见调号后，允许探测顶到 band 上缘、宽度在调号宽度带的残片；`header_chain_end` 跳过 tiny 项后继续（对 bass 也生效，修复 old_man sys7 调号前的小碎片截断）；treble 的下一项判定先试单字形调号再试拍号几何（避免被当拍号候选截断）。低音/其它谱表不使用这些新分支。
- `find_clef_index`/`resolve_band_clef`/`measure_signatures::scan_row` 的谱号高度改用 `raw` 范围；`stacked_digits` 的 split 枚举改用 `glyph_top/glyph_bottom`。
- `resolve_band_clef` 圆点搜索：被搜索窗右缘截断的组件不再用来撑 `clef_box` 右缘（仍保留圆点计数）。窗右缘（clef 右侧 1.5deg）会探进紧跟的调号，升号横杠能过圆点几何门，曾把 bass clef 框右缘从点对 335 撑到 353/140，盖住调号首列，使 review 的 `key_box.x < clef_box.x1()` 过滤掉全部 bass 调号；修复后 bass clef 框 = 点对右缘（如 sys1 `[285,715,335,781]`），review 能标注 bass `3#`（28 个 key 标注 = 15 treble + 13 bass）。

### 2.3 结果与残留

- `cut_your_rings_stitched`：15/15 系统 treble 与 bass 的 effective 调号均为 3♯（treble raw 全部 explicit 3♯）；`meta.key={'fifths':3,'major':True}`，`key_changes=[]`；48 小节不变；`--until write` **无 `key_conflict`**（原 20 小节）；其余 lossy 项与修复前相同（barline_unrepresented 5、empty_measure 48、duration_sum_mismatch 19、duration_gap 2、duration_overflow 17）。warnings：`key_region_uncertain` 3→2（sys5/sys10 低音行 raw 未读定，行级 effective 仍 3♯，meta 取首 staff 行）；`time_uncertain` 4→6、`time_unknown` 1→0。review 的 `signature_key` 标注 15→28（15 treble + 13 bass；sys5/sys10 低音 raw 未读定）。
- 37 单元 class-hint sweep（`--until measure`，实际每单元 `--until write`；`--jobs 4 --no-deterministic`）：总览与改前一致（**units 37、pass 18（dev smoke 18/18）、fail 15、pending 4、truth_pass 0**）。skeleton 调号行/`key_changes` 与改前不同的只有：目标单元；dev-only `P/clarinet/schubert_symphony_no3`（调号行不变，`key_changes` 由 2 条变 4 条，`key_region_uncertain` 11→10、`time_uncertain` 2→3）；dev-only `V/stay_with_me`（bass 行 m6/m22 由 -1 变 -2，change 位置随之移动）。**所有 truth 单元的调号行与 key_changes 与改前一致**（old_man、doukoukai、tenkyuu 等均无变化）。
- `old_man_and_sea`：key `-1`、`key_changes=[]`、无 key/clef/time warning；基线与改前一致。`cut_your_rings` V：skeleton 调号与改前一致（15 系统，调号行不变）。
- 残留：目标单元 sys5/sys10 两个低音行 raw header 未读定（`key_region_uncertain`，effective 继承 3♯，review 因此只有 13/15 个 bass key 框）；treble 时间签名模板在头两系统之外的拍号不可读 warning 由 4 增至 6（不影响输出，首系统 4/4 仍读出）；两个 dev-only 单元有上述调号噪声变化。

## 3. 宽 3px 的伪小节：成因与修复

- 现象：修复前 `cut_your_rings_stitched` 59 个框，其中 **11 个 3px 宽**：`[168,171)`（page 0 的 sys2/3）与 `[52,55)`（page 1/2 的 11 个系统），宽 3px = 0.154deg；warnings `measure_ui_barline_suspect ... not merged (ui_boundary=0, extra_ink=1.000000)`。
- 来源：系统左缘的**钢琴大括号/边线竖墨**被小节线扫描当成 divider，切出 3px 伪格（不是真小节）。旧下界 `min_measure_width_deg=0.15`（注释「0.15deg≈3px@20deg」）刚好放行 3px；`sanitize_ui_barline_boxes` 的合并判据对 3px 失效：`search_px=round(0.15*deg)=3` 时 `narrow_box_extra_ink` 的 `x1<=x0` 直接返回 1.0，且无 UI 颜色证据 → 不能合并、保留为 suspect。另一处：`swan_lake_waltz` 的 3.1deg 窄首格来自 `clip_header` 裁 header 后的剩余首格。
- 修复：`min_measure_width_deg` 0.15→**5.0**（measure_split 直接跳过窄于该值的 divider 间距）；`clip_header(boxes, header_right, min_width_px)` 增加同一阈值；`configs/skeleton.toml`、`api.hpp`、`skeleton_spec.md`、`skeleton_parameters.md`、calibration registry 同步。

## 4. 下界用真实数据定（为什么是 5deg）

- 旧的 35 单元 class-hint sweep（4,476 个检测框）：18 个 truth-bearing 单元 **没有任何 <5deg 的框**；最小真小节 **6.43deg**（`plan_b`），其后 7.23（`go_go_maniac`）、7.89（`tenshi_ni_fureta_yo`）、8.53（`aitsura_zenin_dousoukai`）、9.60（`yuushinron`）。<5deg 只有 13 个：0.15–0.16deg ×6（页缘/大括号 3px 残片）与 2.14–4.14deg ×7（`sore_de_boku` 的 8va 拆片 + `swan_lake` 的框号/调号残片），均为伪框/碎片。
- **15deg 不可行**：会丢掉 **529/4,476** 个检测框，其中 truth-bearing 单元 **171 个真小节**（`plan_b` 69、`kletka` 3 等）；20deg 更多。5deg 与最小真小节留 1.43deg 余量，所有 truth 单元 0 改动。
- 修改后全量 sweep：**剩余 <5deg 框 = 0**；truth 单元最小仍 6.43deg、计数全部不变；dev-only 变化：`cut_your_rings_stitched` 59→48（min 24.97deg）、`sore_de_boku` 113→106、`tokyo_flash` 124→119、`swan_lake` 295→293、`yuai` 83→84（未归因）。总览：37 单元、pass 18、fail 15、pending 4、truth_pass 0。
- 已知副作用/未做：`sore_de_boku` 的 8va 把一个真小节拆成 8 个框（7 个 <5deg 被丢弃 → 丢 7 个音符；根因是合并/不拆，另题）；`swan_lake` 的 5.30deg 调号残格仍 >5deg 保留。评估集无 S 单元，S 未验证。

## 5. 变更、测试与证据

- 本轮变更文件：`src/skeleton/meta/{meta.cpp,meta_shared.cpp,meta_internal.hpp,measure_signatures.cpp,stacked_digits.cpp,timesig_events.cpp}`、`src/skeleton/system/{common.cpp,common.hpp}`、`src/skeleton/tests/unit/treble_key_cluster_header_test.cpp`、`docs/spec/calibration_registry.md`、`tools/calibration_registry.json`。
- 新增回归测试：`treble_key_cluster_header_test` 增加「谱线旁 1px 抗锯齿 halo 把截断的 G♯ 粘成宽块时仍补带读 3♯」。验证为真红→绿：临时把 `header_items` 的严格列调用关闭后该测试失败（`key_fifths=2`、`beats=0/0`、`key_box.y=39` vs G♯ 顶 24）；恢复后通过。
- C++：**8 套件全过**：511 cases / 116,298 assertions（common 21/256、recognition 29/361、purify 65/1,391、skeleton 89/92,175、measure 132/15,839、assemble 71/1,234、writers 34/493、cli 70/4,549）。新增 1 case/22 assertions。
- 门禁：health **7/7**；`check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`check_units --strict`（ready=19/dev-only=18）、`git diff --check` 全过。
- 阈值/px/C4：**未新增/修改 config 阈值，未新增绝对 px 判定，C4 不适用**（px legacy 55/55，px strict 通过）。新增的是两个 deg 相对容差与结构性判定：`min_glyph_run=max(2,round(0.2*deg))`（≈4px@20deg，滤孤立 1–3px halo 行，0.2deg 为 4px 余量）、treble 补带 `raise_gap_rows=max(1,round(0.1*deg))`（≈2px@20deg，跨细升号竖笔 1–2 行抗锯齿浅缝）；另有「单行且紧邻谱线 = halo」「halo 列仅与 core 列相邻才保留」的连通规则。均为几何推导的相对容差/结构规则，未按样本中值标定，未登记为阈值。
- 基线：`after_keyfix3` 与上一提交的 `after_min5c` **manifest 逐字节一致**（83 文件）；相对 `before_a` 仅 `v_nanhai_write_w2` 10 个文件不同，来自 `d92e5761`（cubic 上采样，早于本报告 §3 的 5deg 修复，已在本报告旧版说明）。即本轮删掉了旧试作对 kletka/old_man/hanabi 的 review 改动，**没有新增基线差异**。
- 生产净行数（src+include，非测试，cpp/hpp）：+281 / −50，**净 +231 行**（其中 §7 符头放宽/tab_row_missing +34/−11）；测试 +82 行。
- review 标注：修复后 `signature_key` 15→28（新增 13 个 bass `3#` 框；sys5/sys10 低音 raw 未读定）；`signature_clef` 30 不变；clef 框右缘不再盖住调号首列。

## 6. 未解决/下一步

- 目标单元 sys5/sys10 两个低音行 raw header 未读定（effective 继承 3♯）；treble 调号已 15/15 3♯、`key_changes=[]`、无 key 冲突。
- `schubert_symphony_no3`、`V/stay_with_me` 两个 dev-only 单元的调号噪声变化（见 §2.3），状态/等级未变；如要彻底消除，需要把 bass/其它行的 header 改动继续收窄到 treble 之外或单独处理。
- `sore_de_boku` 的 8va 过切分（合并而非丢弃）另题；truth 单元 `truth_pass` 仍为 0，key 曲线以外的 truth 指标未改善。
## 7. 符头漏检与 tab_row_missing（后续）

- `tab_row_missing`：改为只在“参数/行计划期望 TAB”时发（`meta.string_count>0` 或 crop 行含 TAB 行）；`piano:staff,staff*` 等 staff-only 单元不再报。37 单元 sweep：measure 的 `tab_row_missing` 1159→6（剩余的 6 个是期望 TAB 但裁片缺 TAB 行）；目标单元 measure warnings 清空。measure 目标链仍是 TAB-only（staff-only 目标拍由 assemble 的 staff 符号/五线谱音高构建，目标 treble 572 beats）；非目标 bass 在默认 `--write-tracks target` 下不构建 beats，validate 仍把其计为 `empty_measure`（48），非本次范围。
- 实心符头放宽：`kSolidCheckNccMin` 0.58→**0.55**（stitched trace：真实被符干/谱线压住的实心头 raw .560–.573 / interior .877–.978 被旧 .58 挡在救援门外；误报候选 interior .61–.69 仍被 interior .85 挡住）；新增二音重叠放宽 `kSolidCheckRingOverlapSideWhiteMin=0.50`（`chord_overlap`：同列紧邻已接受邻头只放宽 solid_extended 横向侧白门；上下夹 `chord_member` 仍是整门豁免），并加决策表单测。
- 结果：stitched staff noteheads 679→681（m40/m46/m48 的漏头恢复；高 interior 的 trace 拒绝由 7 降到 4，仅 m23 上叠头仍 `candidate_not_retained`——它过了 raw+interior，在候选后处理（非 verify 门）被淘汰，未定位到具体阶段）；37 单元 sweep 的 skeleton measures/调号行/key_changes/warnings **0 单元变化**；staff noteheads 另变：cut_your_rings +1、rosen_aus_dem_sueden +1、dev-only schubert_symphony_no3 +56。基线 `after_headrelax` 相对 `after_min5c` 仅 5 个 `head_decision_trace.json` 不同（kletka/oldman/hanabi/nanhai），无 measure/GP/notes 变化；相对 `before_a` 仍只有 nanhai 10 + 上述 5 trace。
- 阈值/证据：新增/修改的 2 个 head 阈值已在 `tools/calibration_registry_data.py` 加 owner/selection_method/derivation（来自 stitched trace 与 yuai M44 梁端审计，非独立 measured）；`check_calibration_registry --strict-evidence` 通过（comment_only 18→16 预算内）；`check_px_thresholds --strict` 通过（ratio，非 px）。
- 未解决：m23 的二音叠置上头仍漏（后处理 candidate_not_retained）；`--write-tracks target` 下非目标 bass 的 empty_measure 48 仍在；`schubert` +56 符头未经人工核对真/假。
