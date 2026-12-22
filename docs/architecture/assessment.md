# assessment — 测试单元与评分设计

> 状态：Draft v0.1（2026-11-12）。上级架构见 [outline.md](outline.md) §1.7；迁移步骤见
> [plan/assessment_migration.md](../archive/plan/assessment_migration.md)。本文件定义 assessment 单元、脚本与评分流程。

## 0. 目标

- 用**固定语料 + truth + 冻结 expected**验证六层流水线的行为，防止回归。
- 支持逐层评分：recognition、purify、skeleton、measure、writers 都能单独看结果。
- 支持人工审核：每个阶段都能导出中间图/JSON，人能快速判断“哪一层错了”。
- 所有路径/文件名用 ASCII；中文曲名只放 `manifest.json` 的显示名字段。
- V 类语料（视频截图）不入库：`assessment/V/` 已被 `.gitignore` 排除，只在本机评估，仓库不发布其图片与 truth。

> 环境边界：产品 `aiaomr.exe` 是纯 C++，不需要 Python、`.venv` 或 PyGuitarPro。本文所有
> assessment 命令必须用 `.\.venv\Scripts\python.exe`；PyGuitarPro 只用于读取 truth `.gp5`
> 的 dev oracle。用系统 `python` 会在 truth 读取时报缺少 `guitarpro`。

## 1. 一个完整的 assessment 单元

一个单元 = 一首曲子、一个输入类别下的一个目录：

```
assessment/<P|V|S>/<song_ascii>/
  manifest.json
  images/                   # 必需：输入图，按文件名排序
  truth/
    <song_ascii>.gp5        # 必需：真值（或 truth/truth.json）
  expected/                 # 可选：冻结的逐层期望
    manifest.json           # expected 文件 sha256 清单
    recognition/profile.json
    purify/page_001.png
    skeleton/skeleton.json
    measure/measures.json
  notes.md                  # 可选：人工说明/已知回归
```

### 1.1 必需与可选

| 项 | 必需 | 说明 |
|---|---|---|
| `manifest.json` | 是 | 单元元数据、class、truth 路径、评测范围 |
| `images/` | 是 | 至少 1 张；多页/多帧按自然序编号 |
| `truth/` | 是（有 truth 的曲子） | `.gp5` 或 `truth.json`；无 truth 的只能当 dev case |
| `expected/` | 否 | 没有就只做 smoke/端到端；有则做逐层回归 |
| `notes.md` | 否 | 已知问题、人工审核记录、来源说明 |

`notes.md` 不是必填，也不自动生成；只在有已知回归/人工结论时手写，不要复制 manifest 已有字段或绝对路径。

无 truth 的单元可以存在，但必须 `manifest.json` 标 `"truth": null`，评分时标 `incomplete`，不计准确率。

### 1.2 manifest.json

```json
{
  "schema_version": 1,
  "id": "night_dancer",
  "display_name": "NIGHT DANCER",
  "class": "P",
  "instrument": "bass",
  "strings": 4,
  "source": {
    "kind": "scan|video_screenshot|scroll_long_image|synthetic",
    "origin_name": "NIGHT DANCER",
    "license": "internal-only",
    "notes": ""
  },
  "images": ["images/page_001.png", "images/page_002.png"],
  "truth": {"type": "gp5", "path": "truth/night_dancer.gp5"},
  "eval_scope": {
    "layers": ["recognition", "purify", "skeleton", "measure", "writers"],
    "metrics": ["class", "rows", "measure_count", "note_f1", "audit"]
  },
  "expected_version": 1,
  "notes": "显示名可用中文；路径必须 ASCII"
}
```

规则：

- `id` / 目录名匹配 `^[a-z][a-z0-9_]*$`；禁止空格、中文、日文、特殊符号。
- `display_name` 可中文；所有文件/目录仍用 ASCII。
- `source.origin_name` 必填，放**来源中的真实标题（UTF-8）**，可中文/日文，例如 `老人与海`、`打上花火`；
  它只用于追溯与报告显示，不参与路径拼接。目录/id 仍必须是 ASCII。
- `class ∈ {P,V,S}`；与所在父目录**大小写完全一致**（固定大写 P/V/S）；Linux 大小写敏感，
  脚本禁止把目录名归一成小写，也禁止再建 `assessment/p`、`assessment/v`、`assessment/s`。
- `strings` 可选，4..12；缺省时从 truth 的 tuning 长度推断。bass 可能是 5/6 弦，guitar 可能是 7/8 弦，
  不能写死 4 或 6。
- `truth` 为 `null` 时 `eval_scope` 只能包含 smoke 指标。
- `rows`（可选）：单个小节的垂直结构，取值 `staff|tab|number` 的有序列表（≤8）；assessment 跑 CLI 时原样传 `--rows`。
  用于没有 AI、结构又非默认 staff+tab 的 dev-only 单元（如 `P/parade` 的 `["staff","staff"]`）。
- `stitch_domain`（可选）：purify 拼接域，取值 `scan|ordered_sequence|video_row`；assessment 有值就
  原样传 CLI `--stitch-domain`，缺省不传（保持旧行为）。行模式视频（如 `V/da_shi_sui_xiong_kou`）
  必须显式 `video_row`，否则回退旧路径会导致 systems/measures 退化；按帧序拼页的 V 用
  `ordered_sequence`，P 扫描可省略（默认行为）。未知值视为数据错误（退出码 2）。
- `expected_version` 每次重新冻结 expected 时递增。

### 1.3 单元验收（check unit）

一个单元进入评测前必须通过：

1. `manifest.json` 存在、符合 `schemas/assessment/manifest.schema.json`（手维护 schema；当前无
   自动校验器，`check_units.py` 只执行必需键/`rows`/images/truth 等可执行子集）、`class` 与目录一致；
2. 每个 `images[]` 路径存在、可解码、尺寸记录一致；
3. `truth` 路径存在；`.gp5` 魔数/解析通过；`truth.json` 每小节 tick 和自洽；
4. `expected/` 若存在，文件齐全、sha256 记录在 `expected/manifest.json`；
5. 路径全 ASCII；无软链接逃逸；无密钥/隐私字段；
6. `source.license` 与 `source.origin_name` 非空；商业曲谱只允许内部使用。

## 2. 脚本与文件

```
python/aiaomr_assess/                # assessment 编排/评分 Python 包（业务在 C++ 六层）
  __init__.py / __main__.py          # python -m aiaomr_assess -> cli.cli.main
  cli/                               # 运行器入口与 CLI 编排
    cli.py                           # 运行器主入口：发现 ready 单元 -> 调 CLI -> 评分 -> report
    cli_prepare.py / cli_units.py    # 参数解析、单元发现与 manifest/stitch_domain 校验
    cli_run.py / cli_measure.py / cli_skeleton.py
                                     # 调 aiaomr run、purify/measure/smoke/skeleton 单元执行
    cli_measure_review.py / cli_pages.py / cli_notes.py / cli_io.py
                                     # measure review 写出、页语义检查、notes、JSON/路径小工具
  core/                              # exe 解析、expected 加载等共享基础
  truth/                             # GP5 truth 加载、audit/stitch truth 校验
  staff/                             # staff/rest 指标与 truth
  measure/                           # measure 指标、dump、expected/truth 冻结
  skeleton/                          # skeleton 指标、dump、eval
  report/                            # report.json + report.md 渲染/写出
  harness/                           # V/P audit+stitch 统一 harness（--dump-root，dev/holdout 聚合）
  tests/                             # 评分器自身 pytest（conftest.py + test_*.py）
tools/assessment/
  run_assessment.py                  # 入口：python tools/assessment/run_assessment.py
  check_units.py                     # 单元静态检查（--strict）
  make_expected.py                   # expected 校验/冻结（--check / --freeze-measure）
  benchmark.py                       # 性能基准（--exe/--runs/--compare）
  build_staff_fixtures.py            # 由 P 单元 + V/hanabi 生成 staff fixture
  truth_to_score_doc.py              # GP5 truth -> assemble ScoreDocument JSON（dev 工具）
schemas/assessment/manifest.schema.json   # 单元 manifest schema（手维护）
assessment/thresholds.toml                # 指标默认门
```

说明：

- 计数注（2026-12-21 最新）：§2 的 TEST-DELETE 历史段保留当时快照；当前为
  **250 cases / 14,237 assertions**（assemble 44/442 + writers 21/212；measure 83/11,823），
  pytest 77 passed、health 7/7（含 fixtures env；多小节休止、staff 弧/滑线候选优先、assemble
  P0–P3、slide/slur/tie 后的口径）。C4 当前计数另见下方“阈值校准 registry”计数注。
- Python 只做测试/评分编排，不实现读谱业务；业务在 C++ 六层。
- `aiaomr assess` 子命令**未实现**（C++ CLI 只有 run/write）；当前入口是
  `python tools/assessment/run_assessment.py`（薄包装 `python -m aiaomr_assess`）。原生化属 backlog。
- 运行器参数以 `run_assessment.py --help` 为准；默认不写 expected，只有
  `make_expected.py --freeze-measure` 才写。
- schema 目前没有自动校验器（仓库不引入 jsonschema 依赖）：`check_units.py` 只校验必需键、
  `rows` 取值、images/truth 等可执行子集，`manifest.schema.json` 作为编辑/评审时的规范参考。
- 早期一次性迁移脚本已删除，迁移记录见 `docs/archive/plan/assessment_migration.md`。
- 已删除（P2-6）：`parity_report.py` + `parity_report_lib/`（统一几何 M1 历史产物，`spec_constants`
  引用的 config 行/键已失效）、`normalize_artifacts.py`（与当前 report schema 脱节）、
  `run_cli_matrix.py`（仅 4 case、无入库 baseline；CLI 回归由 `aiaomr_cli_tests` 覆盖）、
  `gallery_time_sig_check.py`（一次性 gallery 拍号检查，已由 P0-3 金丝雀/测试覆盖）；
  历史 `docs/plan`、`docs/review` 中的相关记录保留为当时记录。
- 已删除（2026-12-19，TEST-DELETE，三轮大扫 + 小范围收尾；按用户要求“删除测试而不是压缩测试，以及很多 Python 部分”）：
  - **第一轮**：C++ **594→566 cases / 20,468→20,102 assertions**；整文件删除 `purify_v_rotation_test.cpp`
    （依赖不入库 V 语料、干净 checkout 全 SKIP）、`system_merge_cut_plan_test.cpp`（含全仓不存在
    `cut_plan_mismatch` 的恒真断言/重复页序）、`src/measure/tests/diagnostics/tab_assessment_test.cpp`
    与 CMake `aiaomr_measure_diagnostics` target（env 未设即 SUCCEED、无有效断言）；并删 21 个重复/
    死路径/过时 CASE（`system_detect_test` 5、`printed_number_test` 2、`write_stage_test` 4 等）。
  - **第二轮（继续删“愚蠢测试”）**：C++ **566→354 cases / 20,102→15,328 assertions**（再 −212 cases）。
    common 20→5、recognition 49→24、purify 117→69、skeleton 91→38；measure 140→100、writers 82→72、
    cli 68→46。删除 **34 个整测试文件**（含全部 `rect/result/sha256/json_io/image_gray` 平凡工具测试，
    `recognition/rows`、`recognition/config`，purify `config`/`class_profile`/`side_split`/`barline_centers`/
    `cut_plan`/`deskew_in_place`/`page_finalize_stages`/`page_mask`，skeleton `config`/`dump_schema`/
    `time_signature_propagation`/`detect_band_header`/`measure_frame`/`meta_key_major`/`system_sort`/
    `tab_clef_crop`，measure `config`/`marks_geometry`/`staff_timing`/`symbols_merge`/`staff_line_thickness`/
    `audit_mask_stats`/`rest_response`/`wzncc`，writers `ticks`，cli `timing`/`config_defaults`），并删除
    **约 97 个**文件内 CASE：常量表/名称映射、help 文案、默认值表、纯内部 helper 中间步骤、旧兼容/
    重复场景、trace 规则集合/预算表、源码扫描断言等（如 `system_spacing_robust` 7 个 helper 步骤、
    `barline_evidence` 4 个内部聚簇 helper、`gp5_encode_test` 9-section 非法文档表、`test_wzncc`/`ticks`/
    `timing`）。保留真实 bug 回归、真实 fixture、head/rest 决策边界、GP5 字节/校验、CLI 安全与 A5/A10/
    A12 契约、`test_staff_fixture` 等。
  - **第三轮（继续删，只留真实行为/关键契约）**：C++ **354→223 cases / 15,328→14,215 assertions**
    （再 −131 cases）；common 5→4、recognition 24→20、purify 69→31、skeleton 38→19；measure 100→73、
    writers 72→47、cli 46→29。再删 **20 个整测试文件**（purify 9：`border_artifacts`/`page_finalize_scale`/
    `row_covered_top`/`system_band_noise`/`system_detect`/`system_merge_page_group`/`system_prepend_align`/
    `system_spacing_robust`/`video_trim`；skeleton 4：`crop_ledger`/`illumination`/`measure_split_stages`/
    `system_plan_filter`；measure 3：`measure_input_seam`/`audit_evidence_mask`/`test_flag_bay_gate`；
    writers 3：`staff_pitch`/`page_x`/`validate`；cli 1：`review_frame`）和约 90 个文件内 CASE（内部 helper/
    合成微场景/阈值表/错误文案表/参数化重复/记录字段等）。保留真实 fixture 端到端（P/parade 旋转救回、
    staff_gallery 尾格、parade TAB-only）、GP5 字节/格式、CLI 输出/退出码/安全、head/rest 决策边界、
    系统合并/切分回归等。
  - **Python 生产/工具**：删除 `tools/assessment/reanchor_audit_truth.py`（一次性 truth 迁移）、
    `gen_rest_templates.py`/`gen_accidental_templates.py`（模板已冻结入库的生成器）、
    `tools/perf/{run_perf,mem_timeline}.py`（被 `benchmark.py` 取代/一次内存诊断）、
    `protocols/{pilot,holdout_audit}.py`（一次性 pilot 编排/C1 遗留覆盖观察）；删除
    `python/aiaomr_assess/staff/{beam_truth,flag_truth}.py`（无生产入口）及
    `assessment/P/night_dancer/expected/{beams,flags}.json`、`docs/spec/beam_truth_spec.md`；
    删除 audit-truth 旧评分校验（保留 harness 需要的最小加载）、7 个未用 measure_expected 辅助、
    `_system_page`/`sanitize_run_name`/旧 staff 几何辅助/无消费者常量与 `.to_json`/`.by_index` 等死代码。
  - **Python 测试**：pytest **483 passed/5 skipped → 391→112→64 passed/0 skipped**。删除全部
    `tools/tests/**`（`test_check_layers.py`/`test_check_px_thresholds.py` 等）与
    `tools/assessment/protocols/tests/**`（协议自测 29 例），以及 assessment 包内 13 个整测试文件
    （harness/stitch/audit truth、tie arcs、reach 数据自检、trace、thresholds、exe 选择、event helper、
    review inspect/index/report 文案等）和约 90 个低价值 CASE；第三轮再删 `test_expected.py` 整文件与
    48 个 fixture 自检/参数化/重复/记录型 CASE（112→64，14 个文件）；收尾再删 2 个高置信度 case
    （`test_measure_expected_matches_truth`、`test_perfect_rest_metrics_gated`）并补 `test_thresholds.py`
    2 例（缺失/坏 TOML、缺键/坏类型 fail-loud），最终 15 个文件 / 64 cases：score/gate、CLI 安全与门控、
    C6 报告主链、staff/rest/measure/skeleton 核心行为、阈值加载。
  - **小范围收尾（只删高置信度 + 补最小回归）**：C++ 删 5 个高置信度 case（`test_staff_fixture` 的
    skeleton truth 元数据自检、`test_cells` 整文件旧键 dump 结构、`event_contract` 退出码常量表、
    `serialize` 与 `dump` 重复字段、`prompt` sha 快照）；补回 writer 非法头部 `E_WRITE` 不落盘 1 例、
    staff 音高调号/还原号/加线/未知谱号 1 例、`locate_fret` 最低把位 1 例。C++ 223→**221 cases**、
    14,215→**13,948 assertions**；同步 `paths_test` 注释（exit 3 真实路径暂无自动化覆盖）。
  - 最终：C++ **221 cases / 13,948 assertions**、pytest **64 passed**、health **7/7** 全过；未改生产
    C++ 判定/阈值/输出（`src` 非测试仅删诊断 CMake target + 注释）。历史 `docs/plan`/`docs/review` 中
    旧命令与旧计数保留为当时记录。

## 3. 评分流程

```
发现单元 -> 校验单元 -> 跑流水线（到指定层）-> 导出实际产物
        -> 逐层对比 truth/expected -> 聚合指标 -> 阈值判定 -> 报告
```

### 3.1 运行

对每个单元：

```bash
aiaomr run --input assessment/P/night_dancer/images \
           --out out/assessment/P/night_dancer \
           --class P --until <layer> --dump \
           --json --provider stub --stub-path <stub_dir>
```

- `--until` 默认 `write`；逐层评测可分别跑 `recognition/purify/skeleton/measure/write`。
- 真实 AI 只在手动/nightly 的 `--provider deepseek` 跑，并记录成本。离线评估默认不触发 AI：
  `--class unit.cls --provider deepseek`（class-hint）；设置 `AIAOMR_ASSESS_STUB_DIR`（指向含
  `P/V/S` 子目录的 stub fixture 根）时，改为对每个 unit 传
  `--class auto --provider stub --stub-path <root>/<unit.cls>`，并记录 `recognition_auto_checked`；
  `class_match` 此时必须同时要求 `profile.class == unit.cls` 且 `profile.provider == "stub"`；
  未设置 env 时保持旧语义但不把 class-hint 当真实 recognition 覆盖（P0-12；fixtures 在
  `tools/assessment/fixtures/stub/{P,V,S}`）。
- 手工正式运行可写 `out/assessment/<class>/<id>/`；`aiaomr_assess` 跑测试时 dump 默认写
  `build/tmp/aiaomr_assess_*` 并在结束时删除，`report.{json,md}` 与 review 写
  `assessment/review/`（平铺，跑一次覆盖上一次；DSH 沙箱下 CLI 不能直接写 `%TEMP%`，可用
  `AIAOMR_ASSESS_TMPDIR` 覆盖临时根）。
  review 根受控（P0-1）：默认 `assessment/review`；`--review-root` 仅允许 `assessment/review` 自身/
  子目录或 `build/tmp` 严格子目录，非法在参数期退出 3 且不删除任何内容；清理只删已知产物入口
  （`P/V/S/single`、`report.json`、`report.md`、`index.json`）或 `<root>/<class>/<unit>` 单元目录。
- `--until measure` 对同时声明 `manifest.staff_truth` 与 `expected/measure.json` 的单元
  （P/kletka、P/night_dancer、P/old_man_and_sea、V/hanabi）复用同一次 CLI 运行：先按 staff truth
  逐小节核对，再在同一份 `dump/measure` 上评 measure 硬门（含 `tab_slide_notes`）；单元 pass 需
   staff 与 measure 都 pass。默认会再跑一遍 CLI 比对 measure/rests dump hash（deterministic 门），
  `--no-deterministic` 时该门 pending（pending 不算通过）。无 `expected/measure.json` 的 staff 单元
  （P/staff_gallery）行为不变，只跑 staff 门。
