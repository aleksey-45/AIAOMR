# 人工审核标注规范（manual review spec）

> **2026-12-29 图片规范拆分**：review 图片的标签语法、颜色/线型、字体与标签底、图例策略、
> JSON v1 字段以 [review_image_spec.md](review_image_spec.md) 为准。本文件保留 CLI 产物分级、
> review 发布/窗口合并、V 行重排公式与各层检查表；§1–§3/§5–§6 中与图片语法冲突的旧示例
> （`r8 @L2`、仅 `M<n>`、`label` 必填、图内 legend/footer、`m0001.png` 等）以新文件为准。
>
> 状态：Draft v0.4（2026-11-18）。输出计划见
> [architecture/manual_review.md](../archive/architecture/manual_review.md)；本文规定颜色、线型、字号与画法。
> v0.4：休止青色本体/钩、assessment 消融双版本；附点不在本期；配合
> [休止识别计划](../archive/plan/20261118rest_plan.md)。
> 目标：不同层、不同人画出的 review 图一致、可 diff、可机器读取。
> Review 只给人看，不参与评分/golden；根目录为
> `assessment/review/<class>/<song>/`（`assess --review`）或
> `.../single/<song>/`（`run --review` 单曲测试）；unit 根只放图和 md，
> 所有 JSON 放 `json/` 子目录，不建 stage 子目录，已加入 `.gitignore`。
> recognition 只输出 `json/page_XXX.profile.json`（无图），purify 不输出 mask.png。

## 0. 总则

- 在原图**整页坐标**上标注；不移动、不裁切、不重采样内容。
- 标注只叠加在副本上；原图/裁片不修改。
- 一页一图；不要把多页拼成超长图。需要并排对比时另出 `compare_*.png`。
- 每首曲子一个 `json/annotations.<stage>.review.json`，记录该阶段所有标注项；
  图是 JSON 的可视化，不是唯一真相。窗口化逐窗写出：首窗覆盖发布，后续窗把本窗口 items
  追加到尾部（保留既有 header 与 items 顺序），整曲结果与整批一次写出逐字节一致（§0.1）。
- 颜色是辅助，**文字标签是主证据**；不允许只靠颜色区分。
- 同一输入重复运行，PNG 必须逐字节一致（固定字体、固定压缩、无时间戳）。
- recognition 没有坐标可画，不生成图片，只输出 `json/page_XXX.profile.json`。

## 0.1 CLI 产物分级（dump / review）

为 assessment 快路径引入两个显式开关；**默认 full 与旧行为逐字节一致**（review 图、JSON、
裁片 PNG 均不变）：

| 开关 | 取值 | 语义 |
|---|---|---|
| `--dump-level` | `json` | 只写 JSON（recognition/purify/skeleton/staff/measure/rests/audit 等）；不渲染、不写任何 PNG（含 purify 的 `page_XXX.purified.png` 与 skeleton 裁片） |
| | `eval` | JSON + `measure_*.crop.png`（assessment 最小裁片集）；不写 `measure_*.staff.png`/`tab.png` 与整页图 |
| | `core` | JSON + skeleton 裁片 PNG（含 staff/tab 子图） |
| | `crops` | JSON + 裁片 PNG；跳过 recognition/purify 整页大图（full 才写；purify 也不渲染） |
| | `full` | 与旧行为一致（默认） |
| `--review-level` | `minimal` | 只写最终环节的 **1 页** review PNG + 对应 `json/annotations.<stage>.review.json`（首窗，后续窗跳过；仅冒烟/快速调试用）；不做 V 行重排 |
| | `full` | 与旧行为一致（默认）；V 类按行重排（§1.5.2），页数随行数变化；P/V/S/auto 按 K 页窗口逐窗写，V 重排由 `RowRelayoutReviewWriter` 增量完成（字节与整批重排一致） |
| `--no-review` | flag | 即使传了 `--review` 也不写任何 review 产物（deterministic 第二跑用） |
| `--review-root` | `<dir>` | review 根；默认 `assessment/review`。只允许 `assessment/review` 自身/子目录，或 `build/tmp` 的严格子目录（不含 `build/tmp` 本身）；空串/含 `..`/仓库根/语料目录/任意系统目录 → 参数错误 3，不删除任何内容 |
| `--review-group` | `single\|P\|V\|S` | review 分组白名单（区分大小写）；非法值 → 参数错误 3 |

