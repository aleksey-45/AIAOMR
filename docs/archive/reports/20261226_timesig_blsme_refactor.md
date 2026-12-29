# 拍号数字 BLSME 重构：TimesigDigitBank + proposal/verifier（2026-12-26）

范围：把 skeleton 拍号数字从旧的 19 模板（`beat_type` 2/4 + `text` 0–9 + 部分 `beat_type_alt`）
换成 **产品空间 16×24 BLSME 数字库**；无旧模板 fallback、无双路径。旧 `text` 模板只继续服务
印刷号；拍号数字只走新 bank。

- 基线 exe：`801AB11508381B8916BA4D422D896B0D0BAA4C3D1D2217BC806A7543B4FF57DC`
  （`build/tmp/perf_opt/timesig_bank/aiaomr_before.exe`，HEAD `7aa9154a` 构建；
  另有 `build/ninja/src/cli/aiaomr_before.exe`）
- P1 新 exe（A/B 用）：`E45CDF5C5429EC799BE55D313FCCC5B595B2655CC2DB8AC6E7918BC13CFEC82F`
- 最终 exe（含 §3.5/§3.6 清理）：`CC0D090571341C5B73F1DC6B8089DC3ECD135D5D1356187E4D9D8A898B50F9F7`
- 基线/新 exe 只用于 A/B；旧 19 模板已从源码删除，不存在产品回退路径。
- 产物：`build/tmp/perf_opt/timesig_bank/{p0,p1,audit}/`（P0/P1 report 与原始 dump；不提交）。

## 0. 结论

- 产品空间 K=2 **每个数字都 ≥0.97 最差 NCC**（旧研究用的 128×128 alpha 口径曾显示 2/4/7 弱；
  换成候选同口径的 binary→16×24→Gaussian 0.8 后 K=2 足够）。20 个原型，每数字 K=2，
  候选 0=proposal、候选 1=verifier-only。
- `match_timesig_canvas`：10 个 proposal 取最高数字 → 只验证该数字的 K=2 候选 →
  `beat_type_digit_accept = 0.87`；**无 proposal_floor、无 top-2、无旧模板 fallback**。
- 真实候选：92,958 次调用 / 78,046 个唯一 canvas / 50,615 次 read；86 个标注正例
  （70 GP truth + 16 known explicit；4 个单元无 GP truth），30,865 个 hard negatives。
  T=0.87：86/86 正例保留；old 19 @0.75 的 hard-negative accept 3,372（10.9%）→ BLSME
  best-only 434（full-scan 441，约 1.4%）。
- 追加 gate A：多位数/拆分后的每个数字 run 也须 ≥ `timesig_half_min_width_deg`（0.45deg，
  复用既有阈值）。修复 `plan_b` sys1 的 `1/4` 被 1px 碎片拆成 `11/4`；truth coverage 34→**35/35**。
- 16 单元 skeleton 对比：**12 单元 0 diff**；staff_gallery / gallery_without_tab 各 18 处、
  stay_with_me 8 处，全部仅是 time event/signature confidence 变化（值与位置不变）；
  plan_b 279 处全部由 sys1 header 读出 1/4 引起（truth 改善）；`--until write` 仅
  `plan_b` 的 GP7 `<Time>4/4→1/4</Time>` 一行变化，其他 15 单元 skeleton 字节相同。
- A/B（7 单元 × 2 reps，交替，`--until skeleton`）：skeleton 两轮 −1.06% / −2.11%
  （平均约 −1.6%），每个单元两轮都更快；端到端 total −0.63% / −1.15%。收益小：候选归一化
  与 split 搜索仍是大头。
- 测试：CTest **15/15**（health 7/7）、skeleton **70 cases / 6,193 assertions**、
  pytest **121 passed, 1 skipped**；C4 `--strict-evidence` PASS（`new_or_changed=1`，
  derived=110，violations=0）；`git diff --check` 干净。

## 1. P0：产品空间 bank 与真实候选标定

### 1.1 bank

- 5 个 BLSME 字体：Bravura 1.38、Leland 0.80、Sebastian 1.400、Finale Maestro 2.7、
  Finale Engraver 1.4；`timeSig0`–`timeSig9`（U+E080–U+E089）。
