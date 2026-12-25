# 字体矩阵：BLSME

日期：2026-12-22  
范围：**BLSME = Bravura（含 GPBravura/GP8）、Leland、Sebastian、Finale Maestro、Finale Engraver**；notehead solid / half / whole；rest quarter / eighth / 16th / 32nd。  
**PGM（Petaluma、GoldenAge、MuseJazz）、Gonville、Sibelius Opus 明确不做、不训练、不纳入矩阵/结论。**  
**whole rest / half rest 不做模板**：产品用 `rect_family` + `hang`/`sit` 几何判定，见 `src/measure/staff/rest/rest_decision.hpp`。  
字体与渲染图仅在 `build/tmp/font_study/`（gitignore），不提交、不分发；仓库只保留文字记录。

## 字体与许可

- **Bravura**：SMuFL 参考字体，OFL；本地 OTF。
- **GP8 / GPBravura**：GP8 PDF 内嵌 `GPBravuraRegular`（name table：GPBravura v1.204、© 2016 Steinberg、Reserved Font Name `Bravura`、OFL 1.1）。它是 Bravura 1.204 的改名/子集版本，**属 Bravura 家族，不另算独立设计**；stock Bravura 是 1.38。证据见 `assessment/P` 中 `fire_bird`、`ishizue_no_kakan`、`parade_yorushika`、`sore_de_boku_wa_ongaku_o_yameta` 的 PDF。
- **Leland**：MuseScore 字体，OFL 1.1。
- **Sebastian**：Florian Kretlow，OFL。
- **Finale Maestro / Finale Engraver**：Finale v27 的 SMuFL 字体，MakeMusic 以 SIL OFL 1.1 发布；官方说明见 [SMuFL Fonts](https://www.smufl.org/fonts/) 的 Finale font families。不要和旧 legacy Maestro/Engraver 混称。
- 因此独立字形设计是 **5 个**：Bravura（含 GPBravura）、Leland、Sebastian、Finale Maestro、Finale Engraver。GP8 只是 Bravura 家族在 GP8 中的渲染/子集参考。

## 现有产品模板的局限（旧 BLS/GP 子集）

- **Noteheads**：当前 `head_templates.cpp` 用合成椭圆/椭圆环，固定角度与环厚。BLS 当前 ring max NCC：half Bravura .714 / Leland .697 / Sebastian .653；whole Bravura .663 / Leland **.465** / Sebastian .611。Leland whole 直接低于 `kHollowNccMin=.55`。
- **Rests**：当前 quarter/eighth 是 GP8 frozen bitmap（`rest_template_data.inc`），16th/32nd 由 eighth + extra hooks 派生。BLS 的归一化 IoU：quarter Bravura .881 / Leland .756 / Sebastian .617；eighth Bravura .665 / Leland .454 / Sebastian .537。
- 结论：单一合成模板和 GP8 bitmap 只适合旧子集；BLSME 需要真实 glyph 的统计原型。详见 [hollow_analysis.md](hollow_analysis.md)、[font_hollow_study.md](font_hollow_study.md)。

## BLSME 统计模板（2026-12-22）

由 [`tools/font_templates.py`](../../tools/font_templates.py) 从 5 个 OFL 字体生成，每类 2–3 个 mean prototype，共 **17 个**：

| 类别 | K | in-set min NCC | LOO min | 簇 |
|---|---:|---:|---:|---|
| solid | 2 | .980 | .929 | BLSM / E |
| half | 2 | .961 | .875 | BLSM / E |
| whole | 2 | .967 | .783 | BSME / L |
| quarter_rest | 2 | .952 | .824 | BLM / SE |
| eighth_rest | 3 | .959 | .832 | BS / L / ME |
| 16th_rest | 3 | .945 | .748 | B / LME / S |
| 32nd_rest | 3 | .946 | .793 | BLE / S / M |

- 若 16th/32nd 继续由 eighth + hooks 派生，可只用 11 个模板（solid 2 + half 2 + whole 2 + quarter 2 + eighth 3）。
- 完整方法、manifest、接触表与未验证项：[BLSME 模板生成报告](../archive/reports/20261222_blsme_template_generation.md)；留档材料：[figures/blsme/](../research/figures/blsme/README.md)。
- 这些是 **glyph-level、clean、闭集 BLSME** 原型；不能直接当产品阈值，也未接入 C++。

## 仓库/合规

- 活跃字体：`build/tmp/font_study/fonts/{Bravura,Leland,Sebastian,FinaleMaestro,FinaleEngraver}.otf`；许可文本在 `build/tmp/font_study/licenses/`。
- 模板产物：`build/tmp/font_study/templates/`（含 `manifest.json`、`blsme_templates_contact_sheet.png`、逐原型 PNG）。
- 全部在 `build/` 下，git 忽略；`docs/research` 只有文字与外部链接，无字体二进制；选定的论文材料图在 `docs/research/figures/blsme/`。