- 分级只影响**产物写出**，不改变检测/识别结果；`run.started` 事件带
  `dump_level`/`review_level`/`review` 字段，未知取值在 CLI 参数校验时报错退出。
- assessment 快路径映射（python 侧）：measure/skeleton 首跑用
  `--dump-level eval --review-level full`（旧 exe 无 eval 时回退 core）；deterministic 第二跑用
  `--dump-level json --no-review`（只比较 measure.json hash）。
- `--dump-level json` 下 purify dump 只写 `annotations.json`（JSON 保留），不调用渲染、不写
  `page_XXX.purified.png`（A9 已修）；`crops` 同样跳过 purify 整页图。`--review` 路径的审核图
  由 review 发布点单独写出，与 dump 分级无关。
- 发布点（A9）：review PNG 与 annotations 统一由 `common::write_review` 写出
  （`ReviewWriteOptions{images,annotations,append_annotations}` 控制写哪一种/是否追加；
  `write_review` 返回本次 `ReviewRenderStats`）。T3 后 skeleton→measure 按系统窗口消费
  （`--window-systems`，默认 8、合法 1–16，按整页系统组原子收窗）；review 仍按页闭合逐页/逐批写：首页覆盖发布
  `json/annotations.<stage>.review.json`（旧行为），后续窗 `append_annotations=true` 把本窗口
  items 追加到尾部并保留既有 header/键序；合并结果与整批一次写出逐字节一致；
  `--review-level minimal` 仍只写 1 页（首窗，后续窗跳过）。V `full` review 的行重排由
  `RowRelayoutReviewWriter` 逐窗增量完成（`append_window`/`finish`），公式、页高上限与整批
  重排相同，输出字节一致。
- `<dump>/purify/annotations.json` 是 purify dump 的附属证据（与 `page_XXX.purified.png` 同源；
  `--dump-level json` 下只有 JSON、无同源 PNG）：`--dump-level full` 时由
  `purify::dump_window` 逐窗写页 PNG/stitch PNG 并追加 annotations（`append_annotations`、
  保留 header），收尾的整批 metadata `purify::dump(set,{dir,false,true})` 覆盖重建
  `annotations.json` 并写 `systems.json`/`stitch_assembly.json`（`json`/`crops` 等非 `full` 级别
  不走窗口页 PNG，收尾同样重建 annotations）。不进入 review 目录；review 目录只认
  `json/annotations.<stage>.review.json`。`index.json` 的 per-unit
  `stages` 由 C++ 增量写，顶层 `units` 由 assessment 增量合并：保留本次未跑的旧单元，更新/追加
  本次 `report.units`；`summary/gate_summary/exit_code` 按合并后的全部单元重算（`report.json/md`
  仍为本次 run）；per-unit key 为 `(class, instrument, id)` 并写入 `instrument`（`report.units`
  的每个 unit 都带 instrument）。
- review 清理（P0-1）：`--review` 时目标固定为 `<review-root>/<group>/<song>`；先校验 group 白名单、
  root 受控、song 为安全单段且目标是受控根严格子路径，任何一步失败按参数错误（退出码 3）且不删除
  任何内容；清理失败只 warning，不阻断主流程。song 的「安全单段」还要求**落盘后仍等于自身**：
  拒绝尾随点/空格（Windows 解析时会剥离，`...` 会落到 group 目录本身）、Windows 设备名
  （CON/PRN/AUX/NUL/COM1–9/LPT1–9，含带扩展名形式）与 `* ? < > | "`；解析后的目标必须仍是
  `<root>/<group>/<song>`。review 写/复制/index 失败（A9）不阻断主产物，但会
  进事件与退出码（见 §0.3）。Python 侧 `review_root_for`/`_clean` 同约束
  （只删已知生成入口或 `<root>/<class>/<unit>` 形式的单元目录）。

