# rosen_aus_dem_sueden（Rosen aus dem Süden Walzer — B♭ Clarinet 1/2）

- 来源：外部 PDF `Rosen aus dem Süden Walzer_ Cl bflat.pdf`（sha256 `7247ef35afa4022f9d1719c424406ccb7aa0284b8993465c4b100892b0f71800`），Johann Strauss II《Rosen aus dem Süden》单簧管（B♭ Cl 1 2）分谱，Transcribed by GZR。
- 输入图：原 PDF 9 页，PyMuPDF 600dpi 渲染为 5100×6600 PNG（未裁剪/未去页）。
- **dev-only**：无 GP truth（manifest `truth: null`），只做 P 类 smoke（recognition→purify→skeleton→measure），
  不进准确率/门禁；`expected/` 不存在。
- 单 staff per system（Cl 1 2 两人共用一行谱，含多声部/连音线）；`instruments = "clarinet:staff*"`。
- 若以后拿到同曲 GP truth，可补 `truth/<id>.json + .gp`、按 layout 生成 expected 并升级为 ready。