- **性能快路径**（task-49）：第一次 CLI 运行按门需要选 `--dump-level`（measure 门需要
  `core`=JSON+assessment 必需裁片，纯 staff/JSON 门可 `json`）；`--review-level` 固定 `full`
  （审核图要看全部页，V 类还会按行重新分页）。deterministic 第二跑只 `--dump-level json`、
  不带 `--review`（只比 JSON hash）。因此 assessment 产物里是 measure（`--until measure`）
  的完整页级 review PNG；要看其它环节时让 `--until` 停在目标环节即可。
  设置 `AIAOMR_ASSESS_FULL=1` 可强制回到 full dump/review（性能 A/B 基线复现用）；
  旧 exe 不支持分级参数时自动回退 full。
- manifest 的 `stitch_domain` 会在第一次和 deterministic 第二跑都原样传给 CLI
  （`--stitch-domain`），保证两跑拼接域一致；report.json 每个 unit 记录 `stitch_domain`
  （未配置为 null），report.md 备注列出各 unit 的实际值。`V/da_shi_sui_xiong_kou` 必须
  `video_row`（45 systems / 188 measures / 0 unmerged），其余 V 为 `ordered_sequence`，P 省略。

### 3.2 逐层对比

| 层 | 实际产物 | 对比对象 | 指标 |
|---|---|---|---|
| recognition | `profile.json` | manifest 的 class/instrument + 人工行序列 | class 准确率、行 kind/顺序准确率 |
| purify | 页面 PNG + `report.json` | `expected/purify/*.png` | 内容框 IoU、PSNR/SSIM、页数/顺序 |
| skeleton | `skeleton.json` + 裁片 | `expected/skeleton/skeleton.json` | 小节数、印刷号链、裁片 IoU |
| measure | `measures.json` | truth（音符级）+ expected（逐拍） | note precision/recall/F1、逐小节全对率、abstain 率 |
| staff | `staff.json` + 页级 review | `truth/staff_symbols_truth.json`（符头位置/空心/时值派生符干/横梁/符尾） | 符头 recall/precision、hollow、符干/横梁/符尾 mark 数、临时记号 |
| writers | `.gp5` + `roundtrip.json` | truth + audit | roundtrip、audit 0/0、note/tick 差异 |

staff truth 门：manifest 写 `staff_truth.truth`（相对单元目录）的单元在 `--until measure` 下走
staff 模式：CLI 跑完整 measure，再用 truth 逐小节核对（`python/aiaomr_assess/staff/staff.py`）。
当前接线的单元与门禁范围：

| 单元 | 符头/空心 | 符干/横梁/符尾计数 | 临时记号 |
|---|---|---|---|
| P/staff_gallery | 硬门（648/24） | 硬门（599/255/42/62，逐小节） | 硬门（bars 1–88） |
| P/kletka | 硬门（480/1） | 硬门（480/238/0/0） | 硬门（65 小节） |
| P/night_dancer | 硬门（352/5） | 硬门（351/100/133/133） | 硬门（81 小节） |
| P/old_man_and_sea | 硬门（111/0，truth_scope 17 格） | 硬门（111/55/0/0） | 硬门（17 格） |
| V/hanabi | 硬门（303/19） | **硬门**（303/105/35/35；bars 28/29/59/87/88/89 的中间斜梁组在视频源只画单梁，truth 用 `counts` override 记录渲染约定） | 硬门（69 格） |

横梁/符尾 counts 由 truth 的 beat 时值按 GP8 排版口径推导（复合拍用附点四分成组、休止不打断
同拍组、tuplet numerator 单独成组；同音簇只画一个临时记号），不读检测器输出。truth 的 bar 可带
`counts` 字段显式覆盖该小节的符干/横梁/符尾期望（换引擎或手动画梁/断梁时使用）；manifest 的
`staff_truth.counts_gated=false` 表示计数只记录、不判失败。

tie 弧（`staff_tie_arcs`，**记录项，不设硬门、不影响 verdict**）：expected = truth 每小节
intra-bar tie 弧（同 string 相邻，前音 `tieOrigin=true` + 当前音 `tieFromPrevious=true`；
跨小节 tie 不计；gallery intra 共 8 条：bars 53:1、56:2、57:2、58:1、59:2，bar54→55 的跨 bar
tie 不计）；actual = `staff.json` cell.connectors 中 `kind=="tie"` 且**两端都在本格**
（`from_head>=0 && to_head>=0`）的弧数；跨小节弧另一端为 -1，不算 intra-bar。staff dump 仍是
旧 schema（无 `connectors` 字段）或 truth 完全没有 tie 标注（kletka/night_dancer/hanabi）
时记 pending——不能把"truth 没写"当成 expected=0 判 fail。弧检测稳定后再开硬门。

slur 弧（`staff_slur_arcs`，**记录项，不设硬门、不影响 verdict**）：truth 在
`staff_symbols_truth.json` 顶层用 `slur_ranges` 显式标注（`bar` 为印刷小节号，`from_beat`/
`to_beat` 为 0 起拍序，可带 `kind`/evidence）；只有 `kind` 缺省或为 `"slur"` 的独立 slur
计入 expected；`"legato_slide"` / `"hammer"` 是 H/P 或 `sl.` 的隐式弧，不冒充独立 slur。
expected = 每小节独立 slur 范围数；actual = `staff.json` cell.connectors 中
`kind=="slur"` 且两端都在本格的弧数；只比较 truth 覆盖的 bars（范围外不参与）。没有
`slur_ranges` 的旧 truth 仍记 pending；当前已为 kletka / night_dancer / old_man_and_sea /
staff_gallery / hanabi 显式补字段（kletka / gallery / hanabi / old_man scope 内为
`[]`；night 原 bar51 `kind:"legato_slide"` 于 2026-12-21 移入 `slide_pairs` 的
`shift_slide`，`slur_ranges=[]`，slur expected 0；old_man bar46 在 truth 覆盖外不参与）。
slur 弧与 tie 弧一样先记录。融合后 legato 弧已从 connectors 移除，不会重复计 slur。

**legato/shift SlideTo（2026-12-21，新硬门）**：truth 顶层 `slide_pairs` 标注
`{bar,from_beat,to_beat,from_string,from_fret,to_string,to_fret,kind:"legato_slide"|"shift_slide"}`
（0 起 beat；legacy `[[bar,beat],[bar,beat],"legato"]` 归一化为 0 起 beat；旧
`slur_ranges` 中 `kind:"legato_slide"`/`"shift_slide"` 作为 legacy 别名并入并去重）。
expected = 每 bar intra-bar pair 数（`from_bar==to_bar`）；actual = `staff.json` schema 6
cell.slide_pairs 中 kind 匹配且 `from_head/to_head>=0` 的条数。`staff_legato_slide_to` /
`staff_shift_slide_to` 记录 expected/actual/matched/diff_bars/P/R/F1：truth 有 `slide_pairs`
（或 legacy 别名）时 gate=true，act/exp、matched 或 diff bars 不符 → failures → unit fail；
truth 无 slide_pairs 标注（kletka/gallery/hanabi/old_man）→ pending（不按 expected=0）；
旧 exe 的 staff.json 无 `slide_pairs` → pending（不静默通过）。`single_slides` 仅在 truth 有
`single_slides`（v4 truth）时记录 raw 单侧/同 head 斜线数，不进 verdict。
2026-12-21：night truth 的 bar11/bar51 均补 `shift_slide`（同一 `sl.`+直斜线无弧样例；
原 truth 只标了 bar51）；tenshi 由 GP5 truth + expected/measure 生成
`truth/staff_symbols_truth.json`（131 bars/829 notes/51 tie-in、4 条 legato slide_pairs
bars 15/51/59/98、`slur_ranges=[]`）并写入 manifest `staff_truth`（V 语料本地不入库）。
tenshi 新增 staff truth 暴露的是既有检出缺口（heads 791/829、hollow 7/9、counts
bars 8/13/53/57/65、tie record 36/37），slide 门 4/4、0/0、0/0 通过；未改 truth 迁就。

GP5 marks（`staff.gp5_marks`，**记录项，不设硬门**）：从 `expected/measure.json`（GP5 派生）
的 `note.effect.slides` 与 `NoteType.tie` 的 `tie_in` 统计 expected；actual 只取 staff 检测结果
（同一 staff dump 的 `cells[].slides` 与 `connectors(kind=tie)`），不从 TAB 兜底借数——否则
指标测的是 TAB 而不是 staff。2026-12-21 起 slide actual 按语义计：融合 `slide_pairs`
（legato/shift 一条只算一次）+ raw 单侧/同 head 斜线；raw pair 候选不重复计。跨小节 tie 挂右格，逐格归属会有差；V 的 GP truth 不带 slide，
`slides` 差异只记录、不参与 `observed`。当前只记录 expected/actual/matched 与 diff cells，
等 staff slide/tie 坐标级校准后再开硬门。没有 `expected/measure.json` 的单元
（如 P/staff_gallery）继续用 gallery truth 的 `staff_tie_arcs`。

真实扫描单元的 staff truth 由 `truth/*.gp5` 经 alphaTab dump（displayValue 作为谱面音高）+
`expected/measure.json` 的 `source_measures` 生成，脚本在 `build/tmp/`（dev-only；生成物已冻结到
`truth/staff_symbols_truth.json`）。

多谱表 truth：`beats[].notes[]` 可带 `staff`（0 起，按 `skeleton.json` 的 `system.rows` 中
`kind=="staff"` 的顺序；缺省 0）。行内 y 按该行 `clef`（bass/treble）与 `lines` 换算；
`crop_head_coverage` 同时检查 cell crop 与该 staff 行的 `rows[].box`。

匹配规则：

- measure 的 note 按 `(measure, beat, string, fret, duration, rest)` 匹配；同拍多音按集合匹配。
- 小节编号优先按 `printed` 对齐，缺失时按 `index`；多小节休止按展开规则对齐。
- 浮点坐标/图像用容差：内容框 IoU、像素差、SSIM；不逐像素相等。
- 无 truth 的单元只跑 smoke（能产出、结构合法、无崩溃），不出准确率。

### 3.3 指标与阈值

默认指标（写入 `assessment/thresholds.toml`，可按层覆盖；缺文件/坏 TOML/缺键/类型非法直接报错，
不再静默回退默认值）：

| 指标 | 默认门 | 说明 |
|---|---|---|
| recognition row sequence | 1.00 | 行 kind 顺序全对 |
| recognition class | 1.00 | 错类 = 失败 |
| skeleton measure count | 精确相等 | 与 truth/expected |
| measure note F1 | ≥0.90 | 有 truth 的单元 |
| measure tab_slide_notes | P 单元：expected>0 完全匹配、expected=0 则 0 误报；V 单元：记录（不设门） | 滑音 `(cell,string,fret,slide)` 多重集；old_man_and_sea 2/2 硬门；V/hanabi 画面存在真实斜线但 GP truth 缺 slides 记录（truth 缺口）→ 只记录，等 truth 补齐再开硬门 |
| measure residual audit | 记录，不设硬门 | `<dump>/measure/audit.json` 的残差覆盖观测：uncovered_ratio_max / warnings（指标 audit_uncovered_ratio_max、audit_warnings）；record-only，不设硬门；缺 audit.json 显示 pending。candidate/site 指标与 audit truth 评分已删除（P2-8，见 §6.4.5） |
| measure measure-exact | ≥0.80 | 整小节全对率 |
| staff symbols exact | 精确相等 | gallery：符头/空心/符干/横梁/符尾/临时记号（bars 60–66） |
| staff 符头位置容差 | `HEAD_TOLERANCE_PX=4.0` | truth 理想线位 vs 检测符头质心；deg≈30.5 时质心偏移可达 ~3.4px，4px 仍小于最小 staff 间距 13px 的一半（6.5px），不会混淆相邻线/间 |
| staff tie arcs | 记录，不设硬门 | gallery expected intra-bar tie 8 条（分 bar 见 §3.2）；actual=staff.json connectors kind=tie；旧 schema 记 pending，稳定后再开硬门 |
| staff legato/shift SlideTo | 硬门（truth 有 `slide_pairs` 时） | expected=truth `slide_pairs` 按 bar 的 legato_slide/shift_slide 数；actual=staff.json schema 6 `slide_pairs`；act/exp、matched、diff bars 全等才 pass，否则 failures→unit fail；truth 无标注或旧 schema → pending；`single_slides` 仅记录。2026-12-21 新增 |
| staff crop head coverage | 记录，不设硬门 | truth 符头（writtenPitch→grid，含谱线外加线音；多谱表按 note.`staff` + 行 clef）完整落在 skeleton cell crop 与该 staff 行裁片内；缺失进 `crop_head_coverage.missing` |
| writers roundtrip | true | 必须 |
| writers audit | pitch=0, bar=0 | 必须 |
| abstain rate | 记录，不设硬门 | 过高需人工看 |

recognition 的 `class_match` 口径：未设置 `AIAOMR_ASSESS_STUB_DIR` 时只核对 profile.class；设置时
同时要求 `provider == "stub"` 与 `recognition_auto_checked`（见 §3.1，P0-12）。

聚合：

- 单元级：每层 pass/fail + 指标值；
- 类别级（P/V/S）：宏平均，另报按 note/measure 加权；
- 总报告：`pass` 需所有必需门通过；dev/incomplete 单独列，不混入通过率。

### 3.4 报告

`report.json`：

```json
{"schema_version":2,"generated_at":"...","metric_contract":{"version":1},"units":[
  {"id":"night_dancer","class":"P","status":"pass|fail|incomplete",
   "layers":{"recognition":{"class":"P","row_sequence":1.0,"pass":true},
             "measure":{"note_f1":0.95,"measure_exact":0.86,"pass":true}},
   "failures":[],"warnings":[]}],
 "summary":{"P":{"units":1,"pass":1},"V":{},"S":{}}}
```

（示意；当前写入 `schema_version=2`，附带 `metric_contract` 见下方 C6；旧 schema v1 报告仍可读。）

`report.md` 只列摘要、失败项与跳过的单元；详细 diff 链接到 `assessment/review/` 下的对应单元。
退出码：0 全部必需单元 pass；1 有失败；2 工具/数据错误；3 参数错误。

正式模式与评估可信度（A11/C5）：

- `--formal` 只在单元产出最终 `.gp5` 且 CLI 退出码为 0 时把 `status` 记 `pass`；每个 unit 始终带
  `formal`、`gate_status`（降级前 gate 状态）与 `degraded[]`（原失败/pending 的 check/metric 清单），
  `failures` 不清空（report.md 失败项节仍列出）。报告顶层给 `formal`、`gate_summary`（降级前汇总）
  与 `degraded`（降级单元 + gate_status + 原失败条目）；`summary` 仍是 formal 口径，两者在
  report.md 的“备注”节分列。未产出最终 `.gp5` 或 CLI 非 0 时不降级，gate 失败仍以原 `status` 暴露。
- runner 内未捕获异常不得丢单元：转为 `status="error"` 条目写入 report 与 review index（退出码 2），
  不再只打印 traceback。
- review `index.json` 以本次 `report.units` 为准重建：旧 unit 不残留，仍在本次 report 的 unit 保留
  C++ 写的 `stages` 等字段，非 `units` 顶层字段保留，并同步 `formal`/`gate_summary`/`degraded`；
  index 写失败记 `index_error` 并返回 2。
- 阈值来自 `assessment/thresholds.toml [measure]`；缺文件/坏 TOML/缺键/类型非法直接报错（退出码 2），
  不再静默回退 `DEFAULT_THRESHOLDS` / `DEFAULT_REST_THRESHOLDS`。
- truth_scope 外多检：`evaluate_measure` 总是输出 `out_of_scope`（cells/new_notes/tied/columns）与
  record 指标 `out_of_scope_notes`；`truth_scope.kind=full` 时范围外新弹响计入 `fabrication`，
  局部 truth（`printed_range`，如 old_man）只记录、不计 fabrication（避免把 truth 未覆盖的印刷格
  误判为假音）。
- `deterministic` 比较 `measure.json`，并在两跑都有可解析 `rests.json` 时比较 rests hash；缺/坏
  rests.json 时在 detail 标明 rests 未双跑可比。

C6 指标契约与报告模板（schema v2）：

- `report.json` 顶层新增 `metric_contract`（`version=1`，`report_schema_version=2`）：
  `units`（每单元一条 `cls/id`）、`groups`（`split:*`/`source:*`/`domain:*`/`class:*`）、
  `summary`（all 聚合）、`verdict`（`formal`/`gate` 分列 + `degraded`）、`definitions`（口径原文）。
  写盘时 `schema_version` 升到 2，旧字段（`summary`/`gate_summary`/`degraded` 与 unit 既有字段）
  原样保留；旧 schema v1 report 可直接 `render_markdown`（内存派生 C6，不修改输入）或经
  `write_report` 原地迁移为 v2。C6 只增字段，不改任何层判定/阈值。
- 每单元固定字段：`note_f1`（`measure.metrics.tab_note_f1`；dev-only/无 truth → N/A，分组为
  可得单元**宏平均**）；`abstain`（`measure.metrics.abstain_rate`，dev-only 用
  `smoke.abstained/cells`，分组 micro=Σabstained/Σcells）；`lossy`（`write.lossy` + reason code
  计数；lossy 率=lossy=true 单元数 / 有 write.lossy 的单元数）；`strict`（可过=`lossy=false` 且
  产出 `.gp5` 且 `exit_code=0`；评估默认未启用 `--strict`，此时 `inferred=true` 为反事实推断，
  `write.strict=true` 才是实际运行；通过率=pass/可评单元）；`warnings_per_page`（
  `report.warnings` + `purify.warnings`（或 `purify.done.warnings`）+ `skeleton.done.warnings`
  + `write.done.warnings` + `audit_warnings` 的结构化计数之和 / pages；缺来源列
  `missing_sources`，缺 pages → N/A）；`checks`（可选结构化输入
  `unit.checks={attempts,hits,budget_per_page,pages[,budget_total,by_rule]}`；命中率
  `hits/attempts`；B6-2 起从 `staff/head_decision_trace.json` +
  `measure/rest_decision_trace.json` 的 trace 聚合：顶层 `rule_budgets` 为保留规则声明
  `budget_per_page`（observed_max 监控阈值）、`budget_source`、`enforced=false`；全部观测
  规则有声明 → `budget_status=declared`（聚合 `budget_per_page=Σper-rule`、
  `budget_total=budget_per_page*pages`、`budget_utilization=attempts/budget_total`），部分
  声明=partial，无声明/旧 trace=not_declared（不编造预算）；`by_rule` 逐条带
  `budget_per_page/budget_source/enforced/observed_max_attempts_per_page`；缺 → N/A，
  不按 warning 文本猜）；B1（head/rest 决策表）后 guard/gate 行只进内部 Decision（不写 trace）；
  DE-RESCUE 后 trace 为 `schema_version=2` + `check_kind` + 新 rule_id，C6 字段名 `checks`，
  预算数值/口径不变；
  `calibration`（可选结构化输入
  `unit.calibration.samples=[{score∈[0,1],correct:bool}]`；10 个等宽分箱
  `[0,0.1)…[0.9,1.0]` 统计 count/mean_score/accuracy/gap，`ECE=Σ(n/N)|acc-mean_score|`；
  缺样本 → N/A）；`structure`（见下）。
