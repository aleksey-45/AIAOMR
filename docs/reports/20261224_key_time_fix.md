# CP5-B 调号/拍号检测与状态传播修复（T21 follow-up）

- 任务：task-29（CP5-B）；owner `clef-key`。
- 写作用域：`src/skeleton/meta/**`、`src/skeleton/tests/unit/key_signature_test.cpp`、
  `tools/file_size_tiers.py`、`tools/check_layers.py`（api.hpp 预算 525→560）、
  `include/aiaomr/skeleton/api.hpp`（CP5-B 实测 Header 字段）、本报告。
- 基线：master `787ad1f3`（tag `baseline-20261224-cp6`；含 pure-staff 的 key timeline 修复
  `b333d11d`：首个可读 key 不覆盖开头 C、记录回 C 变更、`key_signature_timeline_test`；CP5-A
  临时号 carry；乐器表/缺省；15 套件/health 7/7/pytest 104 绿）。
- 日期：2026-12-24。
- 状态：**最终（含 goal round 1 续修，commit `eee0af40`）**。clean worktree 实测 **14/15 单元严格全 pass**
  （clef+key+time+key_changes）；go_go key 读值 8/8 正确但 display-index drift 仍 fail（T30/T31）；
  seiza time 已修（m108 2/4 + m109 4/4 均读出）；Hello page-01 trumpet 现读 -2/4/4（见 §8）。

## 0. 结论摘要

- **最终结果（clean worktree `wt_goal_eee` @ `eee0af40` + 续修；`_signature_metrics`）**：**14/15 严格全 pass**
  （aitsura、black_shout、doukoukai、eternal_flame、kletka、moujiki_natsu、night_dancer、
  old_man_and_sea、tenkyuu、yuushinron、hanabi、tenshi_ni_fureta_yo、parade_yorushika、seiza_ni_naretara）。
  go_go_maniac：key 初值 -4、8 个真 change 全读对、time 4/4；严格 `key_ok/key_changes` 仍 fail
  仅因显示格索引 vs truth 小节号 drift（expected 33/69/92/129/191/218 vs actual
  34/71/94/133/194/219；值/顺序一致，T30/T31 口径，不是检测阈值错）。
  seiza_ni_naretara：key/kc pass；time 3/3 pass（4/4@1、2/4@108、4/4@109；m108 系统内跨小节
  slur 穿拍号已由 fallback 读出，§8）。
- 以 `docs/reports/20261224_real_signature_data.md`（CP5-C，eval-metrics）的真实页测量为主线，
  在 header key 链加入三道**实测门**（替换 T21 的启发式/旧 4deg 窗）：
  1) **紧贴同 y 符头门**：调号字形右侧 gap≤0.9deg 内的 head-like 组件（实心/空心/连符干梁）→
     是音符临时号，不计入 key；跳过「下一项是合法调号延续/拍号」的情形（避免误伤真调号；
     go_go 4♭→time gap 0.633 不误伤）。
  2) **标准调号线位/序位门**：bass ♯ bbox 中心=音位（F 首位 1.0deg…）；♭ bbox 中心=音位−0.52
     （B♭ 首位 2.48）；♮ 中心=被取消音位；treble 同理；tolerance 0.35deg。假 key 中 48/58 非首位
     被位置拒，10/58 首位（tenkyuu 9 个 B♭、seiza m117 F♯）由紧贴门拒。
  3) **♯ 簇分解门**（parade 2♯ w2.03 / hanabi 5♯ w5.06 的粘连宽块）：竖向墨程≥1.9deg 的列成
     双竖笔，成对中点匹配标准 ♯ 槽 → 每对 +1；宽块不再当 barline 终止 header 链。
- **C 大调无调号**：仅当 clef 明确、**time 明确**、key 区**无任何候选**（位置/紧贴门拒掉的正文
  不算候选；模板未过/宽簇未解算候选）时 key=known 0；有候选但未过门 → unknown，不猜 0。
  基线 timeline 修复保留：首个可读 key 在中途时不覆盖开头 C，而是记 change；之后未印 key 的
  system 在当前 key≠0 时记回 C。
- **time 解耦**：header 拍号须过 `change_digit_accept=0.80`（旧只看 digits_ok → go_go m43 首音
  音符+符干列 run 被读 1/4）；`read_timesig_glyph` 上下半片各自墨宽≥0.45deg（拒符干冒充数字 →
  seiza m61 11/4）；aitsura m1 行含 9 线（5 线谱+4 线附属块），header band 改为只用前 5 线
  谱块（deg 30）→ 4/4 读出；时间读取不再依赖 key 链成功（parade 2♯ 簇被识别后 time 项进入链；
  未来 key 失败仍由 header_chain_end/chain 继续找 time）。
- **T23 传播**：基线 `finalize_meta`/`apply_signature_meta_changes`/`propagate_effective_meta`
  保留 key timeline/known-0 语义；本任务不改 `src/skeleton/api/**`。实测 `meta.tracks` 初值/
  changes 与 global 一致（见 §5 表）；若 legacy 单 staff+TAB 仍有 initial/changes 偏差，见 §6。

## 1. 最终 actual vs expected（15 expected 单元，plan_b 除外）

