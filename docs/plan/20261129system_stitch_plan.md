# V 截图跨帧系统行拼接计划（2026-11-29）

## 1. 背景与现状

V 类输入是视频截图，相邻帧有 1–3 个系统行的重叠，帧会滚动、帧顶/帧底会把系统行切半，播放器 UI、弹幕、半透明面板还会遮挡内容。purify 行模式目前的做法是：

1. 逐帧切出完整行和 partial 行；
2. 用内容驱动的帧序估计 + 相邻帧上下半行布局先验做配对；
3. partial 合并成功后去重、打包成页；
4. 合并失败曾经直接 `row_partial_dropped`，后来改为 `row_partial_unmerged` 并带 provenance；
5. 对未合并 partial 再做 `line_block_ncc` 覆盖证明，命中完整行的标 `row_partial_covered`。

17 图 da_shi 当前结果：

```text
51 complete rows + 2 merged partial rows + 5 covered partials
9 partials, 0 unmerged, 8 duplicates
-> 45 unique rows / 6 pages
skeleton: 45 systems / 188 measures
measure:  188 cells / 958 notes / 62 rests / abstain 0
```

这条链路已经能让 da_shi 得到 0 unmerged、45 unique rows，但仍有三个问题：

- partial 配对仍以帧序/局部布局为主，遇到“帧顶 TAB-only partial”“UI 遮挡掉 barline”“多帧重复 partial”时证据不足；
- 之前尝试过全局像素 dy 配准，V 的周期谱线 + UI 遮挡导致 7 个连通分量、consistency 0.30，目录 54 systems 而真实 45，属于不可用路线；
- 当前代码里因此留下了一套 785 行的 `row_catalog` 诊断层，只产生 warning、不参与输出。这是垃圾代码，开工前必须删除或明确隔离，不能继续扩大。

结论：拼接不需要全局坐标；需要的是**以完整行为权威、以结构证据配对残行、以帧序/重叠链剪枝、以全局分配避免贪心**的系统身份图。无证据的 partial 允许保持 unmerged，不猜测。

## 2. 目标与非目标

### 目标

- 每一个真实系统行，在输出中最多出现一次；优先使用完整行观测。
- 只有在结构证据充分时，才把 staff 半行与 TAB 半行拼成完整行。
- 用帧序/重叠链把候选从 O(n²) 剪到 O(n·k)，剩余小候选集用最大权匹配一次分配。
- 完整行优先：任何 partial 如果已被完整行覆盖，只做覆盖证明，不参与配对。
- 无证据的 partial 保持 `row_partial_unmerged`，带帧、band、缺失半行与原因，不静默丢、不强行拼。
- 输出额外的**拼接完整性报告**：每个系统是否有完整观测、是否被覆盖/合并、哪些行没有印刷号、哪些行顺序是插值推断的。
- 保持 hanabi / stay_with_me / yuai 有序路径逐字节不变；P/hanabi skeleton/measure 不变；ctest 7/7、全量 assessment 9/9。

### 非目标

- 不做跨帧像素级全局 dy 配准；不恢复 `row_catalog` 作为输出路径。
- 不做 OCR；不依赖 skeleton 的印刷号结果反向喂 purify（保持层间契约）。
- 不在本轮做“把多页拼成一张超大图”的视觉输出；本轮只保证行/页顺序与完整性报告，大图由 review/CLI 后续接。

## 3. 设计原则

1. **完整行权威**：complete 行（staff=5、TAB=N、号行存在/清晰）是系统身份的一等公民。
2. **证据驱动**：配对必须有过硬结构证据（staff/TAB 线组、barline x、线距、质量），不能仅靠“帧序相邻”。
3. **无证据不猜**：结构证据不足就是 unmerged，不是失败。
4. **局部 n²、全局分配**：只对未被完整行覆盖的 residual partial 生成候选；候选再按帧序/重叠链剪枝；最后 Hungarian/最大权匹配，避免贪心抢配。
5. **可审计**：每个完整行/合并行/未合并行都有 provenance；每个输出行可回溯来源帧和 band。
6. **行为保持**：有序 V（hanabi 等）仍走旧路径；新逻辑只对 row_mode 生效。

