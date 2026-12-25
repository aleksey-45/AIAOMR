# BLSME 模板材料

本目录是**留档的论文/报告材料**，由 `tools/font_templates.py` 从 BLSME 字体生成；原始字体与可复现输出仍在 `build/tmp/font_study/`。

- `blsme_templates_contact_sheet.png`：5 个字体 + 17 个统计模板总览；B=Bravura、L=Leland、S=Sebastian、M=Finale Maestro、E=Finale Engraver，缩写标在模板下方表示该簇来源。
- `manifest.json`：逐类 K、簇成员、in-set/LOO NCC、silhouette、原型文件映射。
- `prototypes/*.png`：17 个 mean 原型（黑墨白底，128×128）。

来源与许可：

- Bravura、Leland、Sebastian、Finale Maestro、Finale Engraver 均为 SIL OFL 1.1 字体；本目录只包含派生字形图与统计量，不包含字体二进制。
- GPBravura 属 Bravura 家族（GP8 渲染参考），不单独计为字体设计；GP8 的记谱证据见 [font_matrix_study.md](../../font_matrix_study.md)。
- 生成方法、未验证项与复现命令见 [BLSME 模板生成报告](../../../archive/reports/20261222_blsme_template_generation.md)。

注意：这些是 glyph-level、clean、闭集 BLSME 的模板材料；B1 已将其接入产品（`fc8f084`，head 3 proposal + 6 verifier、rest 4 proposal + 7 verifier-only）。候选池/负例/退化验证与已知风险见 [B1 结果](../../../archive/reports/20261222_blsme_b1_result.md)。

## 谱号/临时记号（T01，2026-12-23）

- `clef_acc/`：BLSME 9 个谱号/临时记号原型（treble 2、bass 2、sharp 1、flat 2、natural 2；K=2/2/1/2/2）的留档副本，含 `manifest.json`、9 个 mean 原型、contact sheet、合成验证集精简分布 `validation_digest.json`。
- 生成/导出链：`tools/font_templates.py --suite clef-acc`、`tools/font_template_export.py --suite clef-acc`；产品数据 `include/aiaomr/common/glyph_templates/clef_acc_template_data.inc` + 解码头 `clef_acc_templates.hpp`。
- 本目录的 18 个 head/rest 材料和 `manifest.json` 保持不变；谱号/临时记号的闭集/LOO、合成验证集范围与限制见 [T01 报告](../../../archive/reports/20261223_t01_blsme_assets.md)。
