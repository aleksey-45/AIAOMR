# purify 实现规范（purify spec）

> 状态：Draft v0.1（2026-11-13）；**2026-12-28 T4 系统直供更新**。上级设计见 [architecture/purify.md](../architecture/purify.md)；
> 审核图见 [architecture/manual_review.md](../archive/architecture/manual_review.md) 与
> [manual_review_spec.md](manual_review_spec.md)。本文件是编码依据，不是新架构。
> 实现任务见 [plan/purify_plan.md](../archive/plan/purify_plan.md)。

## 0. 范围

- 输入：一帧或一叠已解码图片（`common::Image`）+ `ImageProfile`。
- `ImageProfile.string_count` 只作为元数据透传；净化不依赖弦数、不做字符串判断。
- 输出：`PurifiedSet`：**系统条 `systems[]` 是识别主交付**（`PurifiedSystem`：系统图/掩码/page_rect/
  行结构与来源）；`pages[]` 保留虚拟页元数据，默认识别路径不再保留页图（`compose_pages` 按需
  投影）；UI/无效区掩码、帧/拼接报告继续输出（`detect_systems` 默认开启，契约见
  [purify_system_contract_spec.md](purify_system_contract_spec.md)）。
- 只做机械图像处理；不读音符、不调用 AI、不生成 IR。系统行/行带/deg 归 purify（D1），
  skeleton 只消费。
- 失败保留原图并记 warning；只有完全无法产出页面时才报错。

## 1. 数据契约

```cpp
enum class PurifyClass { P, V, S };

struct Mask {
    int width, height;
    std::vector<uint8_t> bits;   // 0=可用，255=无证据/UI；按行存储
    bool empty() const;
};

struct PurifiedPage {
    Image image;                 // 展示投影图；T4 起默认为空，仅 keep_page_images 的零系统页 fallback
    Mask mask;                   // 可选证据：默认空；非空时与 image 同尺寸（keep_page_mask）
    int index;                   // 从 0 开始
    std::string source_id;       // 原文件名/帧号/段号
    std::vector<int> seams;      // 拼接接缝 y；重排页为空
    std::vector<ScoreSystem> systems;   // 默认开启时产出；显式 detect_systems=false 时为空
    bool restacked{false};       // image 是否为重排页
    std::vector<common::RowKind> layout;   // 声明的行结构；空=推断
};

struct PurifyWarning {
    std::string code;
    std::string message;
    std::optional<Rect> where;
};

struct PurifyReport {
    PurifyClass cls;
    std::vector<PurifiedPage> pages;   // 摘要镜像，便于序列化
    std::vector<PurifyWarning> warnings;
    int input_frames{0};
    int dropped_frames{0};
    int output_pages{0};
    double duration_ms{0};
};

struct PurifiedSet {
    std::vector<PurifiedPage> pages;   // 虚拟页元数据/展示投影描述
    std::vector<PurifiedSystem> systems; // 识别主交付（全宽系统条；skeleton 只消费它）
    PurifyReport report;
};

struct SystemImage {
    Image image;                 // 全宽系统条（含 skeleton 所需上下文；x=0、宽=页宽）
    Mask mask;                   // 与 image 同尺寸；空=页面未保留 mask
    Rect page_rect;              // 系统条在虚拟页的 y 范围
    int page_width, page_height; // 虚拟页尺寸
    int neighbor_top, neighbor_bottom; // 相邻系统 band 边界（page y）；首/末为 0/页高
};
struct PurifiedSystem {
    ScoreSystem system;          // 几何/行结构（虚拟 page 坐标）
    SystemImage frame;           // 系统条像素
    std::vector<int> source_frames;
};
```

约束：

- 页坐标仍是虚拟 page 坐标：页面最终尺寸在 `image_width/image_height`（即使 page.image 为空）；
  旧 `content` 字段不单独记录。默认识别路径不保留页图；有系统页的页图由 `compose_pages(set,
  page_indices, with_mask)` 从系统条按 page_rect 重建（缺条/越界/覆盖不全显式报错）。
- 页面级 `mask` 是**可选证据**，默认不产出（`PurifyOptions::keep_page_mask=false`）：
  P 类不做 UI 检测，恒无信息；V 类拼完页后只剩 dump/review 用途。
  开启后 `mask` 与 `image` 同宽高，`mask=255` 表示该区域无证据（UI/滚动条/遮挡）。
  skeleton/measure 当前不读页面级 mask，别把它当"下游必须 abstain"的契约。
- 掩码只标记，不修改像素；不做 inpaint/生成。
- `source_id` 用原文件名或 `frame_003`/`segment_002`，便于追溯。
- 输出页顺序稳定；V/S 拼页失败时输出多页而不是强拼。

## 2. API

```cpp
struct PurifyOptions {
    bool enable_deskew{true};
    double min_deskew_deg{0.5};    // 小于此不转
    double max_deskew_deg{5.0};    // 大于此记 warning，不强转
    double min_overlap{0.05};      // V/S 拼接最小重叠
    double max_ui_cover{0.40};     // 单帧 UI 覆盖率上限
    double content_margin{0.01};   // 内容框外扩（页宽/高比例）
    int input_max_side_px{0};      // 输入降采样最长边（0=4096；类画像 P 8192、V/S 5120）
    int page_max_side_px{0};       // T4：仅 stitch/restack 的虚拟页分组预算，不再缩放/切识别页
    bool keep_page_images{false};  // 仅允许保留零系统页的 fallback 页图/掩码（review/dump 用）
    bool evaluation_mode{false};   // 评估模式：页面收口只能告警/降级的场景置 report.degraded（人工 review 保持 false）
    // P 的尺度归一化在页内实测（见 §7.8），不使用下面的 V/S 上下界：
    double min_staff_spacing_px{20.0};  // V/S：deg<min 放大
    double max_staff_spacing_px{30.0};  // V/S：deg>max 缩小
    int max_pages{64};
    std::vector<std::string> source_ids;  // P 多页来源标识；空则自动生成 frame_XXX
    bool stitch_gaps{false};              // V：无可信重叠时按输入顺序直接接上（默认仍多页）
    bool clean_video_ui{false};           // V：拼页前裁/抹 UI 条并裁空白边（视频截图适配）
    bool system_stitch{false};            // V：系统带级对齐/去重（优先于整帧拼接）
};

Result<PurifiedSet> purify(std::span<const Image> frames,
                           const ImageProfile&, const PurifyOptions&);
Result<PurifiedSet> purify(const Image&, const ImageProfile&, const PurifyOptions&);
Result<PurifyOptions> load_options(const common::Json& config);  // 配置键→options
// 类画像：补 P/V/S 默认策略；explicit_config 是 --config 叠加层（显式键优先，见 §5.1）
PurifyOptions resolve_for_class(PurifyOptions options, recognition::InputClass cls,
                                const common::Json& explicit_config = {});
common::Json to_json(const PurifiedSet&);                        // dump/report 与 CLI 共用
void dump(const PurifiedSet&, const DumpOptions&);               // review/dump
Result<std::vector<PurifiedPage>> compose_pages(const PurifiedSet&, std::span<const int> page_indices, bool with_mask);
```

- 单帧重载等价于 `frames={image}`。
- 输入顺序即候选帧序；V/S 内部可重排，但 `source_id` 保留原顺序。
- 不修改输入 image；返回新对象。
- 几何/图像质量参数来自 `configs/purify.toml`；运行期限制与模式开关走 `PurifyOptions`/CLI。
  P/V/S 类画像（去噪/去斜门/预算/V 拼接开关）由 `resolve_for_class` 补齐：默认 < 类画像 <
  显式配置/CLI flag；CLI 只传 class 与显式 flag（§5.1）。

## 3. 三类流程

### 3.1 P：纯净图片

```
orient → 页内几何测量 → 尺度归一化(20–30deg) → denoise → deskew(可选) → 页收口(max_side 上限 + 内容框裁白边) → page
```

- 每页独立；多页输入输出多页，不拼接。
- 尺度：页内实测 staff 5 线组线距后归一到 **20–30deg**；区间内保持原尺度，区间外缩放到最近边界；T4 起 `page_max_side_px` 不再压识别页（只保 stitch/restack 虚拟页分组）。
  测不出线组/线距 <5px 直接返回 `kPurifyFailed`（`p_staff_spacing_unmeasurable`），见 §7.8.2。
  例外：启用去斜时，几何失败会先按 §4.4 的“几何救回”转正页面再重测；仍测不到才报错。
