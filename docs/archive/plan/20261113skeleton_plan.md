> 更新：本计划 v1.1 见 [20261116skeleton_plan.md](20261116skeleton_plan.md)（≤15 KB，含 skeleton assessment 模块）。

# 20261113 skeleton plan：骨架层迁移/实现计划与旧项目价值评估

> 状态：Draft v1.0（2026-11-13）。范围：M2 skeleton（P 类优先）。
> 依据：[outline.md §1.4/§2/§5](../../architecture/outline.md)、[purify spec](../../spec/purify_spec.md)、
> [评估架构](../../architecture/assessment.md)、旧版审计 [survey/03-music-structure.md](../survey/03-music-structure.md)
> 与 `archive/aiaomr-python-v0/` 的 locate/skeleton 代码（只读参照）。
> 本文件只写计划，不含实现；不改 outline，不新增依赖。

## 0. 结论先行

1. **旧项目在骨架层很有价值，但只值"几何 + 印刷号链 + 复杂边界经验"，不值 AI 依赖与多小节休止模型路径。**
   可移植的是：行分割/线组/系统配对/小节线/反复记号与装饰线剔除/印刷小节号检测/谱号-调号-拍号字形
   检测；这些判据是纯几何、deg 归一化、有真实踩坑注释与测试。不可移植的是：骨架阶段两次模型调用、
   多小节休止靠模型/class-5 视频尺度特化、旧缓存/事件/几何池/预算层。
2. **骨架层必须自己重冻基线**：旧数字（花火页1 51/51、全曲 107 小节等）依赖旧语料与旧模型，
   不能当新仓库验收；新 truth（`night_dancer` 102、`kletka` 65、`old_man_and_sea` 38、
   `hanabi` 107 小节）与旧 locate 的"显示格数"口径不同（多小节休止/重复段展开），
   新门要明确"显示格 → 展开后小节数"的映射。
3. **M2 先做 P 类机械流水线**：系统/谱表→小节格→谱号/调号/拍号→印刷号→裁片。P 类全量进 assessment；
   多小节休止/反复/换拍号先"记录 + 可展开"，不把原始结构暴露给 M3；AI 审核默认关闭。
   V 类 hanabi 有完整 truth，必须进 assessment；拼页属于 purify 的 V/S 流程（spec P5/P6），
   不是 M5 skeleton 的事。M2 前置是 purify 在 hanabi 4 帧上产出覆盖全曲的拼页；当前 purify
   只输出 4 页 + low_overlap，属 purify 校准缺口，不是 skeleton 的 smoke 理由。
4. 旧项目的 `locate/skeleton` 相关约 2.6k 行 Python 里，约 1.3k 行判据可参考重写；旧测试里
   `test_system`/`test_bars`/`test_numbers`/`test_skeleton`/`test_page` 等约 1.2k 行可直接翻译成
   Catch2 回归用例（保留它们的失败模式，不保 Python 实现）。

## 1. 范围与前提

### 1.1 输入/输出

- 输入：`purify::PurifiedSet`（每页 `image`、`content`、`mask`、`source_id`；P 类页面已按
  `max_side_px=4096` 等比缩小；V/S 可能是多页/拼页）。
- 输出：`SkeletonResult{ScoreMeta meta; std::vector<MeasureCrop> measures; std::vector<SkeletonWarning> warnings;}`。
  - `measures` 是**显示格**顺序（跨页 1..N），每格带页面坐标、裁片、印刷号、系统/拍号/调号上下文。
  - 全局信息（谱号/调号/拍号变化/反复段/换拍号/多小节休止）在 `ScoreMeta`，M3 只读小节图与
    局部上下文，不接触整页图。
- 失败语义：单系统失败记 warning 并跳过；整页没有任何有效谱行才报错；判不准不补、不猜。

### 1.2 M2 明确不做

- 不读音符/弦品/时值（M3）、不写 `.gp5`（M4）、不做 AI 审核（保留 `enable_ai_review=false`）。
- 不做五线谱音高语义、不做简谱、不做多乐器/多轨。
- V/S 拼页/校准属 purify（spec P5/P6），不属 skeleton，也不推给 M5。hanabi 是完整 truth 单元，
  必须出现在 assessment；拼页未达标时 hanabi 状态为 blocked（reason=purify_v_stitch），
  不阻塞 P；达标后按全曲 107 门验收。
