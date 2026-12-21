# purify 性能优化 + 无用测试清理计划（2026-12-21）

状态：P1–P4 与无用测试清理已执行（2026-12-22）；P5 条件项未触发（目标已达成）。范围：`src/purify/**`、`include/aiaomr/purify/**`
（预期不改公开 API），以及下列测试清理。
当前工作区有并行改动（measure/writers 等），本计划不碰、不回滚这些文件；每次提交只带本计划的改动。

## 代码行数预期

- P1 删掉自写 `upscale_bilinear` 并改用现有 `cv::resize`，预计生产净减约 15–30 行。
- P2–P4 以缓存/改写为主，生产行数仍可能净增；以 `git diff --stat` 为准。
- 测试清理预计净减约 100–140 行测试代码；总行数预计下降。

## 验收标准

1. **行为边界**：
   - **P1 是唯一已确认的行为变化**：V/S 缩放改用 OpenCV `cv::resize`，像素、下游 systems/warnings 与
     产物可能变；不要求与旧基线逐字节一致，但需记录并确认差异可接受。
   - P2–P5 相对 P1 后新基线逐字节一致（仅忽略 `purify/report.json.duration_ms` 与 CLI 计时）；不改阈值、
     判定顺序、警告文案、systems 字段或公开 API。
2. **性能目标**（同机、Release、`--until purify --dump --dump-level json --no-review --json`）：
   - yuai / stay 的 `scale_resample` 从 1465 / 1858 ms 降到各 ≤400 / ≤500 ms（至少 −65%）；
   - 其余命中路径（V 的 prepare/stitch、P 的整页扫描）每项净收益 ≥20%；无收益就回滚，不凑改动；
   - 整层目标：yuai 4.6 s → ≤3.0 s，stay 5.2 s → ≤3.4 s；其他用例记录前后值，除计时抖动外不得回归。
3. **测试只减不增**：删除高置信度低价值 CASE/断言（见下），保留真实 bug 回归和用户可见契约；
   不为优化新增锁定实现细节的测试。
