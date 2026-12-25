# Hollow glyph 跨字体对比：BLSME（当前已测 BLS + GPBravura/GP8）

日期：2026-12-22  
范围：**BLSME**；本页当前已测的是 **BLS + GP8 reference（GPBravura，Bravura 家族）**。Finale Maestro、Finale Engraver 的 hollow glyph 尚未进入本页数字；统计模板初测见 [BLSME 模板生成报告](../archive/reports/20261222_blsme_template_generation.md)。
**PGM（Petaluma、GoldenAge、MuseJazz）明确排除**：不做、不训练、不纳入矩阵/结论。  
所有字体文件与渲染图只在 `build/tmp/font_study/`（`build/` 已 gitignore），不提交、不分发；仓库只保留文字记录。

> **更正（2026-12-22）**：GP8 的记谱字体是 **GPBravura**，不是独立第四种字族。4 个 GP8/PDF-only 单元的 PDF 都内嵌 `GPBravuraRegular`；其 name table 显示 `GPBravura` v1.204、© 2016 Steinberg、Reserved Font Name `Bravura`、OFL 1.1，作者 Daniel Spreadbury et al.。它是 Bravura 的改名/子集版本；stock Bravura 是 1.38。BLSME 口径下 B = Bravura（含 GPBravura），另有 Leland、Sebastian、Finale Maestro、Finale Engraver 四个独立设计。

全类矩阵（noteheads + rests）：[font_matrix_study.md](font_matrix_study.md)；统计模板：[BLSME 模板生成报告](../archive/reports/20261222_blsme_template_generation.md)。

## 字体与 GP8 reference

| 字体 | 说明 | 来源 / 许可 |
|---|---|---|
| **Bravura** | 现代 SMuFL 参考字体；与 GP8 观感最接近 | 本地 `archive/.../Bravura.otf`；OFL |
| **Leland** | MuseScore 的现代古典 SMuFL 字体 | [MuseScoreFonts/Leland](https://github.com/MuseScoreFonts/Leland)；OFL 1.1 |
| **Sebastian** | 古典 engraving 风格 SMuFL 字体 | [fkretlow/sebastian](https://github.com/fkretlow/sebastian)；OFL |
| **GP8 reference** | 从 `staff_gallery` 实际 GP8 渲染页采得的 accepted half/whole/solid glyph；GP8/PDF-only 单元内嵌 `GPBravuraRegular`，属 Bravura 家族 | 自家语料页面裁片；GPBravura 是 Bravura 的 OFL 改名/子集 |

- GPBravura 是 Bravura 的 OFL 改名/子集版本（v1.204，2016），不是 proprietary 独立字体；GP8 参考仍只取当前语料页面，不额外分发字体文件。
- PGM 手写/jazz 字体不在范围内，不用于训练/评测/结论。
- Gonville 需要非 SMuFL 码位映射，也不在范围内。

## 形状观察（BLS + GPBravura/GP8）

- **BLS 同属现代/古典 SMuFL 风格**，彼此接近，但并不完全一样：
  - Bravura：half 斜环、孔较大；whole 近水平、环较匀；
  - Leland：half 斜环；**whole 更圆/更窄**（bbox aspect≈1.37）；
  - Sebastian：half 斜环；whole 近水平、较宽。
- 当前 ring 模板对字体的 max NCC：

| 字体 | half | whole |
|---|---:|---:|
| Bravura | 0.714 | 0.663 |
| Leland | 0.697 | **0.465** |
| Sebastian | 0.653 | 0.611 |

对照 `kHollowNccMin = 0.55`：half 都过，但 Sebastian 已降到 .65；**Leland 的 whole 仅 .465，会直接低于 0.55**。  
即：即使只在 BLS 内部，当前 whole 模板也不能通吃；问题不是“手写风格”，而是“单一 0° / 1.9 aspect / .55 ring”的模板假设。

`solid` notehead 的当前模板对 BLS 的 max NCC：Bravura .893、Leland .848、Sebastian .813——填充椭圆更通用。

GP8 与 stock Bravura 的分数差异不能作为“第四种字体”的证据：GP8 是 600dpi 页面裁片（含谱线、尺寸更小），且 GPBravura 1.204 与 stock Bravura 1.38 版本不同。

## 对模板/方法的含义

1. **本页的 BLS + GPBravura/GP8 子集是三个独立设计 + 一个 GP8 渲染参考**（BLSME 另有 Finale Maestro、Finale Engraver 两个独立设计，见 [BLSME 模板生成报告](../archive/reports/20261222_blsme_template_generation.md)）：Bravura 与 GP8 不能重复算作两种独立字体；仍需允许：
   - whole 的 aspect / angle 变化（Leland whole 更窄更圆）；
   - 真实 glyph 原型替代单一 synthetic ring（前述 GP 实测：exemplar 把 half TP 下沿从 .616 提到 .765，whole 从 .571 提到 .684）。
2. **若只做 GP-style 语料**：Bravura 是 GPBravura 的同源代理；Leland/Sebastian 作为有限 cross-font stress；论文 claim 仍限定 GP-style。
3. **PGM 不进入论文/训练**：不写手写/jazz 泛化；不报告 PGM 指标；不拿它们调模板。
4. **字体矩阵是 glyph-level，不是整页准确率**；不含 staff line/stem/beam/退化，不能替代 acquisition 实验。

## 仓库/合规

- 活跃字体：`build/tmp/font_study/fonts/{Bravura,Leland,Sebastian,FinaleMaestro,FinaleEngraver}.otf`；PGM/Gonville/Opus 不进入任何训练/评测。
- 全部在 `build/` 下，git 忽略；`docs/research` 只有文字与外部链接，无字体二进制；选定的论文材料图在 `docs/research/figures/blsme/`。
