# assessment 迁移计划

> 状态：Draft v0.1（2026-11-12）。目标：把旧版 `corpus/` 与散落产物迁移成新的
> `assessment/{P,V,S}/<instrument>/<song_ascii>/` 单元；评测设计见 [architecture/assessment.md](../../architecture/assessment.md)。
> 本文只做迁移，不改读谱业务。

## 0. 背景与目标

旧版语料在旧 Python v0 归档的 `corpus/`：入库 29 文件 ≈6.8 MB，但**半自包含**——
class-3 四曲只有 truth、没有图片；class-5 部分有图/无 truth。旧版根目录 `out/`（5.3 GB）已整体移入
`archive/out/`，只能作迁移参考，**不能当新 assessment 的 expected**。

目标：

1. 每首可评测曲子 = 一个 ASCII 命名的 assessment 单元，含 images/truth/manifest；
2. 缺失图片/truth 的项显式标 `incomplete`，不假装通过；
3. 旧 `out/` 中的中间产物只用于核对/找回输入，不进入 `expected/`；
4. 迁移后 `check_units` 全绿，评分器能跑通（没有 C++ 代码时用 mock/占位）。

## 1. 现状清单（迁移输入）

| 来源 | 内容 | 状态 |
|---|---|---|
| 旧版 corpus 的 `class3-kletka/truth/Клетка.gp5` | 6.5 KB truth | 有 truth，无图 |
| 旧版 corpus 的 `class3-night-dancer/truth/NIGHT DANCER.gp5` | 6.6 KB truth | 有 truth，无图 |
| 旧版 corpus 的 `class3-old-man/truth/老人与海.gp5` | 2.9 KB truth | 有 truth，无图 |
| 旧版 corpus 的 `class3-rokunen/` | 空 | 无图、无 truth |
| 旧版 corpus 的 `class5-hanabi/images/1..4.png` | 4 帧，2.59 MB | 有图 + truth |
| 旧版 corpus 的 `class5-hanabi/truth/打上花火.gp5` | 107 小节 | 与 GPX 真值逐小节一致 |
| 旧版 corpus 的 `class5-hanabi/truth-user.json` | 用户手写 107 小节 | 只作评分输入，不调参 |
| 旧版 corpus 的 `class5-yuai/images/01..07.jpg` | 7 帧，1.64 MB | 有图，无 truth |
| 旧版 corpus 的 `class5-stay-with-me/images/01..12.jpg` | 12 帧，2.57 MB | 有图，无 truth |
| `archive/out/`（根 `out/` 已移入） | 5.3 GB / 41,726 文件 | 旧运行产物；只作迁移参考 |

旧 class 与新区间（暂定，需样本确认）：

| 旧 class 含义 | 新 class | 说明 |
|---|---|---|
| class 3：干净导出图（五线谱+TAB） | P | 主评测集 |
| class 5：滚动视频截图 | V | 帧对齐/去重/拼页 |
| class 6：视频底部滚动长条 | S（暂定） | 与 S 定义最接近；无样本则先不建 |
| class 1：手机照片 | 不支持 | 不进 assessment，避免假样本 |

## 2. 目标结构

```
assessment/
  _template/
    manifest.json
    images/.gitkeep
    truth/.gitkeep
    expected/.gitkeep
  P/
    night_dancer/
      manifest.json
      images/page_001.png ...
      truth/night_dancer.gp5
      expected/            # 新 C++ 首次确认后冻结
        manifest.json      # expected 文件 sha256
    old_man_and_sea/
    kletka/
    rokunen/               # 无 truth：dev-only
  V/
    hanabi/
    yuai/                  # 无 truth：dev-only
    stay_with_me/          # 无 truth：dev-only
  S/
```

单元规则：目录名 `^[a-z][a-z0-9_]*$`；`display_name` 放 manifest；truth 只读；`expected/` 只在
人工确认后写；`notes.md` 记录已知回归。`source.origin_name` 必填，放来源中的真实名字（UTF-8，可中文/日文），
只用于追溯/报告显示；所有路径仍用 ASCII。

## 3. ASCII 命名对照

| 旧名/显示名 | 新目录 `id` |
|---|---|
| NIGHT DANCER | `night_dancer` |
| 老人与海 | `old_man_and_sea` |
| Клетка | `kletka` |
| 六兆年 | `rokunen` |
| 打上花火 | `hanabi` |
| 雨爱 | `yuai` |
| Stay With Me | `stay_with_me` |

规则：小写、下划线、无空格/中文/日文；显示名只放 manifest；重命名后所有脚本/报告引用新 id。

