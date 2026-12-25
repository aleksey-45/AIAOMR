# C1 真 GP5 holdout 缺口与采集/标注规格（2026-12-17，CAL-1）

> 目标：为阈值/默认判定变更提供**独立于 dev/C3 的真 GP5 holdout**：P≥2、V≥1、S≥1。
> 当前**没有满足目标的 C1 holdout**；本文件只给缺口盘点、采集/标注协议与验收标准，
> 不新增/伪造任何 truth、不改 `HOLDOUT_UNITS`、不跑真实评估。

## 1. 现状盘点（仓库真实状态，2026-12-17）

`python tools/assessment/check_units.py`：`ready=5, dev-only=4`。
可重复审计：`python tools/assessment/protocols/holdout_audit.py` →
`C1 holdout readiness: P=0/2 V=0/1 S=0/1 satisfied=False deficit={'P': 2, 'V': 1, 'S': 1}`；
`--strict` 当前 exit 1（未满足；暂不接入 health，待采集冻结后接入）。

| 单元 | class | images | truth | staff truth | expected/measure | check_units |
|---|---|---|---|---|---|---|
| P/kletka | P | 3 | `truth/kletka.gp5` | 有 | 有 | ready（dev） |
| P/night_dancer | P | 4 | `truth/night_dancer.gp5` | 有 | 有 | ready（dev） |
| P/old_man_and_sea | P | 1 | `truth/old_man_and_sea.gp5`（局部 scope） | 有 | 有 | ready（dev） |
| P/staff_gallery | P | 3 | `truth/staff_gallery.gp5` | 有 | 无（staff-only） | ready（dev） |
| P/parade | P | 1 | null | 无 | 无 | dev-only |
| V/hanabi | V | 4 | `truth/hanabi.gp5` + `hanabi.gp` | 有 | 有 | ready（dev） |
| V/da_shi_sui_xiong_kou | V | 17 | null | 无 | 无 | dev-only |
| V/stay_with_me | V | 12 | null | 无 | 无 | dev-only |
| V/yuai | V | 7 | null | 无 | 无 | dev-only |
| S | — | — | — | — | — | **无任何评估单元** |

关键事实：

- `HOLDOUT_UNITS = (da_shi_sui_xiong_kou, stay_with_me, yuai)`（`python/aiaomr_assess/harness/
  harness_common.py`）三者**都不是真 GP5 truth**：`manifest.truth=null`、`eval_scope` 仅
  `recognition/purify + smoke`、无 `expected/measure.json`、无 `staff_symbols_truth.json`。
  - da_shi 只有 `truth/audit_truth.json` + `truth/stitch_truth.json`；
  - stay_with_me / yuai 只有 `truth/audit_truth.json`（无 stitch truth）；
  - audit truth 在 P2-8 后只作历史/skip 记录，**不能算 note/measure/staff 准确率**；
  - `assessment/V/` 整体被 `.gitignore` 排除（`git ls-files assessment/V` = 0），V 语料/truth
    只在本机，不在仓库。
- 5 个有 GP5 truth 的单元（P 4 + V 1）全部在 `DEV_UNITS`，已被 C3/阈值工作使用，**不能当作
  holdout**；其中 old_man 为局部 `truth_scope`，staff_gallery 无 measure expected（仅 staff 门）。
- 因此 C1 目标计数为 **P 0/2、V 0/1、S 0/1**（不是“缺口很小”）；C3 的 109 条件与
  `perturbation_full.json` 只是 dev/回归，不能声称泛化。
- 现有 `holdout` 名称只服务 harness 的 audit/stitch 观测与 split 报表，不代表有答案的 holdout。

## 2. 目标构成（硬要求）

新增/冻结后至少 **P≥2、V≥1、S≥1** 个真 GP5 truth holdout 单元，且：

| class | 最少 | 建议构成（来源/字体/DPI/换拍/多行不重叠） |
|---|---|---|
| P（扫描/印刷） | 2 | ≥2 个未见来源与 ≥2 种字体/排版（如 GP8 PNG 导出 vs 其他排版引擎/印刷扫描）；一个较干净（300–600dpi），一个带真实拍摄/扫描扰动（200–300dpi，轻微透视/噪声）；≥1 个含换拍（如 4/4→3/4→6/8）；≥1 个多页或多 system，staff/TAB 行与相邻 system **不重叠** |
| V（视频截图） | 1 | 新歌视频/录屏帧（非 hanabi/da_shi/stay/yuai），非 `truth:null`；含 UI 裁切/压缩/浅色背景等真实截图特征；≥1 个换拍或含换拍小节；多帧拼接后行/小节不重叠。本机保存，V 语料与 truth 不入库，只在 `calibration` 记录 sha256/元数据 |
| S（滚动长图） | 1 | 新滚动长截图/长图；**至少 2 个系统且行间不重叠**；真 GP5 truth；含换拍/多行（staff+tab）覆盖；格式符合 S 类路径 `assessment/S/<instrument>/<id>/`（当前无 S 单元，需先建） |

