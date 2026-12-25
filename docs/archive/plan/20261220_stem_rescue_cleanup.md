# 悬空符干救援评估与删除（2026-12-20）

## 结论

**只调 `Stems` 数值不能去掉救援**：真实语料中救援只命中 1 根符干，但这根真符干的下半段在
Otsu 二值图上消失，现有 9 个 `Stems` 参数无论怎么调都无法让正常路径锚定它。本轮因此不改
任何默认阈值，改为在正常路径 Otsu 未找到候选时，用已算好的 hysteresis 二值图重试同一套
`Stems` 门；随后删除 `synthesize_dangling_beam_stems` 与 `rescue_x_tol_deg` /
`rescue_min_len_deg`。

最终：8/10 个真实单元核心 JSON 逐字节不变；V/hanabi cell44 的合成干（x=149.46）换成真实干
x=154；V/tenshi cell65 新增一根真实干；5 个 staff truth 门全过；生产净 **−89 行**
（`src+include` 非测试 +13/−102；测试另 +57 行新文件）。

## 真实语料测量（基线 `3676ff8`）

基线 10 个 dev 单元（P 5 + V 5）dump：`build/tmp/wave4/candidate`。

- 共 877 个 staff cell、5,006 根 stem（5,005 根 `confidence=0.8`，1 根 `confidence=0.5`）、
  2,174 条 beam。唯一合成 stem 是 **V/hanabi cell44 ≤ truth bar71**：
  stem index 4，x=149.4628，box `[148,40,3,55]`，长 3.2353deg，挂在 head 2；
  beam 1 的 stems 由 `[2]` 变为 `[2,4]`。
- 删除合成 stem 及其 beam 链接（保留 beam 几何）消融：9/10 单元（48/50 核心 JSON）逐字节不变；仅 V/hanabi
  staff/audit 变化；`bar 71: stems expected=5 actual=4`，staff truth 由 pass 变 fail。
  其余 4 个 truth 单元无变化。即救援当前唯一保住的是 hanabi bar71 的 1 根 stem。
- 单 stem beam 共 163 条（layer 1/2/3 = 3/155/5）；这些是正常 partial beam 等，不是待救援
  对象；按原救援门回放，163 条中只有 hanabi cell44 这 1 条 eligible。

### 为什么不是调 `Stems` 参数

V/hanabi cell44 staff 图 412×142、deg=17；Otsu 阈值 145，hysteresis `weak_ratio=0.4` 的弱阈值 189。

- 真符干实际位于 x≈153–155，核心 x=154，灰墨 y=40–96。
- Otsu 在 x=154 只有 y=40–65 的 **26/57 行** 过阈；下半段 y=66–90 灰度 149–178（中位 154），
  全部高于 Otsu=145。头顶点 `start_y=95`，向上探测窗 `probe_max=11`（由头高/deg 决定，不是
  `Stems` 参数）覆盖 y=84–94，而 x=154 在该窗内 **0 个暗点**；最近暗点在 y=65（距起点 30px）。
- 因此 `column_stroke` 在 x=154 的 `dark=0`、`good=false`：无论 `ink_coverage_min`、`length_min_deg`、
  `gap_deg` 怎么放宽都无法从无墨的起点出发；`attach_gap_deg`（4.54px ≤ 7.65px）和
  `length_min_deg`（55px ≥ 34px）本来就能通过。极端放宽只会连出头/谱线短 stub，不能得到
  center≈154 的真干。
- 同一根干在 hysteresis 图上 x=154 的 **57/57 行**均 ≤189，连续 y=40–96。用默认
  `find_stem_for_group` 直接得到：center=154，宽 1px，`y_top=40`、`y_bottom=95`，长 55px
  （3.2353deg），attach=4.537px≤8，正常 `confidence=0.8`。

所以根因是二值化丢下半段 + 固定头顶点探测窗，不是几何门不匹配；改阈值属于掩盖，改为复用
已有 hysteresis 图做一次正常检测重试，仍由真实墨迹与同一套 Stems 门决定。

## 实现

- 删除 `src/measure/staff/symbols/stems_marks.cpp` 中的 `synthesize_dangling_beam_stems`
  （不再写 3px 合成框 / `confidence=0.5` / 反向修改 beam.stems）。
- `read_stems_and_marks`：`find_stem_for_group(ink_full, ...)` 无候选时，用同一套
  `find_stem_for_group(ink_rich, ...)` 重试；`ink_rich` 是 `prepare_staff_ink` 已为临时记号
  生成的 hysteresis 图。`ink_rich` 在临时记号预检之后同样按 `crop.glyph_exclusions`
  抹除（与 `ink_full`/`ink_float` 相同 ROI），回退不会从拍号排除区检出符干。
  不新增阈值、不改变默认 `Stems` 9 项、不改其它模块。
- 删除 `Stems::rescue_x_tol_deg` / `rescue_min_len_deg`（11→9 项）。

