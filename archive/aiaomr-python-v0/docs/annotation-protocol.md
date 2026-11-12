# 关系 GT 标注协议（v1，2026-11-11）

> **状态：P0 可执行协议。** 本文件定义结构符号/关系评分所需的**关系 GT** 的标注对象、样本、
> 文件格式、派生规则、双人标注与 IAA 流程。上游契约见 `docs/spec-structural-scoring.md`
> §1.3（边类型闭集）、§1.4（关系语法与两种 GT 来源）、§5.1.1（节点匹配协议）、§5.4（切分锁定）；
> 落地条目见计划 S-REL-0/S-REL-10/S-REL-12/S-REL-17。无关系 GT 时只能报内部自洽率，
> **不得冒充 P/R**（spec §1.4）。

## 1. 目的与边界

- 关系 P/R 不能由 note-level truth 推导（spec §1.4），所以先要有关系 GT；本协议给出"标什么、
  怎么标、怎么存、怎么验、怎么切分"五件事的可执行版本。
- GT 只用于**评分**，不进入拟合/阈值选择；参数按来源/曲/页切分，真实页只验收（spec §0 第 6 条/§5.4）。
- 本协议只覆盖**关系 GT**；小节/音符级 truth 仍用 `corpus/truth/*.gp5` 与
  `out/preview/hanabi/class5-full/打上花火-class5-full-truth.gp`，二者不混用（见 §9）。
- 术语：**节点 = 符号/虚拟 onset**，**边 = 关系**，**GT = 人工或 truth 派生出的唯一事实**。

## 2. 关系语法（spec §1.3/§1.4 的可执行展开）

### 2.1 节点类别闭集（与 spec §1.1 一致）

`head / stem / beam_segment / beam_group / flag / rest / dot / accidental / tie_arc / tab_block / chord`

- `chord` 是**虚拟 onset 节点**（同 onset 弦集合），不是检测器字形；`beam_group` 是组级节点；
  `tie_arc` 只是弧线候选，`tie` 只作关系边（spec 评审裁决）。
- **key 模式**（truth GP5 可派生）只出现 `head / tab_block / chord` 三类；**bbox 模式**（人工视觉
  标注）出现 `head / stem / beam_segment / beam_group / flag / rest / dot / tab_block`
  （`tie_arc` 可选标注，不参与边指标）。

### 2.2 边类型闭集与端点合法性（必须与 spec §1.3 逐字一致）

| edge_type | 方向（source → target） | 端点类别对 | 每个节点的基数/互斥 |
|---|---|---|---|
| `head-stem` | head → stem | head ↔ stem | 每个 head 至多 1 条 support；stem 可接多个 head（和弦共享） |
| `stem-beam` | stem → beam_segment | stem ↔ beam_segment | 一个 stem 可接多个 segment（多层梁） |
| `beam-group` | beam_segment → beam_group | beam_segment ↔ beam_group | 每个 segment 恰好 1 组；组可含多个 segment |
| `flag-stem` | flag → stem | flag ↔ stem | 每个 flag 恰好 1 条；有梁的 stem 不得有 flag 边 |
| `tab-note` | tab_block → head | tab_block ↔ head | 每个 tab_block 恰好 1 head；每个 head 恰好 1 tab_block |
| `rest-tab` | rest → tab_block | rest ↔ tab_block | 只在"同 onset/x 位置 rest 与 TAB 数字冲突"时标正例 |
| `dot-attach` | dot → head/rest | dot ↔ head / dot ↔ rest | 每个 dot 恰好 1 宿主；宿主至多 2 个 dot（双附点） |
| `tie` | 前 head → 后 head | head ↔ head | 按时间方向；出度/入度 ≤1；链无环（中继音可同时是目标与起点） |
| `chord-member` | head → chord | head ↔ chord | chord 至少 2 个成员；每个 head 至多属 1 个 chord |

- 边**只能**在表的合法类别对之间连；跨类（如 head↔rest）一律无效。
- 图层的 `status` 只回答"这条边是否被证据支持"：`support | negative | neutral`；决策层
  `accepted | abstained | conflict` 用独立字段 `decision`，两层不共用一个字段（spec §1.2）。
- 关系 GT 只记录**事实**，不记录决策：GT 边的 `decision` 一律为 `null`。
- 系统级约简顺序、alternative/exclusion 属于运行时策略，不写进 GT；GT 只回答"这一对按协议成立/
  不成立/未判定"。

## 3. 标注对象与样本

### 3.1 对象（locked；当前批准范围）

