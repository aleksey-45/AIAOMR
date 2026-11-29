# measure 残差审计 mask 精修计划（2026-11-29）

## 1. 背景与现状

measure 阶段已有运行时残差墨迹审计：

- 输入：`skeleton::MeasureCrop`、`MeasureData`、`RestData`、`StaffSymbols`；
- 把 crop 的二值墨迹减去 mask，剩余墨迹做连通域，分类为 head/rest/tab_digit/other；
- 输出 `measure/audit.json`、`uncovered_ink` / `residual_*` warning，review 用红框标注候选；
- 17 图 da_shi 当前：188 cells，14 candidates（11 cells），guess: other 12/rest 2；
- P/hanabi 候选 0；da_shi 的 8 个 tie/slur 漏检能被标出，但 cell27 的谱线上方弱符头没有标出。

当前 mask 的做法（`src/measure/audit/audit.cpp`）：

1. **谱线/TAB 弦线整带**：每根线 ±1px、3px 粗，横跨整行；
2. **内容带外整块 mask**：staff/TAB 上下各 2.6deg 之外的标题/号行/UI 区；
3. **饱和彩色 UI 高亮 mask**：按饱和度+亮度生成后膨胀；
4. **header 左缘 4deg 整块 mask**（`header_clipped` 时）；
5. **所有已检出符号的 bbox/quad/points 加 pad 1–2px**；
6. 残差再被**长横/长竖形态学开运算**（2.4/2.6deg）删掉，最后闭运算连通域；
7. 候选再过面积/灰度/长宽/边界/左缘结构过滤。

这套 mask 的收益是 precision：不 mask 的话谱线/beam/已检符号都会进残差，audit 全是误报；P/hanabi 候选稳定为 0 主要靠它。

代价是 recall：

- bbox mask 偏大，已检符号旁边真正漏检的目标会被盖住；
- 内容带 ±2.6deg 整块 mask 会吃掉谱表上方/下方的加线区、扩展音、弱符头；
- 长横/长竖核接近“符头+符干”尺度，漏检符头可能被一起删掉；
- header 左缘 4deg 可能盖住首格内容；
- 谱线 3px 带会削掉线上符头的中心墨迹，剩余不足以过形状门限；
- `uncovered_ink_no_candidate` 暴露了“有残差但全部被 mask/门限过滤”的盲区。

结论：mask 不能去掉，必须从“bbox/整带/长线形态学”升级为“结构 mask 硬、符号 mask 精确、候选二次检测”的分层模型。

## 2. 目标与非目标

### 目标

- 保留 precision：P/hanabi 候选维持 0 或给出真实理由；review 红框只对真实候选出现。
- 提升 recall：谱线上方/下方弱符头、贴线休止、粘连符头、被 UI 部分遮挡的字形能进入候选并交给二次检测。
- mask 可解释：每格输出 mask 覆盖率、各类 mask 占比、未解释墨迹比、候选分类；
- warning 与候选口径统一，不再出现“有 warning 无候选”或“候选没有 warning”的不一致；
- 不改变检测输出（staff/measure JSON 不变），audit 仍是只读审计；
- 保持 ctest 7/7、全量 assessment 9/9、P/hanabi review PNG 在 0 候选时不变。

### 非目标

- 不在 audit 里直接补音符/休止（遵守“不猜”原则）；
- 不把 audit 变成第二个检测器（只做候选发现与局部复检，最终仍由对应检测层决定）；
- 不引入新层依赖，不读 skeleton 内部头；
- 不改 assessment verdict（当前 record-only；本轮只改 mask/候选质量）。

## 3. 新 mask 模型

把 mask 拆成四个置信度/粒度不同的通道：

```cpp
struct AuditMasks {
    cv::Mat hard_structure;   // 必须 mask：谱线中心、TAB 弦线中心、图像边界
    cv::Mat soft_structure;   // 可部分解释：线宽带、beam/stem/barline 附近
    cv::Mat symbol_shape;     // 已检出符号的精确形状 mask（非 bbox）
    cv::Mat ui;               // 饱和色/亮度 UI、弹幕、播放器
    cv::Mat header;           // 只局部 mask clef/key/time/TAB clef，不整块 4deg
};
```

### 3.1 结构 mask

- 谱线/TAB 弦线只 mask **中心 ±1px**，不再用 3px 整带；
- 线宽带（±2px）进入 `soft_structure`，不作为硬 mask；残差计算时按“软 mask”降权，而不是直接删除；
- barline 只 mask 已知 x 的窄竖条，不用长竖形态学；
- 小节线/谱号/调号区域由 skeleton 的 rows/签名信息提供。

