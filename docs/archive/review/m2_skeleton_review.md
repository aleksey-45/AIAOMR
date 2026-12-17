# M2 skeleton review（P 类 + hanabi 结构门）

> 2026-11-17。计划 [plan/20261116skeleton_plan.md](../plan/20261116skeleton_plan.md) v1.1；
> 实测口径 [plan/20261117skeleton_s2_targets.md](../plan/20261117skeleton_s2_targets.md)；
> 实现规范 [spec/skeleton_spec.md](../../spec/skeleton_spec.md)。本文是 M2 的验收记录与风险清单。

## 1. 结论

- **P 三曲 assessment 硬门全绿**（measure_count / system_count / structure_f1 / clef_key_time /
  multirest / crop / deterministic / fatal_free）；`warnings=0`。
- **V/hanabi 结构门达标**：13 系统 / 69 显示格 / `sum(multi_rest_count)=107`（truth 107）。
- `ctest -C Release` 4/4 通过（common/recognition/purify/skeleton；skeleton 含 51 个用例）。
- 同一输入两跑：`skeleton.json` + 裁片/审核图逐字节一致；P 三曲确定性已实测。

| 单元 | 修复前 | 最终 | truth / 口径 |
|---|---|---|---|
| `P/kletka` | 17 sys / 72 格 | 17 sys / **65 格**（26/32/7） | 65 小节 |
| `P/night_dancer` | 27 / 90 | 27 / **81 格**，sum **102** | 102 小节 |
| `P/old_man_and_sea` | 18 / 61 | 18 / **58 格**，整页 sum **137** | GP5 只覆盖印刷 1–38：truth 区 17 格 / 38 |
| `V/hanabi` | 12 sys / 63 格 | 13 sys / **69 格**，sum **107** | 107 小节 |

耗时（P 8192 长边单机 Release）：kletka 4.0s / night 8.3s / old_man 2.3s / hanabi 3.3s。

## 2. Truth 口径（本轮最重要发现）

- `measure_count` 比较 **`sum(multi_rest_count)`（展开后小节数）**，不是 `measures.size()`；
  连续空小节段在谱面上画成 1 个多小节休止格。
- `old_man_and_sea` 的输入图是整曲 137 小节长图，而 GP5 只转录前 38 小节（空 1–24 + 音乐 25–38）；
  旧项目也记「真值只验证 m25–38」。硬门限定 `truth_scope=印刷 1–38`（17 格/38），整页 58/137 只记录。
- `kletka` 图上明确有 `|:`/`:|` + `4x` 反复（5 处 xN），但 GP5 无 repeat 标志；
  结构 expected 以**人工看图**为准（`source=page`），不能用 GP5 判 structure_f1 失败。
- `hanabi` 的 88 印在拼接页 page1 首系统（拼接边界），不是重复格。

## 3. 主要改动

| 模块 | 内容 |
|---|---|
| `lines.cpp` | 系统五线+TAB 配对；TAB 带被拼接缝横切时退回不完整 2–3 弦组（`tab_band_partial`），避免丢整个系统 |
| `measure_split.cpp` | 重写小节切分：连续暗列 run + 复线（≤1.5deg）合并 + 行首 `\|:` 并入 header + 1px UI 细线过滤 + TAB 带可信度/五线带回退 + 右缘终止线跨带补线；删除旧 collapse/drop 补丁 |
| `meta.cpp` | 系统 header：低音谱号（宽高+双点）、调号竖笔组、拍号数字对、header 右缘（裁片裁谱号区）；缺印≠变化，续行不 warning |
| `marks.cpp` | 小节线分类（单/双/终止/反复）、反复圆点、`xN` 次数（kletka 5 处 `4x`）、ending（三证据才记，0 假阳性）、navigation 只记录 |
| `printed_chain.cpp` | 印刷号五道闸 + 多位合并 + 链校验；多小节计数大字（单/两位数）；P/V 两套尺度（视频字形更大）+ UI 数字负样本；P 实测 100% 覆盖 |
| `review.cpp` | **已废弃**：该文件与 `review_dump` 已于 2026-11-21 删除，审核图统一由 CLI 写 `page_XXX.<stage>.review.png`（历史记录：page systems/measures overlay、systems/measures contact sheet、`annotations.skeleton.json`、固定图例） |
| `api.cpp` | 编排、系统首格 header 裁除、裁片外扩/上限 warning、全局 meta/变化点、印刷号链校验、多小节展开记录、JSON meta/warnings |
| `api.hpp` / CLI | `SkeletonOptions.video_scale`（V 按 class 设置）；`--until skeleton --dump/--review`；事件带 cells/expanded_measures（`review_dump` 已废弃） |
| assessment | `python/aiaomr_assess/{truth,expected,skeleton,report}.py`、`tools/assessment/make_expected.py`、4 份 `expected/skeleton.json`；`--until skeleton` 指标/报告/退出码 |

