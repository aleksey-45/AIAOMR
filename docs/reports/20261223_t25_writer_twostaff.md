# T25 跟进：writer 双谱表轨 + Hello 仅键盘/贝斯 + treble 误判修复（2026-12-23）

状态：**代码/测试/静态门禁完成，lead 已重建验证**。范围：`src/writers/gp5/**`、
`src/writers/tests/**`、`src/skeleton/meta/meta.cpp`、`src/skeleton/tests/unit/treble_clef_test.cpp`、
`tools/file_size_tiers.py`、`tools/calibration_registry.json`（生成）、
`docs/spec/calibration_registry.md`（生成）与 docs/**。未改 truth/expected/assessment 原图，
未改模板资产，未使用真实裁片作模板。

## 0. 背景与结论

- 用户要求先只出 **Keyboard(keys) + Bass**，并补 writer 对 **双谱表轨** 的支持。
- 原 writer 在 `validate_track` 对所有 `staves.size()>1` 直接 `E_WRITE`；Hello 的 Keyboard/Piano
  各有 2 个 staff（上 treble、下 bass），因此选 `keys,bass` 也无法写出。
- 同时实测暴露 T20 的结构性误判：Hello 的 treble 行紧跟谱号的调号/拍号黑块被 F 路径圆点
  扫描误计（`dots=3`），全部先判成 bass；而高谱号带只在“F 路径未判 bass”时才尝试，导致
  Hello 所有 treble 行从未进入 treble 分类器。这不是阈值大小问题。

结果：

1. **T20 决策顺序修复**：高谱号带 treble 分类每次独立复核；只有 treble 过现有
   `0.65/0.45` 双门才覆盖 F 路径。**不新增阈值/constexpr**。Hello page-01 检出
   vocal/trumpet/alto/keys 上谱表/piano 上谱表 = treble；trombone/keys 下谱表/piano 下谱表/
   bass = bass。guitar（treble-8）仍被判 bass，见 §5。
2. **writer 双谱表支持**：双谱表非 TAB 轨投影为 GP5 一个 track 的两个 voice：
   voice1=staff0（上谱表 treble，`clefTranspose=0`），voice2=staff1（下谱表 bass，
   `clefTransposeSecondary=12`）；GP5 以 primary != secondary 显示大谱表（T05/PyGuitarPro
   文档口径）。单谱表/旧目标路径字节不变。
3. **Hello page-01 `--write-tracks "keys,bass"` 可写出**：`hello.gp5` 1930B，
   PyGuitarPro 读回 2 tracks、keys clef 0/12 两 voice、Bass TAB；但内容仍为部分读取
   （m1/m2 有值，m3–8 的 `%` 小节重复记号未展开；时值告警），不是准确率 PASS。

## 1. T20 treble 误判修复

- 根因证据（Hello page-01，debug 探针）：treble 行 F 路径 `find_clef_index` 命中 gClef 后，
  右侧调号/拍号黑块中 ≥2 个点状分量通过 `clef_dot_*` 几何筛选 → `dots=3/5` → 旧
  `resolve_band_clef` 写 `kBass`；`detect_band_header` 原逻辑 `if (result.clef != kBass)`
  才调用 `detect_clef_in_high_band`，于是 treble 分类器根本没有机会运行。
- 修复（`src/skeleton/meta/meta.cpp`，净 4 行）：去掉“仅非 bass 才复核”的条件，每次
  都调用现有高谱号带 soft-NCC；`clef_match_is_treble` 过门才覆盖为 `kTreble`、清 F 路径
  warning，并沿用现有链起点修正；未过门保持原 F/unknown 结果（不猜）。
- 没有新增/调整任何阈值或常量：仍为 `clef_match_accept=0.65`、
  `clef_match_min_margin=0.45`、`clef_max_height_deg=8.0`；`kFallbackClefMinHeightDeg=3.0`
  等存量常量不动（其真实页拟合风险见 T20 报告 §6 与本报告 §5）。
- 回归测试：`src/skeleton/tests/unit/treble_clef_test.cpp` 新增
  “T20/T25: treble 后的点状墨迹不让 F 圆点路径抢判成 bass”（6 assertions）；原 T20 测试全过。
  Hello 行结果：`vocal/trumpet/alto_sax/keys(上)/piano(上)=treble`，
  `trombone/keys(下)/piano(下)/bass=bass`；guitar 仍 `bass`（见 §5）。
- 未改 `measure_signatures.cpp` 的谱号变化分支；本轮 Hello page-01 无小节内换谱号需求。

## 2. writer 双谱表实现

### 2.1 数据/校验契约

- 仅支持 **非 TAB、恰好 2 个 staff** 的轨；校验（`validate_format.cpp`）：
  - `staves.size()>2` → `E_WRITE`（多谱表仅支持 1 或 2 staff）；
  - `staves.size()==2` 且 `header.string_count>0`（TAB）→ `E_WRITE`（TAB 双谱表无大谱表演示）；
  - `staves.size()==2` 但非“上 treble + 下 bass” → `E_WRITE`
    （`双谱表轨仅支持上谱表 treble + 下谱表 bass（GP5 clefTranspose 0/12）`）。
- 不改变 canonical 模型 JSON/schema（`Staff`/`StaffMeasure` 早已支持多 staff）；不改变
  `writers::WriteOptions`/`WriteResult`/CLI `--write-tracks` 接口。

### 2.2 投影（`project.{hpp,cpp}`）

- `Gp5TrackMeasure` 增 `voice2`（单谱表轨保持空 = GP5 voice2 空，字节不变）。
- 双谱表轨：`clef_transpose=0`（staff0 treble）、`clef_transpose_secondary=12`（staff1 bass）；
  单谱表非 TAB 轨仍用 `header.clef_transpose`（`primary==secondary`，旧行为）。
- 每小节：staff0 → voice1（`beats`）、staff1 → voice2；各自独立 hammer/slur 投影与虚拟网格
  tie 前拍映射（`std::array<map,2> previous`），仍走虚拟 7 弦网格、notation-only
  （`flags2=0x02`、7 弦、fret36）。voice2 的 `Note.staff=1` 由 assemble 校验保证一致。
- 实调 key 解析改为遍历该轨所有 staves：同一轨两谱表的实调 key 也必须一致；缺失按原
  unknown 计数/占位语义；跨轨冲突/越界错误文案保留。
- 编码（`encode.cpp`）：measure body 写 voice1 beats → voice2 beats → lineBreak；空 voice2
  写出 `i32(0)`，与旧单谱表逐字节相同。stats/reserve 计 voice2。

### 2.3 golden 与测试

- PyGuitarPro 0.11 等价 golden：`build/tmp/t19d_verify/make_twostaff_golden.py` →
  `oracle_twostaff.gp5` **1732B，sha256 `08c32b7fb7bda4bb8c37cc4648361b351831ef6160cc129fdfd11439d62b1585`**；
  读回 keys clef 0/12、7 strings、fret36、tab=false、program4；Bass clef -12/12、4 strings、
  program33、tab=true；m1 voice beats/notes [4,3]/[2,1]、m2 [1,1]/[0,0]。
- C++ 测试：`gp5_multitrack_test.cpp` 新增 T25 golden（1732B/SHA、2 tracks/2 measures、
  无 lossy/warning、默认 target-only 仍只写 bass、单写 keys 允许）；错误测试把旧“2 staff 任意
  都拒”改为“上/下谱号不是 treble/bass → E_WRITE”；其余多轨/单轨/虚拟网格 golden 全保留。
- 结果：writers **31 cases / 417 assertions**（原 30/407）；skeleton **46 cases / 717
  assertions**（原 45/711）。

## 3. Hello page-01 仅 Keyboard + Bass e2e

命令（lead）：

```powershell
$rows='staff:vocal,staff:trumpet,staff:alto_sax,staff:trombone,staff:keys,staff:keys,staff:piano,staff:piano,staff:guitar,staff:bass,~staff:drums'
.\build\ninja\src\cli\aiaomr.exe run --input build\tmp\hello\page-01.png --out build\tmp\hello_keys_bass\p01 `
  --song hello --title Hello --artist "Furui Riho, knoak" --tempo 154 --tuning 28 33 38 43 `
  --class P --until write --rows $rows --write-tracks "keys,bass" --dump --json
```

- `exit=0`；输出 `build/tmp/hello_keys_bass/p01/hello.gp5` **1930B，sha256
  `00f8d76805d6822111d8ed34c8de4d30163b3ec529432b4b574110423955127a`**；readback
  `build/tmp/hello_keys_bass/readback.json`。
- PyGuitarPro 读回：
  - **keys**：clef `0/12`、7 虚拟弦 `[108,90,72,54,36,18,0]`、program4、notation-only；
    m1 voice1 2 beats/2 notes、voice2 1 rest；m2 voice1 4 beats/8 notes、voice2 1 rest；
    m3–m8 voice1 空、voice2 各 1 rest。
  - **Bass**：clef -12/12、4 弦 `[43,38,33,28]`、program33、TAB；m1–m8 各 1 beat 休止。
- writer 诊断：`lossy=true`：`empty_measure` 6 个小节、`duration_sum_mismatch` 4 个小节、
  `duration_gap` 4 个小节；warning 含 keys staff0 m1/m2 时值合计 1920 != 3840、bass m1
  1920 != 3840、keys m3–m8 空小节。
- 解读（必须保留）：
  - keys **m1/m2 有真实内容**（上谱表读出了 2 + 8 个音；下谱表为休止），结构/音高投影可写出；
  - keys m3–m8 原图是 `%` 一小节重复记号，measure/T17 当前不展开重复（输出为空小节），
    不是 writer 丢音；
  - Bass 在 page-01 本来就是休止行；m1 whole rest 被读成 1920 的既有残余仍在；
  - 因此这是**结构与双谱表写出可用**，不是 Hello 全页内容准确率通过；无 truth 对照。

## 4. 回归与门禁

- 8 套件：**354 cases / 16,459 assertions** 全过（common 4/25、recognition 27/310、
  purify 46/983、skeleton 46/717、measure 97/12,121、assemble 65/1,127、writers 31/417、
  cli 38/759；measure gallery 环境内存注意项同前，本轮一次通过）。
- truth **5/5**（kletka/night_dancer/old_man_and_sea/staff_gallery/hanabi，T20 修复后重跑）。
- p12 旋转页 e2e：exit0、20 measures、2 tracks、**2812B**（原 2813；非 truth，key_unknown16；
  p12 clefs keys=treble、bass=bass 正常）。
- target-only GP5 最终基线重跑：与 `cp3_gp5` **10/10 全部相同**
  （`build/tmp/t25_gp5/gp5_runs_summary.json`）。
- pytest **104 passed**；`make_expected.py --check`（T31 复核）；`check_layers`（默认+
  `--strict-submodules`）、`check_format`、`check_config_defaults`、`check_spec_counts`、
  `check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、
  `git diff --check` 全过；health **7/7**。
- C4：T20 修复无新阈值/constexpr；因源码注释变化重建 registry/md（473 条规则，sample_refs
  136→137；`new_or_changed=0`）；`--freeze` 只保持/下调预算；`docs/spec/calibration_registry.md`
  自动生成。px 新增 0。
- 文件档：`src/skeleton/tests/unit/treble_clef_test.cpp` 322 行 S→M
  （`tools/file_size_tiers.py`）；其余档位不变（project.cpp 仍在 M）。

## 5. 已知限制 / 未验证

1. **GP5 客户端大谱表显示未验**：PyGuitarPro 0.11 读回 clef 0/12 与两 voice 正常，但未在
   实际 Guitar Pro 5/其它渲染器打开验证“voice1→上谱表、voice2→下谱表”的归属；GP5 Note
   无 per-note staff 字段（T05 §5）。本实现假定 voice1/voice2 对应上/下谱表，属格式投影约定。
2. **双谱表仅限上 treble + 下 bass 的非 TAB 轨**；TAB 双谱表、>2 staff、其它谱号/双 treble
   显式 `E_WRITE`。每谱表仅 1 voice；单谱表内多 voice 仍未支持。
3. **Hello 内容缺口**：m3–m8 `%` 一小节重复不展开；m1/m2 时值合计 1920 != 3840 与 Bass m1
   whole rest 1920 为 T16/T17 既有问题；guitar treble-8 仍被 T20 判 bass（本轮未修）。
4. **T20 存量回退值**：`kFallbackClefMinHeightDeg=3.0` 仍源自 p12 system4 真实页观察
   （非合成分布；见 T20 §2/T24）；本轮未调整，不新增魔法参数。高谱号带在每次 F 结果后
   复核，理论上真实 bass 若被 treble 模板误高分可能被误覆盖；truth 5/5、p12、Hello 的
   bass 行均保持 bass，未做大样本真实页 measured。
5. **worktree 其它已知缺口保持**：p7/p8 整页来源未定位（不写“原件缺失”）；plan_b guitar
   目标冲突；T21 go_go residual 27；非目标真实页准确率无 truth；`manifest.write_tracks`
   发射未接线等。

## 6. 变更文件与净行数

- 生产：`src/skeleton/meta/meta.cpp`（+4/−3）、`src/writers/gp5/project.cpp`（+67/−38）、
  `project.hpp`（+3）、`encode.cpp`（+12/−3）、`validate_format.cpp`（+12/−2）→
  **净 +52 行（+98/−46）**，无新阈值、无 px 判定、无 schema 变更。
- 测试：`treble_clef_test.cpp`（+31，S→M）、`gp5_multitrack_test.cpp`（+28）、
  `multitrack_fixtures.hpp`（+50）、`gp5_multitrack_error_test.cpp`（改 1 SECTION）。
- 工具/生成物：`tools/file_size_tiers.py`、`tools/calibration_registry.json`、
  `docs/spec/calibration_registry.md`。
- 证据：`build/tmp/hello_keys_bass/*`、`build/tmp/t19d_verify/make_twostaff_golden.py` +
  `oracle_twostaff.gp5`、`build/tmp/t25_gp5/*`、`build/tmp/t25_p12/*`。
