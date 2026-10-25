# 五线谱检测模板画廊（gallery）

一个给五线谱机械读谱用的自造语料：**88 小节、680 拍、648 个音**，覆盖
符头（实心/空心）、符干上下、符尾 1/2/3 条、连梁（2/3/4 音一组、混合时值、
半截次梁、三十二分三梁）、附点、休止（全/二/四/八/十六/三十二、附点休止）、
连音线、三/五/六连音、和弦、加线、调号与临时记号、拍号切换。

## 文件

| 文件 | 说明 |
|---|---|
| `gallery.atex` | alphaTex 源文本，人工可读，改语料改这里再重新生成 |
| `gallery.gp` | **主文件**，Guitar Pro 7/8 原生格式（GPIF），交给 Guitar Pro 导出图片 |
| `gallery.gp5` | 兜底文件，GP5 legacy 格式；`.gp` 打开后如果只显示一行谱（缺 TAB 或缺五线谱），用这份 |
| `truth.json` | 逐小节/逐拍/逐符头真值（时值、附点、连音、休止、音高、连音线、符干方向提示） |
| `export/` | 用户导出的 600dpi PNG 放这里，由 Lead 归档 |
| `pages.json` | 归档清单：每页尺寸/sha256、系统 y 范围、小节区间（5 页 / 30 系统 / 88 小节） |

归档后的首轮几何审核（零模型调用，符头 560/648、空心 1/24、和弦 22/56 等）
见 `out/review/gallery-audit.md`；审核脚本是 `out/tmp/gallery_audit.py`。

重新生成：

```bash
node tools/corpus/make_staff_gallery.mjs          # 生成 gallery.gp + gallery.atex + truth.json
.venv/Scripts/python.exe tools/corpus/make_staff_gallery_gp5.py   # 生成 gallery.gp5
node tools/corpus/make_staff_gallery.mjs --check  # 只做导入/导出/回读校验
```

## 导出设置（Guitar Pro 8）

- 打开 `gallery.gp`（优先）或 `gallery.gp5`（兜底）。
- 确认每行谱同时显示 **五线谱 + TAB** 两行；单小节应是 3 小节一行（GP 默认版式）。
- 文件 → 导出 → PNG；页面 A4 纵向、**600 DPI**、导出全部页面（与 `out/nd-input/page1.png`
  4960×7015 的规格一致）。
- 输出到 `tests/fixtures/staff/gallery/export/`，文件名保持 GP 默认即可。

## 小节地图（导出后按 section 标签对页）

| 小节 | section | 覆盖的模板 |
|---|---|---|
| 1-4 | S01 note values | 全音符（空心无干，低音/高音）、二分（干上/干下）、四分 |
| 5-9 | S02 isolated stems and flags | 孤立八分（1 尾）、十六分（2 尾）、三十二分（3 尾）、附点八分、附点十六分，干上/干下 |
| 10-25 | S03 beamed groups | 8/16/32 分连梁、附点八分+十六分（半截次梁）、八分+两个十六分、两个十六分+八分、十六+八+十六、32+32+16+8、32+附点十六+8 |
| 26-29 | S04 6/8 beams | 6/8 三音一组连梁、十六分六音一组、附点四分+八分 |
| 30-31 | （续）3/4 | 3/4 八分、十六分 |
| 32-34 | （续）2/2 | 2/2 四分拍下的四音连梁、十六分 |
| 35-36 | （续）2/4 | 2/4 八分、十六分 |
| 37-39 | S05 dotted values | 附点二分、附点四分、附点和弦 |
| 40-52 | S06 rests | 全休止、二分休止×2、四分休止×4、混合休止、附点四分/八分休止、十六分休止夹音、3/4 与 6/8 休止、连续整小节休止（观察多小节休止） |
| 53-59 | S07 ties | 拍内连音、跨小节连音、链式连音、梁内连音、附点连音、和弦连音 |
| 60-65 | S08 key signatures and accidentals | G/F/Bb 调号切换、还原号、升号、降号、和弦临时记号 |
| 66-72 | S09 tuplets | 八分/十六分/四分三连音、五连音、六连音、三连音夹休止 |
| 73-78 | S10 chords | 双音、三音、四音和弦、八分和弦连梁、附点和弦、大跨度和弦 |
| 79-82 | S11 range and ledger lines | 低音加线、高音加线、加线连梁、全音符高音 |
| 83-88 | S12 meter changes | 12/8、5/4、收尾混合、整小节休止 |

