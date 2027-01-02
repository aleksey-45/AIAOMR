# assessment — 测试单元与评分设计

> 现行口径（2026-12-29 更新当前计数；类先行搬迁：语料为 `assessment/<class>/<instrument>/<unit>/`，评估 CLI 支持 `--set assessment/P[/<instrument>]` 与 `--instrument`，报告逐单元 `instrument` + `summary.by_instrument`；GP7 迁移口径不变：truth 为 `.gp`、最终产物为 `.gp`、GP7 reader）。旧 task 逐条日志、已废止 harness 与旧阶段说明（V 审核/cut-plan/preserve/旧 C4/PX/RESCUE/DE-RESCUE 等）已删除；需要追溯时见 git 历史。相关：[outline.md](outline.md)、[B1 结果](../archive/reports/20261222_blsme_b1_result.md)、[rest truth 冲突审计](../archive/reports/20261222_rest_truth_conflicts.md)、[P eval report](../../build/tmp/bass_import/eval_report.md)、[P truth 报告](../../build/tmp/bass_import/staged/gp_truth_report.md)。

## 0. 目标与边界

- 用**固定语料 + truth + 冻结 expected** 验证六层流水线，支持逐层评分与人工审核。
- 所有路径/文件名用 ASCII；中文只放 `display_name`/`source.origin_name`。V 类语料不入库，仅本机评估。
- 产品 `aiaomr.exe` 是纯 C++；本文 assessment 命令必须用 `.\.venv\Scripts\python.exe`。truth 是 Guitar Pro `.gp`，由纯 Python GP7 reader（`python/aiaomr_assess/truth/gp7_truth.py`）读取；旧二进制 truth 兼容层已退役。
- **C3 是 dev 回归，不是泛化证明**；C1 只扩充测试集，不设准入门。缺证据就补证据，不伪造分布。

## 1. 一个完整的 assessment 单元

```
assessment/<P|V|S>/<instrument>/<song_ascii>/
  manifest.json
  images/                   # 必需；按文件名自然序
  truth/<song>.gp           # 或 truth/<song>.json
  expected/                 # 可选：冻结逐层期望
    recognition/profile.json  purify/page_001.png  skeleton/skeleton.json  measure/measure.json
  notes.md                  # 可选人工说明
```

`instrument ∈ {bass,piano,guitar,clarinet}`，必须与 `manifest.instrument` 一致；`class` 同理与第一层目录一致。
当前语料（2027-01-03）：P 28 个（`P/bass` 20 = 17 ready + 3 dev-only、`P/piano` 3 dev-only：`parade`/`tempruyuan`/`dancing_line`、`P/guitar/plan_b` 1 ready、`P/clarinet` 4 dev-only：`viii_get_together` + 3 个 PDF smoke `swan_lake_waltz`/`rosen_aus_dem_sueden`/`schubert_symphony_no3`）、V 11 个（`V/bass` 8 + `V/piano/cut_your_rings` + `V/guitar` 2 个 TAB-only dev-only：`haruhikage_tab`/`tenshi_ni_fureta_yo_tab`，均本地；2 ready / 9 dev-only）、S 暂无；ready/dev-only 与逐单元结果见 §2 当前计数（2027-01-03 追记见该节末尾）。
unit id 全局唯一（`--case`、out/review 的 `<class>/<unit>` 布局依赖）；不再接受把 unit 直接放在 class 目录下的遗留扁平布局。

| 项 | 必需 | 说明 |
|---|---|---|
| `manifest.json` | 是 | 元数据、class、truth、评测范围 |
| `images/` | 是 | ≥1 张；多页/多帧自然序 |
| `truth/` | 有 truth 时 | `.gp`（GP7/8）或 `truth.json`；无 truth 只能 dev case |
| `expected/` | 否 | 无则只 smoke/端到端 |
| `notes.md` | 否 | 已知回归/人工结论；不复述 manifest/绝对路径 |

### 1.1 manifest.json

```json
{
  "schema_version": 1, "id": "night_dancer", "display_name": "NIGHT DANCER",
  "class": "P", "instrument": "bass", "strings": 4,
  "source": {"kind": "scan", "origin_name": "NIGHT DANCER", "license": "internal-only", "notes": ""},
  "images": ["images/page_001.png"], "truth": {"type": "gp", "path": "truth/night_dancer.gp"},
  "eval_scope": {"layers": ["recognition","purify","skeleton","measure","writers"],
                 "metrics": ["class","rows","measure_count","note_f1","audit"]},
  "expected_version": 1, "notes": "显示名可用中文；路径必须 ASCII"
}
```

- `id`/目录名匹配 `^[a-z][a-z0-9_]*$`；`display_name` 可中文；`source.origin_name` 必填真实标题（UTF-8）。
- `class ∈ {P,V,S}` 且与 class 父目录大小写一致；`instrument` 与 instrument 父目录一致且属于 `{bass,piano,guitar,clarinet}`；禁止另建小写目录。`strings` 4..12，缺省由 truth tuning 推导。
- `truth:null` 时 `eval_scope` 只能 smoke 指标；`rows`（可选）为 `staff|tab|number` 有序列表（≤8），assessment 原样传 `--rows`。`instruments`（可选）是 CLI `--instruments` 原值（如 piano 双谱表 `piano:staff,staff*`、clarinet 单谱表 `clarinet:staff*`），与 `rows` 互斥，评估 CLI 原样传 `--instruments`；无 TAB 的钢琴/单簧管单元用它指定目标谱表。
- `stitch_domain`（可选）：`scan|ordered_sequence|video_row`，原样传 CLI `--stitch-domain`；行模式视频用 `video_row`（如 `V/piano/cut_your_rings`；行模式现支持无 TAB 的纯 staff 双谱表帧），其余 V 用 `ordered_sequence`（V/bass 8 个），P 可省略。未知值退出 2。
- `expected_version` 每次重冻 expected 递增。

### 1.2 单元验收（check unit）

1. `manifest.json` 符合 `schemas/assessment/manifest.schema.json`（手维护；`check_units.py` 只校验可执行子集）；class/instrument 与目录一致；unit id 全局唯一；位置必须是 `assessment/<class>/<instrument>/<unit>/`。
2. 每个 `images[]` 存在、可解码、尺寸记录一致。
3. `truth` 路径存在；`.gp` 由纯 Python GP7 reader（ZIP + GPIF XML）解析通过；`truth.json` 每小节 tick 自洽。
4. `expected/` 若存在，文件齐全（不再写 `expected/manifest.json` sha256：已删除，无消费方）。
5. 路径全 ASCII，无软链接逃逸/密钥/隐私；`source.license` 与 `source.origin_name` 非空。

## 2. 脚本与文件

```
python/aiaomr_assess/        # 编排/评分 Python 包；业务在 C++ 六层
  cli/ core/ truth/ staff/ measure/ skeleton/ report/ tests/
tools/assessment/
  run_assessment.py          # 入口（薄包装 python -m aiaomr_assess）
  check_units.py make_expected.py benchmark.py build_staff_fixtures.py
  gp7_oracle/                # dev-only alphaTab 1.9.0 读回/旧 truth 转换（不进产品/评估运行链）
schemas/assessment/manifest.schema.json   assessment/thresholds.toml
```