- 最终工具：最新工作树重建 exe 的 15 单元 dump（`build/tmp/cp5b/dumps_final/<unit>` 及最终复测 `dumps4`/`dumps6`；`--until skeleton --dump-level eval`）；
  `python build/tmp/cp5b/final_table.py` 调 `aiaomr_assess.skeleton.skeleton_metrics._signature_metrics`。
- 基线（787ad1f3 后重建，14:52 exe）：**4/15**（kletka、night_dancer、old_man_and_sea、tenshi）；
  其余 11 失败（见 §1.1）。
- 最终：**14/15 严格全 pass**（clef+key+time+key_changes 全 pass；clean worktree @ `eee0af40` 实测）。

| # | 单元 | clef | key（expected → 最终 actual） | time（expected → 最终 actual） | key_changes | 结论 |
|---|---|---|---|---|---|---|
| 1 | aitsura_zenin_dousoukai | pass | 0(known) → 0(known) | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 2 | black_shout | pass | 0(known) → 0(known) | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 3 | doukoukai | pass | 0(known) → 0(known) | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 4 | eternal_flame | pass | 0(known) → 0(known) | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 5 | go_go_maniac | pass | -4 → -4 | 4/4@1 → 4/4@1；m43 1/4 假 → 消失 | 8 → 8 值全对：34:+2,71:-4,94:+2,133:-4,178:0,180:+2,194:-4,219:+2（truth 33/69/92/129/191/218 的 display-index drift） | **FAIL（仅 drift，T30/T31）** |
| 6 | kletka | pass | -2 → -2 | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 7 | moujiki_natsu | pass | 0(known) → 0(known) | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 8 | night_dancer | pass | -2 → -2 | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 9 | old_man_and_sea | pass | -1 → -1 | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 10 | parade_yorushika | pass | +2 → +2 | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 11 | seiza_ni_naretara | pass | 0(known) → 0(known) | 4/4@1, 2/4@108, 4/4@109 → **4/4@1, 2/4@108, 4/4@109** | 0 → 0（m74:+1/m121:0 假消） | **PASS** |
| 12 | tenkyuu | pass | 0(known) → 0(known) | 4/4@1 → 4/4@1 | 0 → 0（16 个 ±1/0 假全消） | PASS |
| 13 | yuushinron | pass | 0(known) → 0(known) | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 14 | hanabi（V） | pass | +5 → +5 | 4/4@1 → 4/4@1 | 0 → 0 | PASS |
| 15 | tenshi_ni_fureta_yo（V） | pass | -2 → -2 | 4/4@1 → 4/4@1 | 0 → 0 | PASS |

- “known” = `key_explicit=true, fifths=0`（C 大调无调号）；基线这 7 个 C 大调单元分别是 1/unknown/1/
  0+extra/1/0+extra/unknown/1+extra，最终全为 known 0 且无假 change。
- 最终 14 个 PASS 单元：上表除 go_go 外全部；seiza time 由 §8 fallback 修好。
- 基线 11 失败单元的根因与修复见 §1.1/§2；最终只剩 go_go（display-index drift）一项，
  非 header key/time 门问题。

### 1.1 根因分类（基线 + CP5-C 数据）

- **C 大调页误读**：aitsura / doukoukai / eternal_flame / yuushinron / tenkyuu / seiza 初始 0 或
  0→+1；60 个 conf1.0 假 key 全在 7 个 C 大调单元。假 key 分两类：
  - **音符临时号**（58/60）：紧跟音符符头（gap .200–.567deg，dy −.017..+.533；实心 27 个 fill
    .683–.840、空心 31 个 fill .335–.481）；多为 ♮（被 T21 模板误判成 ♯/♭ 或自身形似）或
    ♯/♭ 临时号；位置：49 个 single ♯ 偏移 3.5(A♯)/2.0(D♯)/2.5(C♯)/1.0(F♯)，9 个 single ♭
    偏移 2.49–2.51≈B♭ 首位（tenkyuu 9 个，gap .367–.400、dy .02–.05、hollow），seiza m117
    ♯ 首位（gap .207、dy .50、hollow）。
  - **非调号字形**：black_shout m153 四分休止（16×44px@deg15=1.07×2.93deg，off2.03，无同-y
    符头，BLSME rest .825 > key .664）；seiza m98 宽簇（7.03×4.53deg，含 notehead，key 模板仅
    .197）。
- **go_go_maniac**：首音临时号被 header 链并入调号（4♭+♭→-5、4♭+♮→-3、2♯+♯→+3；m34 起
  的 2♯ 为真换调但显示小节号为 34 而 truth 33…）；真调号 4♭ 簇（x244–362 w3.57）、真 2♯ 簇
  （w1.89–2.03）；key→time gap 0.633deg；m43 首音（符干+符头列 run w1.17 h4.10 split）被
  当成拍号读 1/4（header 未查 confidence）。
- **parade**：真 2♯ 因两枚 ♯ 列段相连成一个宽块（x259–318 w2.03 h4.34 split）被单字形几何
  拒绝；旧 `header_chain_end` 又把宽≥barline-like 的块当 |: 小节线终止链 → time 项（x348–399
  w1.76 h3.86）不进链 → key unknown + time 缺失。
- **aitsura**：m1 的 staff 行 `lines` 为 9 线（5 线谱 + 4 线附属块合并，deg=36.5）；header band
  跨两块、列 run 把谱号/拍号/内容粘成巨块（4/4 读不出；clef_box 伸至 827px 覆盖 time 区
  x218–270）。
