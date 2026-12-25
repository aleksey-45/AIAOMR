# BLSME 统计模板 B1 接入计划（草案）

- 日期：2026-12-22
- 状态：**B1 首轮实现 + 独立 review + 收尾校准/门禁完成；C3 core 修复后复跑 65/66 pass（仅 6357acc 前既有 old_man slide fail）；truth 冲突审计 + P0 评估修正完成（moujiki P fail→pass）；C3 full 全量（已合并覆盖 135/156，余 21 个 da_shi 条件未重跑）、hard negatives、C1–C4 acquisition 待后续**（2026-12-22）
- 范围：BLSME 的 head/rest 统计模板接入；不包含 PGM、Gonville、Sibelius Opus
- 读者：AIAOMR 维护者、论文 B1 实施者
- 前置材料：
  - [模板生成报告](../archive/reports/20261222_blsme_template_generation.md)
  - [重构范围分析](../archive/reports/20261222_blsme_template_refactor_scope.md)
  - [B1 实现结果](../archive/reports/20261222_blsme_b1_result.md)
  - [Rest truth-glyph 冲突审计](../archive/reports/20261222_rest_truth_conflicts.md)
  - [模板材料留档](../research/figures/blsme/README.md)

## 0. 一句话

把 BLSME 的 17 个统计原型作为复核模板；**初筛每个类只上 1 个模板**（head 3 + rest 4），候选通过后最多再用 2–3 个原型复核；**16/32 改为直接模板初筛**，删除 hook 派生以换取净代码量下降。

### 0.1 用户已确认的硬约束

1. **不回退**：不保留旧合成椭圆/旧 GP8 bitmap/旧 hook 作为运行时 fallback，不加“切回 B0”的开关或第二路径。B0 只作为对照观测；实现出问题优先定位、修复、继续优化，不以 revert 收场。
2. **也不接受指标回退**：候选召回、hollow/rest 识别、hard-negative FP 与总耗时不劣化；若出现 bug/性能回退，修实现而不是回退功能。
3. **代码量净减少**：旧模板生成/旧派生代码要随新实现一起删除；生产逻辑净行数必须为负；新增资产大小单独报告。若新代码净增，先优化结构再提交。

## 1. 现状与冻结边界

### 1.1 已经确定

- 字体范围：**BLSME** = Bravura（含 GPBravura/GP8）、Leland、Sebastian、Finale Maestro、Finale Engraver；独立字形设计 5 个。
- 每类 2–3 个模板；当前 bank 为 **17 个**（solid 2、half 2、whole 2、quarter_rest 2、eighth_rest 3、16th_rest 3、32nd_rest 3）。
- 模板由 `tools/font_templates.py` 以 BLSME 真实 glyph 的 k-medoids + mean prototype 生成；方法、manifest、LOO/silhouette 见生成报告。
- **初筛单模板/类**：head 3 个（solid/half/whole 各 1）、rest 4 个（quarter/eighth/16th/32nd 各 1）；**删除 16/32 的 eighth+hook 派生**。
- **复核多模板**：head 2/类，quarter 2，eighth/16th/32nd 各 3；全部 17 个都进入复核 bank。

### 1.2 B0 冻结

- B0 以当前产品代码 **HEAD `6357acc`** 为基准；当前工作树只增加了未跟踪的 `docs/research`、`docs/reports`、`docs/plan`、`tools/font_templates.py` 与 `build/tmp` 产物，**产品 C++ 尚未改动**。
- 开工第一件事：记录并冻结 B0 的 commit、测试/health 输出、5 个 truth 单元 + hard negatives + C1–C4 的基线；之后所有对比都对同一输入、同一机器。
- B0 用于归因；B1 是模板处理后的冻结基线。**B0 不改**，不把 B1 的结果回头写进 B0。

### 1.3 术语