- 结构门（C6 新增字段为观测项，`verdict_gate=false`；仅 skeleton 模式复用既有 metrics 时保留
  其原 `gate` 标记）：
  - `tie`：`retention=(measure.expected_ties - dropped)/expected_ties`；`dropped` 取
    `write.lossy_reasons` 中 `code=tie_dropped` 条目（message `measure N: K ...` 的 K 累加，缺
    K 记 1）；同时列 `expected`/`actual`/`tie_in_truth`/`dropped`。night_dancer truth 有 6 条
    跨小节 tie：旧报告 6×`tie_dropped` → **0/6**，修复回归后 **6/6**；`expected_ties=0` 或无
    write/expected_ties → N/A。retention 是 writer 侧未丢率；检测侧 `actual_ties` 同时列在
    tie total（例如 kletka 1/0/1），不单独作为保留证明。
  - `time_signature`：只读回填 `review_dir/json/skeleton.json` 的 `measures[].time`
    （解析/继承后的 `beats`/`beat_type`）逐格对比 `expected/measure.json` 的
    `cells[].time_signature`（staff-only 用 `staff truth` 的 `bars[].timeSignature`）；
    `value=matched/total`，另记 `expected_changes`/`actual_changes`/`inherit`/`header` 计数；
    actual 无 `time`（如 V 视频源未检测拍号）→ N/A。
  - `measure_count`：范围内 `sum(measures[].multi_rest_count)` 对比 expected cells 的 sum；
    skeleton 模式无 artifact 时复用 `metrics.measure_count`。
  - `printed_chain`：`measures[].printed` 序列逐格对比 expected `cells[].printed`（staff-only
    用 `bars[].index`）；`matched/total` + 前 8 个 mismatch；printed 是既有 record 项，不参与
    verdict。`multirest`：`multi_rest_count` 逐格对比（matched/total、expanded 合计）。
  - `rests`：`measure.rests` 与 `rest_glyph_f1`/`rest_coverage`/`rest_cell_exact`/
    `rest_fabrication`/`rest_abstain_rate`/`whole_half_confusion`；
    `durations`：`write.incomplete_beats`、`write.measures`（仅 truth scope=full 时对比
    `scope_measure_sum`）与 `duration_*`/`empty_measure`/`time_signature_defaulted` 的 lossy
    计数；`status=pass` 当且仅当 `incomplete_beats=0` 且无 duration 类 lossy。
- 回填证据只读：skeleton 优先 `review_dir/json/skeleton.json`，其次
  `out_dir/dump/skeleton/skeleton.json`；expected 取 `measure.expected_path`/`expected_path`；
  staff truth 取 unit `truth.path`。证据缺失 → N/A + reason，不写 0。`source` 优先
  `unit.source`，缺失时只读回填 `assessment/<class>/<id>/manifest.json` 的 `source.kind`
  （仍缺 → unknown）；`split` 复用 `harness_common.DEV_UNITS/HOLDOUT_UNITS`（单源）；`domain`
  由 class / `checks.page_semantics_mode` / `stitch_domain` / purify `row_*` warnings 判定。
- `report.md` 新增 `## C6 指标总览（gate / formal / lossy / strict 同框）`、结构门表、
  休止/时值表、分组表（来源/域/单元/dev/holdout）与 C6 口径；`--formal` 头部同时列 formal 与
  gate（沿用 C5）并标 degraded；总览同框展示 gate/formal/lossy/strict，不把单项总表当“全过”。
  缺字段显示 N/A。2026-12-05 旧报告已核验可读并暴露 night_dancer tie 0/6、staff_gallery
  printed 75/88 等结构损失。
- harness（§6.3）：每行附 `source`，aggregate 增 `source:*`/`unit:*` 分组（保留
  domain/split/all）；markdown 末尾注明 harness 仅覆盖 audit/stitch 子指标，不代表
  gate/lossy/strict 全过。
- 测试：当前 `python/aiaomr_assess/tests/test_report_c6.py` 保留 11 例，覆盖 formal/gate/lossy/strict
  同框、来源/域/split/单元分组、checks/warnings/校准、结构 artifact 与缺失数据 N/A；旧 v1 迁移、
  night_dancer legacy tie 与 harness 聚合渲染用例已随 2026-12-19 清理删除。

### 3.5 重新冻结 expected

1. 跑一次到目标层，`--dump` 导出；
2. 人工看 `dump/<layer>/` 的图/JSON，确认无回归；
3. `python tools/assessment/make_expected.py --freeze-measure [--unit <id>]` 写
   `expected/measure.json` 并更新 `expected/manifest.json` 的 sha256；`expected/skeleton.json`
   不自动改写（人工更新后可用 `--check` 对账）；
4. `expected_version` +1，提交说明“为什么这次变化可接受”；
5. 没有人工确认不得自动覆盖 expected。

## 4. 人工审核

- 输出计划见 [manual_review.md](../archive/architecture/manual_review.md)，颜色/线型见
  [spec/manual_review_spec.md](../spec/manual_review_spec.md)。
- 每个单元至少保留一份可复现命令；`notes.md` 记录已知回归/争议样本。
- `--dump` 导出原始中间图；`--review` 导出带标注的审核图（只给人看，不参与评分/golden）：
  recognition 行结构标签、purify 前后/拼页/掩码、skeleton 谱行与小节裁片、measure 检测框与读数；
  路径 `assessment/review/<class>/<id>/`（单曲 `run --review` 用
  `.../single/<song>/`）；每个单元目录里图/md 在根，JSON 在 `json/` 子目录，不建 stage 子目录，
  该目录已进 `.gitignore`。
- `--review-root` 受控（P0-1）：默认 `assessment/review`；只允许 `assessment/review` 自身/子目录或
  `build/tmp` 严格子目录；非法在参数期退出 3 且不删除任何内容；清理只删已知生成入口。
- 抽查通过标准：框不错位、裁片不切字、接缝不切音符、abstain 有原因。
- truth 只用于评分，不参与 prompt/参数调整；调参必须用 dev split。

## 5. CI 与范围

- PR：`check_units` + 小样本 P 类 smoke（离线 stub，<5 min）。
- nightly：全部 assessment（离线）+ 报告；真实 AI 单独 job（成本受控）。
- 缺 truth/图片的单元标 `incomplete`，**不得 skip 后当作通过**；release 前必须清零或列白名单。
- 评分器自身要有测试：故意破坏候选必须被抓（类似旧版 selftest）。

## 6. 统一 V/P audit+stitch 评估 harness 与 holdout（Phase 0；2026-11 历史记录）

> **口径说明（2026-12-17）**：本节及 §6.5 的“holdout”是 2026-11 当时的 split/评估流程历史
> 记录，**旧 holdout 流程与计划已废止并归档**（`docs/archive/review/holdout_plan.md`），不再
> 作为当前规则或准入门。现口径：**C1＝扩充测试集**（增加真实单元、GP5 truth、测试覆盖）；
> “是否参与调参”不是准入/纯度门槛，**没有事项依赖 C1 或等待 C1**；`HOLDOUT_UNITS`/
> 旧 `holdout_audit.py`（已于 2026-12-19 删除）只是遗留 split 与覆盖/缺口观测命名，`--strict` 不接入 health。下面历史
> 数字、流程与“只跑一次/不调参”等表述按当时记录如实保留，不改写；C3 通过只作回归、不能
> 冒充泛化，C4 `measured`、C3 OOD/LOO、删规则等各自按所需证据继续。

背景：V 视频谱面与 P 扫描谱面内容高度相似，差异主要是渲染/截图/UI/分辨率；当前 audit/stitch
阈值容易按个别 cell 调，导致“每加一首 V 就出问题”。本节定义**先可重复评估、再改算法**的
Phase 0：新增 `python/aiaomr_assess/{audit_truth,stitch_truth,eval_harness}.py`，truth 放
`assessment/<class>/<unit>/truth/{audit_truth,stitch_truth}.json`（小集标注，不进 note/staff 硬门）。

### 6.1 现有评估能力盘点

| 已有能力 | 位置 | 能用于 audit/stitch 吗 | 说明 |
|---|---|---|---|
| measure expected + tab_note_f1/fabrication/coverage/table/slide 门 | `measure.py` | 否（note/列精度） | 不评价残余墨迹/拼接 |
| residual audit 指标（record-only） | `measure.py`/`report.py` | 是（本 harness 的事实来源） | `audit.json` + C++ summary 已有归一化字段 |
| staff truth 门（符头/符干/梁/尾/临时记号/tie 弧） | `staff.py` | 部分（arc 漏检可作 audit truth 的 true_miss） | da_shi 无 staff truth，仅 dev |
| rests R5 指标 | `rests.py` | 部分（rest 类漏检） | 可交叉验证 audit 的 rest 候选 |
| purify smoke（页数/内容框/掩码） | `cli.py` | 否 | 不评价行模式拼接正确性 |
| purify row-mode warnings（`row_partial_merged/covered/unmerged`、`row_duplicate_dropped`） | `purify/report.json` | 是（stitch actual 事实来源） | harness 解析 warning 与 `skeleton.systems` |
| skeleton 裁片 | `dump/skeleton/measure_*.{crop,staff,tab}.png` | 是（truth 标注证据） | 抽样 cell 目视依据 |

### 6.2 truth schema（小集）

`audit_truth.json`（schema_version=1，layer=`measure_audit`）：

P2-8 起 candidate pipeline 已删除：harness 仍加载 truth 文件只为记录 `truth_annotations_skipped`，
不再做候选匹配/评分/anchor 校验；下面字段与 anchor 说明用于保留 truth 文件与 reanchor 迁移工具。

- `unit/class/domain`：domain ∈ `P_scan | V_video | V_row`；
- `sampled_cells`：抽样的 measure cell index；
- `annotations[]`：`{cell, bbox, content{guess,area}, label|verdict, kind, benign_kind?, evidence}`；
  `label`（或旧命名 `verdict`）= `true_miss`（真实印刷内容漏检，需修算法）/`benign`（UI/结构/
  压缩噪声，审计应过滤）/`unknown`（无法判定）；`kind` = `head/rest/tab_digit/arc/other`；
  `benign_kind` = `ui/structural/compression`。旧版候选匹配（bbox IoU≥0.3 或 content 回退）
  与未标注候选口径已随 candidate pipeline 删除；`candidate_ref` 已弃用；
- `audit_missed[]`：`{cell, kind, evidence}`，可见但 audit 未出候选的真实漏检（计入 recall 分母）。
- anchor 字段（task-56，跨 dump 迁移）：annotation 可选 `measure_crop_sha256`（锚定后 cell 的
  measure crop sha256）、`anchor_confidence`、`anchor_lost`、`anchor_scale`（bbox 缩放比）；
  truth 顶层可选 `sampled_cell_refs`（old_cell→cell + crop sha + anchor 状态）与 `anchor_meta`
  （before/after truth sha、method 计数、system map）。迁移脚本
  旧 `tools/assessment/reanchor_audit_truth.py`（已于 2026-12-19 删除）；`anchor_lost`/sha 不匹配 → harness 标
  `truth_anchor_stale`；这些 anchor 字段现在只供 reanchor 迁移与历史 truth 使用。

`stitch_truth.json`（schema_version=1，layer=`purify_stitch`）：

- `relation_pairs[]`：`{relation, a{frame,band}, b{frame,band}, evidence}`，
  relation = `duplicate`（应去重）/`merged`（上帧底部+下帧顶部 partial 应拼成完整行）/
  `covered`（partial 被完整行覆盖，应丢弃 partial）；
- `unmerged[]`：应保持不合并的 partial（`{frame,band}`）；
- `expected_unique_rows`：期望唯一行数。

标注依据：measure 裁片目视 + `measure.json columns`/`rests.json`/`staff.json connectors` 对账；
stitch 用相邻帧裁片内容与 `purify report` 的 frame/band 引用核验。band 引用依赖行模式分段输出，
后续应独立冻结 band 表以消除该依赖（见 6.5）。

### 6.3 harness 指标

命令（固定 detection dump，M3 只比较 dump 差异）：

```bash
PYTHONPATH=python .venv/Scripts/python.exe -m aiaomr_assess.harness.eval_harness \
  --dump-root build/tmp/eval_fixed \
  --json-out build/tmp/eval_fixed/baseline.json \
  --md-out build/tmp/eval_fixed/baseline.md
```

dump 契约：`<dump-root>/<unit>/dump/{measure/audit.json,purify/report.json,purify/stitch_assembly.json,skeleton/skeleton.json,staff/staff.json}`，
由 CLI `run --until measure --dump` 产生；复现命令与文件 sha 记录在
`build/tmp/eval_fixed/manifest.json`（exe sha、git HEAD、每个 dump 文件的 sha256）。

audit（P2-8 起 candidate site P/R/F1 与恒零 site/attachment 指标已删除；只保留 skip 记录与真实覆盖指标）：

- C++ `audit.json` 不再有 `candidates`/`candidates_removed`/`candidate_total`/
  `cells_with_candidates`，也不再输出恒零的 `site_*`/`attachment_*`/`clipped_rate`/
  `by_label`/`suppressed_by`（per-cell 与 summary；见 `docs/spec/measure_spec.md` §5），
  site P/R/F1 无法计算。
- harness 仍读取 `truth/audit_truth.json`，但每个 unit 的 audit 行标
  `skipped=true, reason="audit_candidates_removed"`，`truth_annotations_skipped` 记录被跳过的
  标注数；不做 bbox/content 匹配、不算 label-aware/legacy raw P/R/F1、不校验 anchor，避免拿空
  candidates 制造假 FN/假 FP。旧 dump 残留的候选/site 字段忽略、不崩。
- 归一化（取 C++ `audit.summary`；不再用 truth 现场算 `unexplained_ink_rate_truth`）：
  harness audit 行的 `normalized` 只保留 `unexplained_ink_rate`/`explained_coverage`：
  - `unexplained_ink_rate`：残差 ink /（残差+已解释符号 ink）；
  - `explained_coverage`：已解释符号 ink /（残差+符号 ink）。
  audit 报告表只保留真实覆盖指标与 warnings/skip（不再有 `site/100sym`/`attachment` 列）。
- 历史口径（label-aware/legacy raw P/R/F1、by_label、site/attachment 指标、anchor）随 candidate
  pipeline 与恒零指标清理一起删除；
  truth 文件保留在仓库仅作历史记录与 reanchor 工具输入。

stitch（V row-mode）：truth/actual 都用 observation ID（frame,band）集合匹配，不依赖序号；
`row_precision/row_recall/row_f1`（duplicate+merged+covered micro 命中）、`merge_precision`
（merged pair 命中率）、`unmerged_correct`（实际 unmerged 集合 = truth 期望）、
`unique_rows_actual vs expected`、`duplicate_leakage`（同一 observation 被多条 output row 复用），
并给每 relation 的 expected/detected/matched/missing/extra。

聚合：per unit + `domain:P_scan|V_video|V_row` + `split:dev|holdout` + `source`（manifest
`source.kind`）+ `unit:<id>` 的 stitch micro row P/R/F1；audit 只聚合 `units` 与归一化均值
（不再有 label-aware/legacy raw micro P/R/F1）；每行报告都带 `source`、`truth_sha256` /
`dump_sha256`（holdout 报告必须显示，用来确认比较的是同一份 detection dump 与同一版 truth）。

- `--split dev|holdout|all` 先按 `DEV_UNITS`/`HOLDOUT_UNITS` 过滤再评估；两清单显式互斥
  （模块加载时断言 `DEV ∩ HOLDOUT = ∅`），默认单元清单 = holdout + dev 去重；报告头/JSON 给
  `dev_units`、`holdout_units`、`selected_units`。
- stitch actual 解析优先用结构化 `warning.code`（`row_duplicate_dropped` / `row_partial_merged` /
  `row_partial_covered` / `row_partial_unmerged`；结构化坐标字段可用时直接读取），旧 dump 无 code
  时才回退 message 文本正则，避免 message 夹带其它关系字样时归错类。

### 6.4 baseline（历史记录：候选评分已随 P2-8 删除；dump_root=`build/tmp/eval_runs`，exe mtime 2026-11-29 14:32，schema 见各 dump）

| unit | domain | split | audit tp/fp/fn | audit P/R/F1 | unexplained_ink | site/100sym | attachment | explained_cov | stitch row P/R | merge P | unmerged ok | unique rows |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| da_shi_sui_xiong_kou | V_row | holdout | 28/8/1 | 0.778/0.966/0.862 | 0.0722 | 1.0602 | 0.0070 | 0.9278 | 1.000/1.000 | 1.000 | yes | 45/45 |
| kletka | P_scan | dev | 0/0/0 | —/—/—（0 候选） | 0.0025 | 0.0 | 0.0 | 0.9975 | — | — | — | — |
| hanabi | V_video | dev | 0/0/2 | —/0.000/—（0 候选+2 可见弧漏检） | 0.2767 | 0.0 | 0.0096 | 0.7233 | — | — | — | — |

读法：da_shi 的 37 个 audit 候选里 28 个是真漏检（22 tab_digit / 4 arc / 2 other），
8 个 benign（4 UI / 4 结构）= 当前 audit precision ≈0.78，即约 1/5 候选是噪声；
hanabi 0 候选但抽样发现 2 条可见弧未被 audit/staff 检出（V 视频 recall 缺口）；
kletka scan 残差几乎全被解释（explained_coverage 0.997）。
`--split dev` 是当时唯一可用于调参的集合；holdout 只出报告（见 6.5；当时口径，旧 holdout
流程已废止，见 §6 顶部口径说明）。

### 6.4.1 audit v3 M1 复测（task-41：抑制规则改标签，不再删除候选）

M1 改动：`known_limitation/structural_edge/structural_text/known_abstain/text_like`
等“删除候选”的规则改为 **site 标签**（`edge_clipped/known_unsupported/structural/text_like`），
`candidates` 保留这些 site；`audit.json` 新增 `candidates[].labels[]`、`metrics.clipped_rate`、
`metrics.mask_undercover_rate`、`metrics.by_label`，summary 同步 `by_label/clipped_rate`。
da_shi 仍固定 holdout（只跑一次，不调参）。

| unit | split | 候选 site 数（前→后） | harness P/R/F1（raw） | label-aware P | unexplained_ink | site/100sym | explained_cov | clipped_rate | 说明 |
|---|---|---|---|---|---|---|---|---|---|
| da_shi_sui_xiong_kou | holdout | 37 → 284 | 0.373/0.966/0.538 | **0.848** | 0.0722（同 baseline） | 8.14（baseline 1.06） | 0.9278（同） | 0.489 | recall 未降；raw P 下降=良性 site 不再删除（by_label: structural 298/文本 173/边裁 139/known_unsupported 5） |
| kletka | dev | 0 → 0 | — | — | 0.0025（同） | 0.0 | 0.9975（同） | 0.0 | P scan 精度不变 |
| hanabi | dev | 0 → 93 | —/—/—（truth 无 true_miss，仅 2 audit_missed） | — | 0.2767（同） | 8.90 | 0.7233（同） | 0.957 | 原先被“删成 0”的 benign site 现在以标签列出，交给 M2/M3 收敛 |