### 3.2 符号 mask

- notehead：用椭圆 mask（cx/cy/长宽/角度），不用 bbox；
- stem：用中心线折线 mask（宽 1–2px），不用矩形；
- beam：用 quad mask；
- flag：用中心线/轮廓 mask；
- rest：用实际字形/钩带 mask；
- dot/accidental/connector：用点/线段/折线 mask；
- 所有 mask 的 pad 降到 0–1px，并记录 `explained_ratio`；
- 如果符号 mask 覆盖率异常大（> 本行内容墨迹的 60%），发 `mask_suspicious_symbol`，提示可能盖住漏检。

### 3.3 UI/header mask

- UI：只 mask 饱和色/亮度异常且横跨较大的区域；弹幕小字单独分类，不整块删除；
- header：只 mask 已检出的 clef/key/time/TAB clef 的局部框，不再整块 4deg；
- 印刷号行：只 mask 已定位的号行，不用“内容带外全部”；
- 边界：只 mask 2px 边界。

### 3.4 长横/长竖

- 删除全局 `MORPH_OPEN` 长横/长竖核；
- 改成“已知结构 mask + 连通域形态分类”：
  - 已知 staff/TAB 线、barline、beam/stem 形状已 mask；
  - 剩余连通域里，若长宽比极端且与已知结构方向一致，才按 `structural` 分类，但不删除像素，只在候选分类时降权；
  - 任何长条如果含 head-like 局部（宽高比/ink ratio），保留为候选并标 `ambiguous_structural`。

## 4. 残差审计 v2 流程

```text
1) 输入：crop.image、ink、rows、已检出 staff/rest/measure 数据
2) 构建 hard_structural mask（线中心/边界/已知 barline）
3) 构建 symbol_shape mask（检测符号的精确形状）
4) 构建 ui/header mask（局部）
5) explained = hard ∪ symbol_shape ∪ ui/header
   residual = ink & ~explained
6) soft_region = soft_structure（线宽带/beam/stem 附近）用于降权
7) 残差连通域（不做长线形态学删除）：
   - 过滤边界/1px 噪声
   - 计算 area、bbox、ink_ratio、长宽比、灰度、与 soft_region 的重叠
8) 候选分类：
   - 先按位置（staff/tab/outside）
   - 再按形状（head/rest/tab_digit/other）
   - 与 soft_region 重叠但含 head-like 局部 → ambiguous_head 候选
9) 二次检测（只对候选）：
   - 在候选 bbox 外扩 4–8px 的小窗口跑 head/rest/tab 的局部检测（不改变主检测输出，只给 audit 候选附 reason/建议）
   - 输出 candidate.reason：head_like/rest_like/line_adjacent/weak_ink/unknown
10) 指标：
   - uncovered_ink_ratio
   - mask_coverage_ratio / hard/soft/symbol/ui 占比
   - cells_with_candidates、candidate_total、by_guess、by_reason
11) warning：
   - uncovered_ink（只在有候选时）
   - uncovered_ink_no_candidate（有残差但门限全拒，含 ratio/原因）
   - mask_blindspot（hard/soft mask 覆盖异常）
   - residual_head/residual_rest/residual_tab_digit（有对应候选时）
```

## 5. 候选门限精修

当前门限的问题：

- 面积/灰度/长宽门限对“线上小符头”“弱墨迹”过严；
- 长横/长竖删除让部分候选消失；
- 左缘结构过滤依赖 content_start，异常 evidence 框会把它拖到 0。

新门限建议：

- 面积下限按 deg² 缩放（例如 0.08–0.15 deg²），不再固定 24px；
- ink_ratio 下限分位置：staff 内 0.35、staff 外 0.30、TAB 带内 0.25；
- 长条候选：不直接丢；若长宽比 > 4 且 ink_ratio > 0.45，标 `ambiguous_structural`，可进候选但不由 audit 判定；
- 线上候选：若 bbox 与 staff line 重叠但剩余墨迹面积 ≥ 0.5×最小符头面积，保留；
- 候选与已检出符号 bbox 距离 < 2px 时，不直接 mask 掉，改为 `adjacent_explained` 候选（可能漏检在符号旁边）；
- 左缘结构过滤只对 x < content_start - 0.8deg 且高度/宽度符合 clef/号字形；不要用一个异常框决定全局 content_start。

## 6. 开工清理（Phase 0）

mask 精修开工前先删除垃圾代码/死路径：

