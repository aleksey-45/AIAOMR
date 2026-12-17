# purify 实现计划

> 状态：v0.2（2026-11-13）。规范见 [spec/purify_spec.md](../../spec/purify_spec.md)；
> 架构见 [architecture/purify.md](../../architecture/purify.md)。目标：实现 P/V/S 输入净化，
> 输出 `PurifiedSet`（页面/内容框/掩码/报告）。前置：M0a（CMake/`common`/`Image`/`Mask`/`aiaomr_purify` target）。
> **并行分工见 [m1_coordination.md](m1_coordination.md)：本文件 P0–P8 属 purify-team；
> P9（CLI 接线）与 P10（assessment 接入）由 Lead 统一实现，避免与 recognition 队抢 CLI。**

## 0. 范围

- 输入：`std::span<const Image>` 或单张 `Image` + `ImageProfile`。
- 输出：`PurifiedSet{pages[{image,content,mask,index,source_id}],report}`。
- 只做机械图像处理；不调 AI、不读音符、不生成 IR。
- P：方向/裁剪/去斜；V：UI 掩码/帧序/去重/拼接；S：滚动长图切段/拼接。
- `ImageProfile.string_count` 只透传，不参与净化。

## 1. 交付物

```text
include/aiaomr/purify/api.hpp
src/purify/
  normalize/{orientation,denoise,color}.{hpp,cpp}
  crop/content_box.{hpp,cpp}
  deskew/{estimate,rotate}.{hpp,cpp}
  mask/{ui,overlay}.{hpp,cpp}
  stitch/{order,overlap}.{hpp,cpp}
  evidence/dump.{hpp,cpp}
src/purify/tests/{unit,api,fixtures}/
configs/purify.toml          # 已有，按 spec 校对
```

CMake target：`aiaomr_purify`；依赖 `aiaomr_common` + OpenCV；不依赖 AI/网络。

## 2. 任务分解

### P0 · 骨架与契约

- 建 target/目录/空实现；public 头只暴露 spec 中的 `PurifyOptions/PurifiedSet/Mask`。
- 校对 `Mask`、`PurifiedPage`、`PurifyReport`；`content`/`mask` 尺寸约束。
- 参数从 `configs/purify.toml` 读，默认值按 spec。
- 验收：`cmake --build` 通过；public 头自包含；无跨层 include。

### P1 · 方向与规范化

- `orientation`：EXIF 0/90/180/270 + 镜像纠正；RGB 输出；失败 `E_IMAGE_INVALID`。
- `denoise/color`：中值 3×3（可关）、RGB 统一、不做二值化/锐化；不缩放。
- 测试：四方向 + 镜像样例；像素尺寸/通道；无 EXIF 不变。
- 验收：方向正确；非谱线像素不被破坏；确定性。

### P2 · 内容框

- 行/列投影 + 自适应阈值；去黑边/纯白边/装订阴影；外扩 `content_margin`（默认 1%）。
- 输出 `content`；页面保留整页（裁片交给 skeleton）。
- 测试：四边黑边/白边；内容贴边；空图报错；外扩不越界。
- 验收：内容框 IoU ≥0.95（人工框）；不切谱号。

### P3 · 去斜

- 行 run 中位斜率/Hough 估计（0.01°）；仅 `0.5°<|skew|≤5°` 旋转；
  >5° 记 `deskew_skipped`，不转。
- 旋转双三次、白底扩展；旋转后重算 content，mask 最近邻重采样。
- 测试：±2° 恢复；0°/5.1°/负角；内容框/掩码同步。
- 验收：旋转后谱线水平；不引入黑边；确定性。

### P4 · UI 掩码

- 判据：长暗行/列、固定颜色块、滚动条、播放器区域；按帧独立。
- 输出 `Mask`（255=无证据），**不修改像素**；覆盖率 >40% warning。
- 测试：合成 UI 条/滚动条；无 UI 全 0；掩码尺寸 == 图像；覆盖率统计。
- 验收：UI 区域被标为无证据；乐谱区域不误标；不 inpainting。

### P5 · 帧序、去重与拼接

- `order`：相邻帧重叠带 NCC；动态规划/最大重叠路径；同分按原顺序。
- `dedupe`：重叠 >0.98 丢后帧。
- `overlap/stitch`：重叠 5%–40%；接缝选空白行投影谷底；找不到空白行 warning。
- 输出单页或多页；重叠不足输出多页 + `low_overlap`。
- 测试：两帧/三帧合成重叠图；重复帧；低重叠；接缝不切墨迹。
- 验收：拼接后小节不重不漏；接缝不切音符；帧序正确。

### P6 · S 类滚动长图

