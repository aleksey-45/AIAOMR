# 峰值内存优化实施记录（S0/S1/S3a/S4，2026-11-21）

对应计划：`docs/archive/plan/20261121perf_space_plan.md` 的 S0、S1、S3a、S4。
S2（无 review/dump 时净化页只留灰度）与 S3b（父页 + Rect 视图）本轮不做。

## 1. 结论

| 用例 | S0 基线 | S1 后 | S1+S3a+S4 后 | 目标 | 判定 |
|---|---|---|---|---|---|
| P/night_dancer | 644.2 MB | 351.6 MB | 363.4 MB | ≤420 | **达标**（−44%） |
| P/kletka | 293.3 MB | 206.7 MB | 206.3 MB | ≤250 | **达标**（−30%） |
| P/old_man_and_sea | 607.7 MB | 609.5 MB | 612.7 MB | ≤350 | **未达标**（0%） |

- **S1 是唯一真正降低峰值的步骤**：night −293 MB、kletka −87 MB。
- **old_man 单页，流式无从下手**：它 1 页 ≈72 MP，峰值在 purify 内部
  （解码原图 ~215 MB + 缩放/纠偏工作副本同时驻留），与“所有页同时驻留”无关。
  S3a/S4 也不碰这条路径，所以三个数字在噪声内相等。要压到 350 需要 S2（灰度输出）
  或 purify 内部复用临时缓冲，两者都不在本轮范围。
- **S3a/S4 对峰值没有可见影响**（night 351.6 → 363.4 属批次噪声；见 §3）：
  night 的峰值位置已经从“4 页原图”移到“已净化页 + 正在净化的那一页”，
  裁片（约 57 MB）不再是峰值决定项。它们仍然值得留：给将来的并行/更大页面留余量，
  并且是 S3b 的前置。
- **正确率不变**：P 三首 `tab_note_f1 = 1.000`（479/346/111），V/hanabi 也 pass。
- **输出等价**：P 三首 + V/hanabi 的 dump 与改动前**逐字节一致**，唯一差异是
  `purify/report.json` 的 `duration_ms`（它本来就每次不同）。

测量方法：`tools/perf/run_perf.py`（psutil 每 20 ms 采样 RSS，`--repeat 3` 取中位数，
`--until measure`、`mode=plain`）。RSS 跨批次有 ±15% 抖动（分配器/线程缓存），
所以每个结论只跟**同一次任务里的相邻批次**比。

## 2. 改了什么

| 步骤 | 文件 | 做法 |
|---|---|---|
| S1 | `include/aiaomr/purify/api.hpp`、`src/purify/api.cpp`、`src/purify/p_flow.{hpp,cpp}`、`src/cli/pipeline_stages.cpp` | 新增 `purify_append(PurifiedSet&, const Image&, const ImageProfile&, const PurifyOptions&)`：P 类逐页累加，`report` 同步更新，非 P 返回 `kPurifyFailed`。`purify_pages` 改成循环调用它，保证两条路径同一份代码。CLI 在显式 `--class P` 且非 `--until recognition` 时边解码边净化、随即释放原图；`--until recognition`、`auto`、V/S 仍走批量。 |
| S3a | `include/aiaomr/skeleton/api.hpp`、`src/skeleton/{api.cpp,api_internal.hpp,measure_cells.cpp}`、`src/measure/{internal.hpp,api.cpp}`、`src/measure/staff/{staff_symbols.cpp,rests.cpp}`、`src/cli/pipeline_stages.cpp` | 新增 `SkeletonOptions.keep_crop_sub_images`（默认 true）。false 时不预存 `staff_image`/`tab_image`/`rows[].image`，只填 `staff_box`/`tab_box`（`staff_box` 之前**从未被赋值**，这次补上）/`rows[].local_box`；measure 用 `detail::staff_input/tab_input/row_input` 按 box 从整格 `image` 现裁。CLI 在 `--dump`/`--review` 时强制 true。 |
| S4 | `src/skeleton/system/preprocess.cpp`、`src/common/{api.hpp,image.cpp}` | `to_gray` 去掉每像素 `std::clamp`（输入已在 0..255，结果是同一字节）；`crop_image` 的裁剪实现下沉成 `common::crop_region`，skeleton 内部 `crop_image` 转发，避免两份拷贝逻辑。 |

