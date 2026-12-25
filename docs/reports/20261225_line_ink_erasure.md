# 谱线擦除：实际墨迹上下沿 + 逐像素纯线擦除（CP8 收尾）

日期：2026-12-25。分支 `line-ink-erase`（clean worktree `build/tmp/wt_line_erase`）。
前置提交 `a895d8e9` 完成旧固定 pad 删除与实际上下沿；本报告对应其后的“只擦纯谱线像素、
保留字形笔画”修正（Hello 退化的对症修复）。

## 1. 问题与根因

`a895d8e9` 按实际上下沿**整行清零**线带行，删除了固定 pad 并恢复 V/P 14/15，但 Hello
`page-01`（13 P 之外的探索页）退化：

- Hello 是大幅照片页，purify 放大 1.667× 后 deg19；10 条 staff 紧叠，谱线是 4–5 行厚灰度
  halo（cut195 下 354–358、393–396、412–415 等）。
- 旧 `±1` 只擦 3 行，保留部分字形像素；新实际上下沿整行擦 4–5 行，把穿过线带的
  clef/key/time 笔画整行切断 → `header_items` 合成宽块、`find_clef_index` 失效、
  `clef_key_right=0`、key conf=0.4、time 丢失、row0 header_right 485→541 破坏。
- 同理 V hanabi 浅灰线：grey 140–158 在 cut190 下都是深墨，整行擦/保留线墨两种极端分别
  造成“字形被切断”或“相邻字形沿线粘成大块”；P 的 accidental 标签则依赖旧断线 tight-head
  几何。故正确解法是把擦除单位从“行”降为“像素”，并为几何判别提供线带行清空的旧口径视图。

## 2. 最终实现

### 2.1 数据模型（`src/skeleton/system/common.hpp`）

- `InkBand` 新增 `std::vector<uint8_t> erased`（band-local 逐像素：1=判为纯线已清零）与
  `std::vector<LineInkSpan> line_spans`（页面绝对行）；删除整行 `erased_rows`。
- `LineInkMask`：独立 ROI 的 `erased` 逐像素 mask + `spans`；`at()` 越界返回 0。
- `InkBand::at_without_line_rows`：线带几何行视为空的旧口径视图；仅用于几何/拍号/切线等
  需要断线的消费者，不修改 band 本体。

### 2.2 实际上下沿（`src/skeleton/system/line_ink.cpp`，新文件）

- `line_ink_spans`：普通深线页按行 `gray<cut` 墨总量（≥50% 峰、触带边或覆盖≥80% 带宽）
  求连续上下沿；不取最长单 run（gallery TAB 被品数字打断仍识别）。
- 本带内任一线无深墨核心、binary 无有效行，或 binary 上下沿外仍有 ≥10% 带宽深墨时，
  整组改用 `gray_line_span`：行中位灰度暗度 + 相对峰暗度 2/5 的像素阈值覆盖；从离中心
  最近显著行部署到覆盖 0.75–1.3× seed 的连续行；seed 搜索容差 `0.1·deg`（不是固定 px）。
- `line_ink_mask` 把与线带相邻、行覆盖≥80% 带宽的深墨行并入线带几何。

### 2.3 逐像素纯线判据（`line_ink_mask`）

对本带内每条有深墨的线：

1. 统计每列在线带行范围内的 `gray<cut` 像素数；无墨列跳过（浅灰线 >cut 不擦任何深色像素，
   因为那些深色像素只可能是字形）。
2. 线厚 `T` = 本带正 thickness 的**中位实测**（纯线列多数；字形叠加只会更厚）。下四分位
   在抗锯齿让纯线厚 1–2 行间跳动时会低估而漏擦，已弃用。
3. 列级保留条件：
   - 深墨向线带上方/下方**邻接行**越出（vertical/斜/符头/符干等字形延伸）→ 整列保留；
   - 或本列带内墨厚 `> T`（字形叠加横/斜笔）→ 整列保留；
   - 否则该列带内所有深墨像素判为纯线清零。