- 旧 `harness/`（V/P audit+stitch 聚合）已删除；`HOLDOUT_UNITS`/`split_of` 迁到 `core.splits`，C3 协议不再产出旧 audit/stitch 字段，holdout 仅保留当前 audit summary 残差观测。`aiaomr assess` 未实现，入口是 `run_assessment.py`。
- 默认不写 expected；只有 `make_expected.py --freeze-measure` 写。schema 无自动 jsonschema 依赖，`manifest.schema.json` 作编辑/评审规范。
- **当前计数（2026-12-30）**：语料 P 27（17 ready / 10 dev-only；`P/bass` 19 = 16 ready + 3 dev-only、`P/piano` 3 dev-only（`parade`/`tempruyuan`/`dancing_line`）、`P/guitar/plan_b` 1 ready、`P/clarinet` 4 dev-only（`viii_get_together` + 3 个外部 PDF 600dpi 渲染的 dev-only smoke：`swan_lake_waltz` 4 页 / `rosen_aus_dem_sueden` 9 页 / `schubert_symphony_no3` 12 页，均 `truth:null`、`instruments=clarinet:staff*`））、V 9 本地（2 ready / 7 dev-only；`V/bass` 8 + `V/piano/cut_your_rings`：视频截图 6 张 dev-only，无 truth）。C++ 8 套件 **494 cases / 116,192 assertions**（common 13/163、recognition 29/360、purify 65/1,389、skeleton 83/92,240、measure 132/15,822、assemble 73/1,251、writers 32/458、cli 67/4,509）；pytest **150 passed / 1 skipped**；`check_units.py --strict` ready=19/dev-only=17；`make_expected.py --check` skeleton=16/measure=16/failed=0；health **7/7**；C4 registry **493 条**（skeleton 136 + measure 138 + constexpr 219；status calibrated 2 / comment_evidence 38 / uncalibrated 453；准入 measured 2 / derived 114 / legacy 377、new_or_changed 4；decision 430 / pipeline_support 63；px 规则 0，px 豁免 17）；px manifest **69 entries / legacy 55/55**，evidence `px_manifest_legacy=55/58`；`check_calibration_registry --strict-evidence`、`check_px_thresholds --strict`、`check_spec_counts`、`check_format` 通过。2026-12-30 新增 `V/bass/tokyo_flash`（Vaundy - 東京フラッシュ，6 张视频截图，dev-only；4/4、♩=98、2 升号；离线 measure dev-only smoke pass）；同批新增 `V/bass/nan_hai`（梁博《男孩》，4 张视频截图，dev-only；4/4、♩=70、5 降号；离线 measure dev-only smoke pass）。新增三单元为外部 PDF 600dpi 渲染的 dev-only smoke（piano `tempruyuan` 5 页、piano `dancing_line` 2 页、clarinet `viii_get_together` 2 页），各有 GP/MusicXML 复跑验证；完整 27+3 单元 E2E 结果以最新 report 为准。
- **2027-01-03 追加（TAB-only）**：P/bass 新增 `tu_ran_hao_xiang_ni`（Suddenly Miss You bass；3 页 JPEG 去简谱/水印 → TAB-only；truth=用户 GP7（75 小节 / 282 音 / 4 弦标准调弦 / 4/4 / ♩=70 / D 大调，sha256=d15e5a2c…）；expected skeleton 53 显示格（display_model=explicit 5 段；layout_pending）+ measure 由 truth 冻结（cells=53 / expanded=75 / notes=282 / bar_mismatch m58）；ready）。V 新增 `V/guitar/haruhikage_tab`、`V/guitar/tenshi_ni_fureta_yo_tab`（TAB-only，dev-only；`assessment/V/` 不入库）。现语料 P 28（18 ready / 10 dev-only）、V 11 本地（2 ready / 9 dev-only）；`check_units --strict` ready=20/dev-only=20；`make_expected.py --check` skeleton=17/measure=17/failed=0。规则「guitar/bass 只有 TAB 时默认 TAB 可读出时值」尚未实现：P 单元被行计划校验（`bass:tab*` 拒绝）与 P purify 5 线 staff 间距要求（`p_staff_spacing_unmeasurable`）阻塞，评估记 error/exit 3；两个 V 单元 dev smoke 也会失败。详见 `docs/reports/20270103_tab_only_guitar_units_and_duration_analysis.md` §7。
- **历史计数（2026-12-25 v0.5.1 + 补录三单元；2026-12-26 追加 3 个 clarinet dev-only；以下为当时快照，已过时）**：语料 P 27（`P/bass` 19 + `P/piano` 3（`parade`/`tempruyuan`/`dancing_line`）+ `P/guitar/plan_b` + `P/clarinet` 4（`viii_get_together` + 3 个外部 PDF 600dpi 渲染的 dev-only smoke：`swan_lake_waltz` 4 页 / `rosen_aus_dem_sueden` 9 页 / `schubert_symphony_no3` 12 页，均 `truth:null`、`instruments=clarinet:staff*`））、V 7（`V/bass` 6 + `V/piano/cut_your_rings`：视频截图 6 张 dev-only，无 truth）；C++ 8 套件 **17,332 assertions / 397 cases**（common 20/3、purify 1112/50、recognition 356/28、skeleton 901/62、measure 12533/120、assemble 1212/68、writers 399/25、cli 799/41）；pytest **115 passed**；`check_units.py --strict` ready=19/dev-only=15；`make_expected.py --check` skeleton=16/measure=16/failed=0；health **7/7**；C4 registry **490 条**（2026-12-25 合并后重建；measured 2 / derived 109 / legacy 379 / new_or_changed 0，px 规则 0，px legacy 58）。新增三单元为外部 PDF 600dpi 渲染的 dev-only smoke（piano `tempruyuan` 5 页、piano `dancing_line` 2 页、clarinet `viii_get_together` 2 页），各有 GP/MusicXML 复跑验证；完整 27+3 单元 E2E 结果以最新 report 为准。
- 历史（T31，2026-12-23）：`make_expected.py --check`：skeleton=16 / measure=16 / failed=0；`pytest` 104 passed（T30 后）；T21/T23 改动后 pytest 仍 104 passed。truth 当时 **5/5**（lead T21 最终：kletka/night_dancer/old_man_and_sea/staff_gallery/hanabi）；T21 `go_go_maniac` residual 27 条 `key_changes`（见 §3.5.1/plan §6）为已知噪声，不当作通过。
- `--help` 为运行器参数准绳；`AIAOMR_ASSESS_TMPDIR` 可覆盖临时根；旧一次性迁移/清理脚本已删除，迁移记录见 [assessment_migration.md](../archive/plan/assessment_migration.md)。

## 3. 评分流程

```
发现单元 -> 校验单元 -> 跑流水线（到指定层）-> 导出实际产物
        -> 逐层对比 truth/expected -> 聚合指标 -> 阈值判定 -> 报告
```

### 3.1 运行