## 4. 数据模型

建议在 purify 内部引入以下结构（不新增公共 API；仅内部头）：

```cpp
struct RowFragment {
    int frame = -1;                 // 输入帧索引
    int band = -1;                  // 帧内 band 索引
    int y0 = 0, y1 = 0;             // 帧内局部坐标
    bool complete = false;          // staff=5 && tab=N && number_row
    bool has_staff = false;
    bool has_tab = false;
    int staff_line_count = 0;
    int tab_line_count = 0;
    std::vector<float> staff_lines; // 局部 y
    std::vector<float> tab_lines;
    std::vector<int> barline_xs;    // 局部 x（可只取主 barline）
    double quality = 0.0;           // 清晰度/覆盖率/UI 遮挡评分
    double ink_coverage = 0.0;
    double ui_ratio = 0.0;
    RowContent content;             // 1D 投影/线块 NCC 用
    std::string content_hash;       // 去重辅助
};

struct RowIdentityEdge {
    int a = -1;                     // fragment index
    int b = -1;
    enum class Kind { kDuplicate, kComplement, kSameTypeUnknown };
    Kind kind;
    double score = 0.0;
    double barline_score = 0.0;
    double layout_score = 0.0;
    double content_ncc = 0.0;
    double quality_score = 0.0;
    bool frame_order_ok = false;
};

struct AssembledRow {
    std::vector<int> source_fragments;
    bool merged = false;
    bool covered = false;
    int seam_y = -1;
    double confidence = 0.0;
    // 来源帧/band/provenance 写入 warning
};
```

完整行去重用 `content_ncc + staff_line_count + tab_line_count`，不能只看高度/宽度；重复行允许有轻微缩放/偏移但 barline 序列必须一致。

## 5. 算法

### Phase 0：清理（开工第一件事）

在动逻辑之前删除垃圾代码，避免把新实现又叠在已废弃路径上：

- 删除 `row_catalog` 整套诊断层（`system_rows.cpp` 中约 785 行），包括：
  - `row_catalog_built` / `row_catalog_degraded` warning；
  - 全局帧配准、连通分量、catalog 构建、catalog 选源相关函数与常量；
  - 已废弃的全局帧偏移/分量诊断输出；
- 删除旧的 `row_partial_dropped` 分支/常量/文档残留（已被 `row_partial_unmerged` 取代）；
- 删除临时调试 env（`AIAOMR_*_DEBUG`）与只用于实验的 dump 告警；
- 删除未使用的 helper/常量，避免 `-Wunused` 和误导；
- 更新 purify_spec，删除 catalog 相关 warning，保留 `row_partial_merged/covered/unmerged`。
- 验收：py/CLI/spec 不再引用 catalog；purify tests 编译清理后全过；da_shi 输出行数/页 PNG 不变。

### Phase 1：Fragment 提取

- 对每帧按现有 `extract_bands_structured` 产出行 fragment；
- 标记 complete / staff_partial / tab_partial / unknown；
- 提取 staff/TAB 线局部 y、线距、barline x 列表、行内容 1D 投影；
- 计算 quality：清晰度（拉普拉斯）、内容墨迹覆盖率、UI 饱和色比例、TAB 线完整度；
- 注意 partial 的 `y0/y1` 只在本帧有效，不能跨帧直接比较。

### Phase 2：完整行归一与去重

- 对 complete rows 两两计算内容 NCC + 线结构一致性 + barline 序列；
- 用 union-find 合并重复观测，取 quality 最高的一份作为权威行；
- 完整行之间的顺序先按首次出现帧序，后续交给 skeleton 印刷号排序；
- 记录 `row_duplicate_dropped`（保留 provenance）。

### Phase 3：partial 覆盖证明（最高优先级）

- 每个 partial 先和权威完整行做 `line_block_ncc`（staff 半与 staff 部分比，TAB 半与 TAB 部分比）；
- 线 ID 对齐（staff 线 1..5 / TAB 弦 1..N）必须成立；
- 命中 threshold（建议 NCC ≥ 0.90 且 barline x 对齐）→ `row_partial_covered`，不再进入配对；
- 这一步会吃掉大多数“完整行也见过的 partial”，避免无意义硬拼。