- **seiza**：m61 的 11/4 来自 header 把内容列 run（x393–431 w1.29 h3.66 split）读成拍号（旧
  header 不看 confidence）；m109 4/4 已读；m108 2/4 在旧 dump 未出现（最终仍未读出，见 §6）。
- **moujiki**：C 大调无调号、clef+time 可读但旧逻辑无 key 字形 → unknown（基线 timeline
  仅在中途首 key 时补 0，未覆盖 m1 无任何 key 字形）。

## 2. 实现（全部 `src/skeleton/meta/**`）

### 2.1 新 helper（`key_match.cpp`，L 档 505 行 / 491 非空行）

- `key_bbox_slot_deg(clef, kind, ordinal)` / `key_natural_slot_deg(clef, cancel_flat, ordinal)`：
  §0 的线位表（bass/treble × ♯/♭/♮）。表为函数内局部数组（**无新 constexpr**）。
- `key_glyph_position_ok(...)`：glyph bbox 中心相对顶线 |rel − slot| ≤ `key_slot_tolerance_deg`。
- `accidental_has_tight_head(gray, cut, lines, item, item_center_y, deg, thresholds)`：**直接在
  页面上另取右向 ROI**（`item.abs_x1+1 .. +(gap_max+head_max)≈2.3deg`、y = staff±band_pad），
  不再依赖 header band 右缘；对擦线后的 ROI 做 8 连通组件，单组件/合并组件判 head-like：
  gap≤`key_head_gap_max_deg`、w/h/dy/fill 在 §0 门内即命中。为什么必须用页面 ROI：go_go sys47
  (m149) 的 header band 右缘 ~x436，而 ♮ 在 x415..433、符头在 x450..485；只看 band 会把
  ♮ 当调号（实测新 gate 对 x415..433 的 item 返回 true）。**落在谱线上的符头会被擦线切成
  上下两半**，故先逐个 raw 组件判（tenkyuu/seiza hollow 头在间上本身完整，若先合并会把下方
  符干/符尾并进来把 h 撑过 1.10 而漏判），单组件都不中再合并「x 重叠≥两者宽度 60% 且纵向
  间隔 ≤ 2×kLineRowPadPx+1 px」的组件（机械 px 只用于擦线连通恢复）。（go_go 4♭+首音♭
  的符头在 B2 线上，靠上下半合并命中。）
- `decompose_sharp_cluster(band, lines, item, clef, deg, thresholds)`：逐列竖向墨程（max_y−min_y+1）
  ≥`key_cluster_stem_min_span_deg` 的列按相邻分组为竖笔（宽 ∈ `key_cluster_stem_min_width_deg`
  .. 既有 `stroke_max_width_deg`）；竖笔须偶数 4..14、两两配对 dx∈[0.25,0.80]deg、对中点 rel
  匹配 ♯ 槽（`key_slot_tolerance_deg`）；成功返回 `{pairs, box}`，否则 nullopt（→ unknown）。
  竖笔最小宽 0.10deg 排除 parade sys12 两 ♯ 相邻横杠叠成的 2px（.068deg）假竖笔；真竖笔
  0.13–0.21deg。parade sys12 4 根真竖笔对中点 rel 0.966/2.466 → +2（同 sys1 的 0.97/2.50）。

### 2.2 header key 链（`signature_helpers.cpp` `scan_band_key_chain`，L 档 577 非空行）

- 每项依次：timesig 几何 → 设 `timesig_index` 并结束；宽 split 块（w≥1.5deg、h≥key_min）在
  「首个 key 项（kinds 空）且紧接谱号（`item.abs_x0 − clef_box.x1 ≤ join_gap_deg*deg`；
  parade 1.03 / go_go ~1.0 / hanabi 1.06deg）」尝试 `decompose_sharp_cluster`：成功则
  kinds+=kSharp×pairs、key_right/key_box、sharp_count+=pairs；失败 → `uncertain_candidate=true`
  + 告警 + break；非紧接谱号的宽块是正文（gallery bar6 带符尾音符 w2.23 / seiza m98 w7.03）
  → 按旧几何 continue，不设候选、不扩 key_right（否则 gallery m6 crop x0 247→392 切掉首音）。
  单字形几何内 → T21 模板分类：
  - 模板未过：`uncertain_candidate=true`；有竖笔则 key_right/key_box + `key_region_uncertain`；
    break（不适用已知 C）。**已有确认调号后**（kinds 非空）的模板未过正文 → 直接 break，不扩
    key_right/key_box、不设 uncertain、不告警（night/tenshi 符干回归）。
  - 模板过：先看下一项是否合法调号延续（按下一序位槽）或**可读出的**拍号 → 是则跳紧贴门；
    否则跑 `accidental_has_tight_head` → 命中则 break（临时号，不计数/不入 key_box/不算候选）。
    拍号 lookahead 必须 `read_timesig_glyph` 的 digits_ok 且 confidence≥0.80：tenkyuu sys7 band
    在 x372 截断，首音（hollow 头+符梁）被裁成 w1.93×h3.90 split 块恰好过拍号几何；若按几何
    跳过紧贴门，假 ♭ 就混进调号（实测修复前 9 连假 flat）。
  - 线位/序位：♯/♭ 按各自已计数序号校验；♮ 首枚须为 ♭ 取消序位 0（B 音位）或 ♯ 取消序位 0
    （F 音位），并在该次扫描锁定取消种类，后续 ♮ 按同种序位校验；不通过 → break（内容，不算
    候选）。
  - 通过：kinds 追加、key_right/key_box union、各计数 +1。