| # | 对象 | 来源/模式 | 范围 | 切分 | 备注 |
|---|---|---|---|---|---|
| A | 花火页 1（关系 GT） | key（truth GP5 机械派生 + 20% 人工抽检） | `corpus/truth/打上花火.gp5` 小节 1–51（印刷 1–51） | held-out（验收页） | 与历史"页 1 51/51+88/88"同一口径 |
| B | 花火 4 帧整曲（关系 GT） | key（用户修正 truth 机械派生 + 抽检） | `out/preview/hanabi/class5-full/打上花火-class5-full-truth.gp` 小节 1–107 | held-out（验收页） | 用户手写/修正的 truth，历史整曲验收口径 |
| C | 花火页 1（视觉 bbox） | bbox（人工） | class-5 拼页系统 1–4（display 1–24 = 印刷 1–51） | held-out | head-stem/rest-tab/flag-stem/stem-beam 的主要来源 |
| D | 花火 4 帧整曲（视觉 bbox） | bbox（人工） | class-5 拼页 13 系统 / 69 格（display 1–69） | held-out | stem-beam/beam-group/dot-attach 的主要来源 |
| E | 雨爱页 1（视觉 bbox，OOD） | bbox（人工，无 truth） | 雨爱滚动拼页系统 1–5（display 1–30） | held-out（OOD） | truth 待补；只能当 OOD 抽样，不能当训练 |
| F | 和弦 / TAB 技法 | key（人工抄 TAB）或 bbox | 待补含和弦页 | 未锁定 | 现有语料不可得，见 §4 |

- **标注图像冻结**：bbox 模式必须记录图像路径 + sha256；标注开始后不得替换图像/裁片，否则 bbox
  坐标失效。C/D 的标注输入与 sha 见 §3.3；E 见 §3.3。
- **切分锁定与 sha**：A–E 全部为 held-out（验收页），不参与任何阈值/权重/校准选择；训练集当前为空
  （关系 GT 不训练模型，只需验收分母）。后续如新增标注页，先登记 split 再标。
- **同页既调参又报指标一律无效**（spec §4.1/§5.4）：任何阈值/权重/操作点不得用 A–E 的 GT 选。

### 3.2 每关系样本目标与真实可得量（2026-11-11 实测）

目标"每关系 ≥30 组"来自 S-REL-0/plan P0 第 2 项；"组"= 一条 GT 边。数字为 truth 机械统计，
`*` 为按 dump 时值估计的候选量（非 GT，仅用于估标注工作量）：

| edge_type | 模式/来源 | 页 1（A） | 整曲（B） | 30 组门槛 | 现状 |
|---|---|---|---|---|---|
| `tab-note` | key（truth 派生） | 88 | 303 | ✓ | **已完成**（A/B 均已产出） |
| `tie` | key（truth 派生） | 23 | 56 | 页 1 不足 30；整曲 ✓ | **已完成**，页 1 降级记录 |
| `chord-member` | key（truth 派生）/ 人工 | 0 | 0 | ✗ | **blocked**：四曲 truth 和弦 onset 全 0 |
| `head-stem` | bbox（人工） | 88* | 303* | ✓ | 待人工（C） |
| `rest-tab` | bbox（人工） | 33* | 53* | 页 1 ✓ | 待人工（C；整曲可选） |
| `dot-attach` | bbox（人工） | 23–24* | 67* | 整曲 ✓；页 1 不足 | 待人工（D） |
| `stem-beam` | bbox（人工） | 16* 段 | 57* 段 | 页 1 不足；整曲 ✓ | 待人工（D） |
| `beam-group` | bbox（人工） | 9* 组 | 31* 组（其中 26 组合法 8+16 混合） | 整曲 31 组（贴线） | 待人工（D，边界风险） |
| `flag-stem` | bbox（人工） | 10* | 27* | ✗（27<30） | 待人工，**降级**：仍需标，但记录不足 30 |
| TAB 技法（slide/hammer/pull/bend/harmonic/dead） | 无 edge_type 承载 | 0 | 0 | ✗ | **降级为 0**，见 §4 |

- `23–24`：A 的 truth 源（corpus truth）页 1 附点拍为 24，B 的 truth 源（用户修正 truth）页 1 为 23。
- 页 1 的 `tie` 只有 23 条（<30）：记录降级，不硬凑；整曲 56 条满足门槛。
- 雨爱（E）无 truth：检测基线量级为 465 heads / 493 stems / 75 tie 候选 / 5 flag / 41 dot / 20 rest
  （spec §5.3，非 truth，不能当分母）。`flag-stem` 在雨爱全曲仅 5 个，**不可达 30**，只作 OOD 抽样。

### 3.3 标注输入（图像/切图，实测 sha）

**花火页 1（C）与花火整曲（D）**：