## 4. 迁移步骤

### Phase 0 · 清点与授权

- 生成清单：每个候选曲目的图片/truth/来源/许可/是否可评测；
- 验证 truth：`.gp5` 魔数可解析、每小节 tick 和自洽；`truth-user.json` 仅作评分输入；
- 确认哪些曲目可内部使用、哪些不能公开分发；
- 产出 `assessment/_inventory.csv`（临时文件，不入库）与缺口列表。

**验收**：每首曲子有明确状态（ready / missing_images / missing_truth / unsupported）。

### Phase 1 · 模板与脚本

- 建 `assessment/_template/`、`schemas/assessment/manifest.schema.json`、`assessment/thresholds.toml`；
- 建 `python/aiaomr_assess/` 与 `tools/assessment/{check_units,make_expected}.py` 骨架；
- 实现 manifest/路径/ASCII/truth 校验，CI 可跑；
- 不写实际曲目数据。

**验收**：`check_units --template` 通过；坏 manifest/非 ASCII 路径能被拒绝。

### Phase 2 · P 类（class-3 四曲）迁移

- 从旧机 `E:\Bass Guitar\AIAOMR`、`out/p1` 或用户提供的页面图恢复 class-3 图片；
- 复制 truth 到 `truth/<id>.gp5`；按页命名 `images/page_001.png`…；
- 建 manifest（class=P、instrument=bass、page_scope、license、`source.origin_name` 用真实标题）；
- 六兆年若仍无 truth → `rokunen` 标 dev-only，不参与准确率。

**验收**：四曲中至少 3 个 `ready`；图片可解码；truth 校验通过；`check_units` 全绿。

### Phase 3 · V/S 类迁移

- `hanabi`：4 帧 → `assessment/V/bass/hanabi/`；truth 用 `打上花火.gp5`，`page_scope=[1,4]`，覆盖全曲 107 小节；
- `yuai`/`stay_with_me`：仅 V 类开发集，无 truth → `dev-only`；可先只做 smoke；
- S 类若没有可靠样本，先建空目录 + `README` 说明“待样本”，不伪造 case；
- 明确 V/S 的帧序/拼页评测只看人工抽查 + 结构指标，不承诺全曲准确率。

**验收**：hanabi 4 帧拼页可复现、truth 107 小节可评分；dev-only 单元在报告中单独列；不把无 truth 当通过。

### Phase 4 · expected 基线

- 跑新流水线到 recognition/purify/skeleton/measure；
- `--dump` 人工看 overlay/裁片/拼接图；
- 确认无回归后 `make_expected --freeze` 写 `expected/` + sha；
- 旧 `out/` 产物只作对照，不直接复制为 expected。

**验收**：每个 ready 单元至少 recognition/skeleton/measure 的 expected；expected_version=1。

### Phase 5 · 报告与 CI

- `aiaomr assess --set assessment/P` 跑通；输出 report.json/md；
- PR 跑 P 小样本 smoke（离线）；nightly 跑全量 + 真实 AI（受控）；
- 缺项白名单进 `assessment/incomplete.toml`，release 前清零或说明。

**验收**：评分器自测（故意破坏能被抓）；报告可追踪到每个 dump 路径。

## 5. 脚本接口（迁移期）

```bash
python tools/assessment/check_units.py            # 静态检查（长期保留）
python -m aiaomr_assess golden --case P/night_dancer --layer measure --freeze
python -m aiaomr_assess run --set assessment/P --until measure --provider stub
```

- 一次性 `migrate_corpus.py` 已执行并删除；assessment 数据已入库，后续只保留 `check_units`。
- `make_expected` / `aiaomr_assess` 仍是 Phase 4–5 的待实现项。
- 迁移日志写 `out/migration/assessment_<date>.log`（不入库）。

## 6. 风险与对策

| 风险 | 影响 | 对策 |
|---|---|---|
| class-3 图片缺失 | P 类无法评测 | 先从旧机/用户恢复；恢复不了就缩范围并显式标缺 |
| truth 质量/版本不一 | 指标失真 | 校验 tick/小节和；user truth 只评分；固定 truth sha |
| 版权/隐私 | 不能公开 | manifest 标 license；商业曲谱仅内部；公开前重审 |
| 旧 out 被误当 expected | 把旧 bug 冻结成新基线 | 明确 out 只作参考；expected 必须新流水线 + 人工确认 |
| 路径/命名漂移 | 脚本失效 | 统一 manifest 解析；禁止手写路径；ASCII 检查进 CI |
| V/S 无 truth | 无法算准确率 | 只做 smoke/人工抽查；不承诺全曲 |