- 不产页面级 `mask`；不做 UI 检测。
- 内容框外扩 1%，并按该框直接裁掉四周白边（页面坐标即乐谱区域）。
- 倾斜仅在 `0.5° < |skew| ≤ 5°` 时旋转；>5° 记 `deskew_skipped`。

### 3.2 V：视频截图/长图

```
for each frame: orient → normalize → ui_mask
frames → order → dedupe → stitch → crop → page(s)
```

- UI 掩码：播放器控件/进度条/弹幕/水印/滚动条；覆盖率高则该帧降权并 warning。

- 帧序：用行/列投影相关或内容重叠，不依赖时间戳；分数相同按原顺序。
- 去重：相邻帧重叠 >0.98 丢弃后一帧。
- 拼接：只拼重叠足够（≥`min_overlap`）的帧；接缝放在空白行（投影谷底）。
- 系统带模式（`system_stitch=true`）：先按线距把每帧分成 staff/TAB 块，只保留同时含 staff 块和
  TAB 块的**完整行**——帧顶/帧底被切的残块（只有 TAB 或只有 staff）在拼接前裁掉，拼接与去重只
  面对完整行。相邻帧重叠用行级判据（行结构 + 行内容 NCC + 印刷号行 NCC；k=1..3 从大到小试，
  全部匹配才算 k 条重叠），丢弃重复带、保留更完整版本；行内容 NCC 的灰度取值先做
  `(2·kRowNoiseSmoothHalfSpanPx+1)²` 盒式均值（当前 half=2，即 5×5；命名常量登记为
  `legacy_fixed_kernel`，谱线行判据仍用原始样本；号行 NCC 与 0.90/0.93 阈值不变），避免相邻帧各自独立噪声把
  逐像素相关压低（σ15 同一行 0.966→0.52）而漏去重、多出重复系统；
  匹配用窄带（检测白边 2.5%/2%）；输出时再扩上 6%/下 5% 页高白边（同帧相邻 band 用边界夹住），带间缝 12px；
  无重叠的帧边界直接接上并记 `stitched_without_overlap`。
  页面收口（P0-3 历史）：旧实现曾按 seams 切页并在超限时整页缩放；**T4 已删除识别页切页/缩放**，
  `page_max_side_px` 仅用于 stitch/restack 虚拟页分组；页图只按 `compose_pages` 展示投影重建。
  `max_ui_cover` 过高在 `evaluation_mode=true` 时仍置 `report.degraded` 并记 `ui_cover_degraded`。
  系统带完整度优先（2026-11-17，2026-12 改）：重叠带的多个帧版本先按
  `min(五线行数,5)+min(TAB 弦数,4)` 过线数硬闸，再比**内容覆盖**——`edge_clipped`（帧边/左右
  边界被切）、`complete_measures`/`barline_count`（完整小节数、小节线数）、`first/last_bar_x`
  （左右端覆盖）；`top_ink+bottom_ink` 不参与取舍：相邻系统/UI 噪声会被误当“更完整”。全部内容
  证据同分时保留先出现（本帧）的版本，避免同一页内跨帧替换产生横梁/小节号错位的接缝。
  结果：第一帧 M12–M16 完整、第二帧白边墨更多时保留第一帧；V 类 M26–M30 等重叠带也保留本页帧。
  `stitch_assembly.json` 的 fragments 增加 `barline_count/complete_measures/edge_clipped` 便于复核。
  视频帧底部被裁、TAB 只露 2 弦时拼接保留残片的问题；V 类 hanabi 系统 4（印刷 45–51）由
  2 弦恢复为 4 弦。代价：更完整版本若来自 UI 遮挡帧，header 谱号可能缺失（记 warning，V 不进硬门）。
  系统带 `SystemBand` 同时记录 `staff_lines/tab_lines` 供评分与下游复用。
- 号行补回（prepend）：下一帧首带贴帧顶（`y0≤4`）而上一帧同一条带完整时，把上一帧该带上方
  被本帧裁掉的号行条补到本帧带顶，避免印刷号被帧顶切掉读成 0。补回前先做**线网格对齐**
  （`align_band_shift`：两帧各自检出的五线可能只是 5 根里的一部分、缺的还不是同一根，所以不能
  按数组下标对减——用线差做候选，再用交叠区灰度 NCC 消歧）；补回条取上一帧
  `[shift, shift+被裁行数)` 行区间，缝落在同一条系统上，不会把上一帧的谱线带进来形成重复线。
  线网格对不上时**不补号行**（宁可不补，也不补出重复线）；同一帧的带不向自己补
  （`ref->frame == frame_index`）。
- 重叠不足：默认输出多页 + `low_overlap`；`stitch_gaps=true` 时改为按输入顺序留白缝接上并记 `stitched_without_overlap`。
- V 类默认启用系统带拼接（`clean_video_ui+system_stitch+stitch_gaps`）；P/S 默认仍是整帧路径。
- 倾斜救回（V）：系统带检测依赖行投影（单行暗像素 ≥0.6×页宽）；整帧倾斜时首轮
  `stitch_systems` 无页。若 `enable_deskew=true`，首选 **raw-deskew-before-clean** 回退：
  对 clean 前 raw 帧按 §4.4 同一多阈值梯度 `215/205/190/170/150` 估倾斜候选，取首个
  `|skew| ≤ max_deskew_deg` 的候选；对需转的帧先剥 `strip_border_dark_artifacts`（触边且含
  ≥ 页长边 10% 实心暗游程的暗块 **及其封闭孔洞**——黑条里的浅色标题字形，见 §4.4/§7.12），
  再用 `rotate_to_level_in_place`（同中心、不扩边、白底）转正，按 `ink_bounds`（既有
  luma<210）裁掉白边，然后重跑与正常路径相同的 `prepare_frames`/clean，再重试系统带拼接。
  重试产出页即采用并记 `system_stitch_deskew_fallback`（message 含
  `deskewed raw frames before cleaning` 与逐帧角度）；成功时用重跑 clean 的 warnings 替换首轮
  clean warnings（warning 对应实际输出帧）。raw 回退无候选/救不回时再走旧的“已清理帧去斜”
  第二级回退（§4.4），仍无页/关闭去斜/全部超上限则保持原整帧回退（`system_stitch_fallback`）。
  正常可拼接输入首轮即有页，不进入救回，输出逐字节不变。
- **V 的帧顺序是输入契约**：`--input` 给多个文件时严格按给定顺序处理（给目录才按文件名自然序），
  `purify` 不做内容重排；`assessment` 的 `manifest.images` 数组顺序即该契约，测试单元用
  `frame_order: "top_to_bottom"` 显式声明。顺序错了应报错/记 warning，而不是猜。
- 一帧一页；拼接后一页。

行模式（`row_mode`，V 无序截图；行序不保证，skeleton 按印刷号排序）的 partial 行处置：

- 帧底/帧顶被切半的系统行先作为 partial 收集，按下述顺序结案，全部记 warning、不静默丢弃：
  - `row_partial_merged`：staff 半行 + TAB 半行按行布局先验（staff1→tab1、TAB 弦距）与
    竖线 x 对齐补成完整行；warning 带来源帧/band、覆盖的 staff 线 1–5 与 TAB 弦 1..N、
    接缝位置（上帧底）、shift、置信度；合并行参与去重/打包。
  - `row_partial_covered`：同一行在别的帧里已完整出现（用 staff/TAB 线块内容 NCC ≥0.90
    判定，同内容只保留完整行）；不重复输出、不计入 drop。
  - `row_partial_unmerged`：既补不齐、也没有同内容完整行；保留 warning 说明帧/band 与
    缺的块（这些行不会进入净化页，下游审计据此知道可能有缺内容）。
- 行 provenance 走 `SystemOrigin.merged_from`（来源帧 + 行区间）与 `merge_confidence`
  （下游 skeleton dump 的 systems.json 可见），精确覆盖的线 ID/接缝页坐标在 warning 文本里。
- 拼接完整性报告 `row_assembly_report`（内部审计用，不影响行输出）：fragment 总数 /
  complete / merged / covered / residual / unmerged 计数、每个输出行的来源帧+band、
  无印刷号行的帧/band、unmerged 的帧/band/缺半行与原因；候选矩阵与分配统计也在此汇总。

### 3.3 S：滚动条截图/长图

```
orient → normalize → detect_scroll_region → split_overlap
segments → dedupe → stitch → crop → page
```

- 检测固定 UI/滚动条区域，只保留滚动内容。
- 长图按重叠窗口切段（窗口高 ≤ `page_max_side_px`），相邻段 NCC 估计重叠。
- 拼接失败/重叠不足时输出多页并 warning。
- 滚动条遮挡区域进 mask，不参与下游检测。

