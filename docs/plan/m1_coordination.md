# M1 协同计划：recognition × purify 并行

> 状态：v1.1（2026-11-13）。M1 后的解耦/拆分已由 [20261113decouple_plan.md](20261113decouple_plan.md) 执行；本文件保留并行实现期的分工记录。原 v1.0：本文件是本次并行实现的总调度，不替代
> [recognition_plan.md](recognition_plan.md) 与 [purify_plan.md](purify_plan.md)；
> 冲突时以本文件的“写作用域/接口冻结/交付顺序”为准，算法细节仍看各自的 spec 与 plan。

## 0. 目标

在 M0a 骨架之上实现 **M1：recognition + purify（P 类优先，V/S 尽力）**，然后用
`assessment/` 里**所有有 truth 的 ready 单元**跑一次离线评估，产出：

1. 可编译、可测试的两层 C++ 代码（`aiaomr_recognition`、`aiaomr_purify`）；
2. `aiaomr run` 能把每个单元跑到 `purify` 并导出 dump；
3. `assessment/review/<timestamp>/<class>/<song>/` 下平铺的人工审核材料与
   `annotations.json`，供人眼评估；
4. `out/assessment/report.{json,md}`：M1 smoke 结果、警告、可复核路径。

不做：skeleton/measure/writers 业务实现（保留 `E_NOT_IMPLEMENTED` 桩）、真实 VLM 调用
（当前环境无 `DEEPSEEK_API_KEY`）、`assessment/expected/` 冻结。

## 1. 角色与写作用域

| 角色 | 负责 | 写作用域（workspace 相对） |
|---|---|---|
| Lead | 工程骨架、common、CLI、assessment 编排、集成、审核图索引、报告 | `CMakeLists.txt`、`cmake/`、`include/aiaomr/common/`、`src/common/`、`include/aiaomr/{skeleton,measure,writers}/`、`src/{skeleton,measure,writers}/`、`src/cli/`、`python/`、`tools/`、`tests/`、`configs/default.toml` |
| recognition-team | recognition 层实现与层内测试 | `include/aiaomr/recognition/`、`src/recognition/`、`configs/recognition.toml` |
| purify-team | purify 层实现与层内测试 | `include/aiaomr/purify/`、`src/purify/`、`configs/purify.toml` |

规则：

- 只写自己作用域；需要改别人的 public 头/CMake 时先发消息给 Lead，不直接改。
- `src/<layer>/CMakeLists.txt` 已按目录 GLOB 源文件；**不需要**改 CMake 就能加 `.cpp`。
- 并行期间不 `git add/commit`；Lead 统一提交。
- 不写 `assessment/P|V|S` 原始单元；审核图只写 `assessment/review/`。

## 2. 冻结接口（冻结后改 = 跨队协调）

Lead 已提交骨架头，两个团队按此实现，不自创第二套类型：

- `include/aiaomr/common/api.hpp`：`Result<T>`、`Error/ErrorCode`、`Rect`、`Image` 与图像
  IO、`Json`、`load_config`、`sha256_hex`、`DumpOptions`、审核图 `ReviewDoc/write_review`。
- `include/aiaomr/recognition/api.hpp`：`InputClass/Instrument/RowKind`、`ImageProfile`、
  `RecognizeOptions`、`recognize/validate_profile/dump`。
- `include/aiaomr/purify/api.hpp`：`PurifyClass/Mask/PurifiedPage/PurifyReport/PurifiedSet`、
  `PurifyOptions`、`purify(Image)`/`purify(span)`、`dump(set, DumpOptions)`。

耦合决策：

1. **`ImageProfile` 归 recognition 拥有**；purify 只通过
   `aiaomr_recognition_api`（INTERFACE，仅头文件）引用，**不链接** recognition 实现、
   curl 或任何 AI 代码。CMake 已按此拆好。
2. **CLI、review 目录规则、index.json、assessment 报告是 Lead 独占**。两层的
   `dump()` 只负责“把产物写进给定目录”（review 目录平铺，不分 stage 子目录），不决定路径。
3. **公共审核图绘制只有一份**（`common/review.cpp`），两层不要各写一套画图代码；
   颜色/线型按 `docs/spec/manual_review_spec.md`。
