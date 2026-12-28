# purify ↔ skeleton 系统行契约规范 v0.2

状态：**P2/P2.5/P3 已实现；T10–T14 多行/RowPlan/ownership 已实现**（`detect_systems`
默认开启，skeleton 只消费 purify systems，legacy 整页行检测已删除）。本文件为两侧代码唯一
契约；与 `purify_spec.md` / `skeleton_spec.md` 冲突时以本文件为准，并同步回那两份。
T10–T14 的增量（RowPlan、多 staff/TAB 行、RowCrop、shared_barlines）见 §11；正文旧段中
“v1 最多 2 行/不读 RowPlan”等描述由 §11 覆盖。

**2026-12-28 T4 系统直供（当前口径）**：skeleton 只消费 `PurifiedSet.systems`
（`PurifiedSystem{ScoreSystem system; SystemImage frame; source_frames}`）；`SystemImage`
为全宽系统条（image/mask/page_rect/page_width/page_height/neighbor_top/neighbor_bottom），
坐标仍是虚拟 page 坐标。默认识别路径不保留 `PurifiedPage.image/mask`；页图由
`purify::compose_pages(set, page_indices, with_mask)` 从系统条按需重建（零系统页在
`keep_page_images` 时用 page fallback）。skeleton 按虚拟页完整系统组输入（窗口不拆页），
用同页系统条重建临时页级灰度做页级 flatten/cut；`recover_uncovered_rows`/旧页像素入口已删除。
本文件 §5.1/§5.2 中关于页重排/页像素路径的历史实现以该口径为准。

## 0. 范围

规定 purify 交付给 skeleton 的“乐谱行（系统）”数据及 skeleton 的消费方式：

- purify：识别系统行、给出几何与行结构、可选地把系统重排成“只含乐谱行”的新页；
- skeleton：只在这些行内部切小节、切 header，不再做整页行检测与系统配对。

**行结构是识别层的输入**：有效 `RowPlan`（`recognition::ImageProfile.row_plan`，由 T10
产出、T11 CLI `--rows` 覆盖；空时回退 flat `profile.rows`，再空才推断）声明“一个系统自上
而下有哪些行/轨/乐器/目标”。purify 按 `RowPlan` 的 per-system pattern 定位与校验，不自行
决定顺序；skeleton 只消费 purify 的 systems；`layout_rows` 仅保留 legacy 单 pattern
声明一致性提示（冲突记 `layout_conflict`，以 purify 为准；多 pattern 不再传
`layout_rows`，避免伪冲突）。行/轨/乐器模型见 `row_plan_spec.md`。

不在本契约内：音符/TAB 数字读取（measure）、拼接策略本身（`purify_spec.md` §3.2）、
多谱表合并。

## 1. 类型