- 不引入新三方依赖（OpenCV + 现有 common 足够）。

## 2. 旧项目骨架层价值评估

### 2.1 模块清单与判定

| 旧模块 | 行数 | 职责 | 判定 | 说明 |
|---|---:|---|---|---|
| `score/locate/preprocess.py` | 157 | 行 run、墨迹跨度、自适应阈值、等距校验、页面 facts | **直接参考重写（高）** | 纯 numpy；`LineRun/adaptive_cut/line_runs/ink_extents/uniform_spacing` 是新层基础原语 |
| `score/locate/staff/lines.py` | 193 | 五线组识别 + 谱线外短横加线 | **部分移植（高）** | 五线组等距判定必用；加线检测 M3 才需要，可延后 |
| `score/locate/tab/lines.py` | 59 | TAB 线组识别 | **直接移植（高）** | 与五线组共用 `uniform_spacing`，只差线数/容差 |
| `score/locate/system.py` | 137 | 五线组 + TAB 组配对成 System | **直接移植（高）** | 阈值都是 deg 倍数（gap 2–20deg、TAB 线距 >1.2 谱线距）；"短末行不按整页宽判断"是真实经验 |
| `score/locate/tab/bars.py` | 254 | 用 TAB 带贯穿竖线切小节；反复记号、系统首尾装饰、多小节休止 tick 剔除 | **最高价值，必须移植判据** | 注释记录了 Клетка 7 系统各多 2 个假小节、系统开头 `\|:`、结尾双纵线、18px 窄假小节等真实失败；新层应逐条重写并保留回归用例 |
| `score/locate/staff/numbers.py` + `numbers_chain.py` | 139+366 | 印刷小节号检测/链校验/多小节休止反推 | **移植判据 + 重冻模板（高）** | 五道闸（位置带/小节线锚定/0–9 模板+字号带/多位数合并/链校验）设计可直接用；模板来自 GP8 导出 88 个号，新语料是扫描页，必须重生成并留 holdout |
| `score/locate/skeleton_printed.py` + `skeleton_templates.py` + `skeleton_const.py` | 290+105+63 | 印刷号/计数大号/拍号/调号/谱号字形 | **参考算法，模板需重冻（中高）** | 归一化画布 16×24、模板分/孔洞/笔画种类等思路可借；模板字面 hex 只作参考，不可直接用于扫描页 |
| `score/locate/skeleton_cv.py` | 202 | 把字形事实拼成 CvFacts（拍号事件/调号/谱号/多小节休止） | **参考结构，重写（中高）** | 拍号/调号事件"框域 measure"的表示值得保留；多小节休止计数依赖 class-5 实验路径，M2 降级 |
| `score/locate/page.py` | 216 | 页面加载、`locate_page`、PageSet 装配 | **只借类型/流程（中）** | 页面加载/EXIF/裁边已由 purify 承担；新层只接 `PurifiedSet`，不重复 |
| `score/locate/class5.py` | 275 | 视频 UI 画像、小节线闭合、视频尺度号链 | **不移植到 skeleton（低）** | 属 purify V/S 拼页/对齐的参考；skeleton 只吃拼好的页 |
| `score/skeleton/read.py` + `score/skeleton_cv.py` 的模型路径 | — | 首页头部模型（曲名/调弦/速度）+ 结构模型补多小节休止 | **不移植（低）** | 与"C++ 骨架机械读、AI 审核默认关"冲突；标题/作者由 manifest/CLI 提供即可 |
| `cli/stage_locate.py` / `cli/stage_skeleton.py` | 312+ | 阶段产物/事件/缓存/预算 | **只借行为契约** | PageSet/printed-chain 产物、事件名可参考；缓存/预算/Report 走新架构 |

### 2.2 旧测试的移植价值

以下旧测试对应真实失败模式，建议翻译成 Catch2（保留输入构造与断言语义，不照抄代码）：

