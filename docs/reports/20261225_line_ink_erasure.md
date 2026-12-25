# 谱线擦除改为实际墨迹上下沿（CP8 收尾）

日期：2026-12-25。分支：`line-ink-erase`（clean worktree `build/tmp/wt_line_erase`，基于
`035dd893`）。目标：删除旧固定 pad / wide-row / fixed radius 方案，从谱线实际墨迹求局部/整行
上下沿再擦；同步 C4、测试、门禁与报告。

## 1. 结果摘要

- 旧方案已从生产代码删除：`kLineRowPadPx`、`ink_band(..., erase_pad, erase_wide_rows)`、
  `kClefLineEraseRadiusDeg`/`clef_line_erase_pad_px`、`kHeaderClefFallbackEraseDeg`/
  `kFallbackClefMinHeightDeg` 及其深擦线回退块、rest 的 `kLineRowPadPx` 循环与宽行 fallback、
  crop/api 的 `center±2` 线行 mask 硬编码。
- 新擦线：`InkBand` 记录 `erased_rows`（实际擦除行），key/clef/T02 mask 直接复用；tight-head
  merge gap 取 ROI 实际擦除行最大连续段；rest 的 `actual_line_rows` 同步按二进制行墨迹求行。
- 真实 15 单元（13 P + 2 V）签名评估：**14/15 PASS**。`go_go_maniac` 仍只有既有显示格索引偏移
  的 key_changes residual（与 cp9 基线一致），其余 14 单元（含被旧宽行/pad 掩盖的 V
  `hanabi`、`tenshi_ni_fureta_yo`）全部 clef/key/time/key_changes pass。
- 全 C++/健康门：**15/15 PASS**（skeleton 50 cases/732 assertions，measure 95/12052，
  health 7/7）；C4 `--strict-evidence` PASS；px `--strict` PASS。
- 生产净行数（`src+include` 非测试，`git diff --numstat`）：+398 / −213 = **净 +185 行**。

## 2. 新擦线算法（实际墨迹）

### 2.1 `common::line_ink_spans`（src/skeleton/system/common.cpp）

中心只限定到邻线中点的搜索窗；不再按固定行数擦，也不按“最长连续 run”（gallery TAB 线实测
总墨 3635/4039=90% 但最长 run 仅 782，按单 run 会漏）。

- 普通深线页（P/A4，线距 ≥20px）：每行实际墨迹总量 = `gray<cut` 像素数；峰值为窗内最大
  total；选 `total ≥ 50% 峰` 且（触带边 或 覆盖 ≥80% 带宽）的连续行作上下沿。窄 tight ROI
  中符头外圈/字形横笔不触边且覆盖不足，不并入。
- 低线距页（<20px，V 低清 deg17–19）及 binary 任一线无有效行时：`gray_line_span` 用真实
  灰度求上下沿——行中位灰度转暗度 `d=255-median`；峰暗度 `peak`；像素为线墨阈值
  `gray ≤ 255-floor(2·peak/5)`；从离离线中心最近的显著行（覆盖 ≥10% 带宽）起，向上下连续
  扩展到覆盖 `0.75–1.3× seed` 的行。实测 V hanabi 浅灰线灰度 158（>cut128）在 binary 下
  整条不可见，此模式得到 94–96 等真实抗锯齿 3 行带；此前按 binary 只擦深线 61/78 会使
  4/4 上下数字连在一起、time 丢失。
- 依据/推导（非样本 id 特判）：V 低清线距实测 17–19，浅线灰度 158 vs 纸底约 240–255；
  P/A4 线距 20–30.5，深线核心 1px（gallery/Hello 实测）。阈值 20px 为两组线距分界；
  2/5、0.75–1.3、10% 为相对灰度/覆盖比或最小覆盖率，不参与字形类别判定，无绝对 px 新增。

### 2.2 实际擦除后的 key 簇相对笔宽过滤（key_match.cpp）

浅灰线 halo 完整擦除后，V hanabi 5♯ 簇个别列露出 2px（≈0.12deg）碎片，`decompose_sharp_cluster`
的竖笔数 10→12、pair 序位失配。按簇内中位笔宽相对过滤 `<0.75× 中位笔宽` 的碎片；真 sharp
竖笔实测 .13–.21deg 且同簇粗细相近（hanabi .18 vs 碎片 .12）。**未改绝对
`key_cluster_stem_min_width_deg=0.10`**（尝试验证：改 0.13 可修 hanabi 但会误删 go_go/parade
真 2px 竖笔，已回退并保留相对过滤）。

### 2.3 其它消费者

- `rest_candidates.cpp::actual_line_rows`：二进制行 total≥50% 峰且触边/≥80% 带宽选擦除行，
  替代旧 `center±kLineRowPadPx` + 宽行 fallback；该文件 318 行 → file_size_tiers 由 S 调 M。
- `score_clef_candidate` 的 T02 掩膜用 `line_ink_spans` 实际行；`key_match::classify_key_glyph`
  与 `signature_helpers` 用 `band.erased_rows`；`meta.cpp` 删除深擦线回退。
- `printed/glyph.cpp`、`crop.cpp::safe_header_cut`、`api/header_cut.cpp`、`api/measure_cell.cpp`
  （`next_blank_column`）、`api/measure_cell_rows.cpp` 改用实际行 mask。

## 3. 删除清单（为什么可删）