- **初筛 / proposal**：整格或整线生成候选；允许低阈值，只要求候选召回。
- **复核 / verification**：只在候选 patch/ROI 上打分并做接受/拒绝；这里是多原型的主要使用位置。
- **样板 / prototype**：统计模板库中的一张模板，不等于产品最终阈值。
- **几何帧 / measurement frame**：head 旧代码用于 hole/ring/interior 的椭圆参数；与 `match_image` 分开，不能让真实原型改变几何门语义。

## 2. 关键设计决策（草案，待确认）

### D1：初筛单模板，但不是全类共用一张

- `solid`、`half`、`whole`、`quarter_rest`、`eighth_rest`、`16th_rest`、`32nd_rest` 各 1 个 proposal 模板；共 7 个。
- 不把 solid / ring / rest 混成一张；拓扑不同。
- 16/32 直接设置 proposal 模板（底钩贴最低线），**删除** `find_multi_rests`、`accepts_hook`/`accepts_low_hook`、hook gate/rule 与 hook 常量；这既消除特殊派生分支，也贡献净代码量下降。
- proposal 模板优先从已有 bank 中指定 **dominant cluster 的 mean prototype**（不额外增加模板数），具体选哪一张在 WP1 用候选召回决定：
  - solid：BLSM；
  - half：BLSM；
  - whole：BSME；
  - quarter_rest：BLM；
  - eighth_rest：BS 或 ME（在候选级 A/B 后定）。
  - 16th_rest：LME；
  - 32nd_rest：BLE。

### D2：初筛只负责召回，不负责最终接受

- proposal 阈值要比 B0 保守（更低），目标是候选召回不降；不能把当前 `kHollowNccMin=.55` 或旧 rest 阈值直接当初筛门。
- 初筛分数只写诊断字段；接受/拒绝仍由复核决策表决定。
- 单模板必然对 outlier（Leland whole、Engraver half）较弱；如果候选召回下降：
  - 先降 proposal 阈值 / 检查几何裁剪；
  - 仍不够时，**只给掉召回的那一类**加第 2 个 proposal 模板（不是全类铺 3 个）；
  - 把“加第 2 个提案模板”的触发条件写进实验记录，避免事后拍脑袋。

### D3：复核层用 2–3 个原型，取最大匹配分

- head：每类 2 个 mean 原型；`prototype_score = max_i matcher(candidate, proto_i)`。
- rest：quarter 2 个、eighth/16th/32nd 各 3 个；每条候选保留最高分原型的 id/分数，便于 trace。
- 16/32：proposal 各 1 个模板；复核用 3 个原型/类，和其余类走同一套 multi-prototype 逻辑。
- 复核分数必须落盘到 observation/decision trace，便于 B0/B1 对比和错误分析。

### D4：几何帧与匹配图分离

当前 `HeadTemplate` 的 `width_deg/height_deg/angle_deg` 同时承担“椭圆匹配模板参数”和“hole/ring/interior 几何参数”，下游 `candidate.cpp`、`hollow.cpp`、`verify.cpp` 多处直接画椭圆。

- 第一版不删除现有几何门；先把 **matching image** 与 **measurement frame** 分开：
  - `match_image` / `weight`：BLSME 原型；
  - `frame`：椭圆测量帧（可由原型 bbox/角度估计，或保留 BLSME 对应类的拟合参数）；
  - `outer_ring_white_ratio`、`enclosed_whites_in_ellipse`、`solid_interior_ink_ratio` 继续吃 frame；
  - 若后续发现 frame 对真实原型不成立，再另立任务改 mask 驱动，不在本轮顺手大改。
- 这样真实原型能进入匹配，但不会在第一天就把所有几何门打碎。

### D5：尺度与数据资产

- 原型在 `build/tmp/font_study/templates/` 是 128×128 canonical；产品需要按 `deg` 缩放到实际尺寸。生成器/导出器应在 WP1 补：
  - 每类原型的相对尺寸/宽高比/角度（deg 单位或由字体 em 推导）；
  - 产品可加载的资产格式（C++ 数组 / 压缩二进制 / 小分辨率 mask，待定）；
  - 不把 OTF 放进仓库，不运行时依赖 Python。