```cpp
// common/api.hpp：垂直行类型；purify 产出、skeleton/measure 消费。
enum class RowKind { kStaff, kTab, kNumber };

namespace purify {

// T13/T14：RowLine 在旧 kind/lines 上追加 RowPlan 原始元数据 + 可选 RowCrop。
struct RowCrop {                 // T14 per-row owned crop（仅 multi-staff 系统的 staff/TAB 行填）
    common::Rect box;            // 净化页坐标：x=0,w=page.width；y=y0..y1 为本行权威垂直范围
    common::Image image;         // 尺寸==box：本行墨迹 + 共享结构切片 + 本行 staff/TAB 线；他行/装饰白
    std::vector<float> lines;    // 本行线位 y，相对 image 左上角
};
struct RowLine {                 // 系统内的一行（T13 元数据；T14 cut 后仅 kept 行）
    RowKind kind{RowKind::kStaff};
    std::vector<float> lines;    // 页面坐标 y，自上而下
    common::Instrument instrument{common::Instrument::kUnknown}; // RowPlan 原始 instrument
    std::optional<common::TrackId> track;   // RowPlan 显式 @track；空=默认分组
    common::RowDisposition disposition{common::RowDisposition::kKeep}; // kDrop=`~`
    bool target{false};          // 显式 `*` 标记（T15 目标选择输入）
    std::optional<int> transpose_semitones; // RowPlan 显式移调
    std::optional<RowCrop> crop; // T14 cut 填；空=legacy 1 staff(+TAB)/未提供
};

struct MergePart {               // 跨帧合并的一段来源
    int frame{0};                // 输入帧/页下标（0 起）
    int y0{0};                   // 该帧内被采用的像素行区间 [y0, y1)
    int y1{0};
};

struct SystemOrigin {            // stitch 阶段的跨帧合并证据（P/S、单帧恒为空）
    common::Rect band;           // 页坐标
    std::vector<MergePart> merged_from;
    double merge_confidence{1.0};
};

struct ScoreSystem {             // 一条乐谱行（系统）；与 purify 内部检测用的 detail::SystemBand 不是同一类型
    int index{0};                // 1 起，跨页连续
    int page{0};                 // 所在净化页下标（0 起）
    common::Rect band;           // 页面坐标：含号行/和弦提示 + 上下冗余白边
    common::Rect core;           // 页面坐标：只含线块（不含标记与冗余）
    float deg{0.0f};             // 谱线间距（px）；见 §3
    bool deg_estimated{false};   // true=由 TAB 弦距换算（无五线行）
    std::vector<RowLine> rows;   // 行结构，自上而下，顺序与 profile.rows 一致
    std::vector<RowKind> missing_rows;  // 声明了但没找到的行（顺序同 profile.rows）
    bool layout_inferred{false}; // true=profile.rows 为空，按 staff+TAB 配对推断
    std::vector<int> mark_rows;  // band 内属于“号行/和弦提示”的行号（诊断用）
    bool clipped_top{false};     // 上边界贴页顶，标记可能被切
    bool clipped_bottom{false};  // 下边界贴页底
    int source_page{0};          // 重排前来自哪一页（-1=未知）
    // 跨帧合并证据（§5.1）：空 = 单帧；非空 = 由这些 (帧, 行区间) 拼成一条。
    std::vector<MergePart> merged_from;
    double merge_confidence{1.0};  // 0..1；单帧恒为 1.0
    std::vector<int> shared_barlines; // T14：内部共享小节线 x（净化页坐标，升序；不含最左起始线）
};

}  // namespace purify
```

`PurifiedPage` 增补五个字段（其余不变）：

```cpp
struct PurifiedPage {
    common::Image image;                 // 已裁白边；restack=true 时是重排页；页面坐标=image 坐标
    std::vector<purify::ScoreSystem> systems;   // 空 = 本页未做系统识别
    bool restacked{false};                      // image 是否为“只含乐谱行”的重排页
    std::vector<common::RowKind> layout;        // 本页声明的行结构；空=按 staff+TAB 推断
    std::vector<purify::SystemOrigin> system_origins;  // 跨帧合并证据；空=无
    // mask / index / source_id / seams 语义不变；裁白边后不再有 content 字段
};
```

后三个字段只给 dump/诊断与 apply 挂证据用，skeleton 不依赖。

`PurifyOptions`（D1 拍板后 `detect_systems` 默认开启）：

| 字段 | 默认 | 语义 |
|---|---|---|
| `detect_systems` | `true` | 默认产出 `systems[]`；显式 `false` 时 `systems` 为空、其余行为不变（仅 API/契约测试用，CLI 无关闭开关） |
| `restack` | `false` | 需要 `detect_systems`（默认已开）；见 §5 |
| `system_margin_deg` | `1.2` | core 上下的冗余白边（deg 倍数） |
| `mark_margin_deg` | `2.5` | core 上方为号行/和弦提示额外留的高度 |
| `restack_gap_deg` | `2.0` | 重排时相邻 band 之间的空白 |
| `original_png_dir` | `""` | 重排前原页落盘目录；空=不落盘（CLI 仅 dump/review 时填） |

行结构不从 options 传：purify 直接读入口已有的 `recognition::ImageProfile.rows`
（`purify(frames, profile, options)` 的第一个参数就带着它）。
`profile.rows` 为空时退回“staff+TAB 配对”，并在每个 `ScoreSystem` 上置 `layout_inferred=true`。

