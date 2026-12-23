# 所有权/生命周期二期：V owned API + lazy raw fallback（2026-12-23）

按 API/所有权审计的 P0/P1 项实施；**V 峰值再降 28%～42%，最大峰值 742→427.5 MiB**，
整体输出/GP5 逐字节一致。

- T7（append/finalize move）：`17366476` `perf(purify): 页收口与分段裁剪改为移动语义`
- T8（V owned API + lazy raw fallback）：本报告同提交
- 基线（T8 前，`17366476` 构建）：`build/tmp/ownership/aiaomr_base.exe`
- 最终 binary：`build/ninja/src/cli/aiaomr.exe`（T8 后）

## 1. 改动

### T7：消费语义的收口改成 move（低风险清理，独立提交）

- `append_stitched_pages(StitchOutput&&)`、`split_by_seams(StitchedPage&)`、
  `whole_page_parts(StitchedPage&)`：整页不再复制，直接 move；切分时裁片复制后清掉源页。
- `append_split_parts(std::vector<SplitPart>&&)`，`finalize_page(std::move(part.image), …)`；
  消除“已消费的 part 再按值传参”的整页拷贝。
- 验证：213 JSON（202 exact + 11 timing）+ 10 GP5 逐字节一致；无峰值变化（append 已低于 stitch
  峰值），属于拷贝/耗时清理。

### T8：V owned API + 惰性 raw 回退（9 文件 +371/−107，净 +264）

- **公开 additive API**：`include/aiaomr/purify/api.hpp` 新增
  `purify_owned(std::vector<common::Image> frames, std::span<const fs::path> raw_paths,
  profile, options)`；旧 `purify(span<const Image>)` / `purify(const Image&)` 行为不变。
- **输入尺度预处理**：抽出 `detail::scale_input_frame`；owned 路径对每帧**原地**重采样，
  不再为全部帧构造 `prepared_frames` 副本（原实现任一杯缩放就会复制所有帧）。
- **逐帧清洗**：新增 `prepare_frames_owned(span<Image>)`：move 每帧 → 必要时降采样/归一 →
  `clean_frame_ui(std::move(frame))` 原地处理；旧 `prepare_frames` 保留给旧 API 与回退路径。
- **V 流程**：`purify_video_owned(std::vector<Image>&&, raw_paths, …)`；stitch 成功后 prepared
  帧被消费/清空；不再保留 CLI 原始帧 + 预处理副本 + 清洗帧三份（upscale V 之前是 3 份，
  非 upscale 2 份）。
- **raw-deskew-before-clean 回退**：`stitch_video_frames` 增加 `raw_paths`；borrowed 路径仍用
  `raw_frames` 不变；owned 路径只在 `pages.empty() && enable_deskew` 时按 `raw_paths`
  惰性 `decode_image` 并重放输入尺度预处理（`scale_input_frames_in_place`），再走原
  `deskew_raw_frames_for_stitch` + clean/retry；解码失败/空路径则跳过 raw 回退，仍走旧的
  已清理帧去斜/整帧回退。
- **CLI**：非 stream 的 `V` 批量走 `purify_owned(std::move(images), context.image_paths, …)`；
  P streaming、S、其他不变。
- **未做**：P `purify_append(Image&&)` —— `process_clean_page`/`orient` 仍是 const-ref + `to_rgb`
  拷贝，真正 move 需要重构整条 P 消费路径；P 峰值已很好（0–644 MiB），本轮跳过。

## 2. 内存（psutil `peak_wset`，11 单元；T8 3-rep max；T8 前为基线）

| 单元 | T8 前 | T8 后 | 变化 | 新峰值/(入+出) |
|---|---:|---:|---:|---:|
| V/stay_with_me | 742.3 | **427.9** | **−314.4（−42.4%）** | 1.88× |
| V/yuai | 541.5 | **319.3** | **−222.2（−41.0%）** | 2.30× |
| V/tenshi_ni_fureta_yo | 534.3 | **349.8** | **−184.5（−34.5%）** | 1.27× |
| V/da_shi_sui_xiong_kou | 609.6 | **435.4** | **−174.2（−28.6%）** | 1.29× |
| V/hanabi | 193.2 | **135.7** | **−57.5（−29.8%）** | 1.44× |
| P 单元 | — | — | ±1～3 MiB（噪声内） | 1.0–1.6× |
| **V 峰值和** | 2,620.9 | **1,668.1** | **−952.8（−36.4%）** | — |
| **11 单元峰值和** | 4,878.3 | **3,925.7** | **−952.6（−19.5%）** | — |