口径说明：
- harness 当前把“命中 benign 标注的候选”计 FP（`eval_harness.py` L169-172），所以 raw P 会随
  “不再删除 benign”而下降；按 M1 标签可计算 **label-aware precision**（带
  edge_clipped/structural/text_like/known_unsupported 标签的 benign site 不计 FP）：
  da_shi 28 TP / (28 TP + 5 未标注 FP) = **0.848**，recall 0.966 不变（≥ baseline）。
- 归一化指标（unexplained_ink_rate / explained_coverage / attachment_ratio）在 M1 前后一致，
  因为它们与“候选是否删除”解耦；变化的是 site 侧统计（site_rate/clipped_rate/by_label）。
- `audit.json` 两跑逐字节一致；audit tests 5 cases/75 assertions 全过；kletka 0 候选、
  review 不变。M2/M3 将把 attachment/左缘/evidence pad 等剩余抑制规则继续标签化并做
  truth 驱动的阈值标定（见 `docs/archive/plan/20261129audit_v3_plan.md`）。

### 6.4.2 audit v3 M2 复测（task-43：L0 页面结构 + L1 evidence 联合解释）

M2 改动：L0 用 skeleton rows（线中心/边界/`glyph_exclusions`/number 行）替换 content_start/
左缘/内容带/字号等特判；L1 用 “evidence 框 ∪ 相交 ink 连通域” 替换 evidence 固定 pad；
attachment 6px→`0.3deg`。删除 A1–A4/A8/A9/A12/C2 抑制/特判；site 标签与归一化指标保留。

dev（M2 实现/调试）：
- kletka：sites 0、unexplained 0.0025、explained 0.9975（与 M1 完全一致）；
- hanabi：sites 95（M1 93）、unexplained 0.2768、by_label structural 93/edge_clipped 89/text_like 93。

holdout（da_shi，只跑一次；**受工作树 pipeline 漂移影响**）：
- 当前工作树 pipeline 的 da_shi measure 已从 baseline 的 958 notes/188 cells 变为 939 notes/188 cells
  （其他 agent 未提交的 skeleton/measure 改动），truth 的 `candidate_ref` 序号与旧 dump 绑定；
  为此额外用 **M1 audit 在同一当前 pipeline 上**跑一份对照（同 detection，只差 audit 版本）：
  - M1same：tp/fn=10/19，label-aware P=0.714，recall=0.345（bbox 匹配口径）；
  - M2：tp/fn=10/19，label-aware P=0.625，recall=0.345；sites 272、unexplained 0.0548、
    by_label structural 241/edge_clipped 137/text_like 159/known_unsupported 2。
  → **M2 与 M1same 的 recall 完全一致（无回归）**；label-aware P 下降 0.089，原因是 M2 删除了
  一批按个案试出的 benign 标签规则（左缘/字号/稀疏 rest/TAB 括号），部分 benign site 变为未标注。
  历史 baseline（0.848/0.966）在当前工作树 detection 上不可复现（pipeline 漂移 + truth ordinal
  绑定旧 dump），需在 Lead 统一构建/固定 detection 后重跑 holdout 复核。
- 当前工作树 `aiaomr` 构建被其他 agent 未提交的 purify/stitch 改动阻塞（`system_rows.cpp`
  未声明变量），M2 的 CLI dump 是在其阻塞前完成的；audit tests（fixture=kletka M2 dump）
  5 cases/57 assertions 全过。

### 6.4.3 M3 固定 detection dump baseline（task-45）

为消除“每次重跑 detection 结果不同”导致的不可复现，task-45 用统一 exe 一次性生成并固定：
`build/tmp/eval_fixed/<unit>/dump`（生成物，不入库），元数据 `build/tmp/eval_fixed/manifest.json`：

| 项 | 值 |
|---|---|
| git HEAD | `b5fc9578f194…` |
| exe sha256 | `825c988096df0757…`（mtime 2026-11-29 15:19:03） |
| kletka | measure `43219616eb594f74…` / skeleton `ef0d22fbbb1b15f1…` / staff `43b278f85b7dabc9…` |
| hanabi | measure `ccffa6a257590bcc…` / skeleton `11db4938ee85fad5…` / staff `342509fc1d7c1130…` |
| da_shi | measure `7c47915dedb81f51…` / skeleton `c0607dcec1120089…` / staff `c66ae4a277fda6b1…` |

truth 已从 `candidate_ref` 序号改为 bbox IoU≥0.3 / content 证据匹配，并在固定 dump 上重新锚定
bbox（da_shi 37 标注中 36 个命中，1 个 benign 未命中→保留为 benign_unmatched；hanabi 补 6 个
benign 标注 + 2 个 audit_missed）。baseline（`build/tmp/eval_fixed/baseline.{json,md}`，
证据副本 `assessment/review/202611291528/evidence/`）：

| unit | domain | split | truth sha | dump sha | tp | fp_benign | unlabeled | fn | label-aware P | legacy raw P | R | F1 | unexplained_ink | site/100sym | attachment | explained_cov |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| da_shi_sui_xiong_kou | V_row | holdout | 4cffc417cc | 981f861091 | 28 | 7 | 40 | 1 | **0.966** | 0.368 | 0.966 | 0.966 | 0.0722 | 8.138 | 0.040 | 0.9278 |
| kletka | P_scan | dev | d3ad5aac98 | 5337400b81 | 0 | 0 | 0 | 0 | — | — | — | — | 0.0025 | 0.0 | 0.0 | 0.9975 |
| hanabi | V_video | dev | 4fd3f444e8 | f8a6300e7d | 0 | 6 | 0 | 2 | — | 0.000 | 0.000 | — | 0.2768 | 9.091 | 0.019 | 0.7232 |

da_shi stitch（同一固定 dump）：row P/R/F1 = 1.000/1.000/1.000，merge precision 1.000，
unmerged correctness yes，unique rows 45/45，duplicate leakage 0，assembly schema v1。

读法与历史差异：先前 §6.4/6.4.1/6.4.2 的 label-aware 0.848 等数字建立在漂移的 pipeline/dump 与
ordinal truth 上，仅作历史记录；**M3 起以本节固定 dump baseline 为准**。da_shi label-aware P 0.966
= 28 TP / (28 TP + 1 未判定 FP)，legacy raw P 0.368 因 40 个未标注候选 + 7 benign + 1 unknown 都算 FP；
hanabi 0 候选、6 个 benign 标注 → raw P 0，抽样 2 条可见弧仍漏检（recall 0/2）。

### 6.4.4 audit v3 M3 复测（task-46：阈值归一化 + suppressed_by，fixed dump 对比）

M3 改动：剩余绝对 px/灰度阈值全部改 deg/ratio/页面自适配（border 0.1deg、候选面积 0.02deg²
去 px 下限、adjacent 0.1deg、UI 灰度=0.55×页面 90 分位白场、beam mask pad 0.1deg 并删除
尾部延长补丁）；删除印刷号/结构文本/左缘字号常数；标签只留 label 不删 site；唯一 suppression
（attachment）输出 `metrics.suppressed_by`（per-cell + summary）。

验证用 task-45 fixed dump（`build/tmp/eval_fixed`，commit 32dbe60）：
- M3 重跑 dump 的 detection 文件 hash 与 fixed baseline **逐字节一致**
  （measure/measure.json、skeleton/skeleton.json、staff/staff.json），仅 audit.json 变化；
- da_shi（holdout，只跑一次）：**label-aware P=0.9655 / R=0.9655**，与 task-45 baseline
  （0.9655/0.9655）持平，未下降；raw legacy P=0.368（tp/fp_benign/fp_other/fn=28/7/1/1）；
  sites 284→360（归一化阈值放宽后多出的 benign site 均带 label），unexplained 0.0723、
  explained 0.9277（同 baseline），site_rate 10.32，suppressed_by.attachment=159；
- kletka（dev）：sites 33（edge_clipped 31/structural 37/text_like 1，多标签），
  unexplained 0.0025、explained 0.9975（同 baseline），site_rate 1.96，suppressed_by=0；
- hanabi（dev）：sites 106，unexplained 0.2772（baseline 0.2768，+0.0004）、explained 0.7228，
  suppressed_by.attachment=6，site_rate 10.14。
- audit tests 5 cases/58 assertions 全过；audit.cpp 内 unit 名 grep=0；同 exe 两跑
  measure.json + audit.json 逐字节一致（跨 exe 重建受其他 agent 未提交 WIP 影响，不作为回归依据）。

注意：本轮 fixed dump 对比使用的 exe 与 task-45 baseline 生成时 detection 一致（hash 已核）；
若统一构建后 detection 变化，应重跑一次 fixed dump + M3 holdout 记录（holdout 不参与调参）。

### 6.4.5 audit v3 M4 复测（task-52：attachment 只标签，取消 component 级删除）

M4 改动：attachment 从 `continue` 删除改为候选保留 + `attachment` 标签（explained 计数仍进
`suppressed_by`）；`max_candidates` 截断移到 site 聚合之后（避免 label 残片被提前截掉）；
标签只用于统计；代码内 unit 名 grep=0。

已验证：
- kletka fixture（eval_fixed）单测 5 cases/58 assertions 全过；同 exe 两跑 kletka `audit.json`
  逐字节一致（determinism 保持）。
- 最新工作树运行中 attachment 标签已出现（kletka 97 sites 中 64 个 attachment、hanabi 150 中 46；
  `suppressed_by.attachment` 64/48 保留），证明不再删除 component。
- labels 只出现在赋值/合并/统计代码路径，无排序/过滤引用。

**holdout 评估受共享工作树 detection 漂移阻塞**：本任务期间其他 agent 有未提交的
purify/recognition 改动，同一 unit 在不同 exe 构建间 detection 不同——kletka 的
`unexplained_ink_rate` 在多次运行中从 0.0025 变为 0.1219；da_shi 的 measure/skeleton/staff
dump hash 与 task-45 fixed baseline 不一致（fixed baseline：label-aware P/R=0.9655/0.9655）。
在漂移后的 detection 上 M4 跑出的 label-aware P/R 在多次运行间从 0.9643/0.931 到 1.0/0.138
（sites 399~545），**不可作为验收数据**；也不能据此判定 M4 是否满足 holdout 门。
建议：Lead 统一构建后，用 task-45 fixed dump 重跑一次 M4 holdout（只跑一次），
以 label-aware P/R 与 fixed baseline 对比；M4 代码改动是“只增标签、不删候选”，
理论上只会增加带标签的 benign site，不影响 true_miss 召回。

### 6.4.6 M4 truth 跨 dump 重新锚定（task-56）

M4 的 purify/skeleton 行序/切格变化后，旧 truth 的 `cell` 索引在新 dump 里可能对应不同 measure
内容（直接用旧索引会制造假 FN：da_shi recall 曾掉到 0.483）。因此 truth 增加 anchor 字段并由
一次性迁移脚本重新锚定：

- annotation 新增可选 `measure_crop_sha256`（锚定后 cell 的 `measure_<cell>.crop.png` sha256）、
  `anchor_confidence`（sha 匹配=1.0 / 内容 NCC / system 位置 0.9）、`anchor_lost`（无法匹配，
  保留旧记录并报告，不静默）；bbox 尺寸变化时按新旧 crop 尺寸等比缩放并记 `anchor_scale`；
- truth 顶层新增可选 `sampled_cell_refs`（每个抽样 cell 的 old_cell/cell/crop sha/anchor 状态），
  `sampled_cells` 更新为锚定后的 cell；`anchor_meta` 记录 before/after truth sha、方法计数、system map；
- 迁移脚本：旧 `tools/assessment/reanchor_audit_truth.py`（`--old-root build/tmp/eval_fixed --new-root
  build/tmp/eval_m4 --report build/tmp/reanchor/report.json`）。匹配顺序：full crop sha256 →
  灰度 letterbox NCC≥0.92（top1/top2 有间隔）→ old system→new system（printed 首格+格数唯一，
  邻接偏移补齐）系统内位置+note 序列/NCC 校验；全部失败才 `anchor_lost`。
  注意：M4 部分 cell 的 `measure_<i>.tab.png` 与 `crop.png` 内容不一致（tab 裁片不能作为
  cell 身份），迁移只用 full crop 内容。
- eval_harness：读取 truth anchor 后先用当前 dump 的 crop sha 校验；不匹配 → `truth_anchor_stale`
  并跳过该 annotation/sampled cell（不计 FN/FP）；报告 audit 表新增 `anchor` 列
  （`ok:Ncells` / `stale:…` / `legacy`），并在表后列出 stale/lost 明细。缺 measure crop 时回退旧
  行为并标 `unvalidated`。

实测（exe build 2026-11-29 16:27，`build/tmp/eval_m4`）：

| unit | truth sha before→after | dump sha | anchor（validated/scored/stale/lost） | tp/fp_benign/fn | label-aware P | recall | unexplained_ink | explained_cov |
|---|---|---|---|---|---|---|---|---|
| da_shi_sui_xiong_kou | 4cffc417cc→cf81a39ce5 | 897e1dafee | true/26/0/0 | 28/7/1 | **0.9655** | **0.9655** | 0.0733 | 0.9267 |
| kletka | d3ad5aac98→9632881c61 | bbdbd1909b | true/6/0/0 | 0/0/0 | — | — | 0.0025 | 0.9975 |
| hanabi | 4fd3f444e8→43ba1d1faf | 32f61a15b6 | true/6/0/0 | 0/6/2 | — | 0.000 | 0.2772 | 0.7228 |

- da_shi 37 annotations 全部迁移（sha256=24 / content=11 / system=2，lost=0），label-aware P/R
  从 0.933/0.483 恢复到 0.9655/0.9655（= M3 fixed baseline，≥门 0.9655）；
- kletka/hanabi 归一化指标与旧 baseline 一致（unexplained/explained 差异 <0.0005；attachment
  label 增加属 M4 预期）；site_rate 因 M4 audit 不再删除 component 而上升（kletka 1.96、
  hanabi 10.43），属标签化预期，不是 truth 锚定问题；
- before/after 证据：`build/tmp/m4_eval_before.json`、`build/tmp/m4_eval_after.json`、
  `build/tmp/reanchor/report.json`（truth 迁移明细）与 `assessment/review/202611291646/evidence/anchor/`。



### 6.4.7 V holdout 扩为 3 首（task-58 / task-59 复锚）

按用户指定，V holdout 扩为 `da_shi_sui_xiong_kou`、`stay_with_me`、`yuai` 三首
（`eval_harness.HOLDOUT_UNITS`），三者都只 test、不参与任何阈值/规则调参。**task-59（TAB 几何
最终版落地后）用当前 exe（git `8e704131ab0e`、exe `c73345da6839…`、mtime 2026-11-29 17:30:56）
重新生成三份 fixed dump，统一放 `build/tmp/eval_fixed/<unit>/dump`（da_shi 不再用 eval_m4），
并用 `reanchor_audit_truth.py` 重新锚定：三份 truth 全部 **sha256 命中**（da_shi 37/37、
stay_with_me 33/33、yuai 36/36），**lost/stale = 0**。**

`stay_with_me`/`yuai` 只在 `HOLDOUT_UNITS`，已从 `DEV_UNITS` 移除（C2 互斥，见 6.5）；
两首的 audit/stitch 评分口径与基线不变。

- da_shi_sui_xiong_kou（17 帧，`--stitch-domain video_row`）：measure `2a42476a2394499a…`、
  skeleton `925856d2a5ebdfc0…`、staff `ef2bb8957847a7d3…`；truth sha `e828aff46247…`。
  本次 detection 输出 188 cells / 958 notes（与旧固定 dump 的 958 一致；crop 逐字节不变，
  reanchor 无需改 cell/bbox，只更新 dump 身份与 truth sha）。
- stay_with_me（12 帧，`ordered_sequence`）：measure `21073d9104e29e8b…`、
  skeleton `765285740e75b1aa…`；truth sha `bfe9f6b83af4…`。TAB 几何改动后该单元
  measure/skeleton 输出未变（crop sha 全同），基线保持。
- yuai（7 帧，`ordered_sequence`）：measure `df79eba1c251a8fc…`、skeleton `c4af9b4bdb208365…`；
  truth sha `e6792dc2bc1d…`；同样检测输出未变，基线保持。
- 三首 fixed dump 均已更新到 `build/tmp/eval_fixed/manifest.json`（git/exe sha + 各 dump 文件
  sha256）；truth 标注带 `measure_crop_sha256`，harness anchor 校验 `ok:Ncells`、stale 0。
- 最小 stitch truth（可选）本轮**未建**：stay/yuai 的 assembly pair 未人工核对，按 `unverified`
  处理，不写伪 truth；da_shi stitch truth 仍有效（row P/R=1.0、unique 45/45）。

统一报告（`build/tmp/holdout_baseline/benchmark_r59.{json,md}`，三首都在 eval_fixed，无需
`--dump-override`）：

| unit | split | dump sha | truth sha | anchor | tp/fp_benign/fn | label-aware P | recall | unexplained_ink | explained_cov | site/100sym | by_label |
|---|---|---|---|---|---|---|---|---|---|---|---|
| da_shi_sui_xiong_kou | holdout | 897e1dafee | e828aff462 | ok:26cells | 28/7/1 | **0.966** | **0.966** | 0.073 | 0.927 | 11.419 | true_miss 28 / benign 7 / unknown 1 |
| stay_with_me | holdout | ac45dfbcf8 | bfe9f6b83a | ok:8cells | 8/6/0 | 0.296 | 1.000 | 0.059 | 0.941 | 12.619 | true_miss 8 / benign 6 / unknown 19 |
| yuai | holdout | cb658e2774 | e6792dc2bc | ok:8cells | 10/6/0 | 0.333 | 1.000 | 0.099 | 0.901 | 19.762 | true_miss 10 / benign 6 / unknown 20 |

读法：da_shi 恢复/保持 **0.9655/0.9655**；stay/yuai 与 task-58 基线完全一致（0.296/1.0、
0.333/1.0）——两首的 detection 输出在 TAB 几何改动前后逐字节相同，故波动为 0。stay/yuai 是
**最小 truth**（8 cell/曲），unknown 占比高（19/20），P 被 unknown 拉低（label-aware 口径把
matched unknown 计入 FP_other）；holdout 用途是“防回归 + 只看趋势”，不作为单次验收绝对值；
da_shi 仍是主 holdout。后续扩 truth 时优先把 unknown 逐条人工判定。



### 6.4.5 audit 只保留像素覆盖率统计（task-80）、candidate 兼容壳与恒零指标删除（P2-8）

