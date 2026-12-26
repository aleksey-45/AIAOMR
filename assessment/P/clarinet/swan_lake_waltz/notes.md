# swan_lake_waltz（Swan Lake Act 1 Waltz — Clarinet in B♭ 1/2）

- 来源：外部 PDF `SWAN LAKE Act 1 Waltz CL transpose.pdf`（sha256 `1b5184b865c8a4ac32db494ea617ff4ab0c73a967a1242f6ef89235fa8906aec`），Tchaikovsky《Swan Lake》Act 1 Waltz 单簧管（Cl. B♭ 1 2）分谱。
- 输入图：原 PDF 4 页，PyMuPDF 600dpi 渲染为 5100×6600 PNG（未裁剪/未去页）。
- **dev-only**：无 GP truth（manifest `truth: null`），只做 P 类 smoke（recognition→purify→skeleton→measure），
  不进准确率/门禁；`expected/` 不存在。
- 单 staff per system（Cl. B♭ 1 2 两人共用一行谱）；`instruments = "clarinet:staff*"`。
- 若以后拿到同曲 GP truth，可补 `truth/<id>.json + .gp`、按 layout 生成 expected 并升级为 ready。
