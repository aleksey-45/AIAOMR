# tempRUYUAN

- 类/乐器：`P/piano/tempruyuan`；dev-only（`truth: null`），只做 smoke/review，不进准确率门。
- 来源：外部 PDF `tempruyuan.pdf`（sha256 `f2d2687a2d9fae51ecbc74fff7880ddf561dd1a979520ec54d5c9794f1c58680`）；5 页 A4，PyMuPDF 600dpi 渲染为 `images/page_001.png`…。
- 结构：钢琴双谱表（无 TAB）；无 truth/expected；无 GP 源文件。
- 说明：v0.5.0 前 GP7 迁移中作为外部钢琴样本跑过 `--write-tracks all --musicxml`（137 小节）；现纳入 dev-only 评估单元。
- 显式行计划：`--instruments "piano:staff,staff*"`（assessment manifest 的 `instruments` 字段；harness 据此传参）。
- 复跑写出：`aiaomr run --input images/page_001.png images/page_002.png ... --class P --instruments "piano:staff,staff*" --until write --write-tracks all --musicxml`。