- `resolve_band_key`/`resolve_key_sequence` 保留 T21：♮ 抵消 → 已知 0；混合/超上限 uncertain。
- meta.cpp：`resolve_band_key` 后按 §0 规则写 known 0（仅 clef_explicit && time_explicit &&
  kinds 空 && !uncertain_candidate）。
- `header_chain_end`（meta_shared.cpp）：barline-like 条件由 `width<=key_run_max_width_deg(2.2)`
  改为 `width < key_cluster_min_width_deg(1.5)` → 1.5deg 以上 split 宽块（调号簇）不再终止链。

### 2.3 aitsura 首系统 9 线行（`meta.cpp` `detect_system_header`）

- 仅当 staff 行 `lines.size()>5`：header 用前 5 线块（`staff_block`）与其 `row_median_deg`
  （aitsura m1：deg 36.5→30.0）；5 线行保持 T20 旧规则（首行 system.deg、其余行 median）不变，
  避免影响既有单元。修复 aitsura m1 4/4 读不出（旧 band 跨 9 线把谱号+拍号粘成巨块）。

### 2.4 拍号（`timesig_events.cpp` + `signature_helpers.cpp`）

- `read_timesig_glyph`：上下半片（以 staff middle 切）各自在 band 中取墨迹 bbox，墨宽 <
  `timesig_half_min_width_deg`（0.45deg）→ 直接返回未读；再走原数字模板匹配。go_go m43 的
  首音（符干+符头列 run）被数字模板读成 1/4 时上半片仅符干（墨宽~0.13deg）→ 拒；真 4/4 数字
  半片 ~0.8–1.1deg。
- `resolve_band_time_right`：header 接受条件改为 `glyph.digits_ok && glyph.confidence >=
  change_digit_accept`（0.80）；不满足仍发 `time_uncertain`（信息不收时间）。数字模板分/门本身
  未改；系统内事件路径原已有同一 confidence 门。修复 seiza m61 11/4（内容项被旧 header 无条件
  接受）、go_go m43 1/4。
- 系统内事件 band 上下余量：`detect_time_signature_events` 的 scan_window 改用
  `timesig_event_top_pad_deg`（1.25）/`timesig_event_bottom_pad_deg`（1.0），不再用 header 的
  band_pad 0.7。**注：这对 seiza m108 不是充分修复**——m108 的真因是跨小节 slur 与 2/4 列段粘连
  （§6），pads 保留作为事件带正确的余量（m108 字形 y4226..4341 在 staff 4225..4342 内，本来就
  没被 .7 截断）。
- time 与 key 链解耦：`scan_band_key_chain` 不再因首枚 key 候选失败而漏掉链内拍号——宽簇成功
  后继续、下一项 timesig 即记录；宽簇失败在 time 前则 break 仍可能漏（已知边界）。

### 2.5 mid-measure `scan_row`（`measure_signatures.cpp` M 档 463 非空行）

- key 分支与 `try_key_cluster` 中的旧 `accidental_has_following_notehead(gray,cut,...,4deg)` 改为
  `accidental_has_tight_head(gray,cut,lines,item,item_center_y,...)`（页面 ROI）；key 分支加
  下一项 lookahead（下一项是**可读** timesig 或可接受调号 → 跳过紧贴门），避免误伤真调号序列。
- 格首 key 几何字形的伸出谱表带判定改用 `band_pad_deg`（0.7），其余仍 `item_staff_tol_deg`
  （0.35）：♮ 在 B 槽（bbox 中心 rel3.0、高 2.87 → 下缘 rel4.44）会超出 0.35deg，旧判定会把
  mid-measure ♮ 串（go_go m178 4♮）当正文 break（m178 0 读不出）。宽簇仍走旧
  `key_cluster_glyph`/`stroke_key_cluster`（unknown 0.4，不猜）。
- 模板未过/内容 break 语义与 header 一致（已有调号后不设 uncertain）。

## 3. 阈值/C4（新增 15 个 Header 字段，全部有实测/推导来源；lead 已建 C4：48 字段/135 keys）

