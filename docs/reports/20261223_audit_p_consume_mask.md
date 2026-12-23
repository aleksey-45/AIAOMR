# 自由审计收尾：P 消费路径 + dump mask 原地追加（2026-12-23）

审计时顺手做了两个低风险、同时简化代码的改动；输出逐字节一致。

## 1. P 路径消费式 move

- `normalize/orientation`：`orient(common::Image)` 按值接收；3 通道直接 `return image`，不再
  `to_rgb` 整帧复制。
- `p_flow`：`process_clean_page(common::Image)`、`append_clean_page(PurifiedSet&, Image, ...)`
  按值；`orient(std::move(frame))`。
- `purify_append(PurifiedSet&, common::Image frame, ...)` 按值（旧 lvalue 调用仍自动复制，
  行为不变）；CLI P 流式 `purify_append(..., std::move(page_image), ...)`，recognition 之后
  直接交所有权。
- 简化：删掉 `effective_frame`/`upscaled` 指针分支，原地 `frame = resize_rgb(frame, ...)`。
- 结果：P 峰值 old_man 437.1→**353.2 MiB（−83.9）**、staff_gallery 577.4→570.7、
  kletka 300.4→298.2；全部 11 单元峰值和 3,917.4→**3,828.3 MiB（−89.1）**；V 不变。
- 未做：`purify_pages` 批量 P 仍按 `span<const Image>` 复制每页一次（P batch 仅 restack 等
  非流式路径；P 流式已 move）；`purify_append` 的 lvalue 调用语义不变。

## 2. `keep_page_mask`：页 mask 原地追加/预留

- `place_band_on_page` 在 `page.mask.width == band_width` 时改为 `bits.resize(new_height*width,0)`
  后直接拷贝 composed 行；不再每条 band 重新 `make_mask(band_width,new_height)` 并复制整页
  mask（旧实现是 O(页高²) 分配/拷贝）。宽度变化时保留原合并分支。
- `render_cut_pages` 同时 `mask.bits.reserve(page_height*page_width)`，与页图容量预留一致。
- 输出一致（11 单元 measure dump 见下）；dump/review 路径峰值（psutil，`--until purify
  --dump json`）：V/stay **548.0 MiB**、V/da_shi **524.4 MiB**（T8 前带 probe 的同命令曾
  1,063.9 / 901.8 MiB；含 T8 owned 收益，非单一变量归因）。
- 正常无 dump 路径不受影响（keep_page_mask=false 仍不分配 mask）。

## 3. 验证

- 11 单元 measure 层 dump：**202 JSON 逐字节相同 + 11 purify report 仅 duration + 10 GP5
  逐字节相同**（对 4.14+T5+T6+T7+T8 基线）；无 semantic/trace/missing。
- 8 C++ 套件 252/14,131、pytest 82、health 7/7、layers/format/diff 通过。
- 本轮未单独做 P/审计改动的 3-rep A/B（改动以 move/容量为主；内存已测）；未跑 C3/C4/B1/
  holdout。
- `tools/calibration_registry.json` / docs 仅行号重建（orientation/api/p_flow/band 行漂移）。

## 4. 审计后续候选（未做）

- `purify_append` 批量 P 的整页复制（`purify_pages` span 版）可走 owned 路径；P batch 使用少。
- `PurifyOptions` 混入 per-call 元数据（source_ids/evaluation_mode 等）可拆 `PurifyInput`。
- `FrameBands` 的 mutable 缓存（RowStats/row_match_inputs/completeness）在并行匹配前需隔离。
- skeleton 剩余 `page_prep`/`printed`/`marks_text_band`、staff candidates 主路径、rest
  `ink_masks` 仍有空间；需单独 profile 后决定，不在本轮“顺手”范围。
