# Dancing Line - The Space

- 类/乐器：`P/piano/dancing_line`；dev-only（`truth: null`），只做 smoke/review，不进准确率门。
- 来源：外部 PDF `dancing-line-the-space.pdf`（sha256 `c08269f89574dbe87f4a8d6b23626c70c2ca605305f12f84b574a2ca931efbf3`）；2 页 A4，PyMuPDF 600dpi 渲染为 `images/page_001.png`…。
- 结构：钢琴双谱表（无 TAB）；无 truth/expected；无 GP 源文件。
- 说明：v0.5.0 前 GP7 迁移中作为外部钢琴样本跑过（13 系统×2 staff、64 小节；`--write-tracks all` 读回 1535 音）；现纳入 dev-only 评估单元。
- 显式行计划：`--instruments "piano:staff,staff*"`（assessment manifest 的 `instruments` 字段；harness 据此传参）。
- 复跑写出：`aiaomr run --input images/page_001.png images/page_002.png ... --class P --instruments "piano:staff,staff*" --until write --write-tracks all --musicxml`。
