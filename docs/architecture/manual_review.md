# 人工审核输出（manual review）计划

> 状态：Draft v0.3（2026-11-13）。上级架构见 [outline.md](outline.md)；具体颜色/画法见
> [spec/manual_review_spec.md](../spec/manual_review_spec.md)。
> v0.4 起：每个单元目录里图和 md 在根、**所有 JSON 进 `json/` 子目录**；不再按层建 stage 子目录。recognition 只输出
> profile JSON，不输出图片；purify 不再输出单独的 mask.png。

## 0. 定位

- Review 图**只给人看**：不参与评分、不参与 golden、不影响退出码、不参与 CI 断言。
- 只有 CLI 带 `--review` 才生成；不带就完全不写图。
- 输出放在 `assessment/review/` 下，不污染 `assessment/P|V|S` 的原始语料。
- 可随时删除；`assessment/review/` 进 `.gitignore`。

## 1. CLI

```bash
python tools/assessment/run_assessment.py --set assessment/P [--case <song>]
aiaomr run --input <图片|目录> --class P|V|S [--song <ascii_name>] --review
```

- `run_assessment.py` 默认写 review（`assessment/review/<时间戳>/<class>/<song>/`，可用 `--review-root` 覆盖）。
- `--review` 不需要参数；根目录固定 `assessment/review/`。
- `run --review` 走 `single/<song>/`（单曲测试专用）。
- 每个 `<song>/` 目录里：**图和 md 放在 unit 根，所有 JSON 统一放 `json/` 子目录**（不平铺）。
- `--until` 控制生成到哪一层；只生成实际跑到层的产物。
- `--dump` 与 `--review` 独立：`--dump` 写机器中间产物（`out/<song>/dump/<layer>/`，不参与人工审核）；
  `--review` 写人工审核目录。
- 退出码与是否 review 无关；review 失败只记 warning，不阻断主流程。

## 2. 目录结构

```text
assessment/review/<yyyymmddhhmm>/
  index.json
  single/
    <song>/                          # run --review，单曲测试专用
      page_001.measure.review.png     # --until measure/write：最终环节图（叠加前序阶段）
      page_001.staff.review.png       # --until staff 时才会写
      page_001.skeleton.review.png    # --until skeleton 时才会写
      page_001.purify.review.png      # --until purify 时才会写
      measure_7.staff.review.png      # --measure-index N 的单小节图
      measure_review.md               # assessment 的逐小节对照说明（有则写）
      json/
        page_001.profile.json         # recognition
        skeleton.json                 # skeleton
        staff.json                    # staff
        measure.json                  # measure
        rests.json                    # 休止（measure dump）
        annotations.<stage>.review.json
        annotations.rests.json
  P/
    night_dancer/
      page_001.measure.review.png
      json/
        ...
  V/
    hanabi/...
  S/
    <song>/...
```

规则：

- 每首曲子一个目录；**unit 根只放图（`page_*.png`、`measure_*.staff.review.png`）和 md**，
  其余 JSON 全部进 `json/` 子目录。
- **recognition 不输出图片**：只输出 `json/page_XXX.profile.json`（class/乐器/弦数/行序列/
  confidence/provider/prompt_version）。
- **purify 不输出 mask.png**：UI/遮挡掩码只作为 annotations 的 `mask` 区域，在最终环节
  `page_XXX.<stage>.review.png` 上以半透明叠加展示。
- 单阶段图命名 `page_XXX.<stage>.review.png`；**只输出 `--until` 停下的最后一个环节**
  （该图已叠加前序阶段标注，不写中间环节图）；`--measure-index N` 额外输出
  `measure_<N>.staff.review.png`。
- V 类：purified 页是行拼接出的长条，review 按行拆开重新分页（页高上限 = 本页行宽 × 1.5，
  行不拆开），避免整首曲子变成一张超长图片；P/S 保持一 purified 页一张图。
- 时间戳：**本地时间 Asia/Shanghai**，格式 `yyyymmddhhmm`；同一分钟重复运行用 `_01`、`_02` 后缀。
- `assess --review`：`<class>/<song>/`；`run --review`：`single/<song>/`。
- `single/<song>` 的 `song` 取 `--song`，默认输入 stem；必须 ASCII，非 ASCII 用 `_` 替换并附 8 位 sha。
- 不复制原始输入/truth 到 review；review 只存图、`json/`、`measure_*.md` 和根 `index.json`。
- 不生成 `_summary/` 之类的额外汇总目录；快速预览直接看各单元的 `page_*.review.png`。

## 3. 每层输出什么

下表“图片”列只在 `--until` 停在该层（即该层是最后一个环节）时才输出；
`json/annotations.<stage>.review.json` 也只写该层的（中间环节既不写图也不写 annotations JSON，
最终环节的 JSON 里已含前序阶段的全部 item）。后一层图已叠加前一层标注，因此不写中间环节图。