C++ audit 已删除 uncovered candidate/site 检测（task-80），只保留 `explained_coverage`/
`unexplained_ink_rate`/`mask_coverage_*`/`residual_ink_pixels` 等像素统计。P2-8 进一步删除
候选兼容壳：`ResidualCandidate`、`CoverageAudit::candidates`、`CoverageMetrics::candidates_removed`、
`ResidualGuess`/`residual_guess_name` 从 API 删除；`audit.json` 不再输出 `cells[].candidates`、
`summary.cells_with_candidates`/`candidate_total`、`metrics.candidates_removed`
（`schema_version` 仍为 1，只删恒空/恒 true 字段；见 `docs/spec/measure_spec.md` §5）。
P2-8 续（task-30）：`CoverageMetrics` 的 `site_count`、`site_rate_per_100_symbols`、
`site_area_deg2_median`/`p90`、`attachment_components`、`attachment_ratio`、`clipped_rate`、
`by_label`、`suppressed_by` 及 audit.json per-cell/summary 对应字段全部删除（`schema_version`
仍为 1，breaking removal）；保留 `unexplained_ink_rate`/`explained_coverage`/`mask_coverage_*`/
`mask_undercover_rate`/`residual_ink_pixels`/`symbol_ink_pixels`/`residual_components`/
`detected_symbol_count` 等真实指标。harness `normalized` 与 audit 报告表同步只保留
`unexplained_ink_rate`/`explained_coverage`；§6.4/§6.4.1 等历史表中的 site/attachment/clipped
列为 P2-8 前运行记录，不再产出。
影响：
- CLI `measure.done`/`run.finished` 不再有 `audit_candidates`/`audit_cells_with_candidates`
  （保留 `audit_warnings`/`audit_skipped`）。
- assessment 报告不再输出 `audit_candidates`/`audit_cells_with_candidates`/
  `audit_candidates_by_guess` 列；measure 表列改为 `audit ratio`（`audit_uncovered_ratio_max`），
  dev-only smoke 表列改为 `audit ratio`（`ratio_max` + `warnings`）。
- `eval_harness` 仍加载 audit truth，但 audit 行一律
  `skipped=true, reason="audit_candidates_removed"`（`truth_annotations_skipped` 记录被跳过的标注数），
  不计算/报告 site P/R/F1，也不再校验 anchor；归一化指标仍输出。旧 dump 的候选/site 字段忽略、不崩。
- assessment 硬门（9/9）不读取 audit candidates/site（只做 smoke/record-only），不受影响；
  da_shi/stay/yuai 的 audit truth 保留在仓库（不修改），仅评估时按 skipped 处理。
- §6.4/§6.4.1/§6.4.5 M4/§6.4.7 的候选/site P/R 表为历史记录（P2-8 前的运行结果）。
- 全量 assessment 由 Lead 统一跑复核。

### 6.5 旧 holdout 流程（unit-level，历史记录，已废止）

1. `eval_harness.HOLDOUT_UNITS` = `("da_shi_sui_xiong_kou", "stay_with_me", "yuai")` 三首；
   `DEV_UNITS` = `("kletka", "night_dancer", "old_man_and_sea", "staff_gallery", "hanabi", "parade")`；
   两者显式互斥（`yuai`/`stay_with_me` 只在 holdout，不再出现在 dev 清单），模块加载时断言
   `DEV ∩ HOLDOUT = ∅`；新 V 曲目默认先加入 holdout，不参与任何阈值/规则调参；holdout 只在
   改动完成后评一次，不按 holdout 结果回调阈值；
2. 调参只在 `--split dev`（当前 6 首，见上）上做，记录 audit/stitch 指标变化；`--split all`
   默认评估 holdout+dev 全部 9 首，`--split holdout` 只评 3 首 holdout（harness 报告头打印
   `dev_units`/`holdout_units`/`selected_units`）；
3. 每个候选改动在 holdout 上只评估一次（`--split holdout`），报告跟 baseline 对比；
   holdout 指标变差即回退，禁止按 holdout 结果反复试参；报告必须显示 split/domain/
   `truth_sha256`/`dump_sha256` + `anchor` 状态；dump 应来自已登记的固定 dump
   （`build/tmp/eval_fixed` 或经迁移脚本重新锚定的 `build/tmp/eval_m4`，与 manifest 的
   exe/git sha 一致），否则该次比较无效；`truth_anchor_stale` 的 cell 不计入 FN/FP；
4. 新增 truth：优先补 audit 抽样 cell（含 `audit_missed`）与 stitch pair 集；truth 文件走评审，
   不按检测器输出反推；
5. 稳定后再把新 V 曲目从 holdout 移入 dev；报告注明 holdout 名单与 baseline 版本。

### 6.6 限制与后续

- truth 是**小集**：precision/recall 只对标注抽样 cell 有效；0 候选样本 precision 无分母（记 None），
  recall 只有 `audit_missed` 时可评；label-aware P 与 legacy raw P 同时报告（benign 不计 FP 是
  label-aware 口径；未标注候选只在 legacy raw 里算 FP）；
- truth anchor：改 purify/skeleton/measure 切格后必须用迁移脚本重新锚定 truth 并更新
  `measure_crop_sha256`；harness 对 stale truth 标 `truth_anchor_stale`（跳过而非假 FN）。
- detection 固定：`build/tmp/eval_fixed`（生成物，不入库）由 manifest 记录 git/exe/dump sha；
  M3 比较必须复用同一份 dump，算法变更后应重新生成固定 dump 并显式记录新旧 sha；
- stitch truth 的 frame/band 引用依赖 purify 行模式分段输出；Phase 1 应独立冻结 band 表；
- harness 不改 C++；归一化指标以 C++ `audit.summary` 为准，truth 侧 ink 权重仅作交叉校验；
- 扩充顺序：da_shi 剩余 cell → hanabi 全部 69 cell 抽样 → night_dancer/old_man P scan → 新 V holdout。

## 有序 V 审核前置清理（2026-11-29）

- 页面 review 归因：da_shi page_001 拼贴的**主因是 video_row 内容重排**（重叠帧行被重新打包、
  跨帧重复行进入同一页），UI/标题是次因。
- 新有序语料（前端强制有序图片）走 `stitch_domain=ordered_sequence` + `music_roi_trim=true`：
  拼贴前按谱线组裁掉 ROI 外标题/顶栏/底栏；ROI 内 UI 用 ui_profile/mask 抹白。
- 回滚：`music_roi_trim=false` 恢复旧 ROI 外不裁行为（页收口仍按内容框裁白边）。
- 旧 V 单元（P/hanabi/stay/yuai）在默认关闭下与基线逐字节一致；新语料 page_001 由 Lead 复核。

## 有序 V 页边界（2026-11-29, task-65）

- 默认 `preserve_input_pages=true`：ordered_sequence 每个输入图/帧独立成页，页序=输入页序；
  输出尺寸仍 ≤ max_side（单图超高在帧内切/降采样）。
- A/B（默认 on vs 关）：
  - da_shi ordered_sequence：on=17 页（17 张输入图一图一页），off=6 页（按 max_side 跨帧打包）。
    page_001 复核路径见 review 时间戳目录（单图一页后 page_001 只含第 1 张图系统）。
  - hanabi：on 4 页 / off 2 页，skeleton 13 systems/69 measures 两者一致。
  - stay：on 17 页 / off 3 页，30/120 一致。
  - yuai：on 8 页 / off 2 页，16/83 一致。
  - P/kletka 等扫描路径不走 system_stitch，不受影响（17/65 不变）。
- 归因：页数变化只来自页边界；skeleton/measure 计数不变（按印刷号/内容读数，与分页无关）。

## cut-plan 接线（task-75）

- `stitch_systems_ordered` 现在按 `plan_pages()` 的 CutPage 逐页 render；page 元数据
  `cut_page_index/cut_first_band/cut_last_band/cut_preserve_input_pages` 随页输出，供页门/复核。
- 页宽=该页输入帧宽；single band 超高/坏 span → `cut_plan_fallback` 显式回退（旧增量 flush），
  不静默缩放；legacy（`preserve_input_pages=false`）走按高度打包。
- 修复要点：页间 flush 后必须把 page.image.width/mask 重置为该页 band 宽度，否则宽帧输入
  会按全局 min 宽越界（da_shi/stay/yuai 曾 SIGSEGV）；改 StitchedPage 布局后必须 clean rebuild
  （stale object ABI）。
- A/B：da_shi ordered 17 页/page_001 第一图；legacy 6 页；hanabi/stay/yuai 页数 4/17/8 与
  skeleton 计数不变；P 3 页不变。

## preserve 页序修复（task-77 / 2026-12 行序修正）

- 复现：stay/yuai ordered_sequence purify report `pages[].source_id` = 0,1,2,3,4,3,5,4,5...（同帧页被后帧页夹开）。
- 根因：dedupe/merge 的 kept=ref 替换让 deduped band 序列不再按 source frame 单调；cut plan 只按“连续同帧”切页。
- 第一次修复（task-77）：按 source_frame 稳定排序后再 plan/render —— 页不再夹开，但把“内容取自后帧的行”
  整行挪到后面的页里，破坏了谱面顺序（yuai M26-30 排到 M31-34 之后、M44-48 排到 M49-53 之后）。
- 现行修复：`BandRef::page_group` 记录行**首次出现**的输入帧，去重替换只换内容版本、不改页归属；
  plan/render 按 page_group 切页（不再按内容帧排序）。内容被相邻帧完全覆盖的冗余帧不产页，计入
  `report.dropped_frames`（与整帧路径同义）；assessment 页门按“页数+冗余帧 >= 输入帧数”校验。
- A/B：yuai 6 页/16 systems/83 cells（原 8 页/15/78，且 recover 被误删的 64-68）、da_shi 16 页/47/199
  （冗余帧 1）、stay 12 页/32/133、hanabi 4 页/13/69；P 扫描路径不变。

## staff truth 显示格 ↔ 小节映射（2026-12 修复）

- 问题：`staff.py::cell_to_bar` 只用 skeleton 读出的 `printed` 号再顺序补号。视频/压缩谱面里
  印刷号大多读不出，还会把多小节休止符（"2"）误读成小节号，加上多小节休止把 N 小节压成 1 格，
  映射会整体错位：hanabi 69 个显示格被映射到 1–19/52–70/71–96，truth 的 20–51、97–107 被报成
  `missing bars`，`head_recall 115/303`、`extra 43` 全是错位比较的假象（review 图本身是完整的）。
- 修复：truth 与 skeleton 的显示格同源（同一套显示序、含多小节休止压缩），**数量一致时按顺序
  一一对应**；truth 只覆盖部分显示格（old_man 的 scope 子集）时回退到 printed/顺序推。
- 结果：hanabi staff 全对（heads 303/303、extra 0、bars 69/69），assessment 9/9 pass；P 各单元
  数值不变。教训：多小节休止/印刷号乱码的语料不能靠“读号+补号”建立 truth 映射。

## 阈值校准 registry（C4 第一阶段 + measure 系第二阶段，2026-12-16）

> 计数注（2026-12-22 B1 最新）：当前 registry **449** 条（skeleton 114 + measure 136 +
> constexpr 199）、`StaffSymbolOptions` **106** 字段（`Stems` 9、`Beams` 20、`Flags` 16）、
> measured 2 / derived 67 / legacy 380；raw evidence calibrated 2 / comment_only 31 / uncalibrated 416；
> admission 预算（`--freeze` 后）uncalibrated 363、comment_only 17、unmeasured 380、
> owner/selection 379、px 规则 0 + 豁免 18、px legacy 58、rules_total 449。B1（2026-12-22）：head 改 BLSME 6 原型
> （3 proposal + 6 复核，frame 与匹配图分离、资产 `kHeadClassFrames`、`solid_enough` 空/低墨拒绝）、
> rest 改 BLSME 11 原型（4 proposal + 7 verifier，
> 16/32 整字形模板、无 hook）；删除旧 rest 9 条 + `kCoarseNccMin`/`kNccMin` + `compact_templates`，
> 新增 rest 9 条模板门（含 task-29 C3 hanabi 修复的 16/32 short verify coverage 单列
> `kRestShortVerifyMinCoverage=.90`；假 16th .851–.884 vs 5 单元真 16/32 最低 .922）、
> 改 4 个 head 阈值、加 3 个 head proposal floor（`.53/.50/.35` = 入口
> `.58/.55/.40` − .05；B1 总 new/changed=16，全部 derivation、非 measured）；
> `kSolidNccMin=.72`/`kHollowNccMin=.55` 仍 legacy。`RestThresholds` 只剩 global 9 键，`types`
> 84 槽位与 `RestTypeSpec` 已删除（2026-12-20）；whole/half 小矩形门 9 项 + rest 模板门 9 项
> 为 18 条 rest derived（B1 另有 head 4 个改值 + 3 个 proposal derived）。悬空符干合成救援与 `Stems::rescue_*`
> 2 字段已删除（2026-12-20，`Stems` 11→9），Otsu 未命中时改用已有 hysteresis 二值图重试同一套
> Stems 门。下文 414/125/95/391/411/292 等数字为 2026-12-16 至 2026-12-19 早段的历史快照，
> 保留作当时记录；历史段中的 `compact_templates`、`rest.template.extra_hook_gate` 等已在 B1 删除。

- 目的与边界：按 `docs/plan/20261214_architecture_algorithm_plan.md` C4 先冻结统计口径并登记
  阈值/样本引用的 provenance；**不改阈值/算法/判定**，registry 是离线数据/文档，不参与运行。
  第一阶段登记 SkeletonThresholds/constexpr/样本引用；第二阶段把 measure 的 4 个阈值型结构
  可解析标量默认值纳入（schema 2）。机器可读 `tools/calibration_registry.json`；人读
  `docs/spec/calibration_registry.md`（由 `tools/calibration_registry.py --render` 生成）；
  校验 `tools/check_calibration_registry.py`。
- 冻结口径（`c4.2-2026-12-16`）：
  - thresholds（skeleton）：`SkeletonThresholds` 8 组 / 114 键，与
    `tools/check_spec_counts.py` 同解析（4 空格 struct 组 + 8 空格字段；22 键 TOML 可配 +
    92 层内常量）；registry 114/114 键、8/8 组已登记，值/类型/单位（键名后缀推断）/
    `config_key` 与 `include/aiaomr/skeleton/api.hpp` 双向校验。`check_spec_counts.py` 口径
    保持 114/8 不变，measure 结构单独计数。
  - measure 阈值结构（第二阶段）：`include/aiaomr/measure/api.hpp` 的 4 结构 / 14 组 /
    125 字段全部登记并与源码双向校验——`AuditOptions` 1 字段（根级标量单键成组）、
    `StaffSymbolOptions` 8 组/95 字段、`RestThresholds` global 1 组/9 字段、
    `MeasureThresholds` 4 组/20 字段；默认值解析 `double/int/bool` 字面量；单位按后缀/
    字段名/注释推断（`bool` 开关 `compact_templates` 记 `bool`、`precision_min` 记 `score`；
    `unrecorded` 0，不编造）；仅 `RestThresholds::global` 9 键映射
    `configs/measure.toml` `[measure.rests]`，其余 116 键为结构默认值；`RestThresholds::types`
    7×12=84 个位置聚合值未建立行号→类型映射，明确列为 `measure_unregistered`/`out_of_scope`
    （不编造、不静默丢；行变化由快照检出）。
  - constexpr：7 个 src 生产层（排除 tests 与生成模板）+ `include/aiaomr/*/api.hpp` 的非
    `//` 注释行共 283 条声明 / 273 唯一名；登记阈值候选 197 条（194 名；含 `int kX[]{...}`
    整型数组字面量 `kGeometryThresholds`/`kFallbackSkewThresholds`，`default` 记数组）；按显式名字表豁免
    106 条（格式/几何不变量 41、运行限制 53、机械像素 8、哨兵/数值保护 4），未分类 0；另有 69 行非数值
    constexpr（`const char*` rule_id、`std::array`/`string_view` 等）不在数值口径内、未登记。
  - 样本引用：同范围 139 行（src 125 + api 14；含样本名 51 行 = src 45 + api 6）；保守映射
    29 行 → 23 条规则（注释块只映射其后
    第一条声明），未映射 110 行逐行给原因（api 注释未紧贴已登记阈值/constexpr 声明的 8 行
    保持 unmapped）。
- 证据现状（2026-12-18 单位/px + wave 1 + wave 2 + wave 3 后）：skeleton 114 + measure 125 +
  constexpr 175 共 414 条规则中 `calibrated=2`、`comment_evidence=21`、`uncalibrated=391`；
  `owner=unassigned 411`、`selection_method=unrecorded 411`；`unrecorded` unit 0（measure 组级记录另 14 条，不计入
  规则证据计数）。源码注释里的零散实测数字（如 head 的 p25/med）未整理成可复核分布，
  **未编造 p25/median**；checker 对缺 measured 证据只 WARN（`--strict-evidence` 才 fail）。
- 未覆盖（如实登记，不冒充完成）：`RestThresholds::types` 的 84 个位置聚合值（仅登记 global
  9 键）；B6 trace 已接入 C6/ablation，B6-2 已声明具名检查规则的观测预算
  （observed_max、enforced=false；见 §3.4 与 `measure_spec.md` §4.2），C3 分布标定与
  C4 measured/provenance 仍待补；B6-2 改动 measure 源码/删除 constexpr 后 registry 需
  `python tools/calibration_registry.py --build` 重建（未重建前 `check_calibration_registry.py`
  会报行号/计数 drift）；`check_calibration_registry.py` 尚未接入 `cmake/Health.cmake`
  （由 root 决定）。
- 复现：`python tools/check_calibration_registry.py --verbose`（当前 exit 0）；
  `python tools/calibration_registry.py --inventory build/tmp/c4/inventory.json`（只读口径）；
  `python tools/calibration_registry.py --build`（源码/measure api/measure.toml 变动后重建）；
  `.venv\Scripts\python.exe -m pytest python\aiaomr_assess\tests -q`；`python tools/check_spec_counts.py`。
- 风险：registry 是 2026-12-16 快照（并行 B6/P2-8 若改 api/源码，checker 会报 drift，合并后
  重跑 `--build`）；自动分类按名字 + 显式豁免表，不判断规则语义；measure 单位靠后缀/字段名/
  注释推断，`unrecorded` 不编造；`comment_only` 不等于已标定。

## 配置单源 + spec 默认值覆盖（A6 第二阶段，2026-12-16）

> 历史快照（2026-12-16）：下文“8 项 / 292 字段”含 `RestThresholds::types` 84 槽位；
> 2026-12-20 已删除该槽位及 2 个符干救援字段，当前为 **7 项 / 219 字段**（`[measure.rests]` 仍 9 键）。其余 A6
> 结论（config 单源、spec 覆盖 53/53）仍有效。

- 目标/边界：沿用 A6 第一阶段（`e63084a`：层 loader 唯一键清单/校验、`--config` 深合并、缺/坏
  TOML 报错）；本轮只收口 `check_config_defaults` 的 spec 覆盖与配置面归属，**不改任何阈值/
  默认值/行为、不新增 config 键、不动 loader 解析**。按 D6：运行面进 TOML；算法阈值保留
  `api.hpp` 结构体默认值 + C4 registry。