## 4. 模块与算法

### 4.1 orient

- 按 EXIF Orientation 转正；只支持 0/90/180/270 与镜像纠正。
- 输出 RGB；不改变像素内容。
- 失败：`E_IMAGE_INVALID`。

### 4.2 normalize

- 统一 RGB；彩色纸/阴影只做轻度去噪（中值 3×3，可配置关闭）。
- 不做二值化、不做锐化、不改变谱线厚度。
- 不缩放（缩放在裁切/输出页阶段统一处理）。

### 4.3 content_crop

- 用检测灰度（彩色→白）做行/列投影；去掉黑边/纯白边/装订阴影。
- 阈值按页面尺寸自适应；边界外扩 `content_margin`。
- **直接裁页**：按内容框裁掉 image/mask 的白边，`seams` 与 `system_origins.band` 平移到裁剪后
  页坐标；重排页的 `systems[]` 一并平移。裁后页面坐标即内容区，不单独记录内容框。
- 找不到内容：`content_not_found` warning，页面保持整页。

### 4.4 deskew

- 估计：行 run 的中位斜率/Hough；角度分辨率 0.01°。
- 触发：`0.5° < |skew| ≤ 5°`；`|skew| > 5°` 不转，`deskew_skipped`。
- 旋转：双三次，白底扩展；输出尺寸取旋转后外接框。
- `rotate_to_level_in_place`（`deskew/rotate.{hpp,cpp}`）：同核双三次白底，但**不扩边**、保持
  原画布尺寸与同中心坐标（外露角填白）。专供 raw-deskew 回退：倾斜 V 帧本身是整帧绕中心旋转
  且不扩边裁出的，等中心反向旋转把内容恢复到原像素栅格（重采样相位不变）；扩边旋转带亚像素
  平移，二次重采样会把 3px 小节线打成 4px 宽/2px 核心列，被骨架 `staff` 带的细线过滤当符干
  删掉（末小节右端小节线丢失→末格并/丢）。
- 旋转后重新算内容框并裁白边；`keep_page_mask` 开启时 mask 按同一变换重采样（最近邻），否则丢弃。
- 几何救回（P，`p_flow.cpp`）：页内 5 线组测不到且 `enable_deskew=true` 时，按几何阈值梯
  `215/205/190/170/150`（由高到低）显式二值估倾斜候选；对 `|skew| ≤ max_deskew_deg` 的候选
  旋转整页并重测几何，成功即采用并跳过后续常规 deskew（不再估角/二次旋转）。
  `min_deskew_deg` 只约束正常可测页的常规去斜，不阻挡几何救回；`|skew| > max_deskew_deg`
  不转，仍保留 `p_staff_spacing_unmeasurable`。正常可测页仍按“先测量→…→deskew”原顺序，
  不进入救回分支、输出不变。救回只改“先转正再量尺度”，不改任一阈值数值。
- 系统带拼接救回（V，`video/stitch_plan.cpp`）：`system_stitch=true` 首轮无页且
  `enable_deskew=true` 时回退分两级（task-82）：
  1. **raw-deskew-before-clean（首选）**：`raw_frames` 按 `source_map` 逐帧用同一阈值梯
     `215/205/190/170/150` 估倾斜候选，取首个 `|skew| ≤ max_deskew_deg` 的候选；需转的帧
     先 `strip_border_dark_artifacts`（`video/frame_cleanup.cpp`：从帧边界洪水填充 luma<128
     的暗连通域，仅当该域含 ≥ 页长边 10%（`kSolidRunMinPageFraction`，
     `lround(0.10×max(width,height))`，2560×1600 页=256）的水平/竖直实心暗游程才抹白并同步
     mask，再沿 luma<220 的抗锯齿边外扩 2px；**并填封闭孔洞**：从图像边界对非 strip 像素做
     4 连通填充，到不了的即被 strip 围住的浅色标题字形，一并抹白——否则白字黑底剥掉黑底后
     留下字形残影被当成内容），再用 `rotate_to_level_in_place` 同中心不扩边转正、按
     `ink_bounds` 裁白边，然后重跑 `prepare_frames` 正常 clean 并重试 `stitch_systems`。
     不要在 raw 上直接用扩边 `rotate_to_level`：一是扩边相位漂移打散小节线（见 §4.4 第 2 条），
     二是 clean 的 `ink_bounds` margin 会在页顶留白行，V 号带 `number_tokens_light` 的 p90
     纸底估计被白行抬高到白、纸面反被当墨，printed 号读不出（hanabi m2 page2/3）。
  2. **已清理帧去斜（旧回退，兜底）**：raw 级无候选/救不回时，逐帧估角→
     `strip_border_dark_artifacts`→`rotate_to_level`/`rotate_mask_to_level` 转正帧与 mask
     →重试。仅在首轮无页时触发；成功才替换结果并记 `system_stitch_deskew_fallback`
     （raw 级 message 含 `before cleaning`；旧级带剥离像素数）。
  `min_deskew_deg` 不挡救回，`max_deskew_deg` 仍生效；无候选/关闭去斜/全部超上限/重试仍无页
  时不改变原整帧回退与告警。正常可拼接输入不进入该分支，输出不变；救回会改变页尺寸/坐标
  （几何扰动条件），不做像素坐标级 truth 对拍。历史限制（task-82 已修）：救回发生在
  `clean_frame_ui` 之后时，m2 方向倾斜时整行 `edge_ui_bounds` 顶切会切掉抬起侧（左）printed
  小节号顶部（page2/3 首行），使 header 吃掉首小节。

### 4.5 ui_mask

- 判据：长暗行/列、固定颜色块、滚动条、播放器区域；按帧独立。
- 输出 `Mask`：UI/遮挡=255，乐谱=0。
- 不修改像素；只提供“无证据”区域。
- 覆盖率 > `max_ui_cover`：warning `mask_high_coverage`，仍输出。
- 对 P 类不启用。
- 每帧的 UI mask 参与涂白与拼页对齐；**拼页完成后**的页面级 mask 默认丢弃，
  只有 `keep_page_mask`（CLI 的 `--dump`/`--review`）才随页保留作证据。

### 4.6 order / dedupe / stitch

- 帧序：相邻帧重叠带 NCC（归一化互相关）；按重叠图求最大路径；分数相同按原顺序。
- 去重：重叠 >0.98 保留先出现帧。
- 拼接：重叠带 5%–40%；接缝选择重叠带内投影谷底（全白行）；左右/上下边界对齐。
- 接缝不得切过墨迹行；找不到空白行时用最低投影行，并 warning `seam_no_gap`。
- 拼接后重新算内容框并裁白边；mask 取并集后随页裁切。

## 5. 参数（`configs/purify.toml`）

只保留图像质量/尺度/拼接策略；运行期限制与模式开关由 CLI/PurifyOptions 控制。
`detect_systems` 默认 `true`（D1，2026-12-15）；`--detect-systems` 仅为兼容 no-op，无
`--no-detect-systems`，回滚=revert 默认切换提交（见系统行契约 spec §9.1）。

### `[purify.deskew]`

| 键 | 默认 | 说明 |
|---|---|---|
| `enable_deskew` | true | 是否去斜 |
| `min_deskew_deg` | 0.5 | 小于不转 |
| `max_deskew_deg` | 5.0 | 大于不转，记 warning |

### `[purify.clean]`

| 键 | 默认 | 说明 |
|---|---|---|
| `enable_denoise` | true | 3x3 中值去噪 |
| `min_overlap` | 0.05 | V/S 最小拼接重叠 |
| `max_ui_cover` | 0.40 | 单帧 UI 覆盖率上限 |
| `content_margin` | 0.01 | 内容框外扩 |

### `[purify.scale]`

| 键 | 默认 | 说明 |
|---|---|---|
| `min_staff_spacing_px` | 20.0 | V/S：deg<min 放大到 min |
| `max_staff_spacing_px` | 30.0 | V/S：deg>max 缩小到 max |

### `[purify.stitch]`

| 键 | 默认 | 说明 |
|---|---|---|
| `stitch_domain` | `"ordered_sequence"` | `scan` / `ordered_sequence` / `video_row` |
| `system_margin_deg` | 1.2 | core 上下冗余白边（× deg） |
| `mark_margin_deg` | 2.5 | core 上方为号行留的高度（× deg） |
| `restack_gap_deg` | 2.0 | 重排时相邻 band 间空白（× deg） |