```bash
.\.venv\Scripts\python.exe tools\assessment\run_assessment.py \
  --set assessment/P/bass --case night_dancer --until measure \
  --exe build\ninja\src\cli\aiaomr.exe --out build\tmp\... --review-root build\tmp\... --report build\tmp\...json
# 单曲直接跑 CLI：
aiaomr run --input assessment/P/bass/night_dancer/images --out out/... --class P --until <layer> \
  --dump --json --provider stub --stub-path <stub_dir>
```

- 选择单元：`--set assessment/P`（该类全部 instrument）、`--set assessment/P/piano`、`--set assessment/V/bass`，或 `--instrument bass`（逗号分隔，如 `bass,guitar`）；`--set` 与 `--instrument` 可叠加，`--case <unit_id>` 仍按 unit id 选中并可叠加过滤。manifest.instrument 与父目录不一致、未知 instrument 目录、重复 unit id 直接报数据错误（退出 2）；未知 `--set`/`--instrument` 取值报参数错误（退出 3）。
- `--until` 当前默认 `purify`，可选 `purify/skeleton/measure`；`measure`/staff 路径内部会跑到 CLI `write` 并产出 `.gp`，但 Python 侧不单独评 writers roundtrip/audit。
- 离线评估默认不触发 AI：`--provider stub`；设置 `AIAOMR_ASSESS_STUB_DIR` 时每单元传 `--class auto --provider stub --stub-path <root>/<unit.cls>` 并记 `recognition_auto_checked`，`class_match` 要求 `profile.class==unit.cls && provider=="stub"`；否则保持 class-hint 语义（不把 hint 当 recognition 覆盖）。真实 AI 仅手动/nightly `--provider deepseek` 并记成本。
- 正式输出可写 `out/assessment/<class>/<id>/`；`aiaomr_assess` 测试 dump 默认写 `build/tmp/aiaomr_assess_*` 并清理，report/review 写 `assessment/review/`（平铺）；每次 run 只增量替换本次选中的 `<class>/<unit>`，其它单元保留，根 `index.json` 合并历史与本次 report（`summary/gate_summary/exit_code` 按合并后的全部单元重算；`report.json/md` 仍为本次 run）。review 根受控（P0-1）：默认 `assessment/review`；`--review-root` 仅允许 `assessment/review` 自身/子目录或 `build/tmp` 严格子目录；非法参数期退出 3 且不删除；清理只删目标单元。
- `--until measure`：同时有 `manifest.staff_truth` 与 `expected/measure.json` 的单元（`P/bass/kletka`、`P/bass/night_dancer`、`P/bass/old_man_and_sea`、`V/bass/hanabi`）复用同一次 CLI：先按 staff truth 逐小节核对，再评 measure 硬门（含 `tab_slide_notes`）；两者都 pass 才 pass。默认再跑一次 CLI 比对 measure/rests dump hash（deterministic）；`--no-deterministic` 时该门 pending（不算通过）。仅 staff truth 的 `P/bass/staff_gallery` 只跑 staff 门。
- **性能快路径**：首次 CLI 按门选 `--dump-level`（measure 门用 `eval`=JSON+measure crop，纯 staff/JSON 可 `json`；旧 exe 无 eval 时回退 `core`）；`--review-level full`；deterministic 第二跑只 `json`、不带 `--review`。`AIAOMR_ASSESS_FULL=1` 回退 full。
- **eval dump 实测**（`build/tmp/output_perf2`；f6ff7d9）：core 209 文件/2.70 MB → eval 79 文件/1.92 MB；78 个共享文件逐字节相同，仅 `dump/purify/report.json` 因计时字段不同；`kletka` 3 轮约 3108→2496 ms（另一轮 run.finished 2833→2436 ms）；`dump_eval_check` kletka assessment pass；JSON/crop 校验不变。
- manifest 的 `stitch_domain` 两跑都传；report 记录实际值。
- report 每个 unit 带 `instrument`；`summary.by_instrument` / `gate_summary.by_instrument` 按 instrument 分组计数（`units/pass/fail/pending/error`，旧顶层计数字段不变；formal 下 `gate_summary.by_instrument` 按降级前 gate_status）。review 目录与 index 的 per-unit key 为 `(class, instrument, id)`，写入 `instrument`；review/out 路径仍为 `<root>/<class>/<unit>`（unit id 全局唯一，不改两段清理布局）。

### 3.2 逐层对比

| 层 | 实际产物 | 对比对象 | 指标 |
|---|---|---|---|
| recognition | `profile.json` | manifest class/instrument + 人工行序列 | class 准确率、行 kind/顺序准确率 |
| purify | 页面 PNG + `report.json` | `expected/purify/*.png` | 内容框 IoU、PSNR/SSIM、页数/顺序 |
| skeleton | `skeleton.json` + 裁片 | `expected/skeleton/skeleton.json` | 小节数、印刷号链、裁片 IoU |
| measure | `measures.json` | truth 音符级 + expected 逐拍 | note P/R/F1、逐小节全对率、abstain |
| staff | `staff.json` + 页级 review | `truth/staff_symbols_truth.json` | 符头 recall/precision、hollow、符干/横梁/符尾/临时记号 |
| writers | `.gp`（+ 可选 `.musicxml`）+ `roundtrip.json` | truth + audit | roundtrip、audit 0/0、note/tick 差异 |

staff truth 门（manifest `staff_truth.truth` 相对单元目录；`--until measure` 下逐小节核对）：

| 单元 | 符头/空心 | 符干/横梁/符尾计数 | 临时记号 |
|---|---|---|---|
| P/bass/staff_gallery | 硬门（648/24） | 硬门（599/255/42/62，逐小节） | 硬门（bars 1–88） |
| P/bass/kletka | 硬门（480/1） | 硬门（480/238/0/0） | 硬门（65 小节） |
| P/bass/night_dancer | 硬门（352/5） | 硬门（351/100/133/133） | 硬门（81 小节） |
| P/bass/old_man_and_sea | 硬门（111/0，truth_scope 17 格） | 硬门（111/55/0/0） | 硬门（17 格） |
| V/bass/hanabi | 硬门（303/19） | 硬门（303/105/35/35；bars 28/29/59/87/88/89 中间斜梁用 truth `counts` override） | 硬门（69 格） |

