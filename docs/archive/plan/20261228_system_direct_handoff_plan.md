# 系统直供 skeleton：删除 page 中间层计划（2026-12-28）

状态：**已实施 T0–T4（2026-12-28）**；实现/验证详见 [系统直供 skeleton 报告](../../reports/20261228_system_direct_handoff.md)。前置：当前工作区 Round 4 性能 WIP 冻结后，以干净 HEAD/新 exe 做基线。
本计划只做 4 项接口/数据流重构：**purify 直接交付系统、skeleton 直接消费系统、page 只作可选展示投影、删除页面作为识别中间层**。
不修改系统拼接算法（4/5/6 的 partial/去重/合并/融合研究另开），不改阈值、config、C4、调色/UI mask 语义、measure/assemble/writers 输出。最终含义是“识别不依赖 page”，不是“删掉 review/dump 的 page 图”。

## 1. 目标与成功标准

- `PurifiedSet.systems` 成为 purify→skeleton 的唯一识别交付物：每条系统带自己的图、mask、几何/行结构、来源和虚拟 page 归属。
- skeleton 不再从整页图取像素，不再需要 page 作为坐标载体；`SystemLayout.page`、`MeasureCrop.page`、review JSON 仍保留“虚拟页号”作兼容/溯源。
- 默认 `--no-review` 路径不合成整页画布；`--dump`/`--review` 需要时由系统图按需合成 page，且现有页面文件/标注格式不退化。
- 系统拼接算法、measure 识别输入语义、assemble/writers 行为保持不变；所有由“去页缩放/去页级阈值”造成的可观察差异必须逐项记录，不能静默发生。

## 2. 非目标

- 不重做 V ordered/row 的系统拼接，不修 `stitched_without_overlap`/版本取舍/跨帧补半行。
- 不改 recognition 的 class/rows/profile；不改 skeleton 的 header、printed、barline、多小节休止算法；不改 measure 的符号读取。
- 不删除 assessment 的 page gate 或 Python 页语义；只让 page 元数据/视图从“主模型”降为“投影”。
- 不新增并行线程、缓存、第二套 fallback；迁移期适配用完即删。

## 3. 现状与问题（基线事实）

- `PurifiedPage` 同时装整页图片、mask、source、seams、`systems[]`；`ScoreSystem` 的 band/core/rows 全用 page 坐标（`include/aiaomr/purify/api.hpp`）。
- `SkeletonSession::append_window(std::span<const PurifiedPage>)` 与 `build_skeleton(PurifiedSet)` 都按页输入；skeleton 先整页转灰度/做 `flatten_and_adaptive_cut`，再从页图裁系统/小节（`src/skeleton/api/build.cpp`、`page.cpp`、`system_plan.cpp`）。
- 页面尺寸/切页/缩放/`preserve_input_pages` 会进入识别几何；V 还有 `recover_uncovered_rows` 依赖页内空隙补行（`src/skeleton/api/build.cpp:59-67`）。
- `--window-pages` 的内存优化也以页图为单位；review/dump 直接依赖页图（`src/cli/review/**`）。
- 结果：page 同时是画布、坐标、分页和评审载体，系统只是页的附属数据；这就是需要拆掉的“缝合”。

## 4. 目标契约

```cpp
// 示意，字段名在 T1 定稿
struct SystemImage {
    common::Image image;      // 全宽系统条：system band + 必要上下文/白边
    Mask mask;                // 与 image 同尺寸；空=全可用
    common::Rect page_rect;   // 该条覆盖的虚拟页坐标区域（坐标映射唯一来源）
    int page_width;           // 虚拟页宽（与 page_rect.width 一致）
    int page_height;          // 虚拟页高（系统窗口失去整页图后仍保留页边界）
    int neighbor_top;         // 上一系统 band 底（page y）；首系统=0
    int neighbor_bottom;      // 下一系统 band 顶（page y）；末系统=页高
};
struct PurifiedSystem {
    ScoreSystem system;       // band/core/rows 保留虚拟 page 坐标，避免重写下游几何
    SystemImage frame;
    std::vector<int> source_frames; // 与虚拟页 source 对应，可去重
};
struct PurifiedSet {
    std::vector<PurifiedSystem> systems; // 主交付；顺序=输出系统序
    std::vector<PurifiedPage> pages;     // 元数据常驻；image/mask 仅 review/dump 可选
    PurifyReport report;
};
```

约束：