| 删除项 | 原位置 | 删除理由 |
|---|---|---|
| `kLineRowPadPx = 1` | common/api.hpp | 固定 ±1 pad 由实际墨迹上下沿替代；px manifest 旧条目/豁免/seed 同删 |
| `ink_band(..., erase_pad, erase_wide_rows)` 参数与 wide 回退 | common.hpp/.cpp | 行厚由实际 total/覆盖直接给；不再用宽行兜底 |
| `kClefLineEraseRadiusDeg=0.2` / `clef_line_erase_pad_px` | meta_shared.cpp | clef 候选/T02 mask 改用实际行；C4 seed/registry 同删 |
| `kHeaderClefFallbackEraseDeg=0.12` / `kFallbackClefMinHeightDeg=3.0` 及深擦线块 | meta.cpp | 实际行已覆盖浅/厚线，无需第二套深擦回退 |
| `center±2` 硬编码 mask | crop/header_cut/measure_cell(_rows) | 用 `line_ink_spans`；`center±2` 是旧固定 pad 变体 |
| rest `center±kLineRowPadPx` 循环 + `erase_wide_rows` 变体 | rest_candidates.cpp | 改 `actual_line_rows` 实际行 |
| `2*kLineRowPadPx+1` merge gap | key_match.cpp | 改 ROI 实际 erased 行最大连续段 |
| C4/px 旧条目 | calibration_registry.py / px_threshold_manifest.json / check_px_thresholds.py | 常量不存在，必须同步；legacy budget 仍 58/58，不增 px |

## 4. C4 / px / 门禁

- C4：`calibration_registry.py --build` → `calibration_evidence.py --freeze` →
  `check_calibration_registry.py --strict-evidence` **PASS**：rules=491、thresholds=136、
  evidence_admission measured=2 / derived=110 / new_or_changed=0 / violations=0；
  旧 fixed-pad 规则条目已不存在。px 规则=0，px manifest legacy=58/58，无新增/修改。
- 新增判断量均为相对对比/覆盖分值（2/5、0.75–1.3、10%、50%、80%、0.75× 簇中位笔宽）与线距
  分组（<20px）；无 `*Px` 新常量，无 C4 新字段/阈值项。线距分组依据见 §2.1 实测；如后续要
  进 C4 字段，建议名为 `common.line_ink_gray_max_spacing_deg=20`（当前未立字段，记录于此）。
- 构建/测试命令（worktree）：
  - `cmake --build build\ninja -j 8`（Ninja/VS2022 x64）
  - `ctest --test-dir build\ninja --output-on-failure -j 4` → **15/15 pass**；health 7/7；
    skeleton 50 cases/732 assertions；measure 95/12052；其余 common/purify/recognition/
    assemble/writers/cli 全 pass。
  - `calibration_registry.py --build` / `calibration_evidence.py --freeze` /
    `check_calibration_registry.py --strict-evidence` / `check_px_thresholds.py --strict` PASS。
- 15 单元评估：`build/tmp/erase_final2/<P>`（13 P）与 `build/tmp/erase_dumps11/<V>`（2 V）；
  用 `aiaomr_assess.skeleton.skeleton_dump.load_dump` + `_signature_metrics` 对 P 扁平
  `assessment/P/<unit>/expected/skeleton.json` 与 V `assessment/V/bass/<unit>/expected/skeleton.json`：
  **14/15**；唯一 fail `go_go_maniac` key/key_changes（既有 truth 显示格索引偏移 residual）。
  V `hanabi`、`tenshi_ni_fureta_yo` clef/key/time/key_changes 均 pass；P 12/13 pass。

## 5. 验证覆盖与未验证项

已覆盖：
- 全 C++ 单测、CLI、health 7/7、C4/px、format/layers/units/spec counts。
- 15 真实单元签名（P 13 + V 2）；V 低清浅灰线（hanabi 全页 5 浅线）与 P 深线/TAB gallery。
- `Hello page-01` 单页多 staff 采样：当前实际行实现对 boss/treble 等 header 读回仍不稳定；
  旧基线 `hello_keys_bass/p01` 曾读 time 4/4 与逐行 -2；本轮 `build/tmp/hello_final` 得到
  systems=1/cells=8 但多数 header unknown（time 丢失），**未恢复，列为未验证/已知限制**；
  该页未在本轮 15 truth 单元硬门中，也未提交为通过。

未验证：
- C3 全量 156 网格未重跑；`p12` system4、p7/p8 等深擦线历史 residual 未重跑。
- 其余 6 个 V 单元 / 21 个 P 单元未全量重跑，仅 15 单元硬门。
- gallery/Hello 等 **P deg19–20 且线距小于20 的混合页**：gray 模式按 mean_gap<20 触发，
  Hello 已见 header 退化；后续需按线的实际墨迹宽度/多 staff 行结构再分型，或恢复
  Hello 专用多 staff header 读回。当前不隐藏该限制。

## 6. 复现要点

- 所有临时输出仅 `build/tmp/erase_*`、`build/tmp/hello_final*`；未改 `assessment/`、`archive/`。
- 本轮工具生成物：`tools/calibration_registry.json`、`tools/calibration_evidence_manifest.json`、
  `tools/px_threshold_manifest.json`、`docs/spec/calibration_registry.md` 已随代码更新。
- 注：main 工作树并行 WIP 未触碰；本重构仅提交在 `line-ink-erase` 分支 worktree。
