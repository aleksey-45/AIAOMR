# AIAOMR v3 结构节奏解析改造计划（2026-11-11）

## 背景

花火和雨爱在人类/视觉上属于同一类贝斯谱，但机械判据表现差很多：

- 花火（页 1 / 4 帧）经过多轮针对性修复，已达到页 1 51/51 + 88/88、v6 整曲小节 106/107、
  bars 107/107、audit pitch=0/bar=0；class-3 四曲离线基准也保持稳定。
- 雨爱（7 帧滚动拼页，85 小节）首次真正 out-of-distribution：几何 clean 仅 **34/84**，
  audit **barErrors=39**；模型读数大面积错误。

根因不是某一页“变难了”，而是当前实现把**符号语义判定**放进了局部几何阈值：

- `stem_detect` 用宽度带/最大行宽判符干；
- `beams` 逐音符判梁层；
- `rests` 用重叠阈值合并碎片；
- `flags` 用行支持阈值判钩数；
- `read_merge` 用几何时值骨架兜底。

这些阈值是在花火（deg≈17）与 class-3 干净样本上标定的；雨爱（deg≈13.25、1 px 符干、跨小节
tie/滑音、黄色高亮）一进入分布外，阈值悬崖立即出现。继续加阈值/加分支只能拟合单页，不能收敛
到符号语义。

文献里的机械 OMR 并不仅靠阈值：常见做法是 staff-relative 归一化 → primitive 候选 →
符号关系图 → rhythm interpretation/节奏树 → 全局约束与验证。本计划把现有模块按这个结构重排。

## 边界与硬性约束

- **class-3 字节不变**：新路径先只在 class-5 启用；class-3 四曲 16 artifact sha、页 1 验收保持不变。
- **truth 只评分**：不把 truth/评测指标带进管线；不按小节白名单/单曲阈值调参。
- **不新增依赖、不用 GPU**；不重写 `score/locate` 全部，保留版面/候选提取。
- **不新增 magic number**：新判据优先用比例/局部中位数/图一致性；确需常量时登记
  `docs/detectors.md`，并说明训练/留出验证与回退条件。
- **可回退**：新路径用 feature flag 默认关闭；不达标不合并/不切默认。
- 源码文件 ≤400 行、函数 ≤100 行、注释+docstring ≤25%；新增模块不得破坏 `tests/test_layers.py`。

## 目标架构

```text
页面归一化（canonical deg / 灰度和二值）
  → primitive 候选集（符头/符干/梁段/符尾/休止/附点/连音/小节线，带分数）
  → 符号图（head-stem、stem-beam、beam-group、rest-head/stem 互斥、tie 链）
  → 梁组层数一致性（组内共享时值）
  → 小节节奏候选选择/约束校验（拍号 + TAB onset + tie + 梁组；DP 仅作可选兜底）
  → 不变量校验（拍和 / TAB / onset）
  → IR；无解则 abstain
```

## 旧模块处置

| 模块 | 处置 |
|---|---|
| `score/locate/staff/{raster,preprocess,system,tab/*}` | 保留；负责版面/坐标/候选，不做符号语义 |
| `stems/stem_detect` / `heads/head_candidates` | 保留候选提取；输出候选+分数；旧硬阈值只给旧路径 |
| `beams/beam_detect` / `flags` / `rests` / `dots` | 保留候选/证据；语义决策交给结构层；class-5 不再逐音符定梁层/钩数 |
| `score/staff/rhythm.py` | class-5 的逐符号时值决策退役，由结构解析输出；class-3 暂留旧路径 |
| `score/read_merge.py` | class-5 改为“解析结果 + 不变量”；class-3 保留旧 `merge_suspicious` |
| `score/class5/ink_read.py` / `consensus.py` | 保留为辅助证据/质量门，不承担主决策 |

长期目标是一套“版面候选 + 结构解析”，class-3 也逐步切到同一套 primitives；不长期维护两套
并行的语义实现。

## 阶段任务