| 字段（Header） | 默认 | 单位 | 实测依据 |
|---|---|---|---|
| `key_slot_tolerance_deg` | 0.35 | deg | CP5-C：真调号 bbox 中心 vs 标准位偏差 ≤0.13（go_go 4♭ ±.03；♯ ±.03；hanabi 竖笔对 ≤.13）；假首位最近偏离 ≥0.42；假非首位偏差 1.0–2.5 |
| `key_head_gap_max_deg` | 0.90 | deg | CP5-C：假→同-y head gap .200–.567（max .567）；真 key→同-y head min 2.367（night）/2.432（tenshi）；真 key→time .633–1.034（lookahead 跳门） |
| `key_head_min_width_deg` | 0.75 | deg | 假 head w 1.07–1.23；时间数字上半片 ~1.7；窄符干/碎片 <0.6 |
| `key_head_max_width_deg` | 1.40 | deg | 同上；>1.4 排除时间数字、宽组合件 |
| `key_head_min_height_deg` | 0.30 | deg | 假 head h .40–.90（hollow .40–.85）；**实心符头在谱线上被擦线切成半片 h≈.33**（go_go m30/m149 带符尾实心符头下段 w1.0×h.33 fill.73）；0.40 会漏判，0.30 接纳半片（dy/fill 门仍约束） |
| `key_head_max_height_deg` | 1.10 | deg | 同上；下一枚调号字形组件高 ≥1.2/整字 2.4–2.8 → 不作 head；上段含符干/符尾合并块 h1.33 → 排除，靠下段命中 |
| `key_head_min_dy_deg` | −0.15 | deg | 假 head dy −.017..+.533；真 key→下一调号的碎片 dy ≤−.52 或 ≥+.75 → 排除；go_go m149 上段 dy−.47 被排除、下段 dy+.317 命中 |
| `key_head_max_dy_deg` | 0.60 | deg | 同上 |
| `key_head_min_fill_ratio` | 0.25 | ratio | 假实心 .683–.840 / 空心 .335–.481；go_go 半片 fill .73/.74；下一调号碎片 fill .40–.61 由 dy 组合排除 |
| `key_cluster_min_width_deg` | 1.50 | deg | 单字形宽 ≤1.3；2♯ 簇 1.89–2.03（parade 2.03 / go_go 2.03）；4♯ 簇 3.57；5♯ 5.06；barline 宽 <1.0 → 1.5 区分；兼作 barline 上界 |
| `key_cluster_stem_min_span_deg` | 1.90 | deg | 簇内 ♯ 双竖笔竖向墨程 2.29–2.65（hanabi）2.62–2.69（parade）；横杠/碎片列 ≤1.82 → 1.9；seiza m98（5 根茎/内容）失败 |
| `key_cluster_stem_min_width_deg` | 0.10 | deg | 真竖笔宽 0.13–0.21（parade .14 / hanabi .18 / go_go 2♯ ~.13）；parade sys12 相邻 ♯ 横杠叠成 x221–222 的 2px 假竖笔 span2.9–3.2 = .068deg → 0.10 排除；原 stroke_min_width .06 太宽 |
| `timesig_half_min_width_deg` | 0.45 | deg | 真 4/4/2/4 数字半片墨宽约 .8–1.1；go_go m43 误读项上半片（符干）~0.13 → 拒；窄 "1" 可能低于门（1/4 真样本未测） |
| `timesig_event_top_pad_deg` | 1.25 | deg | 系统内拍号事件 band 顶余量（lead 建议 ≥1.2）；m108 字形顶 y4226 相对 staff 顶 4225 仅 1px，但实测真因是 slur 粘连；保留给高拍号/高 2/4 样本 |
| `timesig_event_bottom_pad_deg` | 1.00 | deg | 同上，底余量 1.0（lead 建议 ~1.0） |

- **无新 constexpr**；**无既有阈值改值**（`change_digit_accept` 0.80 复用为 header time 门；
  `barline_like` 上界改由新 `key_cluster_min_width_deg` 承担；`key_match_*`/`stroke_*`/
  `key_run_*`/`key_min/max_height` 原值不变）。
- Header 字段数：+15（CP5-B）→ lead C4 报 48 字段/135 keys；对 3 个新增字段
  （key_cluster_stem_min_width_deg / timesig_event_top_pad_deg / timesig_event_bottom_pad_deg）
  lead 已补 derivation。`api.hpp` 非空行 554（预算 525→560，见 `tools/check_layers.py` 注释）。
- px 规则：0 新增（全部 deg/ratio/score；`2*kLineRowPadPx+1` 为机械擦线连通 px，不参与判定）；
  `check_px_thresholds --strict` pass。

## 4. 测试

- `src/skeleton/tests/unit/key_signature_test.cpp`（M 档，410 非空行，7 个 key case）：
  - 现有 T21 用例按 CP5-C 真调号位置重排：♭ bbox 中心 2.48/0.98、♯ 1.0/2.5、♮ 3.0/1.5。
  - 新增：「紧贴同 y 符头门——线位合法的临时号也不进调号」：2♭ 后放第 3 枚 ♭ 槽位（rel2.98）
    的临时号 + gap .21deg 同 y 实心符头 → 仍 -2、key_box 不含临时号。
  - 新增：「粘连 ♯ 簇按双竖笔成对 + 标准 ♯ 序位（parade 2♯/hanabi 5♯）」：两枚 ♯ 紧邻成
    w2.0×h4.32 split 块 → 簇分解 → +2。
  - 既有：2♭/2♯/♮♮♭/仅♮♮、符干（符梁残段/细直符干）不进 key、unknown/混♯♭、mid-measure
    `♮♮♭`/`♮♮` 证据、`apply_signature_meta_changes` 已知 0/unknown。
- 最终实测（16:03 exe）：
  - `build/ninja/src/skeleton/aiaomr_skeleton_tests.exe` 全量：**50 cases / 764 assertions 全 pass**
    （其中 `[key]` 7 cases / 71 assertions 全 pass）。
  - `build/ninja/src/measure/aiaomr_measure_tests.exe "*staff_gallery detect*"`：**58 assertions
    全 pass**（gallery bar6 4 heads/4 stems 回归修复，见 §2.2 宽块候选只认紧接谱号）。
  - 15 单元 `dumps_final`：**13/15 严格全 pass**（§1/§5）。
