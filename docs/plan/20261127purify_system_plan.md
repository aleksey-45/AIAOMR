# 20261127 把“系统行（乐谱行）识别”上移到 purify 的计划 v0.1

## 0. 目标与非目标

**目标**：purify 负责识别“乐谱行（系统）”，并把它们重新排成只含乐谱行的新页（行上下保留
小节号/和弦提示，另加一点白边冗余）；skeleton 只在每一行内部读小节，不再做整页的行检测、
系统带配对与跨帧拼接决策。

**非目标**（本轮不做）：

- 不改 measure / writers 的输入输出；`MeasureCrop` 的字段与语义保持不变。
- 不做多谱表（钢琴双谱表）合并；每行仍是一个 staff/tab 结构。
- 不把“读小节号数字”搬到 purify：purify 只保证号所在的行**留在** band 里，不解析数字。
- 不改 assessment 的指标与门。

**进度（2026-11-27）**：P0/P1/P2/P2.5/P3 已完成；P4/P5 未开始。实测：

| 门 | 结果 |
|---|---|
| 默认关闭回归 | 3 首 V 的 `skeleton.json` 与冻结基线**逐字节相同**（合并/消费只随 `detect_systems` 生效） |
| P2 系统识别 | `--detect-systems`：16/30/13，每系统 staff:5/tab:4、`missing_rows=0`；`--rows staff,tab` 一致；`--rows staff` 时 TAB 全部 `undeclared_row_dropped` |
| P2 restack | 系统总数不变；`page_XXX.original.png` 落盘；关闭时不多写 `systems.json` |
| P2.5 合并 | yuai frame4→5 合并 1 条（64–68，residual 0 px、conf 0.995）、stay 2 条（residual 1 px、conf 0.97）；合并处号行完整、无重复线 |
| P3 消费 | 默认路径逐字节不变；`--detect-systems`/`--restack` 的 systems/cells/printed/映射与 `baseline_p3` 一致，band 与 purify 逐值相等；P 5/5 |
| 确定性/单元 | `systems.json`/`skeleton.json` 两次逐字节一致；purify 34 用例/532 断言、skeleton 31 用例/242 断言、`ctest` 7/7 |
| 审查 | 独立只读审查 18 条（0 blocker/2 major/11 minor/5 nit）全部处置或回写契约 |

## 1. 现状（已量过的事实）

| 事实 | 数值 / 位置 |
|---|---|
| 行检测目前在 skeleton | `src/skeleton/system/lines.cpp`，阈值在 `SkeletonThresholds.lines` |
| purify 已有一套系统带检测 | `src/purify/system/detect.cpp`；V 拼页（stitch）调用它 |
| V 拼接检测判据 | 行暗像素 ≥ 35% 宽；同线 gap ≤ 3 px；块内 gap ≤ max(30,4%H)；配对 gap ≤ max(60,12%H)；上白边 max(12,2.5%H)、下 max(8,2%H)；块线数<2/带高<20/低带过滤 |
| 行结构来自识别层 | `recognition::ImageProfile.rows`（AI 或 `--rows`，如 `staff,tab`）；purify 直接读，skeleton 旧路径仍用 `layout_rows` |
| 跨帧切在小节中间 | V 帧缝常落在同一条系统中间（上半在上一帧、号行被切在下半）；P2.5 已能合并 |
| 当前约定 | purify 输出整页 + 掩码（可选 systems/重排）；skeleton 切小节、切 header |

问题：同一个“找行”能力在两层各有一份、判据不同；V 拼页用 purify 的带、切小节又用 skeleton
的行，对不齐就出现“拼页有行、切小节找不到行”。收敛到 purify 后**行的几何**只有一个来源。

## 2. 目标契约（一句话）

> purify 输出 `PurifiedPage{image, systems[]}`：`image` 是“只有乐谱行”的重排页，
> `systems[]` 给出每行在**该页**上的 `band/core/deg/rows`；skeleton 以 `systems[]` 为输入，
> 只在 `band` 内切小节、切 header。

数据流：