| 旧测试 | 行数 | 覆盖的失败模式 |
|---|---:|---|
| `tests/test_system.py` | 23 | 五线组/TAB 组配对、deg 相对阈值、短末行 |
| `tests/test_bars.py` | 35 | 小节线贯穿、反复记号合边界、系统装饰线、多小节休止 tick |
| `tests/test_numbers.py` | 114 | 印刷号五道闸、多位数合并、锚定失败原因码 |
| `tests/test_measure_numbers.py` | 74 | 印刷号链/编号、多小节休止反推边界 |
| `tests/test_skeleton.py` | 190 | 骨架字段来源、字形检测、缺图回退 |
| `tests/test_skeleton_cv.py`（2 份） | 147+139 | CvFacts、拍号/调号事件、多小节休止计数 |
| `tests/test_page.py` / `test_locate_resume.py` | 133+138 | 页面定位/缓存/重入；新层只保留"损坏缓存当 miss"语义 |

### 2.3 旧项目不能提供的

- **不能提供新基线**：旧精度数字来自旧 corpus（含 `archive/out`）与旧模型；新仓库必须用
  `assessment/` 重冻。旧 locate 的"显示格"与 truth 的"GP5 小节数"口径不同（多小节休止展开、
  反复段），不能直接拿 `measure_count` 比。
- **不能提供模板字面量**：旧模板是 600dpi GP8 导出的字面 hex；新 P 是扫描页、且 purify 已缩到
  4096 长边，deg 尺度变了。模板必须在新语料上重新采样/冻结。
- **不能提供 AI 路径**：旧骨架依赖模型补多小节休止/头部字段，新的机械层不调用 AI。
- **不能提供 class-5 校准**：旧 class-5 视频尺度常量只服务 4 帧打上花火；由 purify 的 V/S 拼页/对齐校准补，不在 skeleton。

## 3. 目标 API 与数据契约

当前 stub（`include/aiaomr/skeleton/api.hpp`）的 `ScoreMeta{title,artist,string_count}` 中，
**title/artist 删除**（不机械读，由 CLI/manifest 提供）；M2 只保留 `string_count` 与下面字段：
`MeasureCrop{index,box,image}`，不足以支撑 M3。M2 需要扩展（仍保持一层一个公共头）：

```cpp
enum class Clef { kBass, kTreble, kUnknown };

struct TimeSignature { int measure; int beats; int beat_type; };   // measure=1 起
struct KeySignature  { int measure; int fifths; bool major; };     // fifths: -7..7
enum class RepeatKind { kStart, kEnd, kBoth };
struct RepeatMark  { int measure; RepeatKind kind; };
struct EndingMark  { int from_measure; int to_measure; int pass; };  // 记录不展开

struct SystemLayout {
    int index;                 // 全曲 1 起
    int page;                  // 源页索引（0 起，对应 PurifiedSet.pages）
    common::Rect band;         // 页面坐标：系统上下界
    float deg;                 // 谱线间距（页面像素）
    std::vector<float> staff_lines;  // 五线 y（页面坐标，自上而下）
    std::vector<float> tab_lines;    // TAB 各弦 y（页面坐标，自上而下）
};

struct ScoreMeta {
    int string_count{0};
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;             // 初始调号
    std::vector<TimeSignature> time_signatures;  // 初始 + 换拍号
    std::vector<KeySignature> key_changes;
    std::vector<RepeatMark> repeats;
    std::vector<EndingMark> endings;
    std::vector<SystemLayout> systems;
};

struct MeasureCrop {
    int index{0};             // 显示格序号，1 起、跨页连续
    int printed{0};           // 印刷号；0=不可读/无
    int page{0};
    int system{0};
    common::Rect box;         // 页面坐标的网格框
    common::Image image;      // 交给 M3 的裁片（已裁掉谱号/拍号区）
    float deg{0.0f};
    std::vector<float> staff_lines;  // 相对 image 左上角的 y（M3 用）
    std::vector<float> tab_lines;
    int multi_rest_count{1};  // >1 表示该显示格代表 N 个小节（不复制裁片，M4 展开）
    bool header_clipped{false};
};

struct SkeletonWarning { std::string code; std::string message; std::optional<common::Rect> where; };

struct SkeletonResult { ScoreMeta meta; std::vector<MeasureCrop> measures;
                        std::vector<SkeletonWarning> warnings; };

struct SkeletonOptions {
    bool enable_ai_review{false};   // M2 恒 false
    int max_pages{64};
    int max_measures{4096};
    std::filesystem::path config_path;  // 可选，测试覆盖
};
```

