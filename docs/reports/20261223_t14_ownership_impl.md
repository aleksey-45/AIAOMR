# T14 行归属/切割产品实现（ownership + shared barline，2026-12-23）

状态：**T14 产品代码完成，purify 测试全绿**（lead 构建运行 `purify_tests.exe`：
**46 cases / 983 assertions exit 0**）。Hello-01 e2e 已由 lead 初步跑通并发现下述勘误；
p12/parade 实页 notes 与 T16 目标行验收待 T16/T02 编译后由 lead 执行；本报告不把未跑的
端到端写成已通过。
**2026-12-23 勘误（Hello-01 e2e 后）**：T14 的 `shared_barlines` 未排除 header 区竖笔，
把 4/4 拍号竖线（scaled x=513）误列为 shared bar；T15 按 `max(row.header_right)=541`
过滤后 Hello-01 为 **8 measures**（不是 9；详见 §4 勘误）。T14 ownership GO 不变；
grid/barline 检测的 header-zone 排除是待补项。

相关实验与结论：[T14E ownership 实验](20261223_t14e_ownership_result.md)。
设计采用 T14E 的 **O（组件级 per-row owned ink + 共享结构单列）**，不做 x-dependent seam 主路径。

## 1. 交付文件与接口

新增（T14 scope）：

- `src/purify/crop/row_ownership.hpp` / `row_ownership.cpp`（X 档，1,237 行）：纯内部算法，
  `compute_row_cut(image, gray, dark_cut, system, RowCutResult&)`。
- `src/purify/system/cut.hpp` / `cut.cpp`（S 档，101 行）：`cut_row_ownership(PurifiedPage&)`，
  ownership 计算、crop 回填、kDrop 移除、mark_rows 重映射。
- `src/purify/tests/unit/row_ownership_cut_test.cpp`（M 档，320 行）：3 个 CASE。
- `src/purify/system/apply.cpp`（+11 行，仍 S 档 259 行）：批量路径在 restack 与编号**之后**逐页调用
  `cut_row_ownership`；流式 append 路径在 `detect_page_systems` 之后调用（`detect_systems=false` 与
  restack 错误路径不调用）。
- `tools/file_size_tiers.py`：登记 `row_ownership.cpp`（X）、`system/cut.cpp`（S）、
  `row_ownership_cut_test.cpp`（M）；`row_ownership.hpp` / `cut.hpp` 与同名 cpp 成对，按规则不单列。

公共 API（additive；由 purify-bands 添加，T14 消费）：

```cpp
struct RowCrop {
    common::Rect box;              // 净化页坐标；image 尺寸 == box；T14: x=0,w=page.width
    common::Image image;           // RGB；own ink + shared 切片 + 本行 staff/TAB 线；他行/装饰白
    std::vector<float> lines;      // 本行线位 y，相对 image 左上角
};
struct RowLine { ... std::optional<RowCrop> crop; };   // nullopt = legacy/未计算
struct ScoreSystem { ... std::vector<int> shared_barlines; }; // 净化页 x，升序，内部小节线
```

## 2. 产品语义（T14 → T15/T16 契约）

1. **只对 multi-staff system 计算**：`ScoreSystem.rows` 中 `kind=staff` 且 `lines>=2` 的行 ≥2
   （含 kDrop 行，kDrop 参与布局/归属）。legacy 1 staff(+TAB) 页在 `cut_row_ownership` 入口直接
   返回（不转灰度、不算 Otsu、不写 crop/shared），行为与旧路径一致。
2. **kDrop 行**：参与几何/归属/共享结构计算，然后从 `ScoreSystem.rows` 删除（所有 system 都删除；
   legacy 中若有 kDrop 也删除）；kept 行顺序、`lines`（净化页坐标）、instrument/track/target/
   transpose_semitones 原样保留；`mark_rows` 按删除后的 kept 下标重映射（kNumber 行保留）。
   **kNumber 行（mark_rows）保持无 crop**：它不是音乐行（无线位），其 ink 属 decoration；
   T14 的保证是“multi-staff 下每个 kept **staff/TAB** 行都有 crop”。T15 需把 kNumber 排除在
   `all_cropped`/行切分/空白 split 之外（row-cli 已确认按此修；否则 `lines.back()` 对空 lines
   有 UB）。legacy 1 staff(+TAB) 的 crop 保证为 nullopt。