- 覆盖 before → after（`python tools/check_config_defaults.py --quiet`）：
  recognition 6/7 → 6/7（唯一 skip：`string_count` 映射 `optional<int> string_count_hint`，无结构体
  默认值，spec 已写明）；purify 13/13 → 13/13；skeleton 2/24 → 24/24；measure 0/9 → 9/9。
  合计 `checked=53 ok=52 drift=0 skip=1 uncovered=0 spec_covered=21/53 → 52/53`
  （52/53 为全部非 skip 键；唯一 skip 显式登记）。
- 改动：`docs/spec/skeleton_spec.md` §4 补 22 个可配阈值默认值表（common/lines/split/crop，
  与 `api.hpp`/`configs/skeleton.toml` 三方一致）；`docs/spec/measure_spec.md` §配置默认值补
  “显式豁免”小节，并修正 checker 章节 token（`ReadOptions` → `configs/measure.toml`，此前 9 键
  表存在但未被审计）；`docs/spec/recognition_spec.md` 写明 `string_count` skip 原因；
  `configs/*.toml` 仅注释。无键/默认值/行为变化。
- 显式豁免（不进 TOML；`tools/check_config_defaults_lib/exemptions.py` 校验结构存在与字段数）：
  skeleton `SkeletonThresholds` 的 `header` 28 / `marks` 33 / `printed` 17 / `count` 14（共 92）；
  measure `StaffSymbolOptions` 95（8 组）、`AuditOptions` 1（`min_uncovered_ratio=0.06`）、
  `MeasureThresholds` 20、`RestThresholds::types` 7 类 × 12 = 84（可选
  `[measure.rests.types.<kind>]` 由 loader 读取，configs 不写默认键）；合计 8 项 / 292 字段。
  `StaffSymbolOptions`（`read_staff_cells` 的 `= {}` 默认参数，`include/aiaomr/measure/api.hpp`；
  原 CLI `staff_stage`）/`AuditOptions` 不接 TOML loader：按 D6 留结构默认值（C4 registry 已登记
  125 个 measure 可解析字段），避免只接 1 个 Audit 键或 95 键大部未接的 half-config；后续若
  整组接入再同步 spec/checker/测试。
- checker 强化：非显式 skip 的 TOML 键缺 spec 默认值报 `UNCOVERED` 并 exit 1（此前只打印
  `spec_covered` 仍 PASS，21/53 长期静默）；豁免项结构/字段数漂移同样 exit 1。新增
  当时新增 `tools/tests/test_check_config_defaults.py`（10 例，已随 2026-12-19 清理删除）；
  `src/measure/tests/api/rest_config_test.cpp` 补 9 个全局键 +
  12 个 types 字段逐键覆盖；`src/skeleton/tests/api/config_test.cpp` 补 22 个阈值键逐键覆盖。
- 复现：`python tools/check_config_defaults.py --quiet`；`python tools/check_spec_counts.py`；
  `health_config_defaults` 由 ctest 运行（原 checker 自测已删除）。
- 未做/风险：StaffSymbolOptions/AuditOptions/MeasureThresholds 仍无 TOML loader（有意，见上）；
  `RestThresholds::types` 默认值不在 `configs/measure.toml`（C4 registry 仍 `out_of_scope`）；
  本轮未改 api/constexpr/config 键，C4 registry 无需因本轮重建；新增 C++ 测试待 root 构建执行。

## PX-1 绝对 px/luma/chroma 阈值门禁（2026-12-16）

- 目的：把 `threshold_policy.md` §1 从文字纪律变成 fail-closed 门禁，并把 C3 修复引入的高风险绝对阈值
  迁移为尺度无关量（不改默认行为/JSON/GP5 字节；C3 只作回归）。
- 门禁：`tools/check_px_thresholds.py --strict`（health `health_px_thresholds`，共 7 项）+ 清单
  `tools/px_threshold_manifest.json`（PX-1 的 C4 扩展，**inventory 非 calibration**）。扫描生产
  `src/**`（非 tests/模板）+ `include/**`：`*Px` 常量、绝对光度名常量、显式光度访问器上的内联字面量
  （`luma_*`/`chroma`/`gray.at`/`row[x]`…）、候选/采样窗口常量、`cv::blur` 固定核。未登记候选→fail；
  改值/过期条目/legacy 数超 `LEGACY_BUDGET`→fail；坐标/索引/循环边界与 `<0` 守卫不进入候选。
  当前 74 条候选全部登记：legacy 59（`legacy_threshold` 58 + `legacy_fixed_kernel` 1）、
  `operational_limit` 13、`mechanical` 2；全部 uncalibrated（不冒充 calibrated）。`--strict` 额外要求
  owner/derivation/expiry、C4 rule_id 源文件与值一致、calibrated 必须有 observed
  `{p25, median, n_pos, n_neg}`（正负样本均 >0）；机械/运营豁免必须给 `why_not_decision`。
- 迁移（第一批，C4 规则由 `calibration_registry.py --build` 生成；owner/selection_method/observed 见
  `tools/calibration_registry.json` 与 `docs/spec/calibration_registry.md`）：
  - V 边带：`kSolidRunMinPx=250` → `kSolidRunMinPageFraction=0.10`（`unit=ratio`；`run >=
    lround(0.10×max(w,h))`，2560×1600=256；V rotate/rotate×scale 0.7/1.4/2.0 实测伪影游程比例
    0.95–1.0、触边非伪影 <0.10、非触边谱线最长 ~0.49 不参与）。
  - 休止残条：`1px` → `0.05·deg`（`unit=deg`；原生 deg 20–30.5 只认 1px，1.4× deg≈28–43 放到 2px；
    2px 残条在 deg=20 仍合并、deg=40 不并入扁平字形且高块仍合并）。
  - 线距并组：`±1px` → `ceil(kSpacingGapToleranceRatio×前 gap)`，`kSpacingGapToleranceRatio=0.05`
    （`unit=ratio`；观测 14329/14374 对相邻 gap 落内、staff/TAB 中位比 1.46–1.57 不并组；1.4× 的
    2px 抖动单测锁定）。
  - `seam_dedupe` 的 5×5 裸循环显式化为 `kRowNoiseSmoothHalfSpanPx=2`（`unit=px`，**legacy_fixed_kernel**
    /uncalibrated，待按 deg/scale 迁移；数值不变）。
- 剩余（未做/风险）：tint 的 `kMinChroma 8`/`kMinBright 120`/`kStrongChroma 60`/p25≥4/5×5、head
  `kMaxCoarsePeaks=64`、`kMinNoiseSamplePixels=4096` 及 40+ 条存量绝对光度/px 门仍为 legacy
  （清单逐条 owner/derivation/expiry=2027-06-30，uncalibrated）；`check_px_thresholds` 不做完整
  AST/数据流分析，内联几何谓词（如 `box.height <= N`、`gap <= N`）不在硬门候选内（靠迁移/评审与
  `--strict` 证据字段约束）；C1 测试集尚未补齐真 GP5 单元（S 暂缺；仅测试集扩充缺口，
  不阻塞本项；旧 holdout 计划已归档），C3 只作回归。
- 验证（2026-12-16，手工重链 probe：改动 TU 新 obj 优先于静态库 + 既有对象；before=HEAD 构建）：
  baseline 5 单元（kletka/night_dancer/old_man_and_sea/staff_gallery/hanabi，到 write）**5/5 逐字节
  identical**（仅 purify/report.json 计时键剥离），且 before 与 `wave24_run` 5/5 identical；C3 12 代表
  **12/12 identical** + 追加光域/压缩 11 条（jpeg_q50/q80、contrast_p10、noise σ8/15）**11/11
  identical**；P rotate ±2° **6/6 identical**（F1 1.0）；V rotate×scale（hanabi/da_shi ×
  ±2° × 0.7/1.4/2.0）**12/12 identical**（exit 0；hanabi p2 0.7/1.4 F1 .998/1.0 过内容门，p2 2.0
  F1 .892 与 m2 三档 .538/.519/.926 为既有残差，before/after 同；da_shi 无 accuracy truth 仅结构/
  audit 记录）。即迁移在网格上行为等价；相对阈值的边界由新增单测锁定（旧代码下红：border 640 页
  0≠期望、spacing 49>33、rest 2px 残条被并入）。purify 122 cases、measure 148 cases 全过（probe）。

## RESCUE-1 rescue/override 消融与 keep/fold/delete（2026-12-16，历史；开关与名称已由 DE-RESCUE 移除）

- 目的：回答“8 条保留 rescue/override + 未 trace guard 能否删/合并”；先做 disable-all 与逐条
  消融，再只对无独立贡献/可被主判定覆盖的项 delete/fold，**不改阈值、不牺牲准确率、不改默认
  staff/rests/measure/audit/GP5 字节**。
- 实验开关：`src/measure/internal/rescue_ablation.hpp` 读 env `AIAOMR_RESCUE_ABLATION`
  （unset/off=默认不变；`all`/`rescue`/`guards`/逗号 token 逐条；**非 CLI/配置/产品开关**，不写
  事件/JSON）；关闭行仍写 trace attempts（passed=false/reason=ablation_disabled）。协议
  `tools/assessment/protocols/rescue_ablation.py`（`common.run_cli_measure(env_extra=...)`；
  `_cli_env` 剥离外部同名 env）跑 baseline5（到 write）+ C3 12 代表 + holdout3
  （da_shi/stay_with_me/yuai），比较 dump+GP5 字节、staff/rests 计数、trace accepted 与
  staff/measure 指标；`--reuse-default` 复用对照。
- disable-all（20 runs）结果：`tab_note_f1` 与 baseline5 staff truth（heads 1894/1894、hollow
  49/49）不变，但结构损失真实：rests 862→617（16th 221→0、32nd 24→0；baseline staff_gallery
  -30 且 GP5 变，da_shi -20、stay -100、yuai -35）；da_shi noteheads -38（其中 hollow -2）；
  C3 old_man screenshot -1 head；full_bar 44→0（仅 rests.json/annotations 变，GP5 不变）。
  baseline5 的 offstaff_tolerance accepted 多为可被其它候选替代的重复候选（truth 不变）但 C3
  old_man screenshot 真丢 1 head；narrow/solid_interior 会改变 staff 框选择。
- 逐条（baseline+holdout 8 runs；C3 另跑 offstaff/narrow）：`solid_interior` acc-36（da_shi
  heads -36）；`solid_offstaff` **acc+0、noteheads/rests/GP5 0 差异，仅 trace pass -15**；
  `hollow_gate` acc-2 与 `whole_note_geometry` 同 2（38 canonical 全 co-pass，da_shi hollow -2）；
  `hollow_coverage_narrow` acc-6、old_man/da_shi staff 框+audit 变（无 count 差）；
  `offstaff_tolerance` acc-236 但 baseline+holdout 仅 trace 变、C3 old_man screenshot -1 head；
  `extra_hook_gate` rests -185（16th/32nd）、GP5 staff_gallery 变、acc-193；`tab_unavailable`
  0 触发（canonical accepted=0，all-archived 10）；`full_bar` 仅 full_bar flags -21；其余 5 guard
  （`full_bar_fallback`/`template_replace`/`template_blocked`/`multi_suppressed`/
  `multi_rest_gate_skipped`）20-run 矩阵 0 diff。
- keep/fold/delete：
  - **delete** `head.rescue.solid_offstaff`（0 accepted；canonical 20807/240/0、all-archived
    54034/620/0；逐条消融真实输出 0 差异；`test_head_scan_rescue` 离谱线用例不依赖它）；
    删 row/状态/`kOffStaffInteriorInkMin`/trace 预算，拒绝回落到 `solid_interior` 归因。
  - **fold** `head.rescue.hollow_gate` → `head.rescue.whole_note_geometry`（raw≥0.40 入口并入；
    38 accepted 全 co-pass；`kHollowGeometryRescueNccMin` 保留；预算 75 删除）。
  - **fold** `rest.override.tab_unavailable` 行为进 `evaluate_rest_glyph` 的 tab_clear gate
    （`RestGlyphContext.tab_abstain`；`rests.cpp::tab_clear` 只观察重叠；trace/预算/元数据不变）。
  - **keep** `head.rescue.solid_interior`、`hollow_coverage_narrow`、`whole_note_geometry`、
    `head.override.offstaff_tolerance`、`rest.template.extra_hook_gate`（均有真实命中/输出）
    与 `rest.override.tab_unavailable`（trace+行为保留，canonical 0/archived 10）。
  - **keep** 未 trace guard（已在 `rest_decision.hpp` 单表；full_bar 触发 flags，其余 5 个矩阵
    0 触发但为行为保护，保留且不恢复 trace/预算）。
  - 保留 trace 规则 6 条（head 4 + rest 2；B1 2026-12-22 删除 `rest.template.extra_hook_gate` 后
    当前为 5 条 = head 4 + rest 1）；head `rule_budgets` 6→4（offstaff 679/narrow 55/
    solid_interior 24326/whole 19；rest 2 条不变）；trace 元数据除删/折行外相对顺序不变。
- 验证（final root build，exe sha `E8B39657…`；20-run 矩阵在仅差内部计数常量改名/重链的
  `3444008B…`、`8BDA6C45…` 上跑；root 最终 exe 的 baseline5 与 C3 12 相对 before **仅
  `head_decision_trace.json` 不同**，measure tests 150 cases / 15579 assertions 全过）：
  default 20-run 与 before **仅
  `dump/staff/head_decision_trace.json` 不同**——逐条剖开后仅少了 `solid_offstaff`/`hollow_gate`
  行（含因此变空的 cells/summary 计数）与 `rule_budgets` 6→4；其余 trace 条目/顺序/字段及
  staff/rests/measure/audit/skeleton/writers/rest trace/GP5 **20/20 逐字节相同**。默认
  `aiaomr_measure_tests` **150 cases / 15579 assertions 全过**；`AIAOMR_RESCUE_ABLATION=all`
  12 cases 失败（均为断言默认行为的用例：test_decision_trace 2、test_head_decision、
  test_head_scan_rescue、test_multi_row_keep、test_rescue_ablation；预期，非产品回归）。
  final `all` 复跑（20 runs）与 before disable-all 同结构损失（-39 heads / -2 hollow /
  -245 rests / -44 full_bar），剩余 6 条规则（B1 后 5 条）trace 的 accepted 贡献：solid_interior -36、
  whole_note_geometry -2、narrow -7、offstaff_tolerance -1（+C3 -1 head）、extra_hook -269；
  tab_unavailable 本矩阵 0 触发（canonical 0/archived 10）。`check_format`/`check_layers`
  （default+strict）/`cl /Zs` 8 TU 通过；协议 pytest 27 passed。全量 pytest：
  **448 passed / 5 skipped / 36 failed**，失败全部在 `tools/tests/test_calibration_registry.py`
  （删除 constexpr/行号变化导致的 C4 registry drift；本任务未碰 `tools/calibration*`，由
  root/CAL-1 `--build` 重建后复核）。
- 未做/风险：C1 测试集尚未补齐真 GP5 单元（现有 3 个遗留 holdout split 单元仅 audit/stitch
  最小 truth；S 暂缺）——测试集覆盖缺口，不影响已完成的消融/回归结论，也不是任何事项的
  前置/阻塞；C4 registry 需因删除
  `kOffStaffInteriorInkMin`/行号变化重跑 `--build`（本任务未碰 `tools/calibration*`）；5 个 guard
  在矩阵 0 触发不等于永不触发；矩阵 C3 只跑 12 代表 + 4 条关键规则，未重跑 109 全量扰动。

## DE-RESCUE：删除消融开关，清理 measure 的 rescue/override 概念（2026-12-17）

- **为什么删开关**：`AIAOMR_RESCUE_ABLATION` 是 RESCUE-1 的一次性内部实验开关（只由 env 注入；
  非 CLI/配置/产品功能），只服务 disable-all 与逐条消融；证据已产出（上节），6 条保留规则（B1 后 5 条）均有
  真实命中，不能为净行数删除。开关已无消费者，继续留在生产只会增加分支/环境变量/“救援”概念
  漂移，因此**从生产、测试、协议彻底删除**（不保留 131 行实验机制）。
- **删除**：`src/measure/internal/rescue_ablation.hpp`、`test_rescue_ablation.cpp`、
  `tools/assessment/protocols/rescue_ablation.py`；全部 `disabled_by_token`/
  `ablation_disabled` 分支；`common.run_cli_measure(env_extra=...)`、`_cli_env` 对
  `AIAOMR_RESCUE_ABLATION` 的剥离与 `env_extra` 返回字段（恢复 RESCUE-1 前形态）；协议
  `rescue_ablation` 测试 3 条。历史 `ablation*.json`/`pilot_summary.md`/plan 附录 AD 不改。
- **rule_id 映射**（判定逻辑/阈值/顺序不变）：`head.rescue.solid_interior`→
  `head.check.solid_interior`；`head.rescue.hollow_coverage_narrow`→
  `head.check.hollow_coverage_narrow`；`head.rescue.whole_note_geometry`→
  `head.check.whole_note_geometry`；`head.override.offstaff_tolerance`→
  `head.placement.offstaff_tolerance`；`rest.override.tab_unavailable`→
  `rest.check.tab_unavailable`；`rest.template.extra_hook_gate` 不变（B1 2026-12-22 已删除，
  由 BLSME 16/32 整字形模板复核替代）。
- **内部命名**：`HeadRescueState`→`HeadCheckState`、`head_rescue_state`→`head_check_state`、
  `solid_rescue`→`solid_extended`、`hollow_rescue`→`hollow_extended`、`rescued`→`extended`、
  `override_passed`→`placement_passed`、`override_check`→`placement_check`、
  `rescue_kind`→`check_kind`；constexpr `kHollowCoverageRescueMin`→`kHollowCoverageCheckMin`、
  `kSolidRescueNccMin`→`kSolidCheckNccMin`、`kHollowGeometryRescueNccMin`→
  `kHollowGeometryCheckNccMin`、`kHollowRescueMin/MaxMeasuredAspect`→
  `kHollowCheckMin/MaxMeasuredAspect`、`kSolidRescueRingWhiteMin`→`kSolidCheckRingWhiteMin`、
  `kSolidRescueRingHorizontalWhiteMin`→`kSolidCheckRingHorizontalWhiteMin`、
  `kHollowLargeRescueCentroidOffsetMax`→`kHollowLargeCheckCentroidOffsetMax`；reason
  `raw_and_interior_rescue_passed`→`raw_and_interior_check_passed`、
  `raw_below_interior_rescue_floor`→`raw_below_interior_check_floor`、
  `narrow_coverage_rescue_passed`→`narrow_coverage_check_passed`、
  `coverage_below_rescue_min`→`coverage_below_check_min`。
- **trace 变化（仅此）**：`schema_version 1→2`；`rescue_kind`→`check_kind`；`rule_id` 按上表；
  `reason` 按上表；`check_kind` 值 `override_tab_unavailable`→`tab_abstain`；`rule` 文本不变；
  `score/threshold/passed/accepted/cell/page/box/evidence` 与行顺序不变；`rule_budgets`
  数值/顺序不变（仅 rule_id 改名）。`staff/rests/measure/audit/GP5` 与 before 逐字节相同。