运行期限（`input_max_side_px`/`page_max_side_px`/`max_pages`）、缩放倍数上限、
`detect_systems`/`restack` 与 V 行模式/ROI 开关不再进 TOML；`detect_systems` 由
`PurifyOptions`/CLI 默认开启（无 TOML 键），`restack` 由 CLI `--restack` 或
`PurifyOptions` 显式开启。`configs/purify.toml` 不接受这些键。

配置校验（`src/purify/config.cpp` 是键清单/类型唯一来源）：缺键回退默认值；未知键/未知子段、
坏类型、非 table 段、`stitch_domain` 非 `scan`/`ordered_sequence`/`video_row` 均返回
`E_CONFIG_ERROR`（不静默回退；`--config` 深合并后由层 loader 校验）。子段优先，旧扁平
`[purify]` 同名键仍作兼容 fallback 并被接受。

### 5.1 类画像与覆盖优先级

类策略只在 purify 内（`resolve_for_class`）维护；CLI 不再硬编码类覆盖常量。

- P：关闭去噪、去斜门取 `max(cfg, 2.0)`（均仅在未显式配置时）、输入/输出预算 8192。
- V：默认 `stitch_gaps=clean_video_ui=system_stitch=true`；输入/输出预算 5120。
- S：输入/输出预算 5120，不启用 V 的拼接开关。
- 优先级：显式用户配置 > 类画像 > 默认。`--config` 显式给出的 `enable_denoise` /
  `min_deskew_deg`（即使值等于仓库默认 0.5/true）优先于 P 类画像；`--input-max-side-px` /
  `--page-max-side-px` 显式 flag 优先于类画像预算；其余配置键与类画像无关。
- `--stitch-domain` 是可选显式覆盖：未传时取 config `[purify.stitch] stitch_domain`
  （`configs/purify.toml` 默认 `ordered_sequence`），显式传入才覆盖。
- 原 `--stitch-gaps` flag 已删除：V 类画像默认已开三个拼接开关，P/S 流程不消费这些开关，旧 flag
  对非 V 无效果（保留只会是 no-op）。`--detect-systems` 仍为兼容 no-op。
- 默认配置下 P/V/S 输出与迁移前等价；行为变化仅限：`--config` 的 P 类显式键现在生效
  （审计 cfgA/cfgB 的 `enable_denoise`/`min_deskew_deg` 差异可观察）、未传 `--stitch-domain`
  时 config 的 `stitch_domain` 现在生效（默认值不变）。

## 6. 错误、警告与降级

| 类型 | 行为 |
|---|---|
| `E_IMAGE_INVALID` | 空图/通道异常；跳过该帧，全空则报错 |
| `E_PURIFY_FAILED` | 无法得到任何页；保留原图并报错；T13 未绑定 pattern 歧义（`row plan ambiguous at page P system S: unbound patterns [...] ...`）也返回此码 |
| `mask_high_coverage` | warning；继续 |
| `deskew_skipped` | warning；继续用原图 |
| `low_overlap` | warning；输出多页 |
| `seam_no_gap` | warning；接缝取最低投影行 |
| `frame_order_ambiguous` | warning；按原顺序 |
| `stitched_without_overlap` | warning；`stitch_gaps=true` 时按输入顺序直接接上（V review 用） |
| `system_stitch_failed` | warning；系统带检测失败，回退整帧拼接 |
| `system_stitch_deskew_fallback` | warning；倾斜 V 帧系统带拼接首轮失败，回退去斜重试成功：raw 级 message 为 `deskewed raw frames before cleaning (frame i=angle deg...)`；旧已清理帧级为 `deskewed (frame i=angle deg(stripped Npx)...)` |
| `row_mode_packed` | 汇总 warning；行模式输出页/行统计（含每页 adaptive cut） |
| `row_partial_dropped` | warning；帧顶/底切半的行先丢弃，记录来源帧/位置（跨帧上下合并是后续任务） |
| `row_duplicate_dropped` | warning；同一系统行在多帧重复出现，去重丢弃 |
| `row_mode_fallback` | warning；行模式失败退回顺序 stitch |
| `row_mode_skipped_ordered_input` | warning；相邻帧顺序可靠，row mode 自动回旧顺序 stitch |
| `row_overlay_whitened` | warning；row mode 在行外留白带抹掉横跨页面的视频半透明浮层条 |
| `row_plan_binding_missing` | warning；`@page.system` 绑定指向的页/系统不存在（页越界在 apply，系统号越界在 layout）；不猜绑定 |
| `no_tab_row_grouping_ambiguous` | warning；无 TAB 纯 staff 声明行数不能整除检测到的 staff 块数，按间距分组 |
| `declared_rows_not_found` | warning；band 未匹配任何声明行 pattern，整条 band 丢弃（不回退推断） |
| `declared_row_mismatch` | warning；kept 声明行缺失，每页一次；仍按可用线块保留 band |
| `dropped_row_missing` | warning；`~`（kDrop）声明行缺失；不影响其它行/不计 kept mismatch |
| `undeclared_row_dropped` | warning；未声明的线块被丢弃，不进 core/band |
| `rows_inferred` | warning；`profile.rows`/`row_plan` 均空，按检测块类型推断行结构（N staff / TAB） |
| `system_band_too_short` / `system_band_clipped` | warning；带无可用线距丢弃 / 带贴页边保留并置 `clipped_*` |

T12/T14 多 staff 行/RowPlan/行归属的完整契约与 `RowCrop`、`shared_barlines` 见
[`purify_system_contract_spec.md`](purify_system_contract_spec.md) §11；`row_plan_binding_missing`
等新 warning 不改变退出码。

任何 warning 不改退出码；review 失败不影响主流程。

## 7. Review / dump

- `--dump`：原始净化图/JSON，路径 `out/<song>/dump/purify/`（不写 mask.png）。
  `detect_systems` 默认开启，同目录多一份 `systems.json`（显式 `false` 时不写；schema 见
  系统行契约 spec §8）；`restack=true` 时另写 `page_XXX.original.png`（重排前原页，仅
  dump/review 落盘）。
- `--review`：带标注图，路径 `assessment/review/<timestamp>/<class|single>/<song>/`（平铺，无 stage 子目录），
  文件：`page_001.purified.png`、`stitch.png`（仅拼接页）、`annotations.json`。
  **不输出 mask.png**；UI 掩码作为 `annotations.json` 的 mask 区域在 purified.png 上品红叠加。
- 颜色/线型按 manual_review_spec；不复制输入/truth 到 review。

## 7.1 流式入口（P：append / finish）与窗口 dump

`purify_append(sink, frame, profile, options)` 逐页累加：`sink.pages` 追加一页、
`report.input_frames/output_pages/warnings` 同步更新。P 类逐页独立（无跨页状态），
所以（非 restack 时）同一组帧按顺序 append 与 `purify(span)` 等价：页面图/内容框/掩码/
`source_id` 全同，唯一差别是 `report.duration_ms` 变成“各页耗时之和”，不是整批墙钟。
V/S 需要跨帧拼接状态，非 P 的 profile 传入返回 `kPurifyFailed`，必须走批量入口。

restack（`options.restack=true`）要等全曲页边界都确定后才能重排：append 期**只净化/追加**
（`pages[].systems` 为空，不做逐页 `apply_system_layout_to_page` 与尺寸快照），随后必须调用
`purify_finish(sink, profile, options)` 一次性执行 `detail::apply_system_layout`（系统识别/
重排/编号/行归属，与批量 `finalize_batch` 同一入口），并把 finish 耗时并入
`report.duration_ms`、回填 `output_pages` 与每页 `image_width/height` 快照。非 restack 的
append 逐页布局，不调用 finish（finish 对非 P 或 `restack=false` 返回 `kPurifyFailed`）。
append（+ finish）与批量 `purify(span)` 的页面/systems/warnings 逐字段一致（`duration_ms` 除外）。

CLI 路径：显式 `--class P` 与 `auto`（首屏 profile 判为 P 后切换，含首屏）在 `--until` 非
recognition 时都走 `purify_append` 流式（restack 再走 `purify_finish`）；V/S 与 `auto→V/S` 保持
批量，经 `purify_owned`（占用式：产出页后输入帧在 finalize 前释放；V 的 raw-deskew 回退只在
需要时按 `image_paths` 惰性重解码）。`--until recognition` 不保留解码页图、不净化。

### 7.1.1 窗口 dump：`purify::dump_window` 与 `append_annotations`