- 所有几何坐标仍以虚拟 page 坐标表达；skeleton 取系统图时只做 `x-page_rect.x`、`y-page_rect.y` 平移，不重算系统几何。这样 `SystemLayout`/`MeasureCrop`/JSON 的 page 坐标可保持。
- `SystemImage` 必须覆盖当前 skeleton 会从页图取的全部上下文：band、号行/header、小节框向墨扩展区、上下相邻系统边界、decorative 裁切所需边缘。先以“覆盖旧页中该系统的所需像素”为验收，不做任意最小矩形。
- 系统图宽度沿用当前系统来源宽度/页宽规则；不做横向重组。跨帧合并图的 provenance 沿用现有 `merged_from`；`source_frames` 只服务评审/统计。
- T1 已实现 `compose_pages(set, page_indices, with_mask)`：只从 `set.systems` 重建指定虚拟页，整页覆盖/缺条/越界显式报错；它不参与 skeleton/measure 识别，也不生成识别 result。
- 系统条全页宽，非首系统 top=`min(prev.band.y1, band.y-4)`、非末 bottom=`max(next.band.y, band.y1+max(4,3deg))`，首/末到页边（覆盖 skeleton 的 band-4px ROI、header/向墨扩展上下文）。
- `restack` 只影响 page 投影，不再影响识别系统的内容/顺序；`recover_uncovered_rows` 不保留 page 依赖，先量化其贡献后迁入 purify 或删除。

## 5. 分任务实现

### T0 基线与可观测性（先做，不改算法）

- 冻结当前 WIP；构建基线 exe；跑代表性单元：P（plan_b、一个多页 P）、V（hanabi、da_shi、stay_with_me、yuai、cut_your_rings）、S smoke。
- 保存 `skeleton.json`、`measure.json`、`writers/score_doc.json`、GP/MusicXML、MeasureCrop 图、review 文件 sha，以及页/系统/小节数和 warnings；作为逐层对拍基线。
- 临时读取/日志量化 V ordered 的 `recover_uncovered_rows` 实际补回行数；为 0 则最终删除，不为 0 则先迁入 purify 完整性检查，不能直接丢。

### T1 purify 系统条（先并存，不改 skeleton）

- 在 `include/aiaomr/purify/api.hpp` 增 `PurifiedSystem`/`SystemImage`；`PurifiedSet.systems` additive。
- 在 P/V/S 现有流程收口处，从当前页图/已拼页裁出系统条与 mask（复用现有 `crop_band_image`、系统 band/来源；不改检测）。
- `PurifiedPage` 继续完整输出；校验 `systems` 与 `pages[].systems` 一一对应、顺序/index 一致。
- 改动集中在 `src/purify/{api,p_flow,scroll_flow,video_flow,page_finalize}.cpp`、`src/purify/system/**`、`src/purify/evidence/**`；新增文件按 `tools/file_size_tiers.py` 登记。
- 验收：现有 purify/cli/skeleton 测试全过；`pages`、JSON、GP 与基线一致；新增系统条与页内切片的像素对拍测试。

### T2 skeleton 系统运行时

- `SkeletonSession` 改为按 `span<const PurifiedSystem>` 追加/取窗口；新增系统级 `build_skeleton` 入口。迁移期旧 page 入口只作为测试适配，不能长期双路径。
- `PageRuntime` → `SystemRuntime`：灰度/mask/`content`/`cut`/坐标 origin 从系统条得来；系统图的 RGB→Gray、flatten/adaptive cut 以系统条为单位；如果与旧整页 cut 导致 JSON/裁片差异，先记录并评估“系统级 cut 是否可接受”，必要时把页级归一化统计作为系统元数据携带，不能默默改阈值。
- header/printed/barline/signature/目标选择/multi-rest 逻辑原样消费 `SystemCore`；`neighbor_top/bottom` 由排序后的系统序列给出；`MeasureCrop.box` 等仍写虚拟 page 坐标。
- 移除 skeleton 的 `PurifiedPage` 像素依赖；V `recover_uncovered_rows` 按 T0 决定迁移/删除；`polish_system_lines` 可暂留（仍是系统内墨迹精修，非页面检测）。
- 文件：`src/skeleton/api/{internal.hpp,build.cpp,page.cpp,system_plan.cpp,measure_cell*.cpp,json.cpp}` 及对应测试。
- 验收：同一组系统条输入与旧 page 路径的 `SkeletonResult` 数据/measure 输入逐项对拍；差异逐条解释并记报告。

### T3 CLI / 窗口 / review / dump

- CLI 的 skeleton→measure→review 循环以系统窗口为单位（不再借用 page 窗口）；`--window-pages` 的替代名/语义在实现时一次定好并同步 help/docs，不保留双语义。
- 默认 no-review 路径不再需要页图；`PurifiedPage` 只保留元数据。`--dump`/`--review` 需要页面图时由 `compose_pages` 按需合成（复用现有 page finalize / review 代码，禁止新写一套渲染）。
- review 的 page 文件、annotations、measure 图、source_id、全局 index、page 号保持格式；先以输出 sha 对拍，再改窗口调度。
- 文件：`src/cli/pipeline/**`、`src/cli/review/**`、`src/cli/core/options.cpp`；`src/measure/tests/unit/test_window_api.cpp` 等测试适配。