### Phase 4：候选生成与剪枝（n² → O(n·k)）

只对**未被覆盖的 residual partial**生成候选：

1. 只允许 `staff_partial × tab_partial` 互补配对；
2. 帧序约束：staff 半通常出现在某帧底部，tab 半出现在后续帧顶部；只允许 `frame_b > frame_a`，或同一帧内明确上下关系；
3. 重叠链约束：只允许在内容重叠图上有路径/直接重叠的帧对；没有 overlap 的帧对不生成边；
4. 结构证据约束：barline x 对齐误差、staff/TAB 线距比例、TAB 弦数、quality 下限；
5. 同帧/同 band 不互补配对；
6. 剩余候选用 `frame_a` 的局部邻域窗口（例如 ±k 帧）做 n²，而不是全帧 n²。

### Phase 5：配对打分

建议打分（权重按实拍标定，禁止拍脑袋写死最终值）：

```text
score = w1 * barline_x_score
      + w2 * line_group_layout_score
      + w3 * frame_order_score
      + w4 * quality_score
      + w5 * number_row_evidence
      - w6 * ui_occlusion_penalty
```

- `barline_x_score`：Jaccard/最近距离，同一系统的竖线应重合；
- `line_group_layout_score`：staff 5 线距与 TAB 弦距的比值/相对位置与已知完整行分布一致；
- `frame_order_score`：是否满足“前帧底部 → 后帧顶部”；
- `quality_score`：两片段质量取 min，避免把糊帧拼进来；
- `number_row_evidence`：号行墨迹/位置存在性（不 OCR）；
- `ui_occlusion_penalty`：弹幕/播放器遮挡比例。

### Phase 6：全局分配

- 构建 bipartite graph：左侧 residual staff partials，右侧 residual tab partials；边权 = Phase 5 score；
- 只保留高于阈值的边；用 Hungarian / min-cost max-flow 一次分配；
- 每个 fragment 最多一条边；
- 允许 unmatched（dummy 节点），不强制所有 partial 都配对；
- 分配后检查冲突：同一系统不能有两个互补对；如果一个 partial 同时接近两个完整行，优先覆盖证明，不配。

### Phase 7：合成与验证

对每个 matched pair：

1. 用 staff 片段作上半、TAB 片段作下半，按线 ID 计算接缝 y；
2. 接缝必须落在空白带或线间，不穿符头/符干/梁；
3. 校验合成行：staff=5、TAB=N、barline x 连续、行高/线距合理；
4. 与权威完整行再去重一次（防止拼出重复系统）；
5. 成功 → `row_partial_merged`，warning 带来源帧/band、线 ID、接缝、置信度；
6. 失败 → `row_partial_unmerged`，保留 provenance，不输出合成行。

### Phase 8：排序/打包/完整性报告

- 行顺序仍由 skeleton 按印刷号排序；purify 只保证行内容完整与行集合唯一；
- 新增内部 `RowAssemblyReport`（dump 可选）：
  - 总 fragment 数 / complete / covered / merged / unmerged；
  - 每个输出行的来源帧/band/类型；
  - 没有印刷号的行列表（顺序靠插值）；
  - unmerged 的帧/band/缺哪一半/为什么无法配对；
- 报告只写 dump/report，不阻塞输出；unmerged 继续 warning。
- 如需“顺序完整图”，由 review/CLI 按 skeleton 排序后拼接 verified 行；unmerged/缺行显式留空，不假装连续。

## 6. 复杂度与性能

- 完整行去重：O(n_c²)，n_c 通常 40–60，可接受；
- 覆盖证明：O(n_partial × n_complete)，几十×几十；
- 候选生成：按帧序/重叠链剪枝后 O(n·k)，k 为局部帧邻域；
- Hungarian：候选边通常 < 100，O(k³) 可忽略；
- 总开销相对当前逐帧切行可忽略，不引入全局大矩阵。

## 7. 失败模式与处理