`skeleton::SkeletonOptions`：

| 字段 | 默认 | 语义 |
|---|---|---|
| `polish_system_lines` | `true` | 在 band 内 ±2 px 精修线位；不改 band |

`systems_from_purify` 已删除（无回退开关，skeleton 只消费 purify systems）；旧字段 `layout_rows`
保留，仅用于与 purify 声明对比（不一致记 `layout_conflict`，以 purify 为准）。

## 2. 坐标与不变量

1. 所有 `Rect` / `lines` 都是**当前净化页**坐标（restack 时是重排页）。
2. `systems` 按 `(page, band.y0)` 升序；`index` 1..N 跨页连续。
3. `core` = 全部 `rows[].lines` 的最小/最大 y 外扩 2 px；`band.y0 = core.y0 −
   (mark_margin_deg + system_margin_deg) × deg`（下限 0），`band.y1 = core.y1 +
   system_margin_deg × deg`（上限页高）；x 口径 v1 固定整页宽 `[0, page.width)`（不做横向裁剪）。
4. 同一页内相邻 band 不重叠；restack 时 `band[i].y1 + round(restack_gap_deg×deg[i+1]) ≤
   band[i+1].y0`（间隙按后一条系统的 deg 计）。
5. band 必须包含号行（若有）；`mark_rows` 列出行号，`clipped_top` 表示可能被页顶切掉。
6. `rows` 的顺序必须等于 `profile.rows`（声明即契约）；**未声明的行一律丢弃**，
   既不出现在 `rows`，也不进入 `core` / `band` 的纵向范围。
   `kStaff` 行的 `lines.size()` 为 4–6，`kTab` 行为 3–6；找不到的声明行进 `missing_rows`。
7. 声明为空时（`layout_inferred=true`）才推断（按块类型给 staff/tab，TAB-only 页得到
   `rows=[tab]` 且 `deg_estimated=true`）。有声明时**禁止**推断：缺行记 `missing_rows`，全缺则
   丢 band（`declared_rows_not_found`）。
8. 确定性：同输入重复运行稳定；不依赖容器迭代序。

## 3. `deg` 口径

- 有 `kStaff` 行：取**第一条 staff 行**相邻线距的中位数（px，四舍五入 0.1）。
- 只有 `kTab` 行：`deg = 弦距中位数 / 1.5`，`deg_estimated=true`。
- `deg ≤ 0`：丢弃并记 warning。

## 4. 检测口径

消费方只依赖 §2 的几何/行结构不变量与 §3 的 `deg` 口径；参数集中在 `SystemDetectParams`
（`src/purify/system/detect.hpp`），标定值见计划 §P2。两条路径：

- **V 拼接**（`detect_system_bands`，stitch 用）：页高比例阈值（块 gap `max(30,4%H)`、配对
  `max(60,12%H)`、带高 <20 px 丢、低带过滤）。已冻结，改动要重跑 V 拼页回归。
- **系统行识别**（layout 用）：按页内 staff 线距 `s` 自适应：块分组 ≈2.2s，按块内线距比分类
  staff/TAB（≈1.0s/≈1.5s），缺弦同类块合并后按结构组带；灰度阈值也按页自适应。拼接页高
  3700–4000 px，页高比例阈值会并块/并带，不能与 V 拼接共用。最后一条带以下的残区用相对
  线行阈值补检短系统；残区只有一条系统、局部线距直方图计数不足时，复用全页线距重试
  （已能识别出残区带时保持原结果）。

**按声明严格配对**：检测出候选线块后，按所选 `RowPlan` pattern 的行顺序与类型逐行匹配
（`kStaff`→4–6 线，`kTab`→3–6 线）；匹配不上的声明行进 `missing_rows`；**未声明的线块丢弃**
（`undeclared_row_dropped`），不计入 `core`/`band`；一行都没匹配上的 band 整条丢弃
（`declared_rows_not_found`），**不回退推断**；行数不一致以声明为准并记 `declared_row_mismatch`。

