# V 路径内存生命周期优化（2026-12-23）

在 4.14 + T5 + T6 的基础上，针对 V 路径的峰值内存做生命周期优化；全部改动为零语义
（213 JSON + 10 GP5 逐字节一致）。结果是 **V 峰值 −15%～−18%，总峰值和 −9.4%，并附带
purify −2.5% 的速度收益**。

## 1. 根因测量（临时 memory probe，已全部还原）

在 `purify_video` / `stitch_systems_ordered` / `flush_stitch_page` 加临时 `GetProcessMemoryInfo`
探针，测 V 单元（stay 为例，无 dump）：

| 检查点 | WorkingSet MiB | PeakWS MiB |
|---|---:|---:|
| after_prepare | 533.2 | 566.6 |
| after_extract | 578.5 | 583.4 |
| after_dedupe | 582.5 | 592.6 |
| flush 各页 | 597→738 | 峰值 748.5（after_render） |
| after_stitch（旧代码） | 688.4 | **893.2** |
| after_append（旧代码） | 803.4 | 893.2 |

两处浪费：

1. **`stitch_systems_ordered` 末尾 `return ctx.out;` 是对局部对象成员的返回**，不是自动 move；
   `StitchOutput`（含所有 `StitchedPage.image`）被深拷贝，`ctx.out` 仍活着 → 峰值在 page 渲染
   完成后又抬升 ~145 MiB（stay 748→893）。
2. `prepared.images` 在 stitch 后已不再需要（后续 append/finalize 只用 `source_map` 与
   stitched pages），但一直存活到 `append_stitched_pages` 结束，`after_append` ws 803 MiB。
3. 页图在 `place_band_on_page` 逐带 `resize` 增长，vector 倍增会在增长瞬间同时持有新旧两份页图
   （yuai 等更明显）。

## 2. 改动（3 个文件，+32/−3；无阈值/API）

- **`src/purify/stitch/system.cpp`**：`stitch_systems_ordered` 的 3 处 `return ctx.out;`
  → `return std::move(ctx.out);`（失败早退与成功返回）；消除整份输出页/掩码/证据的深拷贝。
- **`src/purify/video_flow.cpp`**：`stitch_video_frames` 成功后、`append_stitched_pages` 前，
  `prepared.images.clear()+shrink_to_fit()`、`masks.clear()+shrink_to_fit()`；append 后再
  `stitched.output.pages.clear()+shrink_to_fit()`。保留 `prepared.source_map` 供页来源映射。
- **`src/purify/stitch/system/pages.cpp`**：`render_cut_pages` 按 cut-plan 的 band 区间用
  `estimate_band_height` + `page_band_gap` 预估每页最终高度，`pixels.reserve(page_height *
  page_width * 3)`；`out.pages.reserve(cut_pages.size())`。只影响容量，不改变像素/判定。
- Registry：`sr-093`（pages.cpp 注释）行号 90→109，已重建；无阈值/px 改动。
- 临时 `mem_probe.hpp` 与探针已删除，源码只保留上述 3 个文件改动。

## 3. 峰值结果（11 单元，1 rep，psutil `peak_wset`；对比生命周期前）

| 单元 | 生命周期前 | 生命周期后 | 变化 | 新峰值/(入+出) |
|---|---:|---:|---:|---:|
| V/stay_with_me | 893.2 | **742.1** | **−151.1（−16.9%）** | 3.26× |
| V/da_shi_sui_xiong_kou | 739.5 | **609.3** | **−130.2（−17.6%）** | 1.82× |
| V/tenshi_ni_fureta_yo | 632.1 | **534.3** | **−97.8（−15.5%）** | 1.94× |
| V/yuai | 633.6 | **541.4** | **−92.2（−14.6%）** | 3.89× |
| V/hanabi | 226.6 | **193.2** | **−33.4（−14.7%）** | 2.07× |
| P/kletka | 299.3 | 296.5 | −2.8 | 1.19× |
| P/night_dancer | 642.5 | 643.5 | +1.0 | 1.00× |
| P/old_man_and_sea | 437.2 | 437.1 | −0.1 | 1.63× |
| P/parade | 47.8 | 50.5 | +2.7 | 8.6×（小单元固定开销） |
| P/slur_tie_slide_stress | 248.4 | 247.6 | −0.8 | 1.49× |
| P/staff_gallery | 576.3 | 576.6 | +0.3 | 1.19× |
| **合计（顺序单元峰值相加）** | **5,376.5** | **4,872.1** | **−504.4（−9.4%）** | — |

- 最大峰值 **893.2→742.1 MiB（−16.9%）**；相对 02e4661 历史 1,062 MiB 为 **−30.1%**。
- V 每单元峰值下降 **14.6%～17.6%**；P 不变（噪声内）。
- V 的 `峰值/(入+出)` 从 2.2–4.6× 降到 **1.8–3.9×**；stay 3.92→3.26×、yuai 4.55→3.89×、
  da_shi 2.20→1.82×、tenshi 2.30→1.94×、hanabi 2.43→2.07×。
- 峰值位置仍在 stitch 渲染结束处（`after_render`），不是 append/decode。

## 4. 验证

- **输出逐字节**：最终 11 单元 `--until write`（stay=`--until measure`）measure 层
  **213 JSON = 202 逐字节相同 + 11 个 `purify/report.json` 仅 duration 不同 + 10 GP5 逐字节
  相同**（对 4.14+T5+T6 基线）；无任何 semantic/trace 新增差异。
- **干净 A/B**（11 单元，3 reps，base=T5+T6 `aiaomr_t5t6.exe` `ce0290c0…`，opt=lifecycle
  `aiaomr_lifecycle.exe` `edcdd016…`）：total **15,446.7→15,279.7 ms（−167.0，−1.08%）**；
  purify **5,976.5→5,827.0 ms（−149.6，−2.50%）**；staff +1.44%（噪声，未改 staff）；
  GP5 **60/60**。V purify 逐单元：stay −77.8、yuai −31.8、da_shi −31.7、hanabi −7.8、
  tenshi +7.4 ms。
- 8 C++ 套件 252/14,131、pytest 82、health 7/7、format/diff 全过。
- 未跑 C3/C4/B1、holdout；无长时间泄漏测试；`keep_page_mask`/dump 路径本次未优化（临时
  probe 显示 dump 时因 mask 逐带重建，峰值可达 ~1.06 GiB；正常无 dump 路径已降至 742）。

## 5. 还能再降吗

- 当前 V 峰值仍约 1.8–3.9×（入+出），主要剩余是 **原始帧 + prepared 清洗帧两份并存**
  （为了 raw-deskew-before-clean 回退）。进一步降需要让 `purify` 消费帧所有权/在回退时按
  路径重解码，属于 API/所有权改动；本次未做。
- 另一个独立项：`keep_page_mask` 下 `place_band_on_page` 每带重新分配整页 mask，dump/review
  路径可改成原地追加/预留；不影响正常路径峰值，但能降低 dump 内存并加速。
- 其余（allocator 保留、prepare 临时峰值）需更细的 stage 内存剖面，收益不确定。