```
frames/images ──purify──▶ PurifiedSet{pages[ {image(重排), systems[]} ], report}
                                    │
                                    └──skeleton──▶ SkeletonResult{meta, measures[]}
```

字段级契约见 `docs/spec/purify_system_contract_spec.md`（下称“契约 spec”）。

## 3. 分阶段任务（每项独立可验收、可回退）

### P0 冻结基线（先做，不改行为）

- 记录当前数字：P 三首 `f1=1.000`（479/346/111）；V `yuai 16/83`、`stay 30/120`、
  `hanabi 13/69`；S 冒烟；`ctest` 6/6。快照落 `build/tmp/baseline_20261127/`（V 的
  `skeleton.json` + `purify/report.json`，只存 JSON），之后每阶段都和它比。

### P1 purify：把行检测抽成独立模块（行为不变，已完成）

- 新建 `src/purify/system/`，把 `detect_system_bands` 从 `stitch/system_seam.cpp` 挪进来，
  参数集中到 `SystemDetectParams`；stitch 改为调用它，V 拼页数字必须完全不变。
- 新增公开类型 `purify::ScoreSystem` 与 `PurifiedPage.systems`；行结构以 `profile.rows`
  为输入严格配对：未声明线块丢弃（`undeclared_row_dropped`）、缺行进 `missing_rows`、全缺
  丢带（`declared_rows_not_found`），只有声明为空才推断（`layout_inferred=true`）。
- 验收：三首 V 的 `skeleton.json` 与 P0 快照逐字段一致；`ctest` 全绿。

### P2 purify：`restack`（重排成只含乐谱行的页）与 `systems` 输出（已完成）

- `PurifyOptions` 新增：`detect_systems=false`、`restack=false`、`system_margin_deg`、
  `mark_margin_deg`、`restack_gap_deg`、`original_png_dir`（默认值见契约 spec §1）。行结构不从
  options 传，purify 直接读 `profile.rows`；CLI 有 `--detect-systems` / `--restack`（后者隐含前者），
  配置键同名，两者取“或”。
- 开启时：按 `band` 裁每条系统，按顺序纵向堆叠成新页，行间留 `restack_gap_deg×deg`，
  丢弃标题/BPM/水印/空白；`PurifiedPage.image` 换成重排图。
- 原页**不进内存**：只有 `--dump/--review` 时把重排前的页写成 `page_XXX.original.png`，
  `PurifiedPage` 不保留 `original`（见契约 spec §1/§8）。
- 输出 `systems[]`，坐标换算到重排页；dump 增加 `systems.json`。
- 实现中发现并修正的坑（后续调参要记住）：
  - V 拼接页高达 3700–4000 px，原页高比例阈值（4%/12%H）在拼接页上把 staff 与 TAB 并块、
    相邻系统并带。layout 改用**按线距 s 自适应 + 结构判定**（s=13/14/15/17 px：块分组 2.2s、
    按块内线距比分类 staff≈1.0s/TAB≈1.5s、缺弦同类块合并、按结构组带）；V 拼接仍走原比例
    参数、行为逐位不变。紧邻系统（45 px）、缺 TAB 弦、TAB-only 页都有单测。
  - 净化页五线是浅灰（170–200），固定 170 阈值会漏线 → layout 用页内自适应阈值。
  - restack 的 band 取整页宽，band 内视频 UI 残留（播放按钮/水印）会保留（原本就在系统像素里）。
- 验收：视觉上重排页只剩系统 + 号行（标题/BPM 不再出现）；`systems[]` 条数 = P0 系统数且
  `band/core` 与 review 标注一致；`rows` 与 `profile.rows` 逐个相等、声明外行不出现；
  默认关闭时三首 V 输出与 P0 一致（实测见 §0）。

### P2.5 purify：跨帧“同一条小节”的合并（已完成，计结构达标）

帧缝落在一条系统中间时，两帧各有一半。做法（以实现为准）：