### T4 停止默认页合成（删除缝合怪）

- 默认 run：purify 不再为识别生成 `PurifiedPage.image/mask`；P 直接产系统条；V/S 在系统组装处直接产系统条，必要时仍可按需调用 page 投影做 review。页合成/restack 只留在 evidence/review 路径。
- 决策：允许单页识别收口期间的临时页级缓冲（页 RGB/灰度/Otsu），但不得进入 `PurifiedSet` 常驻；V/S stitch 与 restack 的虚拟页分组预算本期暂留，避免改变系统分组/顺序。
- page 预算（`page_max_side_px`）、切页、缩放不再作为识别系统的尺寸决策；系统条保留原生内容比例（只保留既有输入尺度归一化）。若因此改变旧输出，逐单元记录，不把旧行为当硬约束。
- `append_stitched_pages` 等页收口函数要么仅给展示路径使用，要么移入 review；不再出现在 skeleton 主链。
- 验收：`src/skeleton/**` 无 `PurifiedPage` 像素依赖；`--no-review` 全链路无整页画布；review/dump 仍生成完整页面。

### T5 清理与文档

- 删除旧 page 入口/字段/参数中已无消费者的部分；不要为了“兼容”保留并行识别路径。
- 同步：`docs/architecture/outline.md`、`module_contracts.md`、`docs/spec/{purify_spec,skeleton_spec,purify_system_contract_spec}.md`，并在 20261227 页窗口计划中标注“skeleton 页窗口由系统窗口取代”。
- 新增真实行为测试：系统条坐标平移/裁片边界、系统序列邻居、系统窗口边界、page 按需投影、旧 `recover_uncovered_rows` 影响的回归。

## 6. 验收与门禁

- 行为：基线单元的 `skeleton.json`/`measure.json`/`score_doc.json`/GP/MusicXML/MeasureCrop 图与基线对拍；不要求页图逐字节相同，但所有非 page 差异必须列出原因；无未解释的缺系统/多系统/小节变化。
- 结构：默认路径 purify 不分配整页 canvas；skeleton 核心不 include/调用 page 像素；系统条带 provenance 与虚拟 page 号可追溯到源帧。
- 页面语义：assessment 的 page metadata/`preserve_input_pages`/video_row page gate 保持通过；review/dump 文件集合与字段不回退；`--until purify` 的 JSON 兼容。
- 性能：记录 plan_b 与 V 代表单元 `--until measure`/`--until write` 的 peak RSS/wall/CPU；移除页 canvas 后不应更差，内存收益单独记录，不用它替代行为验收。
- 门禁：8 个 C++ 套件、pytest、health 7/7（format/layers/units/spec/config/calibration/px）、`check_layers --strict-submodules`、`git diff --check`；新增/移动文件按 file-size tiers 登记。
- 本轮不新增/修改阈值，不触发 C4 registry 重建；若发现必须改阈值，停止并另立计划。

## 7. 风险、回滚与决策点

- **页级 cut/光照与系统级 cut 不等价**：先实测差异；可接受则记录，不能接受就把页级统计作为只读元数据随系统条携带，不改系统图。
- **系统条上下文不足**：header/向墨扩展/邻系统边界可能超出 band；T1 以旧 skeleton 实际取像素范围做并集，T2 以对拍捕获。
- **V 页语义/重复行**：本次不改 stitch 算法；`page_group`、`source_frames`、`merged_from` 必须保留为虚拟 page 元数据，否则 assessment/review 会丢语义。
- **`recover_uncovered_rows`**：T0 先测；有真实补行就迁到 purify 或其他系统级完整性步骤，不在 skeleton 留 page 依赖。
- **工作区并行 WIP**：不把 Round 4 perf 改动混入本重构提交；每步独立提交、独立对拍。
- 回滚：按 T0–T4 独立提交回退；不在生产代码保留长期 page/system 双路径。完成 T4 后旧 page 识别入口应删除。

## 8. 提交/交付顺序

1. `refactor(purify): add system strips to PurifiedSet`（T1，additive）
2. `refactor(skeleton): consume systems instead of pages`（T2）
3. `refactor(cli): system windows and on-demand review pages`（T3）
4. `refactor(purify): stop composing pages on default path`（T4）
5. `docs+tests: remove page handoff residues`（T5）
6. 报告：`docs/reports/20261228_system_direct_handoff.md`，含基线命令、对拍结果、差异清单、峰值/墙钟、未验证项。

本轮交付完成的标准：识别路径以系统为一等对象，page 仅作为可选视图；系统拼接算法一行不改，后续 4/5/6 与两版融合可在该模型上另行研究。