## A/B（10 个真实 dev 单元）

- Baseline：`build/tmp/wave4/candidate`（`3676ff8`，exe `8187c1c1…`）。
- Candidate：`build/tmp/stem_rescue/final`，exe `build/tmp/stem_rescue/final_aiaomr.exe`，
  sha256 `434dcc5e13aad8afc55049cec7e639f1ada26cd62d2970ffa4d55eb5c6af8587`。
- 命令：`ab_common.py run build/tmp/stem_rescue/final`（exe 为 candidate）；比较 5 个核心 JSON
  （staff / measure / rests / audit / annotations.rests）。
- 结果：8/10 单元 IDENTICAL；V/hanabi 与 V/tenshi 的 `staff.json` + `audit.json` 改变，
  `changed_file_count=4`；measure/rests/annotations 未变。
- V/hanabi cell44：stem x 149.4628→154.0，box `[148,40,3,55]`→`[154,40,1,55]`，
  confidence 0.5→0.8；beam1 stems `[2,4]`→`[2,3]`。audit cell44 uncovered ratio
  0.0217→0.0，detected symbols 仍 18。
- V/tenshi cell65：head3 原先无 stem，现检出 x=273、box `[273,109,1,54]`、长 2.8421deg、
  confidence 0.8；真实图上可见该符干。audit 汇总 detected symbols 3087→3088，uncovered
  ratio 0.0507→0.0506；cell65 detected symbols 14→15。
- staff truth：`P/kletka`、`P/night_dancer`、`P/old_man_and_sea`、`P/staff_gallery`、
  `V/hanabi` 全部 pass；hanabi totals heads 303 / hollow 19 / stems 303 / beams 108 /
  flags 35 / hooks 35 与 truth 一致（bar71 stems=5）。V/tenshi 无 staff truth，新增 stem
  只作观测/人工图面核对，未计入真值门。
- 符头组共 5,030 个：Otsu 路径漏掉其中 25 组（含 hanabi cell44）；hysteresis 重试只在
  hanabi cell44 与 V/tenshi cell65 这 2 组得到真干；最终仍有 23 组无 stem（基线在合成救援
  覆盖 hanabi 后为 24 组；相对基线只净新增 tenshi cell65 的 x=273 真干）。

## 计数与文档

- `Stems` 11→9；`StaffSymbolOptions` 108→106；measure 可解析字段 138→136；
  C4 437→435（measure 136 + skeleton 114 + constexpr 185）；derived 35→33；
  raw uncalibrated 416→414；decision 375→373；exemption 7 surfaces / 221→219 fields。
- 被删两项均为 `cal.mt.staff_symbols.stems.*`（uncalibrated + derived，owner=`measure.staff.stems`），
  非 calibrated/measured；删除不降低 admission 预算（uncalibrated 381 / unmeasured 400 /
  owner & selection 399 不变）。`tools/calibration_registry.py --build` 后
  `tools/calibration_evidence.py --freeze`：rules_total 435。样本引用 138→137 行
  （helper 注释中的 1 个未映射样本引用随删除消失）。
- 同步：`include/aiaomr/measure/api.hpp`、`measure_spec.md` §4.3/§配置默认值、
  `measure_parameters.md`（136 行号，117 条 −4）、`AGENTS.md`、`assessment.md`、
  `20261217_remaining_items.md`，以及生成物 `calibration_registry.{json,md}`、
  `calibration_evidence_manifest.json`。

## 验证

- C++ 7 exe 全过：**223 cases / 13,947 assertions**（相对 13,931 新增 1 个真实 hanabi 回归
  case：断言替换干 x≈154、head2 正常关联及人为排除区下回退不补 stem，+16 assertions；
  删 2 字段不删测试）。
- pytest 64 passed；health 7/7；layers（默认+strict）、format、config_defaults（7/219）、
  spec_counts、px `--strict`、calibration registry `--strict-evidence`、`git diff --check` 全过。
- 官方 assessment 对 V/hanabi 以 `--formal --no-deterministic` 运行：staff truth pass，
  unit `pass`（measure gate 因 `--no-deterministic` 为 pending；非本次行为）。

## 未做/未验证

- 仍只有 10 个 dev 单元；未重跑 C3 109 与多尺度网格。C3/网格只是 dev 回归，不是泛化证明。
- V/tenshi 无 staff truth；其新增 stem 为图面人工核对 + 输出观测，未进入硬门。
- 新增的“低对比符干”没有新增数值阈值，复用 `ink_rich` 的既有 `weak_ratio=0.4`；
  其它图像/语料是否仍会触发 fallback、是否产生假 stem 尚未测量。
- A/B 仅比到 measure 核心 JSON（与既有 Wave A/B 口径一致）；未逐字节比较所有 reviewer/写入文件。
  hanabi 的官方写路径已跑过（formal pass）。
