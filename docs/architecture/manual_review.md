# 人工审核输出（manual review）计划

> 状态：Draft v0.3（2026-11-13）。上级架构见 [outline.md](outline.md)；具体颜色/画法见
> [spec/manual_review_spec.md](../spec/manual_review_spec.md)。
> v0.3 起：每首曲子的审核目录**平铺**，不再分 recognition/purify 子目录；recognition 只输出
> profile JSON，不输出图片；purify 不再输出单独的 mask.png。

## 0. 定位

- Review 图**只给人看**：不参与评分、不参与 golden、不影响退出码、不参与 CI 断言。
- 只有 CLI 带 `--review` 才生成；不带就完全不写图。
- 输出放在 `assessment/review/` 下，不污染 `assessment/P|V|S` 的原始语料。
- 可随时删除；`assessment/review/` 进 `.gitignore`。

## 1. CLI

```bash
aiaomr assess --set assessment/P [--case <song>] --review
aiaomr run --input <图片|目录> --class P|V|S [--song <ascii_name>] --review
```

- `--review` 不需要参数；根目录固定 `assessment/review/`。
- `assess --review` 走 `<class>/<song>/`；`run --review` 走 `single/<song>/`（单曲测试专用）。
- 每个 `<song>/` 目录**平铺**放该曲所有审核产物，不再按层建子目录。
- `--until` 控制生成到哪一层；只生成实际跑到层的产物。
- `--dump` 与 `--review` 独立：`--dump` 写机器中间产物（`out/<song>/dump/<layer>/`，不参与人工审核）；
  `--review` 写平铺的人工审核目录。
- 退出码与是否 review 无关；review 失败只记 warning，不阻断主流程。

## 2. 目录结构

```text
assessment/review/<yyyymmddhhmm>/
  index.json
  single/
    <song>/                       # run --review，单曲测试专用；目录平铺
      page_001.profile.json       # recognition：只输出文件，不输出图片
      page_001.purified.png          # purify：净化后 + content 框 + UI mask 叠加 + 页脚
      page_001.stitch.png         # 仅拼接页有（有 seams 时）
      annotations.json            # purify 的标注清单（content/mask/seam/帧标签）
  P/
    night_dancer/
      page_001.profile.json
      page_001.purified.png
      annotations.json
  V/
    hanabi/
      page_001.profile.json
      page_001.purified.png
      annotations.json
  S/
    <song>/...
```

规则：

- 每首曲子一个目录，目录内**全部平铺**；不再有 `recognition/`、`purify/` 等 stage 子目录。
- **recognition 不输出图片**：它没有坐标可画，只输出 `page_XXX.profile.json`（class/乐器/弦数/
  行序列/confidence/provider/prompt_version）。
- **purify 不输出 mask.png**：UI/遮挡掩码只作为 `annotations.json` 的 `mask` 区域，在
  `purified.png` 上以品红半透明叠加展示；需要核对掩码坐标时读 JSON。
- `stitch.png` 只在有拼接接缝时生成。
- **只保留净化后图 `page_XXX.purified.png`**，不再输出 before/after 对照图。
- 时间戳：**本地时间 Asia/Shanghai**，格式 `yyyymmddhhmm`；同一分钟重复运行用 `_01`、`_02` 后缀。
- `assess --review`：`<class>/<song>/`；`run --review`：`single/<song>/`。
- `single/<song>` 的 `song` 取 `--song`，默认输入 stem；必须 ASCII，非 ASCII 用 `_` 替换并附 8 位 sha。
- 不复制原始输入/truth 到 review；review 只存图、JSON 和 `index.json`。
- 不生成 `_summary/` 之类的额外汇总目录；快速预览直接看各单元的 `page_*.purified.png`。

## 3. 每层输出什么

| 层 | 输出 | 审核什么 |
|---|---|---|
| recognition | `page_XXX.profile.json`（无图片） | class、乐器、行序列、provider/prompt 版本 |
| purify | `page_XXX.purified.png`、`page_XXX.stitch.png`（可选）、`annotations.json` | 内容框、UI 掩码、重/漏页、接缝 |
| skeleton（M2+） | 仍是平铺图 + JSON，具体文件名在该层实现时定 | 小节数/编号、裁切边界 |
| measure（M3+） | 同上 | 弦品、时值、漏/多、abstain 原因 |
| writers（M4+） | 同上 | tie/技巧/弦号/文本 |

- 需要“看到所有符头”时看 measure 层 evidence 图；需要“看到切好的小节”时看 skeleton 层图。
- recognition 没有行框；真正的谱行/小节框由 skeleton 输出。
- 需要“重新拼接后的五线谱/小节”时看 skeleton 的 `page_*.systems.png` 或拼接图。

## 4. 各测试环节怎么用

| 环节 | 是否生成 review | 说明 |
|---|---|---|
| assessment | `assess --review` 生成 | 主入口；失败单元自动生成该单元 review |
| 单曲调试 | `run --review` 生成 | 走 `single/<song>/`；`song` 取 `--song` 或输入 stem |
| 单元/API 测试 | 默认不生成 | 只测文本/坐标；需要看图时用 `run --review` 跑 fixture |
| golden 更新 | 不自动生成 | 先 `run --review` 人工看，再 `make_expected --freeze` |
| nightly | 可选 `--review` | 图作为 CI artifact 上传；不参与通过/失败 |

- review 不写入 `assessment/expected/`，也不影响 `check_units`。
- 失败重跑时可复用同一时间戳目录或新建；不要覆盖别的运行。

## 5. `index.json` 与 `annotations.json`

根目录 `index.json`：

```json
{"schema_version":1,"run":"202611131106","timezone":"Asia/Shanghai",
 "mode":"single|assessment",
 "units":[{"class":"P","id":"night_dancer","stages":["recognition","purify"]}]}
```

`stages` 只记录实际跑过的层，不再对应子目录。

每首曲子一个 `annotations.json`（recognition 的 profile 数据在各 `page_XXX.profile.json`）：

```json
{"schema_version":1,"layer":"purify","stage_dir":"night_dancer",
 "items":[{"image":"page_001.purified.png","kind":"content","bbox":[x0,y0,x1,y1],
           "color":"#00FF66","label":"content","scale":0.58}]}
```

- `bbox` 用页面坐标（缩放前）；`image` 相对当前 song 目录；`scale` 记录审核图缩小比例。
- 字段/颜色枚举见 spec；`index.json` 只做清单，不存大字段。

## 6. 验收

1. 不带 `--review`：`assessment/review/` 不产生新目录。
2. `assess --review`：按 `<timestamp>/<class>/<song>/` 生成平铺产物。
3. `run --review`：按 `<timestamp>/single/<song>/` 生成平铺产物。
4. 每首曲子：`page_XXX.profile.json` 数 = 输入页数；purify 产物齐全（purified/annotations），
   无 `mask.png`、无 stage 子目录、无 `_summary/`。
5. review 损坏/生成失败只 warning，不影响评分和退出码。
6. `git status` 不出现 `assessment/review/`（已在 .gitignore）。