整体覆盖（跨 P/V/S 的并集必须满足）：

- **来源**：≥3 个独立来源/歌曲；与 dev 5 曲不重复；license 为内部使用/已获许可，记录
  `source.origin_name`、`source.kind`、`source.license`、原文链接或拍摄/导出说明。
- **字体**：≥2 种不同字体/排版引擎（记录字体族/引擎/版本到 `notes.md` 或 provenance；
  manifest 现有 schema 无 font 字段，不发明未校验键，放 `source.notes`/`notes.md`）。
- **DPI/分辨率**：P 原始 ≥200dpi（建议含 300–600dpi 与 200–300dpi 各一）；V/S 记录原始像素
  尺寸与截图缩放；派生条件（0.70–1.40×、±2°、噪声/对比度/JPEG/截图/模拟 DPI）只用于
  鲁棒性网格，不作为新 truth。
- **换拍**：≥1 个单元含换拍（4/4↔3/4↔6/8 等），truth 的 `time_signature` 逐格记录；
  staff truth `bars[].timeSignature` 同步；覆盖 `time_signature` 结构门。
- **多行不重叠**：≥1 个多行单元（staff+tab）且 system 间/行间不重叠；≥1 个多页单元；
  truth 的 `rows`/bar 索引与渲染顺序一致；裁片/重叠检查人工过目并记录。
- **难度**：至少一个单元包含休止（whole/half/16th/32nd、多小节休止）、连音/tie、滑音、
  附点/临时记号、换拍；V 至少一个含视频压缩/浅背景。不要只挑完美扫描。

## 3. 采集与 truth 构建流程（可执行）

1. **选源**：按 §2 选择新歌/新来源；确认许可与内部使用边界；在 `notes.md` 记来源、曲名、
   字体/引擎、DPI/像素尺寸、页数、拍摄/截图方式。V 语料不入库；P/S 是否入库按 license 决定，
   至少 `calibration/holdout_manifest.json` 记录每个文件的 sha256/尺寸/页数/truth sha。
2. **GP5 truth**：优先使用权威 GP5（官方/作者/已购谱），否则用 alphaTab/PyGuitarPro 兼容的
   GP5 编码器按谱面逐拍录入；不得从本流水线输出反推/复制 truth。truth 必须能被
   PyGuitarPro 打开、`FICHIER GUITAR PRO` 魔数校验通过。
3. **渲染一致性**：用与现有 P/V 一致的渲染/导出方式生成参考图；记录“记号约定”
   （如视频源单梁 vs truth 双梁、tie 跨小结、滑音是否显示、拍号显示/隐藏）到
   `notes.md`/`staff_truth.counts` 覆盖；只允许已记录约定的 `counts` override，不得事后按
   detector 输出改 truth。
4. **staff truth**：按现有 alphaTab `displayValue` + `expected/measure.json` 的
   `source_measures` 流程生成 `truth/staff_symbols_truth.json`（head 位置/空心/时值派生符干、
   横梁、符尾、临时记号、tie 弧）；`manifest.staff_truth={truth, accidental_bars,
   counts_gated}`；与 GP5 的逐小节 note 集合一致。
5. **expected/measure.json**：用 `tools/assessment/make_expected.py` 从 truth GP5 独立生成并
   冻结；`truth_scope.kind=full`（不接受局部 truth 当 holdout）；更新 `expected/manifest.json`
   的 sha256；`expected_version` 递增并写变更原因。
6. **双人核对（强制）**：
   - A（主标注）逐小节录入/生成 truth；B（复核）独立对照原图/GP 逐小节核对，不得只看 A 的
     结论；至少覆盖：小节数/printed 链、拍号及换拍位置、每拍 string/fret/duration/rest、
     tie/slide/附点/临时记号、多小节休止展开、重复/跳房子；
   - staff truth 另核对 head 数/空心/符干/梁/尾/临时记号与 `counts` override；
   - 记录 `reviewed_by=[annotator-A, annotator-B]`、日期、逐条 disagreement 与裁决（第三人
     仲裁）；**100% 小节双人过**；不一致未清零不得进 holdout；
   - A/B 均未用该单元调阈值/看 C3 结果；truth 冻结后 sha256 记入 provenance。
