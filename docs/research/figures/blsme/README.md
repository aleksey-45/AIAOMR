# BLSME 研究图与原型材料

本目录是 BLSME（Bravura、Leland、Sebastian、Finale Maestro、Finale Engraver 五个 SIL OFL
字体）论文/报告的**留档副本**：只包含派生字形图、统计原型与清单，**不包含字体二进制**，也不包含
真实页面裁图。原始字体与可复现输出在 `build/tmp/font_study/`（gitignore）；字体来源与版本记录在
各 suite 的 `manifest.json` / `README.md`。

这里按 suite 分目录，每个 suite 自带 `README.md`、`manifest.json`、`prototypes/` 与 contact sheet：

| suite | 内容 | 模板 | 生成入口 |
|---|---|---:|---|
| [`head_rest/`](head_rest/README.md) | 符头 solid/half/whole + 休止 quarter/eighth/16th/32nd（2026-12-22） | 17 个 mean 原型 | `tools/font_templates.py`（head-rest） |
| [`clef_acc/`](clef_acc/README.md) | 谱号 treble/bass + 临时记号 sharp/flat/natural（T01，2026-12-23） | 9 个 mean 原型 | `tools/font_templates.py --suite clef-acc` |
| [`timesig_digits/`](timesig_digits/README.md) | 拍号数字 `timeSig0`–`timeSig9`（2026-12-26） | 每数字 2 个 mean 原型（K=2），共 20 个 | `tools/font_timesig_digits.py` |

## 来源与许可

- Bravura、Leland、Sebastian、Finale Maestro、Finale Engraver 均为 SIL OFL 1.1；字体文件本身
  不进入仓库，也不分发。本目录只含由字形派生的灰度图、统计量与文字说明。
- Bravura（含 GPBravura/GP8）与其余四种为 5 个独立字体设计；GPBravura 属 Bravura 家族，不作为
  第六种设计。详见 [font_matrix_study.md](../../font_matrix_study.md)。

## 相关报告

- [BLSME 模板生成报告（head/rest）](../../../archive/reports/20261222_blsme_template_generation.md)
- [BLSME B1 实现结果](../../../archive/reports/20261222_blsme_b1_result.md)
- [T01 clef/acc 资产报告](../../../archive/reports/20261223_t01_blsme_assets.md)
- [2026-12-26 拍号数字原型报告](../../../archive/reports/20261226_blsme_timesig_digits.md)

所有结果都是 glyph-level、clean、闭集 BLSME 的统计材料；不是整页准确率或未见字体泛化证明。