约定：

- `measures` 是显示格顺序，不按 printed 排序；printed 只作局部证据，缺失为 0，不猜。
- `multi_rest_count` 是"该格代表几个实际小节"，M2 只记录不展开；M4 装配时按 count 展开并
  用 printed 链校验（这避免 skeleton 复制大量相同裁片）。
- `MeasureCrop.image` 的 y 带包含完整 system 高度（谱表+TAB），x 方向：非系统首格裁整格；
  系统首格裁掉谱号/拍号/调号区（`header_clipped=true`），保留小节线内乐谱内容。
- 所有坐标都是 `PurifiedPage.image` 的页面坐标；`MeasureCrop.staff_lines/tab_lines` 转换成
  相对裁片坐标，M3 不再需要整页。
- 不保存指针/引用；`SkeletonResult` 可序列化（dump 用）。

## 4. 文件计划（C++ 目录）

```text
include/aiaomr/skeleton/api.hpp        # 唯一 public 头（上面契约）
src/skeleton/
  skeleton.cpp                         # 公共入口/分派/时长/警告汇总
  config.cpp                           # SkeletonOptions::load_options(Json)
  preprocess.cpp/.hpp                  # gray/adaptive_cut/line_runs/ink_extents/uniform_spacing
  system.cpp/.hpp                      # find staff/TAB groups + pair_systems
  measure_split.cpp/.hpp               # barline columns/重复记号/装饰线/多小节 tick
  meta.cpp/.hpp                        # clef/key/time/重复/换拍号事件
  printed_chain.cpp/.hpp               # 印刷号检测/链校验/锚定/原因码
  crop.cpp/.hpp                        # 裁片/header 裁除/坐标换算
  evidence/dump.cpp/.hpp               # systems/measures/crops + annotations
src/skeleton/tests/{unit,api,fixtures}/
configs/skeleton.toml                  # 阈值（deg 单位）
```

模块边界：`preprocess` 只依赖 common/OpenCV；`system`/`measure_split`/`printed_chain` 只依赖
`preprocess` 与契约；`meta` 依赖 system；`crop` 依赖 system+measure_split+契约；`skeleton.cpp`
只编排，不写识别逻辑。

## 5. 算法流水线（P 类）

### S1 页面预处理

- 输入页转灰度（复用 purify 的 `detection_gray` 思路：彩色/UI 遮蔽区域按白处理；mask=255 的
  UI 行不参与行投影）。
- 行 run：`line_runs(gray, cut)`；`cut = adaptive_cut`（页面级，一页一次）。
- 由五线组间距估 `deg`；页面级 `deg` 取系统 deg 中位数；异常值按页内中位数回退并 warning
  `deg_outlier`。

### S2 系统识别

- 五线组：连续 5 条等距行 run（容差 ±25%）；TAB 组：4–12 条等距行 run（间距 >1.2×deg）。
- 配对：gap 2–20deg；用系统首/尾行的墨迹宽度过滤短末行，不用整页宽。
- 失败：单页无系统 → `no_system` warning；全无 → `E_SKELETON_FAILED`；单系统跳过不影响其它页。

### S3 小节切分

- 在 TAB 带内找"纵向贯穿"竖线（coverage ≥75%），列聚类合并；只认 TAB 带可避免谱号区假竖线。
- 反复记号合边界：`|:`/`:|`/`:|:` 的细线簇 + 圆点判据；系统开头 `|:` 作为装饰，不算边界。
- 系统首/尾装饰线：间隔 <0.45×中位小节宽时丢弃外侧线，避免假小节。
- 多小节休止 tick：离下一条线过近的端头线剔除；`multi_rest_count` 先置 1，S6 再补。
- 生成 `MeasureBox{index, printed=0, x0, x1}`，第一个格包含谱号区（crop 时再裁）。

