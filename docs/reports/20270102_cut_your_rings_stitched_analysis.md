# cut_your_rings_stitched：调号/伪小节诊断与小节宽下界（2027-01-02）

类别：**A（阈值/行为变更：skeleton.split.min_measure_width_deg 0.15→5.0，并在 clip_header 的 header 裁后首格应用同一下界）**；另含新单元调号/谱号调查与一次已回退的修复试作（未保留代码）。

## 1. 单元与复现

- 单元：`assessment/P/piano/cut_your_rings_stitched`（`487e8813`，dev-only，truth=null；3 页、15 个完整双谱表系统；`instruments=piano:staff,staff*`）。
- 手工运行必须带 `--instruments 'piano:staff,staff*'`（缺了会 `E_SKELETON_FAILED target_ambiguous: 2 kept bass staff rows`）：

```powershell
build/ninja/src/cli/aiaomr.exe run --input assessment/P/piano/cut_your_rings_stitched/images --out build/tmp/cut_your_rings_stitched_run/out --class P --provider stub --stub-path tools/assessment/fixtures/stub/P --instruments 'piano:staff,staff*' --review-root build/tmp/cut_your_rings_stitched_run/review --json --until write --review --review-level full --dump --dump-level eval
```

## 2. 谱号/调号诊断（未改代码；调号修复试作已回退）

- **谱号没有问题**：15 系统 × 2 行 = 30 个谱号全部正确（treble/bass，`clef_explicit=true`，review 标注 conf=1.0）。
- **实图调号**：15 个系统的高音、低音谱表都是 **3 个升号**（F♯/C♯/G♯，A 大调/F♯ 小调）；低音谱表 15/15 读出 3♯。问题只在高音（目标）谱表与 header 链：
  - 修复前（5deg 前的 review）：sys1 读成 `1b`（fifths=-1）；sys2/7/9/10 读成 `2#`；sys6/sys13 为 `K?`（`key_explicit=false`；行级 effective 继承上一系统的 3♯，所以写出值仍是 3♯，但 `meta.key_changes` 在 m20/m50 被记成 `fifths=0`）；sys6/10 的低音 header 也出现 `K?`（同样继承 3♯）。
  - 首版全量 write 的 lossy：`key_conflict` **20 个小节**（m1–4、m5–8、m25–28、m33–37、m38–40），首个写谱 key 为 `fifths=-1`；该数字含当时尚未丢弃的 3px 伪小节。5deg 修复后只跑到 `--until measure`，未重跑 write 验证冲突数。
- **根因 A：高音 G♯ 被 header 带顶截断，且补带不可靠**。`detect_band_header` 的 base band 顶 = 顶线 − `band_pad_deg(0.7)`；treble G♯ 的 bbox 中心在 `-0.5deg` 槽位、顶伸到约 `-1.6deg`。sys2 调试：base_y0=942（顶线 956）、deg=19.5；F♯/C♯ 两枚为单字形，G♯ 残片 `x=296..315, top=0, h=1.69deg`（< `key_min_height_deg=1.8`）→ 补带探测先按高度跳过；F♯ 列把 band 顶只抬到 931，G♯ 仍被截（`top=0, h=2.26`），中心相对槽位下移，模板/线位门不过 → 只记入 F♯+C♯ → `2#`。
- **根因 B：adaptive cut 下谱线抗锯齿残墨把调号/拍号字形粘成宽块**。本单元 skeleton `cut=195`；`line_spans` 只覆盖谱线核心（如 `637..639`、`570..572`），其上下 1–2 行浅灰仍是 ink（例：sys6 band 内 row 71 = 页 y636 每列 1 个 ink 像素，跨列 123..136/200..245/275..296；sys1 y569 跨 key+4/4 列）。`column_runs` 只按 `line_rows`（spans）忽略列，这些残墨把字形桥接：
  - sys1：clef 后 key+4/4 合成 **1 个 item** `x=349..466, w=6.05deg, h=4.62` → 走宽簇分解，得到 1 个 kind（flat）→ `1b`（-1），并把初始 `meta.key` 带错。
  - sys6：`F♯+C♯` 粘成 `x=123..178, w=2.87deg`，`G♯+残墨` 粘成 `x=180..245, w=3.38deg`，两宽簇都不可分解 → `key_region_uncertain` / `K?`。