| 项 | 路径 | sha256 | 说明 |
|---|---|---|---|
| 拼页图 | `out/preview/hanabi/class5-full-v6/class5-page01.png` | `c457b1d34f6ca03764cf53d722e7e31572904e0497c84efbd1b2669c70c6dc6d` | 2560×5374，13 系统 / 69 格；v6 交付代 |
| system 映射 | `out/preview/hanabi/class5-full-v6/system-map.csv` | `3f8d310fab6cc8547b87b869a84011543b91a46a8546badffa32015a31f8ced4` | 13 行，含 sourceFrame/printed/stitchY |
| 格裁片 | `out/tmp/e2e/v6/page01/crops/*.png` + `crops.json` | crops.json `0bec9036d04d4b92c3d6b95393cd85be1d9eb3b9f733c6897d98c1402987bb95` | 65 个格裁片；`box` 是**拼页像素坐标**（可直接作为 bbox 参考） |
| pageset | `out/tmp/e2e/v6/pageset.json` | `fd5414135bd34e9234374220788e4d078741070e1fdc946a44a2b5e433ef3f39` | 13 系统/69 格的 x0/x1、y0/y1；4 个缺裁片格用它补裁 |
| 原始帧 | `out/tmp/frames/1..4.png` | `78dd3ceb…`、`7116a963…`、`c880cf1d…`、`27b676a0…`（全 64 位见 worklist） | class-5 输入；system-map 的 sourceFrame 指到这里 |

缺裁片的 4 格：`01s01p07`、`01s02p05`、`01s03p05`、`01s09p05`（都是系统末格）。标注时按
`pageset.json` 的格 x0/x1 与系统 y0/y1 从拼页图补裁，坐标仍用拼页像素；或直接在拼页图上标。

**雨爱页 1（E）**：

| 项 | 路径 | sha256 | 说明 |
|---|---|---|---|
| 拼页图 | `out/preview/yuai/class5-full/class5-page01.png` | `e109d579f6a842d0a219706cb1795b4d2c83f6c3e992b469ac83681870081211` | 2169×5135，17 系统 / 84 格 |
| 格裁片 | `out/tmp/yuai/full/page01/crops/*.png` + `crops.json` | crops.json `2cc1d097e2e45ebecc848f6e150161ad88a8928332fda253f8091c2badbe3573` | 83 个格裁片；缺 1 格 `01s06p04` |
| pageset | `out/tmp/yuai/full/pageset.json` | `387e6cd3b0485d9c5ea5356480969c576fdc65df3b5386809d5884c7740ecda1` | 17 系统/84 格 |
| 原始帧 | `out/tmp/yuai/frames/01..07.jpg` | 见 `out/tmp/yuai/full/input.json` 的 inputSha256 `5a15a39c…` | 7 帧滚动截图 |

> `out/tmp/**` 是未跟踪中间产物，可能被重冻/清理。**bbox 标注开始前先把上表 sha 抄进标注记录**；
> 若 canonical 重冻（task-3）产出新拼页图，sha 变化 → 旧 bbox 作废，必须按新图重标或做坐标映射。

**干净页缺口**：class-3 的干净页 1 图（`打上花火#1.png`，3 页中的 1/3、印刷 1–51）**不在当前工作区**。
若找回该图，应优先用它做页 1 的 bbox 标注（更高清），并另建 GT 文件、记录新 image sha；不得与
class-5 拼页坐标混用。`out/analysis/ai-guide-打上花火/systems/sys01..13.png` 只是系统级浏览图
（坐标基于帧，不是拼页），不能直接当 bbox 坐标系。

## 4. 两种 GT 来源：可机械派生 vs 只能人工

| edge_type | key 模式（truth GP5 机械派生） | bbox 模式（人工视觉标注） | 本任务处理 |
|---|---|---|---|
| `tab-note` | 可派生：每个发声 note = head + tab_block + 1 条边 | 可人工（需对齐 TAB 数字与符头） | 已派生（A/B） |
| `chord-member` | 可派生：同 beat ≥2 note → chord + 成员边；**但当前样本 0** | 可人工：从 TAB 同 x 多数字抄 key，或画 chord onset bbox | **blocked**（见下） |
| `tie` | 可派生：`tie`(isTieOrigin)/`tieFromPrevious` 配对 | 可人工（弧线 + 两端符头） | 已派生（A/B） |
| `head-stem` | 不可派生（truth 无 bbox/stem 归属） | 必人工 | 待人工（C） |
| `stem-beam` | 不可派生（truth 只有时值，无梁段） | 必人工 | 待人工（C/D） |
| `beam-group` | 不可派生（合法 8+16 混合判据本身要人工定） | 必人工 | 待人工（D） |
| `flag-stem` | 不可派生（truth 无符尾） | 必人工 | 待人工（D，降级） |
| `rest-tab` | 不可派生（truth 的 rest 无 bbox，TAB presence/空档需图像） | 必人工 | 待人工（C） |
| `dot-attach` | 不可派生（truth 只有 dots 计数，无 bbox/宿主视觉归属） | 必人工 | 待人工（D） |