### S4 全局信息（meta）

- 谱号：首系统左侧字形（低音谱号优先；M2 只承诺 bass）。
- 调号：首系统谱号后竖笔组 → fifths/major；多系统变化记 `key_changes`。
- 拍号：首系统数字对 → beats/beat_type；换拍号按系统记录；无把握 → 空 + warning。
- 反复/ending：记录标记，不展开；重复记号与 ending 位置用检测到的系统/格号定位。
- 不读 BPM/作者/和弦；标题/艺术家由 CLI/manifest 提供（不是 skeleton 的机械读数）。

### S5 印刷小节号链

- 检测五线谱上方数字：位置带（0.35–3.0deg）、小节线锚定（≤0.5deg）、0–9 模板 + 字号带
  （0.6–1.0deg）、多位数合并、链校验；判不准给原因码，不猜。
- 每个显示格拿 printed；链用于：多小节休止条数反推、跨页/跨系统编号对账、M4 的编号校验。
- 模板必须在新语料上生成：用 `assessment/P` 的 4 个 ready 单元与合成页，保留 holdout；
  旧模板仅作算法参考。fallback：没有可靠模板时 printed=0 + warning，不阻断。

### S6 多小节休止/结构记录

- 计数字形（大号数字）在首格上方 → `multi_rest_count=N`（有则记录，无则 1）；条数可由
  printed 号差反推，但只在"有计数字形 + 前后号可靠"时采用；否则 warning `multi_rest_unknown`，
  count 保持 1。
- 重复/ending：只记录；`ScoreMeta.repeats/endings` 交给 M4，M3 不展开。
- 换拍号/换调号：只记事件；M2 不改变小节图。

### S7 裁片

- 网格框 `[x0,x1)`；y 从首行 run 上沿到末行 run 下沿，外扩 `crop_margin_deg=0.5`。
- 系统首格：x0 提到 header 区右侧（谱号/拍号/调号之后），`header_clipped=true`；保证 M3 拿到
  干净乐谱区，不重复读谱号。
- 裁片尺寸上限 `max_crop_px`（默认 4096）；超限等比缩小并 warning `crop_scaled`（M3 需要
  字号/坐标一致，缩放必须记录 deg 同步）。
- 裁片坐标换算：`staff_lines/tab_lines` 减去裁剪原点；M3 只读相对坐标。

### S8 失败/降级

- 单系统无小节线：记 warning 并跳过该系统；不产生假格。
- 页无系统：`no_system`；全部页失败 → `E_SKELETON_FAILED`。
- 低置信：clef/key/time/printed 缺失都进 warning，不编造；M4 用 `ScoreMeta` 的空值兜底。
- 确定性：同一 PurifiedSet 两次运行，systems/boxes/printed/裁片逐字节一致。

## 6. CLI / assessment / review 集成

- CLI `run` 增加 `--until skeleton`：recognition → purify → skeleton；事件
  `skeleton.started/done/fallback`（不输出图片，只字段摘要）；`--dump` 写
  `out/<song>/dump/skeleton/{skeleton.json, page_XXX.systems.png, measure_XXX.crop.png}`。
- Review 保持平铺目录：`page_001.systems.png`、`page_001.measures.png`、
  `measure_001.crop.png`、`annotations.skeleton.json`（不覆盖 purify 的 `annotations.json`；
  后续可统一为多 layer 合并，M2 先用独立文件，避免动 M1 产物）。
- `--until write` 等后续层仍返回 `E_NOT_IMPLEMENTED`。
- assessment：`run_assessment.py` 增加 `--until skeleton` 模式；P 单元指标：
  - `measure_count`：`sum(MeasureCrop.multi_rest_count)` vs truth GP5 小节数（用 PyGuitarPro 读 truth）；
    无多小节休止的单元可先直接比 `measures.size()`；
  - `printed_coverage`：有 printed 的格 / 总格；记录不设硬门；
  - `system_count`：与人工/expected 对照（M2 先只记录）。