## 0.2 渲染性能与计时

- 只有显式 `--review` 路径且实际发生 review 渲染（`total_ms > 0`）才发 `review.render` 事件：
  `{pages, total_ms}`（累计 `render_review_page` 墙钟）；`run.finished` 同时带
  `review_render_ms`/`review_render_pages`（与事件同源）。`--no-review --dump` 不发
  `review.render`，dump 内部为写证据图触发的渲染不计入。它只覆盖画布绘制，不含 PNG 编码/落盘
  （后者的压缩级别由 §0.1 的 review-level 快路径决定）。
- 计时口径（A8）：`write_review` 返回本次调用的 `ReviewRenderStats{total_ms,pages}`，common
  不持有进程级全局计数；CLI 只累计 review 路径（`write_page_review`/单小节图）返回的统计，
  不再从全局计数里扣 dump 渲染，也不再前向声明 `common::detail::review_render_*`。
- 填充多边形/椭圆按 **外接 ROI（含 AA 边 2px pad）clone + ROI 内 addWeighted** 混合，
  不再每 item 克隆整页；也不再构造缩放副本（review 图按页面原生像素输出，见 §4）；颜色走查表。
  与旧版整页混合相比，新版在 measure/staff 页可能出现 **±1 LSB** 的浮点舍入差异
  （da_shi/staff_gallery 实测 16 个受影响页共 284 px，最大差 1）；同一输入重复运行仍逐字节一致
  （staff_gallery 两跑 25 个 review 文件全同）。PNG 压缩 full 模式仍为 6，避免改变人工审核输出。
- 标注 JSON 的 `box` 直接构造数组（不再 parse 字符串），输出与旧版逐字节一致。

## 0.3 CLI 退出码、事件与 lossy 口径

> 事件信封（`schema_version`）、完整事件/字段表、兼容策略与退出码以
> [event_schema_spec.md](event_schema_spec.md) 为唯一规范来源；本节只保留 review 相关摘要。

| 退出码 | 含义 |
|---|---|
| `0` | 成功；`--help`/`--version` 也为 0 |
| `1` | 输入/处理失败（读图/识别/净化/骨架/measure 运行期错误） |
| `2` | 写出/工具失败（`E_WRITE`/`E_TOOL`，含 `--strict` 因 lossy 拒绝写出，以及 `--review` 下 `review_errors` 非空） |
| `3` | 参数错误：非法枚举（`--until`/`--class`/`--rows`/`--write-tracks`/`--dump-level`/`--review-level`/`--review-group`/`--provider`）、非法 `--rows` 语法/kept instrument、缺必填项、未知选项（CLI11 106/109 等）、非法 `--review-root`、无子命令；语义参数错误在 JSON 模式发 `run.failed` 且 `code=E_BAD_ARGUMENTS`，CLI11 解析失败与无子命令不发事件（见 event_schema_spec §5） |

- 事件：每个事件信封为 `{"event","schema_version":1,"data"}`（A10；旧事件流无 `schema_version` 按 1 处理）。
  `run.started` → 各层 `*.done`（`recognition.done`、`purify.done`、`skeleton.started/done`、
  `staff.done`、`measure.started/done`、`write.started/done`）→ `run.finished`；失败发 `run.failed`。
  review 写/移动/复制/index 失败（A9）不中止主流程，但逐条发
  `review.write_failed`（`{stage, operation, message}`；`operation`∈`write|copy|index`，
  `write` 含 PNG/annotations 写出与移动，`copy` 为最终 `.gp` 复制，`index` 为 index 写入）并在
  `run.finished.review_errors` 列出 `[{stage,operation,message}]`（数组，空数组也输出）；
  显式 `--review` 且 `review_errors` 非空时退出码为 `2`（写/工具失败），无错为 `0`。
  review 发布失败不再只写 stderr 后返回 0。
