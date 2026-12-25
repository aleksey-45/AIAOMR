# 20261117 measure 计划（M3）v1.0

> 范围：TAB 小节层 + 对应 assessment 模块。依据 [outline.md §1.5/§5](../../architecture/outline.md)、
> M2 交付 [skeleton_spec.md](../../spec/skeleton_spec.md)、[m2_skeleton_review.md](../review/m2_skeleton_review.md)。
> 旧 Python 只作 oracle 参考（`archive/aiaomr-python-v0/`），数字不作为新仓库验收。

## 0. 前提与结论

- M2 已完成：P 三曲 + hanabi 骨架/裁片/印刷号/结构门 4/4 pass；`MeasureCrop` 自带
  `image/box/deg/staff_lines/tab_lines/printed/multi_rest_count/header_clipped`。
- 本期**只做 TAB 谱**：弦号/品位/连音/闷音，全部机械读；`enable_ai_review` 恒 false。
- 音高不做为本层主目标：M3 输出 string/fret；调弦在 M2 未读，M4 默认标准调弦并记 warning。
- 弃权显式：判不准返回 `Abstain{reason}`，不补音、不猜；整小节失败不阻塞全曲。

## 0.1 方向调整（2026-11-17，用户决定）

- **本阶段只做 TAB 读谱**：识别每个显示格的 TAB 列/弦号/品位/连音/闷音/列顺序，
  不输出时值/节奏；五线谱音符识别与节奏层**另行设计**（用户主导）。
- 实现规范改为 [spec/measure_spec.md](../../spec/measure_spec.md)（含归一化口径）。
- **五线谱音符识别（节奏几何、TAB×节奏对齐、逐拍装配/时值）不在本计划内**：这部分将
  单独讨论、单独成文；本计划只保留 TAB 读谱（数字块/字形/弦号/品位/连音/闷音）。
- TAB 要**在所有谱面上尝试**：P 三曲（truth 门）、V/hanabi（truth 门）、
  V/yuai 与 V/stay_with_me（dev-only smoke，不比准确率）。
- 代码要求：尽量短、单文件单职责、删债优先（M3c/M3d 已写的 rhythm/align/assemble 在本阶段移除，
  git 历史可恢复）。

## 1. 输入/输出

输入：`measure::MeasureCrop`（相对裁片坐标：`staff_lines/tab_lines/deg`）+ `MeasureContext`
（弦数、是否视频尺度）。

输出（当前 TAB 契约）：

```cpp
struct TabNote { int string; int fret; bool tied{false}; bool mute{false}; };
struct TabColumn { float x_ratio; std::vector<TabNote> notes; double confidence; };
struct Evidence { std::string kind; common::Rect box; double confidence; std::string label; };
struct Abstain { std::string reason; };
struct MeasureData {
    int index;                    // 显示格 index（跨页连续）
    std::vector<TabColumn> columns;
    std::vector<Evidence> evidence;
    std::optional<Abstain> abstain;
    std::vector<Warning> warnings;
};
struct MeasureContext { int strings; bool video_scale; };
Result<MeasureData> read_measure(const skeleton::MeasureCrop&, const MeasureContext&,
                                 const ReadOptions&);
```

- 约定：`string` 按 GP5（1=最低音弦）；`x_ratio = 列中心x / 裁片宽`（0..1）；同列多弦=和弦；
  `tied` 表示括号 `(n)` 的延续音；`mute` 表示 X 闷音（fret=0）。
- 结果可序列化：`measure.json` 带 `schema_version`；同输入两跑一致。

## 2. 旧项目可复用（只读）