`dump_window(pages, report, options, append_annotations)` 按页窗口写出审核证据：逐页
`ReviewPage`（mask/system/seam 标注、帧标签、footer 用 `report.cls/input_frames/dropped_frames`）
与 `dump` 同口径（共用构建函数，文件名按全局 `page.index`）。`options.images` 写
`page_XXX.purified.png` 与 `page_XXX.stitch.png`（仅带 `seams` 的页）；`options.json` 写
`annotations.json`（`write_review` 传 `append_annotations`）。`report.json`/`systems.json`/
`stitch_assembly.json` **不在窗口写**：仍由收尾的整批 metadata
`dump(set, {dir,false,true})` 覆盖重建 `annotations.json` 并写 `systems.json`/
`stitch_assembly.json`（CLI 再写 `report.json`）。

- `images=true` 需要页像素（缺页图返回 `E_IMAGE_INVALID`，不静默丢页）；`images=false` 允许
  metadata-only（页图已释放，用 `image_width/height` 快照；二者都没有的页跳过，同 `dump`）。
- `common::ReviewWriteOptions` 增第三字段 `append_annotations{false}`（既有两字段聚合初始化
  仍可编译）。`append_annotations=true` 且 `stage_dir/annotations.json` 已存在时：保留既有
  header（`schema_version/layer/stage_dir`）只追加本窗口 `items`，两窗合并后与整批一次写出
  逐字节一致；既有 JSON 损坏或不是带 `items` 数组的对象 → `kToolError`（不覆盖既有文件）；
  缺文件时按普通覆盖写。
- CLI 只在 `--dump-level full` 的 `run.dump` 路径逐窗调 `dump_window`：首窗
  `append_annotations=false`（覆盖），后续窗 `true`；页 PNG/stitch PNG 由窗口写，
  `annotations.json` 窗口追加、收尾 metadata dump 覆盖为整曲最终内容。`--dump-level json/crops`
  不写窗口页 PNG，收尾同样重建 `annotations.json`。

## 7.2 行模式 assembly dump（M1，只读诊断）

`--dump` + V `row_mode` 时，`<dump>/purify/` 额外写 `stitch_assembly.json`
（`PurifyReport.stitch_assembly_json`，schema_version=1；不参与 report.json/to_json、
不改变任何拼接输出/阈值）：

```json
{
  "schema_version": 1,
  "layer": "purify_stitch_assembly",
  "domain": "video_row",
  "declared": {"staff_lines": 5, "tab_strings": 4, "source": "layout_prior"},
  "fragments": [{"frame":0,"band":0,"y0":0,"y1":0,"kind":"complete",
                 "complete":true,"staff_lines":5,"tab_lines":4,
                 "declared_staff_lines":5,"declared_tab_strings":4,
                 "staff_id_mask":31,"tab_id_mask":15,
                 "barline_x":[85,442],"quality":0.94,"ink_rate":0.02,
                 "ui_ratio":0.0,"number_ink":123,
                 "content_hash":"8fdae6ae","observation_id":"f0b0-8fdae6ae"}],
  "authoritative_rows": [{"row_index":0,
                          "representative":{"frame":0,"band":0,
                                            "observation_id":"f0b0-8fdae6ae"},
                          "sources":[{"frame":0,"band":0,"observation_id":"..."}]}],
  "decisions": [{"decision":"merged","fragment_a":{...},"fragment_b":{...},
                 "seam":{"kind":"upper_frame_bottom","upper_row0":1277,
                         "lower_end":251,"shift":1421},
                 "score":{"total":0.63,"barline":0.12,"frame_order":1.0,
                          "quality":0.69,"layout":1.0,"ui_penalty":0.0},
                 "confidence":0.18},
                {"decision":"covered","fragment":{...},"partner":{...},
                 "evidence":{"line_block_ncc":0.99,"number_ncc":0.98,
                             "barline_x_match":1.0}},
                {"decision":"duplicate","fragment":{...},"partner":{...},
                 "evidence":{"content_ncc":0.98}},
                {"decision":"unmerged","fragment":{...},"reason":"..."}],
  "output_rows": [{"index":0,"kind":"complete","row_key":"f0b0",
                   "sources":[{"frame":0,"band":0,"part":"complete",
                               "observation_id":"f0b0-8fdae6ae"}],
                   "merged":false,"confidence":1.0,"no_number_row":false}],
  "metrics": {"frames":17,"fragments":60,"complete_observations":51,
              "authoritative_rows":43,"partials":9,"covered":5,"merged":2,
              "unmerged":0,"candidate_edges":3,"hungarian_matched":2,
              "synthesis_duplicates":0,"duplicates_dropped":8,
              "unique_rows":45,"output_pages":6,"rows_without_number":0}
}
```

- `observation_id = f<frame>b<band>-<content_hash>`：`content_hash` 是 band 灰度样本的
  FNV-1a，作为跨跑稳定的 observation 身份；truth/eval 以 `(frame, band)` observation
  集合匹配（content hash 只用于稳定性/复核）。
- 与 `row_assembly_report` warning 同源信息，JSON 是机器可读真源；缺失/坏文件时
  eval_harness 退回解析 report warnings（兼容旧 dump）。
- 只读诊断：写失败不影响主流程；`report.json`/PNG/skeleton 输出与无 assembly 时逐字节一致。
M2 起（归一化行身份，见 `docs/archive/plan/20261129stitch_v2_plan.md`）：
- 覆盖证明的前提：partial 不能与按内容顺序**紧邻下一帧**的互补半行通过结构校验（线数/弦距/
  行高/竖线）；若存在，说明它是被切半的真实行，结构互补优先于覆盖（跨页面重复乐句的线块/
  号行相似会造成假覆盖）。
- 去重/覆盖的 NCC 阈值对单帧行与合并行统一（不再有 merged 特例放宽）；结构校验只看线数/线距，
  合并行高度差不参与。
- 号行存在性用“号行条墨迹率”（面积比，非绝对墨点）判定；带顶被切判定用 deg（0.35×线距）。
- assembly decisions 的 evidence 增加 `structural_complement_requires_merge`（covered）等字段，
  `schema_version` 仍为 1（只增字段，向后兼容）。


## 7.3 行模式 M3：overlap graph 与归一化常量

- 候选生成不再用固定帧号窗口/相邻帧台阶分：由内容顺序链 + band 重叠边构建有向帧重叠图，
  候选只要求方向一致且图路径长度 ≤2；帧序得分 = 1/图距离（连续，无 1.0/0.7 台阶）。
- 输入顺序判定 `check_input_order` 用归一匹配比例（≥0.75），不设绝对“允许缺口”数。
- 旧路径/行模式入口不再双跑比较行数：先跑旧路径，若其输出仍含重复行（行身份：结构 +
  内容 NCC + 号行 NCC）才改走行模式；无重复直接返回旧输出（旧路径 PNG/skeleton 不变）。
- 行结构弦数从 fragment 统计（完整行众数优先，其次所有带观测众数）；未知则不猜、不做跨帧
  合并；不再默认 4 弦。
- 行序按内容顺序（内容链位置 + band），不依赖输入文件名顺序；去重/覆盖仍按内容键+结构证据。
- 跨帧补缝/弦距校验按 deg 归一（`kPartialMaxGapDeg=8`、`kPartialSpacingToleranceDeg=0.15`）；
  页级 `page_adaptive_cut` 诊断删除；行外浮层抹白（绝对灰度）删除，交 UI/overlay 层。
- assembly schema 仍为 v1（字段只增不减）。

## 7.4 行模式 M4：显式 stitch_domain + 内容键行序

- 输入域显式声明（`PurifyOptions.stitch_domain` / config `stitch_domain` / CLI `--stitch-domain`）：
  `scan`、`ordered_sequence`、`video_row`；不再按文件名/帧数/顺序检测猜路径。CLI 未传
  `--stitch-domain` 时取 config 值（默认 `ordered_sequence`），显式传入才覆盖 config。
  `video_row` 直接走行模式；`scan`/`ordered_sequence` 直接走旧顺序拼接（旧路径 PNG/skeleton 不变）。
- recognition 声明进 stitch：profile.string_count → `declared_tab_strings`，profile.rows 的 staff
  行数 → `declared_staff_lines`；未声明时回退 fragment 统计，未知=0 不猜（不再默认 4 弦）。
- 行序改为内容键全局排序：行样本内容 hash + 采样尺寸 + 线数结构，稳定且与输入帧序无关；
  去重/覆盖仍按内容键 + 结构证据。assembly `declared.source` 标记 `recognition_declared` 或
  `fragment_statistics`，schema 仍为 v1。

## 7.5 有序 V 前置 ROI/UI 清理（默认关，显式开关）

- 开关：`PurifyOptions.music_roi_trim`（默认 false；现有 V
  单元保持逐字节基线，新“强制有序图片”语料开启）。