- 产品空间口径：512 px 渲染 → alpha ≥0.5 二值化 → tight bbox → binary 16×24 `INTER_AREA`
  → 居中 → Gaussian σ=0.8 → float canvas（与 `normalize_mask` 等价；Python/C++ 在 2,520
  个真实 bitmap 上 max abs diff=0）。
- 每数字枚举 5 字体划分（K=2 15 种 / K=3 25 种）；mean 原型，按最差 in-set NCC 选；
  uint16（4 hex/pixel，value/65535）编码；量化 max abs error=0、max cos=2.2e-16。

| 数字 | K | K=2 最差 NCC | K=3 最差 NCC | K=2 簇 |
|---:|---:|---:|---:|---|
| 0 | 2 | .9915 | .9947 | BM / LSE |
| 1 | 2 | .9876 | .9920 | BM / LSE |
| 2 | 2 | .9793 | .9857 | BLE / SM |
| 3 | 2 | .9868 | .9944 | BSE / LM |
| 4 | 2 | .9800 | .9883 | BLS / ME |
| 5 | 2 | .9883 | .9916 | BS / LME |
| 6 | 2 | .9892 | .9949 | BLE / SM |
| 7 | 2 | .9704 | .9878 | BME / LS |
| 8 | 2 | .9942 | .9979 | BME / LS |
| 9 | 2 | .9851 | .9927 | BLM / SE |

K=2 全 ≥.95（最低 .9704），K=3 只提升 .005–.018；真实候选上 K=2/K=3 的阅读结果与阈值行为
几乎相同（T=.87 hard-negative FP 441 vs 439；read replay 全等），因此取 **K=2 全部**，
20 原型，inc 31,930 B（K=3 为 47,382 B）。`proposal0` 在 86 个正例上 **100% 排名第一**；
best-only verify 与 top-2/full-scan 的 read replay 一致；不需要 proposal_floor/top-2。

### 1.2 真实候选 dump 与阈值

- 16 个 `base_dump` 单元（含 7 个 skeleton A/B 单元）：92,958 次 `match_beat_type_canvas` 调用，
  78,046 个唯一 canvas，50,615 次 read；dump canvas + 旧 19 分 + 接受结果 + split/上下文。
- 正例：12 个 GP truth 单元 35 条 timesig；4 个无 truth 单元用 known explicit
  （stay_with_me 5、da_shi/slur_tie/yuai 各 1）。86 个正例 canvas：digit4 58、2 10、8 6、
  3 4、6 4、1 2、5 2；**0/7/9 无真实正例**（caveat）。
- Hard negatives：非正/未标注、旧 19 分 ≥0.60 的 30,865 个 canvas；另有 46,524 easy neg、
  571 排除。hard-negative 定义本身是粗筛，存在标签 caveat。

| 阈值 T | BLSME 正例保留 | BLSME hard-neg FP（full） | best-only FP |
|---:|---:|---:|---:|
| .86 | 86/86 | 845 | 830 |
| **.87** | **86/86** | **441** | **434** |
| .88 | 82/86 | 272 | 270 |

- 旧 19 模板正例 min .8252/median .9367；@.75 hard-neg accept 3,372（10.9%）。
  BLSME 正例 min **.87004**、median .9726；T=.87 是保留全部 86 正例的最大整点阈值；
  .873 会丢 4 个正例（truth coverage 34→32），.88 丢 8 个（truth 34→30）。
- `change_digit_accept` 保持 .80（verify floor .87 已使其自动满足；避免改第二个阈值）。
- 无 proposal_floor、best-only verify；真实候选读取回放：110/110 old-accepted 保留同值；
  ungated T=.87 唯一 adverse 是 plan_b 1/4→11/4，由 gate A 修复。

### 1.3 Gate A：每个数字 run 的最小宽度

`match_number_in_band()` 在初始 `column_runs` 和 split_col 之后都过滤宽度 <
`timesig_half_min_width_deg`（0.45deg）的 run。旧接受读的贡献 run 最窄 1.153deg（12/8 的
"1"）；plan_b 的 1px 碎片≈0.028deg。gated replay T=.87：accepted 113 = 110 old + 3 个 plan_b
重复；所有旧值保留；truth **35/35**、known explicit 8/8；plan_b sys1 1/4 conf .9677。
`stay_with_me` 的 courtesy 1/4 不会被新 matcher 接受（read 回放 lost 1），最终输出 courtesy
未变。复用既有阈值，不新增 C4 规则。

