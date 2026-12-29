# review 图片标注规范（review image spec）

> 状态：v1.2（2026-12-29；补 JSON 完整几何、低置信虚线、V seam 归行、purify/skeleton 阶段 overlay）。适用于 `aiaomr run --review` 生成的 `page_XXX.<stage>.review.png` 及配套 `json/annotations.<stage>.review.json`。
> 本文件是 review 图片标注语法、标签与颜色的事实来源；CLI 发布、窗口合并、V 行重排流程见 [manual_review_spec.md](manual_review_spec.md)。
> review 只给人看，不参与评分/golden；图上画的是**检测器输出**，不是 truth/expected。

## 1. 目标与原则

- 一页一图：每张 PNG 是一张 review 页，按页面原生像素输出，不做二次缩放。
- 不修改底图：所有标注叠加在副本上；半透明染色不超过 70%，不透明填充只用于小标签底。
- 标签优先：先看文字标签，再看颜色/线型；颜色不是唯一线索。
- 标签短且稳定：只写人需要核对的语义，不写内部枚举名、坐标、线号或调试字段。
- 同一输入重复运行，PNG 逐字节一致；不写时间戳/软件版本。
- 分阶段：图只画当前 stage 的标注；`measure` 是合成视图（见 §2）。

## 2. 每张图里有什么

| stage | 底图 | 叠加内容 | 备注 |
|---|---|---|---|
| `purify` | `compose_pages` 投影页（零系统页用 page fallback） | `system band`（`system`）、`core`（`crop`）、`rows[].lines` 灰横线（`ScoreSystem` 可得时，顺序在 seam 前）、`seam`（若有） | 不画 UI mask（在 dump 的 purify 证据里）。P 无接缝时仍有 band/core/rows 标注。 |
| `skeleton` | 同上 | `SystemLayout.band`（`system`）、`rows` 行线（`staff_box`）、crop 框（`crop`，与 measure 同框、先画）、小节框、签名字形、行末 courtesy 拍号、`seam` | 不画 staff/TAB 符号；`measure` 框后画，覆盖同位置 crop 1 px 边界。 |
| `staff` | 同上 | 符头、符干、横梁、符尾、临时记号、附点、tie/slur、staff 滑音、低置信虚线 | 不画小节框/签名字形/TAB/休止。 |
| `measure` | 同上 | staff 符号 + 签名字形 + 小节框 + TAB 数字/闷音/tie/滑音 + 休止/钩/附点 + 弃权/失败 + `seam` + 低置信虚线 | `--until write` 写的就是这一层。 |

- `recognition` 不生成 review 图片，只写 `json/page_XXX.profile.json`。
- `--review-level minimal` 只写第一页，仅作冒烟，不代表整曲。
- V 类按行重排后出图：`image`/`bbox` 都是重排后的页坐标，不是源帧坐标；重排公式见 [manual_review_spec.md](manual_review_spec.md) §1.5.2。
- V 的每页必须至少有一个 system；零系统页不是合法的重排输入。CLI 预检不满足时整曲回退单窗口批处理，不再进入增量 writer。

## 3. 坐标与几何

- `bbox = [x0, y0, x1, y1)`，整数，review 页原生像素；右下边界不包含。
- `x0 < x1`、`y0 < y1`；空框不画。
- 每个 item 带 `image` 与 `scale`；`scale` 恒为 `1.0`。顶层 header 不再放 `image/page/system/measure/scale`。
- PNG 绘制与 JSON `bbox` 都裁剪到画布 `[0,width]×[0,height]`；完全在画布外的 item 会得到空框（`x0==x1` 或 `y0==y1`），标签仍可能夹紧到画布内显示。
- `confidence` 写出时保留 4 位小数（与 dump 数值精度契约一致）。
- 旋转/去斜页以 `compose_pages` 投影后的虚拟页为基准；原始坐标变换写 `source.transform`（如有）。
- 可选完整几何字段：`quad`/`polyline`/`points` 为 `[[x,y],...]`，`ellipse_axes` 为 `[a,b]`（完整轴长），`angle_deg` 为度；坐标与 item 保存坐标一致（V 重排后已平移），不裁剪到画布；`bbox` 仍裁剪到画布。

## 4. 视觉语法