3. **RowCrop**：`box={x=0, y=y0, width=page.width, height=y1-y0}`（band.x=0/band.width=page.width），
   y0/y1 为本行 authoritative 垂直范围：本行 owned/shared 分量 bbox ∪ 本行 staff/TAB 线位
   ±线带 ∪ 共享小节线切片，外扩 1–2 px，clamp 到 system band。`image` 尺寸 == box，白色 (255)
   填充；只拷入：本行 staff/TAB 线像素、本行覆盖的共享小节线切片、归属本行的分量像素、
   归属为 shared 且 touch 本行的分量像素。`crop.lines = rows[i].lines - box.y`。
   **不裁 header/signature 列**：clef/key/time 由归属规则归入本行/共享；skeleton 的
   `header_cut.row_cut_x` / `signature_row_cut` 仍在页 x 上生效。
4. **shared_barlines**：本 system 共享竖线候选 x 中心（升序）；最左 system 起始线/brace 仍进入
   共享 mask（不进任何行的 owned），但不进该列表。p12 左侧 brace 即按此规则被 mask 排除出 grid。
   **已知假阳（Hello-01）**：T14 当前未排除 header 区（clef/key/time）竖笔；4/4 拍号竖线
   （native x≈413–417，deskew 后 scaled x=513，贯穿全部 11 行）满足“贯穿全部行”判据而被列入。
   它不是小节线；T15 用 `max(row.header_right)` 过滤 `shared x <= header_right`（Hello-01=541）
   后恢复 8 measures。T14 侧后续应把 header-zone 排除做进 shared 输出（或在 API 文档明确
   列表仍需 header filter）；当前产品由 T15 过滤。
5. 未决 gap ink 不丢：兜底为 adjacent 两行 shared（`RowCutResult.unresolved_components` 仅内部
   诊断；T14 未新增 warning 码、未改 dump JSON）。

## 3. 算法（C++ 实现）

1. 行几何：收集 staff/TAB 行（含 kDrop；kNumber 无几何不参与），行距 `deg = (last-first)/(n-1)`，
   系统 `deg` = 各行 deg 中位数（下限 4）。
2. 二值墨迹：整页灰度 Otsu 阈值（`cut=max(1,otsu)`），band-local。
3. **线掩码（run-based）**：线带 half = `round(0.16*deg)`；线带内长横 run（≥`max(8,3*deg)` px）才
   记为线像素并记 owner row。**不整行擦除**，跨线符头/符干主体保留；线像素仍进本行 crop。
4. **共享小节线**：列扫描 band；竖 run 桥接 ≤1 px 断点；只有 **run 横跨整行谱带**
   （`run.first <= row.top + margin && run.second >= row.bottom - margin`，`margin=max(2,round(0.2*row_deg))`）
   才算覆盖该行；同一 x 的 runs 覆盖全部 staff/TAB 行 → bar hit；hit 列按 gap≤3 聚 cluster，
   run 端点差≤6 合并（保留覆盖行集合）。修掉了早期“线带 1 px run 误覆盖整行 → 所有列成 bar”
   的假阳性（该 bug 同时导致 tight-gap 页低音符被 bar_mask 吞掉与 kDrop 页假 bar 列表）。
   bar mask 为 x∈[x0,x1]、y∈run±1 px。**限制**：判据只看竖 run 是否贯穿全部行与是否在
   content 左缘外，不区分 header 区的拍号/谱号/调号竖笔与真正小节线；Hello-01 的 4/4 竖笔
   （scaled x=513）因此成为假阳（T14E native rowlib 因页面倾斜未检到，实验未暴露）。
   后续 T14 follow-up：用 `header_right`/header zone 排除（或仅在 T15 过滤，当前采用后者）。
5. **分量**：`sym = dark − line_owner − bar_mask`；8-连通 CC，area<3 px 当噪声不参与。
   逐分量算：bbox/质心/core[r]/thick_core[r]（3×3 全 sym 的厚墨）、ledger 行、arc 特征、
   `glyph_like`。
