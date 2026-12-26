# v0.5.1 性能优化（二）：staff 内存快照、cross-measure 灰度拼接、staff 临时工作区（2026-12-27）

对象：`HEAD daeb1396`（本轮开始前）。基线 exe `build/tmp/perf_base_exe/aiaomr.exe`
SHA-256 `5AE60A72…1B31E4`；优化后 exe `build/ninja/src/cli/aiaomr.exe`
SHA-256 `73CD2298…408020`。Windows，20 逻辑 CPU / 32 GiB；全量 A/B 用 `--until measure
--jobs 4 --no-deterministic`（`build/tmp/perf_run.py`，psutil 50 ms 采样进程树 RSS）。
所有生成物在 `build/tmp/`，不入库；没有改阈值、判定、truth 或输出格式。

## 0. 结论摘要

- **内存（最大收益）**：34 单元全量 A/B（jobs=4，2 reps 交替）单进程峰值 RSS
  **3734.5 → 2765.6 MiB（−25.9%，−969 MiB）**；进程树峰值 **7928.9 → 6424.3 MiB（−19.0%）**。
  plan_b（keep=false 口径，旧报告 1959 的口径）：staff 峰值 **1947.0 → 1374.0 MiB（−29.4%）**，
  staff−skeleton 从 **+722.7 → +180.7 MiB**；keep=true（assessment/review 口径）：
  staff **2999.4 → 2409.2 MiB（−19.7%）**，staff−skeleton **+623.1 → +33.3 MiB**；
  `--until measure` 不再抬高水位。
- **时间（小幅正收益）**：全量 wall 均值 **127.3 → 123.8 s（−2.8%）**、CPU **1266 → 1231 s（−2.8%）**；
  分阶段合计：staff **45.1 → 40.5 s（−10.3%）**、measure **68.9 → 66.1 s（−4.1%）**、
  rests 桶 **41.1 → 39.8 s（−3.3%）**；其余桶差异在噪声内。
  cross-measure 微基准：单线程 **−28.3%**、8 线程 **−10.4%**、峰值 **−34 MB**。
- **行为不变**：34 单元、715 个 review/json/PNG 文件 sha 全同（仅 4 个汇总文件因耗时/并行完成顺序不同）；
  plan_b `--until staff` out 712 文件仅 `dump/purify/report.json` 的 duration_ms 不同。
- **测试/门禁**：measure **12733 assertions / 126 cases**、skeleton **6172/72** 全过；
  format / layers(+strict) / calibration `--strict-evidence` / px / spec / config / units / diff-check 全过。

## 1. 改了什么

### 1.1 staff 阶段：去掉整格 `MeasureInput` 快照全量常驻（主收益）

原因：`read_staff_cells`（`src/measure/api/cells.cpp`）与 `read_measure_rows`
（`src/measure/api/row_cells.cpp`）先把全部小节用 `skeleton::measure_crop_input` 建
`vector<MeasureInput>` 并常驻（每格深拷 image/staff_image/tab_image/slide_margin_left/right
共 5 图；plan_b 560MB+）。改为：

- `src/measure/internal/row_frame.hpp` 新增 `staff_crop_input(crop)`：只复制 staff 读取
  路径消费的字段（index/deg/staff_lines/tab_lines/glyph_exclusions/rows）与必要图：
  legacy 单行按 `staff_image → staff_local_box 现裁 → image` 三态预裁；多行时仅当可读
  staff 行缺 `row.image` 才复制父图 image。另加 `row_subcrop_parent(crop,row)`。
- `cells.cpp`：逐格在 worker 内建 staff 轻量投影、用完即弃；相邻对补检不再喂全量 crops，
  每对在 worker 内现建左右两格投影 + `parallel_for_cells(count-1)` 按对并行（各对只写
  右格 connectors，与原串行等价）。
- `row_cells.cpp`：同样去掉常驻 crops；per-key 跨小节补检去掉 `row_crops(count)` 全量行图
  副本，按对现建行子裁片；`neighbors` 仍全量（只含几何，很轻）。

### 1.2 cross-measure：先转灰再拼接

`src/measure/staff/cross_measure.cpp`：`concat_staff`（RGB `common::Image` → `to_gray`）
改为 `concat_gray`（左右各自 `to_gray` 后灰度拼接，dy/top_pad/right_top/白底/尺寸与旧式一致）；
`gray_staff` 让 staff_input 的 RGB scratch 转灰后即释放；gray/ink 出完 `clean_staff_marks`
即释放。`test_cross_measure.cpp` 增加 dy=±10、左右高低差、`staff_image={}` 走 local_box
现裁 等 4 组回归。

### 1.3 staff 临时工作区/克隆/拷贝（内存为主）

- `symbols/{staff_symbols,ink,stems_marks}.cpp`、`symbols/internal.hpp`：`StaffInk` 改
  `StaffInk&` 并在最后使用点 release（ink_rich 符干后、ink_float 横梁后、dot_glyph_ink +
  accidental_glyphs 记号/附点后、line_mask clean 后、ink_full 滑线后、ring_exemption
  符头扫描后）；`ring_exemption` 仅在有临时记号字形时分配。
- `marks/accidental_scan.*`：`find_accidental_glyphs` 借用 `glyph_ink` 就地擦、返回前恢复，
  去掉每格整帧 clone。
- `rest/rests.cpp`：legacy 偏移时 `symbols_scratch` 只拷 noteheads/stems/beams/accidentals；
  `rest/rest_template.cpp`：`std::move(ink_rich)` 就地擦去整帧 clone；`gray` 在 find_components
  后释放。