- 不把 128×128 预览 PNG 直接当产品模板；需要重采样与权重生成，且保留可复现的生成命令。

### D6：阈值校准只用 dev，不用 5 个 paper truth

- 新 `prototype_score` 分布与旧 ring/bitmap 不同，必须重新标定；但调参数据只用 dev-only / C3 / 合成 dev 数据，不拿论文 5 个 truth 调阈值。
- `kHollowNccMin` 等旧常量在 B1 中要么被新 measured 值替换，要么只作诊断；不得继续沿用无 measured 证据的 0.55。
- 校准记录写 `calibration_registry`（owner、selection_method、measured 分布、C4 单位），过 `--strict-evidence`。

## 3. 目标数据流

```text
页面/格
  ├─ head proposal: 3 个类模板（solid/half/whole 各 1）→ 候选框 + frame
  │     └─ 候选 patch → 2 个原型/类复核 → prototype_score + 旧几何门 → 决策
  └─ rest proposal: quarter/eighth/16th/32nd 各 1（整线/最低线响应）
        └─ 候选 → quarter 2 / eighth 3 / 16th 3 / 32nd 3 原型复核（ROI）→ score + 合并规则
```

边界：

- proposal 只产候选；复核才改变接受/拒绝。
- 16/32 不在 proposal 阶段扫 3+3 模板；它们各只有 1 个 proposal 模板。
- 几何门暂时保持 frame；prototype score 是新增观测，不覆盖旧字段。
- 所有阶段的模板 id、分数、阈值、是否通过进入 dump/trace，方便 B0/B1 diff。

## 4. 工作包（建议按顺序做）

### WP0：B0 冻结与基线快照

- 确认 HEAD、工作树、测试/health；保存 B0 的 staff dump / metrics / timings。
- 输入：当前 `6357acc`，5 个 truth 单元 + `tenshi` stress + hard negatives + C1–C4 定义。
- 产出：B0 基线清单（commit、命令、结果、构建 hash）。
- 退出条件：B0 可复现；后续任何 B1 结果都能对照。

### WP1：模板资产导出 + proposal/verifier 划分

- 扩展 `tools/font_templates.py`（或新增导出步骤）输出：
  - 7 个 proposal 选择（类 → prototype id）；
  - 17 个 verifier 原型的产品资产；
  - 尺寸/角度/group/hollow_family、权重、生成版本。
- 设计资产格式；确认不提交字体二进制；确认资产大小可接受。
- 产出：`manifest` 扩展到产品字段；contact sheet 仍留档到 `docs/research/figures/blsme/`。
- 退出条件：产品侧能读到 7 个 proposal 模板与 17 个 verifier 模板，前后端命名一致。

### WP2：head 影子原型评分（不改行为）

- 在 `HeadObservation` 增加 `prototype_score` / `prototype_id`（或独立观测结构）；复核时对 2 个原型算 max NCC。
- 不改 `templates_for_deg`，不改决策；先收集全候选池的分数分布、hard negatives、C1–C4。
- 产出：B0 候选 + prototype_score dump；按字体/类别/条件统计。
- 退出条件：新分数能区分 hollow 与 hard negative，且不破坏现有 trace；用数据说明 2 个原型是否够、是否需要第 3 个。

### WP3：head 初筛单模板 + 几何帧拆分

- 将 `HeadTemplate` 拆出 `match_image`、`weight`、`frame`；`templates_for_deg` 产出 3 个 proposal 模板（每类 1）。
- 修改 `scan.cpp`、`candidate.cpp`、`hollow.cpp`、`verify.cpp` 读取 frame/match 分离；保留几何门语义。
- 接入 2 原型复核；初筛阈值宽松；更新 `HeadScanStats` 的模板计数与耗时。
- 验证：候选召回 ≥ B0（或记录可接受损失）、5 truth 无回归、hard negative 不增加；如 recall 掉，按 D2 只补该类的第 2 个 proposal 模板。
- 退出条件：head 单模板初筛 + 2 原型复核跑通；不依赖 Python/字体。