4. **门禁**：7 个 C++ `*_tests.exe`、pytest、health 7/7、`check_layers`（默认+strict）、`check_format`、
   `check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、
   `check_calibration_registry --strict-evidence`、`git diff --check` 全过。

## P0 基线（先做）

- 用现有 Release CLI（先加载 VS 环境再 `cmake --build build/ninja --target aiaomr`）记录 11 单元 purify
  各分段耗时、整体 `timings_ms`，并保留 `build/tmp/` 下基线 dump，执行时重测。
- 记录当前各测试 exe 的 cases/assertions 与 pytest 数量；不要相信文档里的历史计数。
- P0 留的是 P1 前的旧基线；P1 完成后重新冻结 11 单元新基线，供 P2 起做 A/B。
- P2 起的 A/B 比较规则：只忽略 `purify/report.json` 的 `duration_ms`（以及 CLI stdout 的计时字段），
  其他文件完全字节一致。每次改完立即比较，不等最后。

## P1 V 低 DPI 缩放：改用现有 cv::resize（已确认行为变化）

文件：`src/purify/api.cpp`（输入降采样和 V/S 尺度归一化共用）。

- **删除** `upscale_bilinear`；三个调用点（帧输入降采样、V/S 尺度缩放、`purify_append` 的输入降采样）
  改为复用 `internal/image_ops.hpp` 的 `detail::resize_rgb`（内部封装 `cv::resize`，缩小 `INTER_AREA`、
  放大 `INTER_LINEAR`）。
- 目标宽高仍按原来的 `max(1, lround(input * scale))` 计算；`input_scale_events`、缩放判定条件、`scale`
  数值和调用顺序不变。不保留自写双线性、不加 fallback。
- 这是已确认的行为变化：不要求与旧基线逐字节一致，不做等价预计算双线性。
- 验收：构建通过；11 单元 `--until purify` 均 exit 0；记录 purify ms、pages/systems 数、警告摘要及图像
  尺寸/像素差异，核对无明显页或 system 丢失；yuai/stay 的 `scale_resample` 目标 ≤400/≤500 ms；完成后
  重新冻结 P1 后的 11 单元基线，后续步骤都用它做 A/B。

## P2 V 系统带匹配：缓存重复的预处理与完整度

文件：`src/purify/stitch/system/sequence.cpp`、`seam_dedupe.cpp`、`band_metrics.cpp`、`system_internal.hpp`
及必要的内部头（均为 purify 内部）。

- 每个 band 的匹配输入只算一次并随 `FrameBands`/`OrderedStitchContext` 缓存：160 列原始样本、平滑后
  样本；`band_completeness` 按 `(frame, band)` 在 build/dedupe 间共用，避免列扫描/区间墨迹反复算。
- `match_row_bands` 直接消费缓存，不再每次 `smooth_row_sample` + `column_sample`；去掉内部
  `a_local/b_local` 的 `SystemBand` 整对象拷贝（只改局部坐标视图）。阈值、13 个行偏移、NCC 公式和
  tie-break 一律不改。
- 验收：相对 P1 后基线 dump 一致；tenshi/yuai/stay 的 `build_band_sequence + dedupe_band_sequence` 合计至少 −40%；
  少于 3 帧或单帧无重复的路径也不回归。

## P3 V 逐帧清理：少拷贝、少重复扫描

文件：`src/purify/video/frame_prepare.cpp`、`ui_trim.cpp`、`frame_cleanup.cpp`、`mask/ui.cpp`（必要时
`crop/content_box.cpp`）。

- 先临时插桩确认 `clean_frame_ui` 内各子段占比，再只动排名前 2–3 的重复工作：对已拥有的帧原地
  whiten/tint，去掉 `whiten_masked` 的整帧副本；`detect_ui_mask` 的行/列统计改为一遍行主序累计，
  去掉列遍历的缓存不友好访问；同一帧的灰度/缩小结果在内容框与墨迹边界间复用。
- 每次只合并**语义完全相同**的遍历，不改 `content_margin`、窗口尺寸、阈值和裁剪顺序。
- 验收：相对 P1 后基线 dump 一致；17 帧 tenshi 的 `prepare_frames` 至少 −25%（目标 −35%）；单帧 hanabi 不回归。

## P4 P 类：行投影/几何扫描降本

文件：`src/purify/system/detect/line_scan.cpp`、`system/detect.cpp`、`p_flow.cpp`、`deskew/estimate.cpp`、
`crop/content_box.cpp`（按测量选择，不铺开重写）。

- 优先把整页热循环改成行指针+简单整数运算（`GrayImage::at` 的每次索引乘法改按行访问），复用
  `measure_page_geometry` / `find_content_box` 已有的缩小图或直方图；候选 1–2 处，逐项验证。
- 不动多阈值顺序、半尺寸重试、角度搜索步长与任何 px/deg 门槛；若需要改算法参数，出计划不做。
- 验收：相对 P1 后基线 dump 一致；kletka/night_dancer/staff_gallery 的 purify 至少 −20%，否则回滚单项。

## P5（条件项）跨页/跨帧并行

只有 P1–P4 后仍不达整层目标才做，单独提交：只并行彼此独立的逐帧 prepare/extract 或 P 多页；输出顺序
固定、结果相对 P1 后基线逐字节一致；不引入通用线程池/新抽象，不与 measure 的线程池叠加做无依据调参。
无 ≥15% 实测收益就不做。

## 无用测试清理（性能提交之后再单独提交）

准则按 AGENTS §2.1：常量/默认值表、实现细节、测试 oracle 自检、健康门禁已覆盖的表驱动扫描，删除优先于
保留；有真实 bug 回归或用户可见契约的测试保留并注明。

| 位置 | 删除动作 | 理由 / 保留什么 |
|---|---|---|
| `src/recognition/tests/api/dump_test.cpp` | 删 CASE `dump is byte deterministic for the same input` | 同一确定性 JSON 写两次相等，锁序列化库；前一个 CASE 已校验完整 JSON 内容 |
| `src/cli/tests/api/config_schema_test.cpp` | 删 CASE `A6 config: 仓库 configs 每个标量键都被层校验器覆盖…`，并删只被它用的 helper | 硬编码 53 键/名字映射；`check_config_defaults` 是权威门禁；保留前一个 CLI/loader 错误语义 CASE |
| `python/aiaomr_assess/tests/test_measure_expected.py` | 整文件删除 | 故意改坏 expected 再验证自身校验器，是测试 oracle 自检，不是产品行为 |
| `src/purify/tests/api/purify_systems_api_test.cpp` | 删默认值断言（`PurifyOptions{}.detect_systems`、`options.detect_systems`、`default_options.detect_systems`）及 `empty_set` 的 `has_systems` 检查 | 默认值/平凡 helper；保留默认开启后的 systems、批量/流式、dump、scale 行为断言 |
| `src/purify/tests/unit/restack_test.cpp` | 删 `systems.json` 用例末尾“两次序列化逐字节相同”断言 | 锁序列化实现；schema/字段断言保留 |
| `src/recognition/tests/api/serialize_test.cpp` | 删默认 `schema_version` 的重复常量断言（`== kProfileSchemaVersion`、`== "2"`） | 默认值/常量表；保留 valid profile 与 stale version 拒绝 |

明确保留：`purify_rotation_recovery_test`（旋转 bug 回归）、`system_layout_test`（行配对/丢行/短带边界）、
`system_completeness_test`（选更完整帧的真实决策）、`system_merge_*` 的合并/去重/不误合并、批量/流式等价、
`dump writes profile json only`、配置错误 fail-loud、阈值文件 fail-loud、各 `*_strict/lossy` 用户可见行为。
删完逐条写“接管者/无唯一覆盖”；若发现某项是唯一保护真实分支，保留并在提交说明记录。

## 执行与验证顺序

1. P0 → P1 → P2 → P3 → P4 →（条件 P5）→ 测试清理；每步一个 Conventional Commit，可单独 revert。
   P1 完成后先记录旧/新差异并重新冻结基线，再做 P2。每步命令：构建 `aiaomr`；跑直接相关 `*_tests.exe`；
   11 单元 dump A/B（P1 是差异审查，P2 起是逐字节比较；被改动路径重点看 2–3 个代表用例，合并前全 11 个）；
   记录该步 `git diff --stat`（生产净行数）。
2. 合并前全量：7 个 C++ 测试 exe（fixture/env 按 AGENTS §4）、pytest、health 7 项、layers default+strict、
   format/config_defaults/spec_counts/px strict/calibration strict-evidence、`git diff --check`。
3. 最终报告：每个用例 before/after purify ms 与关键分段 ms；P1 的像素/systems/警告差异清单；删除清单及
   cases/assertions 变化；生产净行数；未验证项与回退点。除 P1 已确认的缩放差异外，任何输出字节差异、
   门禁失败或没有实测收益的改动都不合并。

## P1 结果（2026-12-22）

- 删除自写 `upscale_bilinear`，三个调用点（输入降采样、V/S 尺度缩放、`purify_append`）统一走
  `detail::resize_rgb`（内部 `cv::resize`，缩小 `INTER_AREA`、放大 `INTER_LINEAR`）；尺寸仍按
  原 `max(1, lround(input * scale))`。`src/purify/api.cpp` 净 **−35 行（+46 / −81）**。
- 这是已确认的行为变化：11 单元 `--until purify` 均 exit 0、pages 数不变；warnings 仅
  `V/stay_with_me` 由 50 变 49，其余 10 个不变。像素/下游 systems 需按 P1 后重新冻结基线
  （P2 起使用新基线做逐字节 A/B）。
- 受影响的是实际触发缩放的用例：`P/old_man_and_sea` 单页长边 14,468 > 8192 预算，走输入
  降采样，purify-only 789 → 217 ms；V 的 `yuai` 4,274 → 2,535 ms、`stay_with_me`
  6,154 → 3,785 ms 触发尺度放大，全链路 `yuai` total 4,851 → 3,328 ms。其余 P 长边 ≤8192、
  其余 V 为 `input_scale_ok`，路径未变，单次计时波动不计作收益证据。
- 验证：C++ 8 套测试 250 cases / 14,237 assertions、pytest 77 passed、health 7/7 通过；
  `calibration_registry` 因源码行号移动用 `tools/calibration_registry.py --build` 重建。
  未做逐像素差异清单（行为变化已获批，像素级 A/B 留待 P2 前重新冻结基线）。

## P2–P4 与测试清理结果（2026-12-22）

- **P2（stitch 缓存，+121/−72，净 +49）**：`FrameBands` 增加 per-band 惰性派生缓存
  （160 列 raw/smooth 样本、`first_line`、`band_completeness`）；`build/dedupe/overlap` 共用，
  `match_row_bands` 不再每次 `smooth_row_sample + column_sample`，删除 `SystemBand` 整对象拷贝；
  阈值/13 个偏移/NCC/tie-break 未改。`seam_dedupe.cpp` 515 行，`file_size_tiers` M→L。
- **P3（逐帧清理，+145/−51，净 +60）**：`detect_ui_mask` 三遍合并为一遍行主序；
  `whiten_masked` 改就地、`wipe_tint_overlays` 非噪声分支只回访候选像素；`ui_trim` 使用
  move 和整宽纵向就地裁剪，去掉多次 image/mask 整帧分配；3 通道输入跳过 `normalize_color`
  的纯拷贝。阈值/裁剪顺序/警告顺序不变。
- **P4（P 扫描，+145/−51，净 +94）**：`row_dark_counts`/`accumulate_band_ink` 改行指针+整数 cut；
  `adaptive_layout_cut` 直方图 8 路分桶计数；`estimate_from_gray` 按列批量累加投影；
  `find_content_box` 复用上下/左右投影；P 几何测量灰度只转一次并复用、融合 line 行的
  两次扫描、未缩放分支 move 省整页 RGB 拷贝。阈值/多阈值顺序/半尺寸重试/角度网格未改。
- **A/B**：对比 P1 后冻结的 `p1_baseline_dump` 与 `p234_after_dump`（11 单元、`--until staff --dump
  --dump-level json`，各 137 个文件）：**126 个文件 SHA-256 完全一致**；其余 11 个是
  `dump/purify/report.json`，去掉 `duration_ms` 后字段完全相等。含 `staff.json`/`systems.json`/
  `skeleton.json` 等全部一致。
- **性能（purify-only，单次，11 单元合计）**：P1 后 18,728 → **8,620 ms（−54.0%）**；
  P/kletka 389→246、night_dancer 966→686、old_man_and_sea 217→158、parade 40→28、
  slur_stress 251→170、staff_gallery 684→537；V/da_shi 5107→1816、hanabi 897→450、
  stay_with_me 3785→1685、tenshi 3858→1616、yuai 2535→1228 ms。
  全链路 10 个成功单元 total 合计 29,785（P1 前）→ **21,824 ms**；10 个成功单元 GP5 大小不变。
- **测试清理（−145 行）**：按计划删除 6 处高置信候选：recognition dump 确定性 CASE、
  cli config_schema 53 键表驱动 CASE 及独用 helper、python `test_measure_expected.py` 整文件、
  purify 默认值/empty_set 断言、restack 重复序列化确定性断言、recognition serialize 默认常量断言。
  无新增测试、无无关重构。C++ 现 **248 cases / 14,067 assertions**（−2 cases/170 assertions）、
  pytest **76 passed**；health **7/7**；health 报告与 registry 已按提示重建；
  `AGENTS.md` 计数同步为 248/14,067/76。P2–P4 生产净 **+203 行**；测试净 **−145 行**。
- P5 条件项：P2–P4 后 purify 合计已降 54%，无需跨帧并行（未实现）。