4. 字形笔画保留在 band 中；`erased[p]` 只标记真正被判为纯线的像素。

- 不写死 px 阈值：以上只用带宽比例、`0.1·deg` 容差、中位实测线厚；`255` 是灰度上限，
  邻接 ±1 是像素连通机械量。**已移除原 `mean_gap < 20.0` 的 20px 魔术阈值**。

### 2.4 消费者适配

- `classify_key_glyph`：`erased` 逐像素 mask；模板只清实际被擦像素；key 目标/mask 采用
  `at_without_line_rows`+线带行 mask（旧口径），避免残留线墨拉低 precision。
- `score_clef_candidate`：T02 mask 改用 `line_ink_mask.erased`。
- `header_items`：列 run 用线带行清空视图（`column_runs`），另存 `glyph_top/bottom`
  （线带行清空后的字形纵向范围）；`split` 由 line-free 墨判断。
- `is_timesig_geometry`/`read_timesig_glyph`/`time_signature_from_components`/
  `match_number_in_band`/`digit_canvas`：线带几何行视为空，拍号模板/上下半分割沿用旧口径；
  避免 V 浅灰线整行擦掉数字笔画才 split 的依赖，也不误切厚灰线 Hello 的数字。
- `decompose_sharp_cluster`、`glyph_components`、`column_runs`、`glyph_strokes`：线带行清空
  视图（旧断线几何），避免保留线墨把相邻字形/竖笔粘成宽块；5♯ 簇仍按簇中位笔宽相对过滤
  <0.75× 碎片（未提高绝对 stem min width，保住 go_go/parade 2px 真笔）。
- `accidental_has_tight_head`：形状门/连通域用 line-free 视图，merge gap = ROI `line_spans`
  连续线带行数；修复 P `aitsura`/`doukoukai`/`seiza`/`tenkyuu` 临时号误入调号。
- `printed/glyph.cpp`、`crop.cpp::safe_header_cut`、`api/header_cut.cpp`、
  `api/measure_cell.cpp`、`api/measure_cell_rows.cpp`：切线/空白列/连通域改用
  `LineInkMask` 或线带几何行清空口径（详见 §5 限制）。

## 3. 旧方案删除（延续 `a895d8e9`）

- 生产代码已无：`kLineRowPadPx`、`ink_band(..., erase_pad, erase_wide_rows)`、
  `kClefLineEraseRadiusDeg`/`clef_line_erase_pad_px`、`kHeaderClefFallbackEraseDeg`/
  `kFallbackClefMinHeightDeg` 深擦线回退、rest 的 `kLineRowPadPx` 循环与宽行 fallback、
  crop/api `center±2` 线行 mask、key merge gap `2*kLineRowPadPx+1`。
- `InkBand.erased_rows` 在本提交被 `erased` 逐像素 mask 替代；C4/px 旧条目保持删除状态。

## 4. C4 / px / 门禁

- C4：`tools/calibration_registry.py --build` → `tools/calibration_evidence.py --freeze` →
  `check_calibration_registry.py --strict-evidence` **PASS**：rules=491，thresholds=136，
  derived=110，new_or_changed=0，violations=0；px 规则 0，legacy 58/58。
- 本轮无新增 px 常量/阈值字段；新判断为带宽比例、相对灰度/线厚、实测中位厚度与线距比例
  （0.1·deg），见 §2；旧 `mean_gap < 20px` 已删除。
- 文件档位：新 `src/skeleton/system/line_ink.cpp` 374 行注册 M（max500）；`common.cpp`
  256 行仍 M；`file_size_tiers.py` 已同步。
- `ctest --test-dir build\ninja --output-on-failure -j 4` → **15/15 PASS**；health 7/7；
  skeleton 50/732；measure 95/12052；common/purify/recognition/assemble/writers/cli 全 pass。