| 图元 | 用途 | 规则 |
|---|---|---|
| 外框 | 区域/字形定位（measure、signature、rest、tab digit、abstain） | 实线；区域框 1 px，字形框/弃权框 2 px（abstain 当前为 1 px + X）。 |
| 半透明染色 | 已识别墨迹（符头、beam、flag、rest、临时记号/附点） | alpha 0.70；rest 本体只染字形墨迹，不染谱线。 |
| 折线/线 | tie、slur、滑音、符干、seam | 2 px；tie/slur/滑音沿检测点画折线，无点时退化为 bbox 框。 |
| 标签 | 文字证据 | 白字 + 65% 黑底 + 底边 2 px 对象色；放在 bbox 上方。 |
| X / 虚线 | 弃权、失败、低置信 | abstain/failure 用红框 + X；带 `confidence` 且 `< 0.60` 的 item 在几何外叠加黄色 2 px 虚线框（仅视觉提示，不裁剪/不改判定）。 |

绘制顺序：底图 → 按 items 顺序画几何/染色/框（每个 item 的几何后立即叠加其低置信虚线框）→ 所有标签 →（可选）legend/footer。当前 review 不画 legend/footer。

## 5. 颜色与线型

| 对象 | kind | 颜色 | 画法 |
|---|---|---|---|
| 小节框 | `measure` | 奇 `#FF4D4F` / 偶 `#40A9FF` | 1 px 实线；相邻格交替 |
| 谱号/调号签名 | `signature_clef` / `signature_key` | `#00E5FF` | 1 px 实线 + 标签 |
| 拍号签名 | `signature_time` | `#00B0FF` | 1 px 实线 + 标签 |
| 行末 courtesy 拍号 | `time_signature` | `#00B0FF` | 2 px 实线 + 标签 |
| 符头 | `staff_ellipse` | `#FF00FF` | 70% 旋转椭圆填充 + 1 px 轮廓 |
| 符干 | `staff_line` | `#FF00FF` | 1 px 竖线 |
| 横梁 | `beam` | `#C77DFF` | 70% 四边形填充 + 1 px 轮廓 |
| 符尾 | `flag` | `#F48FB1` | 70% 墨迹/中心线染色 |
| 临时记号/附点 | `glyph` | `#00FF00` | 只染字形墨迹，不染谱线 |
| tie/slur | `staff_tie` / `staff_slur` | `#FFD400` | 2 px 折线；无 label |
| staff 滑音 | `staff_slide` | `#FFD400` | 2 px 折线；无 label |
| TAB 数字/闷音 | `tab_digit` / `tab_mute` | `#F28C28` / `#8E24AA` | 2 px 外框 + 标签 |
| TAB tie | `tie` | `#FFD400` | 2 px 水平线 + 标签 |
| TAB 滑音 | `slide` | `#FFD400` | 2 px 折线 + 标签 |
| 休止本体 | `rest` | `#00FFFF` | 墨迹 100% 染色 + 2 px 外框 + 标签 |
| 休止钩 | `rest_hook` | `#00C4D6` | 只染钩带墨迹 |
| 休止附点 | `glyph` | `#00FF00` | 只染点墨迹 |
| 弃权/失败 | `abstain` / `failure` | `#FF3B30` | 1 px 框 + X + 原因标签 |
| 拼接接缝 | `seam` | `#FFD400` | 2 px 虚线 + 标签 `S` |
| system band（purify） | `system` | `#1E88E5` | 1 px 实线 + 标签 `system N` |
| system core（purify） | `crop` | `#F28C28` | 1 px 实线 + 标签 `core N` |
| system band（skeleton） | `system` | `#00A6D6` | 1 px 实线；无标签 |
| crop（skeleton） | `crop` | `#00FF66` | 1 px 实线；无标签；与 measure 同框、先画 |
| rows 行线（purify/skeleton） | `staff_box` | `#9E9E9E` | 1 px 横线（1 px 高框），无标签 |
| 低置信提示 | 任意带 `confidence` 的 item | `#FFD400` | 对象外框外的 2 px 虚线矩形；confidence < 0.60 |

说明：颜色有复用（黄色同时用于 tie/slur/滑音/seam/低置信，红色同时用于小节框/弃权），必须结合线型、X、标签、kind 和 `confidence` 判断；不要只看颜色。低置信阈值是命名常量 `kReviewLowConfidenceThreshold = 0.60`，仅审核图视觉提示（低于实测已接受项的最低置信，不参与识别/评分/裁剪）。

## 6. 标签规范（核心）

### 6.1 通用

