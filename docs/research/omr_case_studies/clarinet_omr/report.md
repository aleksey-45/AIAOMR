# 单簧管 `P/clarinet/viii_get_together`：五方 smoke / 结构对照

- 单元：`assessment/P/clarinet/viii_get_together`（2 页，5100×6600，600dpi，Letter 渲染，单谱表；**dev-only，truth=null**）。
- 来源：外部 PDF `VIII. Get together of Soldiers and Civilians-Clarinet_in_Bb.pdf`；无 TAB，无冻结 truth。
- 参考结构（**不是冻结 truth**）：`docs/spec/gp7_format_notes.md` 记录此前单簧管迁移为 **80 measures / 457 notes / 3 ties / 31 slurs**。
- 运行日期：2026-12-26（as-shipped 单轮；无 truth 时只报结构与耗时，**不报 F1**）。

## 结构 + 开销对照

| 系统 | measures | pitched notes | ties / slurs | rests | 2 页 wall | 备注 |
|---|---:|---:|---:|---:|---:|---|
| reference（迁移记录，非 truth） | 80 | 457 | 3 / 31 | — | — | 不是冻结 truth |
| **AIAOMR** | **80** | **456** | **3 / 31** | 89 | **3.95 s** | GP7+MusicXML；17 systems / 66 cells；lossy=true |
| homr 0.7.0 | 66 (36+30) | 472 | 0 / 0 | 66 | 58.99 s (22.66+36.33) | 2 parts（每页 1 part）；chord marks 90 |
| Audiveris 5.11.0 | 75 (45+30) | 449 | 0 / 59 | 83 | 201.2 s | 含 JVM；2 页 |
| SMT-fp（OOD） | 39 (21+18) | 516 (245+271) | 34 marked / n/a | 109 (53+56) | 659.77 s GPU | 两页分别 282.61+377.16 s；maxlen 4353；page2 提前 EOS |
| oemer 0.1.8（OOD） | 57 (29+28) | 467 (206+261) | 0 / 0 | 71 (39+32) | 221.39 s GPU | 126.69+94.70 s；noteheads 427 + 40 chord continuations；G clef/5 sharps 读对；无 time、无 tie/slur |

> 口径：MusicXML/MXL 里数 `<measure>`、含 `<pitch>` 的 `<note>`（含 chord note）、`<rest>`、`tie/slur type="start"`；homr/Audiveris 两页相加。AIAOMR 另外从 skeleton/staff dump 得 17 systems、66 cells、456 noteheads；GP7 写出 80 measures、lossy=true（slide_dropped×1、time_signature_defaulted×44、barline_unrepresented×12、empty_measure×3、duration_sum_mismatch×20、duration_overflow×20）。
>
> **没有 frozen truth，所以这不是准确率表**；reference 是上一轮迁移记录，只能用来对照“结构是否齐全”，不能算 F1。

## 观察

1. **AIAOMR 结构最接近**：80 measures（=ref）、456 notes（ref−1）、3 ties、31 slurs（均=ref）；但仍有 3 个空小节、20 个小节时值不符、拍号默认 4/4 等 lossy 项——结构对不代表节奏/音高全对。
2. **homr 明显 OOD**：66 measures（−14），notes 472（+15），ties/slurs 为 0，出现 90 个 chord marks（单簧管单音线被读成和弦）；它主要按钢琴/大谱表训练。
3. **Audiveris 也在 OOD 边缘**：75 measures（−5），notes 449（−8），slur 59（ref 31），tie 0；但能写出完整 MXL。
4. **SMT-fp 严重 OOD**：39 measures（ref 80；page1 21、page2 18）；516 notes（ref 457；跨 tab 列合计）；109 rests；34 个带 tie 标记的 note token（不是 3 对 tie）；page2 无终止小节线、停在空 token；多谱表幻觉（p1 最多 12 列、p2 201/342 行 >2 列）。39 小节合计 155880 ticks；35/39 小节 tick ≠ 3840（1920–15840），只覆盖约 51% 时长；无重复循环。耗时 659.77 s（2 页 GPU）。
5. **oemer 中 OOD**：57 measures（ref 80；page1 29、page2 28）；467 note events（noteheads 427 + 40 chord continuations；ref 457）；71 rests；G clef、5 sharps 读对；但无 `<time>`、0 tie/slur（ref 3 tie/31 slur），多小节休止块不产生 measure（page1 0 个 rest-only、page2 仅 2 个），measure duration 16–144 divisions，barline 切分不均。耗时 221.39 s（2 页 GPU）。
6. **速度**：AIAOMR 3.95 s/2 页；homr 58.99 s；Audiveris 201.2 s（CPU，as-shipped；含 JVM/初始化，仅参考）；oemer 221.39 s（2 页 GPU，OOD）；SMT 659.77 s（2 页 GPU，OOD）。
7. **不能从这张表推“纯 staff 准确率 SOTA”**：上一张 gallery_without_tab 表里 homr strict .9205 > AIAOMR .8225；单簧管的 note 数接近也只说明结构检测/输出完整，不等于音高、时值全对。

## 图

![fig7](../clarinet_omr/figures/fig7_clarinet_viii_structure_runtime.png)

`figures/fig7_clarinet_viii_structure_runtime.{png,svg}`：2 页单簧管单元的结构计数（measures / pitched notes，虚线=迁移参考）与 2 页 wall time（log）。五方同 2 页；SMT/oemer 为 OOD；所有数字只作结构/smoke，非 accuracy。

## 复现

```powershell
# homr（CPU）
homr page_001.png; homr page_002.png   # 输出 page_00X.musicxml + teaser
# Audiveris（JVM，2 页）
java -Djava.awt.headless=true -Dfile.encoding=UTF-8 -cp 'D:\Program Files\Audiveris\app\*' Audiveris `
  -batch -transcribe -export -constant org.audiveris.omr.step.LoadStep.maxPixelCount=200000000 `
  -output build/tmp/clarinet_omr/audiveris page_001.png page_002.png
# AIAOMR（当前 v0.5.1）
build\ninja\src\cli\aiaomr.exe run --input page_001.png page_002.png --class P `
  --instruments "clarinet:staff*" --until write --write-tracks all --musicxml `
  --out build/tmp/clarinet_omr/aiaomr --song viii_get_together --no-review --dump --dump-level eval
# 结构解析 + 图
.venv\Scripts\python.exe build\tmp\clarinet_omr\parse_structure.py
.venv\Scripts\python.exe build\tmp\clarinet_omr\make_figure.py
```

## 限制

- `truth: null`、无 `expected`；本报告不算 F1/pass，只做 dev smoke + 结构计数。
- reference 来自迁移记录，不是人工核验/冻结 truth；note 数里 chord 展开口径可能因输出格式略有差异。
- homr/ Audiveris 的 tie/slur 计数取决于其 MusicXML 表达；0 不一定代表识别不到（可能格式不同/没写；SMT 的 tie 标记是 token 不是对数，slur 在 kern 无法表达）。
- 运行硬件/负载不同；SMT/oemer 为 GPU 且 OOD；耗时只作 as-shipped 参考。