| 旧文件 | 复用点 | 不采用 |
|---|---|---|
| `score/locate/tab/digit_scan.py` | 数字块候选：带范围/尺寸/弦线距离/合并间隙/括号 tie/滑弦斜线剔除（全部以弦距为单位） | 旧缓存/旧常量名 |
| `score/locate/tab/glyphs.py`、`digit_read.py`、`digits.py` | 0–9 模板归一化匹配、大号计数、软模板 | 旧 class-5 尺度特化 |
| `score/locate/tab/slides.py` | `/`、`\` 滑弦、连音弧、击勾弦斜线证据 | — |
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

### 4.2 五线谱音符识别（另行设计）

- 节奏几何（符头/符干/符尾/beam/休止/附点/连音）、TAB×节奏对齐、逐拍装配与时值自洽
  **不在本计划内**；相关方案单独讨论、单独成文，确定后再接回实现与评估。

## 5. 文件与子模块

```text
include/aiaomr/measure/api.hpp
src/measure/{api,config,tab/tab_digits,tab/tab_glyphs,tab/tab_shapes,evidence/dump,evidence/review}.cpp
configs/measure.toml
src/measure/tests/{unit,api,fixtures}/
```

- `tab_digits`：块扫描/弦号/闷音 X；`tab_glyphs`/`tab_glyph_templates`：模板分类；
  `tab_shapes`：括号/X 形状判据；`evidence`：dump/review；`config`：阈值。

## 6. Assessment 模块（本轮重点）

### 6.1 运行方式

- `run_assessment.py --until measure`：recognition→purify→skeleton→measure；P 跑 measure，
  V/hanabi 跑 measure 并按 truth 门；输出 `report.{json,md}`、
  `assessment/review/<ts>/`（平铺：measure.json、measure_XXX.overlay.png、page 级 overlay、
  annotations.measure.json、measure_review.md）。
- 退出码沿用：0 全 pass / 1 失败 / 2 工具数据错误 / 3 参数错误。
- CLI `--dump` 中间产物与测试共用；不新增 stage 子目录。

### 6.2 Truth 与 expected

- truth=`truth/<id>.gp5`（PyGuitarPro）：逐小节 beats/notes（弦号按 GP 编号）、时值、tie、
  休止、拍号/调号、repeat/ending（结构已在 M2 用）。
- `assessment/<class>/<instrument>/<unit>/expected/measure.json`（硬门，语义 only）：
  每显示格 `{beats:[{tick,duration_ticks,rest,notes:[{string,fret,tie}]}]}`；
  `sum(multi_rest_count)` 展开后的对照关系、`truth_scope`（old_man 仍限印刷 1–38）；
  不存像素框。
- `expected/measure_layout.json`（诊断，不进硬门）：数字块/证据框，供 review diff。
- hanabi：107 小节全在图内；expected 用 truth 全量，按 truth 门（V 视频尺度不作为降门理由）。
- 不伪造：truth 无的记号（如 simile/8va）不写进 expected。

### 6.3 指标与门

| 指标 | 定义 | M3-TAB 处理 |
|---|---|---|
| `tab_note_f1` | (cell, string, fret) 多重集 F1（truth 只算新弹响，不含 tie 延续/闷音） | P 硬门 |
| `fabrication` | truth 无而实际有的 Note 数（假音） | P 硬门（0） |
| `measure_coverage` | 有列或空列（休止）且非 abstain 的显示格 / 总显示格 | P 硬门 |
| `abstain_rate` | `Abstain` 小节 / 总小节 | P 记录，>5% 视为退化 |
| `tab_tie_notes` | tied 块与 truth tie_in 的匹配数 | 记录项（V 可能不读 tie） |
| `tab_column_order_ok` | 列顺序与 truth tick 分组一致的格数 | 记录项 |
| `crop_ok` | 输入裁片非空/deg>0/线位合法 | 硬门 |
| `deterministic` | 两跑 measure.json/overlay hash 一致 | 硬门 |
| `fatal_free` | 无 `E_MEASURE_FAILED`/崩溃 | 硬门 |

- P：night_dancer / kletka / old_man_and_sea 三单元；`tab_note_f1 ≥ 0.95`、
  `measure_coverage = 1.0`、`fabrication = 0`、deterministic/fatal_free；tie/列序/abstain 记录。
- hanabi（V）：按 truth 硬门（`expected.gated=true`；2026-11-20 换真实 GP 后 69 格新弹响 247/247，
  旧 6 格 page/truth 冲突已消失）。
- yuai/stay_with_me：dev-only smoke。

### 6.4 检查与报告

- 扩展 `check_unit`：measure dump/schema、TabNote 范围、evidence 框合法、expected diff。
- 报告单元增加 `measure:{notes,columns,tab_note_f1,fabrication,abstain_rate,checks,expected_path}`；
  `report.md` 增加 measure 列；失败项列 `unit+metric+actual/expected`，附前 5 个差异小节。
- review：`measure_XXX.overlay.png`（数字块框/弦号/闷音/证据）、
  `page_XXX.measures.png`（小节级汇总）、`measure_review.md`（本单元计数、expected vs actual、
  失败小节清单、人工检查清单）；颜色固定并写进 manual_review_spec。

## 7. 分阶段任务（无时间估计）

| 阶段 | 交付 | 依赖/验收 |
|---|---|---|
| M3a | API 契约 + config + dump/review 骨架 + 合成页工厂 | 编译；未实现处错误可读；dump 确定性 |
| M3b | TAB 数字块扫描 + 0–9 分类 + 弦号/多位数/括号/滑线剔除 | 合成页 0–9/两位数/括号/负样本；P 页块召回/精度人工核对 |
| **M3-TAB**（本阶段） | measure 收窄为纯 TAB：`TabColumn/TabNote`、x 归一列序、证据/overlay；删 rhythm/align/assemble | P 三曲 `tab_note_f1`/fabrication/coverage 门；V/hanabi truth 门；yuai/stay smoke；归一化口径写进 spec |
| M3f | dump/review + CLI `--until measure` + 事件 | review 平铺文件；人眼可复核（TAB 版） |
| M3g | assessment TAB-only 指标 + 全单元报告 | P 3/3 门达标；hanabi 记录；yuai/stay smoke |
| M3h | 文档/配置/性能/回归 + 代码健康 | ctest；spec/README；单曲耗时记录；单文件 ≤500 行；M2 遗留大文件拆分（见 §11） |

> 五线谱音符识别（节奏/时值/跨小节 tie）另行设计成文后再接回里程碑与评估。

## 8. 测试

- 合成页工厂（C++）：TAB 数字/弦线/两位数/括号/滑线/X 闷音；UI 残片负样本；
  异常输入（空图/无 TAB/无五线）。
- 真实 fixture：P 三曲的 `MeasureCrop`（通过 `AIAOMR_ASSESSMENT_DIR` 找仓库 assessment，
  不复制原图进 repo）；V/hanabi smoke。
- 旧失败模式翻译成 Catch2：括号 tie、滑线斜线当数字、两位数被拆、和弦多弦、X/5 混淆、
  裁片切字。
- 测试零网络；AI 路径不接线（`enable_ai_review=false` 恒跳过）。

## 9. 风险

| 风险 | 对策 |
|---|---|
| TAB 数字贴弦线/连写 | 以弦距为单位的块判据 + 软模板；不可读即 abstain，不猜 |
| 和弦/多弦同列 | 同列多 Note；同弦重复 abstain |
| 视频尺度（hanabi） | 按 truth 门；阈值按 deg 归一化 |
| 旧精度数字不可比 | 新基线自冻：M3 首次评估记录 actual，作为后续回归基线；不抄旧值 |
| 音高不读导致 GP5 语义缺 | M3 只保真 string/fret；M4 写 GP5 时标准调弦 + warning，音高后置 |
| 裁片质量问题（hanabi 拼接） | purify 选帧已修（M2 backlog），M3 前验证裁片 TAB 完整 |

## 10. 非目标

- 不做五线谱音符识别（音符/节奏/音高/调号推导，另行设计）；不做简谱；不写 `.gp5`；不接 AI 审核；
  不做鼓谱/打击乐；不做跨页结构（M2 已有）；不做缓存（M3 首版不接，性能后议）。

## 11. 代码健康（M3h 强制）

2026-11-17 review 发现单文件过大，可读性/可审查性差，M3 起执行：

- 新增 `.cpp` 单文件 **≤500 行**（模板 hex 等纯数据表可单独成文件、允许长行但需注释格式）；
  一个文件只放一类职责（扫描/分类/几何/装配/序列化分开）。
- 判据常量集中在 thresholds/内部头，不散落魔法数；单位（deg/px/tick）写进名字或注释。
- `tools/check_code_health.py`：扫描 `src/**`，对超限文件/跨层 include/魔法数白名单失败；
  接进 ctest（label `health`）。
- M2 遗留超限文件（拆分任务，不阻塞 M3-TAB 检测）：
  `src/skeleton/review.cpp`（1430 行）、`src/skeleton/printed_chain.cpp`（1091 行）、
  `src/skeleton/marks.cpp`（904 行）→ 按职责拆成 ≤500 行模块，行为与输出逐字节不变。
- review 时按文件行数表核对；拆分必须带回归（assessment 4/4 + 骨架输出 hash 不变）。