1. **对齐用谱线网格，不用 NCC 搜索**：接缝重叠带只有 40–160 行、内容稀疏，灰度 NCC 在 ±10 px
   内几乎平坦（二值化更差）；改用“上帧末带下方 staff 线 × 下帧首带剩余 staff 线”按线号求帧
   偏移（残差 ≤2 px、并集补成 5 根等距线才继续），NCC 只在候选偏移间消歧（权重 0.25、下限 0.60）。
2. **合并**：上帧缺失带（号行 + 系统上部线块）+ 下帧首带下半 = 一条完整系统；
   `merged_from[]`(frame,y0,y1) + `merge_confidence`（结构 0.75 + NCC 0.25，阈值 0.80）。
3. **去重/不确定**：完整副本保留更完整的一条（`system_duplicate_dropped`）；结构/置信度不过保留
   两条（`system_merge_uncertain`）——宁可重复也不丢小节。只在 `detect_systems=true` 时执行。
4. 实测：yuai frame4→5 合并 1 条（64–68，overlap 41、residual 0、conf 0.995）；stay 2 条
   （residual 1 px、conf 0.973/0.969）；hanabi 无贴边半系统。独立验收：补上的号行与 frame4
   [1171,1207) 内容区 SAD=0、下半段与 frame5 [28,284) SAD=0，帧偏移连续、无重复/缺行；
   三首系统数 16/30/13，off 路径 `skeleton.json` 逐字节一致（报告
   `build/tmp/p25verify/P25_VERIFY_REPORT.md`；[major]“prepend 未门控”系误判，prepend 是
   P2.5 前既有行为）。已知局限：只在 `overlap_band_count==0` 的帧对尝试；阈值/权重未进 configs。
5. P2.5 时残留的“yuai 64 号行像素已补全但 printed 仍读 0”问题，后来由 P3 前置（skeleton 印刷号
   浅灰/粘连补救）修掉，见 P3。



### P3 skeleton：优先消费 `systems[]`（已完成）

- 前置 backlog（已完成）：skeleton 印刷号浅灰/粘连补救——yuai `printed 80→83`（9/44/64 全部
  读出，stay/hanabi 号集合不变、无新增误读），改动在 `src/skeleton/system/printed_*.cpp`；
  修完重冻 `build/tmp/baseline_p3/`（yuai 16/83/83、stay 30/120/116、hanabi 13/69/68）。
- `SkeletonOptions.systems_from_purify=true` / `polish_system_lines=true`：有 `systems` 时跳过
  整页行检测/配对，`SystemLayout` 的 band/page/deg/rows 取 purify；band 内 ±2 px 线位精修只改
  lines；`layout_rows` 冲突记 `layout_conflict` 以 purify 为准；旧路径保留并记
  `skeleton_legacy_system_detect`（默认整集为空不记，见契约 §6）；`skeleton.json` 条件输出
  `contract`/`from_purify`/`deg_estimated`/`merged_from`/`merge_confidence`。
- 实测（`build/tmp/baseline_p3` 为基线）：默认 3 首 V `skeleton.json` 逐字节一致；
  `--detect-systems` 的 systems/cells/printed/measure→system 映射与基线一致、band 与 purify
  逐值相等；`--detect-systems --restack` 的 cells/printed/映射一致；P 5/5、ctest 7/7、确定性一致。

### P4 分类开启默认

- 先 V（拼接收益最大）：`configs/purify.toml` 对 V 打开 `detect_systems+restack`；
  三首 V 复跑，格数与 `printed` 集合不劣于 P0（允许“多读出号”的提升，不允许少）。
- 再 P：三首 P 的 `f1` 必须仍为 `1.000`；允许裁片坐标变化，但 `printed` 与小节数不变。
- 最后 S：冒烟 + 人工看 1–2 页。
- 任一分类不达标：只回退该分类的开关（不删代码）。

### P5 收尾

- 所有分类都走 purify 后，删除 skeleton 的整页行检测与系统配对代码及其阈值键，
  同步 `configs/skeleton.toml`、`SkeletonThresholds`、`skeleton_spec.md`。