- 顺序：在 page grouping/stitch **之前**对每帧做前置清理；ordered_sequence 页序 = 输入页序，
  不做内容键重排。
- music ROI：用水平线组检测（staff 5 线组 / TAB 4-6 线组，线距一致）取第一/最后音乐行 band，
  ROI = first_top − margin .. last_bottom + margin；margin = max(2×线厚, 2×线距)（顶部）/
  max(2×线厚, 1.5×线距)（底部），全部按线距比例、无固定 px。ROI 外有明显非音乐墨迹
  （标题/页眉/播放器/网页 UI）才裁；检测不到线组、ROI < 页高 1/4、ROI 外无墨迹时回退
  内容框（不做 ROI 裁切；页收口阶段仍按内容框裁白边）。
- 检测灰度：沿用旧 Python detection_gray 思路，通道极差 > 40 的彩色像素在 ROI/线组检测时
  当白底，避免高亮/播放头/彩色按钮干扰。
- ROI 内 UI：沿用旧 ui_profile 思路——整行暗均值条（mean<70 且暗像素>50%）与彩色 overlay
  只抹白/置 mask（`ui_profile_masked` warning），不裁穿音乐行；浅色文字条（如水印/提示条）
  目前只有部分能被现有 UI mask 覆盖，属已知残留。
- 回滚：music_roi_trim=false 即恢复原内容框行为（ROI 不裁；页收口仍按内容框裁白边）。

## 7.6 有序 V 页边界：preserve_input_pages（默认开；T4 后 page 仅虚拟分组）

- ordered_sequence 下输出页边界 = 输入页边界：source frame 变化时 flush_page，每页只含该输入图
  的系统带；T4 起不再对识别页按 page_max_side_px 切页或缩放（旧实现见归档报告）；page 字段保留为虚拟页元数据。
- T4 起 `page_max_side_px` 是 stitch/restack 的虚拟页分组预算；识别系统条不再缩放/切页。
  虚拟页尺寸记录在 `image_width/image_height`，页序 = 输入页序。
- 页宽用该输入页自己的宽度（不再取所有帧全局 min）；不同宽输入各自成页、不静默裁窄。
- 开关：`PurifyOptions.preserve_input_pages`（默认 true；运行期字段，不是 TOML 键）。
  旧视频滚动语料可设 false 恢复“按 page_max_side_px 跨帧打包”的旧行为。
- 去重/覆盖逻辑保留；flush 后不把下一帧的行补回上一页。
- 页归属（2026-12 修订）：band 序列里每条行带带 `page_group` = 该行**首次出现**的输入帧。
  相邻帧去重可能用后帧更完整的副本替换内容版本，但页归属不跟着换；plan/render 一律按 page_group
  切页，保证“页序=输入帧序”和“谱面行顺序”同时成立（按内容帧切页会把行挪到后面的页里）。
- 冗余帧：内容被相邻帧完全覆盖、去重后不贡献任何行的输入帧不产页；这类帧数写入
  `report.dropped_frames`（与整帧拼接路径的“重复帧丢弃”同义），assessment 页门按
  “页数 + dropped_frames >= 输入帧数 / 页帧集合 + dropped_frames == 输入帧数”校验。
- 已知语义（TODO task-67 统一归一）：band 上下留白仍按源页高 6%/5%（最小 24/18px）而不是
  staff spacing/线厚；`band.first_line - 6` 仍是固定 px。单图一页后留白随输入页高变化，
  测试 `band 留白语义` 记录当前行为。

## 7.7 cut plan 纯函数模块（band → 页计划，已接线 task-75）

- 模块：`src/purify/stitch/cut_plan.hpp/.cpp`（纯函数，不碰像素）。**task-75 已接线**：
  `stitch_systems_ordered` 先构造最终 BandSpan 序列（dedupe/merge/covered 后）→ `plan_pages()`
  → 按 CutPage 逐页 render；旧的“边拼边按 max_stitch_height 累积 flush”仅在
  `cut_plan_fallback`（非法 plan：单 band 超高/坏 span）与 legacy 模式保留。
  每页宽度用该页输入帧宽；`StitchedPage` 输出 `cut_page_index/cut_first_band/cut_last_band/
  cut_max_page_height/cut_preserve_input_pages` 元数据。
- 数据模型：
  - `BandSpan{source_frame, y0, y1, height, is_merged, content_key}`：render 侧已含上下留白
    的 band 行跨度；is_merged/content_key 只作溯源/去重，不参与切页。
  - `CutPolicy{ordered_pages, preserve_input_pages, max_page_height, legacy_pack_by_height,
    band_gap_px}`：max_page_height 是结果尺寸上限（px），不是跨帧累积预算。
  - `CutPage{first_band, last_band, source_frames, height}`：bands 下标闭区间；source_frames
    按出现顺序去重（preserve 模式恒为 1）。
- `plan_pages(bands, policy)` 语义：ordered+preserve → source_frame 变化切页、同帧累计超过
  max_page_height 在 band 边界切页；legacy_pack_by_height → 旧按高度跨帧打包（回滚）。
- 不变量：band 连续覆盖（不丢/不重复/不跨页 carry）、页序=输入序、preserve 下每页来源 frame
  唯一、每页 height=Σband.height+gap×(band−1) ≤max_page_height。
- invalid（返回空 vector，调用方回退/降采样）：max_page_height≤0、gap<0、空/非正高 band、
  单 band height>max_page_height（不能在 band 边界切分）。
- 不同宽输入：宽度策略在模块外部处理（render 侧每页用自己的输入图宽度），cut plan 只负责
  纵向切分。

## 7.8 输入尺度归一化（task-82/86）

### 7.8.1 V/S：谱线间距上下界（task-82）

- 目标：低分辨率 V 截图（yuai/stay 2700×1220 JPEG、stem 1–2px）先归一到可检测尺度；**上下界固定
  `min_staff_spacing_px=20`、`max_staff_spacing_px=30`**（deg<20 放大到 20，deg>30 缩小到 30，
  20..30 内不动；放大/缩小倍数上限 `max_input_upscale/max_input_downscale=2.0`）。
- 顺序：decode → `input_max_side_px` 降采样 → estimate deg → 缩放 → 检测；**upscaled 图不再被
  input_max_side 二次压回**（API 入口先按 input_max_side 预降采样，并 clamp 放大后长边 ≤
  input_max_side）。V 默认 `input_max_side_px=page_max_side_px=5120`（P=8192），输出页仍受
  page_max_side。
- 估计器（deterministic，无 OpenCV 依赖）：灰度 Otsu → `th=clamp(otsu+70,150,215)`；每行最长
  横向暗 run ≥0.20×页宽 → 行峰→线中心；gaps 8–60px 直方图取最高频 gap（并列取最小，避免 34/53
  双倍）；样本<3 或 deg∉[8,30] → `estimated_deg=0`，**不缩放**。
- 记录：`report.input_scale_events[] = {frame, estimated_deg, target_deg, scale, code}`；
  code ∈ `input_upscaled|input_downscaled|input_scale_ok|input_scale_unknown`；batch/stream 两条
  路径都填（不用 warning，保证 report.warnings 顺序一致）。report.json / systems.json 同名数组
  序列化。
- probe（验收值）：yuai 13、stay 15、hanabi 17 均误差≤2px；kletka 估计 24（不缩放）、
  gallery 估计失败=0（不缩放）。
- 已知 A/B 事实（2026-11-29，task-82 时期；P 尚未接入页内归一化）：yuai 1.538× 后 skeleton
  14/74（基线 16/83）、staff flags 13（基线 79）→ **退化**，未加 fallback 门（按 Lead 要求先
  报事实）；stay 1.333× → skeleton 34/134（基线 30/120），是否改善/过检待评估；hanabi
  1.176× → 13/69 不变；P/kletka、gallery 当时不缩放、计数不变；da_shi 界内 1.0 不变。
  P 现在的 20–30deg 区间归一化见 7.8.2。

### 7.8.2 P：页内实测 → 20–30deg 区间（task-86）

- 背景：P 是扫描页，页级行投影估计不足以表达页内尺度；P 改为**不依赖 recognition 的粗估**，
  直接在页内量 staff 5 线组（旧 `min_tab_band_px` 已从 recognition 删除）。
- 测量（`p_flow.cpp`，deterministic）：灰度行投影多阈值 `150/170/190/205/215`；每行最长横向暗
  run ≥0.25×页宽 → 线中心；gaps 6–90px → 连续等距段成线组；5 线组线距取中位得 `source_deg`；
  4–6 线组只记 `tab_band_ratio` 诊断。主尺寸测不出时把整页减半再试一次（结果 ×2）。