**和弦 blocked 的依据（2026-11-11 实测）**：`corpus/truth/` 四曲（ND 352 音 / Клетка 480 /
老人与海 111 / 打上花火 305）与用户修正 truth（303 音）**同 onset 多音组全部为 0**。spec §8.1
"需补页"在此确认成立：在补到含和弦的页/曲之前，`chord-member` 只写规则与单测，**不报 P/R**。

**TAB 技法降级**：plan/S-REL-16 要求 slide/hammer/pull/bend/harmonic/dead，但 ① spec §1.3 的
9 类 edge_type 没有技法类；② `tools/dump.mjs` 不导出 technique（只有 string/fret/pitch/tie/
staccato）；③ 检测器目前只有 slide/X/tie。因此本版 GT **不含技法边**（样本 0，记录降级）；
补全需要先扩本体/edge_type 与 dump 字段，属于 P1/P2 的单独任务，不在本协议硬造。

## 5. GT 文件格式 v1（JSON）

### 5.1 顶层字段

| 字段 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `version` | int | ✓ | 本格式版本，当前 `1` |
| `corpus` | str | ✓ | GT 语料名，如 `hanabi-page1` / `hanabi-class5-full` |
| `mode` | str | ✓ | `key` 或 `bbox` |
| `split` | str | ✓ | `train / val / heldout`（A–E 全部 heldout） |
| `scope` | obj | ✓ | `{"measures":[first,last],"edgeTypes":[…],"complete":true|false}`；bbox 模式另加 `systems:[first,last]`（见下） |
| `source` | obj | ✓ | 见 §5.2 |
| `nodes` | list | ✓ | 节点数组，见 §5.3 |
| `edges` | list | ✓ | 边数组，见 §5.4 |
| `counts` | obj | ✓ | `{"nodes":{kind:n,...},"edges":{edge_type:n,...}}`（含 0 也要列全） |
| `samples` | obj | 建议 | 机械样本量：`measures/beats/rests/notes/dottedBeats/chordOnsets/tiePairs/notesByDuration` |
| `degraded` | list | 建议 | 不可达/不足门槛的关系及原因：`[{edge_type,count,reason}]` |
| `unresolved` | list | 建议 | 派生时配不上/缺字段项：`[{reason,measure,beat,string,fret}]`（不造边） |
| `annotation` | obj | ✓ | `{annotators:[…], adjudication:"…", iaa:null|{metric,value,scope,n}}` |

**`scope` 的 `edgeTypes` / `complete`（与 P0-metrics 的约定，2026-11-11 对齐）**：

- `edgeTypes` 只列**本文件实际有 GT 边的类型**（`counts.edges[edge_type] > 0` 的项）；0 条的类型
  写进 `degraded`、**不进** `edgeTypes`。这样检测侧不会因为"GT 没标这个类型"被算成全 FP。
- `complete=true` 表示该 scope 内 `edgeTypes` 列出的类型是**完整事实**（key 模式 truth 派生一律
  true；bbox 人工只有标注区域闭包完成、双人裁决/IAA 通过后才能置 true）。只有
  `complete=true` 且类型在 `edgeTypes` 里的，才允许报该类型的 precision/recall；
- `complete=false`（人工标注未标全、只标了部分关系/部分系统）时，该类型**只能报检测侧
  （detectSide）统计**（检测计数/内部自洽率/排序分布），**不得报 P/R**；下游
  `relations-{corpus}.json` 必须把 `GT.scope` 映射成 artifact 的 `gtScope{edgeTypes[],complete}` /
  `gtComplete`（spec §5.1.3）——类型不在 `gtScope.edgeTypes` 内或 `gtComplete=false` 时该类型
  `scored=false`、`tp/fp/fn/denominators=null`，只报 `detectSide` 与 `reason`，否则按无效 artifact
  处理。
- 例子：本任务两个 key GT 的 `scope` 为
  `{"measures":[1,51],"edgeTypes":["tab-note","tie"],"complete":true}`（chord-member 0 条 → 只进
  `degraded`）；bbox 模板在标注完成前为 `"edgeTypes":[],"complete":false`。

### 5.2 `source`

| 字段 | 说明 |
|---|---|
| `kind` | `truth_gp5`（机械派生）或 `manual`（人工标注） |
| `path` | 来源文件：truth GP5/GP（key 模式）或**标注输入图像**（bbox manual，与 `image.path` 相同） |
| `sha256` | 来源文件 sha256（**必填**，不得伪造；文件不在就报错退出）；bbox manual 即图像 sha |
| `dumpPath` / `dumpSha256` | key 模式专用：`tools/scores.py dump` 的 JSON 与其 sha256 |
| `image` | bbox 模式必填：`{path,sha256,width,height}`，bbox 坐标属于该图 |
| `derivedBy` / `ruleVersion` | 机械派生时写工具与规则版本（`tools/relation_gt.py` / `key-1`） |

