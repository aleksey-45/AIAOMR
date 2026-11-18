# 人工审核标注规范（manual review spec）

> 状态：Draft v0.2（2026-11-13）。输出计划见
> [architecture/manual_review.md](../architecture/manual_review.md)；本文规定颜色、线型、字号与画法。
> 目标：不同层、不同人画出的 review 图一致、可 diff、可机器读取。
> Review 只给人看，不参与评分/golden；根目录为
> `assessment/review/<yyyymmddhhmm>/<class>/<song>/`（`assess --review`）或
> `.../single/<song>/`（`run --review` 单曲测试），每首曲子平铺、不建 stage 子目录，
> 已加入 `.gitignore`。recognition 只输出 profile JSON（无图），purify 不输出 mask.png。

## 0. 总则

- 在原图**整页坐标**上标注；不移动、不裁切、不重采样内容。
- 标注只叠加在副本上；原图/裁片不修改。
- 一页一图；不要把多页拼成超长图。需要并排对比时另出 `compare_*.png`。
- 每首曲子一个 `annotations.json`，记录该曲所有标注项；图是 JSON 的可视化，不是唯一真相。
- 颜色是辅助，**文字标签是主证据**；不允许只靠颜色区分。
- 同一输入重复运行，PNG 必须逐字节一致（固定字体、固定压缩、无时间戳）。
- recognition 没有坐标可画，不生成图片，只输出 `page_XXX.profile.json`。

## 1. 颜色与线型

### 1.1 通用

| 用途 | 颜色 | Hex | 线宽 | 说明 |
|---|---|---|---|---|
| 标签文字 | 白 | `#FFFFFF` | — | 黑底半透明 |
| 标签底 | 黑 | `#000000` | — | 不透明度 65% |
| 通过/valid | 绿 | `#2E7D32` | 2 px | validate/roundtrip OK |
| 警告/warn | 琥珀 | `#F9A825` | 2 px | 需人工看 |
| 错误/error | 红 | `#C62828` | 3 px | 测试失败/不一致 |
| 弃权/abstain | 红 | `#FF3B30` | 2 px 虚线 | 必须带原因文字 |
| 低置信 | 黄 | `#FFD400` | 2 px 虚线 | confidence < 阈值 |
| 参考线/辅助 | 灰 | `#9E9E9E` | 1 px | 弦线/边界辅助 |

### 1.2 recognition

> recognition 不要求 AI 输出坐标；M1 起 recognition 只输出 profile JSON、不生成审核图片。下表的颜色保留作 profile/图例语义参考，
> 真正的区域框由 skeleton 画。

| 对象 | 颜色 | Hex | 线型 |
|---|---|---|---|
| staff 标签 | 青 | `#00A6D6` | 文本/图例 |
| TAB 标签 | 橙 | `#F28C28` | 文本/图例 |
| staff+TAB 标签 | 紫 | `#7B61FF` | 文本/图例 |
| 简谱标签 | 淡紫 | `#B388FF` | 文本/图例 |
| 文本行标签 | 灰 | `#9E9E9E` | 文本/图例 |
| Unknown 标签 | 红 | `#D32F2F` | 文本/图例 |
| 低置信 | 黄 | `#FFD400` | 虚线外框（可选） |

### 1.3 purify

| 对象 | 颜色 | Hex | 画法 |
|---|---|---|---|
| 内容框 `content` | 亮绿 | `#00FF66` | 实线 2 px |
| UI/滚动条掩码 | 品红 | `#FF00FF` | 填充 30% + 实线 1 px |
| 丢弃帧 | 红 | `#FF3B30` | 整帧边框 3 px + “dropped” |
| 拼接接缝 | 黄 | `#FFD400` | 虚线 2 px |
| 重叠带 | 青 | `#00E5FF` | 填充 15%，只画边界 |
| 帧序号 | 白 | `#FFFFFF` | 左上角黑底标签 |

### 1.4 skeleton