- **hanabi（V，完整 truth 107 小节）也每次跑**，但前置是 purify 拼页：
  - 拼页属 purify 的 V/S 流程（spec P5/P6），skeleton 只消费拼好的页；当前 purify 输出 4 页 +
    `low_overlap`，说明 purify 的 V 匹配未达标（需印刷号/谱线互相关等增强），不是 skeleton 的
    smoke 理由；
  - purify 未达标时 hanabi 状态 = `blocked`（reason=`purify_v_stitch`），报告写清；不算 pass、
    不标 dev-only、不阻塞 P；
  - purify 达标后：skeleton 在拼页上按 `sum(multi_rest_count)` vs truth 107 过门，并保留每页
    system/格合法性/printed 覆盖的层内指标。
- 预期：night_dancer 102、kletka 65、old_man_and_sea 38、hanabi 107；
  多小节休止展开口径必须在报告里写清。

## 7. 分阶段任务

### P0 · purify V 拼页达标（跨层前置，owner=purify；不属 skeleton 实现）

- 目标：hanabi 4 帧 → 覆盖全曲的拼页（或能证明无缺帧/无重复的页序列），判据：页内/跨页
  printed 链连续、系统顺序与谱线互相关一致、人工审核；当前 4 页 + `low_overlap` 不算达标。
- 参考旧项目 class-5 align/stitch 的印刷号锚定 + 谱线互相关 + 墨迹 IoU 思路；只在 purify 层做，
  skeleton 不参与。
- 达标后 M2 才启用 hanabi 全曲 107 门；未达标则 M2 报告 hanabi=blocked，P 3 单元照常验收。
- 与 skeleton 的接口：purify 输出 `PurifiedSet` 的页序列；skeleton 只要求"页序稳定、页内完整"。
### S0 · 契约与骨架（依赖：M1 完成）

- 改 `include/aiaomr/skeleton/api.hpp` 为 §3 契约；`src/skeleton/skeleton.cpp` 返回
  `E_NOT_IMPLEMENTED`；`configs/skeleton.toml` 建键；CLI config 合并加入 skeleton 节。
- 验收：build 通过；`--until skeleton` 退出码非 0 且错误可读；API 契约测试可编译。

### S1 · 页面预处理与线组（旧 `preprocess/staff.lines/tab.lines`）

- 移植 `adaptive_cut/line_runs/ink_extents/uniform_spacing`、五线组/TAB 组识别；
  `deg` 估计。
- 测试：合成页（水平线组/短末行/不同 deg）、真实 P 页（night_dancer/kletka/old_man）。
- 验收：系统数/线组 y 与人工框误差 ≤1px（缩放后坐标）；重跑确定。

### S2 · 系统配对与小节切分（旧 `system.py` + `tab/bars.py`）

- 配对阈值、barline 贯穿、反复记号、系统首尾装饰、multirest tick 剔除。
- 测试：旧 `test_system/test_bars` 失败模式翻译；Клетка/ND 真实页回归；假小节数=0。
- 验收：每系统小节格数正确；系统首/尾不产生 0 宽/装饰假格；`printed=0`。

### S3 · 全局信息（旧 `skeleton_printed` 的 clef/timesig/keysig 部分）

- 谱号/调号/拍号检测；事件表；缺省 warning。
- 测试：合成谱号/拍号/调号；真实 P 首页人工核对；与旧项目同页结果对照（只作参考）。
- 验收：P 3 单元首页 clef/key/time 正确（人工确认）；hanabi 每页记录、不设全曲门；无把握返回 Unknown/空 + warning。

### S4 · 印刷号链（旧 `numbers/numbers_chain`）

- 检测五道闸、多位数合并、锚定、链校验、原因码；新语料重冻数字模板。
- 测试：合成 0–9 + 多位数；真实 P 页 printed 覆盖；链冲突只 warning。
- 验收：P 3 单元 + hanabi 页 printed 覆盖率与人工核对一致（先记录，不设硬门）；不产生假号。

### S5 · 裁片与布局（crop/meta systems）

- 裁片/header 裁除/坐标换算/缩放 warning；`MeasureCrop.geometry` 填好。
- 测试：裁片尺寸/坐标、首格 header 裁除、M3 可直接读的相对坐标。
- 验收：P 3 单元所有裁片非空、不切谱号/拍号；hanabi 每页裁片合法；M3 接口可消费。