`staff_box` 的语义变化要记住：以前恒为空，现在总是“staff 子图在页面上的框”。
dump/review 都按 box 画，不依赖子图是否存在。

## 3. 等价性验证

### S1：dump 逐字节比对

把 `--until skeleton --dump` 的产物与改动前（`build/tmp/staff_fixtures/` 里 2026-11-21 17:16
生成的骨架 dump）逐文件比 SHA256：

| 用例 | 相同文件 | 差异 |
|---|---|---|
| P/night_dancer | 253 | 仅 `purify/report.json`（`duration_ms` 292.9 → 315.2，语义从“整批墙钟”变“各页之和”） |
| P/kletka | 203 | 同上 |
| P/old_man_and_sea | 178 | 同上 |
| V/hanabi（批量路径） | 217 | 同上 |

把 `duration_ms` 归一化后，`report.json` 也完全一致（warnings/页码/source_id 全同）。

### S3a：子图在场 vs 缺席的字段级比对

用 4 个单元 252 个真实骨架裁片，对每个裁片跑两遍（一份带 `staff_image/tab_image`，
一份清空子图只留 box），比较**符头/符干/♭ 的全部字段 + TAB 列/品位**：

```
CROP-EQUIV cells=252 mismatches=0
```

（这个比对程序是临时的，已删除；永久回归是 `test_staff_timing.cpp` 里的
“子图缺席时按 staff_box 现裁，结果与子图路径一致”。）

### S4：dump 逐字节一致

`to_gray` 的 clamp 去掉后，night 的 253 个 dump 文件仍逐字节相同（同 §S1 表）。

## 4. 测试与正确率

```powershell
ctest --test-dir build -C Release            # 6/6
.\build\src\measure\Release\aiaomr_measure_tests.exe   # 20 个用例 / 114 断言
.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment/P --until measure
.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment/V --until measure
```

- P：`night_dancer` f1=1.000（479 音）、`kletka` f1=1.000（346）、`old_man_and_sea` f1=1.000（111）、
  `parade` dev smoke pass；`fabrication=0`、`coverage=1.0`。
- V：`hanabi` pass（f1=1.000），`yuai`/`stay_with_me` dev smoke pass。
- 新增单测：`staff dump`（schema/计数/连写两次一致/json=false 不写）与
  “子图缺席现裁等价”。

## 5. 事件与契约变化

- `purify.report.duration_ms`：流式下是各页耗时之和（可能略大于整批墙钟），
  仍只用于观测；`to_json(PurifiedSet)` 与 `purify.done` 字段不变。
- `--class auto` 与 V/S 不发生任何行为变化（走原批量路径）。
- `staff_box` 从“恒空”变成“总是填”，下游以前没人读它，因此不破坏调用方；
  新增的 `keep_crop_sub_images` 默认 true，默认行为与历史一致。

## 6. 未做与遗留

1. **S2（灰度净化页）**：old_man 达标的关键；本轮按范围没做。做了之后 P 类净化页
   191 MB → 64 MB（night），old_man 约 −60 MB。
2. **S3b（父页 + Rect 视图）**：动 `MeasureCrop` 值语义，仍建议单独立项。
3. **purify 内部峰值**（old_man 的真正瓶颈）：`process_clean_page` 里
   `normalized` / `working` / 旋转副本同时驻留约 2.5 份页面；要做得改
   `downscale_rgb`/`rotate_to_level` 的缓冲复用，属于 purify 内部优化，需要单独评审。
4. **`T_total` 的 A/B 没做**：本轮只测了 RSS 与阶段耗时；S1 不增加阶段耗时
   （净化总时长与批量相同量级），S3a 的现裁是每格一次 memcpy 级拷贝
   （0.7 MB/cell 上限），没有观察到可见退化，但没有同批次 A/B 数字。