- `git diff --check` 仅 LF/CRLF 提示，无空白错误。

## 5. 验证覆盖与未验证项

真实单元（`build/tmp/pure_done/<unit>/dump/skeleton`，对 expected）：
- **14/15 PASS**：P 12/13（唯一 fail `go_go_maniac` 既有显示格索引偏移 key_changes residual）
  + V 2/2；`hanabi` clef/key/time/key_changes pass；`tenshi_ni_fureta_yo` pass。
- Hello page01（`build/tmp/hello_pure_done`）：**恢复** `systems=1 cells=8`、
  `time_signatures=[measure1 4/4]`、10/10 clef 与 key=-2、10/10 time 4/4、
  `warnings=[navigation_candidate]`（仅既有导航提示）；row0 `header_right=541`、
  `clef_key_right=480`；guitar/treble 正确。较旧基线 row1 key -1 的误读已修为 -2。

未验证/限制：
- `rest_candidates.cpp` 仍是二进制实际行**整行擦**（measure 层独立 helper，未纳入本次
  skeleton 逐像素擦除）；measure gallery hollow 等 ctest 已全绿，但未单独做逐像素 rest 改造。
- `find_blank_split`（header_cut.cpp）仍用线行并集找 staff–TAB 间空白行（几何用途）；
  `header_cut`/`crop`/`measure_cell`/`measure_cell_rows` 的切线/空白列用“线带几何行清空”
  口径，可能忽略落在纯线行上的字形墨——与旧口径一致，未做逐像素切线。
- C3 全量未重跑；p7/p8/p12 等历史深擦 residual 未重跑；只跑 15 单元硬门与 Hello 采样。
- 仅 15 单元 truth 与 ctest；其余 V/P 未全量重跑。

## 6. 结论

实际墨迹上下沿仍由 `line_ink_spans/gray_line_span` 求出，但擦除改为逐像素：纯线列擦、
字形覆盖列保留；几何/拍号/模板按需使用 line-free 视图避免残留线墨粘连。固定 pad/半径/
宽行回退已全部删除；无固定 px 分界；Hello 恢复、15 单元保持 14/15、门禁 15/15 全绿。

## 7. 事后回归检查与修复（2026-12-25 晚）

对全部 27 单元 `--until measure` 的 review 结果与迁移后基线
`build/tmp/general_eval_current3`（P 21：9 pass/12 fail）、`general_eval_v_current3`
（V 6：4 pass/2 fail）逐 id 对比：

- **真实回归 4 个 P**：`staff_gallery`、`night_dancer`、`kletka`、`gallery_without_tab`
  （均 baseline pass → 当前 fail）。共同症状：首格多出 1–2 个 **hollow 符头误检**，head
  recall 不变、extra 增：
  - `staff_gallery` bar67/bar85 各多 1 个 hollow（expected=0 actual=1）；
    `gallery_without_tab` bar85 同；`night_dancer` bar99 同；`kletka` bar63 hollow
    expected=1 actual=2、heads 2→3。
  - 逐 bar 对比 skeleton/staff dump：这些 bar 都是**系统首格**；baseline 首格 `box.x`
    已切到 header 之后（如 kletka bar63 x=208），当前退到页面内容左缘 x=49（kletka）、
    staff_gallery bar67 x=174→61，且 `header_clipped=false`，新增 warning
    `header_cut_unsafe: no ink-free column for header clip; header kept in first cell`。
    未切的 clef 圆弧被 staff head 检测当成 hollow 符头（绝对坐标 x≈box.x+20..26）。
  - 归因：用前一提交 `a895d8e9` exe 重跑 4 单元仍 fail（同 bar；`staff_gallery` 甚至
    extra4 含 bar15），说明回归由 **`a895d8e9` 用实际上下沿替换固定±2 行几何** 引入，
    `98d15525` 纯线擦除未消除（`staff_gallery` extra 4→2，其余同）。根因是
    `safe_header_cut` 用 `line_ink_spans` 求全页线带行：P 扫描页局部纸底起伏使线灰度
    在 skeleton flatten 后仅 0.36 带宽为深墨（kletka page3 行550 dark count 1125/3089），
    binary 覆盖<80%→invalid；`gray_line_span` 也因行中位 paper>cut 得 invalid；于是
    `line_mask.spans` 为空，空白列扫描把整条线当内容墨，任何列都不空白 → 放弃 header 切线。
