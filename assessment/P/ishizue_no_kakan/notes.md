# ishizue_no_kakan（礎の花冠 〜Stille Nacht, Rosen Nacht〜）

- 来源：`bass谱.zip` 的 `pdf/【Bass Tab】礎の花冠_Stille Nacht, Rosen Nacht.pdf`（sha256 `43f38090bdc629b49f3da3b7a002859167187528bce02a024639d863dc7c36f6`），artist：Roselia；原 zip 中没有对应 GP。
- 输入图：原 PDF 5 页，`pdftoppm -r 600 -png` 渲染为 4959×7017 PNG（未裁剪/未去页）。
- **dev-only**：无 GP truth（manifest `truth: null`），只做 P 类 smoke（recognition→purify→skeleton→measure），
  不进准确率/门禁；`expected/` 不存在。
- PDF multi-rest 压缩（仅记录，供将来补 truth/expected）：1–3×3、30–40×11、82–87×6、106–109×4、122–128×7。
- 若以后拿到同曲 GP truth，可补 `truth/<id>.json + .gp5`、按 layout 生成 expected 并升级为 ready。