- 使用 ASCII 大写/小写字母、数字和少量符号；不用中文、emoji、内部枚举名。
- 不写 `@L2` 这类行号、不写坐标、不写 `full`/`dotted` 等可由底图/几何看出的字段。
- 标签可为空：符头、符干、横梁、符尾、tie/slur、staff 滑音、休止钩、临时记号/附点等以图形为主，`label` 写空串；JSON 允许空 label。
- 超长标签在 PNG 中截断为“最长可放前缀 + `...`”；JSON 保留完整 label。
- 一个对象只画一个标签；标签在所有几何之后统一绘制（当前实现）。

### 6.2 小节

`M<cell>` + 可选 `p<printed>` + 可选 `x<N>`：

- `cell`：显示格序号（1 起，跨页连续），也是 JSON/下游按格定位的键。
- `p<printed>`：印刷小节号；仅当印刷号可读且与 `cell` 不同时写。
- `x<N>`：多小节休止计数（`multi_rest_count > 1`）时写；`N` 是该显示格代表的小节数。

示例：`M4`（cell=4、印刷号=4、单小节）；`M4 p25`（cell=4、印刷号=25）；`M2 p9 x8`（cell=2、印刷号=9、8 小节休止）。

`M<cell>` **不是印刷小节号**；印刷号以 `p` 前缀或底图上的印刷数字为准。多小节休止覆盖范围用 `x<N>`，完整范围见 `skeleton.json` 的 `printed`/`multi_rest_count`。

### 6.3 休止

`r<denominator>`：分母表示时值，`r1`=全休止、`r2`=二分、`r4`=四分、`r8`=八分、`r16`=十六分、`r32`=三十二分、`r64`=六十四分。

- 附点：每个附点加一个 `.`，如 `r4.`、`r4..`。
- **不写** `@L<line>`、不写 `full`；休止线位由底图/框表示，是否整小节见 `measure.json` 的 `full_bar`。
- 示例：`r1`、`r2`、`r4`、`r8`、`r16`、`r4.`。

### 6.4 TAB 与滑音

- 普通数字：`<弦字母>:<品>`，如 `E:6`、`A:12`；弦字母 4/3/2/1 弦 = G/D/A/E。
- 被括号夹住的 tie/幽灵音：`A:(6)`；闷音：`X`。
- TAB 滑音：`slide up <弦>:<品>` / `slide down <弦>:<品>`，如 `slide up G:3`、`slide down D:10`；shift/legato 用 `slide shift ...` / `slide legato ...`。
- staff 侧滑音无标签，只画黄色折线。

### 6.5 签名字形

- 谱号：`B`（bass）、`T`（treble）、`?`（未知）。
- 调号：`<n>#` / `<n>b`，如 `5#`、`3b`；不可读写 `K?`（**不是 C 大调**）。
- 拍号：`<beats>/<beat_type>`，如 `4/4`；不可读写 `T?`。

### 6.6 弃权与失败

- 弃权：`abstain <reason>`，如 `abstain glyph_unreadable`、`abstain rest_row_failed`。
- 失败：`failure <reason>`，如 `failure tab_scan_unavailable`。
- 不允许只写 `A`、`F` 或空标签；原因必须能从图上读到。

### 6.7 接缝

`seam` 标签固定为 `S`；同一张图多条接缝时用位置区分。

## 7. 字体、标签底与放置

- 字体：OpenCV Hershey Simplex（`FONT_HERSHEY_SIMPLEX`），字号由短边决定：`scale = clamp(short_side * 0.00025, 0.55, 0.70) * 0.9`；约 14–17 px。
- 标签：白字；65% 黑底；底边 2 px 对象色；内边距 3 px/2 px。
- 位置：优先放在 bbox 上方，左对齐；与已占用标签矩形冲突时依次尝试下方/右侧/左侧/四向偏移；贴边时向画布内夹紧；标签绘制在所有几何之后。
- 避让：每页维护已占用标签矩形；12 个候选全部冲突时取重叠面积最小者（并列取候选顺序最早）。超长标签按画布宽度截断为最长前缀 + `...`。
- **未实现**：按 `layer → confidence` 排序。低置信已实现为黄色虚线框（不改标签、不排序）；标签仍可能盖住乐谱（黑底保证可读）。
- 阅读建议：review 图按原生像素输出，标签为 100% 缩放设计；整页缩放到屏幕时标签会变小，建议用 `python tools/assessment/review_inspect.py --review-root <root> crop <unit> --bar <n>` 裁切查看。

## 8. `json/annotations.<stage>.review.json`（v1）