### 5.3 `nodes[]`

```json
{"id": "h1", "kind": "head", "key": {"measure": 17, "beat": 1, "string": 2, "fret": 2}}
```

| 字段 | 说明 |
|---|---|
| `id` | 字符串，文件内唯一；机械派生用 `h{seq}`（head）/`t{seq}`（tab_block）/`c{seq}`（chord），按遍历顺序编号 |
| `kind` | §2.1 闭集之一 |
| `key` | key 模式必填，见 §5.5；bbox 模式省略（≈null） |
| `bbox` | bbox 模式必填：`[x0,y0,x1,y1]` 像素、左上原点、半开区间，坐标系是 `source.image` |
| `score` | GT 不写（检测分只属于运行时；省略 == null） |

### 5.4 `edges[]`

```json
{"edge_type": "tab-note", "source_id": "t1", "target_id": "h1", "status": "support", "decision": null}
```

| 字段 | 说明 |
|---|---|
| `edge_type` | §2.2 闭集之一（必须与 spec §1.3 逐字一致） |
| `source_id` / `target_id` | 必须引用本文件 `nodes` 中存在的 id；方向按 §2.2 |
| `status` | `support`（关系成立）/ `negative`（明确不成立，仅人工标注用）/ `neutral`（未判定，不进 P/R 分母） |
| `decision` | GT 恒为 `null`（决策态只属于运行时） |
| `score`/`margin`/`evidence` | GT 不写（那是检测侧字段） |

**省略规则**：`bbox`/`key` 只写对应模式的那一个，另一个省略（等价 null）；`score` 一律省略。
读取方必须把缺省字段当 null，不得按"字段缺失"报错。

### 5.5 `key` 语义（key 模式匹配的精确键，spec §5.1.1）

| 字段 | 语义 |
|---|---|
| `measure` | truth dump 的 `measure.index`（1 基；花火与印刷号一致，别的曲不一定一致） |
| `beat` | 该小节内第几个 **dump beat**（1 基，按 dump 顺序，**包含休止**；不是乐理拍号，也不是去掉连音后的 attack 序号） |
| `string` | 弦号，1 = 顶线 = 最高音弦（项目约定；贝斯 4 弦时 1–4） |
| `fret` | 品位整数，0 品是有效音 |

chord 虚拟节点的 key 为 `{"measure":m,"beat":b,"string":null,"fret":null}`。key 模式匹配按
`(measure,beat,string,fret)` 精确相等（spec §5.1.1），四个字段任一缺失 → 记 `unresolved`，
**不得补造**。

### 5.6 校验规则（生成/回写前后都要过）

1. `json.loads` 通过（UTF-8，中文不转义）。
2. `edge_type` ∈ §2.2 闭集；`kind` ∈ §2.1 闭集；`source_id/target_id` 均存在。
3. 同 `kind` 下 `key` 不重复；chord 节点成员 ≥2 且每个 head 至多属 1 个 chord。
4. 方向/基数符合 §2.2（head 的 head-stem 至多 1；tie 入/出度 ≤1；不许 time 反向成环）。
5. `bbox` 坐标在 `source.image` 的宽高内且 x0<x1、y0<y1；节点 bbox 不满足 IoU 下限时人工复核。
6. `counts` 与数组实际长度一致；`degraded` 里记了 0 样本的关系不得再出现该类型 support 边。
7. status 只用 `support|negative|neutral`；出现 `accepted/abstained/conflict` 即校验失败（决策态串层）。
8. `scope.edgeTypes` 必须等于 `counts.edges` 中 >0 的项（0 条的类型只能出现在 `degraded`）；
   `complete=false` 时下游只允许 detectSide 统计、不得报 P/R。
9. GT 文件 sha256 写进下游 `relations-{corpus}.json` 的 `gt:{path,sha256}`（spec §5.1.3）。

### 5.7 GT 与指标产物的关系

GT 是 `relations-{corpus}.json` 的**输入**，不是指标产物。指标侧必须：节点先匹配（bbox 用
class-aware IoU + 最大权二分，key 用精确键，spec §5.1.1）、未匹配检测记 FP、未匹配 GT 记 FN、
两种 mode 不混算同一分母；无 GT 时 `gt:null` + 只报内部自洽率（spec §5.1.2）。另外：
**只有 `complete=true` 且该 `edge_type` 在 `scope.edgeTypes` 里时才报 P/R**；否则（GT 没标这个类型/
没标全）该类型 `scored=false`、`tp/fp/fn/denominators=null`，只报 `detectSide` 与 `reason`
（spec §5.1.3），并把 `gtScope/gtComplete` 原样抄进 artifact，防止假 FP。

## 6. key 模式派生规则（`tools/relation_gt.py`，ruleVersion `key-1`）