- 横梁/符尾 counts 由 beat 时值按 GP8 排版口径推导（复合拍附点四分成组、休止不打断同拍、tuplet numerator 单独成组；同音簇只画一个临时记号），不读检测器输出；truth `counts` 可显式覆盖，`counts_gated=false` 仅记录。
- `staff_tie_arcs`（**记录项**）：expected=truth 每小节 intra-bar tie（gallery 8 条：bars 53:1、56:2、57:2、58:1、59:2；跨小节不计）；actual=staff.json `connectors kind=tie` 两端在本格；旧 schema/truth 无 tie → pending，稳定后再开硬门。
- `staff_slur_arcs`（**记录项**）：truth 顶层 `slur_ranges`（`kind` 缺省/`slur`）；legato/hammer 不算独立 slur；只比较 truth 覆盖 bars；无 `slur_ranges` 的旧 truth → pending。当前 5 truth 均显式补字段（night 原 bar51 legato 已移 `slide_pairs`；old_man bar46 在 scope 外）。
- **legato/shift SlideTo（2026-12-21，硬门）**：truth `slide_pairs` 标 `{bar,from_beat,to_beat,from_string,from_fret,to_string,to_fret,kind:"legato_slide"|"shift_slide"}`；expected=每 bar intra-bar pair 数，actual=staff.json schema 6 `slide_pairs` 中 kind 匹配且 from/to head≥0；`staff_legato_slide_to`/`staff_shift_slide_to` 在 truth 有标注时 gate=true，act/exp、matched、diff bars 不符 → fail；无标注或无 schema 6 → pending。`single_slides` 仅记录；night bar11/51 已补 `shift_slide`；tenshi（V 本地）4 条 legato slide 通过，既有结构缺口不掩。
- `truth_marks`（**记录项**；2026-12-24 由旧键名统一重命名）：expected 取 `expected/measure.json` 的 slides/tie_in；actual 仅取 staff 检测（slides + connectors tie），不从 TAB 借数；2026-12-21 起 slide 按语义计（融合 `slide_pairs` 去重 + raw 单侧/同 head 斜线）；V 无 GP slides 只记录。
- 真实扫描单元 staff truth 由 `truth/*.gp` 经 alphaTab dump（displayValue）+ `expected/measure.json` 的 `source_measures` 生成（dev-only 脚本，结果冻结入库）；多谱表 `beats[].notes[].staff` 按 `skeleton.system.rows` staff 顺序、按行 `clef/lines` 换算；`crop_head_coverage` 同时检查 cell crop 与 staff 行 `rows[].box`。
- 匹配：note 按 `(measure,beat,string,fret,duration,rest)` 多重集（同拍多音集合）；小节号优先 `printed`、缺省 `index`，多小节休止按展开规则；坐标/图用容差（IoU/像素差/SSIM）；无 truth 只 smoke。

### 3.3 指标与阈值

默认门在 `assessment/thresholds.toml`（缺文件/坏 TOML/缺键/类型非法直接退出 2，不静默回退）：

| 指标 | 默认门 | 说明 |
|---|---|---|
| recognition row sequence / class | 1.00 | 顺序全对；错类 fail |
| skeleton measure count | 精确相等 | 对 truth/expected |
| measure note F1 | ≥0.95 | 有 truth 单元（`assessment/thresholds.toml [measure]`） |
| measure tab_slide_notes | P：expected>0 完全匹配、expected=0 零误报；V：记录 | `(cell,string,fret,slide)` 多重集；old_man_and_sea 硬门；V/bass/hanabi 有真实斜线但 GP truth 缺 slides（truth 缺口）只记录 |
| measure residual audit | 记录，不设硬门 | `audit.json` summary 的 uncovered_ratio_max / warnings；缺 → pending |
| measure measure-exact | 未实现 | 当前没有整小节全对率门；`thresholds.toml` 与代码均无此门 |
| staff symbols exact | 精确相等 | gallery 符头/空心/符干/横梁/符尾/临时记号（bars 60–66） |
| staff 符头位置容差 | `HEAD_TOLERANCE_PX=4.0` | 理想线位 vs 检测质心；deg≈30.5 偏移可达 ~3.4px，4px < 最小线距一半 6.5px |
| staff tie/slur arcs | 记录，不设硬门 | 见 §3.2；稳定后再开硬门 |
| staff legato/shift SlideTo | 硬门（truth 有 `slide_pairs`） | truth 无标注/旧 schema → pending；`single_slides` 记录 |
| staff crop head coverage | 记录，不设硬门 | truth 符头完整落在 cell crop 与该 staff 行裁片；缺失列 `crop_head_coverage.missing` |
| writers roundtrip / audit | true / pitch=0,bar=0 | 必须 |
| abstain rate | 记录，不设硬门 | 过高需人工看 |

`class_match`：未设 `AIAOMR_ASSESS_STUB_DIR` 只核对 class；设置时同时要求 `provider=="stub"` 与 `recognition_auto_checked`。聚合：类别 P/V/S 宏平均并报 note/measure 加权。**`pass` 的实际口径见 §3.4.1，不要读成六层全过**；dev-only smoke 当前也计入 `summary.pass`。

### 3.4 报告

- `report.json` 当前 `schema_version=2`，带 `metric_contract{version=1, report_schema_version=2}`；`report.md` 只列摘要/失败/跳过，详细 diff 链到 review。退出码：0 全 pass；1 有 fail **或有 gate pending**；2 工具/数据错误；3 参数错误。`summary`/`gate_summary` 保留 `pass` 总数，并拆 `truth_units/truth_pass/dev_smoke_units/dev_smoke_pass`（truth 单元含缺 expected 退回 purify smoke 的单元；dev-only smoke 无 truth）；C6 groups 增加 `dev_only:true/false`。pending 分流：每单元 `pending` 只放 gate pending（决定 `status=pending`/退出码 1），`informational_pending` 放记录项/备注（不影响 status/退出码）；report 顶层 `pending_reasons` / `informational_pending`，`summary.informational_pending_units`；`report.md` 顶部列 gate pending 原因，并分别渲染 `gate pending` 与 `informational pending` 节；失败项在无 fail 但仍有 pending/error/status=fail 时不再写“全部硬门通过”，按真实状态措辞。
- `--formal`（C5）：仅当产出最终 `.gp`（报告字段 `final_gp`，review 检查 `review_final_gp`）且 CLI exit 0 才记 pass；`gate_status=pass` 但缺 `final_gp` 或 exit≠0（如无 `.gp` 的 purify-only）同样不计 formal pass → `status=fail` + `formal_failure` 文本，`gate_status` 与（本已为空的）`degraded[]` 保留；gate fail/pending 只有在有 `.gp` 且 exit 0 时才降级，原失败/pending 进 `degraded[]`/warnings，无 `.gp` 或非 0 不降级并写 `formal_failure`。runner 未捕获异常 → `status="error"`（退出 2），不丢单元；review `index.json` 增量合并已有单元与本次 report，写失败记 `index_error` 返回 2。
- 阈值来自 `thresholds.toml [measure]`，缺/坏 fail loud。`truth_scope` 外新弹响输出 `out_of_scope`/`out_of_scope_notes`；`truth_scope.kind=full` 才计入 fabrication，`printed_range` 只记录（如 old_man）。deterministic 比较 measure.json，并在两跑均有 rests.json 时比 rests hash。
- C6 契约：`metric_contract` 含 `units/groups/summary/verdict/definitions`，`verdict` 分 formal/gate/degraded；每单元固定字段 `note_f1`、`abstain`、`lossy`、`strict`、`warnings_per_page`、`checks`（trace 规则预算：attempts/hits/budget_per_page/status/by_rule）、`calibration`（10 等宽分箱 ECE）、`structure`（`tie` retention、`time_signature`、`measure_count`、`printed_chain`、`multirest`、`rests`、`durations`）。缺证据 → N/A+reason，不写 0；只增字段不改判定/阈值。
- 0/0 无样本指标：`status="N/A"`、`value` 省略/None + reason，不给 1.0/pass，也不进 fail/pending——`rest_glyph_f1`、`rest_cell_exact`、`rest_coverage`、`rest_tab_clear`（无输出休止）、`structure_f1`（无确认 P0 marks）、`crop_head_coverage`/`head_recall`（无 truth 符头）、`tab_note_f1`（actual/expected 新弹响均 0）、`measure_coverage`/`tab_column_order_ok`/`abstain_rate`（无 expected 显示格）；C6 `checks` attempts=0 也记 N/A。零误报门（`rest_fabrication`、`whole_half_confusion`、`tab_slide_notes` expected=0 须 0 误报、SlideTo truth 覆盖时 expected=0 须零多报）语义保持不变；`rest_tab_clear` 有输出休止但列无法验证时记 pending（limitation 明言不算通过）。
- C6 `checks` 先取带结构化 `attempts/hits` 的字段（`unit.checks` 混有 purify 页门字段时跳过 → `measure.checks` → `unit.trace.checks`），否则从 `out_dir`/`review_dir` 的 `decision_trace` 兜底；attempts=0 记 N/A，不把 0/0 当 available。C6 `structure` 中 `tie` retention = (expected_ties − dropped)/expected_ties（dropped 取 `write.lossy_reasons` 的 `tie_dropped`，不把检测侧 tie 当保留证明）；`time_signature` 只读 skeleton/review 回填对比 expected；`measure_count` = Σmulti_rest_count；`printed_chain`/`multirest` 逐格 matched/total；`rests` 与 `durations` 只读回填；`status=pass` 仅当 `incomplete_beats=0` 且无 duration lossy。`source` 优先 `unit.source`，否则只读 manifest；`split` 用 core.splits 单源；`domain` 由 class/checks/stitch_domain/purify warnings 判定。
- `report.md` 含 C6 总览（gate/formal/lossy/strict 同框）、结构门、休止/时值、分组（来源/域/split/unit/dev）与口径；缺字段 N/A；单项总表不代表全过。`report.notes` 按 `--until` 选择（`purify`/`skeleton`/`measure`），purify 不贴 measure/staff 文案。C6 测试在 `python/aiaomr_assess/tests/test_report_c6.py`。