- **Python 读取/报告**：`measure_trace.py`（`rescue_entries`→`check_entries`、
  `rescue_stats_for_unit`→`check_stats_for_unit`、`rescue_kind`→`check_kind`、schema 2；
  无旧字段兼容 shim）；`measure_eval.py`/`harness_audit.py` 的 `rescue` 键→`checks`；
  `report_c6.py` 的 `rescue` 段→`checks`（`metric_contract.definitions`、markdown 表头/
  `checks.by_page` 同步）；数值口径不变，历史 trace/JSON 存档。
- **协议**：`ablation.py` 读 schema 2/`check_kind` 与 `.check.`/`.placement.`/`.template.` 前缀
  （kind=check/placement/template；per-page `check_*/placement_*/template_*`；`extended_*`
  替代原 rescue 标记命名）；`report.py` §5 同步；`sensitivity.py` 清单改新 constexpr 名并删除
  已不存在的旧名；`tools/tests/test_calibration_registry.py` 的 constexpr 名同步。
  `tools/calibration*` 未碰，由 root `--build` 重建（registry/manifest/`docs/spec/
  calibration_registry.md` 的 constexpr rule_id/行号/证据映射需迁移）。
- **purify 机械改名**：`kRescueSkewThresholds`→`kFallbackSkewThresholds`、warning
  `system_stitch_deskew_rescue`→`system_stitch_deskew_fallback`（同步 purify test/
  `purify_spec.md`）；行为不变，使用该 warning 的 `purify/report.json` 中 code 字符串会变
  （历史 before 证据仍为旧名）。
- **验证（DE-RESCUE，root 构建前）**：`cl /Zs` 13 个 measure TU（staff/head/{decision,candidate,
  scan}.cpp、symbols/heads.cpp、rest/{rests,rest_template}.cpp、evidence/{staff,rest}_dump.cpp
  及 5 个单测 TU，含改名后的 `test_head_scan_checks.cpp`）+ 3 个 purify TU 全过；
  `check_format`、`check_layers`（default+strict）、`check_config_defaults`、`check_spec_counts`、
  `check_px_thresholds --strict`、`git diff --check` 全过；pytest `python/aiaomr_assess/tests`
  **322 passed/5 skipped**、`tools/assessment/protocols/tests` **30 passed**；`tools/tests`
  140 passed / 5 failed，失败全部在 `test_calibration_registry.py`（api.hpp 行号/constexpr
  改名导致的 registry drift；本任务不碰 `tools/calibration*`，由 root `--build` 重建后复核）。
  **未做/待 root**：C++ 构建与 measure/purify 测试、baseline5+C3 12 的 staff/rests/measure/
  audit/GP5 逐字节对比（trace 预期只变 schema/ID/字段/reason）、purify warning 改名对
  purify/report.json 的 before/after 记录。**生产净行数**（`src+include` 非测试）
  **+161/−348 = −187**（其中删 `rescue_ablation.hpp` −131；其余去分支/改名 −56）。

## 7. C1 测试集扩充与多尺度网格（CAL-1，2026-12-17）

### 7.1 C1 扩充测试集（覆盖现状与缺口）

**口径（2026-12-17 起）**：C1 就是**扩充测试集**——增加真实单元、GP5 truth 与测试覆盖；
“是否参与调参”不是准入/纯度门槛。**没有事项依赖 C1 或等待 C1**：C4 `measured`、C3 OOD/LOO、
删规则、P0-8/P0-16 等各自缺什么证据/数据就补什么，工程可继续；泛化结论只按实际证据范围
表述，不把 C1 当准入门。旧 holdout 计划已移至 `docs/archive/review/holdout_plan.md`，不再
生效；`HOLDOUT_UNITS`/旧 `holdout_audit.py`（已删除）只是遗留 split 与覆盖/缺口观测命名，不是准入门，
`--strict` 不接入 health、不作任何事项的前置。

**CAL-1 当时审计事实（2026-12-17 快照，保留）**：`check_units.py`：ready=5 / dev-only=4：

- 5 个 ready 单元全部在 `DEV_UNITS`：P/kletka、P/night_dancer、P/old_man_and_sea（局部 scope）、
  P/staff_gallery（staff-only）、V/hanabi（现有真 GP5 truth 单元 P4 / V1）。
- `HOLDOUT_UNITS`（da_shi_sui_xiong_kou、stay_with_me、yuai）均为 V 且 `manifest.truth=null`、
  `eval_scope=recognition/purify+smoke`、无 `expected/measure.json`/staff truth：
  da_shi 仅 audit+stitch truth，stay_with_me/yuai 仅 audit truth；audit truth 在 P2-8 后不作
  准确率。`assessment/V/` 被 `.gitignore` 排除（`git ls-files` = 0）。
- S 类暂无评估单元（`assessment/S/` 空），**S 暂缺**。当时按旧参考线计数 P 0/2、V 0/1、S 0/1；
  未伪造/未新增 truth。
- 当时可重复观测：旧 `tools/assessment/protocols/holdout_audit.py`（已于 2026-12-19 删除）只读输出
  `P=0/2 V=0/1 S=0/1 satisfied=False deficit={'P': 2, 'V': 1, 'S': 1}`；该工具从来不是门禁、
  不接入 health、不作前置，当时结果只作覆盖观测。
- 测试集扩充方向：补真实单元/GP5 truth（P/V/S 及未见来源/字体/换拍/多行等覆盖）；
  `HOLDOUT_UNITS`/旧 `holdout_audit.py` 的旧“holdout 采集/标注/双人核对/验收”计划文本已归档
  `docs/archive/review/holdout_plan.md`（不再生效）。本轮不改 `HOLDOUT_UNITS`、
  不新增语料/truth、不改默认阈值。

### 7.2 多尺度网格协议（固定、可重复、离线 stub）

`tools/assessment/protocols/multiscale_grid.py`：只从 `assessment/` 原图派生到
`build/tmp/calibration/multiscale/`，强制 `--provider stub --stub-path
tools/assessment/fixtures/stub/<class>`，不改原图/不合成整页/不调默认阈值。

- `core`（66 runs）：`V_rotate_x_scale`（hanabi、da_shi × rotation{-2,0,+2}×scale{0.70,1.00,1.40}
  =18）、`P_rotate_x_scale`（kletka、night_dancer、old_man_and_sea、staff_gallery × 同轴 =36）、
  `V_noise_x_scale`（hanabi、da_shi × σ{8,15}×scale =12）。
- `full`（156 runs）追加：`V_contrast_x_scale`、`V_jpeg_x_scale`、`V_screenshot_x_scale`、
  `V_dpi_x_scale`（150/200，模拟 300dpi 基准分辨率）、`P_jpeg_x_scale`、`P_contrast_x_scale`。
- 固定约定：每个 cell 按轴顺序先非 scale 轴、最后 scale；noise 种子
  `sha256(SEED|unit|page|step_name)`；DPI 为 300 基准模拟重采样（PNG 无真实 DPI 元数据）；
  几何变换 cell 不评像素坐标级 staff truth（报 `skipped`，同 C3）。
- 结果：完整 records 只写 `build/tmp/`；单行紧凑摘要写
  `docs/review/20261214_audit_evidence/calibration/multiscale_grid.json`，解读见
  `.../calibration/multiscale_grid.md`。固定行（P 硬门 tab_note_f1≥0.95、fabrication=0、
  measure_coverage=1.00；rest 门见 `assessment/thresholds.toml`）与 C3 相同，不改阈值。
  **core 实跑（2026-12-17）**：before exe `e8b39657…`（HEAD `c10205d1`）66/66 exit 0、crashes 0、
  gate_failures 8；V-M2 后 after exe `fea5e92f…`（HEAD `ecaa779`，GRID-2 重跑）66/66 exit 0、
  无 timeout、crashes 0、gate_failures **6**：hanabi rotate −2° 三 scale F1
  .5385/.5155/.5185→**.9939/.9980/1.0**（1.00/1.40 pass；0.70 仅余 rest_glyph_f1/
  rest_fabrication；m2 measures 71/67/67→69/69/69）；rotate +2°/0° F1≈1 与 before 相同
  （+2°×0.70 audit unexplained .5241→.5439 仍高，非门）；kletka ±2°@0.70 两格 F1 0.9654
  （measures 61/65、rest 2/4）门 fail 不变；hanabi noise σ15 三 scale F1 0.5673（3 格 fail，
  σ15/scale1.00 staff truth fail）不变；da_shi 仅 audit（rotate unexplained 0.103–0.183、
  noise 0.088–0.176）无准确率。core 仅 scale 0.70/1.00/1.40（p2×2.00 改善见 §7.4 单独探针）；
  未调阈值/未修门；失败项留在摘要/md，不修不掩盖；`full` 156 未跑。
- 自测：`tools/assessment/protocols/tests/test_protocols.py` 增加 5 项（plan 固定计数/轴、
  identity/geometry 标记、确定性/原图不改、摘要聚合、`--plan-only`）。

### 7.3 C4 证据准入（CAL-1）

`tools/calibration_evidence_manifest.json` 冻结 **414 条**规则（2026-12-18 去重/单位/px + wave 1/2/3 后；
**decision 352 / pipeline_support 62**；calibrated=2、comment_only=21、uncalibrated=391；
`unrecorded` unit 0；px 规则 0 + px 豁免 19；`px_threshold_manifest.json`
legacy=59）为只减不增基线；`pipeline_support` 为 UI mask、跨帧 stitch、skeleton UI 竖线及
机械/运营 px（审计软带、ROI/边界容差、输入预算、告警 guard 等）流程支持常量
（单独分类、仍计入证据预算，不冒充决策阈值）；`kAabbPad`/`kShift`/`kTemplateBlurSigma`
等纯机械/布局量移入 constexpr 豁免，不进规则计数。
`health_calibration_registry` 改为 `check_calibration_registry.py --strict-evidence`：
新/改 default/unit 的规则必须 measured 分布（改值须 `evidence.applies_to_default`）或显式
`derivation`（deg/deg²/ratio/score/count）+ owner + selection_method；comment_only/uncalibrated
不得作为新默认门；calibrated 不得回退，uncalibrated/comment_only/owner/selection/px/legacy
预算超出即 fail。分层数字与迁移清单见 `.../calibration/admission_baseline.md`；迁移后
`python tools/calibration_evidence.py --freeze` 下调预算（拒绝上调）。C4 仍不编造分布。
2026-12-18 wave 1：`kLineClusterGap` 删除，线行断口容差改为观测线厚中位数；`kMinStaffLines`/
`kMinTabLines`/`kStripMaxLines` 由格式常量派生；`kTabLineGapToDeg`/`kDegRoundScale` 转为格式
不变量；新增 5 个格式常量（豁免，不进规则），新增校准参数 0。seam 投影 Otsu luma 试验因
dev 质量混合（stay unexplained +0.26pp、yuai −0.13pp）回退，未入库。
2026-12-18 wave 2：15 条已归 `pipeline_support` 的机械/运营 px 常量从 C4 规则移入 constexpr
豁免（机械像素 8、运营 7），px 清单 74 条/legacy 59 继续追踪，仅 c4_rule_id 指向 `cal.ex.*`；
px 规则 16→1（仅 decision `kHollowLargeCheckCentroidOffsetMax`），px 豁免 4→19，总 px 20 不变；
`--freeze` 允许 px_rules→px_exemptions 仅在本金不增时转移。行为不变。
2026-12-18 wave 3：删除最后一条 decision px `kHollowLargeCheckCentroidOffsetMax=1.3px`，
`whole_note_geometry` 洞心偏移改为纯 `0.10×measured_width`（窄符头 width=10 阈值 1.0 有单测）；
px 规则 0、px 豁免 19、总 px 19，px 清单 legacy 59 仍保留；三首 dev-only 字节不变。
`kSpacingGapToleranceRatio` 的邻居差自适应因它是仅 2 条 calibrated 之一，删除会触发
`--freeze` 拒绝，已回退保留原 measured 规则；后续替换必须先补 measured。
**C4 证据准入只看规则自身证据（unit/measured 或 derivation + owner + selection_method），
不依赖 C1、不要求 holdout 纯度；缺 measured/owner/selection 的 legacy 规则按迁移清单继续补
即可，工程可继续。**

## 7.4 C3 最后残差：V ±2° raw-deskew-before-clean（task-82，2026-12-17）

- **目标/边界**：修 C3 `rotate_m2deg` 残差（hanabi F1 .5155/67 measures、多尺度 grid m2 3 格
  fail），不改阈值/不放宽门/不按单元特判/不新增 px-luma-chroma 参数；P 常规路径不碰。
- **根因（两层，像素/几何证据）**：
  1. **clean 先于去斜**：m2 输入的顶黑条（基线 rows 0..79）倾斜后下沿在 x≈300 仅到 y≈44、
     x≈2560 到 y≈124；`clean_frame_ui` 的 `edge_ui_bounds`（整行 dark<70 占比 >0.30）把
     page_002/003 顶切到 99/103 行，切掉 printed 45（墨迹 rows 62..90）/67（rows 72..102）；
     skeleton 读不到 → header 吃首小节 → 丢 cell 45/67（67 measures）。baseline 恰切 0..79、
     内容从 80 保留。
  2. **扩边转正相位漂移**：raw 帧用 `rotate_to_level`（expand）转正时，外扩的亚像素平移 + 二次
     重采样把 3px 小节线打成 4px 宽/2px 核心列；骨架 `split_staff_band_runs` 的
     `core_ratio=0.55`+细线过滤（存在宽 run 时删 <3px run）把末小节右端小节线当符干删掉 →
     page1 sys7 末格 p66、page2 sys11 末格 p98 丢失。
- **修复（结构，不改骨架/阈值）**：首轮系统带拼接无页且 `enable_deskew` 时，对 raw 帧：
  `estimate_skew_candidates(raw, kSkewSearchDeg, kFallbackSkewThresholds)` + `max_deskew_deg`
  选角（Python 等价复刻：m2=+2.0、p2=−2.0、baseline=无候选）→ `strip_border_dark_artifacts`
  （新增封闭孔洞填充：被暗 strip 围住的浅色标题字形一并剥白；空心符头/未包围孔洞保留）→
  新 `rotate_to_level_in_place`（同中心不扩边白底，恢复原像素栅格/相位）→ `ink_bounds(0)`
  裁白边（否则 clean 的 ink margin 留 4 行白 → V 号带 light 路径 p90 被抬到白、纸面反被当墨）
  → `prepare_frames` 正常 clean → 重试 `stitch_systems`；成功用重跑 clean warnings +
  `system_stitch_deskew_fallback`（message 含 `before cleaning`）。旧 cleaned-frame 回退保留为
  第二级兜底，仍无页才整帧回退。
- **before→after（HEAD exe vs 手工 probe exe，stub 离线；结果 `build/tmp/c3/vrotate/task82/`）**：
  hanabi m2 F1 **.5155→.9980**、measures **67→69**、gate fail 5→**0**；p2 1.0/69/pass 不变；
  baseline 1.0。V rotate×scale（hanabi×{p2,m2}×{0.70,1.40,2.00}）：p2×0.70/×1.40 不变；
  p2×2.00 **.8916→1.0**（74→69，3→1 gate）；m2×0.70 **.5385→.9939**（71→69，5→2）；
  m2×1.40 **.5185→1.0**（67→69，7→0）；m2×2.00 **.9257→1.0**（63→69，4→1）。剩余 gate 均为
  rest 侧（m2×0.70 `rest_glyph_f1`/`rest_fabrication`；p2/m2×2.00 `rest_tab_clear`），非 TAB
  内容门，未修、如实保留。da_shi ±2°（遗留 split=holdout，无 measure truth）：exit0；measures 172→197、
  systems 43→48、audit unexplained p2 .1438→.1311 / m2 .1215→.1266（一升一降，无 truth 不
  作准确率结论）；×scale 0.7/1.4/2.0 measures 193–201（before 168–172）。
- **回归**：baseline5 full dump+GP5 **5/5 逐字节相同**；C3 12 代表 **11/12 相同** + hanabi
  rotate_p2deg 预期变（F1 1.0/pass 不变）；P rotate 6/6 F1 1.0/measure 数不变；C++ purify
  **126 cases/1670 assertions** 全过（+4 例：raw-deskew API、孔洞填充、in-place rotate ×2）；
  measure 148 cases/1699 全过；pytest **493 passed/5 skipped/4 failed**（失败全为
  `test_calibration_registry` drift：注释样本 purify 27→28、constexpr 行号 254→255；root
  `calibration_registry.py --build` 重建）；check_layers(default+strict)/format/spec_counts/
  config_defaults/px_strict(76/76, legacy 61/61)/diff-check 全过。
- **阈值/px**：无新增/修改判定阈值、无新参数、无新 px 例外（沿用 `kSolidRunMinPageFraction`
  0.10×长边、既有 strip luma<128/220、`ink_bounds` luma<210、`kFallbackSkewThresholds`、
  `max_deskew_deg`）；`rotate_to_level_in_place` 只改画布/相位。C4：源码行号/样本引用变化需
  root 重建 registry；`--strict-evidence` 当前因该 drift 失败（8 项），非新规则。
- **未做/风险**：da_shi 无 accuracy truth（旋转后内容读数变化仅观测）；rotate×scale 的 rest
  门残差未修；未重跑 C3 109 全量/full 156 全量（多尺度 core 66 已由 GRID-2 用 after exe
  重跑，见 §7.2：gate 8→6，余 kletka ±2°@0.70 2 格、hanabi σ15 3 格、hanabi m2×0.70 rest
  1 格；其余只跑上列相关条件与 before/after 对拍）；`rotate_to_level_in_place` 假设倾斜帧由
  整帧绕中心不扩边旋转产生（C3 语义/视频截图常态），角上内容可能被画布裁掉（内容在页内/
  已被 clean 裁边时无影响）；C1 测试集尚未补齐真 GP5 单元（S 暂缺）——仅测试集扩充缺口，
  不阻塞本项，旧 holdout 计划已归档；C3 通过仍只作回归、不宣称泛化。

### 7.5 最终回归收尾（2026-12-17/18，exe `6e0b32b5…`）

- **多尺度**：core 66/66 全过（0 gate）；full 156/156 exit0、crashes 0、timeout 0，**2 gate-failing
  cells / 14 gates**（基线 13 cells / 71 gates；11 格修复、0 新增失败）。仅余
  `V_dpi/hanabi/dpi-150×0.70` 与 `dpi-200×0.70` 两个低 DPI 格（purify 线距估计/低分辨率线心与
  上采样上限问题；诊断见 `build/tmp/diag/full-v/report.md`，未修、未调阈值掩盖）。修复覆盖：
  skeleton 右缘改用系统自身竖线右端 + 2px 细右端线候选；purify 线距相对容差并组 + 内部离群
  staff 修剪；measure rest 模板按 score 合并 + 1px 残条光栅底 + 6/8 字形判别 + slide 沿线墨迹
  连续性。摘要见 `calibration/multiscale_grid.{json,md}`；完整 records 在 `build/tmp/grid_final/`。
  **仍只作 C3 回归；C1 仅扩充测试集，不是准入门。**
