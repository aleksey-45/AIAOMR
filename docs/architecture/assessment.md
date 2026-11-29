# assessment — 测试单元与评分设计

> 状态：Draft v0.1（2026-11-12）。上级架构见 [outline.md](outline.md) §1.7；迁移步骤见
> [plan/assessment_migration.md](../plan/assessment_migration.md)。本文件定义 assessment 单元、脚本与评分流程。

## 0. 目标

- 用**固定语料 + truth + 冻结 expected**验证五层流水线的行为，防止回归。
- 支持逐层评分：recognition、purify、skeleton、measure、writers 都能单独看结果。
- 支持人工审核：每个阶段都能导出中间图/JSON，人能快速判断“哪一层错了”。
- 所有路径/文件名用 ASCII；中文曲名只放 `manifest.json` 的显示名字段。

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
  "page_scope": [1, 4],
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
- `page_scope` 限定使用哪些页/帧；超出范围的 truth 不参与评分。
- `expected_version` 每次重新冻结 expected 时递增。

### 1.3 单元验收（check unit）

一个单元进入评测前必须通过：

1. `manifest.json` 存在、符合 `schemas/assessment/manifest.schema.json`、`class` 与目录一致；
2. 每个 `images[]` 路径存在、可解码、尺寸记录一致；
3. `truth` 路径存在；`.gp5` 魔数/解析通过；`truth.json` 每小节 tick 和自洽；
4. `expected/` 若存在，文件齐全、sha256 记录在 `expected/manifest.json`；
5. 路径全 ASCII；无软链接逃逸；无密钥/隐私字段；
6. `source.license` 与 `source.origin_name` 非空；商业曲谱只允许内部使用。

## 2. 脚本与文件

```
python/aiaomr_assess/
  __init__.py
  cli.py            # python -m aiaomr_assess；aiaomr assess 的薄入口
  discover.py       # 扫描 assessment/<class>/<song>，排序
  manifest.py       # 读取/校验 manifest
  runner.py         # 调 aiaomr run --until --dump --json
  compare.py        # JSON/图像/GP5 对比
  metrics.py        # 指标定义、分母、容差
  report.py         # report.json + report.md
  golden.py         # 冻结/更新 expected
schemas/assessment/manifest.schema.json   # 单元 manifest 的规范 schema
assessment/thresholds.toml               # 指标默认门
tools/assessment/
  check_units.py    # 单元静态检查（CI/本地）
  make_expected.py  # 从一次人工确认的运行生成 expected
# 一次性迁移脚本已执行并删除；迁移记录见 docs/plan/assessment_migration.md
tests/assessment/   # 评分器自身的 pytest
```

说明：

- Python 只做测试/评分编排，不实现读谱业务；业务在 C++ 五层。
- `aiaomr assess` 是 C++ CLI 的薄包装，实际调用 `python -m aiaomr_assess`；后续可原生化，接口不变。
- 所有脚本支持 `--dry-run` / `--json`；默认不写 expected，只有 `--freeze` 才写。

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
           --json --provider stub
