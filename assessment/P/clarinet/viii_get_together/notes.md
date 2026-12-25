# VIII. Get together of Soldiers and Civilians - Clarinet in B♭

- 类/乐器：`P/clarinet/viii_get_together`；dev-only（`truth: null`），只做 smoke/review，不进准确率门。
- 来源：外部 PDF `VIII. Get together of Soldiers and Civilians-Clarinet_in_Bb.pdf`（sha256 `960a73333e1d16ff58023cbf8119a3fabaf7279af739d9161b98f8622d22ea32`）；2 页 Letter，PyMuPDF 600dpi 渲染为 `images/page_001.png`…。
- 结构：单簧管单谱表（无 TAB）；无 truth/expected；无 GP 源文件。
- 说明：v0.5.0 前 GP7 迁移中作为外部单簧管样本跑过（80 小节/457 音/3 tie/31 slur）；现纳入 dev-only 评估单元。
- 显式行计划：`--instruments "clarinet:staff*"`（assessment manifest 的 `instruments` 字段；harness 据此传参）。
- 复跑写出：`aiaomr run --input images/page_001.png images/page_002.png ... --class P --instruments "clarinet:staff*" --until write --write-tracks all --musicxml`。