## 边界与未覆盖

- **双附点**未纳入：alphaTab 1.8.4 的 alphaTex 解析器没有 `{dd}` 属性，且本项目
  GP5 写出与解析只支持单附点（规格 §4.3）。
- 多声部、装饰音、滑音/击勾等技巧、反复与跳房子未纳入：这些不在当前五线谱
  检测模板（符头/符干/符尾/梁/附点/休止/加线/调号拍号）范围内。
- 谱号固定为低音谱号 F4（产品当前只读低音谱表的贝斯谱）。
- `.gp5` 兜底文件不含 section 文本标记（GP5 的 marker 字段没写），其余节奏信息
  与 `gallery.gp` 一致，已用 PyGuitarPro 与 alphaTab 两个解析器交叉核对。

## 已知语料缺陷：GPIF 的显示音高（TransposedPitch）与 Midi 不一致（2026-10-25 发现，**已修复并重导出**）

- 现象：S08 bars 61/63 的谱面记谱与真值音高不一致。bar 61 的 F# 音在 PNG 里被画成"F + 还原号"，bar 63 的 A♭/F# 音被画成"G♭/F♭"。
- 根因（解包 `gallery.gp` 的 `Content/score.gpif` 实测）：`Note/TransposedPitch` 与 `Note/Midi` 字段不一致——
  - bar 61：Midi 42（F#）的 4 个音，TransposedPitch 写成 `F4`（无升号）；
  - bar 63：Midi 32 写成 `Gb3`（应为 A♭3/G#3）、Midi 42 写成 `Fb4`（应为 G#4/G♭4）；
  - bar 62 的同类音（Midi 42→`F#4`、32→`G#3`）却是对的 → 是逐音的导出缺陷，不是整段性问题。
  - 这是 alphaTab GP 导出（`tools/corpus/make_staff_gallery.mjs` 用的 `Gp7Exporter`）的拼写字段问题；`truth.json` 的 pitch 来自 Midi/fret（正确），PNG 由 Guitar Pro 8 按 TransposedPitch 渲染（因此画成 ♮/♭）。
- 影响：几何读谱层**忠实读了画出来的字形**（还原号→F 自然、降号→G♭），与 truth 的 Midi 音高差半音/全音；**这不是 R-13 分类或音符归属的 bug**，不要为了对齐该语料去改 accidentals/read 层。
- 后续修法（2026-10-25 已实现前两步）：① 生成脚本 `tools/corpus/make_staff_gallery.mjs` 已加 GPIF 拼写后处理（按 `Midi + 调号` 重算 ConcertPitch/TransposedPitch，内建自检）；`tools/corpus/check_gallery_gpif.py` 可核对：原始 `gallery.gp` 26 处不一致 → 修复版 0 处，alphaTab 回读 648 音 Midi/fret 不变。② **待办（需用户）**：用 Guitar Pro 8 打开 `out/tmp/gallery_fixed.gp` 重新导出 5 页 600dpi PNG（A4 纵向，page01–page05.png）覆盖 `export/`，然后由 Lead 刷新 `pages.json` 的 sha256 与审核；③ **2026-10-25 22:19 已用修正版 `out/tmp/gallery_fixed.gp` 在 Guitar Pro 8 重新导出 5 页 600dpi PNG 覆盖 `export/`，`pages.json` 的 sha256 已刷新。**重导出后审核：`pitchMismatchBars` **16 → 14**（bars 61/63 的假差异消失、bar 62/64 的取消记号拼写也随之正确）、`headsDetected` 586 → 587、`headCountMismatch` 13 → 12，节奏层数字不变（判出时值 646、时值+附点一致 550/646、整小节 76/88、abstain 0）；剩下的 14 个 pitch 差异是真实读谱残差（和弦/漏头类，见 gallery-audit.md），不再含语料拼写假差异。