- **已试并回退的修复**（`meta.cpp` 补带扫描允许 1–2 行浅缝 + 已见 key 后探测被截到 `key_min` 以下的 key 宽度碎片；`common.cpp::column_runs` 忽略线带上下各 1 行）。实测：sys2/7/9/10 恢复 3♯、sys6/13 的 `K?` 消失；但 (1) sys1 仍读不出（F♯ item `x=351..369, top=0, bot=89`，h=4.62deg 仍被 y569 的 halo 行撑高 > `key_max_height_deg=3.0`，不能当单字形），(2) sys12 的 G♯ 两竖笔横杠行靠近谱线被忽略 → 裂成 `w=0.51` + `w=0.41` 两片 → 反而读成 `2#`。未达到不回归标准，已全部回退（当前 `meta.cpp`/`common.cpp` 与 HEAD 一致）。
- **为什么难修**：调号不是单一阈值/模板问题，而是「谱带几何（base band 高度、上探停在哪）+ 行 mask（core span vs 抗锯齿 halo）+ 列连通（桥接哪些墨）+ 字形 bbox（高度/中心进 slot 容差与模板门）+ 宽簇分解」五段串起来；上采样后的细升号竖笔会在任意一段断/粘，修一处会移动另一段的输入（本次 `column_runs` 的 ±1 行就同时修好 sys2 类、拆坏 sys12 G♯、并让 sys1 的 bbox 仍不对）。要稳，需要把 key 字形框改为**按字形连通域/字形墨迹求 bbox**（区分 line halo 与字形），并把 treble 的 header 起始带顶/补带做确定化，而不是继续在列 run 上打补丁。
- **附带发现（已同步测试）**：`P/clarinet/swan_lake_waltz` 当前能正确读出实图的 **5 个升号**（旧 review 只框住前 2 枚读 `2#`）。这与本次阈值无关（`min_measure_width_deg=0.15` 且关闭 clip 改动时仍为 5♯；`d92e5761` 的 cubic/linear 也不影响）。`window_session_test` 的旧期望（2♯、295 格）已过时，本次按当前正确值更新（初始 5♯；m130→1、m218→0、m227→5；clef m218/m227；293 格）。

## 3. 宽 3px 的伪小节：成因与修复

- 现象：修复前 `cut_your_rings_stitched` 59 个框，其中 **11 个 3px 宽**：`[168,171)`（page 0 的 sys2/3）与 `[52,55)`（page 1/2 的 11 个系统），宽 3px = 0.154deg；warnings `measure_ui_barline_suspect ... not merged (ui_boundary=0, extra_ink=1.000000)`。
- 来源：系统左缘的**钢琴大括号/边线竖墨**被小节线扫描当成 divider，切出 3px 伪格（不是真小节）。
- 旧下界 `min_measure_width_deg=0.15`（注释「0.15deg≈3px@20deg」）刚好放行 3px；`sanitize_ui_barline_boxes` 的合并判据对 3px 失效：`search_px=round(0.15*deg)=3` 时 `narrow_box_extra_ink` 的 `x1<=x0` 直接返回 1.0，且无 UI 颜色证据 → 不能合并、保留为 suspect。
- 另一处：`swan_lake_waltz` 的 3.1deg 窄首格来自 `clip_header` 裁 header 后的剩余首格；旧丢弃条件只看 `first.width*5 < 下一格宽`，不满足就留。
- 修复：`min_measure_width_deg` 0.15→**5.0**（measure_split 直接跳过窄于该值的 divider 间距）；`clip_header(boxes, header_right, min_width_px)` 增加同一阈值（用 `min_measure_width_deg * system.deg`），裁后首格窄于它同样丢弃。`configs/skeleton.toml`、`api.hpp`、`skeleton_spec.md`、`skeleton_parameters.md`、calibration registry（含 derivation 种子）同步。

## 4. 下界用真实数据定（为什么是 5deg）

