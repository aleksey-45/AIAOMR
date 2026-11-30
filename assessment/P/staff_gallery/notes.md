# staff_gallery

- 来源：旧版 gallery 语料 `archive/aiaomr-python-v0/tests/fixtures/staff/gallery/gallery.gp5`（本地归档，不入库）
- 图片：Guitar Pro 8 导出 PNG，4960×7015，600dpi，3 页
- 原始文件名：`gallery#1.png`、`gallery#2.png`、`gallery#3.png`
- 真值：`truth/staff_gallery.gp5`（88 小节，bass TAB）
- 定位：P 类必测合成单元，使用 GP8 同套字形/刻印，覆盖解析、skeleton、staff、measure；
  **不替代**真实扫描鲁棒性门（night_dancer / kletka / hanabi）。
- 调号：第 1 页开头是 C 大调，**没有 b/# 调号标识是正确的**；后续小节可能切换到 F/Bb/G 等调号，
  不能把“开头没有调号”当成漏检。GP5 truth 的 key signature 与 GP8 导出图一致。
- expected 尚未冻结；先以 truth + 真实流水线回归，确认后再冻结。