6. **归属 passes**（按 T14E oracle 移植/简化，去掉 role 名称，用特征）：
   - pass0 文本：gap 内 `glyph_like` 候选按 cy 聚基线带（tol 0.70 deg）→ 带内 ≥6 glyph 且存在
     ≥3 连链 → 整带 text/decoration，并吸收邻近单字（x span±2.6 deg、|cy|≤0.85 deg）与
     连字符/延音线（h≤max(4,0.45 deg)、w≥0.6 deg、x span±0.5 deg、|cy|≤0.9 deg）。
   - pass1 行锚定：任一 core 像素→该行；多行 core→thick 多数（≥6 且 ≥0.72）否则 shared touch
     这些行；无 core→above/below 首末行（gap≤0.45 deg 或 ledger 残差）或 gap 单侧触带
     （≤0.45 deg），双侧触带按近带像素多者。
   - pass1b/2/2b：纯 ledger 按 1..6 个 staff space 残差≤0.16 归上行/下行（唯一侧），打平者
     留给 pass2b；无 stem 的 detached compact notehead（thick≥22、w≤2.1 deg、h≤2.8 deg）
     借近邻锚（x 重叠 pad 0.4 deg、竖向≤2.4 deg）。
   - pass3 arc（tie/slur/tuplet）：迭代最多 5 轮，按最近 notehead 锚（x pad 0.25 deg、竖向
     ≤3.2 deg）；单 owner→该行，多 owner→shared touch；无候选时 above/below 归首末行。
   - pass4：残纯 ledger 近邻；above/below 未锚→decoration；小 articulation（点/短横）→近邻锚；
     非 glyph 近邻锚；近侧 gap（≤0.8 deg 且更近侧）；gap 文本/横线→decoration；其余兜底 shared。
   - 所有装饰（lyrics/chords/力度/小节号等）不进任何行 crop。
7. **crop 输出**：只给 kept staff/TAB 行建 RGB 图（宽=页宽，高=本行范围）；kDrop/ kNumber 无 crop。

容差系数来源：T14E oracle 的审计系数（6 实页 + 48 条人工覆盖）；T14 C++ 直接移植，未重新校准。
**C4 状态：derived/uncalibrated（T31/T24 统一登记）；不是 measured 结论。**
px 用量仅机械量：线 run 最小长 3 deg、bar cluster gap ≤3 px、run 端点合并 ≤6 px、断点桥接
≤1 px、crop 外扩 1–2 px、CC 噪声面积 3 px、竖 run 覆盖 margin≥2 px；`check_px_thresholds --strict`
当前 **PASS 0 failures**（既有 73 entries 口径）。

## 4. 验证

- **lead 构建**：purify 测试 **46 cases / 983 assertions exit 0**（含 T13 全部 + T14 新 3 CASE）。
- T14 新测试（合成页，`row_ownership_cut_test.cpp`）：
  1. **tight 2-staff gap**：A low note（notehead y64..74 低于 A 底 60、stem 触 A）、B high note
     （y76..119 高于 B 顶 120、stem 触 B），中间仅 1 行白（模拟 p3 紧缝）；断言两行 crop 均有
     crop、A 低音/ B 高音在各自 crop 为墨、互不在对方 crop、6-glyph 歌词带在两 crop 均为白、
     共享小节线 150（连续 run）/190（分 run）在各自行带内保留、本行 staff 线保留、`crop.lines`
     相对 box、row lines 仍页坐标、`shared_barlines=={150,190}`；两行 track 元数据保留。
  2. **kDrop 参与后移除**：3 staff 行（中间 kDrop）+ kNumber 行；断言 rows 变 [A, number, B]，
     kept 顺序/ metadata（instrument/track/target/transpose）/lines 保留，`mark_rows {2}→{1}`，
     kDrop 行上的 note 不进 A/B crop（且不在其 box 范围），A/B 自身 note 保留，shared_barlines 空。
  3. **legacy 1 staff+TAB**：rows/lines 不变、crop 均 nullopt、shared_barlines 空；variant 中
     TAB 为 kDrop 时仍移除 kDrop、staff 保留且无 crop。
- 静态：新 5 文件 + apply.cpp `clang-format --dry-run --Werror` exit 0；
  `check_px_thresholds.py --strict` PASS。`check_layers.py --strict-submodules` 当前因
  **他任务未登记文件** `src/measure/tests/unit/test_glyph_match.cpp` 报 1 错（不在 T14 scope）；
  `check_calibration_registry.py --strict-evidence` 因既有 registry 字面量
  `'kStaffLineCount + 1'` int() 解析错误 exit1（非 T14 引入）。T24/T31 统一处理。
- lead 构建修复记录：`RowG&` 循环（C3490）由 lead 修正；`erase_dropped_rows` 无 kDrop 时提前
  move 未回写由 lead 修正（已保留）；barline 假阳性与 tight-gap note 丢失由本作者用
  `run_covers_row` 全行带覆盖判据修复（Python 复算：tight 页 bars={150,190}，kDrop 页空）。