```

- `--until` 默认 `write`；逐层评测可分别跑 `recognition/purify/skeleton/measure/write`。
- `--provider stub` 用于离线；真实 AI 只在手动/nightly 的 `--provider deepseek` 跑，并记录成本。
- 手工正式运行可写 `out/assessment/<class>/<id>/`；`aiaomr_assess` 跑测试时 dump 默认写
  `build/tmp/aiaomr_assess_*` 并在结束时删除，`report.{json,md}` 与 review 写
  `assessment/review/<timestamp>/`（DSH 沙箱下 CLI 不能直接写 `%TEMP%`，可用
  `AIAOMR_ASSESS_TMPDIR` 覆盖临时根）。
- `--until measure` 对同时声明 `manifest.staff_truth` 与 `expected/measure.json` 的单元
  （P/kletka、P/night_dancer、P/old_man_and_sea、V/hanabi）复用同一次 CLI 运行：先按 staff truth
  逐小节核对，再在同一份 `dump/measure` 上评 measure 硬门（含 `tab_slide_notes`）；单元 pass 需
  staff 与 measure 都 pass。默认会再跑一遍 CLI 比对 measure dump hash（deterministic 门），
  `--no-deterministic` 时该门 pending（pending 不算通过）。无 `expected/measure.json` 的 staff 单元
  （P/staff_gallery）行为不变，只跑 staff 门。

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
staff 模式：CLI 跑完整 measure，再用 truth 逐小节核对（`python/aiaomr_assess/staff.py`）。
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
tie 不计）；actual = `staff.json` cell.connectors 中 `kind=="tie"` 的数量。staff dump 仍是旧
schema（无 `connectors` 字段）时记 pending；弧检测稳定后再开硬门。

真实扫描单元的 staff truth 由 `truth/*.gp5` 经 alphaTab dump（displayValue 作为谱面音高）+
`expected/measure.json` 的 `source_measures` 生成，脚本在 `build/tmp/`（dev-only；生成物已冻结到
`truth/staff_symbols_truth.json`）。

匹配规则：

- measure 的 note 按 `(measure, beat, string, fret, duration, rest)` 匹配；同拍多音按集合匹配。
- 小节编号优先按 `printed` 对齐，缺失时按 `index`；多小节休止按展开规则对齐。
- 浮点坐标/图像用容差：内容框 IoU、像素差、SSIM；不逐像素相等。
- 无 truth 的单元只跑 smoke（能产出、结构合法、无崩溃），不出准确率。

### 3.3 指标与阈值

默认指标（写入 `assessment/thresholds.toml`，可按层覆盖）：

| 指标 | 默认门 | 说明 |
|---|---|---|
| recognition row sequence | 1.00 | 行 kind 顺序全对 |
| recognition class | 1.00 | 错类 = 失败 |
| skeleton measure count | 精确相等 | 与 truth/expected |
| measure note F1 | ≥0.90 | 有 truth 的单元 |
| measure tab_slide_notes | P 单元：expected>0 完全匹配、expected=0 则 0 误报；V 单元：记录（不设门） | 滑音 `(cell,string,fret,slide)` 多重集；old_man_and_sea 2/2 硬门；V/hanabi 画面存在真实斜线但 GP truth 缺 slides 记录（truth 缺口）→ 只记录，等 truth 补齐再开硬门 |
| measure residual audit | 记录，不设硬门 | `<dump>/measure/audit.json` 的疑似漏检候选：cells_with_candidates / candidates（按 guess head/rest/tab_digit/other）/ uncovered_ratio_max / warnings；record-only，阈值标定后再开门；基线 P 与 V/hanabi 候选应为 0；da_shi 有已知候选（历史 TAB clef 误报，dev-review 待标定，不 fail）；缺 audit.json 显示 pending |
| measure measure-exact | ≥0.80 | 整小节全对率 |
| staff symbols exact | 精确相等 | gallery：符头/空心/符干/横梁/符尾/临时记号（bars 60–66） |
| staff tie arcs | 记录，不设硬门 | gallery expected intra-bar tie 8 条（分 bar 见 §3.2）；actual=staff.json connectors kind=tie；旧 schema 记 pending，稳定后再开硬门 |
| writers roundtrip | true | 必须 |
| writers audit | pitch=0, bar=0 | 必须 |
| abstain rate | 记录，不设硬门 | 过高需人工看 |

聚合：

- 单元级：每层 pass/fail + 指标值；
- 类别级（P/V/S）：宏平均，另报按 note/measure 加权；
- 总报告：`pass` 需所有必需门通过；dev/incomplete 单独列，不混入通过率。

### 3.4 报告

`report.json`：

```json
{"schema_version":1,"generated_at":"...","units":[
  {"id":"night_dancer","class":"P","status":"pass|fail|incomplete",
   "layers":{"recognition":{"class":"P","row_sequence":1.0,"pass":true},
             "measure":{"note_f1":0.95,"measure_exact":0.86,"pass":true}},
   "failures":[],"warnings":[]}],
 "summary":{"P":{"units":1,"pass":1},"V":{},"S":{}}}
```

`report.md` 只列摘要、失败项与跳过的单元；详细 diff 链接到本次 `assessment/review/<timestamp>/`。
退出码：0 全部必需单元 pass；1 有失败；2 工具/数据错误；3 参数错误。

### 3.5 重新冻结 expected

1. 跑一次到目标层，`--dump` 导出；
2. 人工看 `dump/<layer>/` 的图/JSON，确认无回归；
3. `python -m aiaomr_assess golden --case ... --layer ... --freeze` 写 expected + sha；
4. `expected_version` +1，提交说明“为什么这次变化可接受”；
5. 没有人工确认不得自动覆盖 expected。

## 4. 人工审核

- 输出计划见 [manual_review.md](manual_review.md)，颜色/线型见
  [spec/manual_review_spec.md](../spec/manual_review_spec.md)。
- 每个单元至少保留一份可复现命令；`notes.md` 记录已知回归/争议样本。
- `--dump` 导出原始中间图；`--review` 导出带标注的审核图（只给人看，不参与评分/golden）：
  recognition 行结构标签、purify 前后/拼页/掩码、skeleton 谱行与小节裁片、measure 检测框与读数；
  路径 `assessment/review/<yyyymmddhhmm>/<class>/<id>/`（单曲 `run --review` 用
  `.../single/<song>/`）；每个单元目录里图/md 在根，JSON 在 `json/` 子目录，不建 stage 子目录，
  该目录已进 `.gitignore`。
- 抽查通过标准：框不错位、裁片不切字、接缝不切音符、abstain 有原因。
- truth 只用于评分，不参与 prompt/参数调整；调参必须用 dev split。

## 5. CI 与范围

- PR：`check_units` + 小样本 P 类 smoke（离线 stub，<5 min）。
- nightly：全部 assessment（离线）+ 报告；真实 AI 单独 job（成本受控）。
- 缺 truth/图片的单元标 `incomplete`，**不得 skip 后当作通过**；release 前必须清零或列白名单。
- 评分器自身要有测试：故意破坏候选必须被抓（类似旧版 selftest）。