| 阶段 | 内容 | 主要写作用域 | 验收 |
|---|---|---|---|
| **P0 基线/语料/开关** | 记录当前基线（花火 v6、雨爱、class-3 四曲）；建机械验收集（花火页1、4帧、雨爱、≥2 页 held-out 干净/不同缩放）；新增 `structural_read` flag（默认 False），旧路径零变化；指标下沉到 primitive/小节级 | `cli/stage_read.py`、`tests/`、`out/analysis/`（不入库） | 旧路径所有指标与现在完全一致；语料一键可跑 |
| **P1 候选 API + 图骨架** | 新增候选 dataclass / 图结构 / 旧检测器 adapter；只暴露候选+分数，不改变旧决策；图边：head-stem、stem-beam、beam-group、rest 互斥、tie | 新 `score/structure/*`、`tests/score/test_structure_*` | 旧路径不变；候选召回不低于旧接受集；图构建/单测通过 |
| **P2 梁组一致性** | 梁段按端点/斜率/间距聚组；组内层数由平行梁段数量/间距整体投票；组内共享时值；只替换 class-5 逐音符 `beam_layers` | `score/structure/beam_groups.py`、`score/staff/rhythm.py`（适配）、`score/beams/*` adapter、tests | 雨爱 m13/m15 overfilled 消失或明确 abstain；花火页1/4帧 barErrors 不回归；class-3 逐字节不变 |
| **P3a 小节候选选择（必做）** | 每 onset 保留时值候选；用拍和=拍号、TAB onset 数、tie 连续、梁组层数做**约束校验与候选选择**；不合成、不补拍；唯一一致解才接受，歧义/无解 abstain；接入 `read_merge` | `score/structure/rhythm_parse.py`、`score/read_merge.py`、`cli/stage_read.py`、tests | 雨爱可解析小节 clean 提升、barErrors 下降；歧义/无解明确 abstain；花火/class-3 不回归 |
| **P3b 可选 DP/局部搜索（非必做）** | 仅当 P3a 统计显示“多候选歧义”是主要残差时才实现；状态=onset×已用 ticks×tie/梁组状态；只选已有候选、不生成新时值；默认关闭，held-out 验证通过才启用 | `score/structure/rhythm_search.py`（可选）、tests | 歧义小节有明确收益；无收益则删除该模块，保留 P3a |
| **P4 迁移/退役** | class-5 默认切新路径；旧路径保留一版 fallback；删除旧 class-5 逐符号决策函数/测试/缓存/文档；更新 detectors/current-state | 旧模块、`docs/*`、cache 版本 | 全量 pytest/ruff/health/detector docs/class-3 bench 全绿；旧决策无消费者 |

### P2 详细（第一块可验证收益）

1. 从现有 `beams` 输出取候选段（不做逐音符接受）；
2. 按符干/端点/斜率把梁段聚成组；
3. 组内层数 = 平行梁段数量（用梁间距/梁厚比校验），组内音符共享；
4. 与符干-符头附着结果结合，得到组内每个音符的时值候选；
5. 失败（组内矛盾/梁段缺失）→ 该组 abstain，不猜。

### P3a 详细（必做，先不写 DP）

- 输入：每小节 onset 列表（TAB block x + 符头候选）、时值候选、tie 候选、梁组；
- 先做**局部约束传播**：梁组层数固定该组时值；TAB onset 数固定发声音符数；tie 固定前后连接；
- 再检查：候选时值 + 休止能否恰好凑成拍号；能且唯一 → 接受；多解 → abstain（不用 bar sum 猜）；
- 不允许“为了凑满小节”合成音/休止；无解 → 该小节 abstain，交给模型/二次读；
- 输出 `RhythmParse`（beats/abstain/evidence），不写 IR。

### P3b 何时才需要 DP

只有 P3a 的统计表明以下情况是主要残差时才做：

- 同一小节存在多组**都有结构支持**的时值候选（例如梁层候选矛盾、tie 归属多解）；
- 简单传播无法唯一化，而 DP 能用“全局拍和 + tie 连续”在候选中选出唯一解；
- 且 held-out 页上 DP 比 P3a 的 clean/barErrors 明显更好。

若 P3a 已把雨爱歧义率压到很低，P3b 直接不做；DP 不是目标，可解释的候选选择才是。

## 接口约定（暂定，名字可调）