### S6 · 多小节休止/重复/ending 记录

- 计数字形 + printed 号差 → `multi_rest_count`；重复/ending 只记录。
- 测试：合成多小节休止条/反复记号；真实单元（ND/Kletka 如有多小节休止）。
- 验收：不猜；count=1 时 warning 明确；`sum(count)` 与 truth 口径可对账。

### S7 · dump/review

- systems/measures/crops 平铺 review；`annotations.skeleton.json`；dump JSON。
- 验收：人眼可复核系统/小节框；review 文件可删、不影响退出码。

### S8 · CLI/assessment 接线

- `--until skeleton`、dump/review；assessment `--until skeleton` + 指标。
- 验收：P 3/3 `measure_count` 过门；hanabi 报告每页几何/印刷号指标并保留全曲 107 诊断值，
- 验收：P 3/3 `measure_count` 过门；hanabi：purify 拼页达标 → 107 门，未达标 → blocked
  （reason=purify_v_stitch）并报告每页层内指标，不判 skeleton 失败、不标 dev-only。

### S9 · 文档、性能、收尾

- 更新 `outline.md` API 段（SkeletonResult/MeasureCrop 字段）、`m1_coordination` 写作用域；
  新增 `configs/skeleton.toml` 登记；性能：P 单页 ≤1s（不含 purify）、内存 ≤1GB；
  `docs/review` 增 M2 review。
- 验收：ctest 全绿；assessment P 3/3；hanabi 按 purify 拼页状态给 pass/blocked；review 材料可看。

## 8. 测试与 fixture

- 合成页工厂（C++）：画五线组/TAB 线/小节线/反复记号/数字/拍号/调号；每类失败模式一条用例。
- 真实 fixture：从 `assessment/P/bass/{night_dancer,kletka,old_man_and_sea}` 取 purify 后的页面
  （不把原图复制进 repo；测试通过 `AIAOMR_ASSESSMENT_DIR` 找仓库 assessment）。
- 旧测试移植：`test_system`/`test_bars`/`test_numbers`/`test_measure_numbers`/`test_skeleton`
  的失败模式逐条清单（翻译后 case 数不少于旧版相关 9 个文件的核心断言）。
- 确定性：同输入两跑 JSON/PNG 字节一致。
- assessment：P 3 单元 + hanabi `--until skeleton`；truth 小节数由 Python PyGuitarPro 读取；对照口径
  写进报告（显示格 vs 展开 count）。
- 不做：不测旧 AI 路径、不测 class-5 视频尺度、不把旧精度数字当门。

## 9. 配置与阈值（`configs/skeleton.toml`）

所有阈值用 deg 相对单位，不写绝对像素；初值来自旧项目经验，需在 assessment 上校准：

```toml
[skeleton]
staff_lines = 5
line_spacing_tol = 0.25          # 五线等距容差
tab_spacing_ratio = 1.2          # TAB 线距 / 谱线距
tab_gap_min_deg = 2.0
tab_gap_max_deg = 20.0
min_system_width_frac = 0.10     # 短末行用自身墨迹宽度，不用整页宽
bar_coverage = 0.75
repeat_gap_deg = 2.0
header_region_ratio = 0.45
crop_margin_deg = 0.5
max_crop_px = 4096
printed_band_min_deg = 0.35
printed_band_max_deg = 3.0
printed_anchor_tol_deg = 0.5
printed_digit_accept = 0.75
printed_max_digits = 4
max_pages = 64
max_measures = 4096
```

固定常量（不调）写进代码并登记到 `docs/spec/manual_review_spec`/检测器说明（M2 只建
`skeleton.toml` + 代码常量两处，避免旧版"阈值散落"问题重演）。

## 10. 风险与对策