输入：`tools/scores.py dump <truth.gp|gp5> -o out.json` 的 JSON。只做机械可得的边：

1. **tab-note**：每个非休止 beat 的每个 note（按 `(string,fret)` 排序）→ 1 个 `head` 节点 +
   1 个 `tab_block` 节点（同 key）+ 1 条 `tab_block → head` 的 `tab-note` support 边。
2. **chord-member**：同一个 beat 内 note ≥2 → 1 个 `chord` 虚拟节点 + 每个 head 一条
   `head → chord` support 边；单音 beat 不建 chord（避免平凡关系）。chord 数为 0 时写 `degraded`。
3. **tie**：按 traverse 顺序、每弦一个 LIFO 栈：note 带 `tie`（`isTieOrigin`）入栈；note 带
   `tieFromPrevious`（`isTieDestination`）出栈配对，pair 成 `tie` support 边（前 head → 后 head，
   可跨小节）。只有一端、或目标无来源 → 记 `unresolved`（`tie_origin_without_destination` /
   `tie_destination_without_origin`），**不造边**。
4. 休止、`--measures` 范围外、缺 `string/fret` 的 note：不派生 key（缺字段记 unresolved），
   不猜。
5. 排序/确定性：节点按 (measure, beat, string, fret) 遍历顺序编号；一条边一行（文件仍是单个 JSON
   对象）便于 diff；同一 dump 两次派生应字节一致。空 truth（无度量）→ 0 节点 0 边 + degraded，
   **不报错、不硬造**。

复现命令（PowerShell，仓库根）：

```powershell
$env:ALPHATAB_PATH = "E:\Workspace\AIAOMR\tools\gpverify\node_modules\@coderline\alphatab\dist\alphaTab.core.mjs"
.venv/Scripts/python.exe tools/scores.py dump "out/preview/hanabi/class5-full/打上花火-class5-full-truth.gp" -o _scratch/protocol/dump-hanabi-user-truth.json
.venv/Scripts/python.exe tools/relation_gt.py --dump _scratch/protocol/dump-hanabi-user-truth.json --out _scratch/protocol/gt-hanabi.json --corpus hanabi-class5-full --source "out/preview/hanabi/class5-full/打上花火-class5-full-truth.gp" --split heldout
.venv/Scripts/python.exe tools/scores.py dump "corpus/truth/打上花火.gp5" -o _scratch/protocol/dump-hanabi-corpus-truth.json
.venv/Scripts/python.exe tools/relation_gt.py --dump _scratch/protocol/dump-hanabi-corpus-truth.json --out _scratch/protocol/gt-hanabi-page1.json --corpus hanabi-page1 --source "corpus/truth/打上花火.gp5" --measures 1-51 --split heldout
```

- Node 缺失时 `tools/dump.mjs` 会输出 `{"available":false}`，工具必须报错退出（不伪造）。
- `_scratch/` 是一次性目录；正式留档的 GT 在 `out/analysis/structural-scoring/`（未跟踪，sha 见 §8）。

## 7. bbox 模式人工标注规范

1. **坐标**：`[x0,y0,x1,y1]` 像素、拼页图左上原点、半开区间；必须以 `source.image.sha256` 冻结。
   用 `page01/crops/crops.json` 的 `box` 把格裁片上的局部坐标换算回拼页坐标（阈值取包裹字形的最小框）。
2. **节点**：按 §2.1 类别标；`head` 标符头墨迹外接框；`stem` 标整根符干；`beam_segment` 标单根梁段；
   `beam_group` 标组包围盒（`null` 允许？**不允许**：bbox 模式节点必须带 bbox，组用 union box）；
   `flag` 标符尾；`rest` 标休止字形；`dot` 标附点墨点；`tab_block` 标 TAB 数字字形（两位数取整组）。
3. **边**：按 §2.2 类别对与基数标；**closed-world**：在 `scope` 内，所有符合 §2.2 的候选配对都必须
   判定为 support 或 negative（至少对已出现节点），未判定才用 neutral（neutral 不进 P/R 分母但会
   降低 coverage）。禁止"只标我看到的"导致负例缺失。
4. **head-stem**：每个符头必须判定；和弦共享符干时每条 head→stem 都标。有头无干/有干无头不造边，
   记为"该节点无对应边"（检测侧会因此被记 FP/FN）。
5. **stem-beam / beam-group**：先标 beam_segment，再标组；同一 stem 多层梁有多条 stem-beam；
   每段只属一组。**合法 8+16 混合**：segments 在同一组内层数不同但时值组合符合谱面写法时标 support，
   并在标注笔记写"混合合法/错连"；判据定稿前这张表只作样本，不报一致率。