- `score/structure/candidates.py`：
  - `HeadCandidate(x,y,filled_score,hollow_score,score)`
  - `StemCandidate(x,top,bottom,width_median,slope,head_scores)`
  - `BeamSegment/BeamGroupCandidate(...)`
  - `RestCandidate/FlagCandidate/DotCandidate/TieCandidate(...)`
- `score/structure/graph.py`：`SymbolGraph(nodes, edges)`，边带证据分，不直接接受/拒绝。
- `score/structure/beam_groups.py`：`group_beams(...) -> BeamGroupCandidate`；
  `group_durations(...) -> dict[onset, duration_candidates]`。
- `score/structure/rhythm_parse.py`：`parse_measure(...) -> RhythmParse | None`；
  `RhythmParse` 含 beats、abstain、evidence；不写 IR。
- `cli/stage_read.py`：`_STRUCTURAL_READ = False`（先默认关）；打开时 class-5 走结构路径，
  class-3 仍旧路径；事件 `read.structure.*` 记录覆盖/abstain。
- 缓存版本：`RHYTHM_CACHE` / `READ` 相关 cache 在切换默认时 bump；旧路径命中旧版本。

## 验收门

| 门 | 条件 |
|---|---|
| G0 | 旧路径行为/指标零变化；语料与基线记录完成 |
| G1 | 候选/图接口单测通过；旧路径仍零变化 |
| G2 | 雨爱 m13/m15 结构修复；花火页 1/4 帧不回归；class-3 四曲逐字节不变 |
| G3 | 雨爱 barErrors 降至 ≤15（暂定）；解析覆盖率/abstain 可解释；花火/class-3 不回归；不按 truth 调参 |
| G4 | class-5 默认切结构路径；旧 class-5 决策代码/测试/缓存/文档删除；全量门禁绿 |

**当前基线（2026-11-11）**：

- 花火 v6（修正 truth）：小节完全一致 106/107、弦品 303/303、bars 107/107、audit pitch=0/bar=0；
  页 1 51/51 + 88/88。
- 雨爱：85 小节/415 音符；几何 clean 34/84；audit pitch=0/**barErrors=39**；truth 待补。
- class-3 四曲：ND 102/102、Клетка 65/65、老人与海 111/111、六兆年 alignment 162/162 /
  string 811/816 / bars 160/162 / audit bar=2；四曲基线不变是硬门。

## 测试与语料

- **单测**：候选/图/梁组/DP 的合成用例；旧路径 parity；feature flag 关闭时零变化。
- **机械语料**（不入库）：
  - 花火页 1、花火 4 帧（回归）；
  - 雨爱 7 帧（OOD）；
  - class-3 四曲（回归，逐字节）；
  - 至少 2 页 held-out：不同制谱字体/缩放/JPEG/扫描退化；
  - 合成渲染变体：不同 deg/缩放/压缩/高亮，用于参数标定与留出验证。
- **指标**：primitive precision/recall、梁组层数准确率、小节 clean/abstain、barErrors、truth 指标
  （truth 只评分）、耗时/成本。
- **回归命令**：全量 pytest、ruff、`code_health`、`check_detector_docs`、class-3 bench；
  class-5 端到端用受控回放 + 真实 key 各一份。

## 风险与对策

| 风险 | 对策 |
|---|---|
| 候选组合爆炸 | 图/DP 按系统裁剪；超限 abstain；先只做梁组 |
| canonical deg 重采样模糊 | 先只做候选级验证；不行则保留原尺度 + 比例特征 |
| 双路径长期共存 | P4 强制删除旧 class-5 决策；旧路径只留一版 fallback |
| 语料不足/再次过拟合 | 训练/留出分离；真实页只验收；参数由合成渲染标定 |
| 短期 barErrors 不降 | 接受更多 abstain，以可解释错误换乱猜；不按单页硬开 |

## 第一步

先执行 **P0 + P1**，随后立即做 **P2 梁组一致性 spike**；P2 不改大局，但足以验证“结构方法是否
真的优于阈值”。P2 在雨爱 m13/m15 有效且花火/class-3 不回归后，再进 **P3a 候选约束选择**；
P3b 的 DP 只有在 P3a 统计证明“多候选歧义”是主要残差时才做，不做默认。

## 执行记录

（待执行；结果写回本文件与 `docs/current-state.md`，不按 truth 调参。）
