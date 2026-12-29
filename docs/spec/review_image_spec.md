# review 图片标注规范（review image spec）

> 状态：v1.1（2026-12-29；补标签避让/截断、JSON bbox 裁剪、reason、V 预检回退）。适用于 `aiaomr run --review` 生成的 `page_XXX.<stage>.review.png` 及配套 `json/annotations.<stage>.review.json`。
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
| `purify` | `compose_pages` 投影页（零系统页用 page fallback） | `seam`（若有） | P 无接缝时可能没有任何标注，只用于看净化后的页面；不画 UI mask、system band/core、rows 行线（这些在 dump 的 purify 证据里，不在 review 图）。 |
| `skeleton` | 同上 | 小节框、签名字形、行末 courtesy 拍号、`seam` | 不画 staff/TAB 符号。 |
| `staff` | 同上 | 符头、符干、横梁、符尾、临时记号、附点、tie/slur、staff 滑音 | 不画小节框/签名字形/TAB/休止。 |
| `measure` | 同上 | staff 符号 + 签名字形 + 小节框 + TAB 数字/闷音/tie/滑音 + 休止/钩/附点 + 弃权/失败 + `seam` | `--until write` 写的就是这一层。 |

- `recognition` 不生成 review 图片，只写 `json/page_XXX.profile.json`。
- `--review-level minimal` 只写第一页，仅作冒烟，不代表整曲。
- V 类按行重排后出图：`image`/`bbox` 都是重排后的页坐标，不是源帧坐标；重排公式见 [manual_review_spec.md](manual_review_spec.md) §1.5.2。
- V 的每页必须至少有一个 system；零系统页不是合法的重排输入。CLI 预检不满足时整曲回退单窗口批处理，不再进入增量 writer。

## 3. 坐标与几何

- `bbox = [x0, y0, x1, y1)`，整数，review 页原生像素；右下边界不包含。
- `x0 < x1`、`y0 < y1`；空框不画。
- 每个 item 带 `image` 与 `scale`；`scale` 恒为 `1.0`。顶层 header 不再放 `image/page/system/measure/scale`。
- PNG 绘制与 JSON `bbox` 都裁剪到画布 `[0,width]×[0,height]`；完全在画布外的 item 会得到空框（`x0==x1` 或 `y0==y1`），标签仍可能夹紧到画布内显示。
- 旋转/去斜页以 `compose_pages` 投影后的虚拟页为基准；原始坐标变换写 `source.transform`（如有）。

## 4. 视觉语法

| 图元 | 用途 | 规则 |
|---|---|---|
| 外框 | 区域/字形定位（measure、signature、rest、tab digit、abstain） | 实线；区域框 1 px，字形框/弃权框 2 px（abstain 当前为 1 px + X）。 |
| 半透明染色 | 已识别墨迹（符头、beam、flag、rest、临时记号/附点） | alpha 0.70；rest 本体只染字形墨迹，不染谱线。 |
| 折线/线 | tie、slur、滑音、符干、seam | 2 px；tie/slur/滑音沿检测点画折线，无点时退化为 bbox 框。 |
| 标签 | 文字证据 | 白字 + 65% 黑底 + 底边 2 px 对象色；放在 bbox 上方。 |
| X / 虚线 | 弃权、失败、低置信 | 当前 abstain/failure 用红框 + X；低置信虚线尚未实现（见 §9）。 |

绘制顺序：底图 → 所有几何/染色/框 → 所有标签 →（可选）legend/footer。当前 review 不画 legend/footer。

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

说明：颜色有复用（黄色同时用于 tie/slur/滑音/seam，红色同时用于小节框/弃权），必须结合线型、X、标签和 kind 判断；不要只看颜色。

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
- **未实现**：按 `layer → confidence` 排序、低置信视觉样式；标签仍可能盖住乐谱（黑底保证可读）。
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
| `items[].confidence` | 否 | 0–1；当前仅部分 rest 有 |
| `items[].reason` | 否 | 原因码；abstain/failure 写入（rest/data/evidence/行级），label 同时保留可读原因 |

当前 JSON 是**索引**，不是可重绘的完整几何：`quad`、`polyline`、`points`、`ellipse_axes`、`angle_deg` 未序列化；`id`、逐 item `layer`、`page/system/measure`、`variant`、`hook_bboxes` 也不存在。重绘/精确比对需同时保留 PNG 或 dump。

## 9. 已知差距（按优先级）

1. **低置信未表达**：head/tab 的 confidence 未传入 review，也没有虚线/角标。
2. **V seam 归行**：源页多条 seam 都归到该源页第一行并夹紧，可能叠在一起；应分配所属行或另出接缝诊断页。
3. **分阶段图内容**：purify 只有 seam；skeleton 没有 system/crop/rows 线；staff 没有小节框。若需要回答旧规范 §7 的 purify/skeleton 问题，需要补输入/overlay。
4. **JSON 完整几何**：`quad/polyline/points/ellipse_axes/angle_deg` 未序列化；如要机器重绘，需补字段。
5. **标签层级**：没有逐 item `layer`/`confidence` 排序；同位置标签按 items 顺序占位。

## 10. 与旧 `manual_review_spec.md` 的关系

本文件覆盖旧文件 §1–§3、§5–§6 中关于 review 图片颜色、标签、字体、图例、JSON 字段的描述；旧文件中与本文冲突的示例（`r8 @L2`、`M<n>` 仅 cell、`label` 必填、图例/页脚、`m0001.png`、`s=2 f=5` 等）以本文为准。旧文件保留 CLI 产物分级、review 发布/窗口合并、V 行重排公式与各层检查表。