- `write.done` 与 `run.finished` 的 `lossy_reasons` 同为 `[{code,message}]` 数组（空数组也输出），
  与 `lossy` 布尔同源；`review.render` / `run.finished.review_render_ms` 仅在 `--review` 且实际发生
  渲染时输出（见 §0.2）。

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
| 低置信 | 黄 | `#FFD400` | 2 px 虚线 | confidence < `kReviewLowConfidenceThreshold`（0.60；仅视觉，不参与判定） |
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
| UI/滚动条掩码 | 品红 | `#FF00FF` | 填充 30% + 实线 1 px |
| 丢弃帧 | 红 | `#FF3B30` | 整帧边框 3 px + “dropped” |
| 拼接接缝 | 黄 | `#FFD400` | 虚线 2 px |
| 重叠带 | 青 | `#00E5FF` | 填充 15%，只画边界 |
| 帧序号 | 白 | `#FFFFFF` | 左上角黑底标签 |
| 系统 `band` | 蓝 | `#1E88E5` | 实线 1 px（只描边）+ 标签 `system N` |
| 系统 `core` | 橙 | `#F28C28` | 实线 1 px（只描边）+ 标签 `core N` |
| 系统行线 `rows[].lines` | 灰 | `#9E9E9E` | 1 px 横线（不填充、无标签） |

> 系统行标注只在 `systems[]` 非空且 dump 带 JSON 时叠加：顺序在 `seam`
> 之前（先 band 描边，再 core 描边，最后逐行画 `rows[].lines` 的灰横线，不填充、不盖谱面）。
> `mark_rows` 不单独画，band 已覆盖号行区域。行线用中灰而非半透明：review 渲染器对细线
> 不支持 alpha，1 px 灰线是等效的低存在感画法。
> review 图的 `purify` 阶段同样叠加这组 band/core/rows（`system`/`crop`/`staff_box`，1 px，同上色与标签）；
> UI mask 仍只在 dump 的 purify 证据里，不在 review 图。

### 1.4 skeleton

> 当前 skeleton review 画小节框、签名字形、courtesy 拍号、seam，并补 system band（`system`，1 px）、
> rows 行线（`staff_box` 灰横线）与 crop 框（`crop`，1 px 绿；与 measure 同框、先画，measure 后画覆盖同位置 1 px 边界）；
> 五线谱带/TAB 带/decor/stitched 仍属于 dump 证据。小节标签是 `M<cell>`，可带 `p<printed>`/`x<N>`（见 review_image_spec §6.2）。

| 对象 | 颜色 | Hex | 画法 |
|---|---|---|---|
| 五线谱带 | 青 | `#00A6D6` | 实线 2 px |
| TAB 带 | 橙 | `#F28C28` | 实线 2 px |
| 小节框 | 红/蓝交替 | `#FF4D4F` / `#40A9FF` | 实线 1 px；奇 cell 红、偶 cell 蓝 |
| 印刷小节号 | 黄 | `#FFD400` | 文本标签，放在小节框上方 |
| 裁片 `crop` | 亮绿 | `#00FF66` | 实线 2 px |
| 签名字形（谱号/调号） | 青 | `#00E5FF` | 实线 1 px + `B/T`、`n#/nb` 标签（header 与系统内变更同色） |
| 签名字形（拍号） | 浅蓝 | `#00B0FF` | 实线 1 px + `beats/beat_type` 标签 |
| 行末 courtesy 拍号 | 浅蓝 | `#00B0FF` | 实线 2 px + `beats/beat_type` 标签（来自 `time_sig_events`） |
| 系统首尾装饰剔除 | 灰 | `#9E9E9E` | 虚线 1 px，标 `decor` |
| 拼接重建行 | 品红 | `#FF00FF` | 外框 2 px + 顶部 `stitched` |

> 签名字形在 annotations 里的 kind 为 `signature_clef`/`signature_key`/`signature_time`（1 px 框 +
> 标签，已进渲染分派）；行末 courtesy 拍号 kind 为 `time_signature`（2 px 框 + 标签）。
> review 图实际用 `system`/`crop`/`staff_box` 叠加 system band/crop/rows 行线（均 1 px，见 review_image_spec §5）；
> 上表 2 px 为 dump 证据表口径。