## 4. 验证

```text
cmake --build build --config Release            # 全 target 成功（/W4）
ctest -C Release --output-on-failure            # 4/4 passed（skeleton 8.6s，51 cases）
make_expected.py --check                        # 4 units ok
run_assessment.py --until skeleton              # 4 units: pass=4 fail=0（exit 0）
```

最终 assessment（exe `build/src/cli/Release/aiaomr.exe`，mtime 11:58:59，
sha256 `A837079A…77A5D16C`；报告 `assessment/review/202611171157/`）：

| unit | status | systems | 显示格 | sum | structure_f1 | crop | determinism | warnings |
|---|---|---:|---:|---:|---|---|---|---:|
| P/kletka | pass | 17/17 | 65/65 | 65/65 | 1.0 | 65/65 | pass | 0 |
| P/night_dancer | pass | 27/27 | 81/81 | 102/102 | 1.0 | 81/81 | pass | 0 |
| P/old_man_and_sea | pass | 18/18 | 58/58 | 38/38（整页 137/137） | 1.0 | 58/58 | pass | 0 |
| V/hanabi | pass | 13/13 | 69/69 | 107/107 | 1.0 | 69/69 | pass | 4（记录项） |

- 审核图：`--dump`/`--review` 平铺输出 page/measures overlay、contact sheet、annotations、裁片；
  `assessment/review/<ts>/` 的 `index.json` stages 含 `recognition/purify/skeleton`，
  平铺 skeleton.json + review 图 + 裁片，无 stage 子目录；`report.{json,md}` 汇总指标与记录项差异。
- 确定性：两跑 `skeleton.json`/crop/annotations 逐字节一致（P 三曲 + V hanabi + review 测试）。

## 5. 未解决 / 风险（按优先级）

1. **purify 拼接选帧缺陷（已修，2026-11-17）**：hanabi page0 的 sys4（45–51）曾取 frame0 底部
   残缺版本（只剩 2 根 TAB 弦）。已改为「系统带完整度优先」：重叠带按
   `min(五线行数,5)+min(TAB 弦数,4)` 打分，后帧更完整则替换（内容仍只保留一份）；
   7 个裁片由 `[5,2]` 线恢复为 `[5,4]` 线，page0 高 3776→3863，skeleton 仍 13 系统/69 格/107。
   副作用：系统 4 的 header 谱号来自 UI 遮挡帧 → `clef_not_found`/`header_right_fallback` warning
   （V 只记录，M3 读 TAB 不受影响）。实现与证据见 `build/team/stitch/report.md`、
   `src/purify/stitch/system.cpp`；spec 见 purify_spec §3.2。
2. **V/hanabi 格 66 印刷号 104 未读出**（播放头与竖线粘连）：`printed=0` + 链 warning，不猜；
   不影响 sum=107。V header（调号/拍号）未读出，assessment 对 V 只记录。
3. `configs/skeleton.toml` **尚未接线**：阈值目前是各模块层内常量（单位 deg/px 已注释），
   S9 统一进配置；这是 M2 已知偏差。
4. navigation（Segno/Coda/Fine/D.C.）无模板，只对文字候选 warning、不产 NavigationHit；
   volta pass 数字模板低分辨率分偏低；拍号模板只覆盖 2/4/4/4；`key_major` 恒 true。
5. review 的 marks 像素位置是 M2 hook（barline=格右界、其他=格上方），等 S3 输出位置后替换；
   annotations `confidence` 恒 null（M2 无置信度字段，不伪造）。
6. purify 层旧 backlog 仍在：P deskew 估角误判根因（只应看长横线 run）、skeleton 小角度兜底未实现。
7. UI 细线过滤只覆盖 1px 宽（当前 4 帧命中）；更稳做法是 purify 按颜色掩掉。

## 6. 下一步（M3 前）

- ~~修 purify system_stitch 重叠系统选帧~~（已完成，见 §5.1）。
- S9：skeleton 阈值进 `configs/skeleton.toml`（已接线，见 `src/skeleton/config.cpp` 与
  `configs/skeleton.toml`）、README/spec 收尾、性能/回归。
- M3 measure(TAB)：消费 `MeasureCrop`（box/image/deg/线位/multi_rest_count），计划见
  [plan/20261117measure_plan.md](../plan/20261117measure_plan.md)。

