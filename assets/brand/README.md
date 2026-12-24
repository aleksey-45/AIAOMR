# AIAOMR 品牌资产（正式版）

2026-12-24 定稿。以用户修改后的图形标为准，重新生成整标、横版、纸白反白版、透明 PNG 与预览。

## 文件

- `AIAOMR-logo-preview.png` — 整套预览。
- `svg/` — 7 个矢量文件：
  - `AIAOMR-logo-black.svg` / `AIAOMR-logo-paper.svg`：完整竖版，纯黑 / 纸白。
  - `AIAOMR-lockup-horizontal-black.svg` / `AIAOMR-lockup-horizontal-paper.svg`：图形标 + 字标横排。
  - `AIAOMR-mark-black.svg` / `AIAOMR-mark-paper.svg`：图形标。
  - `AIAOMR-wordmark-black.svg`：AIAOMR 字标。
- `png/` — 透明 PNG：logo 1600px，横版 1966px，图形标 1200px，字标 1600px，另有 mark 的 512 / 64 / 32px 测试图。
- `source/AIAOMR-mark-user-edit.svg` — 用户用 Inkscape 修改后的原始标记，保留作为源文件。
- `source/AIAOMR-wordmark.svg` — 字标源文件。
- `rebuild_logo.py` — 从上述两份源文件重建所有 SVG 与透明 PNG。

## 这次采用的用户修改

- **A 和 clef**：直接采用 `source/AIAOMR-mark-user-edit.svg` 的轮廓。A 共 20 段三次曲线，clef 共 20 段；未再重拟合。
- **右侧两点**：用户最新文件里已经是两个 `<circle>`，这里直接采用，不再缩放或位移。
  - 上点：中心 `(1390.11, 680.37)`，半径 `67.60`。
  - 下点：中心 `(1397.19, 899.11)`，半径 `68.87`。
  - 坐标基于图形标视图 `1548 × 1335`。
  - 归一后的图形标与原修改文件二值轮廓逐像素一致（XOR 为 0）。
- **字标**：沿用上一版优化后的轮廓，6 条路径共 154 段三次曲线；与上一版逐像素为 0 差异。
- **组合**：完整竖版里图形标平移到 `(144, 0)`，字标平移到 `(0, 1413)`；横版沿用原比例，图形标 `translate(32 30) scale(0.224719)`，字标 `translate(443.865 135) scale(0.25)`。除图形标变化外，字标位置不变。

## SVG 结构

- 图形标：2 条 `<path>`（40 段三次曲线）+ 2 个 `<circle>`。
- 完整竖版 / 横版：8 条 `<path>`（194 段三次曲线，其中字标 154 段）+ 2 个 `<circle>`。
- 字标：6 条 `<path>`（154 段）。
- 纯黑 `#000000` 或纸白 `#FAF9F6`；透明底；无 `<image>`、无内嵌位图、无 `<text>`、无字体依赖。
- 带 `viewBox`、`width`、`height`、`role="img"`、`<title>` 与 `<desc>`；多子路径的字标使用 `fill-rule="evenodd"` 保留 A / O / R 内孔。
- 文件体积：图形标 2.4 KB，完整竖版 9.9 KB，横版 9.9 KB，字标 7.7 KB。

## 使用规则

- **白底 / 近白纸**用黑色版；**墨黑底**用纸白版，不要把纸白版放在白底上。
- 不要改色；不要加描边、阴影、外发光、渐变、圆角底或额外图形。
- 不要拉伸变形；不要裁掉右侧两个圆点；不要单独移动字标。
- 图形标高度建议 ≥ 56 px；横版宽度建议 ≥ 300 px；完整竖版宽度建议 ≥ 180 px。
- 32 px 以下内部卷曲和点会明显变小；favicon 需要另做简化版，本次没有擅自改图形。`png/AIAOMR-mark-black-64.png` 是最小常规尺寸参考。

## 重建

在本目录运行：

```powershell
..\..\.venv\Scripts\python.exe rebuild_logo.py
```

脚本只读取 `source/` 中的两份源文件，重写 `svg/` 与 `png/`；不依赖旧版描摹、旧栅格原图或网络。预览图不自动重建。依赖：`lxml`、`rsvg-convert`。