### 1.5 measure

| 对象 | 颜色 | Hex | 画法 |
|---|---|---|---|
| 符头 | 品红 | `#FF00FF` | 旋转椭圆 70% 填充 + 1 px 轮廓（staff 子阶段） |
| 符干 | 品红 | `#FF00FF` | 外接框 1 px |
| 横梁 | 亮紫 | `#C77DFF` | 四边形 70% 填充 + 1 px 轮廓 |
| 符尾 | 亮粉 | `#F48FB1` | 中心线粗带 70% 填充 |
| 连音弧 tie | 黄 | `#FFD400` | 沿 `staff.json` connectors 的 points 画 2 px 折线（kind=`staff_tie`）；无折线退化外接框 2 px；无标签 |
| 连奏弧 slur | 黄 | `#FFD400` | 沿 `staff.json` connectors 的 points 画 2 px 折线（kind=`staff_slur`）；无折线退化外接框 2 px；无标签 |
| 滑音斜线（staff） | 黄 | `#FFD400` | 沿 `staff.json` cells[].slides 的 points 画 2 px 折线（kind=`staff_slide`）；无折线退化外接框 2 px；无标签 |
| 附点 | 绿 | `#00FF00` | 只把点本身的墨迹 100% 染绿（无框/无标签；双附点各一） |
| 临时记号 ♯/♭/♮ | 绿 | `#00FF00` | 只把字形墨迹 100% 染绿（无框/无标签；谱线像素不染） |
| 休止附点 | 绿 | `#00FF00` | 只把点墨迹 100% 染绿（dotted rest） |
| 休止本体 | 青 | `#00FFFF` | 字形墨迹 100% 染青 + 外接框 2 px；全/二/四整块同色 |
| 休止钩 | 略深青 | `#00C4D6` | 十六/三十二分的额外钩框内墨迹；与本体同色系小差异 |
| TAB 数字块 | 橙 | `#F28C28` | 外接框 2 px |
| 数字块 label | 橙 | `#F28C28` | `<弦字母>:<品>`，4/3/2/1 弦 = G/D/A/E（如 `G:4`、`D:11`）；tie 加前缀 `tie ` |
| 闷音 X | 紫 | `#8E24AA` | 外接框 2 px + `X` 标签（kind=`tab_mute`，mute=true、fret=0） |
| 滑音斜线 | 黄 | `#FFD400` | 沿检测墨迹折线画 2 px（kind=`slide`，来自 evidence kind=`tab_slide` 的 points）；无折线退化为外接框 2 px；label 形如 `slide intoFromBelow G:2`（`slide <SlideType> <弦字母>:<品>`） |
| 弦线 | 灰 | `#9E9E9E` | 线 1 px |
| 连音线 | 黄 | `#FFD400` | 线 2 px |
| 弃权 | 红 | `#FF3B30` | 大 X + 原因标签 |
| 低置信 | 黄 | `#FFD400` | 虚线外框（confidence < 0.60，仅视觉） |

> 连音线/滑音用黄 `#FFD400`（与 review_image_spec §5 一致；`#00ACC1` 已废弃）。休止本体 `#00FFFF`，钩 `#00C4D6`；
> 先染本体，再在钩带行范围染钩。休止 label 只写时值 `r1/r2/r4/r8/r16/r32/r64`（如 `r2`、`r8`），
> 附点每个加一个 `.`（如 `r4.`）；不再写 `@L`/`full`（线位与整小节由底图/框表示）。认不准的候选画红框 + X + 原因。
> staff 子阶段（`page_XXX.staff.review.png`）画符头 70% 椭圆填充、符干 1 px 细线、
> 横梁 70% 填充 + 1 px 轮廓、符尾 70% 粗带、tie/slur/滑音 2 px 黄色折线、临时记号/附点/休止附点绿色墨迹染色；
> 这些符号也增量叠进 `page_XXX.measure.review.png`。

### 1.5.1 休止消融双版本

