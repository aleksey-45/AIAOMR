# BLSME 拍号数字原型材料（timesig_digits，2026-12-26）

本目录是拍号（time signature）数字 `0–9` 的 BLSME 留档副本，由
[`tools/font_timesig_digits.py`](../../../../../tools/font_timesig_digits.py) 从 5 个 BLSME
字体生成；原始字体与可复现输出在 `build/tmp/font_study/timesig_digits_templates/`（gitignore）。
不含字体二进制、真实裁片/真实页面裁图，也**没有改产品模板或阈值**。

- `blsme_timesig_digits_contact_sheet.png`：5 个字体原始 `timeSig0`–`timeSig9` + 每数字 2 个
  mean 原型总览（1257×1886；黑白留档图）。
- `manifest.json`：逐数字簇成员、原型文件、in-set NCC、闭集准确率、LOO 诊断、silhouette、
  pairwise NCC、源 bbox、K=1/2/3 候选、字体版本与 SHA-256；schema
  `aiaomr/blsme-timesig-digits-templates@1`。
- `prototypes/digit<d>_<0|1>.png`：20 个 128×128 mean 原型（黑墨白底；0/1 是候选 1/2）。

## 方法与结果

- 字形：SMuFL `timeSig0`–`timeSig9`（U+E080–U+E089），512 px 渲染 → 裁 ink bbox →
  等比缩入 128×128 画布（内框 112 px）→ 居中 → z-score；与其它 BLSME 套件同一口径。
- 每个数字固定 **K=2**（两个 mean 原型）：对 5 个字体的 15 种二划分穷举，最大化
  **in-set 最差 NCC**（同 worst 时取 mean NCC 高者，再按规范分组序）。
- 闭集准确率：用每类两个原型（10 类全局取最高分）在 50 个字形（10 数字 × 5 字体）上
  **50/50 = 100%**；每个数字 5/5，全部 5 个字体的 10/10；最差同字体 margin 0.151（digit 9
  在 Leland）。因为所有候选划分都 5/5，K=2 的划分实际由 max-min NCC 决定。

| 数字 | 簇 1 / 簇 2 | in-set 最差 NCC | mean NCC | acc | K=1→2→3 最差 NCC | LOO 最差 NCC |
|---:|---|---:|---:|---:|---|---:|
| 0 | BME / LS | 0.967 | 0.977 | 5/5 | .929→.967→.982 | 0.927 |
| 1 | BME / LS | 0.959 | 0.968 | 5/5 | .912→.959→.971 | 0.873 |
| 2 | BME / LS | 0.927 | 0.943 | 5/5 | .897→.927→.951 | 0.809 |
| 3 | BLM / SE | 0.961 | 0.965 | 5/5 | .923→.961→.971 | 0.869 |
| 4 | BLS / ME | 0.932 | 0.935 | 5/5 | .812→.932→.952 | 0.731 |
| 5 | BM / LSE | 0.956 | 0.961 | 5/5 | .926→.956→.969 | 0.876 |
| 6 | BLE / SM | 0.963 | 0.967 | 5/5 | .917→.963→.979 | 0.867 |
| 7 | BME / LS | 0.931 | 0.944 | 5/5 | .863→.931→.947 | 0.767 |
| 8 | BME / LS | 0.954 | 0.966 | 5/5 | .936→.954→.982 | 0.891 |
| 9 | BLM / SE | 0.960 | 0.963 | 5/5 | .916→.960→.974 | 0.862 |

缩写：B=Bravura，L=Leland，S=Sebastian，M=Finale Maestro，E=Finale Engraver。

- **注意 2/4/7 的 K=2 in-set 最差 NCC 低于 BLSME 常用的 0.95 目标**（0.927/0.932/0.931），
  尽管闭集分类仍 5/5；K=3 时 2/4 达到 0.951/0.952，7 为 0.947。本轮按要求保留两个候选，
  没有为了越过 0.95 改成三个。
- **LOO（留一字体）**：重训 4 字体原型后，闭集 10 类仍 **50/50**；但 NCC 明显下降
  （最差 0.731，digit 4），所以这只是闭集覆盖材料，不是未见字体泛化证明。
- 字体版本：Bravura 1.38、Leland 0.80、Sebastian 1.400、Finale Maestro 2.7、
  Finale Engraver 1.4；文件 SHA-256 与来源链接在 `manifest.json`。

> **产品空间另建的 bank（2026-12-26 晚）**：产品匹配用的是 binary→16×24
> `INTER_AREA`→Gaussian σ=0.8 的候选画布，与此处 128×128 alpha 口径不同。按产品空间
> 重算后 K=2 全数字最差 NCC 为 .970–.994（2/4/7 的 128 口径弱值不适用于产品库），且每数字
> 2 候选中候选 0 为 proposal、候选 1 为 verifier-only；实际产品库与阈值证据见
> [2026-12-26 拍号数字重构报告](../../../../archive/reports/20261226_timesig_blsme_refactor.md)。

## 复现与范围

```powershell
# 字体不入库；放到 build/tmp/font_study/fonts/{Bravura,Leland,Sebastian,FinaleMaestro,FinaleEngraver}.otf
.\.venv\Scripts\python.exe tools\font_timesig_digits.py
# 产物：build/tmp/font_study/timesig_digits_templates/
```

- **未做**：真实页候选/退化（噪声、模糊、低清、旋转、线残留、粘连）、真实裁片验证、
  K=3 方案、产品 C++ 接入、`font_template_export.py` 导出、阈值/C4 标定。当前只是
  glyph-level clean 的 BLSME 闭集原型，不能直接当产品阈值或泛化证据。
- 来源与许可：Bravura、Leland、Sebastian、Finale Maestro、Finale Engraver 均为 SIL OFL 1.1；
  本目录只含派生字形图与统计量。完整报告见
  [2026-12-26 拍号数字原型报告](../../../../archive/reports/20261226_blsme_timesig_digits.md)。