| 失败模式 | 处理 |
|---|---|
| 无完整行覆盖、无可信互补证据 | `row_partial_unmerged`，provenance，不硬拼 |
| 多个 partial 竞争同一系统 | Hungarian 全局分配 + unmatch dummy |
| 重复系统（同一内容多帧） | 完整行去重 union-find，保留 quality 最高 |
| 帧间无重叠 | 不生成候选；允许 unmerged |
| UI 遮挡 barline | 降低该边 score；quality 权重；不强行配 |
| 拼接后线/barline 不连续 | 放弃合成，unmerged |
| 拼接后与完整行重复 | 丢弃合成行，保留完整行 |

## 8. 实施任务拆分

### Task S1：清理 catalog 与旧 partial 分支（Phase 0）
- 写作用域：`src/purify/stitch/system_rows.cpp`、`system_internal.hpp`、`docs/spec/purify_spec.md`、`src/purify/tests/`；
- 验收：删除行数统计、无 catalog 引用、purify tests 全过、da_shi 输出不变。

### Task S2：Fragment 描述符与完整行去重
- 提取线 ID/barline/quality/content 描述符；
- complete 去重 union-find；
- 验收：da_shi unique 行不减少；hanabi/stay/yuai 不变。

### Task S3：partial 覆盖证明迁移
- 把现有 `line_block_ncc` 覆盖逻辑整理到新 fragment 模型；
- 验收：17 图 0 unmerged、cover 数不变或更好。

### Task S4：候选生成 + 打分
- 帧序/重叠链剪枝 + barline/线组/quality 打分；
- 输出候选矩阵 dump 便于调试；
- 验收：候选数量远小于全量 n²；人工核对 top 候选合理。

### Task S5：Hungarian 分配 + 合成验证
- 最大权匹配、合成、重复检查、warning；
- 验收：da_shi 17 图 0 unmerged 保持，merged 数不减少；没有假合并（人工看 2–3 个合成行）。

### Task S6：完整性报告 + 文档
- dump assembly report；spec 更新；
- 验收：报告能列出每行来源/无号行/unmerged；docs 更新。

## 9. 测试与验收

### 真实数据
- 17 图 da_shi ordered / shuffled：
  - unique rows ≥ 45；
  - systems=45、measures=188 不减少；
  - partial 合并/覆盖数、0 unmerged 保持或更好；
  - 每行 TAB 线数=4（或明确 partial 原因）；
  - purify 页 PNG 与当前版本一致（若只改 partial 配对，输出不变是预期）。
- hanabi / stay_with_me / yuai：
  - purify PNG、skeleton dump 逐字节不变（旧路径）。
- P/hanabi：skeleton/measure 不变。

### 单元/集成
- purify tests 全过；
- 新增测试：complete 去重、cover、无证据不配、候选剪枝、合成校验；
- `tools/check_spec_counts.py` PASS；
- ctest 7/7；全量 assessment 9/9（Lead 最后跑）。

### 反例
- 构造/选取“staff 半 + 无 TAB 补集”的 partial：必须 unmerged，不输出合成行；
- 构造“两个相似系统”的重复 partial：匹配不能张冠李戴；
- UI 遮挡 barline：不强行配。

## 10. 风险与回滚

- 风险：候选打分权重难以一次标定；先做“覆盖证明优先 + 少量候选配对”，不追求所有 partial 都拼；
- 回滚：新逻辑放在 `row_mode` 内，旧路径不动；若回归不可接受，删掉新 fragment/匹配代码回到当前版本（要保留 git commit 边界）；
- 禁止用全局坐标/catalog 回退；unmerged 是合法结果；
- 不改变 P/hanabi 输出是硬门。

## 11. 交付物

- 代码：fragment 提取、complete 去重、覆盖证明、候选矩阵、Hungarian、合成验证、assembly report；
- 文档：`docs/spec/purify_spec.md` 更新 row 模式流程、warning 表、provenance；
- 测试：真实数据回归 + 反例；
- 报告：17 图 da_shi 前后统计、hanabi/stay/yuai 逐字节对比、unmerged 清单；
- 清理清单：catalog/旧 drop/debug 代码全部删除并在 commit message 里注明。