- **2026-12-29 现状**：模板匹配未实现（`REST_ABLATION="unavailable (template matcher is no-op)"`），
  当前不产出 `structure_only`/`with_templates` 两版；下节为历史设计。
- assessment 同时出 `structure_only`（默认基线）与 `with_templates`（可选）两版。
- 每版独立目录/文件：`ablation/<variant>/json/rests.json`、`ablation/<variant>/page_XXX.measure.review.png`、
  `ablation/<variant>/json/annotations.measure.review.json`；不把两版叠图。
- 两版都画 rest bbox；bbox 颜色/线宽同 §1.5。
- annotations 的 rest 项带 `variant`，可选 `hook_bboxes`（像素框数组；无钩为空）。
- 报告 `rest_ablation` 对比两版指标与 bbox 差异。

### 1.5.2 V 行模式：review 页按行拆分重新分页

V 视频截图由 purify 把行隐式拼成含多行的净化页（本质是长条/卷轴）；skeleton 按每行印刷小节号
给出 `meta.systems` 顺序。review 不能直接输出 purified 长条，必须按行拆开重新分页，
否则整首曲子会变成一张超长图片。

- 触发：**V 类一律重排**（P/S 不做，保持"一 purified 页一张图"）。行序本来就对也要重排，
  因为 V 的 purified 页是行拼接出来的长条。
- 组页：按 skeleton systems 顺序，从每条 system 的来源 purified 页裁行图（行矩形 = system band
  ∪ 本行 measure 框 ∪ 本行签名字形/拍号事件框，含印刷号行与裁片纵向余量），纵向拼成新的
  `page_XXX.<stage>.review.png`；**页高上限 = 本页行宽 × `kReviewPageHeightRatio`（1.5）**。
  这是上限不是目标高度：逐行累加，下一行会超过上限才换页；行永不拆开，单行超高时自成一页。
  `page_001` 是排序后最前的小节行。
- 坐标：item 在创建时就记录所属 skeleton system，重排时**按归属确定性映射**到目标行
  （1:1，不增删 item），再按 `dx=-rect.x`、`dy=dest_y0-rect.y` 平移 bbox 与 polyline/points/quad；
  不使用"竖向重叠最大"之类的坐标启发式。`seam` 按 `seam_y` 归到覆盖它的源页行（行矩形 = band ∪ 本行
  measure/签名字形/拍号框；行外取纵向最近行，等距取先出现者），再夹到行矩形（x/y 都夹）并平移；
  源页无 system 时保持页级，由批处理回退或增量 writer 报错（预检已避开）。
- item bbox 必须由平移后的几何计算（beam 的 quad、flag 的墨迹/中心线、tie/slur/滑音的折线）：
  不能把未平移的裁片坐标和页面坐标混进 min/max，否则 bbox 会跨整页并导致归行/标签错位。
- 阶段：skeleton/staff/measure 三个阶段的 review 都按上述重排、页编号一致；`--until purify`
  时还没有 skeleton，仍按来源 purified 页输出（拼接诊断视图，不做行重排）；只写 `--until`
  停下的最后环节的图（§0.1），不为更早阶段另写一份。
- 页数/页高随行数变化（不再等于 purified 页数）；annotations JSON 里的 `image`/`bbox` 都是
  重排后页面的坐标。
- 几何回归：`src/cli/tests/review_relayout_geometry.py` 用 dump 的 skeleton/staff/measure 数据
  独立推导期望位置，逐 item 断言与 annotations 一致：measure 框、签名字形、beam bbox、每页
  measure index 递增，并按每个 skeleton system 核对 staff/TAB item 数量是否落在该 system 的
  目标行（覆盖全部 systems；P/S 走"直接页"分支）。详见脚本 docstring。
- 多小节休止显示格（`multi_rest_count > 1`）下游按契约不读 staff/TAB（CLI
  `pipeline_measure_stages.cpp` / `staff_stage.cpp` 跳过），因此 review 里这类格只有 measure 框、
  没有椭圆/符干/beam/TAB 数字；这是数据驱动而非重排丢 item，几何脚本对此只打 INFO。
  若这类格底图实际是普通音符（skeleton 多小节休止误判），属检测层问题（printed 号链 /
  `has_multirest_bar`），review 不能凭空补叠加。
