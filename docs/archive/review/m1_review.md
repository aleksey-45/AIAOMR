# M1 review：recognition + purify

> 运行时间：2026-11-13（Asia/Shanghai）。范围：M1（recognition + purify）。
> 评估命令：`python tools/assessment/run_assessment.py`；报告：`out/assessment/report.{json,md}`；
> 审核图根目录：`assessment/review/202611131323/`（gitignore，可随时删除）。
> 计划/分工依据：[docs/archive/plan/m1_coordination.md](../plan/m1_coordination.md)。

## 0. 一句话结论

两家小队按冻结接口并行实现，`recognition`/`purify` 层测试全绿，4 个有 truth 的 ready 单元
全部跑到 `purify` 且结构 smoke 通过；审核材料可人眼复核。**recognition 的 AI 路径未执行**
（环境无 `DEEPSEEK_API_KEY`，本次用 `--class` 提示模式）；**purify 没有像素/音符级 truth 门**，
所以本报告是 M1 结构验收 + 人工审核材料，不是准确率结论。

> v1.1（2026-11-13，按用户反馈调整）：review 每首曲子**平铺**，不再有 recognition/purify stage
> 子目录；recognition 只输出 `page_XXX.profile.json`（无图片、无 annotations）；purify 只保留
> `page_XXX.purified.png`（不输出 before/after 对照图，也不输出 `mask.png`；UI 掩码只在
> purified.png 上品红叠加，坐标进 annotations.json）；不再生成 `_summary/`。
> 本次报告数字来自调整后的重跑。

## 1. 并行分工与解耦

| 角色 | 交付 | 主要写作用域 |
|---|---|---|
| Lead | CMake/common/CLI/assessment/review 公共绘制/集成 | `CMakeLists.txt`、`cmake/`、`include/aiaomr/common/`、`src/common/`、`src/cli/`、`python/`、`tools/`、骨架层桩 |
| recognition-team | R0–R5、R7：prompt/parse/stub/DeepSeek 客户端/缓存/profile dump/测试 | `include/aiaomr/recognition/`、`src/recognition/`、`configs/recognition.toml` |
| purify-team | P0–P8：P/V/S 净化、mask、stitch、report、review dump/测试 | `include/aiaomr/purify/`、`src/purify/`、`configs/purify.toml` |

关键解耦决策（详见 m1_coordination）：

- `ImageProfile` 归 recognition 拥有；purify 只依赖 `aiaomr_recognition_api`（INTERFACE，仅头文件），
  **不链接** recognition 实现/curl/AI。
- CLI、review 目录规则、`index.json`、assessment 报告由 Lead 独占；两层 `dump()` 只把产物写进给定目录。
- 审核图绘制只有一份 `common::write_review`；大图 >4096 自动等比缩小，`annotations.json` 保留原坐标 + `scale`。
- 两层都只增删自己目录源码；CMake 用目录 GLOB，无需改构建文件。

## 2. 测试结果（真实输出）

```text
cmake --build build --config Release        -> 成功（MSVC /W4，无 warning）
ctest --test-dir build -C Release           -> 3/3 tests passed
  common        11 test cases / 49 assertions
  recognition   59 test cases / 449 assertions
  purify        46 test cases / 395 assertions
  合计          116 test cases / 893 assertions
```

- recognition：prompt 前缀 sha 锁死、严格 JSON、stub 文件/目录、缓存命中不发网络、class_hint、
  fallback、缩略图确定性、profile dump；`client_test` 注入 transport，**零真实网络请求**。
- purify：方向、内容框（黑/白边）、±2° 去斜与 >5° 跳过、UI 掩码覆盖率、帧序/去重、低重叠多页、
  S 切段、max_pages/mask_high_coverage/frame_invalid、确定性双跑、review dump、旋转后 max_side 回归。
- 隐藏性能用例 `[.perf]` 不在 ctest 默认集合；合成 71MP P 页 `duration_ms≈194`。

## 3. Assessment（4 个有 truth 的 ready 单元）

`python tools/assessment/run_assessment.py`：4/4 pass（exit 0）。

| class | 单元 | 页数 | CLI 总耗时 | purify 内部耗时 | warnings | 审核目录（平铺） |
|---|---|---:|---:|---:|---:|---|
| P | night_dancer | 4 | 4.7 s | 510 ms | 0 | [dir](../../../assessment/review/202611131323/P/night_dancer) |
| P | kletka | 3 | 3.5 s | 503 ms | 0 | [dir](../../../assessment/review/202611131323/P/kletka) |
| P | old_man_and_sea | 1 | 1.1 s | 126 ms | 0 | [dir](../../../assessment/review/202611131323/P/old_man_and_sea) |
| V | hanabi | 4 | 3.2 s | 1490 ms | 4 | [dir](../../../assessment/review/202611131323/V/hanabi) |

说明：

- CLI 总耗时含解码 + dump/review PNG 写盘；purify 内部目标是 P 单页 ≤2 s，上表 P 单页内部
  126–510 ms 均达标。相比上一轮，CLI 去掉了 `sources` 整份复制，P 类总耗时降到 1.1–4.7 s。
- P 类输出页按 `max_side_px=4096` 等比缩小（kletka page 2 去斜旋转后 2915×4096，其余 2896×4096）；
  `content` 均在页内，mask 与 image 同尺寸、coverage=0。
- V/hanabi：4 帧是 sparse 视频截图（每帧谱面位置不同，相邻帧无有效重叠），purify 按 spec
  降级为 4 页 + `low_overlap`×3 + `frame_order_ambiguous`，**没有强行拼接**；UI 掩码 coverage
  8.8%–10%，内容框已避开顶部/底部播放器条。这是预期行为，不是失败。