### 3.4.1 报告读法（2026-12-29 审计）

- `status=pass` 只表示**当前 `--until` 模式下已实现的门**通过，不等于六层全过：`measure` 模式不跑 skeleton 语义、recognition 行序列、purify 像素、writers roundtrip/audit；`summary` 的 `pass` 总数包含 dev-only smoke，报告顶部另列 `truth_pass/truth_units` 与 `dev_smoke_pass/dev_smoke_units`，C6 groups 按 `dev_only` 分组。
- `pending` 分两套：`unit.pending`/`status=pending`/退出码 1 只对应 gate pending（未接线/证据缺失/被 `--no-deterministic` 跳过，不算通过）；`unit.informational_pending` 是记录项/备注（如 V slide 说明、skeleton `printed_coverage`/`crop_ok.header_clipped`、记录指标 observed=pending），不影响 status/退出码，报告单列一节。顶部“pending 原因”只列 gate pending；失败项在无 fail 但有 pending 时写“无硬门失败；但存在 gate pending”，不再写“全部硬门通过”。
- `--formal` 的 pass 是降级后的交付状态：必须同时有 `.gp` 且 CLI exit 0；gate fail/pending 在有 `.gp` 且 exit 0 时才降级进 `degraded[]`。`gate_status=pass` 但缺 `.gp`/exit≠0（如 purify-only）不计 formal pass，记 `status=fail` + `formal_failure`，保留 `gate_status`/`degraded`。读正式结论必须同时看 `gate_summary`/`degraded`/`formal_failure`。
- `strict` 默认是反事实推断（`lossy=false` 且 `final_gp` 且 `exit=0`），不是实际 `--strict` 运行；无 write 的单元不进分母。报告表格对推断项写 `pass*`/`fail*`，顶部汇总写 `inferred=N/M`；`write.strict=true` 的实际运行不加星。
- 0/0 指标（无 expected 休止时的 `rest_glyph_f1`/`rest_cell_exact`/`rest_coverage`、无确认 P0 marks 时的 `structure_f1`、无 truth 符头时的 `crop_head_coverage`/`head_recall` 等）记 `N/A`（无 value，不计 pass/fail/pending），读作“无样本”，不是“已验证”；零误报计数门语义不变。
- `truth` 可能是 `.gp` 或 `.json`；`expected` 是从 truth 自动转写的回归冻结物，不是独立人工真相；`truth_conflicts`/`counts` override 会改期望，需看证据。`expected/measure.json` 的 `expected_version`、`frozen_at`、`truth_sha256`、`change_reason` 记录冻结版本/时间/truth 文件哈希/变更理由；`truth_sha256` 存在时 `make_expected --check` 会校验与当前 truth 文件一致。

### 3.5 重新冻结 expected

1. 跑目标层 `--dump` 导出；2. 人工看 `dump/` 确认无回归；3. `python tools/assessment/make_expected.py --freeze-measure --reason "<变更理由>" [--unit <id>]` 写 `expected/measure.json`（`--reason` 必填；skeleton 不自动改写，人工更新后可 `--check` 对账）；4. 每次冻结 `expected_version` +1、写真实 `frozen_at`、truth 文件 `truth_sha256` 与 `change_reason`；5. 仅补溯源字段用 `--backfill-trace --reason "..."`（只改四字段，回填前按 truth 对账）；6. 未经人工确认不得自动覆盖 expected。

### 3.5.1 签名子项与 per-track/staff expected（T03/T30，2026-12-23）

 - **T03 签名子项**（`python/aiaomr_assess/report/report_c6.py` 的 `clef_ok/key_ok/time_ok` 及
  `clef_changes/key_changes` 明细）：`clef_ok` 比较逐 staff/track 有效谱号 + 全部
  `clef_changes`；`key_ok` 比较逐 staff/track 写谱 key 的 `fifths` + 全部 `key_changes`
  （`key unknown` 不视为 0，`major` 只冻结 truth 不参与准确率）；`time_ok` 比较 shared
  的全量 `time_signatures`；`clef_changes`/`key_changes` 明细为 record-only（不一致时
   对应 `clef_ok`/`key_ok` fail）。旧 `clef_key_time_ok` 仍为 P 硬门、V 只记录。
 - **当前 Python 比较口径（2026-12-29 精简后）**：评分只读 canonical `meta.tracks`；
   dump 缺 tracks → `clef_ok`/`key_ok` pending（不静默通过）；旧全局 meta 与扁平
   `meta.staves` 不再兼容（C++ dump 保留的旧全局字段只作输出兼容，不参与评分）。