1-rep 绝对值（`build/tmp/ownership/mem`，同一 binary both sides）：V da_shi 432.1、hanabi 134.5、
tenshi 349.3、yuai 319.5、stay 427.5 MiB；P kletka 300.4、night 642.6、old_man 437.1、
parade 49.0、slur 248.0、staff 577.4；全部峰值和 **3,908.1 MiB**。

- 最大峰值 **893.2（生命周期一期前）→ 742.1 → 427.5 MiB**；相对 02e4661 历史 1,062 MiB
  **−59.8%**。
- V 的 `峰值/(入+出)` 从 2.2–4.6× 降到 **1.3–2.3×**（约等于“当前处理页 + 必要工作集”）。
- 降幅大于预估（15–20%）的原因：upscale 的 V（yuai/stay 等）之前同时持有 CLI 原始帧 +
  prepass 缩放帧 + prepare 清洗帧三份；非 upscale 两份；现在一份。

## 3. 正确性验证

- **11 单元 measure 层 dump**（`--until write`，stay `--until measure`，`--dump-level json`）：
  223 文件 = **212 逐字节相同（202 JSON + 10 GP5）+ 11 个 `purify/report.json` 仅
  `duration_ms` 不同 + 0 other / 0 missing / 0 trace**（对 4.14+T5+T6+T7 基线
  `build/tmp/decode_perf/dumps_base_measure` 及 T8 前 binary 均复核）。
- **raw-deskew 回退专项**：
  - 临时 Catch harness（已从 src 移除，存档 `build/tmp/ownership/raw_fallback_validation_test.cpp`）
    3 cases / 446 assertions：倾斜 hanabi ±2° 触发 `system_stitch_deskew_fallback` 的 raw
    “before cleaning”；旧 `purify(span)` vs `purify_owned` 的 pixels、mask、seams、
    source_ids/source_frames、to_json（去 duration）、stitch_assembly_json 完全一致；
    `input_max_side_px=1600`（强制 prepass 降采样重放）也一致；空/缺失 raw_paths 优雅跳过
    raw 回退且结果一致。
  - CLI 端到端倾斜 hanabi +2° dump：旧/新 19 文件，18/19 逐字节相同（仅 purify report
    duration），report 非 duration 字段相等，raw 级 fallback warning 存在；`--input-max-side-px
    1600` 同样通过。
- **速度 A/B**（11 单元，3 reps，base=T8 前，opt=T8）：total **14,140.3→14,001.0 ms
  （−139.3，−0.99%）**；purify **5,308.8→5,224.0 ms（−84.8，−1.60%）**；V purify
  da_shi −28.1、yuai −36.1、stay −31.9、tenshi −19.5、hanabi +2.1；P 噪声；GP5 **60/60**，
  66/66 runs exit 0。
- 8 C++ 套件 **252 cases / 14,131 assertions**、pytest **82 passed**、health **7/7**
  （registry 仅行号重建：api.cpp 88→252/165→124/219→207/249→322、stitch_plan.cpp 25→27；
  set 不变 133）、check_layers 默认+strict、format、diff 全过。
- 未验证/风险：raw-fallback + 输入尺度 **upscale** 分支在倾斜触发下未端到端跑（旋转后 spacing
  估计为 0，走 scale-unknown/降采样；upscale 分支与已验证的 `scale_input_frame` 共用）；
  dump/review 内存峰值未重测；`docs/spec` 尚未同步新 API 名称（仅头文件注释）；C3/C4/B1/
  holdout 未跑；P append 真正 move 未做。

## 4. 现状

- 当前 V 峰值已达到较合理水平（最大 428 MiB，1.3–2.3× 入+出）；剩余主要是：
  P path 仍保留一份 copy（P 峰值已好）、dump/review mask 路径、prepare 阶段 allocator
  保留峰值（prepare 前原始帧+清洗中的中间）、以及未做的 P rvalue 重构。
- 下一步（如继续）：P `purify_append(Image&&)` 消费路径、dump mask 原地追加、
  `PurifyOptions` 元数据拆分、并行时的 mutable 缓存隔离。