6. **flag-stem**：有梁符干不得有 flag 边；符尾钩数（1/2/3）写在标注笔记，不新增 edge_type。
7. **rest-tab**：对该页所有 rest 节点判定同 onset/x 是否有 TAB 数字：有且视觉重叠 → 1 条
   `rest → tab_block` support 边（冲突正例）；TAB 空档 → 不造边（隐含负例）。空档没有节点，
   **不得**把"空档"当 tab_block 硬造。
8. **dot-attach**：每个 dot 一条；宿主可为 head 或 rest；双附点两条。
9. **tie**：bbox 模式也可像 key 模式一样"人工抄 key"（mode=key + source.kind=manual），用于
   truth 不可用的页（如雨爱）；弧线用 `tie_arc` 节点可选（只作证据，不参与边指标）。
10. **标注时不看检测输出**：只看图像 + 本协议规则 + 页的 truth key 表（若该页有）；避免确认偏差。
11. **格式样例**：`out/analysis/structural-scoring/gt-hanabi-page1-bbox-TEMPLATE.json`（页 1）与
    `gt-hanabi-full-bbox-TEMPLATE.json`（整曲）只是空模板（`_template: true`，不是 GT），
    拷贝后填 `nodes/edges`；逐系统清单见 `ANNOTATION-WORKLIST.md`。

## 8. 双人标注、裁决与 IAA

### 8.1 流程

1. 冻结标注输入（图/裁片 sha）→ 2. 两人**独立盲标**（互不可见、不看检测结果）→ 3. 按 §5.6 校验
   各自文件 → 4. diff（边集合/端点/bbox IoU/节点 kind）→ 5. 第三人或 Lead 逐条裁决 → 6. 计算 IAA
   → 7. 回写 `annotation{annotators, adjudication, iaa}` 与 GT sha → 8. 登记到 worklist 的"已完成"
   与下游 `relations-{corpus}.json` 的 `gt` 字段。

### 8.2 一致性指标与门槛

- **边级**（主指标）：在标注区域内枚举"任一标注者标出的合法候选配对"，把每人的判定映射为
  `support vs non-support`，计算 **Cohen's κ**：
  `κ = (p_o − p_e) / (1 − p_e)`，`p_o` = 两人判定相同的候选比例，`p_e` = 按各自 support 边际概率
  算出的期望一致率；同时报告一致率 `p_o`。
- **节点级**：按类别 + bbox IoU（阈值 `T_MATCH`，登记 `docs/detectors.md`）匹配后，kind 一致率与
  bbox IoU 中位数。
- **门槛**：
  - 每个关系 `κ ≥ 0.80` 且一致率 `≥ 0.90` 才算通过；
  - 确定性几何边（head-stem/dot-attach/tie 端点）要求一致率 `≥ 0.95`；
  - `0.60 ≤ κ < 0.80` → 分歧全额裁决后重算；`κ < 0.60` → 该关系该页重标；
  - 节点 bbox IoU 中位 `< 0.90` → 复核坐标换算（多半是裁片 offset 错）。
- key 模式 GT 不要求双人全标，但必须做**抽检**：第二人从图像重抄 ≥20% 音符的
  `(measure,beat,string,fret)`，与 truth key 比对；错误 ≥1 个 → 修 truth 后重派生。抽检记录并入
  `annotation.adjudication` 文本（本版 `annotation` 只有 `annotators/adjudication/iaa` 三个字段）。

### 8.3 禁止事项

- 同页既调参又报指标（spec §4.1）；验收页不参与阈值/权重/校准选择。
- 用检测输出生成 GT（自证循环）；用 truth note 反推 bbox。
- 两种 mode 混进同一指标分母；`status` 与 `decision` 混用。
- 为凑 ≥30 组把同一关系重复计数（一组 = 一条边；同一对多边分别算条数）。

## 9. 当前已产出 GT 与复现

| 文件 | corpus | mode | scope/complete | 计数 | 字节 | sha256 |
|---|---|---|---|---|---|---|
| `out/analysis/structural-scoring/gt-hanabi.json` | `hanabi-class5-full` | key | m1–107；edgeTypes `[tab-note,tie]`；complete=true | 606 节点 / 359 边（tab-note 303、tie 56、chord 0） | 85367 | `2a9463c1e13d51ab008c1fdc6062eae1377cc54d841ba994851403ba893ebdf4` |
| `out/analysis/structural-scoring/gt-hanabi-page1.json` | `hanabi-page1` | key | m1–51；edgeTypes `[tab-note,tie]`；complete=true | 176 节点 / 111 边（tab-note 88、tie 23、chord 0） | 25874 | `136c18371fb401b8b500e61975fc613474ab8ca8b8074b98c7f0a70e6f192c1a` |

- `edgeTypes` 只列实际派生出的类型：两文件 chord-member 均为 0 条 → 只进 `degraded`、不进
  `edgeTypes`；`complete=true`（truth 是全曲事实）。下游按 §5.7 的门报 P/R。