7. **登记与冻结**：
   - 目录 `assessment/<P|V|S>/<instrument>/<id>/`，id 为 ASCII、与曲目/来源一一对应；
   - `manifest.json`：`class` 与目录一致、`truth={type:gp5,path}`、`eval_scope` 覆盖全部层、
     `staff_truth`、`rows`（如非默认）、`stitch_domain`（V 按实际）；
   - 加入 `HOLDOUT_UNITS`（与 `DEV_UNITS` 显式互斥）；`python tools/assessment/check_units.py`
     必须为 `ready`；不得出现在 dev 清单/C3 调参记录；
   - 记录 `holdout_manifest.json`（calibration 目录，单行小 JSON）：unit/class/来源/字体/DPI/
     页数/truth sha256/expected sha256/staff truth sha256/reviewed_by/frozen_at；
   - 新 truth 冻结前，**不得**据其表现改默认阈值/规则；如有改动，先回 dev+C3 设计，再在
     未参与设计的 C1 上做一次性 before/after 报告。

## 4. 验收标准

### 4.1 数据验收（C1 可用）

- [ ] 新真 GP5 holdout 计数 **P≥2、V≥1、S≥1**；均不在 `DEV_UNITS`/C3 调参单元；来源互不重复。
- [ ] `check_units` 全部 `ready`；`manifest.truth` 为 `.gp5` 且可解析；`truth_scope.kind=full`；
      `expected/measure.json` + 清单 sha256 完备；staff truth 齐备（S/P/V 均适用时）。
- [ ] 双人核对完成并签名（≥1 名非原标注者）；disagreement 清零；记录在 provenance/notes。
- [ ] 覆盖矩阵达标：≥2 字体/引擎、≥2 来源、含 200–300dpi 与 ≥300dpi、含换拍、含多行不重叠、
      含多页或长图；V/S 原始尺寸/页数/帧序记录；V 语料不入库且有 sha 清单。
- [ ] `holdout_manifest.json` 冻结（truth/expected/staff truth sha256 + 评审角色 + 日期）；
      冻结后未用于任何阈值设计。
- [ ] `python tools/assessment/protocols/holdout_audit.py --strict` exit 0（P≥2/V≥1/S≥1 真 GP5
      holdout；audit/stitch truth 不计；S 类需先建单元）。
- [ ] 未伪造：没有新 GP5 truth 时不得把 audit/stitch truth 写成 GP5 truth，不得提高计数。

### 4.2 使用验收（可作默认门/阈值证据）

- [ ] 基线：固定 exe（记录 sha256）+ git HEAD，在冻结的 C1 上跑一次 baseline，记录
      `tab_note_f1`/`fabrication`/`measure_coverage`/rest 门/staff/tie/time_signature；
      `thresholds.toml` 不变；结果只读保存（`build/tmp/` + calibration 摘要），不按结果回改 truth。
- [ ] 任何默认判定/阈值变更：在变更前给出“改动规则 + 单位/推导/measured/C4 状态 + 预期影响”；
      在基线 5 单元 + C3 12 代表 + 相关多尺度网格 + C1 上做 **before/after**；C1 不得退化
      （若为修复型改动，列出改善项与未改善项）；不得用 holdout 调参后仍称 holdout。
- [ ] C4 证据：新/改阈值走 `--strict-evidence` 准入（measured 分布或几何推导 + owner +
      selection_method；`--strict-evidence` 在 `health_calibration_registry`）；C3 只作回归。
- [ ] 报告列出未做/未验证/风险；单次 C3 条件通过或单次 C1 通过都不等于“已解决泛化”。

## 5. 本轮明确未做（CAL-1 范围）

- **未新增任何语料/truth**：P/V/S 真 GP5 holdout 仍为 0；未改 `HOLDOUT_UNITS`、未改
  `assessment/` 任何单元、未跑真实 holdout 评估、未调整 `thresholds.toml` 或默认阈值。
- 未做 S 类评估单元（当前 `assessment/S/` 为空）；未做 V 新视频采集（需用户提供/许可来源）。
- 未做跨单元来源/曲目相似度去重（需采集后人工核对）；未做字体识别/字体族自动统计。
- 因此任何“C3 通过/多尺度网格通过”只能当回归证据；**不能替代 C1**。