T12/T13 起一条 band 支持 N 个 staff 块 + 至多 1 个 TAB 块（Hello 11 staff/TAB 无 TAB）；
无 TAB 页按 `RowPlan` 纯 staff pattern 的 staff 数分组（不能整除时记
`no_tab_row_grouping_ambiguous` 并按间距分组）。`kNumber` 不占线块，只进 `mark_rows`，
空间由 `mark_margin_deg` 预留。pattern 绑定/匹配/歧义见 §11.1。

## 5. restack 规则

restack=true 时，purify 用 `band` 从原页裁每条系统，按 `systems` 顺序纵向堆叠：

1. 行间空白 = `restack_gap_deg × deg`；页首/页尾各留 1 个 `system_margin_deg×deg`。
2. 只保留 band 内像素；标题/BPM/作者/水印/空白一律丢弃。
3. 页切分只在两条 band 之间进行，`max_side_px` 超限则换页；**不得**切断 band。
4. 单带 > `max_side_px` 时整条保留、不缩放，记 `restack_band_overflow`。
5. 重排后 `page` 为新页下标，`index` 跨页连续。
6. `seams` 置空（重排页没有帧缝）；重排结果只保留重排页，不保留原页像素。原页在重排前由
   purify 写成 `page_XXX.original.png`：`--dump-level full` 或 `--review-level full` 时 CLI 经
   `PurifyOptions.original_png_dir` 指定目录；原页像素在最后一条 band 搬完后释放（见 §5.2）。

### 5.1 跨帧“同一条小节”的合并

帧缝落在一条系统中间时（V 常见：上半在上一帧、号行被切在下半），purify 在排 `systems[]`
前先合并（仅 `detect_systems=true` 时执行，关闭时页面像素不变）：

1. 只考虑“上帧末带贴底 + 下帧首带贴帧顶”的相邻帧对。对齐用**谱线网格**：上帧末带下方的
   staff 线与下帧首带剩余 staff 线按线号求帧偏移，残差 ≤2 px 且并集正好补成 5 根等距线才继续；
   灰度 NCC 只在候选偏移间消歧（不作对齐搜索）。
2. `merge_confidence` = 结构残差归一化（0.75）+ 拼接点灰度 NCC（0.25，<0.60 拒绝）；
   `≥0.80` 才合并。
3. 合并 = 上帧缺失带（号行 + 系统上部线块）+ 下帧首带下半，`merged_from` 记两段
   (frame, y0, y1)，`merge_confidence` 记实际值。
4. 两帧都是完整副本时保留更完整的一条，记 `system_duplicate_dropped`，不写 `merged_from`。
5. 网格/结构/置信度任一不过时保留两条并记 `system_merge_uncertain`：**宁可重复，也不丢小节。**
6. 只按输入顺序合并，不做跨帧重排。

不变量：合并后 `systems` 按行序升序、`index` 连续；`merged_from` 非空时
`merge_confidence < 1.0`；行结构必须等于 `profile.rows`，缺行进 `missing_rows`。
stitch 的合并证据经 `PurifiedPage.system_origins` 按 band 重叠挂到对应 `ScoreSystem`；
P/S 或单帧时 `system_origins` 为空、`merged_from` 为空、`merge_confidence=1.0`。

### 5.2 实现与内存生命周期（T4 系统条投影）

- restack：`recognize_page` 在原页完成检测/所有权/裁条后，`finish_system_layout` 调
  `restack_system_records`（不再拼整页、不重跑检测/Otsu）：按 `RestackParams` 布局虚拟页，只从
  源系统条复制 band 重建目标条并平移系统/`RowCrop`/共享小节线坐标；原页在 `restack` 时按
  `original_png_dir` 写 `page_XXX.original.png`（写失败只记 stderr、不阻断）。
- 测试入口：`restack_systems`（整页输入 → `vector<RestackedPage>`）与 `restack_system_records`
  共用 `collect_order`/`layout_pages` 的布局、校验与告警，保留用于布局/溢出单测；页面级流式
  `restack_systems_each` 已随页路径删除。`restack_system_records` 把 `set.systems` 移入局部
  `source`，函数返回时统一释放；不再有逐源页 release 回调。布局校验与告警都在任何像素搬运前完成。