- 归一化：允许区间 **20–30deg**；`source_deg<20` 放大到 20，`source_deg>30` 缩小到 30，
  区间内保持原尺度。T4 起 `page_max_side_px` 不再压识别页（只保 stitch/restack 虚拟页分组）。
- 失败语义：测不到 5 线组或 `source_deg<5px` → `kPurifyFailed`
  （`p_staff_spacing_unmeasurable`）。**不回退旧 `target_tab_band_px`、不输出未归一化巨页**。
  其中 `enable_deskew=true` 时会先按 §4.4 做一次几何救回（多阈值估角→转正→重测），
  救回成功才继续归一化；救回失败（含无可靠倾斜候选、`|skew| > max_deskew_deg`、转正后仍测不到）
  仍返回同一错误。
- 顺序：API 入口 `input_max_side` 预降采样 → orient → 页内测量 → 区间归一化 →
  denoise/deskew/页收口（物理上限 + 内容框裁白边）；batch 与 stream（`purify_append`）同口径，
  事件都来自 p_flow（每页一条）。
  几何测量失败且启用去斜时，在“页内测量”与“区间归一化”之间插入救回（估角→转正→重测）；
  正常可测页不进入该分支。救回后的页面不再执行末尾的常规 deskew。
- P 不读 `min_staff_spacing_px/max_staff_spacing_px`（那是 V/S 的输入上下界）；缩放时写
  `p_scale_normalized` warning（source/target/scale），精确数值从 `report.input_scale_events` 读。
- 已删除：`target_tab_band_px` 配置/API（旧 P 缩放路径），以及 recognition `min_tab_band_px`
  估计器本身（P 不再依赖页级行投影；该 profile 字段与事件/序列化已移除）。旧配置里残留的
  `target_tab_band_px` 键被忽略（不再读取），不会静默改变 P 尺度。

### 7.9 光度鲁棒性（H1，2026-12-16）

- 线距估计（`system/detect/band_spacing.cpp::estimate_line_spacing`）：gap 直方图以**相对容差并组**
  选 base（主路径，不再先按精确计数选组）：组内 gap 与**组首**差 ≤`ceil(kSpacingGapToleranceRatio×
  组首 gap)`（`kSpacingGapToleranceRatio=0.05`：gap 10–20 容差 1px、21–40 容差 2px，实测
  16006/16051 对相邻 gap 落在容差内，staff→TAB 中位比 1.46–1.57 远大于 5%；以组首为界避免
  逐级链式桥接），取总计数 ≥`min_spacing_gap_count` 的最小 gap 组、以组内最小 gap 作 base，
  再沿用 `[base, 1.35×base]` 的中位定 s；组计数都不够才回退全 gap 中位。行心抖动会把
  23/24/25 的 staff 线距计数拆散，旧回退混入 TAB 弦距/系统间距（kletka contrast/screenshot
  估成 ~29.5），TAB 块被判成 staff 而多切系统。原“精确计数 ≥3 优先”在**主 pass 只剩一条
  full-width 5 线 staff** 时失效：页尾短系统谱线 <60% 页宽不参与主 pass，该 staff 的 4 个 gap
  拆成 2+2（20/19/19/20），紧接着的 4 线 TAB 可能是 29/29/29（恰好 3 次）→ 旧实现取 TAB 的
  29 作 base，真 staff 块（19.5/29≈0.67）判 `kOther` 丢掉、TAB 块反被认成 staff 并走 TAB-only
  回退（kletka ±2°×0.70 page 3 system 16 → skeleton `tab_only_unsupported` 跳过 → 少 4 小节/
  32 音）。并组主路径把 19/20 合为 4 次取 base=19，恢复 5 线 staff + 4 线 TAB。干净页的
  base/结果不变（精确计数可命中的常规页，并组首值与原 base 相同）。
- staff 块 6 线清理（`build_typed_blocks`）：`raw_typed_blocks` 后，`kind==staff` 且行数 >5 时，
  若某端点间距 >1.6×块内中位线距，则从该端去掉这条线（循环至 5 线）；正常 5 线/缺线块不动。
  `block_gap=2.2s` 会把 staff 上方 ~2.1s 的梁边/UI 边并成 6 线 staff，下游按 6 线算 deg/音高
  （hanabi contrast 的 y=7 杂线令 6 小节线位整体错位）。
- staff 块内部离群 gap（`trim_staff_block_outliers`）：端点规则未生效时，>5 行 staff 块按**最大
  相邻间距**拆成两段；若恰有一侧是**近等距的 5 线**（该侧所有 gap ≤1.6×该侧中位线距，复用同一
  离群比、不新增阈值）而另一侧不是 5 线，则保留该 5 线、丢掉另一侧零散线。σ15@1.40 page1 sys4
  的 7 线块 `[5,15,61,85,108,133,156]`（gap 10,46,24,23,25,23；最大 gap 46>1.6×23.5，但首/尾
  gap 10/23 不超标，旧端点规则漏掉）→ 解为 `[61,85,108,133,156]`；measure rest 要求恰 5 条
  staff line 的格不再因 7 行而 `missing_staff_lines` abstain（cells 18–24，rest_coverage/
  rest_abstain_rate）。真 6/7 线多谱表（线距近均匀，最大 gap ≤1.6×中位）与两侧同为/同不为 5 行
  的块不裁。
- tint 去色门噪声自适应（`video/frame_cleanup.cpp::wipe_tint_overlays`）：先统计整页通道差
  max-min 的 p25 作噪声底（总像素 ≥`kMinNoiseSamplePixels`=4096 才估，小图沿用常数门；
  绝对 luma/chroma 门暂为 PX-1 legacy，待相对化）。干净页 p25<4 → 逐像素
  判据不变（输出不变）；噪声页（σ8 p25≈7 / σ15≈12）改用 5×5 均值色的通道差/最小通道判色
  （随机噪声在 5×5 内抵消：σ8 p25_s≈1、σ15≈3；大面积高亮/播放头色偏保留），
  `min_chroma=max(8,round(4.5×p25_s))`、`strong_chroma=max(60,2×min_chroma)`（σ8→8/60、
  σ15→14/60；仿真 wipe 183k/178k，相对 baseline 高亮 precision .93/.95、recall .99）。
  避免噪声纸面被整页去色/涂白（旧 wipe ~2.7M–3.2M 像素）。

### 7.10 几何/边界鲁棒性（H2，2026-12-16）

- 行内容/号行 NCC（`stitch/system/seam_dedupe.cpp`）只比较页面中部：采样列每侧忽略总列宽的
  `1/64`（约 1.6% 页宽）。视频截图/扫描页左右边缘的页框、滚动条、水印等 UI 边条不是谱面内容，
  其宽度/位置随裁切、平移与旋转变化，整行 NCC 会被拉低（±2° 去斜救回后帧左右边条不对称，
  相邻帧重叠带的 content/number NCC 从 0.98 量级降到 0.61/0.53，重复系统未去重）。
  行移 ±6px、行结构/号行/内容阈值不变；原 6 参 `row_ncc_window` 保持供 row_coverage 使用。
- `dedupe_band_sequence` 只比较 `page_group` 相邻（差 ≤1）的跨帧行：跨多页的相同乐句
  （副歌/反复段）是不同物理行，号行 NCC 又被符梁主导而区分不开；相邻帧重叠/帧缝切半的去重
  保持不变（页归属仍保留首次出现页分组）。
- 证据：hanabi `crop_in_2px`/`crop_out_2px`/`shift_x_p8` 的假去重（frame0 band1 ↔ frame2 band1，
  content 0.9086）消失，TAB F1 0.6723→1.0、13 systems/69 cells 与 baseline 一致；hanabi ±2°
  13 systems（原 15）；da_shi ±2° 44 systems（原 49；7 对重复行全部去重，另 frame0 页边残带在
  旋转后未检出，-1 不属重复）。baseline 5 单元写出产物/JSON 不变。

### 7.11 竖线（小节线）证据同源（B2b，2026-12-16）

- `barline_centers(gray, y0, y1)`（实现在 `stitch/system/band_metrics.cpp`，声明在
  `stitch/system_internal.hpp`）是 purify 内竖线 x 的唯一 producer：列内暗像素（<170）占
  区间行数 ≥85%、连续列聚成线、宽 >6px 的粗块不算小节线、取连续段中点、窗口 <8 行返回空。
  行模式 `row_fragments`（`barline_xs`）、`row_geometry`（跨帧 partial 竖线对齐）与
  `band_completeness`（小节线数/左右端覆盖）共用；y0/y1 窗口仍由各调用方显式给出
  （行模式用帧坐标，band 完整度用样本内坐标），不合并窗口语义。