- **Hello-01 CLI e2e（2026-12-23，lead 构建；勘误）**：
  - 初跑：skeleton `no_barlines: fewer than two consistent barlines`，1 measure。根因：T14
    `shared_barlines` 未被消费；skeleton 多 staff 整带 bar 扫描只见起始线（内部小节线是逐行
    run，整带 coverage 不足），T15 接入 shared 后得到多框。
  - **勘误**：T14 产品在 deskew 后 Hello-01 页检出的 x=513 是 **4/4 拍号竖笔（native
    x≈413–417）**，不是小节线；`measure_1` 是 header-only，`measure_2` 从 4/4 中段开始，
    真首小节线是 x=730。T14E 的 bars=9 = 起始 + 8 内部 = **8 measures**（不是 9）；
    product shared 列表 9 条 = 8 真内部 + 1 拍号假阳。
  - 修正路径：T15 用 `max(row.header_right)=541` 过滤 `shared x <= 541`，Hello-01 应为
    **8 measures**（start + 8 interior 共 9 界；x=513/拍号不影响）；T14 代码不因此改，
    header-zone 排除作为 T14 后续改进（或在 T15 保持过滤）。T14E grid 63/63 是 presence-only，
    不惩罚假阳（见 T14E §4 勘误）。目标 row10（bass）为整拍休止；crop/休止读取属 T16/后续验收。
    row-cli 已在 `src/skeleton/api/system_plan.cpp:127-142` 实现 header filter（`x > max_header_right`，
    且 header 检测先于 boxes）；重建后 Hello-01 应 8 measures（本报告成文时 21:23 构建仍是过滤前
    的 9 boxes 版本，以重建后 e2e 为准）。

## 5. 限制 / 未验证（如实）

- **C++ 实页指标未测**：T14E 的 6 页数字（O own_loss/foreign/nonmusic=0 等）是 Python 原型 +
  参考标签结果；T14 C++ 在 Hello 22 页 / p12 / parade 的真实归属准确率、损失、crop 视觉、
  `unresolved_components`、runtime/内存均**未测**。C++ 规则为移植并改动（run-based 线掩码、
  整行带 bar 覆盖、无 role 命名），不能把 T14E 数字当 C++ measured。
- **端到端部分已跑**：Hello-01 e2e 已跑（见 §4 勘误：shared 接入后修复 `no_barlines`，
  T15 header filter 后 8 measures）；p12/parade/p7/p8 notes 回归、小节网格与 T16 目标行读取
  仍待 lead 在 T16/T02 编译后执行；本报告不声称 notes 不回归。
- kept kNumber 行无 crop 属契约而非缺陷；T15 正改为排除 kNumber（lead/row-cli 已确认，不改 T14）。
- p3/p7/p8 无整页；2 px 紧缝仅合成测试（非真实 p3）；真实跨谱表符干/梁/连音线样本未出现
  （仅 hello-03 一个跨行弧候选），shared cross-row 分量的行为未用真实页验证。
- **header-zone 假阳（已证实 Hello-01）**：T14 shared 检测仅按“竖 run 贯穿全部行 + 不在最左
  起始/brace”过滤，未区分拍号/谱号/调号竖笔；Hello-01 的 4/4 竖笔（scaled x=513）被误列
  shared，T15 header_right 过滤恢复 8 measures。p12 左侧 brace/clef/key/time 与 4 systems 的
  bar 列表尚未在真实 p12 e2e 上确认；需同用 header filter，若旧 runs 在首个 shared 左侧有
  多个 run（brace+start）还需合并/丢弃多余。
- 性能：multi-staff 页额外整页灰度 + Otsu + 逐行 crop 图；legacy 页已早退不付此成本。C++ 内存/
  时间未 benchmark；T14E Python 4–59 ms/页（O）不能当 C++ 预算。
- 未新增 warning/JSON 字段：unresolved 兜底只内部计数；crop/shared_barlines 未进 dump/review
  （T31 如需可加）。装饰误判为行或少见跨行 shared 会表现为 crop 带入/重叠，当前无实页证据。

## 6. 复跑

- 构建与测试由 lead 执行；本作者未构建（`purify_tests.exe` 46 cases/983 assertions exit0）。
- 单元测试源：`src/purify/tests/unit/row_ownership_cut_test.cpp`（CASE 标题以 `T14 cut:` 开头）。
- T14E 可复跑证据仍在 `build/tmp/ownership_exp/`（Python 原型，仅作实验参考）。