```json
{
  "schema_version": 1,
  "layer": "measure",
  "stage_dir": "old_man_and_sea",
  "items": [
    {"image": "page_001.measure.review.png", "kind": "measure",
     "bbox": [302, 438, 1073, 877], "scale": 1.0, "color": "#FF4D4F",
     "label": "M1 x8"},
    {"image": "page_001.measure.review.png", "kind": "rest",
     "bbox": [1839, 3100, 1864, 3139], "scale": 1.0, "color": "#00FFFF",
     "label": "r8", "confidence": 0.892},
    {"image": "page_001.measure.review.png", "kind": "abstain",
     "bbox": [2119, 4494, 2147, 4522], "scale": 1.0, "color": "#FF3B30",
     "label": "abstain glyph_unreadable", "reason": "glyph_unreadable"}
  ]
}
```

字段：

| 字段 | 必填 | 说明 |
|---|---|---|
| `schema_version` | 是 | 当前 `1` |
| `layer` | 是 | `purify` / `skeleton` / `staff` / `measure` |
| `stage_dir` | 是 | 歌曲/单曲目录名 |
| `items[].image` | 是 | 相对当前 song 目录的 PNG 文件名 |
| `items[].kind` | 是 | 见 §5；未登记 kind 使写出报 `E_TOOL` |
| `items[].bbox` | 是 | 原生像素 `[x0,y0,x1,y1)`；已裁剪到画布 |
| `items[].scale` | 是 | 恒 `1.0` |
| `items[].color` | 是 | 与 §5 一致 |
| `items[].label` | 是 | 人读文字；**允许空串**（见 §6.1） |
| `items[].confidence` | 否 | 0–1（4 位小数）；head/accidental/dot/rest/TAB 数字/tie/闷音/签名字形/拍号事件及由 stem 派生的 beam/flag 等有置信时写；< 0.60 画黄色虚线框 |
| `items[].reason` | 否 | 原因码；abstain/failure 写入（rest/data/evidence/行级），label 同时保留可读原因 |
| `items[].angle_deg` | 否 | 旋转角（度，4 位小数）；带椭圆几何时写（当前 `staff_ellipse`） |
| `items[].ellipse_axes` | 否 | `[a,b]` 完整轴长（不是半轴/外接框）；`staff_ellipse` 写 |
| `items[].quad` | 否 | beam 四角 `[[x,y]×4]`（左上/右上/右下/左下） |
| `items[].polyline` | 否 | 折线 `[[x,y],...]`（`flag` 中心线、`slide`/`staff_tie`/`staff_slur`/`staff_slide`） |
| `items[].points` | 否 | 离散墨迹点 `[[x,y],...]`（`flag` ink） |

当前 JSON 是**索引 + 可选完整几何**（v1 向后兼容：旧 item 可无几何字段）：有几何的 item 按字段写出 `quad`/`polyline`/`points`/`ellipse_axes`/`angle_deg`，点坐标保留 4 位小数；`bbox` 已裁剪到画布，几何字段保留原始 item 坐标（重绘时按画布裁剪）。`id`、逐 item `layer`、`page/system/measure`、`variant`、`hook_bboxes` 仍不存在。

## 9. 已知差距（按优先级）

1. **标签层级**：没有逐 item `layer` 排序；同位置标签按 items 顺序占位。
2. **staff 图**：仍只画符号（加低置信虚线），不含小节框/签名字形/TAB/休止/阶段 overlay。
3. **skeleton crop 可见性**：crop 与 measure 同框且先画，1 px 边界被后画的 measure 框覆盖；JSON 保留两类 item，肉眼主要看 measure 红/蓝框。
4. **purify UI mask**：review 图仍不画 mask（保留在 dump 的 purify 证据里）；系统行 overlay 只覆盖 band/core/rows。
5. **V seam 诊断**：源页行外/多条 seam 夹到最近行；同一行内多条仍按原 y 区分，但不另出接缝诊断页。

## 10. 与旧 `manual_review_spec.md` 的关系

本文件覆盖旧文件 §1–§3、§5–§6 中关于 review 图片颜色、标签、字体、图例、JSON 字段的描述；旧文件中与本文冲突的示例（`r8 @L2`、`M<n>` 仅 cell、`label` 必填、图例/页脚、`m0001.png`、`s=2 f=5` 等）以本文为准。旧文件保留 CLI 产物分级、review 发布/窗口合并、V 行重排公式与各层检查表。