- `symbols/staff_symbols.cpp`：`read_staff_symbol_row` 不再走 `make_row_subcrop` 整行 RGB
  深拷，改 `row_input` 引用 + 内部 image_override。
- `head/scan.cpp`：和弦重核 exemption 惰性分配一次复用（幂等）。测试调用点同步
  （`test_accidental_blsme.cpp`）。

## 2. A/B 数字

### 2.1 全量（34 单元，jobs=4，no-deterministic，交替 base/new ×2）

| run | wall_s | cpu_s | 进程树峰值 MiB | 单进程峰值 MiB |
|---|---|---|---|---|
| base1 | 131.52 | 1289.2 | 7894.5 | 3737.1 |
| new1 | 125.97 | 1224.5 | 6407.4 | 2762.6 |
| base2 | 122.98 | 1243.7 | 7963.3 | 3731.9 |
| new2 | 121.54 | 1237.8 | 6441.2 | 2768.5 |

分阶段合计（两 rep 均值，s）：staff 45.1→40.5（−10.3%）、measure 68.9→66.1（−4.1%）、
rests 41.1→39.8（−3.3%）、measure_audit 49.2→46.6（−5.3%）、skeleton 69.0→66.2（−4.1%，
未改代码，噪声/抖动）、purify 35.7→33.6、decode 28.0→27.0、dump 175.0→169.1、total
410.9→392.3（−4.5%）。逐单元 staff 降幅前列：rosen 2.95→2.44、doukoukai 2.09→1.66、
plan_b 3.16→2.81、fire_bird 1.46→1.10、black_shout 1.47→1.12、eternal_flame 1.60→1.28。

### 2.2 单单元峰值 RSS（direct exe；staff-mem 实测）

| 口径/单元 | base | new | Δ |
|---|---|---|---|
| plan_b `--until staff` keep=false | 1947.0 MiB | 1374.0 MiB | −573.0（−29.4%） |
| plan_b `--until staff` keep=true | 2999.4 MiB | 2409.2 MiB | −590.2（−19.7%） |
| plan_b `--until skeleton` keep=false | 1224.3 | 1193.3 | 噪声 |
| go_go_maniac `--until staff` keep=false | 1189.4 | 861.5 | −327.9（−27.6%） |
| viii_get_together `--until write` keep=true | 455.0 | 359.3 | −95.7（−21.0%） |

### 2.3 微基准

- cross-measure（合成 48 对 1200×420 格，每 iter 48 条跨格弧）：单线程 5 轮 median
  1803.4→1292.7 ms（−28.3%）；8 线程 12 轮 median 697.4→625.2 ms（−10.4%）；
  峰值 159.3→125.1 MB（−34.2 MB，含 73.5 MB 固定测试图）。
- rests 路径（6 单元 `--until measure` 交替 2 reps）：`measure_rests_sum`
  26282.4→24979.2 ms（−5.0%）；measure 总桶 −2.9%。
- staff-mem 7 单元 `--until staff` 直接 A/B：staff 6964→6454 ms（−7.3%，含 task-1/2），
  peak −27.6%。

## 3. 等价性验证

- 全量 34 单元：`build/tmp/perf_base2/review` vs `build/tmp/task3/new_run/review` 715 文件
  sha 相同（4 个汇总 index/report 因耗时/顺序不同）；34/34 status 一致。
- plan_b `--until staff`（keep=true/keep=false）、parade（rows=2）、viii_get_together（rows=1+multi-rest）、
  go_go_maniac（混合 rows）、night_dancer/ishizue_no_kakan/black_shout（跨小节弧）：
  out/review 除 `purify/report.json` 的 duration_ms 外逐字节相同，events/stdout/stderr 相同。
- 测试：measure 12733/126、skeleton 6172/72；gates 7/7（format/layers/calibration/px/spec/config/units）
  + diff-check。C4 registry 仅行号引用变化（已重建，无阈值/证据变化）。

## 4. 评估过但没做（供下一轮）

1. **颜色量化/灰度化**：P 页 chroma>0 像素仅 1.5%（doukoukai 页 1739 色），V 页 85% 但
   chroma>8 仅 2.5–2.9%（低色度 tint 是 purify 颜色证据）。取整到粗色阶只减 PNG 熵、不减
   内存；真要省需 RGB→1 字节/像素（灰度或调色板）。skeleton 的 `ui_barline` 需要
   `channels>=3` 颜色证据、audit 也处理 3ch → 不能全局灰度化；可考虑「skeleton→measure 裁片
   存灰度」或「页图 gray + 单独 colour mask」，属改 `common::Image` 语义的另一轮。
2. **measure 阶段 `measure_crop_input` 逐格复制 5 图**：逐线程 transient，plan_b ≈5MB/格×8
   线程 ≈40MB 上限；实测 measure 仅比 staff 高 9–10MB；measure 三个 reader 几乎用全部图 → 不做。
3. `rows_by_cell[target].symbols = stage.symbols[index]` 镜像（plan_b StaffSymbols 全程
   2–4MB，<0.2% 峰值）→ 不做。
4. staff 内剩余：`slide_lines`/`connector_scan` 的 content-bbox CC（收益中等偏小）；
   `rest_dots` 每格重算纯谱线 mask+整帧 clone+整格 CC；`head/scan.cpp` coarse 路径未用
   `response_buf/mask_buf`；去未用 centroids 需自写 CC（OpenCV `noArray()` 会抛）；
   `make_row_subcrop` 仍给 row_cells.cpp:145 深拷行图；两张整格 clone（clean_staff_marks、
   slide_scan）为字节等价保留。
5. skeleton 下一档热点见 `20261226_perf_optimization.md` §6（timesig/printed/header_cut）；
   本轮未动 skeleton。