- 说明：measure exe 是静态链接 skeleton.lib 的旧构建（15:35），已通过 gallery 回归；最终
  全量 rebuild 后由 lead 确认 health 7/7 + 各 suite。

## 5. 验证结果（最终）

1) 基线 787ad1f3 后重建（14:52 exe）：4/15（kletka、night_dancer、old_man_and_sea、tenshi）。
2) 中间轮（15:17/15:35/15:50 exe）逐项修复：aitsura/black_shout/doukoukai/eternal_flame/
   yuushinron/tenkyuu/moujiki/parade/hanabi 转 pass；gallery bar6 回归修好；key tests 全绿。
3) **最终（16:03 exe，`build/tmp/cp5b/dumps_final`）**：
   - **13/15 严格全 pass**（§1 表）：aitsura_zenin_dousoukai、black_shout、doukoukai、
     eternal_flame、kletka、moujiki_natsu、night_dancer、old_man_and_sea、parade_yorushika、
     tenkyuu、yuushinron、hanabi、tenshi_ni_fureta_yo。
   - go_go_maniac：初始 -4 pass、time 4/4 pass；tracks `key_changes` 实读
     `(34,+2),(71,-4),(94,+2),(133,-4),(178,0),(180,+2),(194,-4),(219,+2)` —— **8 个真变化值/
     顺序全对**（m30:-3、m149:-3、m153:-4 三个 extra 已消；m43 1/4 已消）。严格 metrics
     `key_ok/key_changes` fail 仅因 truth/expected 用 33/69/92/129/191/218（display-index
     drift，T30/T31），非 CP5-B 检测错误。
   - seiza_ni_naretara：key/kc pass（初始 known 0；m74:+1、m117:+1、m121:0、m61 11/4 均消），
     time 仅 4/4@1；缺 m108 2/4 与随之 m109 4/4 change（§6）。
   - `meta.key` / `meta.tracks[].staves[].key_changes` 一致（上表 actual 取 tracks changes）。
- 最终全门禁：C++ ctest **15/15**（skeleton 50/764、measure 97/12084、recognition 30/533、cli 39/819、writers 31/421）、health 7/7、pytest 104；未重跑 truth/p12 全链与 V 低清 stress。
  trumpet 多行；V 低清 stress。

## 6. 已知限制 / 后续

- **seiza m108 2/4 系统内拍号事件（原余留；已由 §8 fallback 修好）**：m108 是 sys27（measures 106–108）内的
  小节头拍号，不是 header。`detect_time_signature_events` 的 m108 窗口把 **barline + 上一小节
  跨来的 slur 弧 + 2/4** 粘成一个列 run（x3067..3202 w4.69deg），`is_timesig_geometry(allow_wide)`
  的 max width 3.5 不过 → 无事件。实测：
  - 2/4 数字本身 y4226..4341、x3091..3138，**完全在 staff [4225..4342] 内**，不是 y 截断
    （band top pad 1.25 后 item 仍 w4.69）；
  - slur 在 y~4256..4281 横跨 x3070..3187，与 "2" 粘连；按列墨数<0.35deg 清零可去掉 slur 列，
    得到 item x3092..3140 w1.69 h3.93 split（pass 几何），但 `read_timesig_glyph` 按谱表中线
    y4283 切上下半时，上半 "2" 带 slur、且数字上下分割实际不在中线（lead 实测分割行≈y4314），
    数字模板读数不过门；下半 "4" 干净；
  - 修复方向：事件窗内剥离宽带 slur（列墨/连通块）→ 取 2/4 数字块 → 找数字间分割行（而非固定
    staff middle）再读；属 `timesig_events` 的独立增强，本轮未落产品代码（lead 也尝试至该步）。
  - 影响：m108 2/4 缺失 ⇒ m109 header 4/4 与当前 4/4 相同，不产生 change，所以同时缺
    m109 4/4；expected time 3 条中缺 2 条。key/kc 不受影响（13/15 中 seiza 仅 time fail）。
- **go_go display-index drift（T30/T31）**：真换调在渲染谱面印刷小节 34/71/94/133/178/180/
  194/219；expected 用 truth 33/69/92/129/178/180/191/218（truth 254 小节 vs skeleton 249 格；
  178/180 对齐、其余偏移 1–5）。CP5-B 已让检测端值/顺序全对（初始 -4、8 changes、无 -5/-3/+3、
  无 m43 1/4），不改 truth/映射口径。
- **宽 key 簇仅在紧接谱号时识别**：更远位置的合并调号簇（如 naturals 后紧跟 2♯ 簇）仍走旧
  几何跳过；当前 15 单元无此情况。
- **rest 判别**：未引入 rest 模板；black_shout rest 由「线位非首位」拒（off2.03≠F#1.0）。
  若单 ♭ treble 调号位（B4 中线上 rel2.0）与 treble 休止中心重合，位置门不能区分 → 已知
  风险（treble 5♯/1♭ 样本未测）。