| 层 | 输出 | 审核什么 |
|---|---|---|
| recognition | 仅 `json/page_XXX.profile.json`（无图片、无 annotations） | class、乐器、行序列、provider/prompt 版本 |
| purify | `page_XXX.purify.review.png`（`--until purify` 时） + `json/annotations.purify.review.json` | 内容框、UI 掩码、重/漏页、接缝 |
| skeleton（M2+） | `page_XXX.skeleton.review.png`（`--until skeleton` 时） + `json/annotations.skeleton.review.json`、`json/skeleton.json` | 小节数/编号、裁切边界 |
| staff（M3+） | `page_XXX.staff.review.png`（`--until staff` 时） + `json/annotations.staff.review.json`、`json/staff.json` | 符头/符干/横梁/符尾/降号检测 |
| measure（M3+） | `page_XXX.measure.review.png`（`--until measure/write` 时） + `json/annotations.measure.review.json`、`json/measure.json`、`json/rests.json`（audit.json 仅离线，不画进 review） | 弦品、漏/多、休止、abstain 原因 |
| writers（M4+） | 同上（最终环节仍是 measure 图） | tie/技巧/弦号/文本 |

- measure 的 `json/audit.json` 只做离线残差覆盖率统计（task-80 起删除 uncovered candidate
  检测，`candidates` 恒空、`candidates_removed=true`）；**review 层完全不引用 audit 数据**：
  不画 uncovered 红框/candidate 框/audit mask/audit label 或 summary。review 图只画
  measure/staff/skeleton/purify 的正常检测证据。口径见 `docs/spec/measure_spec.md` §5。

- 需要“看到所有符头/符干/横梁/符尾”时看 staff 阶段 `page_XXX.staff.review.png` 与
  `json/staff.json`；需要“看到切好的小节”时看 skeleton 层图。
- recognition 没有行框；真正的谱行/小节框由 skeleton 输出。
- 需要“重新拼接后的五线谱/小节”时看 `page_*.skeleton.review.png`。

## 4. 各测试环节怎么用

| 环节 | 是否生成 review | 说明 |
|---|---|---|
| assessment | `assess --review` 生成 | 主入口；失败单元自动生成该单元 review |
| 单曲调试 | `run --review` 生成 | 走 `single/<song>/`；`song` 取 `--song` 或输入 stem |
| 单元/API 测试 | 默认不生成 | 只测文本/坐标；需要看图时用 `run --review` 跑 fixture |
| golden 更新 | 不自动生成 | 先 `run --review` 人工看，再 `make_expected.py --freeze-measure` |
| nightly | 可选 `--review` | 图作为 CI artifact 上传；不参与通过/失败 |

- review 不写入 `assessment/expected/`，也不影响 `check_units`。
- 失败重跑时可复用同一时间戳目录或新建；不要覆盖别的运行。

## 5. `index.json` 与 `json/` 下的注解

根目录 `index.json`：

```json
{"schema_version":1,"run":"202611131106","timezone":"Asia/Shanghai",
 "mode":"single|assessment",
 "units":[{"class":"P","id":"night_dancer","stages":["recognition","purify"]}]}
```

`stages` 只记录实际跑过的层，不对应子目录。

每个 `<song>/json/` 一个 `annotations.<stage>.review.json`
（recognition 的 profile 在各 `json/page_XXX.profile.json`）：

```json
{"schema_version":1,"layer":"purify","stage_dir":"night_dancer",
 "items":[{"image":"page_001.purify.review.png","kind":"seam","bbox":[x0,y0,x1,y1],
           "color":"#FFD400","label":"seam","scale":1.0}]}
```

- `bbox` 用页面原生像素坐标；`image` 相对当前 song 目录（图在 unit 根，JSON 在 `json/`）；
  `scale` 恒为 `1.0`（review 图不做二次缩放）。
- 字段/颜色枚举见 spec；`index.json` 只做清单，不存大字段。

## 6. 验收

1. 不带 `--review`：`assessment/review/` 不产生新目录。
2. `assess --review`：按 `<timestamp>/<class>/<song>/` 生成产物。
3. `run --review`：按 `<timestamp>/single/<song>/` 生成产物。
4. 每首曲子：`json/page_XXX.profile.json` 数 = 输入页数；最终环节产物齐全
   （`page_*.{purify,skeleton,staff,measure}.review.png` 之一 + 同名
   `json/annotations.<stage>.review.json`），无中间环节图、无 `mask.png`、无平坦 JSON、
   无 stage 子目录、无 `_summary/`。
5. review 损坏/生成失败只 warning，不影响评分和退出码。
6. `git status` 不出现 `assessment/review/`（已在 .gitignore）。