- 窗口化（2026-12-27 页窗口轮）：V `--review-level full` 的行重排由 `RowRelayoutReviewWriter`
  按 K 页窗口增量完成（`append_window` 追加各窗口 systems 的 rows/items 并增量写目的页 PNG，
  `finish` 写最后一页并发布/合并 annotations）；行矩形、页高上限与 items 顺序沿用上述公式，
  输出与整批重排逐字节一致。调用方预检每页有图且有 systems，任一不满足时该曲回退单窗口旧整批
  重排口径（`write_review_window(allow_row_relayout=true)`）。

### 1.6 writers

| 对象 | 颜色 | Hex | 说明 |
|---|---|---|---|
| validate/roundtrip 通过 | 绿 | `#2E7D32` | JSON 表格行 |
| 警告 | 琥珀 | `#F9A825` | 未映射技巧/缺字段 |
| 错误 | 红 | `#C62828` | 不一致项 |
| note 映射 | 蓝 | `#1E88E5` | IR note ↔ 写出 note 表格 |

## 2. 字体、字号与线宽

- 字体：review 图统一用 OpenCV Hershey 矢量字体（`FONT_HERSHEY_SIMPLEX`，线宽 1）；
  不用像素点阵字体，避免缺字被画成 `?`；同一输入两跑逐字节一致。
- 字号：`scale = clamp(short_side * 0.00025, 0.55, 0.70) * 0.9`；短页（如 2438×620）约 14 px，长页约 17 px。
- 线宽：`line_px = clamp(1, round(min(w, h) / 1000 + 1), 3)`；轮廓/错误可 +1 px。
- 标签：白字、65% 黑底、底边 2 px 对象色、内边距 3 px/2 px；单行；超长截断为“最长可放前缀 + `...`”，完整内容进 annotations JSON。
- 标签位置：bbox 上方、左对齐；与已占用标签冲突时尝试下方/右侧/左侧/偏移；贴边夹紧；全部冲突取重叠面积最小者。
- 当前 review 图不画图内 legend/footer（见 §6）；页/阶段信息由文件名与 JSON 提供。

## 3. 绘制顺序与不遮挡规则

1. 原图（RGB）
2. 半透明填充（mask/overlap）
3. 区域框（band/system/measure/crop）
4. 细线（stem/beam/string）
5. 休止本体染色 → 钩带染色（只染 rest 字形像素，不覆盖谱线/相邻符号）
6. 点/小框（head/dot/digit）
7. 低置信虚线框（每个 item 几何后立即叠加；仅带 `confidence` 且 < 0.60）
8. 标签（全部几何之后统一绘制）
9. 图例/页脚（当前 review 不画）

- 半透明染色不得超过 70%；标签用黑底保证压在乐谱上也可读，并做占用矩形避让/超长截断。
- 当前没有逐 item 的 `layer`/`confidence` 排序；同一位置按 items 顺序占位，全部候选冲突时取重叠面积最小者。
- 弃权/失败用红框 + X + 原因标签；低置信用黄色 2 px 虚线框（阈值仅视觉，不参与判定/裁剪/排序）。

## 4. 坐标与缩放

- `bbox = [x0, y0, x1, y1)`，整数，页面原生像素；右下边界不包含。
- `x0<x1`、`y0<y1`；PNG 绘制与 JSON `bbox` 都裁剪到画布，空框不画；可选几何字段（`quad`/`polyline`/`points`/`ellipse_axes`/`angle_deg`）保留 item 原始坐标（V 重排后已平移），重绘时按画布裁剪。
- **不做二次缩放**：T4 后 `page_max_side_px` 不再缩放识别页；review 与 dump 按
  `purify::compose_pages` 投影页（或零系统页的 page fallback）原生像素出图，`json/annotations.<stage>.review.json`
  的 `scale` 恒为 `1.0`；不按长边、也不按宽高比再缩一次。
