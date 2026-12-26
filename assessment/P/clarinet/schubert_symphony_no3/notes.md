# schubert_symphony_no3（Symphony No. 3 in D Major, D.200 — Clarinetto I）

- 来源：外部 PDF `单簧管 1, 2 (A, C) - Symphony No.3, D.200 (Schubert, Franz).pdf`（sha256 `29994cd88588de9e2dafc0afe8fb10ca55762b7f1f82b7aac4c73259e0a87aa4`），Schubert Symphony No.3 D.200 单簧管分谱（Clarinetto I）。
- 输入图：原 PDF 12 页，PyMuPDF 600dpi 渲染为 5400×7200 PNG（未裁剪/未去页；原页 9×12in）。
- **dev-only**：无 GP truth（manifest `truth: null`），只做 P 类 smoke（recognition→purify→skeleton→measure），
  不进准确率/门禁；`expected/` 不存在。
- 单 staff per system（Clarinetto I）；`instruments = "clarinet:staff*"`。
- 若以后拿到同曲 GP truth，可补 `truth/<id>.json + .gp`、按 layout 生成 expected 并升级为 ready。