- 重排页 `mask`：`keep_page_mask=true` 时给“空 bits、与最终页同尺寸”的掩码（裁白边后按最终页
  `image.width/height` 回填 `width/height`；不分配 W×H 全零数组）。语义仍是全 0 掩码：
  `report.json` 的 `mask` 为 `{width,height,coverage 0.0}`，`dump` 对全 0 掩码不产生 mask 标注
  （`mask_regions` 无非零连通域）；`keep_page_mask=false` 时 mask 为空。
- 批量 `purify_owned` 在 finalize/重排前释放输入帧；整批输出与旧路径逐字节一致。

## 6. skeleton 消费契约

skeleton 只消费 purify systems（无回退开关、无 legacy 整页行检测）：`SystemLayout` 的
band/page/deg 直接取本契约；`rows[].lines` 默认取 `rows[].lines`（`polish_system_lines` 时
band 内 ±2 px 重测）；`MeasureCrop` 全部用新页坐标。某页 `systems` 为空（仅当调用方显式
`detect_systems=false` 或 purify 没找到系统）时：该页跳过并记 `skeleton_systems_missing`
（每空页一次，message 含 page index 与 `page skipped`），**不回退**旧路径也不猜；所有页都
没有可用系统时 build 返回 `E_SKELETON_FAILED`，Error 消息拼入该 warning。重排页同样已裁白边、
`mask` 按新页给（可全 0）；`layout_rows` 与声明不一致时记 `layout_conflict`，以 purify 为准。

## 7. 错误、警告与降级

除标了 skeleton 的两行外都在 purify 层。| code | 触发 | 行为 |
|---|---|---|
| `systems_not_found` | 检测到 0 条 band | `systems` 空，其余不变；skeleton 记 `skeleton_systems_missing` 并跳过该页 |
| `row_plan_binding_missing` | `@page.system` 绑定指向的页/系统不存在 | 仅 warning（页号越界在 apply；页内系统号越界在 layout），不猜绑定 |
| `no_tab_row_grouping_ambiguous` | 无 TAB 纯 staff 声明数不能整除检测到 staff 块数 | 记 warning，按线距间距分组 |
| `declared_row_mismatch` | 声明行与线块不一致 | 按声明裁 band，缺的进 `missing_rows` |
| `undeclared_row_dropped` | 未声明的线块 | 丢弃（info） |
| `declared_rows_not_found` | band 的声明行全不匹配 | 整条 band 丢弃，不回退推断 |
| `dropped_row_missing` | `~`（kDrop）声明行缺失 | 仅 warning；不记 `declared_row_mismatch`，不阻塞其它行 |
| `rows_inferred` | `profile.rows` 为空 | `layout_inferred=true` 并推断 |
| `system_band_too_short` / `system_band_clipped` | 带过短 / 贴页边 | 丢弃 / 保留并置 `clipped_*` |
| `mark_rows_missing` | P3 前不发射 | 保留 band，仅提示 |
| `restack_band_overflow` | 单带高于 `max_side_px` | 整条保留，不缩放 |
| `skeleton_systems_missing` | 某页 `systems` 为空 | 每空页一次 warning，页跳过；全空→`E_SKELETON_FAILED`（见 §6） |
| skeleton 另两条 | `layout_rows` 与声明冲突 / polish 找不到墨迹行 | 以 purify 为准 / 保留 purify 线位，整次一次 |
| P2.5 合并类 | `system_merged_across_frames`、`system_duplicate_dropped`、`system_merge_uncertain` | 规则见 §5.1 |

失败语义：purify 不因行识别失败而整体失败（`systems` 可为空并记 `systems_not_found` 等
warning）；skeleton 在所有页都没有可用系统时才报错，Error 消息拼入 `skeleton_systems_missing`。

## 8. dump / schema