- 来源 sha：花火用户修正 truth `c1d2e1ac5ce750ce770d1e62bc30485308dde52c8e4665dc7f41a82316ddc7f5`；
  `corpus/truth/打上花火.gp5` `1d03217bd8913404206b6d49daf214087a8324a03b11bfc61352f9b6939a7b1e`。
- 两文件均为 `tools/relation_gt.py` 机械派生、`unresolved=[]`、`degraded` 只含 chord-member；
  人工标注列（annotators/adjudication/iaa）留空待补。
- **两份 truth 不是同一版本**：逐 beat 对比，18 个小节不同（28、53、55、59、62、63、66、69、70、
  71、85、87、89、90、93、97、101、105），其中 **m28 在页 1 内**。所以 A（页 1，corpus truth）
  与 B（整曲，用户修正 truth）的 key GT 不可互相代替，也不可合并同一分母；页 1 验收沿用 corpus
  truth 口径、整曲沿用用户修正 truth 口径，这一分工与历史 `current-state` 记录一致。若以后统一
  truth 版本，两份 GT 都要重派生并重冻 sha。

## 10. 与 spec/计划的冲突点与待定项

1. **`tab-note` 端点写法**：spec §1.3 写 `tab_block ↔ head/note`，但 §1.1 的 node kind 闭集没有
   `note`。本协议统一用 `head` 节点（GT 不出现 `note` kind）；建议 spec 把端点收敛为 `tab_block ↔ head`。
2. **`rest-tab` 的"空档"端点**：spec §1.3 端点是 `rest ↔ tab_block/空档`，但"空档"不是节点。
   本协议规定：空档 = 隐含负例（不造节点/边），正例只标"rest 与 TAB 数字冲突"。建议 spec 明确。
3. **"人工标注"与"机械派生"的关系**：spec §1.4 写"关系 P/R 需人工标注至少 1 页/关系 ≥30 组"；
   本协议把 GT 分成 key 机械派生（tab-note/chord-member/tie）与 bbox 人工两类，机械派生仍需按
   §8.2 做抽检。建议 spec §1.4 补这句，避免"必须人工"卡住可派生的关系。
4. **和弦样本为 0**：spec §8.1 说"需补页"，本任务确认四曲 + 用户 truth 全部 0 和弦 onset，
   现有语料确实补不出；chord-member 在补到含和弦页前不可测，只保留规则/单测。
5. **TAB 技法无 edge_type**：spec §1.3 的 9 类闭集不含技法，`tools/dump.mjs` 也不导出 technique。
   本版降级为 0，待 S-REL-16 扩本体后再标（需同时改 spec/闭集/dump）。
6. **spec §1.3 的 `tie` 与 `tie_arc`**：已按评审裁决执行（节点 `tie_arc`、边 `tie`），本协议一致。
7. **旧设计稿冲突**：`docs/plan-measure-score.md` 的 0–100 总分/85/55 三档/A6/A8/adjudicate/
   `RhythmBeat.confidence` 已按 S-REL-17 标 superseded（该文件顶部有逐条映射表），不再作为依据。
8. **页 1 的干净图缺失**：class-3 干净页 1 图不在工作区；当前只能用 class-5 拼页做 bbox。
   若找回干净图，坐标口径不同、必须另存 GT。

## 11. 风险与未完成

- **truth 版本漂移**：A/B 两个 truth 源已不同版（§9）；新 truth 到位 → 重派生、重冻 sha、
  重算页 1/整曲验收口径。
- **标注输入在 out/tmp**：`crops/pageset` 可能被清理或 canonical 重冻改写；标注前冻结 sha。
- **雨爱无 truth**：bbox 人工 GT 只能当 OOD 抽样，不能报"关系 P/R 的验收结论"；flag-stem 在雨爱
  <30 组。
- **beam-group 样本贴线**：truth 估计整曲 31 组，若标注后有拆分/合并可能低于 30，需记录降级。
- **标注成本**：花火整曲 13 系统 / 69 格双人标注是主要工作量；先做页 1（head-stem/rest-tab），
  再做整曲（stem-beam/beam-group/dot-attach），按 worklist 分批。
- **未完成**：bbox 双人标注（C/D/E）与 chord/技法补页本任务不做；`tools/relation_gt.py` 不处理
  bbox 模式校验（由标注脚本/人工按 §5.6 检查）。

## 12. 变更记录

- 2026-11-11 v1.1：`scope` 对齐 P0-metrics 约定，改为 `{measures, edgeTypes, complete}`；
  key GT 重派生（complete=true、edgeTypes=[tab-note,tie]、chord 0 只进 degraded）；补充
  `complete=false` 只报 detectSide、不报 P/R 的口径；bbox 模板同步。
- 2026-11-11 v1：首版；A/B key GT 派生完成；bbox 标注对象、样本量、IAA 流程与 worklist 就位。