### WP4：rest 多原型接入 + 去 hook（B1）

- 初筛改为 quarter/eighth/16th/32nd 各 1 个 proposal 模板（16/32 底钩贴最低线）；删除 `find_multi_rests`、`accepts_hook`/`accepts_low_hook`、hook 常量/规则/trace 及相关测试。
- 将 `RestGlyphTemplate` 扩展为“可含多个原型”的 bank；保留 `eighth_rest_glyph()` 兼容 `accidental_scan`（返回 eighth proposal/第一原型）。
- quarter 候选用 2 原型、eighth/16th/32nd 各 3 原型复核；记录 best prototype id/分数；保留“长休止压制短候选”的合并规则（不能只靠 confidence，短模板不惩罚框外墨迹）。
- 性能：新增 1 个整格 rest response map（约 +33% rest 模板扫描量）；先共享响应准备/裁最低线 band 优化，实测 rest 与总 wall 耗时；不得劣化到不可接受。
- 退出条件：rest F1/FP 不回归；16/32 直接模板在 dev/C3 + staff_gallery 不降召回；accidental 模块编译/行为不变；rest 侧净行数明显下降。

### WP5：阈值校准、测试、证据

- 用 dev-only 数据测 prototype_score、旧几何门与 hard negative 分布；更新决策表/阈值；删除/替换旧 0.55 依赖。
- 生成 calibration registry；过 `--strict-evidence`、`check_px_thresholds --strict`、`git diff --check`。
- 测试：只守护真实行为——head 单模板初筛 recall、2 原型复核边界、rest 多原型 best score、16/32 直接模板、B0/B1 dump 差异；不堆参数表/平凡测试。
- 退出条件：C++/health 相关门全过；关键 5 truth + hard negatives 有表；未验证项明确。

### WP6：清理旧代码与冻结 B1

- 只有在 WP3/WP4 parity 通过后才删：`head_templates.cpp` 的合成椭圆/环生成、`compact_templates`（如无消费者）、`rest_template_data.inc` 旧 GP8 bitmap（如无消费者）。
- 旧代码删除与阈值切换分开提交，便于定位/归因；**不保留旧路径运行时开关**，问题以修复实现处理。
- 更新 `docs/research` 论文材料、生成/重构报告、B0→B1 记录；清理 `build/tmp` 中间产物（字体和模板材料留档到 `docs/research/figures/blsme/`）。
- 退出条件：B1 冻结；旧路径删除有依据；性能/代码净行数/资产大小有报告。

## 5. 评测与验收（草案）

### 5.1 数据

- 主结果：5 个干净 truth 单元 + `tenshi` stress；49 hollow（45 half + 4 whole）；hard negatives 保持原定义。
- 获取链：C1–C4 按既有定义；所有 B0/B1 对照同输入。
- 字体矩阵：BLSME glyph-level（已有 17 模板）；整页不做 M/E/O 新 truth 声明。
- 校准：dev-only / C3 / 合成 dev，不与论文 truth 混用。

### 5.2 必须报告

- 候选召回（head proposal 单模板 vs B0）；每一类/字体/条件。
- hollow 的 TP/FP、solid 复核、rest 精确率/召回（含 16/32）。
- `prototype_score` 分布、hard negative 分数、被拒原因。
- 延迟：head scan、rest scan、整格 staff 耗时；冷/热；不能只报总和。
- 代码/资产：生产净行数、模板资产大小、模板数（7 proposal + 17 verifier，实际扫描数）。
- 未验证项：真实新字体/新退化；16/32 真值薄（5 truth 无 16/32）。

### 5.3 验收门槛（待确认）