purify 新增 `systems.json`（`schema_version: 1`），与 `page_XXX.purified.png` 同目录。字段：
`pages[]{page,image{width,height},restacked,layout[],layout_inferred,systems[]{index,
band/core（[x0,y0,x1,y1]）、deg,deg_estimated,missing_rows[],rows[]{kind,lines[]},
source_page,merged_from[],merge_confidence}}`。T13/T14 的 row 元数据、`crop`、
`shared_barlines` 目前**不进** `systems.json`（schema 仍 1；仅内存产品契约，dump/诊断待
需要时再加，见 §11.5）。

`skeleton.json`：本次 build 有 system 来自 purify 时，顶层加 `"contract": "purify_systems_v1"`，
且**所有** `systems[]` 条目带 `from_purify`、`deg_estimated`、`merged_from`、`merge_confidence`
（V 行兜底等其他来源取默认值：false/false/[]/1.0）。旧整页检测路径已删除；空结果不输出契约键。
`band`/`rows[].lines` 语义不变（坐标已是新页）；重排前原页只在 `--dump/--review` 落盘。

## 9. 验收

| 项 | 判据 |
|---|---|
| 结构 | `skeleton.json` 的系统数、格数、`printed` 集合与冻结基线一致（P4 允许提升） |
| 几何/确定性 | band 与 `skeleton.json` 逐值相等；同输入两次 `systems.json`/`skeleton.json` 逐字节一致 |
| 视觉 | 重排页无标题/BPM/水印；行间无重复、无截断；号行完整 |
| 回归 | P 三首 `f1=1.000`、V hanabi `f1=1.000`（247 音）、`ctest` 7/7 |
| 默认开启 | CLI 不传 `--detect-systems` 也产出 `systems.json`/`systems[]`；`--detect-systems` 仍接受（兼容 no-op）；`--restack` 正常 |
| 显式关闭 | API `detect_systems=false` 时输出与契约前逐字段一致（CLI 无关闭开关） |
| 缺 systems | 空页记 `skeleton_systems_missing` 并跳过（每空页一次）；不回落旧整页检测；全空→`E_SKELETON_FAILED` |
| 声明行 | `--rows staff,tab`：rows 顺序/类型与声明逐个相等；missing_rows 为空或解释清楚 |
| 严格丢弃 | `--rows staff` 跑 staff+tab 页：TAB 不出现（undeclared_row_dropped），rows 只有 staff |
| 跨帧合并 | yuai 帧缝处系统合并后完整、条数不减、printed 不丢；无关帧不合并 |

### 9.1 默认开启与回滚

- 2026-12-15 用户拍板 D1“切默认 + legacy 删除”：`PurifyOptions.detect_systems` 与 CLI
  `RunOptions.detect_systems` 默认 `true`；skeleton 只消费 purify systems（legacy 整页行检测已删）。
- CLI `--detect-systems` 保留为兼容 no-op（默认即开）；**不提供** `--no-detect-systems`，也不在
  `configs/purify.toml` 增加开关（`PurifyOptions.detect_systems=false` 仅 API 直接调用/契约测试用）。
- 回滚：`git revert` 本默认切换及同系列 legacy 删除 commit（代码/测试/文档一起回退）；不通过
  CLI 开关或配置回退。

## 10. 开放问题

已定（2026-11-27 拍板）：`RowKind` 放 `common`；`mark_rows` v1 只给行号；原页不进内存
（仅 dump/review 落盘）；P 类只开 `detect_systems`，不开 `restack`；`restacked`/`layout`
只给 dump/诊断，skeleton 不读；合并只随 `detect_systems` 执行。P2/P2.5 实测见计划。
2026-12-15 拍板（D1）：切默认 + legacy 删除——`detect_systems` 默认开启（见 §9.1），CLI 保留
`--detect-systems` 兼容 no-op、不提供 `--no-detect-systems`；skeleton 删除整页行检测，只消费
purify systems。

未决：

1. `systems.json` 是否进 assessment 读取面（现在只读 `skeleton.json`）；倾向先只给人看。
2. 多 staff 行（双谱表）的 `rows[]` 要几条、`deg` 取哪行，等真实样本再定。
3. `merge_min_confidence`：yuai/stay 三处实测 0.969–0.995，离 0.80 较远；阈值先保持 0.80
   保守，等更接近阈值的样本再校准。