- **T30 expected/truth 迁移**：16 个单元的 `expected/skeleton.json` 从旧全局 meta 迁为
  per-track/staff `meta.tracks=[{track,staves:[{staff,clef,key,clef_changes,
  key_changes}]}]`（shared `time_signatures` 留顶层）；旧全局字段删除，manifest sha256
  刷新（`expected_version` 仍 1）。`key_changes` 清理为纯 change（m1 初始声明不算）；
  `go_go_maniac` 9→8，其余 11 个仅 m1 的单元 1→0。`validate_expected` 调
  `signature_meta.validate_expected_signature_meta` 全量核 key（初值/变化多重集/顺序/重复/
  冗余/unknown/major）与 shared time；clef_changes 做结构/语义校验（truth 当前无逐小节
  clef changes，缺口显式）；多 track scope 但 truth 仅 track 0 时显式报错（`truth.py`
  增 `track_count/track_names` 只读元信息，不扩 truth 数据）。
- 判定边界：`night_dancer` 的 m73/m76 与 `tenshi` 的 m34/38/... 额外 `key_changes` 为
  检测端多报（truth 全曲同调），由 T21 修检测；expected/truth 不据此改脏。当前 truth 5/5
  仍以 bass 目标链为准；多轨真实 truth 未就绪（缺口显式）。
- T21 最终：night_dancer/tenshi `key_changes=[]` 已与 truth 一致；go_go_maniac 的“首音
  临时号不进调号”守门实测使初始调号从 -4 变 +2、key_changes 27→18 且破坏合成测试，已回退；
  当前 go_go 初始 -4、残留 **27 条** `key_changes`（含 -5/-3/+3 假读与显示格索引偏移；
  truth 8 条真实换调），作为已知 gap 保留；无调号印刷保持 unknown 不推断 C/Am；p12
  system4 4♭读数可能只到 -1（非 truth 硬门）。T23 生效 meta (`meta.tracks`) 与 T30
  expected 对齐口径（`meta.tracks` 初始=首个已知值；canonical `Staff` 初始=首物理小节
  生效值，leading unknown 时故意不同，T03 对账 skeleton dump）。
- 验证（T30）：pytest 104 passed；`make_expected.py --check` skeleton=16/measure=16/failed=0；
  expected 迁移单测 `test_expected_tracks.py` 6 例。详见
  `docs/archive/reports/20261223_t30_expected_truth.md`。

## 4. 人工审核

- 图片标注语法/标签/颜色/JSON 字段见 [review_image_spec.md](../spec/review_image_spec.md)；CLI 发布、V 行重排与检查表见 [manual_review_spec.md](../spec/manual_review_spec.md)。
- 每单元至少留一份可复现命令；`notes.md` 记已知回归/争议样本。
- `--dump` 原始中间图；`--review` 标注图（仅供人看，不参与评分/golden，画的是检测器输出而非 truth）：purify 页/接缝、skeleton 小节框/签名字形、staff 符号、measure 框与 TAB/休止读数；路径 `assessment/review/<class>/<id>/`（单曲 `.../single/<song>/`），图/md 在根、JSON 在 `json/`；该目录已 gitignore。当前 purify review 只有 seam，P 无接缝时无标注。
- 抽查标准：框不错位、裁片不切字、接缝不切音符、abstain 有原因；truth 只用于评分，不参与 prompt/参数调；调参只能用 dev split。

## 5. CI 与范围

- PR：`check_units` + 小样本 P smoke（离线 stub，<5 min）；nightly：全部 assessment（离线）+ 报告，真实 AI 单独 job（成本受控）。
- 缺 truth/图片标 `incomplete`，不得 skip 当通过；release 前清零或白名单。评分器自身有 pytest（故意破坏候选须被抓）。

## 6. 当前状态摘要（C4 / C3 / B1 / P0）

> 本节是 2026-12-22～25 的阶段快照（C4/C3/B1/P0 的当时数字），保留作历史；**当前计数（C4 493 条、C++ 494/116,192、pytest 150/1、语料 P 27/V 9 等）以 §2 为准**。

### 6.1 C4（registry 449，2026-12-22 最终；2026-12-24 重建后 494 条、2026-12-25 按当前工作树重建后 493 条；2026-12-29 当前 492 条见 §2）

- registry **449 条**（skeleton 114 + measure 136 + constexpr 199）；证据分层 measured 2 / derived 67 / legacy 380；raw calibrated 2 / comment_only 31 / uncalibrated 416。admission 预算（`--freeze` 后）：uncalibrated 363 / comment_only 17 / unmeasured 380 / owner 379 / selection 379 / px_rules 0 / px_exemptions 18 / px_manifest_legacy 58 / rules_total 449。
- 当前 B1 共 **16 条 new/changed**（3 个 head proposal `kProposal*` + 9 个 rest 门：长休止 quarter/eighth 共享 verify `.85/.775/.873`（无 eighth 专属）+ 16/32 short `.90/.66/.80` + 4 个 head 改值），全为 derivation、**非 measured**；`kSolidNccMin=.72`/`kHollowNccMin=.55` 仍 legacy。2026-12-22 快照：C4 `--strict-evidence` PASS、`check_px_thresholds --strict` PASS（73/73、legacy 58/58）；2026-12-24 迁移后健康门现状见 §2 与 AGENTS §1。
- 规则：新/改 default/unit 须 measured 分布（`{p25,median,n_pos,n_neg}`；改值须 `applies_to_default`）或显式 derivation（unit∈deg/deg²/ratio/score/count）+ owner + selection_method；comment_only/uncalibrated 不得作新默认门；calibrated 不得回退；预算/px 只减不增；`derivation` 只校验存在/单位/owner/selection，不验证语义。
- 命令：`.\.venv\Scripts\python.exe tools\calibration_registry.py --build`（不得手改生成物）→ `tools/check_calibration_registry.py --strict-evidence` → `tools/calibration_evidence.py --freeze` → 再 strict → `tools/check_px_thresholds.py --strict`。详见 [calibration_registry.md](../spec/calibration_registry.md)、[threshold_policy.md](threshold_policy.md)。

### 6.2 C3（dev 回归）

- 旧最终 exe `6e0b32b5…`（2026-12-17）C3 109/109、多尺度 full 156/156 中仅余 2 个低 DPI 格（历史基线；本次未重跑/不等待）。
- B1 当前：C3 core **65/66 pass**（66 runs、crashes 0、gate_failures 1、exe_stable=True；仅 `old_man_and_sea/rot-0_scale-0.70` 的 `tab_slide_notes`，经 B0 6357acc 同输入确认是 6357acc 前既有、非 B1）；C3 full **pre-eighth-fix 152/156**（4 fail = hanabi dpi-150_scale-0.70 & dpi-200_scale-0.70 两个旧低 DPI + old_man 既有 + hanabi `dpi-150_scale-1.40` B1 回归；B0 同输入 .9524/.90 pass、B1 .8421/.70 fail）。
- task-36/39 后：长休止 quarter/eighth **共享 verify `.85/.775/.873`**（task-39 删除 eighth 专属门/2 常量）；目标条件恢复 **.9524/.90**（与 B0 同值）；hanabi **full 34/36**（仅 2 旧低 DPI 0.70）；**P_extra 84（P_rotate36 + P_jpeg24 + P_contrast24）0 变化/1 gate fail（old_man 既有）**；core 65/66；9 单元 kind 0 变化；quarter 0 新 FP；合并覆盖 135/156 runs，3 个 fail 均既有（old_man + 2 旧低 DPI）；余 21 个无门 da_shi V 条件未重跑。C3 仅 dev 回归、不宣称泛化。证据：`build/tmp/rest_design/shared_gate/README.md`、`build/tmp/b0_dpi/report_b0_dpi.md`、`build/tmp/b1_c3_full_fixed/compare_full.md`、`p_extra_after_eighth/compare_p_extra.md`、`build/tmp/b0_c3/README.md`。