- **召回**：head 候选召回不得低于 B0；若下降，必须有明确记录与补救（D2）。
- **准确率**：5 truth 上无新增 FN；无新增 hard-negative FP；若某类下降，不上线。
- **速度**：head 初筛 3 模板应不慢于 B0（16 或 compact 8）；总 staff 耗时不劣化；rest 新增 1 个 response map 需实测，优先用共享响应/band 裁剪压回。
- **代码**：生产逻辑净行数必须为负（目标 head −30~−50 + rest −70~−110）；资产大小单独报告。
- **门禁**：相关 C++ 测试、health 7/7、layer/format/spec/calibration/px 门过；B0 不变。

## 6. 风险与应对

| 风险 | 影响 | 应对 |
|---|---|---|
| 单模板初筛漏 Leland whole / Engraver half | 候选召回下降 | 低阈值；先测候选召回；只给掉召回类加第 2 proposal 模板 |
| mean 原型边缘模糊 | NCC 高但 FP 变多 | 先影子评分；与 medoid/阈值一起看；必要时用 medoid 或 binarize |
| 几何帧对真实原型不成立 | hole/ring 误判 | 第一版保持 frame；数据证明不成立再改 mask 驱动，独立任务 |
| 模板资产/加载增加代码 | 代码不一定减少 | 用紧凑格式；不把字体带入运行时；不宣称净减少除非实测 |
| rest 多原型/直接 16/32 拖慢整线 | 速度下降 | 初筛每类只 1 模板；复核只在候选 ROI；共享响应/最低线 band 裁剪；实测并调优 |
| `accidental_scan` 依赖 eighth 模板 | 编译/行为回归 | 保留 `eighth_rest_glyph()` 兼容；新增 bank 不替换旧访问器 |
| 调阈值泄漏 truth | 论文结论不可信 | 只用 dev/C3；lock 后一次评估 |
| 全量重构拖期 | 论文进度 | 先做 WP0–WP3；WP4–WP6 可裁剪；paper 主线不等待 |

## 7. 计划边界

**做**

- BLSME 统计模板的 proposal（单模板/类）+ 复核（2–3 原型/类）。
- head 几何帧与匹配图分离；rest 多原型，16/32 直接模板（无 hooks）。
- 重新标定与 B0/B1 对照；材料留档与报告。

**不做**

- PGM / Gonville / Sibelius Opus。
- 新字体采集或 Opus 私有字体。
- 16/32 全图模板扫描；16/32 原型接入留给 ROI 后续。
- CNN / 学习型 verifier（另立研究）。
- 重写 layout/assembly/writers；不顺手修无关 staff 问题。
- 用论文 truth 调阈值；伪造/补齐未跑的基线与延迟。

## 8. 需要用户确认的开放问题

1. **资产格式**：更倾向提交小尺寸 C++ `.inc`（可读、体积可控）还是二进制/压缩 asset？需要决定后再写 WP1。
2. **proposal 模板**：是否同意从现成 17 个 mean 原型中每类指定 1 个（不额外加 mean-of-all 模板）。
3. **16/32**：已确定直接模板（4 proposal + 6 verifier），不再保留 hook；需关注 16/32 真值薄与 moujiki 32→16 / plan_b 16th 漏分的风险。
4. **验收优先级**：召回/准确率优先，还是“必须比 B0 更快”？若必须更快，rest 需要更严格地保留单模板初筛 + ROI。
5. **范围裁剪**：论文周期内是否只做 WP0–WP3（head 先跑通）并让 rest 保持 B0？我建议先做 head，rest 次之。

## 9. 交付物 / DoD

- 代码：head/rest 单模板初筛 + 多原型复核；几何帧分离；无字体依赖；阈值/校准更新。
- 证据：B0/B1 同输入对比；候选/TP/FP/FN、hard negatives、C1–C4、延迟、模板数/资产大小、测试/health 输出。
- 文档：`docs/reports/` 更新生成/重构报告；`docs/research/figures/blsme/` 留档模板材料；`docs/plan/` 本计划标状态。
- 结论：若单模板初筛掉召回或 rest 变慢，继续定位并优化实现（阈值/ROI/模板选择/数据结构），不以 revert 收场；未达标则如实标注阻塞，不把未验证的接入写成完成。