4. **配置**：`configs/recognition.toml`、`configs/purify.toml` 各自团队维护；
   CLI 负责合并读取，未知键当前忽略（M1 放宽，M2 起收紧）。
5. **stub 语义**：`RecognizeOptions.stub_path` 指向文件时直接解析该 JSON；指向目录时按
   `sha256(原图字节)[:16].json` 查找、缺失再找 `default.json`。stub 不联网。
6. **错误与降级**：只有完全无法产出页才返回 `Error`；可恢复问题进
   `PurifyReport.warnings`，不改退出码。
7. **purify 头文件的两处新增（Lead 已同意，不改现有签名）**：
   `PurifiedPage.seams`（输出页内 y 坐标、升序、空=未拼接，供 dump 画接缝）；
   `PurifyOptions.enable_denoise`（3×3 中值可关，configs/purify.toml 补键）。
8. **P 类分辨率取舍**：`max_side_px` 按“输出页最长边”在 normalize 后统一降采样
   （assessment 大图 14468×4960 → 4096×1404），`content`/`mask`/`seams` 均为输出页坐标，
   dump 的 purified/stitch 同尺寸。理由：M1 内存/时间可控、review 可读；
   M2 skeleton 若发现字号不足，再调 `max_side_px` 或另存原图副本。
9. **CLI `--out` 语义**：`--out` 直接作为单次运行的输出根，dump 写 `<out>/dump/`；
   assessment 传 `--out out/assessment/<class>/<id>`，不额外拼 song。
10. **review 大图缩放**：`common::write_review` 对最长边 >4096 的图自动等比缩到 4096，
   `annotations.json` 的 bbox 仍是输入图坐标并增加 `scale` 字段（manual_review_spec §4）。

11. **review 输出形态（v1.1，用户确认）**：每首曲子的 review 目录**平铺**，不再有
    `recognition/`、`purify/` 等 stage 子目录；recognition 只输出 `page_XXX.profile.json`
    （无图片、无 annotations）；purify 输出 purified/stitch PNG + 一个 `annotations.json`，
    **不输出 mask.png**；不生成 `_summary/` 之类额外汇总目录。`--dump` 的机器中间产物仍按层
    放 `out/<song>/dump/<layer>/`。

## 3. 交付顺序

```text
Lead: 骨架 + common + CLI 桩 + assessment 编排 + deps
        │
        ├─► recognition-team: R0..R8（本轮只做 R0–R5、R7 层内部分，R6/R8 由 Lead 接线）
        │
        └─► purify-team:   P0..P8（本轮只做 P0–P7、P8 dump，P9/P10 由 Lead 接线）
        │
Lead: 集成 -> 跑 4 个 ready 单元 -> review 图 + report -> 人工审核
```

两家都依赖 Lead 的 common/CMake；common 冻结后不再变（除非发现共同 bug，由 Lead 修）。

## 4. 验收

```bash
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
python tools/assessment/run_assessment.py
```

- 每个团队：`ctest -C Release -L recognition` / `-L purify` 全绿；测试离线、确定性。
- 端到端：4 个 ready 单元（P/night_dancer、P/old_man_and_sea、P/kletka、V/hanabi）
  退出码 0，每单元有 profile、purified page、review 图。
- 人眼审核看：purify 内容框是否切到谱号、V 拼页是否重/漏、recognition 标签是否可读。

## 5. 风险

| 风险 | 对策 |
|---|---|
| 环境无 VLM key | recognition 用 `--class` 提示模式跑；报告中明确“AI 路径未执行”，不伪造准确率 |
| 工具链是新装的（MSVC + prebuilt OpenCV + 源码 libcurl） | Lead 先跑通 hello-world 与 common 测试再放行团队 |
| V/S 拼页算法不稳 | 先 P 类达标；V 重叠不足输出多页 + warning，不强行拼 |
| 审核图字体 | 无 TTF 依赖，用 OpenCV Hershey 字体（固定、可复现）；文字标签为主证据 |
| 两层同时写导致 CMake/头文件冲突 | 写作用域表 + 公共绘制/类型只在 Lead 侧 |