## 2. P1：实现与删除

- 新模块 `src/skeleton/system/timesig_digits.{hpp,cpp}`（158 行）+ `timesig_digit_template_data.inc`
  （34 行/31,930 B）：`TimesigDigitBank`（begin/count/candidates/norms）、
  `timesig_digit_bank()`、`match_timesig_canvas()`；uint16 big-endian decode /65535；
  10 proposal → verify best digit 的 K=2 候选；`>= beat_type_digit_accept` 接受。
- `stacked_digits.cpp`：两个 `match_beat_type_canvas` 调用改 `match_timesig_canvas`；
  gate A；两位数拆分、半区宽度、分母/beats 逻辑不变。
- 旧模板删除：`kBeatTypeDigits` 2、`kBeatTypeAltDigits` 7 valid、旧
  `match_beat_type_canvas`、`DigitTemplates` 的 beat_type/alt/valid/norm；`templates.cpp`
  246→162；`DigitTemplates` 仅 text/norm；印刷号 `match_text_canvas/match_text_digit` 不变。
- `include/aiaomr/skeleton/api.hpp`：`beat_type_digit_accept` 0.75→0.87，注释写 P0 依据；
  `timesig_half_min_width_deg` 注释补 run gate。
- C4：`tools/calibration_registry.py` 新 seed `cal.th.marks.beat_type_digit_accept`
  （owner `skeleton.meta.timesig`，selection `p0_real_candidate_verify_score_separation`，
  derivation 写 86 正例/30,865 hard-neg/阈值分布与 `.87` 选择）；扩展
  `timesig_half_min_width_deg` derivation。registry 重建；`--strict-evidence` PASS
  （`new_or_changed=1`、derived=110、uncalibrated 361/362、violations=0）。
- 测试：新 `timesig_digits_test.cpp`（K=2/proposal/verifier-only/拒绝）；`stacked_digits_test.cpp`
  +12/8 与 plan_b sliver 回归；旧测试迁移到 bank（未削弱/删除）。
- `docs/spec/skeleton_spec.md` §3.1 与 `skeleton_parameters.md` 同步（无旧三模板 fallback 文本；
  0.87）；`tools/file_size_tiers.py` 注册新 module/test（S）；新 generator
  `tools/font_timesig_product_bank.py` 可复现 inc SHA（P1 `bank_repro/`）。

### 代码量（如实）

- `src+include` 生产代码（非测试、不含 `.inc` 数据）：+83 行（旧模板/旧 matcher 删除 −84，
  新模块 +158、stacked gate/注释 +16、其他）；`.inc` 数据 +34 行 / 31,930 B。
- 测试 +191 行；dev-only generator +433 行。
- **代码量没有下降**，结构从“三套模板 + 特殊分支”变成独立 bank + proposal/verifier；
  旧 19 模板与 fallback 确实已删。若以“少行数”为唯一目标，这次不是减行重构。

## 3. 验证

### 3.1 16 单元 skeleton / write 对比

- 基线 `p1/units/` vs 新 `p1/units/`；`diff16.log/json`。
- 12/16 单元 0 diff：kletka、night_dancer、old_man_and_sea、slur_tie_slide_stress、
  da_shi_sui_xiong_kou、hanabi、tenshi_ni_fureta_yo、yuai、parade_yorushika、tenkyuu、
  go_go_maniac、doukoukai。
- staff_gallery / gallery_without_tab：各 18 diff = 9 time_sig_events confidence + 9
  signature_glyphs confidence；值/位置/12/8/5/4/2/2 不变。
- stay_with_me：8 diff = 4 event + 4 signature confidence；courtesy/source/value 未变。
- plan_b：279 diff 全部由 sys1 header 读出 **1/4** 引起：
  `meta.time_signatures [{2,4/4}]→[{1,1/4},{2,4/4}]`；sys1 row 1/4、time_explicit true、
  time_right 0→279、header_right 223→291；meta.key None→C major explicit（header chain 完整）；
  measure1 box x 288→291 / y 88→31；glyph_exclusions 相对 shift；warnings 73→71（只少
  time_uncertain + key_unknown）；无新增 warning。
