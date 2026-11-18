# TAB 字形 SVG 资产（R-14）

这里放的是**字形数据**，不是字体文件：没有 TTF/OTF，不读系统字体，也不依赖任何外部字体许可。
每个 `*.svg` 只含 `M/L/Z` 多边形路径（`fill="#000"` 为墨迹，`fill="#fff"` 为孔），
`100×100` 画布，由 `tools/gen_tab_glyph_templates.py` 栅格化成 C++ 分类器模板。

## 来源

- `0.svg`–`9.svg`：迁移自旧版 Python v0 的 `assets/glyphs/`（本项目刻印字体：从 NIGHT DANCER
  rerun + 六兆年真值逐位对齐后的干净字形，取类内 medoid 后矢量化）；
- `x.svg`：旧版闷音 X 字形；
- `paren-left.svg` / `paren-right.svg`：tied 块两侧的真实括号；
- 不含第三方字体程序或字体轮廓文件；旧项目 README 记录“不做字体判定”。

## 重新生成 C++ 模板

```
python tools/gen_tab_glyph_templates.py
```

生成 `src/measure/tab/tab_glyph_svg_templates.cpp`（16x24、6bit、与 C++ 分类器同口径；
另含 64px 腐蚀一次的 thin 变体给 V 视频尺度）。模板只作分类先验，不依赖运行时文件。
