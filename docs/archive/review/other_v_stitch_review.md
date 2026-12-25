# 另外两个 V 单元拼页 review（2026-11-16，墨迹自适应白边）

> 对象：`assessment/V/bass/stay_with_me`（12 帧）、`assessment/V/bass/yuai`（7 帧），均无 truth，只做
> purify 结构 smoke + 人眼 review。命令：
> `aiaomr run --input assessment/V/bass/<unit>/images --class V --until purify --dump --review --stitch-gaps`

## 结果

| 单元 | 输入帧 | 输出 | 页面尺寸 | warnings |
|---|---:|---|---|---:|
| stay_with_me | 12 | **3 页** | 2700×3815 / 2700×3961 / 2700×3479 | 3 |
| yuai | 7 | **2 页** | 2700×3897 / 2700×1760 | 1 |

- **stay_with_me**：系统连续 1…123；p1 到 63 左右、p2 从 64 开始、p3 从 92 左右开始；无重复系统。
  p3 中 112–114 系统上方原本会切到符干/横梁；现在输出带额外扩上 6%/下 5% 页高，`m113` 两个
  一弦七品音的五线谱横梁完整保留。
- **yuai**：系统连续 1…83，一页；第 7 帧（115–123）被第 6 帧覆盖，去重后未贡献新系统，
  `source_id` 到 `frame_005` 是正确行为。

## 白边修复（本轮）

- 系统带检测仍用窄带做相邻帧 NCC，不改变重叠判断；
- 输出裁片改为 **按该带实际墨迹上下界**（连 2px 细横梁也计入），墨迹外再留 24px 白边；
- 相邻系统用对方墨迹边界夹住，避免白边重叠；
- 带间接缝 12px；超过 `max_side` 仍按整页切页，保留 2700 宽原分辨率。

## 视觉检查

- `stay_with_me` m113 的两条横梁完整，符干/符尾/`PS.` 演奏法不再贴边；
- 系统序列连续、无重复；页码/小节号顺序正确；
- 粉色 `ui_mask` 条只是 review 叠加，不是实际输出；干净图看同目录 `*.stitch.png`；
- 视频 UI 叠层（标题/播放器/水印）仍保留，属于源视频截图。

## 产物

`assessment/review/202611161700/V/stay_with_me/`、`assessment/review/202611161700/V/yuai/`
（`page_*.purified.png` 带 mask 叠加；`*.stitch.png` 干净拼页；`*_preview.png` 缩略图）。

## 验证

- `ctest --test-dir build -C Release`：3/3 全绿。
- CLI 退出码 0；页数/尺寸/warnings 同上。