- 检测滚动条/固定 UI；只保留滚动内容。
- 长图按重叠窗口切段（窗口高 ≤ `max_side_px`）；相邻段 NCC 估计重叠；拼接。
- 测试：合成长条 + 滚动条；窗口边界；重复段。
- 验收：长图拼成单页/多页；滚动条不参与内容；无重复小节。

### P7 · P 类与总装

- P 流程：orient → normalize → content_crop → deskew(可选) → page；mask 全 0。
- `purify(span)`：按 class 分派；V/S 失败降级多页；输出页序稳定。
- 测试：单页/多页；P/V/S 分派；异常路径；空输入。
- 验收：P 单页 ≤2s；输出符合 spec。

### P8 · Review / dump

- `dump`：净化后页面/JSON；`--review`：`purified/stitch` PNG + `annotations.json`
  （不单独输出 mask.png，UI 掩码在 purified.png 上品红叠加）。
- 路径：`assessment/review/<yyyymmddhhmm>/<class|single>/<song>/`（平铺，无 stage 子目录）。
- 颜色/线型按 manual_review_spec；不复制输入/truth；不写 assessment 原始单元。
- 验收：无 `--review` 不写；有 `--review` 文件齐全；可删。

### P9 · CLI 接线

- `aiaomr run --review` / `aiaomr assess --review` 调本层；`--until purify`。
- 事件：`purify.started/done/fallback`；warning 列表；不输出图片。
- 验收：stub/合成图跑通；review 路径正确。

### P10 · 测试、性能与 assessment

- 单测/API/集成；合成 fixture + real fixtures；确定性双跑。
- 性能：P 单页 ≤2s、内存 ≤1GB；V/S 按帧线性。
- assessment：P/V/S ready 单元跑 purify；内容框/页数/接缝人工抽查；不评 truth。
- 验收：`ctest -L purify` 全绿；review 可复核；无 `assessment/P|V|S` 写入。

## 3. 依赖与顺序

```text
P0 ─► P1 ─► P2 ─► P7（P 流程）
        ├─► P3 ─┤
        └─► P4 ─► P5 ─► P6 ─► P7
P7 ─► P8 ─► P9 ─► P10
```

- P1/P2 可并行在 P4；P5/P6 依赖 P4 的掩码；P7 收口三类流程。
- 每个任务先写测试，再实现；报告真实命令/输出。

## 4. 验收清单

- [ ] `aiaomr_purify` 不依赖 AI/网络；public 头自包含。
- [ ] P：内容框 IoU ≥0.95；无黑边/白边；去斜仅 0.5–5°。
- [ ] V/S：帧序/去重/拼接正确；接缝不切音符；重叠不足输出多页。
- [ ] mask 与 image 同尺寸；UI 只标记不改像素。
- [ ] 同输入两跑 `image/content/mask` 逐字节一致（时间字段除外）。
- [ ] `--review` 输出符合路径/颜色；不写 assessment 原始目录。
- [ ] 性能：P 单页 ≤2s；内存 ≤1GB；V/S 线性。

## 5. 风险

| 风险 | 对策 |
|---|---|
| 帧序/拼接不稳 | 先用合成样本；低重叠输出多页；接缝选空白行 |
| UI 掩码误伤乐谱 | 只标记不修改；覆盖率 warning；人工 review |
| 去斜引入黑边 | 白底扩展；旋转后重算 content/mask |
| 大图/长图内存 | 分段处理；输出页 ≤4096；限制页数 |
| 与 skeleton 坐标不一致 | 统一 page 坐标；review 画原图坐标；spec 固定 |

## 6. Manual review

- 入口：`aiaomr assess --review` / `aiaomr run --review`；只由 CLI 参数触发。
- 路径：
  - `assess`：`assessment/review/<yyyymmddhhmm>/<class>/<id>/`
  - `run`：`assessment/review/<yyyymmddhhmm>/single/<song>/`
- 文件：`page_XXX.purified.png`、`stitch.png`（仅拼接页）、`annotations.json`；
  **只保留净化后图，不输出 before/after 对照图与 mask.png**。
  - 标注内容：`content` 框、UI mask、帧序/丢弃帧、拼接接缝；颜色/线型见
    [spec/manual_review_spec.md](../../spec/manual_review_spec.md)。
- 触发规则：
  - `assess --review`：对本轮实际运行的 ready 单元生成；失败单元自动生成；dev-only 可选。
  - 不带 `--review` 不生成；review 失败只 warning。
- 只给人看：不参与评分、不写 expected/golden、不影响退出码；`assessment/review/` 已进 `.gitignore`。
- 报告可选 `review` 路径；`check_units` 不扫描 review。
- 验收：
  - [ ] 有 `--review` 时生成 purified/stitch + annotations；
  - [ ] 无 `--review` 时不产生 review 目录；
  - [ ] review 不写入 `assessment/P|V|S` 原始单元；
  - [ ] 生成失败只 warning，不阻断主流程。