- **♮ 取消串**：按「取消旧调号从头（B/E/A/D 或 F/C/G/D…）+ 重印新调号」的常见记法；若只印
  部分 ♮ 而不重印保留旧号，孤立 header 不知道旧调号 → 可能读 0；记 limitation。go_go m178
  （4♮→0）实测匹配 ♭ 取消串 0..3。
- **拍号 "1/4" 等窄数字**：`timesig_half_min_width_deg=0.45` 可能拒绝窄 "1"（无 1/4 真样本）。
- **T23 传播**：仅在 `api.hpp` 增 Header 字段；最终 `dumps_final` 的 tracks key_changes 与 header
  读值一致（go_go 8 个真变化、seiza 0、各 C 大调 0）。legacy 单 staff+TAB initial 取 baseline
  timeline 修复，本任务保证 header 原始 `key_fifths/key_explicit` 正确。
- 未验证：p7/p8 原图缺失；Hello/trumpet 多行；V 低清 stress。

## 7. 改动清单 / 生产净行数

- `src/skeleton/meta/key_match.cpp`：T21 分类/序列表 + CP5-B 三 helper（505 行 > M 500 →
  L 档；后续可拆 cluster helper 回 M）。
- `src/skeleton/meta/signature_helpers.cpp`：rewrite `scan_band_key_chain`（L 档 577 行）、
  `resolve_band_time_right` confidence 门；`accidental_has_following_notehead` 保留但不再被
  header/mid 调用（旧 4deg 窗；后续可删）。
- `src/skeleton/meta/meta_shared.cpp`：`header_chain_end` barline 上界改新簇宽字段（L 档）。
- `src/skeleton/meta/meta.cpp`：known-0 + 9 线行前 5 线 block（M 档）。
- `src/skeleton/meta/measure_signatures.cpp`：mid 紧贴门（页面 ROI）+ 可读 timesig lookahead +
  key 带 pad（M 档 463 行）。
- `src/skeleton/meta/timesig_events.cpp`：`read_timesig_glyph` 半片墨宽门 + 事件 band 上下余量
  （M 档 334 行）。
- `src/skeleton/meta/meta_internal.hpp`：声明 + `uncertain_candidate` + 页面 ROI 签名。
- `src/skeleton/tests/unit/key_signature_test.cpp`：位置重排 + 2 新用例（M 档 410 行，7 cases）。
- `include/aiaomr/skeleton/api.hpp`：+15 Header 字段（+实测/推导注释），非空 554。
- `tools/file_size_tiers.py`：key_match S→M→L（505 行）；signature_helpers M→L。
- `tools/check_layers.py`：Header 预算 525→560。
- 生产净行数（相对 787ad1f3 到 `eee0af40`，不含 tests）：CP5-B+treble +924 / −110 / **净 +814**（api.hpp +47；meta +877）；乐器/CLI 结构增量净 +388（总计 +1,330 / −128 / 净 +1,202；见 `20261224_instrument_defaults.md`）。
- 报告 §1/§5 的 15 单元 actual 来自 `build/tmp/cp5b/dumps_final`（16:03 exe）与最终 `dumps4`/`dumps6`（m149 右向 ROI 修后）与
  `build/tmp/cp5b/final_table.py`；`dumps2` 为中间轮（11/15），`dumps4` 为 15:50 轮（parade/
  tenkyuu/m30 修复），均不作为最终结论。

## 8. goal round 1 续修（commit `eee0af40`；clean worktree `wt_goal_eee` 实测）

### 8.1 seiza m108 系统内 2/4（已修）

- 根因：`detect_time_signature_events` 的 m108 窗口把 barline + 跨小节 slur + 2/4 列段粘成
  x3067..3202（w4.69deg），`is_timesig_geometry(allow_wide)` 不过；2/4 数字实为
  x3091..3138（h3.93deg），上「2」跨谱表中线到 y4311、下「4」在 y4315..4340，数字间分割
  行≈4314，不是谱表中线 y4283；slur 在 y4256..4259 桥接列段。
- 实现（`timesig_events.cpp`，无新阈值）：标准 `header_items` 未产出事件时，按列竖向墨程
  ≥ `timesig_min_height_deg`(3.2deg) 取高数字列窄子带（剥掉横向 slur/barline 列），枚举
  子带内分割行调用 `read_timesig_glyph`（新增可选 `split_abs_y` 参数；其它调用保持默认
  谱表中线），取 confidence≥0.80 的最高分数字对。
- 实测：`time_sig_events=[{m108,2/4,conf .889,box [3093,4227,3138,4341]}]`；
  `time_signatures = 4/4@1, 2/4@108, 4/4@109`；time_ok **3/3 pass**；seiza 全 pass。
- 未新增合成测试；seiza 真实 131 小节页作为回归（clean worktree dumps 实测）。

### 8.2 eternal_flame m10 宽空心符头后紧贴 ♯（回归修复）

- 续修前工作树中 `header_chain_end` 的 key_geometry 放行使 C 大调首音 ♯ 临时号进入 header，
  tight-head 门因「符头过宽」漏判：真实为 face ♯ x287..317 + 空心符头 x325..374
  y2589..2618（1.67×1.00deg，gap .27deg，dy0，fill .45），窄头上限 1.40deg 拒掉。