- `plan_b --until write`：before/after 230 measures；summary/incomplete/lossy counts 相同；
  唯一 measure 差异 `measures[0].time` 4/4→1/4；GP7 仅 `<Time>4/4</Time>`→`<Time>1/4</Time>`
  一行；lossy reasons 少 time_signature_defaulted 与对应 warning。truth M1=1/4 现在正确。
- 其他 15 单元 skeleton 字节相同（write 未重跑，由 16 单元 skeleton + plan_b write 对比覆盖）。

### 3.2 A/B（vs `aiaomr_before.exe` 801AB…，同轮交替，7 单元 × 2 reps，`--until skeleton`）

| 轮次 | skeleton 合计 base→opt | Δ | total Δ |
|---|---:|---:|---:|
| R1 | 9,828 → 9,724 ms | −1.06% | −0.63% |
| R2（final binary） | 9,874 → 9,666 ms | −2.11% | −1.15% |

- 每单元两轮都更快；R2：kletka −2.55%、night −2.47%、staff_gallery −4.02%、
  plan_b −2.28%、tenshi −1.75%、go_go −1.96%、parade −0.41%。
- 平均约 −1.6% skeleton；收益小（模板余弦占比小，`normalize_mask`/候选生成仍主导），
  且有负载噪声。A/B 仅 7 单元。

### 3.3 测试与门禁

- CTest **15/15**（health 7/7；含 fixture/TMP/PATH 环境）；skeleton **70 cases / 6,193
  assertions**（+4 cases/+103 assertions）；pytest **121 passed, 1 skipped**
  （当前分支已有额外测试；skip 非本重构新增）。
- `check_calibration_registry --strict-evidence` PASS；`check_layers`、`check_format`、
  `check_config_defaults`、`check_spec_counts`、`check_units --strict`、
  `check_px_thresholds --strict`、`git diff --check` 全过。
- 生成器重现 inc SHA `DDC786AF…`；C++ decoder 与 P0 Python 一致（P0 2,520 bitmap 对比）。

### 3.4 独立审计（measure-opt，task-132）

- 结论 **PASS**（无 FAIL）；报告 `build/tmp/perf_opt/timesig_bank/audit/REPORT.md`。
- 独立重跑 generator：inc SHA `DDC786AF…` 与已提交 inc、P0 export 三方相同；K=2/20 原型/
  proposal=candidate0/大端 uint16/65535 解码一致；闭集 50/50。
- 独立 grep：`kBeatType*/beat_type_alt/beat_type_norm/beat_type_valid/match_beat_type_canvas`
  在 `src`（含测试）0 命中；旧数组/旧 matcher 已删；`DigitTemplates` 仅 text；`kTextDigits`
  仍被 printed/glyph.cpp 与 match_text_canvas/digit 使用；未新增 proposal_floor。
- 独立 16 单元 before/after：12 单元相同；staff_gallery/gallery 18 confidence-only、
  stay_with_me 8 confidence-only；plan_b truth mismatch 1→0（M1 1/4）；12/8 等不变。
- 独立 write 复跑（plan_b/staff_gallery/stay_with_me）：staff_gallery/stay 仅 skeleton
  confidence/stdout 差异，GP7 相同；plan_b 仅 M1 time 与 GP7 一行 `<Time>` 变化；无新 lossy，
  warnings 392→391。
- 独立 A/B（7 单元 × 2 reps）：skeleton sum 9617.9→9505.9 ms = **−1.16%**，
  total −0.79%；7 单元全部更快；peak max +≤2.0 MB。与 P1 两轮（−1.06%/−2.11%）一致，
  收益小且受 2 reps/负载影响。
- 审计 3 条非阻塞文字：已把 C4 derivation/报告改为 best-only 434（full-scan 441）及
  “86 个标注正例（70 truth + 16 known explicit）”口径；阈值/结论不变。

### 3.5 后续代码清理（2026-12-26 下午）

独立代码审查后做了 3 项低风险清理，**输出逐字节不变**（4 文件 +54/−72，净 **−18 行**）：

- `glyph_squared_norm` / `glyph_cosine` 移到 `system/common.{hpp,cpp}`，`templates.cpp` 和
  `timesig_digits.cpp` 共用；`match_text_canvas` 每次只算一次 canvas 范数（原每个模板重算 10 次）；