- 删除全局 `kLongHorizontalKernelDeg` / `kLongVerticalKernelDeg` 形态学删除逻辑及其常量；
- 删除/替换 bbox `mask_rect` 对已检出符号的整块 mask（改为形状 mask）；
- 删除 `content band ±2.6deg 整块 mask` 与 `header 4deg 整块 mask`（改为局部/签名 mask）；
- 删除 `uncovered_ink_no_candidate` 的重复实现/旧 warning 分支，统一成新口径；
- 删除旧实验常量、debug dump 脚本引用、未使用的 helper；
- 删除 audit 中“为旧 da_shi fixture 硬编码”的路径/常量（保留 fixture 测试，但逻辑要通用）；
- 更新 `docs/spec/measure_spec.md` §5 标定表：旧常量全部替换为新参数，避免文档残留；
- 验收：grep 不到旧长线/整块 mask 常量；audit tests 全过；P/hanabi 0 候选、review PNG 不变；da_shi 候选统计重新生成。

## 7. 实施任务拆分

### Task M1：清理旧 mask 路径（Phase 0）
- 写作用域：`src/measure/audit/audit.cpp`、`docs/spec/measure_spec.md`；
- 验收：旧常量/长线/bbox mask 删除，构建/tests 通过。

### Task M2：四通道 mask 数据结构
- 新增 `AuditMasks` 与构建函数；
- 结构 mask/符号形状 mask/UI/header 分离；
- 验收：dump mask 覆盖率，P/hanabi 候选仍 0。

### Task M3：残差候选提取 v2
- 取消长线删除；候选分位置/形状/reason；
- 门限按 deg 缩放；
- 验收：da_shi 候选数、cell27 能进入候选（或明确原因）；P/hanabi 候选不增加。

### Task M4：局部二次检测/复核
- 对候选跑局部 head/rest/tab 小窗口检测（只读 audit，不写检测输出）；
- 候选附 reason；不得用二次检测结果反向改 staff.json；
- 验收：8 个 tie/slur、cell84 TAB、cell27 head 至少一类能被更准确分类。

### Task M5：warning/指标/文档
- 新 warning 口径、mask 覆盖率指标、audit.json schema 兼容；
- assessment record-only 指标自动读取新字段；
- docs 更新；
- 验收：report 表/说明正常，缺 audit.json 不报错。

### Task M6：真实数据回归
- 17 图 da_shi：候选分类统计、cell27/cell84/8 tie-slur 检查；
- P/hanabi：候选 0/review PNG 不变；
- 旧 fixture（`build/tmp/final_m20`）已知漏检仍被标出；
- audit tests 全过；全量 assessment 9/9（Lead）。

## 8. 测试与验收

### 精度
- P/hanabi：candidates=0（或每个候选有明确真实理由）；review PNG 与标定前逐字节一致；
- 旧 fixture：cell96 ≥3 候选、空检测漏检格有候选；audit tests 3 cases 全过（新增形状 mask/二次检测测试）。

### 召回
- da_shi 新 17 图：
  - 8 个 tie/slur 候选仍能标出；
  - cell84 的 TAB 行候选能标出；
  - cell27 的谱线上方弱符头能进入候选（至少 ambiguous_head）；
  - 候选分类 by_guess/by_reason 可解释；
- 不得用“降低所有门限”换召回；必须用形状 mask + local recheck。

### 稳定性/回归
- audit.json 同输入两跑逐字节一致；
- P/hanabi/da_shi 的 review item 数与 candidates 一致；
- ctest 7/7；pytest/ruff；全量 assessment 9/9。

## 9. 风险与回滚

- 风险：mask 放松导致 P/hanabi 误报；用“硬结构 mask 不动 + 软 mask 只降权”控制；
- 风险：二次检测引入假候选；二次检测只提供 reason，不改变主检测输出，且 assessment 仍 record-only；
- 回滚：mask 四通道与候选 v2 放在 audit 内部，audit 只读；若 P/hanabi 误报增加，回退到“硬结构 mask + 旧候选门限”并保留新指标；
- 不删除旧 fixture 测试；新逻辑必须兼容旧 audit.json 读取方。

## 10. 交付物

- 代码：`src/measure/audit/` 四通道 mask、候选 v2、局部复核、warning/指标；
- 文档：`docs/spec/measure_spec.md` 新 mask 表/候选门限/warning；assessment 文档如需要；
- 测试：真实 fixture/旧 dump/P/hanabi review 回归；
- 报告：da_shi/P/hanabi 前后候选统计、mask 覆盖率、cell27/cell84/tie-slur 证据；
- 清理清单：旧长线/bbox/整块 mask、死常量、debug 代码全部删除，并在 commit message 注明。