- 竖线序列匹配率只有 `barline_x_match_score` 一份（±3px 对应、按 a 序列命中率）；`row_geometry`
  的 `barline_match_score` 只做窗口选择后调用它。阈值/判定/JSON/写出字节不变；baseline 5 单元
  与 wave17 相同、C3 12 代表条件不变。

### 7.12 V ±2° raw-deskew-before-clean（task-82，2026-12-17）

- 根因（两层证据，实测 hanabi m2）：
  1. clean 先于去斜：C3 ±2° 输入的整帧旋转用 border 中位色（黑）填边，顶黑条在 m2 方向是
     斜的；`clean_frame_ui` 的 `edge_ui_bounds` 按整行 dark<70 占比 >0.30 裁顶，page_002/003
     被切到 top=99/103（基线恰为 0..79），切掉左上 printed 45（墨迹 rows 62..90）与 67
     （rows 72..102）；skeleton 读不到号 → header 吃首小节 → 丢 cell 45/67（67 measures）。
  2. 扩边转正相位漂移：raw 帧用 `rotate_to_level`（expand）转正时，画布外扩的亚像素平移 +
     二次重采样把 3px 小节线打成 4px 宽/2px 核心列；骨架 `split_staff_band_runs` 的
     `core_ratio=0.55` 与细线过滤（存在宽 run 时删 <3px run）把末小节右端小节线当符干删掉，
     丢末格（page1 sys7 末格 p66、page2 sys11 末格 p98）。
- 修复（不新增阈值/不改骨架）：
  - 首轮无页且 `enable_deskew` 时，对 raw 帧做 **strip → `rotate_to_level_in_place` →
    `ink_bounds` 裁白边 → `prepare_frames`（clean 后置）→ 重试**；`strip_border_dark_artifacts`
    增加封闭孔洞填充（仅被 strip 围住的非 strip 像素；空芯符头/未包围孔洞保留）。
  - 旧“已清理帧去斜”回退保留为第二级；`min_deskew_deg` 不挡救回、`max_deskew_deg` 仍生效。
  - 新增 `deskew/rotate.hpp` 的 `rotate_to_level_in_place`（同中心不扩边、白底双三次）。
- 实测（HEAD 当前 exe=before vs 改动后 probe exe=after；全部 `--provider stub --stub-path
  tools/assessment/fixtures/stub/<cls>`、离线；结果在 `build/tmp/c3/vrotate/task82/`）：
  - hanabi `rotate_p2deg` F1 1.0/69 measures/pass（不变）；`rotate_m2deg` F1
    **0.5155→0.9980**、measures **67→69**、gate fail 5→**0**（TP246/FN1/FP0，剩 1 个 TAB
    品数漏读）；baseline F1 1.0。
  - baseline5（kletka/night_dancer/old_man_and_sea/staff_gallery/hanabi 到 write，full dump）：
    **5/5 逐字节相同**（写出产物+JSON；仅 purify/report 计时归一化）。
  - C3 12 代表：**11/12 逐字节相同** + hanabi rotate_p2deg 预期变化（F1 1.0/pass 不变；dump 走
    raw-deskew 路径）；P rotate 6/6（kletka/night/old_man × ±2°）F1 1.0、measure 数不变。
  - V rotate×scale（px1 输入：hanabi/da_shi × ±2° × 0.70/1.40/2.00）：
    hanabi p2 ×0.70/×1.40 同 before（.9980/1.0 pass）；p2 ×2.00 **.8916→1.0**、measures
    74→69、gate fail 3→1（剩 `rest_tab_clear`）；m2 ×0.70 **.5385→.9939**、71→69、5→2
    （剩 `rest_glyph_f1`/`rest_fabrication`）；m2 ×1.40 **.5185→1.0**、67→69、7→0；m2 ×2.00
    **.9257→1.0**、63→69、4→1（剩 `rest_tab_clear`）。
  - da_shi ±2°（holdout，无 measure accuracy truth，只 audit/stitch）：exit 0；measures
    172→197、systems 43→48；audit unexplained p2 .1438→.1311、m2 .1215→.1266（一升一降，
    不能据此判准确率）；×scale 0.7/1.4/2.0 measures 193–201（before 168–172）。因无 truth，
    只作观测、不作泛化结论。
  - C++：均从 HEAD `build/ninja` 对象手工重链 probe（未跑 ninja）；purify tests **126 cases
    / 1670 assertions 全过**（含新增 4 例）；measure tests 148 cases/1699 assertions 全过
    （measure 代码未改，用 HEAD exe）；pytest **493 passed/5 skipped/4 failed**，失败全在
  当时的 `tools/tests/test_calibration_registry.py`（已于 2026-12-19 删除；本任务注释样本引用 purify 27→28、constexpr
    行号 254→255 漂移；`tools/calibration*` 不在 scope，由 root `--build` 重建）。
  - 静态：`check_layers`（default+strict）、`check_format`、`check_spec_counts`、
    `check_config_defaults --quiet`、`check_px_thresholds --strict`（76/76，legacy 61/61）、
    `git diff --check` 全过；`cl /W4`（手工 probe 编译）0 warning。
- 测试：`purify_v_rotation_test.cpp`（已于 2026-12-19 删除）新增 raw-deskew 用例（warning 文案 `before cleaning`、
  13 systems、页顶 printed 带墨迹相对基线绊线）；`border_artifacts_test.cpp` 新增孔洞填充用例；
  新 `deskew_in_place_test.cpp`（同尺寸/白角/输入不变/非法图）。
- 阈值/px：无新增判定阈值/新参数；沿用 `kSolidRunMinPageFraction`（0.10×长边）、既有
  luma<128/220（strip，legacy）、`ink_bounds` 的 luma<210（clean 既有 legacy）、
  `kFallbackSkewThresholds`/`max_deskew_deg`。`rotate_to_level_in_place` 只改画布/相位，
  不参与判定。C4 registry 由 root 重建（注释样本引用/hanabi 名可能增 1 条）。

## 8. 测试与验收

- 单测：方向 0/90/180/270；内容框；倾斜 ±2° 恢复（P：assessment 原图派生 ±2° 到
  `build/tmp`，验证救回后线距可测、正常页输出不变、关闭去斜/不可测页仍报
  `p_staff_spacing_unmeasurable`；V：assessment/V/bass/hanabi 原图派生 ±2° 帧到
  `build/tmp/purify_v_rotation`，验证去斜救回后每页有 systems、未旋转基线页/system 数
  不变、关闭去斜或超 `max_deskew_deg` 仍走原整帧回退；±2° raw-deskew-before-clean 用例断言
  warning `before cleaning`、13 systems、页顶 printed 带墨迹相对基线 ≥30%（回归绊线，非判定
  阈值）；V 语料不在时显式 SKIP）；`deskew_in_place_test.cpp`（同尺寸/白角/输入不变/非法图）；
  `border_artifacts_test.cpp` 孔洞填充用例（黑条内浅色字形剥除、空心环/未包围孔洞保留）；
  UI 掩码覆盖率；帧序/去重；拼接接缝。
- 契约：P 单页、V 两帧、S 长图；空/坏图错误；失败保留原图；页面级 mask 默认空，
  `keep_page_mask` 开启时与图同尺寸。
- 合成样本可构造；真实样本来自 `assessment/{P,V,S}/`。
- 验收：
  - P：页面已裁掉黑边/白边（人工核对边界不切谱面）；
  - V/S：拼接后小节不重不漏；接缝不切音符；帧序正确；
  - 确定性：同输入两跑 `image`（及 mask/seams/systems）逐字节一致（时间字段除外）。

## 9. 性能与依赖

- C++20 + OpenCV（core/imgproc/imgcodecs）；不依赖 AI/网络。
- 固定插值/缩放/边界；不使用 SIFT/ORB 等版本敏感特征。
- 单页 P ≤2 s（不含磁盘）；V/S 按帧数线性；内存峰值 ≤1 GB。
- 不写入 `assessment/` 原始单元目录；review/dump 都写生成目录。

## 10. 开放问题

1. UI 掩码是否允许像素级去除（当前只标记，不修改）。
2. V/S 的帧数上限与内存策略（全部载入 vs 流式）。
3. 拼接是否做亮度/色彩均衡（当前只做几何）。
4. S 的滚动条长图与 V 的视频长图边界需用样本校准。