| 对象 | 颜色 | Hex | 画法 |
|---|---|---|---|
| 五线谱带 | 青 | `#00A6D6` | 实线 2 px |
| TAB 带 | 橙 | `#F28C28` | 实线 2 px |
| 小节框 | 红/蓝交替 | `#FF4D4F` / `#40A9FF` | 实线 2 px；相邻小节交替 |
| 印刷小节号 | 黄 | `#FFD400` | 文本标签，放在小节框上方 |
| 裁片 `crop` | 亮绿 | `#00FF66` | 实线 2 px |
| 谱号/拍号排除区 | 灰 | `#808080` | 斜线 hatch + 边界 1 px |
| 系统首尾装饰剔除 | 灰 | `#9E9E9E` | 虚线 1 px，标 `decor` |
| 拼接重建行 | 品红 | `#FF00FF` | 外框 2 px + 顶部 `stitched` |

### 1.5 measure

| 对象 | 颜色 | Hex | 画法 |
|---|---|---|---|
| 符头 | 红 | `#FF0000` | 外接框 2 px（或圆/椭圆） |
| 符干 | 蓝 | `#1E88E5` | 线 1 px |
| 横梁 | 紫 | `#8E24AA` | 线 2 px |
| 符尾 | 品红 | `#D81B60` | 线 2 px |
| 附点 | 黄 | `#FDD835` | 小圆 2 px |
| 休止 | 绿 | `#43A047` | 外接框 2 px |
| TAB 数字块 | 橙 | `#F28C28` | 外接框 2 px |
| 数字块 label | 橙 | `#F28C28` | `<弦字母>:<品>`，4/3/2/1 弦 = G/D/A/E（如 `G:4`、`D:11`）；tie 加前缀 `tie ` |
| 闷音 X | 紫 | `#8E24AA` | 外接框 2 px + `X` 标签（kind=`tab_mute`，mute=true、fret=0） |
| 弦线 | 灰 | `#9E9E9E` | 线 1 px |
| 连音线 | 青 | `#00ACC1` | 线 2 px |
| 弃权 | 红 | `#FF3B30` | 大 X + 原因标签 |
| 低置信 | 黄 | `#FFD400` | 虚线外框 |

### 1.6 writers

| 对象 | 颜色 | Hex | 说明 |
|---|---|---|---|
| validate/roundtrip 通过 | 绿 | `#2E7D32` | JSON 表格行 |
| 警告 | 琥珀 | `#F9A825` | 未映射技巧/缺字段 |
| 错误 | 红 | `#C62828` | 不一致项 |
| note 映射 | 蓝 | `#1E88E5` | IR note ↔ GP5 note 表格 |

## 2. 字体、字号与线宽

- 字体：review 图统一用 OpenCV Hershey 矢量字体（`FONT_HERSHEY_SIMPLEX`，字号 0.45、线宽 1）；
  不用像素点阵字体，避免缺字被画成 `?`；同一输入两跑逐字节一致。
- 字号：`font_px = clamp(12, round(0.012 * min(w, h)), 28)`；标签内边距 3 px。
- 线宽：`line_px = clamp(1, round(min(w, h) / 1000 + 1), 3)`；轮廓/错误可 +1 px。
- 标签：白字黑底（65% 不透明），单行；超长截断为 `前缀…`，完整内容进 `annotations.json`。
- 标签位置：框左上角外侧；与其它标签/音乐内容重叠时，向上/向右偏移；仍冲突则只画编号，图例给全名。
- 每图左上角固定 `legend`（最多 6 项），底部固定 `page=001 layer=skeleton scale=1.0`。

## 3. 绘制顺序与不遮挡规则

1. 原图（RGB）
2. 半透明填充（mask/overlap）
3. 区域框（band/system/measure/crop）
4. 细线（stem/beam/string）
5. 点/小框（head/dot/digit）
6. 标签
7. 图例/页脚

- 不允许填充覆盖音符/数字；标签不得压住相邻小节边界。
- 同一位置多个标注：按 `layer → confidence` 排序，高置信在上；被遮挡项在 `annotations.json` 保留。
- 弃权/低置信必须同时有虚线或 X，不能只用颜色。

## 4. 坐标与缩放