- **C3 109 最终 exe**：109/109、`exit≠0=0`、崩溃/超时 0、`gate_failures=0`；dev measure 80/80
  F1 1.0（TP 23660/FP 0/FN 0）、staff truth 45/45；旧 4 崩溃+13 门（17 cells）全修、92 保持
  pass、0 回归；`exe_stable=true`、`baseline_consistent=true`。证据 `build/tmp/c3/final/`
  （旧 JSON 未覆盖）；C3 的 LOO/OOD/敏感性/消融未在最终 exe/扩充测试集上重跑。
- **测试/门禁**：C++ 221 cases / 13,948 assertions 全过；pytest 64 passed/0 skipped；health 7/7
  （2026-12-19 删除测试/Python 瘦身后；删除清单见 §2）。
  C4 registry wave 3 后 `--strict-evidence` 通过（414 条：decision 352 / pipeline_support 62；
  calibrated 2/comment 21/uncalibrated 391；unrecorded 0；px 规则 0 + 豁免 19；px legacy 59）；
  新增/扩展判据的 dev 拟合与未校准风险见 `docs/plan/20261217_remaining_items.md`。

### 7.6 B1 后的 C3 core 归因与修复（2026-12-22，task-28/29/30）

- B1 初版 exe `68F21919…` 的 C3 core 66 出现 3 个新 gate failure：`V_rotate_x_scale/hanabi/rot-m2_scale-0.70`
  与 `rot-p2_scale-0.70`（rest_glyph_f1/rest_cell_exact/rest_fabrication，p2 另 rest_tab_clear）、
  `P_rotate_x_scale/old_man_and_sea/rot-0_scale-0.70`（tab_slide_notes）。
- **B0 6357acc 同输入复跑**（`build/tmp/b0_tree`，B0 exe `DFA8F351…`；证据 `build/tmp/b0_c3/`）：
  hanabi 两 cell B0 pass（rest_f1 1.0/11/11、rest_cell_exact 1.0/10/10、rest_fab 0、rest_tab_clear 0）
  → **B1 引入**；old_man B0 已 fail 同值（tab_slide_notes 0.6667、1/2、缺 `cell11/s2:8:outDownwards`）
  且全部 measured 与 B1 相同 → **6357acc 前已有，非 B1**；旧归档 exe `6e0b32b5…`（12/17）过时。
- B1 根因：初版 16/32 short verify 共用 coverage .85，低 scale+旋转把 quarter 误读为 16th
  （hanabi rot-m2 cells 16/28/36；rot-p2 cells 16/43）。**task-29 修复**：新增
  `kRestShortVerifyMinCoverage=.90`（只作用于 16/32 short verify；q/e 仍 .85；`rest_template.cpp` +4/−2）；
  derivation 为 C3 hanabi 假 16th winning coverage .851–.884 vs 5 单元真 16/32 最低 .922
  （staff_gallery 32nd .922、plan_b .937、seiza .978、moujiki .987、eternal .980），非 measured。
- 修复后 fixed exe `91A79BE0…`：**C3 core fixed 66/66 runs、crashes 0、gate_failures 1**
  （仅 old_man rot0 既有 slide fail；pre-fix 为 3 fail；exe_stable=True，V_rotate 18/18、V_noise 12/12
  pass）；hanabi rot-m2/rot-p2 均 pass，rest_f1 1.0 / rest_cell_exact 1.0 / rest_fab 0 /
  rest_tab_clear 0（与 B0 同值）；old_man rot0 仍为既有 slide fail。证据
  `build/tmp/b1_c3_core_fixed/{compare_fixed.md,summary_core.json,multiscale_grid.results.json}`；
  C3 full 尚未完成；C3 仅作 dev 回归，不构成泛化证明。

## 8. 2026-12-21 bass谱.zip 归档（新 P 语料）

来源：`C:\Users\aleksey_RoFtaCD\Downloads\bass谱.zip`（sha256 `F468DDFDB640B27FECDFBD2D55B51CBC5FF33E325A351A2113292E9203A1AA16`，
269,004,252 bytes；13 GP + 10 PDF）。归档在 `assessment/P/` 与 `assessment/_unpaired_gp/`，
不改 truth/门/阈值；本次只加数据与文档。

### 8.1 单元与映射（14 个新 P + 2 个 unpaired）

| 新单元 | 材料 | truth | 说明 |
|---|---|---|---|
| `eternal_flame` | GP+PDF，6p | 129 小节/727 音 | 4 弦标准；PDF 逐小节显示 |
| `black_shout` | GP+PDF，5p | 189 小节/832 音 | GP 190 bars，bar1 是空 anacrusis；truth 按 `bar_offset=1` 丢掉空 pickup 小节（=PDF 印刷 1..189）；PDF 另有 1 个未编号 pickup 格（见 §8.4） |
| `moujiki_natsu` | GP+PDF，5p | 156 小节/574 音 | Dropped D；选 `もうじき夏…_n-buna.gp`；**bars 132–135 按 PDF 修正 truth**（见 §8.2） |
| `parade_yorushika` | GP+PDF，6p | 138 小节/551 音 | 与旧 dev-only `P/parade`（钢琴截图）不同材料 |
| `doukoukai` | GP+PDF，7p | 136 小节/906 音 | Acoustic Bass；PDF 无标题/艺人；与 `aitsura` 同曲不同编配 |
| `tenkyuu` | GP+PDF，9p | 215 小节/1158 音 | bass 轨无 tuplet；tempo 92→98@8→196@9→190@85→196@137；PDF 不压缩 multi-rest |
| `seiza_ni_naretara` | GP+PDF，5p | 131 小节/953 音 | 半音降调弦；bar108 2/4、bar109 4/4 |
| `go_go_maniac` | GP5 only，10p | 254 小节/1230 音 | **synthetic**：alphaTab 渲染 Bass 轨；9 调号变化 |
| `aitsura_zenin_dousoukai` | GP only，7p | 136 小节/874 音 | **synthetic**：源 staff 仅 TAB，渲染时强制 staff+TAB |
| `yuushinron` | GP only，5p | 146 小节/651 音 | **synthetic**；alphaTab 渲染含 multi-rest |
| `plan_b` | GP only，16p | 232 小节/2226 音 | **synthetic guitar**（6 弦 Distortion Guitar，无 bass 轨；1/4@1→4/4@2；跨小节 grace 已归一 ticks） |
| `fire_bird` | PDF only，5p | `null` | **dev-only**；multirest 1–25×25、80–85×6、138–152×15、164–165×2 |
| `ishizue_no_kakan` | PDF only，5p | `null` | **dev-only**；multirest 5 段 |
| `sore_de_boku_wa_ongaku_o_yameta` | PDF only，5p | `null` | **dev-only**；含 1 个未编号 pickup 格；multirest 5 段 |

`assessment/_unpaired_gp/`（不是单元，`check_units` 不扫描）：

- `moujiki_natsu_alt/`：`因为夏日将终.gp` 的 truth/structure/score-only GP。与 `もうじき夏` 同曲 156 小节、
  Dropped D，但为指法变体：579 vs 574 音、相同 pitch+ticks 123/156、string/fret 99/156，含 4 个负品位
  （bar49 `1:-1`、bar128 `1:-2`）、标题/艺人空、C major；PDF 不匹配，仅比对证据。
- `kimi_wa_bara/`：`君は薔薇より美しい.gp` 的 GPIF 为加密二进制，alphaTab 报
  `No compatible importer found for file`；无 truth/无图，只归档去音频副本，不伪造。

### 8.2 truth / expected 格式（hybrid）与转换

- `truth/<id>.json`：alphaTab 1.8.4 读原 GP（`gp_score/` 去内嵌音频）的 **bass 轨**（Plan_B 为 track0
  guitar），格式同 `load_measure_truth_json`（`tuning` 最低→最高、`note.string` 1=最低弦、`ticks` 960/quarter；
  `tie`=origin、`tieFromPrevious`=dest；`slides` 六种、`hammer`=isHammerPullOrigin；`dead:true` 保留但 loader 不消费）。
  所有 bass truth `bar_mismatches=[]`、无 multi-voice；空小节归一为整小节休止。
- `truth/<id>.gp5`：PyGuitarPro 生成的**仅结构 stub**（小节数/拍号/调号/tempo/调弦，全部空小节）；只供
  `truth.load_gp5` 与 `expected/skeleton.json` 使用；`truth.empty_runs` 因此为 `[1..N]`，不表示真实空小节。
- `display_model`：`build_display_cells` 用 `explicit_runs` 表示 PDF/渲染中的 multi-rest（不依赖 stub 的
  `empty_runs`）；`truth_scope=full`。ready 中 2 个显式：
  `black_shout` `[1–22]×22,[29–30]×2,[135–137]×3,[155–158]×4`（189→162 格）；
  `yuushinron` `[1–23]×23,[41–44]×4,[101–108]×8,[113–125]×13`（146→102 格）。
  PDF-only `fire_bird`/`ishizue`/`sore` 仅 dev-only 记录 multi-rest（无 expected）。
  其余 PDF 单元经 bar-number 证据核对为逐小节显示（`none`）：`eternal_flame`、`moujiki_natsu`、
  `parade_yorushika`、`doukoukai`、`tenkyuu`（GP stylesheet 允许 multirest，但 PDF 实际不压缩）、
  `seiza_ni_naretara`；GP-only synthetic 中 `go_go_maniac`/`aitsura`/`plan_b` 也逐小节显示。
- `moujiki_natsu` PDF 校正：主 GP truth 在 bars 132–135 每个音比 PDF **高 1 品**（PDF p4：
  132 `3 3 3 0 3`、133 `5 5 5 5 5 0 5`、134 `2 2 0 1 0`、135 A 弦 `0 0 0 0 0 3 0`）；
  alt GP 在 132–134 与 PDF 一致、135 为低弦 `7 7 7 5 5 9 7` 仍不符。按输入 PDF 修正 truth 的
  bars 132–135（132–134 取 alt 音符；135 设 A 弦 [0,0,0,0,0,3,0]；ticks/duration/rest 不变，音数仍 574），
  详见 `truth_moujiki_natsu.json` 的 `pdf_corrections`。
- `source/` 存原 PDF 副本与去音频 score-only GP；`originals`/`notes.md` 记原文件名、sha256、映射与限制。
  GP-only synthetic 的 `images/` 由 alphaTab 1.8.4（本地 browser bundle + headless Chrome printToPDF →
  pdftoppm 600dpi）从同一 GP 渲染，**与 truth 同源、非独立泛化证据**。

### 8.3 校验与基线（2026-12-21，exe `build/ninja/src/cli/aiaomr.exe` mtime 19:43:38）

- `check_units.py --strict`：exit 0，`ready=18, dev-only=7`（P：ready 16、dev-only 4；V 不变）。
- `make_expected.py --check`：exit 0，`skeleton=16, measure=16, failed=0`。
- pytest 77 passed；新单元无 `staff_truth`，未跑 staff 符号门；runner 无 `measure_exact`/`pitch_exact` 指标，
  准确率由 `tab_note_f1`（(cell,string,fret) 多重集）承载。
- 全量 P no-deterministic（`--jobs 3`，20 单元）：error/timeout=0，`pass=5, fail=12, pending=3`；
  pending 3 个只是旧 staff 单元 deterministic 被跳过。
- 新 ready 11 个的 **deterministic 默认跑全部 PASS**（两跑 hash 一致），终判仍全 **FAIL**；
  3 个 PDF-only dev-only smoke **3/3 PASS**；旧 P 无回归（kletka/night_dancer/old_man_and_sea/
  staff_gallery/parade PASS；`slur_tie_slide_stress` 仍是既有 purify `mask_size_matches=false` 失败）。

| 新 ready | note_f1 | fab | coverage | slide a/e | rest f1 | 失败门（diagnostic，未改门/truth 迁就） |
|---|---|---|---|---|---|---|
| `eternal_flame` | 0.9986 | 0 | 129/129 | 12/36 | 0.9245 | slide、rest_glyph、rest_cell_exact（whole rest 漏 8） |
| `black_shout` | 0.3213 | 516 | 153/162 | 4/13 | 0.4058 | pickup 偏移+末页尺度：note/slide/fab/coverage/rest/crop |
| `moujiki_natsu`（PDF 修正 + M62 修复后） | 1.0 | 0 | 156/156 | 0/0 | 0.9555 | **仅 rest_fabrication=5**（32nd/16th 时值） |
| `parade_yorushika` | 0.9917 | 0 | 138/138 | 14/24 (F1 .42) | 1.0 | **仅 slide** |
| `doukoukai` | 0.5445 | 395 | 134/136 | 58/108 | 0.8125 | note/slide/fab/coverage/rest/crop/whole_half |
| `tenkyuu` | 1.0 | 0 | 213/215 | 8/15 | 0.8 | slide、coverage/crop（skeleton 少 2 格）、rest |
| `seiza_ni_naretara` | 0.9844 | 2 | 131/131 | 20/59 | 0.9847 | slide、fabrication=2、rest_fab=1、rest_tab_clear=11 |
| `go_go_maniac`（synth） | 0.8519 | 107 | 247/254 | 65/108 | 0.843 | note/slide/fab/coverage/crop/rest |
| `aitsura_zenin_dousoukai`（synth） | 0.2271 | 628 | 127/136 | 47/87 | 0.2222 | 合成图 barline/印号/rest 崩：note/slide/fab/coverage/crop |
| `yuushinron`（synth） | 0.191 | 455 | 94/102 | 11/33 | 0.4 | 合成图 barline/multirest/印号：note/slide/fab/coverage/crop |
| `plan_b`（synth guitar） | 0.6055 | 601 | 228/232 | 70/93 | 0.5045 | 6 弦 clef/印号/dead/grace + 全部门 |

失败归因（证据：`build/tmp/bass_import/eval_report.md`、`eval/final_table.md`、`eval/diag.json`）：

1. **slide 是最大单门**：10/11 单元 `tab_slide_notes` 失败（仅无 slide 的 `moujiki` 过）；corpus micro
   P=44.0%、R=23.6%。`parade_yorushika` 只差 slide；`eternal_flame`/`tenkyuu` 在 slide 之外只差 rest/coverage。
   单侧 `outDownwards/outUpwards/intoFromBelow` 与 legato/shift 召回、方向（`seiza` cell130 反向）是主要缺口。
2. **cell/bar 对齐与分段**：`black_shout`（PDF 未编号 pickup 被 skeleton 当 cell1 + p5 尺度误估）note_f1
   被整体偏移拖到 0.32；忽略 cell 的 aggregate 内容 F1 为 0.92–1.00（aitsura 0.956、yuushinron 0.943、
   plan_b 0.863）。`doukoukai` bars70–71 未切 barline；skeleton 对 multirest/印号/tuplet 误判（`aitsura` 46/51、
   `yuushinron` 多位、`black_shout` 155–158）与尾部截断（tenkyuu/plan_b/go_go）。`moujiki` bar62 的假
   multirest 已由长横条比例判据修复（见下）。
3. **rest**：whole-rest 连续空小节漏检（eternal 8、tenkyuu、go_go、plan_b）；`rest_fabrication`（短休止 32nd/16th
   归一化、extra 16th/8th）；`rest_tab_clear`（seiza 11、plan_b 6）是真实 rest 压 TAB evidence。
4. **多检硬门**：`fabrication=0` 要求严格；`moujiki` 修复后 0；`seiza` 2；其它 noise 与 dead/grace 相关。
5. **dead note（X）/grace**：truth 保留 dead 为普通 (string,fret)、grace 为普通 beat，读谱端 X/grace 漏检会
   计入 FN/fabrication（go_go 75/117、plan_b 225/335、seiza 11/50、doukoukai 11/30）；需明确评分口径或补读谱。
6. **合成 GP-render 仅适合作 baseline**：aitsura/yuushinron/plan_b/go_go 的 skeleton 印号/barline/clef 远差；
   不建议把当前 4 个合成单元当正式门槛指标（可后续降级 record-only/dev-only，本次未改，保留诊断价值）。

**2026-12-21 后续修复（skeleton 多小节休止）：** 长横条判据由 `3.5deg` 绝对长度改为
`0.45 × 去除谱号+调号后的格宽`（`src/skeleton/system/printed/count_bar.cpp::kLongBarMinRatio`；
首格 content_left=`RowHeader.clef_key_right`，其余格=box.x；854 格真实 crop 实测：真条
run_ratio 0.653–0.958、负例最大 0.290、V 首格去头后约 0.497；derivation/owner 见
`tools/calibration_registry.json`）。复测（当前 exe，`build/tmp/mr_fix_trim45/`）：
`moujiki` bar62 `multi_rest_count` 3→1、恢复读出 `3 0 3 5 5 5`，note_f1 0.9947→**1.0**、
column order 156/156、仅余 rest_fabrication=5；`black_shout` 3/4、`night_dancer` 5/5、
`old_man_and_sea` 12/12、`hanabi` 4/4、`da_shi` 1/1 真多小节条保持不变；`yuushinron`
假条 `(87,0,9)` 消失（仍缺 4 个真条，synthetic baseline）。

### 8.4 已知限制 / 后续

- `expected/skeleton.json` 新单元均 `layout_pending=true`（pages/systems=null）；未冻结图面布局。
- `black_shout`：truth/expected 不含 PDF p1 未编号 pickup（GP anacrusis bar1，空、无 rest glyph），skeleton
  却把它当 measure cell1，造成 +1 偏移、skeleton 157 measures < expected cells 162（crop_ok fail）。需在
  “expected 收录 pickup / skeleton 排除 pickup”之间选一；模型化 pickup 或修复 p5 尺度后再评。
- `moujiki` 的 M62 假 multirest 已修（见 §8.3）；剩余 `rest_fabrication=5` 是 32nd/16th 时值归一化，
  与 truth/切分无关。
- `tenkyuu`：tempo 变化只进 structure（beat-level MixTableChange），`load_gp5` 只暴露初始 92，expected 未硬门；
  `seiza` 2/4@108 同理只记录在 truth。
- 无 `staff_truth` / writers 回写评分；`expected/measure.json` 的 `frozen_at` 沿用 `build_measure_expected`
  固定值 2026-11-17（非生成日）。
- 证据/生成脚本（未入库，均在 `build/tmp/bass_import/`）：`tools/build_assess_units.py`、
  `gp_extract_truth.mjs`、`gp_build_structure.py`、`pdf_render.py`、`pdf_layout_scan.py`、`render_gp.mjs`、
  `lead_fix_moujiki_pdf.py`；报告 `gp_truth_report.md`、`layout_report.md`、`gp_render_report.md`、
  `unit_builder_report.md`、`eval_report.md`（含 moujiki PDF 修正后的 `eval/moujiki_after_fix_report.json`：
  note_f1 0.9947、fab 0，仅 rest_fabrication=5 fail；M62 修复后的
  `eval/moujiki_after_ratio_fix_report.json`：note_f1 1.0、fab 0、rest_fabrication=5、deterministic pass）；
  比例判据实测与验证报告在 `build/tmp/mr_analysis/`、`build/tmp/mr_fix_verify/`。