## 11. API / 数据契约（建议）

audit 内部新增结构（不改变公共 measure 判定 API 的语义）：

```cpp
enum class MaskKind { kHardStructure, kSoftStructure, kSymbolShape, kUi, kHeader };

struct MaskStats {
    double hard_ratio = 0.0;     // hard mask / 内容墨迹
    double soft_ratio = 0.0;
    double symbol_ratio = 0.0;
    double ui_ratio = 0.0;
    double header_ratio = 0.0;
};

struct ResidualCandidateV2 {
    common::Rect bbox;
    int area = 0;
    double ink_ratio = 0.0;
    ResidualGuess guess;         // head/rest/tab_digit/other
    std::string reason;          // head_like/rest_like/line_adjacent/weak_ink/unknown
    double score = 0.0;          // 仅审计排序，不代表检测结论
    bool adjacent_to_explained = false;
};

struct CoverageAuditV2 {
    int index = 0;
    double uncovered_ink_ratio = 0.0;
    MaskStats mask;
    std::vector<ResidualCandidateV2> candidates;
    std::vector<Warning> warnings;
};
```

兼容策略：

- `audit.json` schema_version 仍为 1，新增字段可选；
- 旧字段 `candidates[].guess`、`bbox`、`ink_ratio` 保留；
- 新字段 `reason`、`mask`、`adjacent_to_explained` 缺失时下游按旧口径处理；
- assessment 只读取 summary 与新字段，缺失时 record/pending，不报错。

## 12. 与检测层的边界

- audit **不写入** `staff.json` / `rests.json` / `measure.json`；
- 二次检测只在 audit 内部产生 `reason`/`score`，供人工/下一轮修复参考；
- 如果二次检测命中高置信符头，只输出 `residual_head` warning 和 bbox，不自动补；
- 检测层修复仍由 measure/staff owner 单独提交；audit 只做“发现与报告”。

## 13. 实施里程碑与依赖（不写工期）

1. **M0 清理**：删除旧长线/bbox/整块 mask 与死常量；必须最先做，避免新逻辑继承旧盲区。
2. **M1 四通道 mask**：结构/符号/UI/header 分离，先只改 mask 构建，不改候选门限；验收 P/hanabi 0、da_shi 候选不爆炸。
3. **M2 候选 v2**：取消长线删除，按位置/形状/reason 分类；加入 mask 统计；验收 P/hanabi 0、da_shi 候选可解释。
4. **M3 局部复核**：候选附近小窗口跑 head/rest/tab 复核；只读输出 reason/score；验收 tie/slur、cell84、cell27 至少一类更好。
5. **M4 指标/文档/集成**：audit.json 扩展、assessment record-only 读取、spec §5 标定表替换；验收 pytest/ctest/assessment。
6. **M5 回归与提交**：17 图 da_shi + P/hanabi + 旧 fixture；提交前 grep 旧常量/debug 代码为零。

依赖：

- 依赖 measure/staff 的 `StaffSymbols` 形状字段（notehead 椭圆、stem/beam/flag/rest 几何）；
- 依赖 skeleton `MeasureCrop` 的 rows/header/time signature 信息；
- 与 assessment 的 audit 指标解耦：audit 新增字段不能破坏旧 report；
- 与 WZNCC 修复解耦：mask 精修不能改变检测输出，只改审计候选。

## 14. 验收矩阵

| 场景 | 期望 |
|---|---|
| P/kletka、P/night_dancer、P/old_man、V/hanabi | candidates=0；review PNG 与上一版逐字节一致 |
| da_shi 17 图 | candidates 可解释；8 tie/slur、cell84 TAB、cell27 head 至少进入候选/ambiguous |
| cell1 多小节休止 | skip warning，不产生 staff/TAB 候选 |
| 缺 audit.json | assessment record/pending，不 fail |
| audit 两次运行 | audit.json 逐字节一致 |
| 旧 fixture build/tmp/final_m20 | cell96 等已知漏检仍能标出 |

## 15. 成功标准

- precision 不退：P/hanabi 0 候选、review 不新增红框；
- recall 提升：da_shi 至少多抓到 1 类当前漏掉的真实目标（cell27 head / cell84 TAB / 8 tie-slur 中至少一类更准确分类）；
- 可解释：每个候选有 reason/mask 统计，能说明“为什么没被 mask 掉/为什么被过滤”；
- 代码干净：旧 mask/长线/bbox 路径、debug 代码、死常量全部删除；
- 工程门：ctest 7/7、pytest/ruff、全量 assessment 9/9。