- `bbox = [x0, y0, x1, y1)`，整数，原图整页像素；右下边界不包含。
- `x0<x1`、`y0<y1`；越界裁剪到图内；空框不画。
- 若审核图被缩小显示（仅存储限制时）：`scale = output_px / original_px`；`bbox` 仍存原图坐标，`annotations.json.scale` 记录比例。
- 旋转/去斜的页：以 `PurifiedPage.image` 为基准；原始坐标变换写 `source.transform`（如有）。

## 5. `annotations.json`

```json
{
  "schema_version": 1,
  "layer": "measure",
  "image": "m0001.png",
  "page": 1,
  "system": 1,
  "measure": 1,
  "scale": 1.0,
  "items": [
    {"id": "h1", "kind": "head", "bbox": [120, 340, 138, 358],
     "color": "#FF0000", "label": "head filled", "confidence": 0.97},
    {"id": "d1", "kind": "tab_digit", "bbox": [420, 512, 446, 540],
     "color": "#F28C28", "label": "s=2 f=5", "confidence": 0.93},
    {"id": "a1", "kind": "abstain", "bbox": [600, 500, 640, 545],
     "color": "#FF3B30", "label": "beam_group_conflict"}
  ]
}
```

字段：

| 字段 | 必填 | 说明 |
|---|---|---|
| `schema_version` | 是 | 当前 `1` |
| `layer` | 是 | recognition/purify/skeleton/measure/writers |
| `image` | 是 | 相对当前 song 目录的 PNG 文件名 |
| `page/system/measure` | 否 | 定位；整页图为空 |
| `scale` | 是 | 输出图/原图比例 |
| `items[].kind` | 是 | 下表枚举 |
| `items[].bbox` | 是 | 原图坐标 `[x0,y0,x1,y1)` |
| `items[].color` | 是 | 与 spec 一致 |
| `items[].label` | 是 | 人读文字；不得为空 |
| `items[].confidence` | 否 | 0–1 |
| `items[].reason` | 弃权时 | 原因码 |

`kind` 枚举：`row_label`、`content`、`mask`、`seam`、`dropped_frame`、`system`、`measure`、
`printed_number`、`crop`、`excluded_header`、`head`、`stem`、`beam`、`flag`、`dot`、`rest`、
`tab_digit`、`tie`、`abstain`、`note_mapping`。

## 6. 图例

- 每图左上角画 6 项以内的 legend，格式：`色块 + 文本`。
- legend 不覆盖乐谱；放不下时移到图外白边（不改原图内容）。
- `legend.png` 可选；CI 报告可直接引用 `annotations.json` 的颜色表。

## 7. 各层审核检查表

| 层 | 必须能回答 |
|---|---|
| recognition | 类别/乐器/行顺序对不对？哪行低置信？ |
| purify | 内容框是否切到谱号？UI 是否漏遮？拼页是否重/漏？接缝是否切音符？ |
| skeleton | 小节数/编号链对不对？裁片是否含谱号/拍号？ |
| measure | 弦号/品数/时值对不对？符头/数字漏没漏？弃权原因合理吗？ |
| writers | tie/技巧/弦号映射是否一致？roundtrip 哪条不同？ |

## 8. PNG 输出

- 格式：PNG，RGB 8-bit，无 alpha；压缩级别 6。
- 不写 `tEXt` 时间戳/软件版本；如需版本写 `annotations.json`。
- 单图上限 5 MB；超过则按 §4 缩小，但保留原图坐标与 `scale`。
- 审核图写到 `assessment/review/`，不写入 `assessment/P|V|S` 原始单元目录。
- `assessment/review/` 已在 `.gitignore`；可随时删除，不影响评分。
- `single/` 只用于 `run --review` 单曲测试；`assessment` 用 class 目录，两者不混用。
- 小节 contact（measure 层写）：`measures_contact_N.png`。逐格用**原始裁片**（无损、不缩放），
  单元格宽度=裁片实际宽度，按实际长度逐行排版（行宽上限约 2000 px、页高上限约 2400 px），
  一张放不下就续写 `measures_contact_2.png`、`_3`…；每格标题为 `M<index>`，多小节休止加 `xN`，
  header 被裁的加 `hdr`；边框颜色：蓝=`#40A9FF` 普通格、橙=`#F28C28` header 被裁、黄=`#FFD400` 多小节休止。
