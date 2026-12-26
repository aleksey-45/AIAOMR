# BLSME 符头/休止原型材料（head_rest）

本目录是 BLSME B1 的**留档副本**，由 `tools/font_templates.py`（默认 `--suite head-rest`）从
5 个 BLSME 字体生成；原始字体与可复现输出在 `build/tmp/font_study/`（gitignore）。不含字体二进制、
不含真实裁片/真实页面裁图。根目录 [README](../README.md) 是 BLSME 材料索引。

- `blsme_head_rest_contact_sheet.png`：5 个字体 + 17 个统计模板总览；B=Bravura、L=Leland、
  S=Sebastian、M=Finale Maestro、E=Finale Engraver，缩写标在模板下方表示该簇来源。
- `manifest.json`：逐类 K、簇成员、in-set/LOO NCC、silhouette、原型文件映射。
- `prototypes/*.png`：17 个 mean 原型（黑墨白底，128×128）。

来源与许可：

- Bravura、Leland、Sebastian、Finale Maestro、Finale Engraver 均为 SIL OFL 1.1 字体；本目录只包含
  派生字形图与统计量，不包含字体二进制。
- GPBravura 属 Bravura 家族（GP8 渲染参考），不单独计为字体设计；GP8 的记谱证据见
  [font_matrix_study.md](../../../font_matrix_study.md)。
- 生成方法、未验证项与复现命令见
  [BLSME 模板生成报告](../../../../archive/reports/20261222_blsme_template_generation.md)。

注意：这些是 glyph-level、clean、闭集 BLSME 的模板材料；B1 已将其接入产品（`fc8f084`，
head 3 proposal + 6 verifier、rest 4 proposal + 7 verifier-only）。候选池/负例/退化验证与
已知风险见 [B1 结果](../../../../archive/reports/20261222_blsme_b1_result.md)。