- 旋转/去斜的页：以 compose_pages 投影后的虚拟页图为基准；原始坐标变换写 `source.transform`（如有）。

## 5. `json/annotations.<stage>.review.json`

> 2026-12-29 起以 [review_image_spec.md](review_image_spec.md) §8 为准。v1 实际 header 是
> `{schema_version, layer, stage_dir, items}`；每个 item 带 `image`/`scale`，没有顶层
> `image/page/system/measure/scale`，没有 `id`、逐 item `layer`、`variant`、`hook_bboxes`。
> `label` 允许空串；`reason` 对 abstain/failure 写入原因码；`bbox` 已裁剪到画布；
> `confidence`（4 位小数）在 head/accidental/dot/rest/TAB 数字/tie/闷音/签名字形/拍号事件及由 stem 派生的 beam/flag 上写出，
> `< 0.60` 画黄色虚线框；有几何的 item 写出可选 `quad/polyline/points/ellipse_axes/angle_deg`。`kind` 枚举见 review_image_spec §5 与
> `src/common/review/items.cpp` 的 `kKnownKinds`；未登记 kind 仍使写出返回 `E_TOOL`。
> 旧示例中的 `r8 @L2+0.5`、`m0001.png`、`s=2 f=5` 已废弃。

## 6. 图例与页脚

- 当前 review 图**不画图内 legend，也不画 footer**（`draw_legend=false`、`footer.clear()`）；
  颜色/标签表以 [review_image_spec.md](review_image_spec.md) 为准，实例清单以 annotations JSON 为准。
- 文件名 `page_XXX.<stage>.review.png` 与 JSON 的 `layer`/`stage_dir` 提供页/阶段元数据。
- 不预留图内白边放图例，避免图例压住乐谱或改变坐标。

## 7. 各层审核检查表

| 层 | 必须能回答 |
|---|---|
| recognition | 类别/乐器/行顺序对不对？哪行低置信？ |
| purify | 内容框是否切到谱号？UI 是否漏遮？拼页是否重/漏？接缝是否切音符？ |
| skeleton | 小节数/编号链对不对？裁片是否含谱号/拍号？ |
| measure | 弦号/品数/横梁层数对不对？符头/数字漏没漏？休止类型/钩数/线位对不对？全/二有没有互换？临时记号 ♯/♭/♮ 类别与位置对不对、附点有没有漏/重？消融两版 bbox 差异合理吗？弃权原因合理吗？ |
| writers | tie/技巧/弦号映射是否一致？roundtrip 哪条不同？ |

## 8. PNG 输出

- 格式：PNG，RGB 8-bit，无 alpha；压缩级别 6。
- 不写 `tEXt` 时间戳/软件版本；如需版本写 annotations JSON。
- 按页面原生像素出图，不为控体积做二次缩放（分辨率由识别/净化层页面口径决定，见 §4）；
  图大小随页面尺寸。
- 审核图写到 `assessment/review/`，不写入 `assessment/P|V|S/<instrument>/<unit>` 原始单元目录。
- `assessment/review/` 已在 `.gitignore`；可随时删除，不影响评分。
- `single/` 只用于 `run --review` 单曲测试；`assessment` 用 `<class>/<unit>` 目录（语料为
  `<class>/<instrument>/<unit>`，review/out 不跟 instrument 分层），两者不混用。
- 只写 `--until` 停下的**最后一个环节**的页级合成图：`page_XXX.<stage>.review.png`（stage ∈
  purify/skeleton/staff/measure）与同名 `json/annotations.<stage>.review.json`；后一阶段图已叠加
  前一阶段内容，不写中间环节的 PNG/JSON。
  V（§1.5.2）下页按行重新分页、页数不等于 purified 页数，页高上限 = 页宽 × 1.5；P/S 保持
  “一 purified 页一张图”。
  不生成单格分图（`measure_XXX.overlay.png`、`measure_XXX.rests.overlay.png`、
  `measures_contact_*.png`）；旧链路已从 skeleton/measure 层删除。
