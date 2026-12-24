# staff_gallery

- 来源：旧版 gallery 语料 `archive/aiaomr-python-v0/tests/fixtures/staff/gallery/gallery.gp`（本地归档，不入库）
- 图片：Guitar Pro 8 导出 PNG，4960×7015，600dpi，3 页
- 原始文件名：`gallery#1.png`、`gallery#2.png`、`gallery#3.png`
- 真值：`truth/staff_gallery.gp`（88 小节，bass TAB）
- 定位：P 类必测合成单元，使用 GP8 同套字形/刻印，覆盖解析、skeleton、staff、measure；
  **不替代**真实扫描鲁棒性门（night_dancer / kletka / hanabi）。
- 调号：第 1 页开头是 C 大调，**没有 b/# 调号标识是正确的**；后续小节可能切换到 F/Bb/G 等调号，
  不能把“开头没有调号”当成漏检。truth 的 key signature 与 GP8 导出图一致。
- expected 尚未冻结；先以 truth + 真实流水线回归，确认后再冻结。

## Phase 3 truth 迁移（2026-12-24）

- 旧 truth 二进制（sha256 `560461262a60fcb65e1e91e4aa9a23684173a0b9d52dbbd9bc3eaa093ab88303`，9162 bytes）已删除；由 alphaTab 1.9.0（旧版格式 importer + Gp7Exporter）转为 `truth/staff_gallery.gp`（sha256 `e7dfe7026036b733ce0b1f3c27b2572c537e0bb53b20f7d13dca458c7ec5307e`，16570 bytes）。
- 纯 Python GPIF reader + alphaTab / MuseScore 读回：轨/staff、小节、notes、pitch、时值（含 tuplet/dots）、tie（origin/dest）、slides 与旧 truth 逐项对照；staff_gallery 为 88 小节/648 音/9 tie/12 空 + 复杂拍号调号/tuplet，gallery_without_tab 与之同字节。无 expected 的 `staff_gallery`/`gallery_without_tab` 仅做结构/staff truth 对照；其余三首 expected 仅 `truth.path` 更新，0 errors。