- 新 `Header::key_head_wide_max_width_deg=2.0`（C4 derived seed：实测 1.67 + .33 余量；
  真 key→head gap≥2.37deg 仍被 gap 门拒；time 后续由 lookahead 跳门）；tight-head 先按
  窄头再按宽头判。新增合成单测「紧贴的 ♯ 临时号后接宽空心符头也不进调号」。
- 实测 eternal_flame key/time/kc 全 pass（changes=[]）；15 单元中不再有回退。

### 8.3 带出的 treble / clef 修复（Hello trumpet）

- `meta.cpp` 顶带 pad 取 max(.7, 1.7deg)（treble 5♯ G♯ 伸出顶线 1.5deg；C4 seed
  `kTrebleKeyBandPadDeg`）；`meta_shared.cpp` 高谱号带按连通域 x-overlap 聚类
  （避免印刷小节号并入 clef 框）、`header_chain_end` 放行 key 几何；`signature_helpers.cpp`
  对 `match.accepted=false` 但 top kind=sharp 且 margin≥key_match_min_margin 的弱字形交
  位置门再判。
- Hello page-01（10 kept+1 drop 行）：**trumpet treble 2♭ 现读 key=-2、time=4/4**；vocal/
  alto_sax/trombone/keys(2)/piano(2)/bass 均 -2/4/4；**guitar 在 §9 放宽谱号门后也读
  treble/key=-2/time=4/4**——10/10 行全部 -2、4/4（先前 guitar 的 key unknown/time0
  已修）。Hello 无 truth 硬门，此结果为逐行结构/读数核对。

### 8.4 最终验证（clean worktree，无 WIP 干扰）

- worktree `build/tmp/wt_goal_eee` @ `eee0af40`：全量重建后 **ctest 15/15**（8 套件+health 7/7）；
  skeleton **51 cases/769 assertions**；measure 97/12084；pytest **104 passed**（clean worktree；
  连接未入库的 assessment/V 后运行，见 §8.4 说明）。
- 15 expected 单元（clean exe）：**14/15 严格全 pass**；go_go 仍仅 display-index drift
  （8 个真 change 值/顺序与 truth 一致：actual 34/71/94/133/178/180/194/219）。
- C4：Header 49 字段（+wide head）、threshold keys **136**、constexpr unique 323 /
  registered 221；`calibration_registry --build` + `--strict-evidence` 在 clean worktree
  **PASS**（derived 112；预算保持 362/17/379/378/378/58）；registry json/md 随文档提交更新。
- 说明：当前主工作树还含另一笔未提交的 MusicXML/GP7/measure WIP（不属于本轮 key/time
  提交）；本续修已只提交 key/time/treble 作用域，clean worktree 证据不受其影响。

## 9. 谱号门放宽：不设候选最高高度 + treble-8（2026-12-24 续修）

- 用户明确：**谱号就那么几种，门应该更宽松；不应设置最高高度；不需要过滤/删八度 8**。
- 删除候选高度上限：`detect_clef_in_high_band` 不再检查 `height_deg > clef_max_height_deg`；
  `clef_max_height_deg=8.0` 保留原值，仅用于高谱号带半高（中线 ±(8.0/2+band_pad)deg），候选高度
  只受 `clef_min_height_deg`(3.3) 下限与宽/形状/NCC 门约束。
- 放宽 T02 soft-NCC 接受门：`clef_match_accept 0.65→0.40`、`clef_match_min_margin 0.45→0.30`。
  依据 Hello page-01 实测候选（deg19，真实高谱号带）：正常 treble .934–.946 / margin
  .934–.946；treble-8（G 谱号+八度 8 同簇，bbox 2.70×8.27deg）score .427 / margin .350；
  几何合格但非谱号候选 .038–.166 / margin≤.166。0.40=.427−.027、0.30=.350−.050，均高于
  假候选最大 .166；谱号仅 treble/bass 两类，形状候选有限，故放宽而不猜。
- 不再按底线剔组件、也不单独识别/删除八度 8；8 保留在簇内，靠真实软模板得分 + 放宽门通过。
- 实测（clean worktree exe，Hello page-01，10 行）：vocal/trumpet/alto_sax/keys-top/
  piano-top/**guitar** = `kTreble`（6 行），trombone/keys-bottom/piano-bottom/bass = `kBass`（4 行）；**10/10 行 key=-2(explicit)、time=4/4(explicit)**；`meta.time_signatures
  =[4/4@1]`；guitar 现为 `treble, -2, 4, 4`。Hello 仍无 truth 硬门，此结果为逐行读数证据。
- C4：改值 threshold 2 条（accept/margin）的 seed 改真实 Hello 候选分布 + T01 推导；max-height
  seed 注明仅带半高、不再是候选 cap（值未变）。阈值 keys 仍 136；constexpr 未变；`--build` +
  `--strict-evidence` clean **PASS**（derived112 / new_or_changed22）。
- 回归：clean wt **ctest 15/15**（health 7/7）、skeleton 51/769、15 expected 单元仍 **14/15**
  （仅 go_go drift）；`docs/spec/skeleton_spec.md` 同步（0.40/0.30、无高度上限、guitar treble）。
- 未做：谱线真实墨迹上下沿擦除（删除旧 `kLineRowPadPx`/`erase_wide_rows`/
  `kClefLineEraseRadiusDeg` 方案）仍是下一项；本轮仅谱号门放宽。