| 风险 | 对策 |
|---|---|
| 扫描页 deg/字号与旧 GP 导出不同 | 所有判据用 deg 归一化；模板在 assessment P 上重冻；holdout 验证 |
| 反复记号/系统装饰造成假小节 | 移植旧 `bars.py` 的四类剔除规则并保留回归用例；假格=0 作为门 |
| 印刷号模板/字体不匹配 | 模板重生成 + 置信度/原因码；无把握 `printed=0`，不猜；链冲突只 warning |
| 多小节休止口径与 truth 不同 | `multi_rest_count` 只记录不展开；`sum(count)` 与 truth 对账；无把握 count=1+warning |
| 4096 缩放后裁片过小/字号不足 | 记录 `crop_scaled` warning；M3 若读不出再调 `max_crop_px` 或保留原图副本 |
| V/S 拼页未达标 | 拼页由 purify 负责；hanabi 未拼好时标 blocked（purify_v_stitch），不把缺帧算成 skeleton 失败 |
| 系统/小节坐标与 M3 不一致 | 契约固定"页面坐标 + 相对裁片坐标"；裁片/线位置同源；不得二次变换 |
| 性能（大页/多系统） | 页面级灰度/阈值只算一次；避免全图 clone；P 单页 ≤1s 目标 |
| 旧实现照搬带来 Python 语义 | 只移植判据与失败模式；C++ 用整数/显式排序/值语义重写；不搬 facade/缓存/模型 |

## 11. 已拍板决策（2026-11-13）

1. **删除 `ScoreMeta.title/artist`**：不机械读；标题/艺术家由 CLI/manifest 提供，若 M4 需要，
   assembly 从 manifest 填。
2. **每个 `MeasureCrop` 各存一份线位**（`staff_lines/tab_lines` 相对裁片坐标）；`ScoreMeta.systems`
   仍存页面级全量线位供 review/dump，但 M3 不回查 meta，直接用裁片自带坐标。
3. **多小节休止只记录不展开**：`MeasureCrop.multi_rest_count`；M4 装配时展开，避免复制裁片。
4. **review annotations 先独立**：M2 用 `annotations.skeleton.json`，不覆盖 purify 的
   `annotations.json`；多 layer 合并结构等 M3 review 需求再定。
5. **不复用旧模板字面量**：旧 `numbers/skeleton` 的 hex 只作算法参考，模板在 assessment 语料上
   重新采样/冻结，保留 holdout。
6. **hanabi 是完整 truth 单元，必须进 assessment；拼页由 purify 负责（spec P5/P6），不是 M5，
   也不是 skeleton 的职责。** 顺序是：purify 先产出覆盖全曲的拼页（当前 4 页 + low_overlap 是
   purify 的 V 匹配缺口，用印刷号/谱线互相关增强）→ skeleton 在拼页上按 107 门验收。
   purify 未达标时 hanabi 记 `blocked`（reason=purify_v_stitch），不判 skeleton 失败、不标
   dev-only、不阻塞 P；这也是 M2 的跨层前置，不是 M5。

## 12. 与 M3/M4 的接口边界


- M3 只接收 `MeasureCrop`（image + 相对坐标 + deg + strings 上下文），不接收整页图/系统图；
  `MeasureCrop.multi_rest_count>1` 时 M3 仍只读一张裁片（同一内容），M4 按 count 展开。
- M4 从 `ScoreMeta` 取 clef/key/time/repeats/endings；title/artist 不在 ScoreMeta，由 CLI/manifest 填；
  printed 链用于 M4 编号对账与 A7/A9。
- Skeleton 不写 IR、不写 `.gp5`、不调用 AI；警告/abstain 只记录，不阻断（整页无系统除外）。

## 13. 执行清单

- [ ] S0 契约/配置/CLI 骨架
- [ ] S1 preprocess + staff/TAB 线组
- [ ] S2 系统配对 + 小节切分（旧 bars 失败模式）
- [ ] S3 clef/key/time
- [ ] S4 印刷号链 + 模板重冻
- [ ] S5 裁片/布局/坐标
- [ ] S6 多小节休止/重复记录
- [ ] S7 dump/review（平铺 + annotations.skeleton.json）
- [ ] S8 CLI `--until skeleton` + assessment
- [ ] S9 文档/性能/review

完成后报告：改了哪些文件、命令与真实输出、P 3 单元 measure_count/printed 结果、hanabi 层内指标、未验证项
（V/S、真实扫描字体、多小节休止展开口径）。