- assessment 没有 expected golden、也没有 purify 的人工框 IoU；通过项是结构 smoke：
  profile 数=图数、class 一致、purify 报告存在、页数/内容框/掩码尺寸合法、review 文件齐全、
  无 mask.png、无 stage 子目录、进程 exit 0 + 事件完整。

## 4. 人眼审核材料

根目录：`assessment/review/202611131323/`。每个单元一个**平铺目录**，例如
`P/night_dancer/`：

```text
page_001.profile.json    # recognition：只输出文件，无图片/annotations
page_001.purified.png       # purify：净化后 + content 绿框 + UI mask 品红叠加 + 页脚
page_002…
annotations.json         # purify 标注清单（content/mask/seam/帧标签，原图坐标 + scale）
```

- recognition 没有坐标可画，所以**不输出图片**；class/乐器/行序列/confidence/provider 读
  `page_XXX.profile.json`。
- **没有 mask.png**：UI/遮挡区域只在 purified.png 上品红叠加，精确坐标在 `annotations.json`。
- 没有 `_summary/` 目录；想看全貌直接看各页 purified.png。

![night_dancer purify p1](../../../assessment/review/202611131323/P/night_dancer/page_001.purified.png)

![kletka purify p2（去斜后收敛）](../../../assessment/review/202611131323/P/kletka/page_002.purified.png)

![old_man_and_sea purify p1](../../../assessment/review/202611131323/P/old_man_and_sea/page_001.purified.png)

![hanabi purify p1（UI mask 品红叠加）](../../../assessment/review/202611131323/V/hanabi/page_001.purified.png)

人眼重点看：

1. content 绿框是否切到谱号/拍号/音符；本次 P 类未见切内容，但**标题/卷首文字被计入 content**
   （night_dancer、old_man 的 y0 在标题上方），属于“宁多勿切”的已知取舍。
2. V 类品红 mask 是否漏遮播放器/进度条，是否误伤谱面。
3. recognition 的 `page_XXX.profile.json`：class/乐器/行序列是否符合预期（本次 `--class` 提示模式，
   行序列为空，AI 行结构未评估）。
4. 页序与文件名是否稳定（page_001…；annotations bbox 为原图坐标，`scale` 记录缩小比例）。

## 5. 集成中发现并修复的问题

1. **P 路径旋转后超 max_side**：kletka page_002 去斜后 2934×4123 > 4096。purify 队修复：
   deskew 后再收敛一次 image/mask/content，新增回归测试；现为 2915×4096。
2. **CLI 内存复制**：`const std::vector<Image> sources = images;` 又复制一份解码图，已改为 span。
3. **P 的 duration_ms 未累加**：CLI 已累加各页单帧 purify 耗时。
4. **P 的 source_id 丢失文件名**：CLI 用输入文件名覆盖（page_001.png 等）。
5. **assessment 相对路径**：`--review-root` 传相对路径时崩溃，已改绝对化。
6. **common review 大图**：>4096 自动缩小并记 `scale`，避免 review PNG 过大。
7. **v1.1 review 形态调整**（本轮）：recognition 改 profile JSON（去掉图片/annotations），
   purify 去掉 mask.png，每曲平铺、去掉 stage 子目录与 `_summary/`；同步更新
   manual_review / recognition_spec / purify_spec / plans / outline。
8. **assessment 清理旧 dump/review**：重跑前删掉单元旧目录，避免旧 `page_1.profile.json`、
   `mask.png`、stage 子目录混入校验（曾导致 profile 计数 6≠3 的假失败）。
9. **v1.2 命名调整**：review 只保留净化后的 `page_XXX.purified.png`，不再输出 before/after 对照图（purify dump 同）。

## 6. 未验证项与风险

- **真实 VLM 未调用**：无 `DEEPSEEK_API_KEY`；DeepSeek 客户端只经注入 transport 测过，真实
  HTTP/TLS/厂商响应未 smoke。有 key 时建议先跑一张 P 图并核对 prompt/响应/成本日志。
- **准确率未测**：assessment 无 recognition 行序列 truth、无 purify 人工框/expected golden；
  本报告不给出 class/rows/IoU/PSNR 数字，避免把 smoke 当准确率。
- **V/S 拼接未在真实重叠帧上校准**：hanabi 是无重叠 sparse 帧，stitch/seam 只在合成图上测过；
  S 类没有真实单元。M5 需要补样本。
- **content 含标题**：P 类 content 会包含标题/作者等非谱面墨迹；若 M2 要按谱面裁切，可加低密度
  行剔除，需重新定阈值并补人工框。
- **UI mask 阈值**只在 hanabi（及 dev-only 帧）口径上粗调，未跨语料校准。
- **性能**：上述 CLI 总耗时含 dump/review PNG IO；纯 purify 达标。night_dancer 4 页 dump 版峰值
  仍偏高，建议 M2 做逐页 dump/流式。
- **字体**：review 用 OpenCV Hershey 字体（无 TTF 依赖、确定性），不是 manual_review_spec 的
  Noto/DejaVu 优先级；文字为主证据，可接受，若要严格对齐需引入固定 TTF。

## 7. 下一步建议

1. 有 key 时补 recognition 真实 VLM smoke 与 4 单元 class/rows 记录；用 `--provider deepseek`。
2. 为 purify 冻结 expected：人工确认各单元 purified.png 后，按 assessment.md §3.5 写 expected
   + `expected_version`，后续才能做回归门。
3. M2 skeleton：先吃 P 类 `PurifiedSet`（content 页坐标、4096 长边），确认字号够不够读 TAB 数字；
   若不够，调 `max_side_px` 或保留原图副本。
4. V/S：补有重叠的视频/滚动长图样本；把 hanabi 的“无重叠多页”作为明确 expected 行为冻结。
