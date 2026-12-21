# sore_de_boku_wa_ongaku_o_yameta（だから僕は音楽を辞めた）

- 来源：`bass谱.zip` 的 `pdf/所以我放弃了音乐.pdf`（sha256 `584a9250fdd61b00fd2c977901fe1986c79419aa7af70a5e555d578a900a406a`），artist：ヨルシカ；原 zip 中没有对应 GP。
- 输入图：原 PDF 5 页，`pdftoppm -r 600 -png` 渲染为 4959×7017 PNG（未裁剪/未去页）。
- **dev-only**：无 GP truth（manifest `truth: null`），只做 P 类 smoke（recognition→purify→skeleton→measure），
  不进准确率/门禁；`expected/` 不存在。
- PDF multi-rest 压缩（仅记录，供将来补 truth/expected）：1–8×8、17–20×4、48–54×7、80–83×4、88–95×8。
- 若以后拿到同曲 GP truth，可补 `truth/<id>.json + .gp5`、按 layout 生成 expected 并升级为 ready。