- 旧的 35 单元 class-hint sweep（4,476 个检测框）：18 个 truth-bearing 单元 **没有任何 <5deg 的框**；最小真小节 **6.43deg**（`plan_b`），其后 7.23（`go_go_maniac`）、7.89（`tenshi_ni_fureta_yo`）、8.53（`aitsura_zenin_dousoukai`）、9.60（`yuushinron`）。<5deg 只有 13 个：0.15–0.16deg ×6（页缘/大括号 3px 残片）与 2.14–4.14deg ×7（`sore_de_boku` 的 8va 拆片 + `swan_lake` 的框号/调号残片），均为伪框/碎片。
- **15deg 不可行**：会丢掉 **529/4,476** 个检测框，其中 truth-bearing 单元 **171 个真小节**（`plan_b` 69、`kletka` 3（末尾 11.58–13.38deg 的真小节）等）；20deg 更多。5deg 与最小真小节留 1.43deg 余量，所有 truth 单元 0 改动。
- 修改后全量 sweep（36 个 skeleton 文件；class hint，`--jobs 4 --no-deterministic`）：**剩余 <5deg 框 = 0**；truth 单元最小仍 6.43deg、计数全部不变；dev-only 变化：`cut_your_rings_stitched` 59→48（min 24.97deg）、`sore_de_boku` 113→106、`tokyo_flash` 124→119、`swan_lake` 295→293（含旧 sweep 的 1 格漂移 + 本次丢 3.1deg 残格）、`yuai` 83→84（本次阈值的 dev-only 副作用，未归因）。总览：**37 单元、pass 18（dev smoke 18/18）、fail 15、pending 4、truth_pass 0**；除新单元外无状态/等级变化。
- 已知副作用/未做：`sore_de_boku` 的 8va 把一个真小节拆成 8 个框（其中 7 个 <5deg 且含音符），5deg 下界把这些框丢弃 → 该 dev-only 单元丢 7 个音符；真正的修复是合并/不拆（另一题）。`swan_lake` 的 5.30deg 调号残格仍 >5deg 保留。评估集无 S 单元，S 未验证。

## 5. 变更、测试与证据

- 变更文件：`include/aiaomr/skeleton/api.hpp`、`configs/skeleton.toml`、`src/skeleton/crop.cpp`、`src/skeleton/api/header_cut.cpp`、`src/skeleton/internal/system_detect.hpp`、`docs/spec/{skeleton_spec,skeleton_parameters,calibration_registry}.md`、`tools/calibration_registry{,_data}.json/.py`、3 个 skeleton 测试。
- 测试适配（行为变更导致的预期更新）：`measure_split_staff_bands_test` 首小节条移到 200/204 使其 >5deg；`system_runtime_test` 的 UI 窄格用例显式用 `min_measure_width_deg=0.15` 保留窄格合并覆盖；`window_session_test` 的 swan 期望更新为当前正确值（293 格、5♯、m130/218/227 变化），并注明丢 3.1deg 残格后索引前移。
- C++：**8 套件全过**：510 cases / 116,276 assertions（common 21/256、recognition 29/361、purify 65/1,391、skeleton 88/92,162、measure 132/15,830、assemble 71/1,234、writers 34/493、cli 70/4,549）。
- 门禁：health **7/7**；`check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`check_units --strict`（ready=19/dev-only=18）、`git diff --check` 全过。阈值/px：只改 `min_measure_width_deg`（deg，非 px；C4 补充 derivation+owner+selection_method，status 仍含 legacy uncalibrated 基线）；未改其它阈值/px。
- 基线：`after_min5c`（最终 cubic 构建）vs `before_a` 83 文件中 **73 个一致**；仅 `v_nanhai_write_w2` 10 个文件不同——来自 `d92e5761`（19:36 上采样改 cubic，在 15:08 的 `after_parallel2` 之后；`after_min5` 同差异），与本次阈值无关：在当前 cubic HEAD 用 `--config` 把 `min_measure_width_deg` 设回 0.15 重跑 `nan_hai --window-systems 2`，16 个产物与默认 5.0 **逐字节一致**。基线用例（kletka/old_man/hanabi/nan_hai）的检测框都 ≥ 11.5deg，5deg 下界不会触及。

## 6. 未解决/下一步

- 调号：cut_your_rings_stitched 高音仍有 sys1 未读出、sys12 `2#`（加上 4 个 header `K?` 已靠继承得到 3♯）；按 §2 的「字形连通域 bbox + 确定化 treble 带顶」方向重做，并做 37 单元回归。
- 谱号无问题；`sore_de_boku` 的 8va 过切分（合并而非丢弃）另题。