## 11. T10–T14 增量：RowPlan、多行与行归属（2026-12-23，已实现）

### 11.1 RowPlan 消费与绑定（T13）

- 有效计划来自 `recognition::ImageProfile.row_plan`（T10；CLI `--rows` 覆盖后由
  pipeline 写入 profile）；为空时回退 flat `profile.rows`（legacy 单 pattern）；两者都空
  才走 `rows_inferred` 推断（N 个 staff 块→N 个 kStaff，TAB 块→kTab；TAB-only 页得到
  `rows=[kTab]`、`deg_estimated=true`）。`profile.rows` 与 `profile.row_plan` 的 legacy
  投影由 recognition 保证一致。
- 每个 pattern 可带 `@page.system` 绑定（1 起）。对每条 band：
  1. 先找绑定到本页本系统号的 pattern；命中即用（即使匹配差也以绑定为准，不换别的）。
  2. 否则在未绑定 pattern 中找 full match（缺行/未声明块均无）；多个 full 且 rows 不同
     → `E_PURIFY_FAILED`（message `row plan ambiguous ... unbound patterns [...] match the
     detected block sequence ...; bind them with @page.system or use identical row specs`）；
     rows 相同取首个。
  3. 无 full 时取 matched_rows 最多、缺 kept 行最少、缺 `~` 行最少的候选；并列且 rows
     不同 → 同上歧义错误；无任何匹配行 → `declared_rows_not_found` 丢 band。
  4. `~`（kDrop）行参与匹配与 band 布局，但缺失只记 `dropped_row_missing`；kept 行缺失
     按页只记一次 `declared_row_mismatch` 并保留仍可用的线块。
- 绑定指向不存在的系统（页内）或页（输出页数外）→ `row_plan_binding_missing` warning；
  不生成空系统、不猜。
- 无 TAB 的纯 staff 页：按绑定/全部 pattern 的 staff 数 K 分组（K 不一致则 0 回退间距）；
  检测到的 staff 块数不能被 K 整除 → `no_tab_row_grouping_ambiguous`，按间距分组。
- `RowLine` 携带 `instrument/track/disposition/target/transpose_semitones` 原始元数据；
  `kNumber` 行 lines 为空（无几何），保留在 rows 供 `mark_rows` 诊断/下游占位。

### 11.2 多 staff/TAB 检测与布局（T12）

- `SystemBand` 扩展为 N staff 线块 + 至多 1 TAB 线块；检测按页内线距自适应分组，TAB
  存在时以 TAB 为锚，无 TAB 时参考 11.1 的分组提示/间距。TAB-only 页保留 `rows=[tab]`。
- band/core/deg：`core` 取所有 `rows[].lines` 最小/最大 y 外扩 2 px；`deg` 取首条 staff
  行相邻线距中位数（四舍五入 0.1），仅 TAB 行时 `弦距/1.5` 且 `deg_estimated=true`；
  `band` 按 `mark_margin_deg`/`system_margin_deg` 外扩并 clamp 页内。多 staff 行的真实
  线距可不同（p12 treble 16deg / bass 20deg）；skeleton T20 起逐行用自身 line 中位数。
- T13 起 `declared_rows_not_found`/`undeclared_row_dropped` 等按 pattern 行类型/数量
  匹配；不再有 v1 “最多 2 线块”限制。

### 11.3 行归属与切割（T14）

- 仅当系统含 **≥2 个 staff 行**（kind=kStaff 且 lines≥2，含 kDrop）时进入 ownership；
  legacy 1 staff(+TAB) 不转灰度/不算 Otsu、不填 `crop`/`shared_barlines`，行为与旧路径
  一致。