- **非回归**：`parade`（piano）baseline 与当前同 fail（harness `--rows staff,staff`
  的 `target_ambiguous` / `measure.json` 缺失）；`tenshi_ni_fureta_yo` baseline 与当前同
  fail，head recall=781/829、extra=34、hollow=7/9 等 staff 指标逐项相同（既有结构 fail）。
  另 V `hanabi` baseline fail → 当前 pass（纯线擦除收益），P review 总数 5→9 pass 变化
  除 4 回归修复外无其它终态变化；`go_go_maniac` 仍既有 key_changes residual。
- **修复**：`common.hpp`/`line_ink.cpp` 新增 `line_geometry_rows(height, lines, spans)`：
  实际线带上下沿 + 线中心 0.1 线距容差行并集（仅几何，不改 `erased`/字形 mask）；`crop.cpp`
  `safe_header_cut`、`measure_cell.cpp` `next_blank_column`、`measure_cell_rows.cpp`
  `tab_clef_cut_x` 改用它。即使整页线未被检测完整，已知线中心附近仍被空白列扫描忽略。
- 修复后重跑：4 个回归单元全部 **pass**（含 deterministic 门；`kletka`/`night_dancer`
  staff+measure 均 pass，`staff_gallery`/`gallery_without_tab` pass）；Hello 仍 10/10
  clef/key=-2/time 4/4、8 cells；15 单元 truth 仍 14/15；`ctest` 15/15；C4 strict/px strict
  重新通过；修复提交 `fix(skeleton): fall back to measured line-row geometry for header cuts`。全 27 单元 review 复跑（`build/tmp/review_all_line_erase_fix`，
  顺序 292 s）：**14 pass / 13 fail / 0 error**；P 9 pass/12 fail 恢复 baseline 逐 id 一致，
  V 5 pass/1 fail（相对 baseline 仅 `hanabi` fail→pass；`tenshi_ni_fureta_yo` 仍既有 fail），
  `parade` 仍 harness `target_ambiguous` fail（非回归）。

**合并进 master 后（v0.5.1）**：v0.5.1 同时落地 WIP 的等比 glyph/clef/rest 模板缩放；
纯线擦除与 header 切线修复合并保留，4 个回归单元仍 pass、15 单元 truth 仍 14/15。
探索样本 Hello page-01 在合并前纯线分支为 8 cells / 10 行全对；合并等比模板后
**guitar treble-8 行（row8）被高谱号带 soft NCC 以 .306（旧缩放模板口径 .427）拒为 bass，
key/time 未读出 → 本页变 7 cells、9/10 行**。属 WIP 等比 clef 模板对 treble-8 的已知局限
（非 27 评估单元正式门；guitar 目标仍 `P/guitar/plan_b` 评估中）。本报告纯线分支的 Hello
10/10 记录保留为合并前纯线验证；v0.5.1 不宣称 Hello 全页通过。

v0.5.1 最终 27 单元 review（`build/tmp/review_all_v051_final`，顺序 442.4 s / 7 分 22 秒）：
**14 pass / 13 fail / 0 error**；P 9 pass/12 fail 与迁移后基线逐 id 一致（4 个回归全部恢复），
V 5 pass/1 fail（相对基线仅 `hanabi` fail→pass；`tenshi_ni_fureta_yo` 既有 fail）；
`parade` 仍 harness `target_ambiguous` fail（无 PNG，既有非回归）。
