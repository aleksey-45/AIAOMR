# 20261117 measure 计划（M3）v1.0

> 范围：TAB 小节层 + 对应 assessment 模块。依据 [outline.md §1.5/§5](../architecture/outline.md)、
> M2 交付 [skeleton_spec.md](../spec/skeleton_spec.md)、[m2_skeleton_review.md](../review/m2_skeleton_review.md)。
> 旧 Python 只作 oracle 参考（`archive/aiaomr-python-v0/`），数字不作为新仓库验收。

## 0. 前提与结论

- M2 已完成：P 三曲 + hanabi 骨架/裁片/印刷号/结构门 4/4 pass；`MeasureCrop` 自带
  `image/box/deg/staff_lines/tab_lines/printed/multi_rest_count/header_clipped`。
- 本期**只做 TAB 谱**：弦号/品位/时值/休止/连音，全部机械读；`enable_ai_review` 恒 false。
- 音高不做为本层主目标：M3 输出 string/fret；调弦在 M2 未读，M4 默认标准调弦并记 warning。
- 五线谱只用于**节奏几何**（符头/符干/符尾/休止/附点/连音），不读五线谱音高（后续里程碑）。
- 弃权显式：判不准返回 `Abstain{reason}`，不补音、不猜时值；整小节失败不阻塞全曲。

## 0.1 方向调整（2026-11-17，用户决定）

- **本阶段只做 TAB 读谱**：识别每个显示格的 TAB 列/弦号/品位/连音/闷音/列顺序，
  不输出时值、Beat、小节拍号自洽；节奏层（M3c–M3e）**暂停，等待重新设计**（用户主导）。
- 实现规范改为 [spec/measure_spec.md](../spec/measure_spec.md)（含归一化口径）；
  原 §4.2 节奏、§4.3 对齐、§4.4 装配与 §6.3 的 `note_f1/bar_duration_ok` 指标暂不启用。
- TAB 要**在所有谱面上尝试**：P 三曲（truth 门）、V/hanabi（record-only）、
  V/yuai 与 V/stay_with_me（dev-only smoke，不比准确率）。
- 代码要求：尽量短、单文件单职责、删债优先（M3c/M3d 已写的 rhythm/align/assemble 在本阶段移除，
  git 历史可恢复）。

## 1. 输入/输出

输入：`measure::MeasureCrop`（相对裁片坐标：`staff_lines/tab_lines/deg`）+ `MeasureContext`
（弦数、ticks_per_beat、拍号、是否视频尺度）。

输出（扩展当前 stub）：

```cpp
struct Note { int tick; int duration_ticks; int string; int fret;   // string: 1=最低音弦（GP5）
              bool tie_in{false}, tie_out{false}; };
struct Beat { int tick; int duration_ticks; bool rest{false};
              std::vector<Note> notes; };                 // 同 onset 多音=和弦
struct Evidence { std::string kind; common::Rect box; double confidence; };
struct Abstain { std::string reason; };
struct MeasureData {
    int index;                    // 显示格 index（跨页连续）
    int expanded_index;           // 展开后小节序号（multi_rest 由 M4 负责，M3 同 index）
    std::vector<Beat> beats;
    std::vector<Evidence> evidence;
    std::optional<Abstain> abstain;
    std::vector<SkeletonWarning> warnings;   // 复用 common 的 warning 结构
};
struct MeasureContext { int strings; int ticks_per_beat; int beats_per_measure;
                        bool video_scale; float deg; };
Result<MeasureData> read_measure(const skeleton::MeasureCrop&, const MeasureContext&,
                                 const ReadOptions&);
```

- 约定：`tick` 从 0 起、单位 tick；`duration_ticks` 为实际时长；同 onset 多弦一个 `Beat`
  （和弦）；连音拆成相邻 Beat（`tie_out`→下拍 `tie_in`），不合并成跨拍单值。
- `beats` 必须能通过"小节时值自洽"校验（§5.3），否则 `Abstain`。
- 结果可序列化：`measure.json` 带 `schema_version`；同输入两跑一致。

## 2. 旧项目可复用（只读）

