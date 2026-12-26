# 钢琴 `P/piano/dancing_line`（Dancing Line - The Space）：五方 smoke / 结构对照

- 单元：`assessment/P/piano/dancing_line`（2 页，4959×7017，600dpi，钢琴双谱表；**dev-only，truth=null**）。
- 来源：外部 PDF `dancing-line-the-space.pdf`；无 TAB，无冻结 truth。
- 旧迁移记录（**不是 truth**）：13 systems × 2 staff、64 measures、1535 notes（`notes.md`，v0.5.0 前 AIAOMR 跑过）。
- 运行日期：2026-12-26；as-shipped 单轮；无 truth → 只报结构/耗时，**不算 F1**。

## 结构 + 开销对照

| 系统 | measures | pitched notes | ties / slurs | rests | 2 页 wall | 备注 |
|---|---:|---:|---:|---:|---:|---|
| 旧迁移记录（非 truth） | 64 | 1535 | — | — | — | 与当前 4 系统均不一致 |
| **AIAOMR** | **54** | **868** | **2 / 0** | 15 | **6.07 s** | 13 systems / 54 cells；GP7+MusicXML；lossy=true |
| homr 0.7.0 | 54 (27+27) | 872 | 0 / 0 | 15 | 68.59 s (30.08+38.51) | 钢琴 in-domain；staves 1/2；chord marks 136 |
| Audiveris 5.11.0 | 54 (27+27) | 867 | 2 / 0 | 15 | 186.2 s | 钢琴 in-domain；MXL；chord marks 133 |
| SMT-fp | 56 (29+27) | 867 (384+483) | 5 marked / n/a | 18 | 381.96 s GPU | in-domain；chord events 146；全 4/4、总 ticks 215040=56×3840；无重复循环；p2 42 行/39 音第 3 spine 幻觉 |
| oemer 0.1.8 | 56 (29+27) | 865 (noteheads 732 + chord 133) | 0 / 0 | 53 (23+30) | 180.97 s GPU | in-domain；93.46+87.51 s；13 systems (6+7)；G+F clefs、C 大调；无 time/tie/slur；measure duration 32–144 div；p1 m26 空小节 |

> 口径：MusicXML/MXL 数 `<measure>`、含 `<pitch>` 的 `<note>`（含 chord note）、`<rest>`、`tie/slur type="start"`；SMT 为 kern 解析（tie marked token 不是 tie 对数；slur 在 kern 中 n/a）。AIAOMR 取 MusicXML 输出；`staff.done noteheads=386` 与 MusicXML 868 notes 不一致（多谱表 notehead 计数/写出需另查）。**没有 frozen truth，这不是准确率表。**

## 观察

1. **钢琴 in-domain 后，几家结构明显收敛**：AIAOMR / homr / Audiveris 都是 **54 measures**，note 867–872；SMT 56 measures/867 notes。与 clarinet 的 66/57/39 measures 相比，OOD 解释更可信。
2. **旧迁移参考（64/1535）与当前所有系统不一致**：54 vs 64 measures、~868 vs 1535 notes；旧记录可能来自不同版本/不同计数口径，**不能拿来当 truth**；需要冻结 truth 才能判谁更准。
3. **AIAOMR 结构计数接近，但 lossy=true**：52/54 个小节 `duration_sum_mismatch` / `duration_overflow`，另有 repeat_count_defaulted×1、barline_unrepresented×9、repeat_unrepresented×2；`staff.json` noteheads 386 vs MusicXML notes 868（多谱表统计/写出存在不一致，待查）。**结构对齐 ≠ 内容全对**。
4. **homr/Audiveris**：都 54 measures；homr 872 notes、Audiveris 867 notes；两者 ties 0 vs 2；slurs 0；在无 truth 下无法区分谁错在哪里。两者速度 68.6s / 186.2s。
5. **SMT**：钢琴 in-domain 明显好于 clarinet（56 vs 39 measures、867 vs 516 notes）；全 4/4、每小节 3840 ticks；chord events 146；tie-marked tokens 5（p1 m14 / p2 m08 两条完整 tie + p2 m22 一个悬空 `ddd[`；不是 5 对）；p2 42 行出现第 3 spine（39 音）幻觉；无重复循环；clefF4+G2、C 大调、4/4 均读对。381.96s（162.11+219.85，GPU）。
6. **oemer**：in-domain 钢琴读出 56 measures（29+27）、865 note events（noteheads 732 + 133 chord）、53 rests；13 systems（6+7）、G+F clefs、C 大调；但无 time、0 tie/slur，measure duration 32–144 divisions（page1 m16/17=32 半小节、page2 m23/24 合并 >2 小节）、page1 m26 空小节 artifact。180.97s（93.46+87.51，GPU）。
7. **速度**：AIAOMR 6.07 s；homr 68.59 s；oemer 180.97 s（GPU）；Audiveris 186.2 s；SMT 381.96 s（GPU）。as-shipped，硬件/路径不同，仅参考。
8. **结论（无 truth）**：这页上“谁更准”不能从结构计数判断；能说的是 **in-domain 钢琴上五方都读出了约 54–56 小节 / 865–872 个音，结构大体一致**，AIAOMR 不再结构性领先，也没有证据说神经网络“做不出来”。要评效果必须补 truth/人工核验，至少做逐 bar 抽查。

## 图

![fig8](../dancing_line_omr/figures/fig8_dancing_line_structure_runtime.png)

`figures/fig8_dancing_line_structure_runtime.{png,svg}`：2 页钢琴单元的结构计数（measures / pitched notes；虚线=旧迁移记录，非 truth）与 2 页 wall time（log）。五方同 2 页；SMT/oemer 为 in-domain 钢琴；所有数字只作结构/smoke，非 accuracy。

## 复现

```powershell
# AIAOMR（v0.5.1）
build\ninja\src\cli\aiaomr.exe run --input page_001.png page_002.png --class P `
  --instruments "piano:staff,staff*" --until write --write-tracks all --musicxml `
  --out build\tmp\dancing_line_omr\aiaomr_timed --song dancing_line --no-review --dump --dump-level eval
# homr（CPU）
homr page_001.png; homr page_002.png
# Audiveris（JVM）
java -Djava.awt.headless=true -Dfile.encoding=UTF-8 -cp 'D:\Program Files\Audiveris\app\*' Audiveris `
  -batch -transcribe -export -constant org.audiveris.omr.step.LoadStep.maxPixelCount=200000000 `
  -output build/tmp/dancing_line_omr/audiveris page_001.png page_002.png
# 结构解析 + 图
.venv\Scripts\python.exe build\tmp\dancing_line_omr\parse_structure.py
.venv\Scripts\python.exe build\tmp\dancing_line_omr\make_figure.py
```

## 限制

- `truth: null`、无 `expected`；不算 F1/pass，只做 dev smoke + 结构计数；旧迁移参考不是冻结 truth。
- AIAOMR `staff.done noteheads=386` 与 MusicXML 868 notes 不一致，需查多谱表 notehead 计数/写出；本表用输出 XML 的 note 数。
- homr/Audiveris/SMT 的 tie/slur 计数取决于各自 XML/kern 表达；0 不一定代表没识别到（可能格式没写）。
- 运行硬件/负载不同；SMT/oemer 为 GPU；耗时只作 as-shipped 参考。