- 更新 `docs/architecture/outline.md` §1.3/§1.4：行识别的职责归属改为 purify。
- 验收：`ctest` 全绿；`configs` 键数与文档一致；无引用已删阈值键。

## 4. 验收与回归（每阶段都跑）

```powershell
cmake --build build --config Release --target aiaomr; ctest --test-dir build -C Release
# 子进程不能写系统临时目录/管道 stdio 时：Start-Process + 仓库内 --out/--dump
# 默认门：3 首 V skeleton.json 与 build\tmp\baseline_p3 逐字节一致；
# P3 起新增 --detect-systems / --detect-systems --restack 两组数字门（见 task-10）。
.venv\Scripts\python.exe tools\assessment\run_assessment.py --set assessment/P --until measure --report build\tmp\a_p.json
```

| 门 | 判据 |
|---|---|
| 结构 | 系统数、格数、`printed` 集合与基线一致（P4 允许提升） |
| 准确率 | P 三首 `f1=1.000`；V hanabi `f1=1.000`（247 音） |
| 确定性 | 同输入连跑两次，`skeleton.json` 稳定字段逐字节一致 |
| 视觉 | 重排页无标题/BPM/水印；行间无重复、无截断（每阶段看 2 页） |
| 单元 | 行检测/重排/消费各新增至少 1 个用例；`ctest` 全绿 |

## 5. 风险与回退

| 风险 | 影响 | 处置 |
|---|---|---|
| 重排页丢掉了 skeleton 依赖的页级信息（页首 header、页缝） | 谱号/调号/拍号识别退化 | P3 保留 band 上方 `mark_margin_deg`；header 仍在 band 内；P4 逐分类对比 `printed`/小节数 |
| `deg` 口径不一致（purify 按首行五线、skeleton 按全页中位） | 一切以 deg 为单位的阈值漂移 | 契约规定 `deg` 必须等于“首行五线的线距中位数”，并写进 dump 供核对 |
| 行间距变紧导致 skeleton 行聚类失败 | 系统合并/丢失 | `restack_gap_deg` 下限 2.0；P3 的 `polish_system_lines` 只精修不重检 |
| 视频类 `video_scale` 语义割裂 | V 阈值失效 | `video_scale` 由调用方按 class 传入 purify，写入 `systems[].deg_estimated` 标记 |
| 声明行与实际版面不符（`--rows` 写错 / AI 猜错） | 未声明的真实行会被丢弃，可能少格 | 这是**已定策略**（严格按声明）；用 `missing_rows` / `undeclared_row_dropped` 暴露，P4 用 `printed` 与小节数验收 |
| 跨帧合并把两条不同的小节并成一条 | 直接丢一小节 | 只在重叠区相关性强时合并；不确定保留两条 + `system_merge_uncertain`；验收看 `printed` 连续 |

**回退**：P1–P3 全部默认关闭；任一步数字变差，关闭对应开关即回到旧行为，代码保留。

## 6. 已定事项与未决问题

已定（本轮拍板）：

1. `RowKind` 放 `common`，skeleton/measure 用 `using` 别名，不改 measure 签名。
2. `mark_rows` v1 只给行号，不给号的 token 框（token 是 skeleton 的活）。
3. 原页不进内存：`PurifiedPage` 不再有 `original` 字段，只在 `--dump/--review` 时落盘。
4. P 类只开 `detect_systems`，不开 `restack`。

未决：

1. `systems.json` 是否进 assessment 读取面（现在只读 `skeleton.json`）；倾向先只给人看。
2. 行内多 staff 行（双谱表）的 `rows[]` 要几条、`deg` 取哪行，等真实样本再定。
3. 跨帧合并的置信度阈值初值（先用现有重叠带 NCC 的实验值，P2.5 再校准）。

## 7. 参考

- `docs/architecture/outline.md` §1.3 / §1.4
- `docs/spec/purify_spec.md` §1 数据契约、§2 API
- `docs/spec/skeleton_spec.md` §2 坐标与裁片、§3 检测流水线
- 契约：`docs/spec/purify_system_contract_spec.md`