# Dancing Line - The Space：AIAOMR 输出人工查看包

源：`assessment/P/piano/dancing_line/images/page_001.png` / `page_002.png`
（4959×7017，2 页；原图是 MuseScore 导出的钢琴双谱表 4/4，**54 小节**：page1 印号 1–27，page2 28–54；tempo ♩=96）
输出：`build/tmp/dancing_line_omr/aiaomr_timed/dancing_line.gp` + `.musicxml`
（AIAOMR v0.5.1，`--instruments "piano:staff,staff*" --write-tracks all --musicxml`，wall 6.07 s，lossy=true）

## 看什么文件

| 文件 | 内容 |
|---|---|
| `aiaomr_dancing_line.pdf` | 把 AIAOMR 的 MusicXML 用 MuseScore 4 渲染的 3 页 PDF（不是 GP7 本身，便于看谱） |
| `aiaomr_output_3_pages.png` | 3 页总览（bars 1–18 / 19–36 / 37–54；AIAOMR 自动重排为 3 页） |
| `compare_first_system_original_vs_aiaomr.png` | 原图 page1 第一系统（bars 1–5）vs AIAOMR 输出前 3 小节（局部放大） |
| `compare_page1_original_vs_aiaomr.png` | 原图 page1（1–27）vs AIAOMR page1（1–18，重排） |
| `compare_page2_original_vs_aiaomr.png` | 原图 page2（28–54）vs AIAOMR page2（19–36，重排） |
| `aiaomr_300_page_01..03.png` | AIAOMR 3 页 300dpi 单页 |

实际文件：`../aiaomr_timed/dancing_line.gp`（GP7）、`../aiaomr_timed/dancing_line.musicxml`（MusicXML）。

## 目前看到的情况（供你判断，不代替你的满意与否）

**看起来对的部分**
- 小节数 **54 = 原图 54**（原图 page1 印号 1–27、page2 28–54；此前 notes 里的 64/1535 旧迁移记录不对）。
- 第一系统前 3 小节：符头位置/节奏型/左手八分音型，肉眼看一遍与原文一致（`compare_first_system_original_vs_aiaomr.png`）。
- 五方在钢琴上都收敛到 54–56 小节 / 865–872 notes；AIAOMR 868 notes、2 ties、0 slurs；无重复循环。

**明显需要你判断/已知缺陷**
1. **Tempo 错**：原图 ♩=96；AIAOMR 写 120（默认 tempo 未识别）。
2. **8va / 低音 octave 括线没写出**：原图 page2 有 `8` 虚线（高音谱上方，bar 28 后一路延伸）和低音谱下方括线；AIAOMR 输出里没有这些 octave 线 → 这些段落的**八度语义/音高很可能不对**。这是最影响“能否直接用”的一项。
3. **反复/结尾没正确写**：原图 bar 28–31 有 1./2. ending，bar 25/28 有反复；AIAOMR lossy：`repeat_count_defaulted`×1、`repeat_unrepresented`×2、`barline_unrepresented`×9 → 输出反复结构不可靠。
4. **每小节重复谱号+拍号**：MusicXML 输出在每个 measure 都带 treble/bass clef + 4/4，MuseScore 渲染后非常吵；原图只在系统头/换谱号处有。排版也从 2 页变 3 页（自动重排，本身不是内容错）。
5. **52/54 小节 duration_sum_mismatch / duration_overflow**：节奏/拍内总时值与 4/4 不一致；虽然前 3 小节肉眼看正常，但整体时值仍需逐 bar 核。lossy=true 不能当“可直接用的成品”。
6. **内部计数不一致**：`staff.done noteheads=386` 与 MusicXML 868 notes 不一致（多谱表 notehead 计数/写出待查）。
7. 标题 `dancing_line`、无原曲名/作者/转谱者；原图低音谱下方的括线符号语义未确认（8vb/踏板/其他）——不管是什么，输出都没保留。
8. **无 truth**：没有 event F1，不能软件判分；“满意”只能靠人工逐 bar 看。五方结构都差不多，无法据此说 AIAOMR 更准。

## 建议你重点看三处

1. `compare_first_system_original_vs_aiaomr.png`：前 3 小节音高/节奏整体像不像；
2. `compare_page2_original_vs_aiaomr.png`：原图 page2 的 8va/ending 在 AIAOMR 里是否丢了；
3. `aiaomr_output_3_pages.png`：读起来是否像一份“能编辑的谱”，还是噪声大于价值。

看完告诉我你的 verdict：哪几项是 must-fix（八度线 / 反复 / 时值 / 谱号重复 / tempo），我再按优先级排。

## 其他系统的 PDF（`review/others/`）

| 文件 | 内容 / 注意 |
|---|---|
| `others/homr_dancing_line.pdf` | homr 0.7.0，cover + 2 页；54 measures / 872 notes；0 tie/slur；wall 68.59 s |
| `others/audiveris_dancing_line.pdf` | Audiveris 5.11.0，cover + 2 页；54 measures / 867 notes；2 tie / 0 slur；wall 186.2 s |
| `others/oemer_dancing_line.pdf` | oemer 0.1.8，cover + 2 页；56 measures / 865 note events；no time、0 tie/slur；p1 m26 空小节、page2 合并小节；wall 180.97 s |
| `others/smt_fp_dancing_line.pdf` | SMT-fp，cover + 2 页；56 measures / 867 notes；**page2 渲染时去掉了第 3 spine 幻觉**（原 kern 有 42 行第 3 列 / 39 音）；5 个 tie 标记 token（2 完整 + 1 悬空）；wall 381.96 s |
| `all_systems_first_content_page.png` | 五方第一内容页并排预览（AIAOMR 无 cover，用 page1；其余跳过 cover） |

说明：homr/Audiveris/oemer 是 MusicXML/MXL → MuseScore 4 → PDF；SMT 是 **kern → music21 → MusicXML → MuseScore 4（page2 为 2-spine 投影）**；都是自动渲染，MuseScore 的排版/标题可能和原始输出不同；**无 truth，仅用于人工看谱，不是准确率评分**。