### 6.3 B1（2026-12-22，已提交 fc8f084/897e69e + e89adfb + b557ab6 + f6ff7d9 等）

- 摘要：head BLSME 6 原型（3 proposal + 6 verifier，资产 `kHeadClassFrames`，`solid_enough` 空/低墨拒绝）；rest BLSME 11 原型（4 proposal + 7 verifier-only，**9 门**：长休止 quarter/eighth 共享 verify `.85/.775/.873`（无 eighth 专属）+ 16/32 short `.90/.66/.80`；整字形、无 hook 派生）；删除旧合成椭圆/环、`compact_templates`、旧 rest 9 门与 `extra_hook_gate`。
- 代码/数据：生产逻辑 **−116**（head −24、rest **−103**、CLI dump-level `eval` **+11**；rest 在 task-39 后由 −98→−103）；数据 inc 未变（head 56 行/14,163 B；rest 50 行/14,195 B，当前树）；tests +81（新增 CLI review_publish_test）。
- 验证：8 个 C++ 测试套件 **252 cases/14,131 assertions**（HEAD 复跑）、health 7/7、5 truth pass（heads 1894/1894、hollow 49/49、counts 0、tab/rest F1 1.0）、pytest 82 passed；C4 449；C3 见 §6.2。B1 的 C3/truth 测量 exe 为 21:31 `DB753B88…`；其后 `7c9ebf1`/`7806734`/`02e4661` 三个 purify/skeleton 提交未重跑 C3/truth。
- 已知风险：16 条全为 derivation 非 measured（short `.90` 与长休止 `.775/.873` 来自 C3 dev 回归分离观测，有过拟合/窄区间风险：eighth margin .0026/.0021）；plan_b **rest_f1 .5239→.5249、exact .2985→.306**（+1 TP 8th / +2 FP 8th；fab 70→72；仍 fail）；seiza/eternal/moujiki 不变；C3 余 21 个 da_shi ungated 条件未重跑、da_shi 其余条件未对 B0 全核；16/32 truth/对齐问题仍在（plan_b 无 B0 dump，无合法检测修复）；未改 archive/truth/原图。详见 [B1 结果](../archive/reports/20261222_blsme_b1_result.md)、[shared_gate README](../../build/tmp/rest_design/shared_gate/README.md)。

### 6.4 P0 评估修正（task-32，2026-12-22）

- 审计 [rest truth 冲突](../archive/reports/20261222_rest_truth_conflicts.md)：旧 `expected_rest_cells` 只按 tuplet/grace 缩放后的 `duration_ticks` 取基类型，把 nominal 16th/8th 误标 32nd/16th；图/truth nominal duration/B1 检测一致，不是 B1 回归。修复：`measure_truth_load.py` 保留 nominal `duration`；`rests_dump.py` 加 `DURATION_TO_KIND`/`nominal_kind_from_duration`；`expected_rest_cells` 优先 nominal（full-bar 仍按 ticks/拍号，旧 expected 无 duration 回退 ticks）；5 个受影响 P 单元 expected 仅新增 duration（5,798 beat），未改 truth/检测器；6 例新回归测试（pytest 82）。
- 复评（B1 fixed exe `91A79BE0…`，old vs new expected）：无新增 fail gate；5 truth 全 pass；**moujiki_natsu fail→PASS**（rest_f1 .9555→.9960、exact .9524→.9905、fab 5→0）；seiza rest gates 清（rest_f1 .9924→1.0、fab 1→0；余 slide/fab/rest_tab_clear）；plan_b rest_f1 .4966→.5239（whole 0/62 等另案）；aitsura .2000→.1905（既有对齐问题）；doukoukai 不变。证据：[rest_truth_fix README](../../build/tmp/rest_truth_fix/README.md)、`comparison.md`。

### 6.5 旧阶段与历史 harness（已删除，不再参与当前 gate）

- V 审核清理/cut-plan/preserve、旧 C4/PX 演进、RESCUE/DE-RESCUE、旧 audit+stitch harness/holdout 的逐条日志已就地删除；当前结论已并入 §3.2（slides/slur/tie 硬门）、§6.1（C4）与 §6.3–6.4（B1/P0）；旧原文见 git 历史。
- 旧 holdout 流程已废止：无 holdout 准入门，`HOLDOUT_UNITS` 仅作 `core.splits` 分组；`python/aiaomr_assess/harness/` 与 audit/stitch truth loader 已删除；C1 只扩充测试集。

## 7. P 语料摘要（2026-12-21 bass谱.zip 归档；历史）

> 以下为 2026-12-21 当时状态（当时 P 单元平铺）；当时 P 21 个（`P/bass` 19 + `P/piano/parade` + `P/guitar/plan_b`），现行计数见 §2。

- 来源：`bass谱.zip`（13 GP + 10 PDF，sha256 `F468DDFDB640B27FECDFBD2D55B51CBC5FF33E325A351A2113292E9203A1AA16`）；归档 `assessment/P/`（现按 `P/bass` 等 instrument 分层）与 `assessment/_unpaired_gp/`，未改 truth/门/阈值。新增 **14 个 P**（11 ready + 3 dev-only）+ 2 unpaired。
- truth：`truth/<id>.json` 为 alphaTab bass 轨（plan_b 为 track0 guitar）；`truth/<id>.gp` 为仅结构 GP7 stub（小节/拍号/调号/tempo/tuning、空小节；2026-12-24 由旧二进制 stub 经 alphaTab 导出，供 skeleton/GP7 loader；`manifest.truth.type` 为 `json` 或 `gp`）；`display_model` 用 `explicit_runs` 表示 multi-rest（black_shout、yuushinron 为 explicit；其余逐小节；3 个 dev-only 仅记录）。GP-only synthetic 4 个（go_go_maniac/aitsura/yuushinron/plan_b）由 alphaTab 渲染，与 truth 同源、非独立泛化证据。moujiki_natsu bars 132–135 按 PDF 修正 truth；详见 [truth 报告](../../build/tmp/bass_import/staged/gp_truth_report.md)。

