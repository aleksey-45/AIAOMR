# TAB 字形 SVG 资产（冻结 provenance）

这里放的是**字形来源数据**，不是字体文件：没有 TTF/OTF，不读系统字体，也不依赖任何外部字体许可。
每个 `*.svg` 只含 `M/L/Z` 多边形路径（`fill="#000"` 为墨迹，`fill="#fff"` 为孔），
`100×100` 画布。

## 来源

- `0.svg`–`9.svg`：迁移自旧版 Python v0 的 `assets/glyphs/`（本项目刻印字体：从 NIGHT DANCER
  rerun + 六兆年真值逐位对齐后的干净字形，取类内 medoid 后矢量化）；
- `x.svg`：旧版闷音 X 字形；
- `paren-left.svg` / `paren-right.svg`：tied 块两侧的真实括号；
- 不含第三方字体程序或字体轮廓文件；旧项目 README 记录“不做字体判定”。

共 13 个 SVG；`SHA256SUMS` 是冻结校验清单（`sha256sum -c` 口径）。

## 与当前 C++ 实现的关系

- 当前模板数据已固化进 `src/common/glyph_match/digit_templates.cpp`（生成数据，勿手改）；
  运行链**不读**本目录，C++ 侧没有从 SVG 重建模板的入口。
- 旧 v0 的栅格化脚本（`tools/gen_tab_glyph_templates.py`）与生成的
  `tab_glyph_svg_templates.cpp` 已在 C++ 重写中删除，本目录只保留 provenance：
  **当前不可自动重建**。原实测标定脚本 `tools/calibrate_v_templates.py` 写入的
  `kVideoSoftDigitHex` 已随模板合并删除，脚本已移除（历史见 git）；改模板需重新引入生成器。
- 若确认不再需要 provenance，应连同 `docs/spec/measure_spec.md` 的 SVG 来源说明一起删除，
  而不是只删本目录。