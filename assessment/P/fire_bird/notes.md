# fire_bird（FIRE BIRD (Sonnenschein Live ver.)）

- 来源：`bass谱.zip` 的 `pdf/【BASS TAB 貝斯譜】FIRE BIRD_Sonnenschein_Live ver..pdf`（sha256 `74a90ba2cc586a02f7b1558d7e909a3f87ec84b68b3834aa89e4af009760dcde`），artist：Roselia；原 zip 中没有对应 GP。
- 输入图：原 PDF 5 页，`pdftoppm -r 600 -png` 渲染为 4959×7017 PNG（未裁剪/未去页）。
- **dev-only**：无 GP truth（manifest `truth: null`），只做 P 类 smoke（recognition→purify→skeleton→measure），
  不进准确率/门禁；`expected/` 不存在。
- PDF multi-rest 压缩（仅记录，供将来补 truth/expected）：1–25×25、80–85×6、138–152×15、164–165×2。
- 若以后拿到同曲 GP truth，可补 `truth/<id>.json + .gp5`、按 layout 生成 expected 并升级为 ready。