## 7. 完成定义

1. 所有 ready 单元通过 `check_units`；缺项有清单与负责人；
2. `assessment/{P,V,S}/` 结构与 manifest 一致；路径全 ASCII；
3. `aiaomr assess` 可跑；报告区分 pass/fail/incomplete；
4. 旧 `out/` 已移入 `archive/out/`，文档/脚本不再引用根 `out/`；
5. 迁移日志、缺口清单、expected sha 可追溯。

## 8. 执行记录（2026-11-13）

已执行 Phase 0–3（Phase 4–5 等 C++ 流水线）：

```text
# 一次性命令，已执行；脚本随后删除
python tools/assessment/migrate_corpus.py --apply
python tools/assessment/check_units.py
# ready=4 dev-only=2
```

| class | id | 图片 | truth | 状态 |
|---|---|---:|---|---|
| P | `night_dancer` | 4 | `night_dancer.gp5` | ready |
| P | `old_man_and_sea` | 1 | `old_man_and_sea.gp5` | ready |
| P | `kletka` | 3 | `kletka.gp5` | ready |
| V | `hanabi` | 4 | `hanabi.gp5` + `truth-user.json` | ready（107 小节） |
| V | `yuai` | 7 | — | dev-only |
| V | `stay_with_me` | 12 | — | dev-only |

- P 类输入从 `archive/out/p1/<曲名>/input/` 恢复；V/S 从 `corpus/` 复制。
- truth 复制为 ASCII 文件名；`origin_name` 保留 UTF-8 原名；见 `assessment/README.md`。
- `rokunen`：`archive/out/p1/六兆年/truth.json` 存在，但 `input/` 目录缺失，暂不建单元。
- 当前缺口：`rokunen` 图片 7 张；`yuai`/`stay_with_me` truth。
- 本次只保留长期校验脚本 `check_units.py`；一次性 `migrate_corpus.py` 已执行并删除。
  `python/aiaomr_assess` 评分器仍待实现。
- 下一步：C++ 流水线可用后按 Phase 4 冻结 `expected/`，Phase 5 接 `aiaomr assess` 与 CI。

## 9. Manual review 接入（assessment）

> 规则细节见 [architecture/manual_review.md](../architecture/manual_review.md) 与
> [spec/manual_review_spec.md](../../spec/manual_review_spec.md)；本节只定义 assessment 侧的行为。

### 9.1 触发与范围

- `aiaomr assess --review`：对本次实际运行的 ready 单元生成审核图；dev-only 单元可选。
- 失败单元：即使没显式 `--review`，也自动生成该单元审核图，路径写进报告。
- 不带 `--review`：不生成任何 review 目录。
- review 生成失败只记 warning；不改评分、退出码、报告 pass/fail。

### 9.2 输出布局

```text
assessment/review/<yyyymmddhhmm>/
  index.json
  P/night_dancer/            # 平铺：page_*.profile.json / purified/stitch.png / annotations.json
  V/hanabi/…
  S/…
```

- 时间戳本地 Asia/Shanghai；同分钟重跑加 `_01`。
- 只为实际跑到的层生成子目录（`--until` 控制）。
- 每层一个 `annotations.json`；图名/颜色见 spec。
- `assessment/review/` 进 `.gitignore`，可随时删；不写入 `P|V|S` 原始单元。

### 9.3 各层输出（assessment）

| 层 | 输出 | 审核重点 |
|---|---|---|
| recognition | `page_001.profile.json`（无图片） | class、乐器、行序列 |
| purify | `purified/stitch` | 内容框、UI、拼页/接缝 |
| skeleton | `systems/measures/crops` | 小节数/编号、裁切边界 |
| measure | `m0001.png`、`m0001.evidence.png` | 弦品/时值/弃权 |
| writers | `validate.json` | roundtrip/audit/映射 |

### 9.4 与报告的关系

- 报告可选字段 `review` 指向该单元 review 根目录；不参与指标计算。
- `check_units` 不扫描 `assessment/review/`，review 不产生 incomplete。
- expected/golden 更新前先 `run --review` 人工确认；不得用 review 图替代 truth。

### 9.5 验收

1. `assess --review` 生成 `<timestamp>/<class>/<id>/` 平铺图与 annotations（recognition 只写 profile JSON）；
2. 失败单元自动有 review；报告能定位路径；
3. 不带 `--review` 无 review 目录；
4. `git status` 不出现 `assessment/review/`；
5. review 不影响评分、退出码和 expected。
