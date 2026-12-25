# BLSME 谱号/临时记号原型材料（T01，2026-12-23）

本目录是 T01 的**留档副本**，由 `tools/font_templates.py --suite clef-acc` 从 5 个 BLSME 字体
生成；原始输出（含 PNG 集）在 `build/tmp/font_study/clef_acc_templates/` 与
`build/tmp/font_study/clef_acc_validation/`。不含字体二进制、不含真实裁片/真实页面裁图。

- `manifest.json`：9 个 mean 原型的 K（`2/2/1/2/2`）、簇成员、medoid 对照、in-set/LOO NCC、
  silhouette、K 候选诊断、源 bbox@512；schema `aiaomr/blsme-clef-acc-templates@2`。
- `prototypes/*.png`：9 个 128×128 mean 原型（黑墨白底；`treble_clef_0/1`、`bass_clef_0/1`、
  `sharp_0`、`flat_0/1`、`natural_0/1`）。0 号是 proposal，其余是 verifier。
- `blsme_clef_acc_contact_sheet.png`：5 字体原始字形 + 9 原型总览；簇来源缩写标在原型下方。
- `validation_digest.json`：合成验证集的精简分布（`build/tmp` 下另有完整
  `validation_summary.json` / `validation_manifest.json` / `scores.jsonl` 与 1590 张 PNG）。
  仅用于 T24/T22/T20 的阈值证据与复核；**不含生产阈值**。

产品数据在 [`include/aiaomr/common/glyph_templates/clef_acc_template_data.inc`](../../../../../include/aiaomr/common/glyph_templates/clef_acc_template_data.inc)
（C++ 解码头：`clef_acc_templates.hpp`；由 `tools/font_template_export.py --suite clef-acc` 导出）。

来源与许可：Bravura、Leland、Sebastian、Finale Maestro、Finale Engraver 均为 SIL OFL 1.1；本目录只含
派生字形图与统计量。生成方法、闭集/LOO、验证集范围与未验证项见
[T01 报告](../../../../archive/reports/20261223_t01_blsme_assets.md)。