- `match_timesig_canvas` 复核复用 proposal 最佳数字候选 0 的分数，只补算候选 1
  （K=2 时 12→11 次余弦；非负画布/原型下逐位相同）；
- 删除 `templates.cpp` 未用的 `<array>`/`<string_view>`，修掉 stale 注释与
  `kHexDigitsPerPixel`/`kHexBitsPerPixel` 命名。

清理后：5 单元 skeleton 前后 SHA 相同（kletka、night_dancer、staff_gallery、plan_b、
go_go_maniac）；CTest 15/15、pytest 121 passed/1 skipped、C4 strict PASS；新 exe
`ECD0260EF81763C5840989F773D0B8A28A3D7DA241F1AD5A43842FA67D138227`。未另做 A/B（改动是
逐位等价的小优化，预期只省少量乘加，不改变结论）。

未做/不建议：数据 31.9 KB 不降到 6/4-bit（会改变量化误差与阈值证据）；不改 K=2 为固定
`[10][2]`（保留 per-digit K 扩展）；不合并 128×128 研究生成器与产品生成器（两者是不同
口径/独立 oracle）；不动阈值 0.87/0.80/0.45 与 C4。

### 3.6 后续早退（2026-12-26 下午）

`read_stacked_glyph()` 中上半区数字读取失败时直接返回，不再浪费下半区 `match_number_in_band`
（失败 split 的下半区原本也会被丢弃）；`bottom_digit` 失败同样直接返回。嵌套变浅，输出语义
不变（`top` 失败时原逻辑也只会返回空 glyph）。6 单元（kletka、night_dancer、staff_gallery、
plan_b、go_go_maniac、parade_yorushika）skeleton SHA 与清理前完全一致；CTest 15/15、C4 PASS。
2-rep A/B 的 skeleton 合计 11,371→10,827 ms（−4.8%），但 go_go/parade 反升、plan_b 受负载
影响大，**不能当作稳定收益**；只能确认失败 split 少做下半区匹配。
最终 exe `CC0D0905…`；提交 `f597d4d5`（含本报告）。

## 4. 未验证 / 风险

- 真实候选只 16 单元；正例极不均衡：digit4 58/86，**0/7/9 无真实正例**；4 个单元无 truth，
  用 known explicit 伪标签；hard negative 以旧 19 分 ≥.60 粗筛，存在选择偏差。
- T=.87 是保留 86/86 正例的最大整点阈值，min positive .87004 很贴近；无 holdout，
  对真实新页的阈值稳健性未验证。
- A/B 仅 7 单元/2 reps；端到端收益约 1%，易受负载噪声；K=2/K=3 的闭集 NCC 不是真实页泛化。
- plan_b 的 box/header/key 几何副作用真实存在；write 验证显示只有 M1 time 变化；其余单元
  未重跑 write（skeleton 字节相同）。
- 未跑 C3/holdout/30 单元全量 A/B；未验证旋转/低清/粘连下的新 bank 召回（P0 是 clean
  candidate dump + hard negatives；多为 clean 或既有输入）。
- 新 bank 数据是源码内 31.9 KB 静态 hex（非 `GlyphTemplateEncoding`，自定义 uint16 decoder）；
  运行时无字体/Python，但数据体积是旧模板的 ~35×。
- 旧模板已删除；不存在回退。若新页出现 0/7/9 或低分真实数字漏读，修复方向是补 BLSME 真实
  候选/字体簇或调整阈值证据，不是恢复旧模板。

## 5. 相关文档/产物

- P0/P1 原始报告：`build/tmp/perf_opt/timesig_bank/{p0,p1}/report.md`（不提交）
- 候选 dump/阈值回放：`build/tmp/perf_opt/timesig_bank/p0/{units,units_gate045,analysis_part1.json,read_sim*.json}`
- 16 单元/写对比、C4、bank 重现：`build/tmp/perf_opt/timesig_bank/p1/`
- 独立审计：`build/tmp/perf_opt/timesig_bank/audit/REPORT.md`
- 研究 128×128 套件：`docs/research/figures/blsme/timesig_digits/`（产品 bank 是另建的
  16×24 口径，K=2 全 ≥.97，不能把 128 口径的 2/4/7 弱值套到产品库）
- 新 generator：`tools/font_timesig_product_bank.py`