| 新 ready 单元 | 材料 | truth | 当前状态（P0 新 expected 后，task-32） |
|---|---|---|---|
| eternal_flame | GP+PDF 6p | 129 bars/727 notes | fail：slide + rest_glyph/exact（whole 漏 8） |
| black_shout | GP+PDF 5p | 189/832 | fail：pickup 偏移 + 末页尺度/ink/multi-rest，多门 |
| moujiki_natsu | GP+PDF 5p | 156/574 | **PASS**（P0 后 rest_f1 .9960、fab 0；余 cell156 whole 不匹配不影响门） |
| parade_yorushika | GP+PDF 6p | 138/551 | fail：仅 tab_slide_notes（rest 1.0） |
| doukoukai | GP+PDF 7p | 136/906 | fail：note/slide/fab/coverage/rest/crop/whole_half |
| tenkyuu | GP+PDF 9p | 215/1158 | fail：slide、coverage/crop（skeleton 少 2 格）、rest |
| seiza_ni_naretara | GP+PDF 5p | 131/953 | fail：slide、fab=2、rest_tab_clear=11（rest gates 已清） |
| go_go_maniac（synth） | GP only 10p | 254/1230 | fail：note/slide/fab/coverage/crop/rest |
| aitsura_zenin_dousoukai（synth） | GP only 7p | 136/874 | fail：synthetic barline/印号/对齐崩；rest .1905 |
| yuushinron（synth） | GP only 5p | 146/651 | fail：synthetic barline/multirest/印号 |
| plan_b（synth guitar） | GP only 16p | 232/2226 | fail：6 弦 clef/印号/dead/grace/whole；rest .5249（shared-gate 后） |

- 3 个 PDF-only dev-only（fire_bird、ishizue_no_kakan、sore_de_boku_wa_ongaku_o_yameta，truth=null）smoke 3/3 pass；`_unpaired_gp/`：moujiki_natsu_alt（指法变体，仅比对）、kimi_wa_bara（GPIF 加密，无 truth/图，不伪造）。
- 基线结论：旧 B0（`build/tmp/bass_import/eval_report.md`）11 个新 ready 全 FAIL；P0 新 expected 后 **1 pass（moujiki_natsu）/10 fail**；旧 P 5 truth 仍 pass；`slur_tie_slide_stress` 仍既有一项 purify fail；dev-only 3/3 pass。旧报告：`eval_report.md`、`eval/final_table.md`、`eval/diag.json`；P0 新复评：`build/tmp/rest_truth_fix/comparison.md`。
- 失败主因（诊断，不改门/truth 迁就）：slide 召回/方向最大单门（10/11）；skeleton cell/bar 对齐与 multi-rest/印号/尾页截断（black_shout、aitsura、yuushinron、plan_b、go_go、doukoukai、tenkyuu）；whole-rest 漏检和 rest_tab_clear；dead note(X)/grace 漏检；合成渲染仅作 baseline。black_shout 的 PDF 未编号 pickup 与 GP 空 anacrusis 的收录策略未定；plan_b 仍 whole 0/62、cell166/167 一格对齐；seiza cell21 raw ticks/duration 不一致（truth 采集侧另核）。
- 限制：新 P 无 `staff_truth`/writers 回写评分；`expected/skeleton.json` 新单元 `layout_pending=true`（布局未冻结）；`expected/measure.json` 的 `frozen_at` 沿用构建固定值；tenkyuu/seiza 的 mid-piece 拍号/tempo 只在 truth/structure 记录，不硬门。证据/生成脚本未入库（`build/tmp/bass_import/`；`eval_report.md`、`staged/gp_truth_report.md`）。
- **plan_b / target=bass 已知缺口（T31/CP3）**：`plan_b` 是 ready P 中唯一的 guitar 目标谱（treble 谱号 staff + TAB；T30 expected `track="guitar"`）；T15 目标规则锁定 **bass 目标**（无 TAB 时唯一 bass / 有 TAB 时上方最近 kept staff 须 bass 或省略），故当前产品链对 plan_b 报 `target_unknown`（非 bass 目标 `target_not_bass`），不能作为 CP3 target-bass 通过样本。expected/truth 保持不变、不隐藏；若需支持 guitar 目标，需另行评审“显式 `*` 非 bass 目标 / legacy guitar target”规则，不在本轮暗中放宽。
- **T25 双谱表写出与 T20 结构修复（CP4 后续；历史：旧二进制 writer 已于 2026-12-24 迁移删除）**：T20 起高谱号带 treble soft-NCC 即使在 F
  路径返回 bass 时也复检并覆盖假 bass（无新阈值/constexpr）；Hello 逐行 vocal/trumpet/
  alto/keys-top/piano-top=treble、trombone/keys-bottom/piano-bottom/bass=bass，**guitar
  treble-8 仍为 bass（已知 gap）**。T25 起 keys/piano 非 TAB 2-staff 轨可写为旧二进制双谱表
  （每轨恰 2 staff、上 treble+下 bass、`string_count=0`；`clef_transpose` 0/12，
  voice1=staff0/voice2=staff1；TAB 多谱表/>2 staff/谱号顺序不符仍 `E_WRITE`；单谱表
  字节不变；golden 1732B `08c32b7f…`）。Hello `--write-tracks "keys,bass"` exit0 → 2 轨
  1930B（`00f8d768…`），但**内容仅部分读出**：m1 whole-rest 1920 残差、m3–8 `%` 反复
  未展开为空、4 处 duration_sum_mismatch/gap、6 处 empty_measure lossy；不是 truth/
  准确率通过。p12 旋转页 20 measures 2 tracks **2812B**（非 truth；key unknown 16）。
  **未验证**：当时旧二进制真实客户端的大谱表渲染/归属、voice1=staff0/voice2=staff1 假设、
  真实钢琴双谱表跨 staff 读取；不得写成已通过。详见
  `docs/archive/reports/20261223_t25_writer_twostaff.md`（lead 撰写）。**2026-12-24 迁移后**：
  GP7 writer（`write_gp7`）支持多轨/双谱表（同一 Track 两个 Staff；TAB 轨 String/Fret、
  非 TAB pitched-only），MusicXML 4.0 亦支持双谱表；上述旧二进制 golden 不再适用。
- P0 修复后剩余：aitsura cell120 nominal 8th×2 vs actual 16th×2（既有对齐/识别）、doukoukai cell120 1 格对齐、plan_b whole 0/62、seiza tab_slide_notes/rest_tab_clear、black_shout pickup；均非 B1 检测器问题。

## 8. 相关文档

- [B1 结果](../archive/reports/20261222_blsme_b1_result.md) · [rest truth 冲突审计](../archive/reports/20261222_rest_truth_conflicts.md) · [B1 验证记录](../../build/tmp/b1_final_verify/README_t30.md) · [B0/C3 归因](../../build/tmp/b0_c3/README.md)
- [C4 registry 清单](../spec/calibration_registry.md) · [threshold_policy.md](threshold_policy.md) · [measure_spec.md](../spec/measure_spec.md) · [measure_parameters.md](../spec/measure_parameters.md) · [module_contracts.md](module_contracts.md)
- [P eval report](../../build/tmp/bass_import/eval_report.md) · [P truth 报告](../../build/tmp/bass_import/staged/gp_truth_report.md) · [P0 复评](../../build/tmp/rest_truth_fix/README.md) · [review_image_spec.md](../spec/review_image_spec.md) · [manual_review_spec.md](../spec/manual_review_spec.md) · [assessment_migration.md](../archive/plan/assessment_migration.md)