| 旧文件 | 复用点 | 不采用 |
|---|---|---|
| `score/locate/tab/digit_scan.py` | 数字块候选：带范围/尺寸/弦线距离/合并间隙/括号 tie/滑弦斜线剔除（全部以弦距为单位） | 旧缓存/旧常量名 |
| `score/locate/tab/glyphs.py`、`digit_read.py`、`digits.py` | 0–9 模板归一化匹配、大号计数、软模板 | 旧 class-5 尺度特化 |
| `score/locate/tab/slides.py` | `/`、`\` 滑弦、连音弧、击勾弦斜线证据 | — |
| `score/locate/staff/{head_scan,stem_detect,beam_detect,rests,dots,ties}.py` | 节奏几何：符头/符干/符尾/休止/附点/连音 | 五线谱音高、调号推导、符头模板全量 |
| `measure/convert.py`、`score/assemble.py` | 时值/拍号换算、IR 装配、bar 自洽 | AI/模型调用路径 |
| `tools/truth`/`score/metrics` | 指标口径（note/bar 匹配） | 旧精度数字 |

## 3. 公共契约（当前 stub 扩展）

- `ReadOptions{ bool enable_ai_review=false; MeasureOptions thresholds; }`；阈值结构
  由 `configs/measure.toml` 接线（同 skeleton S9 模式：缺键回退默认、坏类型报错）。
- 失败语义：输入空图 → `E_MEASURE_FAILED`；单小节判不准 → `Abstain`；整曲无任何可读小节
  → CLI 报 `E_MEASURE_FAILED`；其余为 warning。
- CLI：`--until measure`（recognition→purify→skeleton→measure），事件
  `measure.started/done/abstained`，`--dump` 写 `dump/measure/{measure.json, measure_XXX.overlay.png}`；
  `--review` 平铺写 review 图/annotations。
- 依赖方向：`measure` 只依赖 `skeleton`/`common` public API；不读整页图、不回查全局结构。

## 4. 算法（P 类 + V hanabi 记录）

### 4.1 TAB 数字块（M3a）

- 在裁片 `tab_lines` 带内（上下各 0.5 弦距）做二值连通域；**不抹弦线**（数字处弦线断开），
  只按形状剔除弦线/小节线/谱号碎块。
- 尺寸带以 `deg`（弦距）为单位：宽 0.15–0.80、高 0.45–1.00、面积 ≥0.03 deg²；块中心离最近
  弦线 >0.5 deg 不判弦号（abstain 该块）。
- 同块内多字形合并（间隙 ≤0.35 deg）成两位数；最多 2 字形；括号 `(3)` 标 `tied` 不算新弹响。
- 滑弦斜线按"同弦中位高 0.82×、宽比 0.90×"剔除；UI/进度条/视频播放头在裁片外，不处理。
- 字形分类：0–9 模板（复用 skeleton 的 16×24 归一化模板 + 按 deg 采样），模板分下限与
  第一名/第二名分差双闸；不可读 → 块 abstain + 原因码，不猜。
- 弦号分配：块中心 y 最近弦线；输出 `string = strings - tab_index + 1`（GP5：1=最低音弦）。

### 4.2 节奏几何（M3b）

- 裁片 `staff_lines` 带内：符头（实心/空心椭圆）、符干（竖直列）、符尾（1/2/3 钩）或
  符尾横梁（beam）、休止（全/二分/四分/八分/十六分）、附点、连音弧（tie/slur 区分：
  tie 用在同弦同品相邻音；slur 只记 evidence）。
- 由符头+符干+符尾/beam 得到每事件 `onset_x` 与 `duration_ticks`：
  4/4 拍、`ticks_per_beat` 由 `MeasureContext` 给出；附点 ×1.5；休止同样给时值。
- 特殊：三连音/多声部/倚音不猜 → 该小节 `Abstain{reason="tuplet_unsupported"}`（记录，
  不硬读）；跨小节连音由 M4 装配时合并（M3 只记 `tie_out`）。
- V/hanabi 视频尺度：字形/线宽按 deg 归一化；UI 残留不给证据。

### 4.3 TAB × 节奏对齐（M3c）

- 按 x 把每个数字块对到最近 staff 事件：容差 0.6 deg；一个事件可对多个块（和弦/多弦）。
- 对齐冲突（同一块有两个候选、事件无块）→ 该小节 `Abstain{align_conflict}`，附候选框。
- 休止事件不应有块；有块无事件 → 尝试"符头漏检"的第二意见（只看该 x 邻域），仍失败则 abstain。
- 未对齐的孤立块（装饰/技巧记号）进 `evidence`，不产 Note。

### 4.4 逐拍装配与自洽（M3d）

- 由 rhythm 事件生成 `beats`（每 onset 一个 Beat），和弦挂多 Note。
- 校验：`sum(beat.duration_ticks) == beats_per_measure * ticks_per_beat`（允许 0 tick 浮点
  取整误差 0）；不等 → `Abstain{reason="bar_duration_mismatch"}` + 证据。
- 同 onset 同弦重复 → `Abstain{reason="duplicate_string"}`；fret 越界（>24）→ abstain 该音。
- `multi_rest_count>1` 的显示格：M3 只返回空 beats（整小节休止）并标 `rest=true` 的 N 个
  小节由 M4 展开；不复制裁片。
- `header_clipped` 的谱号区不参与；裁片左缘若切到音符（字符被切）→ warning `crop_cut`。

## 5. 文件与子模块

```text
include/aiaomr/measure/api.hpp
src/measure/{api,config,tab_digits,tab_glyphs,rhythm,align,assemble,evidence/dump,review}.cpp
src/measure/internal/{geometry,glyphs,templates}.{cpp,hpp}
configs/measure.toml
src/measure/tests/{unit,api,fixtures}/
```

- `tab_digits`：块扫描/弦号；`tab_glyphs`：模板分类；`rhythm`：staff 几何→事件；
  `align`：TAB×staff；`assemble`：Beat/Note/自洽；`evidence`：dump/review；`config`：阈值。

## 6. Assessment 模块（本轮重点）

### 6.1 运行方式

- `run_assessment.py --until measure`：recognition→purify→skeleton→measure；P 跑 measure，
  V/hanabi 跑 measure 但**只记录**（视频尺度未承诺）；输出 `report.{json,md}`、
  `assessment/review/<ts>/`（平铺：measure.json、measure_XXX.overlay.png、page 级 overlay、
  annotations.measure.json、measure_review.md）。
- 退出码沿用：0 全 pass / 1 失败 / 2 工具数据错误 / 3 参数错误。
- CLI `--dump` 中间产物与测试共用；不新增 stage 子目录。

### 6.2 Truth 与 expected

- truth=`truth/<id>.gp5`（PyGuitarPro）：逐小节 beats/notes（弦号按 GP 编号）、时值、tie、
  休止、拍号/调号、repeat/ending（结构已在 M2 用）。
- `assessment/<class>/<unit>/expected/measure.json`（硬门，语义 only）：
  每显示格 `{beats:[{tick,duration_ticks,rest,notes:[{string,fret,tie}]}]}`；
  `sum(multi_rest_count)` 展开后的对照关系、`truth_scope`（old_man 仍限印刷 1–38）；
  不存像素框。
- `expected/measure_layout.json`（诊断，不进硬门）：数字块/符头/证据框，供 review diff。
- hanabi：107 小节全在图内；expected 用 truth 全量，但只记录（V 视频尺度不作为硬门）。
- 不伪造：truth 无的记号（如 simile/8va）不写进 expected。

### 6.3 指标与门

| 指标 | 定义 | M3 处理 |
|---|---|---|
| `note_f1` | (measure, onset_tick, string, fret) 集合 F1（弦按 GP 编号、品位精确） | P 硬门 |
| `onset_f1` | (measure, onset_tick) F1（忽略时值） | P 记录/诊断 |
| `bar_duration_ok` | beats 时值和 == 拍号 tick（容差 0）比例 | P 硬门 |
| `measure_coverage` | 有 Note 或 rest 且非 abstain 的显示格 / 总显示格 | P 硬门 |
| `abstain_rate` | `Abstain` 小节 / 总小节 | P 记录，>5% 视为退化 |
| `fabrication` | truth 无而实际有的 Note 数（假音） | P 硬门（0） |
| `multi_rest_expansion` | 多小节休止格展开与 truth 差 | P 硬门 |
| `crop_ok` | 输入裁片非空/deg>0/线位合法 | 硬门 |
| `deterministic` | 两跑 measure.json hash 一致 | 硬门 |
| `fatal_free` | 无 `E_MEASURE_FAILED`/崩溃 | 硬门 |

- P：night_dancer / kletka / old_man_and_sea（truth_scope 1–38）三单元；
  `note_f1 ≥ 0.95`、`bar_duration_ok ≥ 0.98`、`measure_coverage = 1.0`、`fabrication = 0`、
  `multi_rest_expansion` 全对、deterministic/fatal_free；onset_f1/abstain 记录。
  阈值在 M3 首次冻结前用 holdout 校准（不许按预期结果反推）。
- hanabi（V）：note_f1/bar_ok 只记录；硬门只要求 crop_ok/deterministic/fatal_free。
- yuai/stay_with_me：dev-only smoke。

### 6.4 检查与报告

- 扩展 `check_unit`：measure dump/schema、beats 自洽、Note 范围、evidence 框合法、expected diff。
- 报告单元增加 `measure:{notes,beats,note_f1,bar_duration_ok,abstain_rate,checks,expected_path}`；
  `report.md` 增加 measure 列；失败项列 `unit+metric+actual/expected`，附前 5 个差异小节。
- review：`measure_XXX.overlay.png`（数字块框/弦号/符头/符干/休止/连音/证据）、
  `page_XXX.measures.png`（小节级汇总）、`measure_review.md`（本单元计数、expected vs actual、
  失败小节清单、人工检查清单）；颜色固定并写进 manual_review_spec。

## 7. 分阶段任务（无时间估计）

| 阶段 | 交付 | 依赖/验收 |
|---|---|---|
| M3a | API 契约 + config + dump/review 骨架 + 合成页工厂 | 编译；未实现处错误可读；dump 确定性 |
| M3b | TAB 数字块扫描 + 0–9 分类 + 弦号/多位数/括号/滑线剔除 | 合成页 0–9/两位数/括号/负样本；P 页块召回/精度人工核对 |
| **M3-TAB**（本阶段） | measure 收窄为纯 TAB：`TabColumn/TabNote`、x 归一列序、证据/overlay；删 rhythm/align/assemble | P 三曲 `tab_note_f1`/fabrication/coverage 门；V/hanabi 记录；yuai/stay smoke；归一化口径写进 spec |
| ~~M3c~~（暂停） | staff 节奏几何（符头/符干/符尾/beam/休止/附点） | 等用户重新设计节奏层 |
| ~~M3d~~（暂停） | TAB×staff 对齐 + 逐拍装配 + 自洽校验 | 同上（M3d 代码已从工作树移除，git 历史 `67061ca` 可恢复） |
| ~~M3e~~（暂停） | 连音/休止/多小节展开 + 时值兜底 | 同上 |
| M3f | dump/review + CLI `--until measure` + 事件 | review 平铺文件；人眼可复核（TAB 版） |
| M3g | assessment TAB-only 指标 + 全单元报告 | P 3/3 门达标；hanabi 记录；yuai/stay smoke |
| M3h | 文档/配置/性能/回归 + 代码健康 | ctest；spec/README；单曲耗时记录；单文件 ≤500 行；M2 遗留大文件拆分（见 §11） |

> 节奏层重新设计后再恢复 M3c–M3e 的交付（Beat/时值/bar 自洽/跨小节 tie），并重跑当时的评估指标。

## 8. 测试

- 合成页工厂（C++）：TAB 数字/弦线/两位数/括号/滑线；staff 符头+符干+符尾/beam/休止/附点/
  连音；对齐容差；bar 自洽；UI 残片负样本；异常输入（空图/无 TAB/无五线）。
- 真实 fixture：P 三曲的 `MeasureCrop`（通过 `AIAOMR_ASSESSMENT_DIR` 找仓库 assessment，
  不复制原图进 repo）；V/hanabi smoke。
- 旧失败模式翻译成 Catch2：括号 tie、滑线斜线当数字、两位数被拆、和弦多弦、三连音弃权、
  跨小节 tie、休止无块、裁片切字。
- 测试零网络；AI 路径不接线（`enable_ai_review=false` 恒跳过）。

## 9. 风险

| 风险 | 对策 |
|---|---|
| staff 节奏几何量大、易过拟合 | 只做 1/4/8/16 分与附点/休止/tie 子集；三连音/多声部显式 abstain；合成+真图双测 |
| TAB 数字贴弦线/连写 | 以弦距为单位的块判据 + 软模板；不可读即 abstain，不猜 |
| 和弦/多弦同 onset | Beat 内多 Note；同弦重复 abstain |
| 视频尺度（hanabi） | 只记录、不硬门；阈值按 deg 归一化 |
| 旧精度数字不可比 | 新基线自冻：M3 首次评估记录 actual，作为后续回归基线；不抄旧值 |
| 音高不读导致 GP5 语义缺 | M3 只保真 string/fret/时值；M4 写 GP5 时标准调弦 + warning，音高后置 |
| 裁片质量问题（hanabi 拼接） | purify 选帧已修（M2 backlog），M3 前验证裁片 TAB 完整 |

## 10. 非目标

- 不读五线谱音高/调号推导（只做节奏几何）；不做简谱；不写 `.gp5`；不接 AI 审核；
  不做鼓谱/打击乐；不做跨页结构（M2 已有）；不做缓存（M3 首版不接，性能后议）。

## 11. 代码健康（M3h 强制）

2026-11-17 review 发现单文件过大，可读性/可审查性差，M3 起执行：

- 新增 `.cpp` 单文件 **≤500 行**（模板 hex 等纯数据表可单独成文件、允许长行但需注释格式）；
  一个文件只放一类职责（扫描/分类/几何/装配/序列化分开）。
- 判据常量集中在 thresholds/内部头，不散落魔法数；单位（deg/px/tick）写进名字或注释。
- `tools/check_code_health.py`：扫描 `src/**`，对超限文件/跨层 include/魔法数白名单失败；
  接进 ctest（label `health`）。
- M2 遗留超限文件（拆分任务，不阻塞 M3b–M3e 检测）：
  `src/skeleton/review.cpp`（1430 行）、`src/skeleton/printed_chain.cpp`（1091 行）、
  `src/skeleton/marks.cpp`（904 行）→ 按职责拆成 ≤500 行模块，行为与输出逐字节不变。
- review 时按文件行数表核对；拆分必须带回归（assessment 4/4 + 骨架输出 hash 不变）。