- 算法（`src/purify/crop/row_ownership.*`，C4 状态 derived/uncalibrated，T31/T24 登记）：
  - 整页 Otsu 二值墨迹；按线带 run 生成线 owner；竖 run 贯穿全部 staff/TAB 行（run
    覆盖行带且端点容差 margin）的列聚成共享小节线；最左 system 起始线/brace 仍是
    共享结构（mask 内）但不进 `shared_barlines`；`shared_barlines` 为内部共享小节线
    x 中心（升序，净化页坐标），可能含最右终止线，不含左起始线/brace。
  - `sym = 墨迹 − 线 owner − bar mask` 的 8-连通分量按行锚定/几何/文本/弧/ledger
    规则归 row / shared / decoration；他行墨迹与装饰（歌词、和弦名、力度、小节号等）
    不进任何行 crop；未决分量按 adjacent shared 兜底（仅内部诊断 `unresolved_components`）。
  - 每个 kept staff/TAB 行生成 `RowCrop`：`box={0,y0,page.width,y1-y0}`（y0/y1 为本行
    权威垂直范围：owned/shared 分量 bbox ∪ 本行线位带 ∪ 共享小节线切片，外扩 1–2 px，
    clamp 到 band）；`image` 与 box 同尺寸 RGB，白底仅拷入本行 staff/TAB 线、本行
    覆盖的共享小节线切片、归本行的分量像素；`lines = rows[i].lines − box.y`。
  - `crop.image` **不裁 header/signature 列**：谱号/调号/拍号（若归本行）仍在 image 中；
    skeleton 的逐行 header/signature 左切仍按其 page x 生效（切后才给 measure）。
  - `kNumber` 行无几何、不生成 crop（T15 会将其排除在几何/空白切分之外，仅保留零高
    MeasureRow 占位）；kDrop 行参与归属/布局，cut 后从 `ScoreSystem.rows` 移除。
  - `rows[]` 顺序、kept 行 `lines`（净化页坐标）及 instrument/track/target/transpose
    元数据不变；`mark_rows` 按删除后的 kept 下标重映射。
- T15 消费（skeleton）：`ConsumedSystem.row_crops` 与 rows 对齐；多 staff 系统所有
  staff/TAB 行有 crop 时以 `crop.box.y` 为权威行界（不做空白行切分），x 先按逐行
  header/signature 切线/TAB 谱号切线裁剪再与 measure 列求交，从 `crop.image` 切出
  `MeasureRow.image`（即使 `keep_crop_sub_images=false` 也填，保证 measure 读到的
  行图已去外来墨迹）；legacy 路径保持旧页图裁剪与 `rows[]` 空。
- `shared_barlines` 的 skeleton 切分消费：`ensure_plan_boxes` 先检测 header，将
  `x <= header.max_header_right()` 的共享线丢弃（Hello page-01 的 4/4 拍号竖笔曾被
  ownership 当小节线；header 右缘 541 丢弃 513），其余补入 `find_measure_boxes` 的
  整带竖线扫描（现有起始 run 保留为左界；无起始 run 时以 x0 补左界，header 切分再裁）。
  Hello 11-staff 页最终起点 360..363 + 共享 730,1094,1498,1831,2202,2544,2950,3317
  → 9 个分界 → **8 个显示格**；p12 brace-only 形态由 x0 兜底（真实 p12 multi-staff
  e2e 见 T31 未验证清单）。

### 11.4 验证与限制

- 证据：purify 46 cases / 983 assertions；skeleton T15 30/431（后 T20 36/482）；Hello
  page-01 8 格、target 0 noteheads（T15/T16）；T14 新测试 `row_ownership_cut_test.cpp`
  覆盖 tight 2-staff、kDrop 移除、legacy 1staff+TAB；T14E 实验 6 页/63 rows（Python
  参考标签，不是 C++ 实测准确率）。
- 限制：p7/p8 整页来源未定位未验；p12/parade multi-staff 的网格/归属 e2e 未由 T14 实测；
  C++ ownership 精度/耗时未单独量；T14 `shared_barlines` 只给切分，`detect_structure_marks`
  仍走自身五线带扫描（多 staff 的内部 barline marks/反复记号可能缺，未验）；未决 gap
  ink 兜底 shared 仅内部计数，无 warning/JSON。详见
  `docs/archive/reports/20261223_t14_ownership_impl.md`、`20261223_cp2_checkpoint.md`。
