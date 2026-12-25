# 20261116 skeleton 计划（M2）v1.1

> 范围：P 类骨架层 + 对应 assessment 模块。依据 [outline.md §1.4/§5](../../architecture/outline.md)、
> [purify_spec.md](../../spec/purify_spec.md)、[assessment.md](../../architecture/assessment.md)。

## 0. 前提与结论

- M1 已完成；V 系统带拼接已用于 hanabi review，M2 可将它设为 V 默认。
- **P 类全量**；V 先做 hanabi 全曲结构门（107 由多小节计数展开），S 只做 smoke；
  读谱/`.gp5`/AI 审核仍不做；title/artist 不机械读。

## 1. 输入/输出

输入：`purify::PurifiedSet`（image/mask/content/seams/source_id；P 已缩到 4096 长边）。
输出：`SkeletonResult{ScoreMeta meta; vector<MeasureCrop> measures; vector<SkeletonWarning> warnings;}`。

- `measures` 是**显示格**顺序（跨页 1..N），不是 GP5 展开后的小节序；全局结构在 `ScoreMeta`，
  M3 只拿裁片与局部上下文。
- 单系统失败 warning 跳过；整页无系统才报 `E_SKELETON_FAILED`；判不准不猜。

## 2. 旧项目价值（压缩）

可参考重写：`preprocess` 行 run/等距校验、`lines`/`system` 线组与五线+TAB 配对、`bars`
小节线/反复/装饰线/multirest tick 剔除、`numbers` 印刷号链。不采用 AI 头部/结构模型、
class-5 尺度特化、旧缓存、旧精度数字；旧失败模式测试翻译成 Catch2。旧数字/计数/导航
模板**可直接复用**，但需按新 deg 尺度归一化并在 assessment holdout 上校准。

## 3. 公共契约（扩展当前 stub）

```cpp
enum class Clef { kBass, kTreble, kUnknown };
struct TimeSignature { int measure; int beats; int beat_type; };
struct KeySignature  { int measure; int fifths; bool major; };
struct ClefChange { int measure; Clef clef; };
enum class BarlineKind { kSingle, kDouble, kFinal, kRepeatStart, kRepeatEnd, kRepeatBoth };
struct BarlineMark { int measure; BarlineKind kind; };
struct RepeatMark { int measure; int times; };   // x2/x3；0=未知
struct EndingMark { int from_measure; int to_measure; int pass; };
enum class NavigationKind { kSegno, kCoda, kFine, kDc, kDs, kToCoda };
struct NavigationMark { int measure; NavigationKind kind; };
struct MultiRestMark { int first_measure; int count; };

struct SystemLayout { int index; int page; common::Rect band; float deg;
    std::vector<float> staff_lines, tab_lines; };

struct ScoreMeta {
    int string_count{0};
    Clef clef{Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<ClefChange> clef_changes;
    std::vector<TimeSignature> time_signatures;   // 初始 + 换拍
    std::vector<KeySignature> key_changes;
    std::vector<BarlineMark> barlines;
    std::vector<RepeatMark> repeat_counts;
    std::vector<EndingMark> endings;
    std::vector<NavigationMark> navigations;
    std::vector<MultiRestMark> multi_rests;
    std::vector<SystemLayout> systems;
};

struct MeasureCrop {
    int index{0};             // 显示格 1 起、跨页连续
    int printed{0};           // 印刷号；0=不可读/无
    int page{0}; int system{0};
    common::Rect box;         // 页面坐标
    common::Image image;      // 已裁掉谱号/拍号区
    float deg{0.0f};
    std::vector<float> staff_lines, tab_lines;  // 相对裁片
    int multi_rest_count{1};  // >1 表示该格代表 N 个实际小节；M4 展开
    bool header_clipped{false};
};

struct SkeletonWarning { std::string code; std::string message;
                         std::optional<common::Rect> where; };
struct SkeletonResult { ScoreMeta meta; std::vector<MeasureCrop> measures;
                        std::vector<SkeletonWarning> warnings; };
struct SkeletonOptions { bool enable_ai_review{false}; int max_pages{64};
                         int max_measures{4096}; };
```

约定：`MeasureCrop` 各存一份相对线位（M3 不回查 meta）；多小节只记 `multi_rest_count`，
不复制裁片；首格 `header_clipped=true`；坐标全部是 purified-page 坐标。

## 4. 文件与子模块

```text
include/aiaomr/skeleton/api.hpp
src/skeleton/{skeleton,config,preprocess,system,measure_split,marks,meta,
              printed_chain,crop,evidence/dump}.{cpp,hpp}
configs/skeleton.toml
src/skeleton/tests/{unit,api,fixtures}/
```

- `preprocess` 灰度/行run/deg/边界；`system` 五线+TAB 配对/系统带；`measure_split` 竖线/
  装饰线/multirest tick；`marks` 小节线/反复/ending/导航/xN/multirest；`meta` clef/key/time；
  `printed_chain` 印刷号五道闸；`crop` 框/header/坐标；`evidence` dump+review。

## 5. 算法（P 类）

### 5.1 记号检出范围

| 级别 | 记号 | M2 处理 |
|---|---|---|
| P0 必检 | 谱号/调号/拍号及中途变化；印刷小节号；单/双/终止小节线；反复起止/双向；多小节休止计数；ending/volta | 进 `ScoreMeta`/`MeasureCrop`；P 3 单元作为结构硬门 |
| P1 应检 | Segno/Coda/Fine/D.C./D.S./To Coda；`xN` 反复次数；simile；8va/8vb | 检出即记录；无把握只 warning，不硬猜 |
| P2 可选 | rehearsal mark、tempo/文字、tuning/capo、指法/把位 | 只在置信时记录；M2 不作门 |
| 非 skeleton | 连音线/圆滑线/击勾滑/泛音/推弦/装饰音等音符级记号 | 归 M3 measure，skeleton 不读 |

所有标记带测量号/边框/confidence/原因；检测失败返回 warning，不阻塞整页。

S1 预处理：页灰度（mask 区域按白处理）；行 run/自适应阈值/等距；由五线组估 deg。
S2 系统：五线组（5 线等距 ±25%）、TAB 组（4–12 线、线距 >1.2×deg）、gap 2–20deg 配对；
短末行按自身墨迹宽判断，不用整页宽。单页无系统 → warning；全无 → 失败。
S3 小节切分：TAB 带内竖线贯穿覆盖 ≥75%；系统首尾装饰线间距 <0.45×中位小节宽时剔除外侧线；
多小节休止 tick 剔除。生成 `MeasureBox{index,printed=0,x0,x1}`，第一格含谱号区。
S3b 结构记号：小节线按线数/粗细/双线间距分类；反复起止看 `|:`/`:|`/`:|:` 的竖线簇+圆点；
ending/volta 看谱表上方水平括号+端点钩/`1.`/`2.`；导航记号用模板+位置带，置信低即 abstain；
`xN` 用小型数字模板；多小节计数用大字模板+printed 号差。结果写入 `barlines/repeat_counts/
endings/navigations/multi_rests`，同时进 dump 证据。
S4 全局信息：谱号（M2 只承诺 bass）、调号竖笔组、拍号数字对；换谱/换拍/换调按系统记录；
无把握 → Unknown/空 + warning；不读 BPM/作者/和弦。
S5 印刷号：位置带 0.35–3.0deg、小节线锚定 ≤0.5deg、0–9 模板+字号带、0.6–1.0deg、
多位数合并、链校验；**优先复用旧项目数字/计数模板**，按新 deg 缩放并做 holdout 校准；
旧模板覆盖不足时才补新样本，不因来源旧而排除；无可靠模板 → printed=0 + warning。
S6 结构：计数字形 + printed 号差 → `multi_rest_count`；只在“有计数字形且前后号可靠”时采用，
否则 1 + warning；重复/ending/navigation 只记录，M4 展开；链接冲突只 warning。
S7 裁片：网格框；y 取 system 带；系统首格 x0 提到 header 右侧；外扩 `crop_margin_deg`；
裁片超 `max_crop_px` 等比缩小并同步 deg + warning。
S8 失败语义：单系统无小节线 → warning 跳过；页无系统 → `no_system`；所有页失败 →
`E_SKELETON_FAILED`；输出确定性（同输入两跑 JSON/PNG 一致）。

## 6. Assessment 模块（本轮重点）

### 6.1 运行方式

- CLI S0 后支持 `--until skeleton`；recognition → purify → skeleton；事件 `skeleton.started/
  done/fallback`，`--dump` 写 `<out>/dump/skeleton/{skeleton.json, page_XXX.systems.png,
  measure_XXX.crop.png}`。
- `run_assessment.py` 增加 `--until skeleton`（默认 purify 兼容）；P 跑 `--until skeleton`；
  **V 默认即系统带拼接**（评估不加 flag），`--stitch-gaps` 仅作为显式覆盖保留。
- 前置：purify 把系统带拼接设为 V 默认（S0 前完成；不改 skeleton API）。
- 输出仍用临时 dump（`build/tmp`/`AIAOMR_ASSESS_TMPDIR`）+ `assessment/review/<ts>/`
  持久 review；评审图平铺，不建 stage 子目录。

### 6.2 Truth 与 expected

- P 的 truth 是 `truth/<id>.gp5`；Python harness 用 PyGuitarPro 读真实小节数（102/65/38）、
  repeat 起止/alternate endings 等结构位；不新增 C++ truth 读取。
  **口径更正（2026-11-17 实测）**：`measure_count` 比较的是 `sum(multi_rest_count)`（展开后小节数），
  显示格数由空小节段压缩；`old_man_and_sea` 的输入图是整曲 138 小节长图，而 gp5 只转录了前 38 小节，
  因此该单元 truth 只覆盖印刷 1–38（17 显示格、sum=38），硬门按 `truth_scope` 限定；详见
  [20261117skeleton_s2_targets.md](20261117skeleton_s2_targets.md)。
- `assessment/P/<instrument>/<id>/expected/skeleton.json`（硬门）：只存语义结构——每页 system 数、每系统
  measure 格数、printed 序列、P0 marks、`sum(multi_rest_count)`；不存像素框。
- `expected/skeleton_layout.json`（诊断，不进硬门）：band/线位/框，用于 review diff；等几何
  稳定后再考虑升级为硬门。
- GP5 不编码的 navigation/simile/8va 不伪造 truth；expected 标 `null/unknown`，只作 review。
- hanabi：truth 107；所有小节都在图里（多小节休止格自身就是图），expected 记录每个显示格
  的 printed/`multi_rest_count` 与 source id；`sum(multi_rest_count)=107` 是硬门目标。

### 6.3 指标与门

| 指标 | 定义 | M2 处理 |
|---|---|---|
| `measure_count` | `sum(multi_rest_count)` vs GP5 小节数 | P 3 单元硬门 |
| `system_count` | `meta.systems.size()` | 与 expected 对比；P 记录 |
| `structure_f1` | P0 marks（barline/repeat/ending/multirest）逐项匹配 | P 3 单元硬门 |
| `navigation_recall` | P1 导航记号命中/expected | 记录，不硬门 |
| `mark_false_positive` | 无 expected 支持的 P1/P2 标记数 | 记录；高则 warning |
| `clef_key_time_ok` | 首系统+变化点 vs expected | P 硬门 |
| `printed_coverage/chain` | 有号格比例/链冲突 | 记录，不硬门 |
| `multirest_exact` | 计数与 expected/号差一致 | P 硬门；无把握 warning |
| `crop_ok` | 裁片非空、box 合法、header_clipped | P 硬门 |
| `deterministic` | 两跑 skeleton.json/crop hash 一致 | 硬门 |
| `fatal_free` | 无 `E_SKELETON_FAILED`/崩溃 | 硬门 |

- P：3/3 过 measure_count + structure_f1 + clef_key_time + multirest + crop + deterministic +
  fatal_free；printed/system 记录。
- hanabi（V）：`sum(multi_rest_count)` vs 107 为**硬门**，同时检查 P0 marks/printed 链/裁片；
  多小节格必须能由计数字形+printed 号差展开到 107；检测不到就是 skeleton 失败/警告，不后置。
- yuai/stay_with_me：dev-only，skeleton smoke（页/系统/裁片非空、review 可看），不进准确率门。

### 6.4 检查与报告

- 扩展 `check_unit`：skeleton dump/schema、measure 数、裁片非空、P0/P1 指标、expected diff。
- 报告单元增加 `skeleton:{pages,systems,measures,printed_coverage,marks,checks,expected_path}`；
  `report.md` 增加 skeleton 列；失败项列 `unit+metric+actual/expected`。
- 退出码：0 全部门 pass；1 有失败；2 工具/数据错误；3 参数错误。

### 6.5 Review 呈现计划（平铺，无 stage 子目录）

每个单元目录 `<review_root>/<class>/<song>/`：

| 文件 | 呈现 |
|---|---|
| `page_XXX.systems.png` | 页面总图：系统带（绿）、小节框（蓝）、header（橙）、barline/repeat（红）、ending（紫）、nav（青）、multirest（黄）、warning（红虚线）、legend |
| `page_XXX.measures.png` | 小节视图：index/printed/barline/header/multirest |
| `measure_XXX.crop.png` + `.overlay.png` | 原始裁片；叠加五线/TAB 线、printed 锚点、marks、裁切边界 |
| `systems_contact.png` + `measures_contact.png` | 全曲系统条带；小节缩略网格（`Mxx/#printed`+mark 图标，限制列数/高度） |
| `annotations.skeleton.json` | 全部 overlay 的机器可读记录：rect/label/confidence/reason，排序确定 |
| `skeleton_review.md` | 本单元计数、expected vs actual、P0/P1 marks、warnings、人工检查清单、链接 |

- 图例颜色固定并写入 `manual_review_spec`；顺序：page overlay → contact sheet → crop/警告区域。
- `report.json/md` 在 review 根汇总：pass/fail、指标、缺失/多出 marks、review 路径；不输出
  mask/before-after/整页重复/AI 建议/stage 子目录。
- V：overlay 画 purify seam 与 source frame id；hanabi 标每个多小节格的计数与展开后小节，
  107 由这些格展开得到。

### 6.6 Assessment 任务

- A1 truth loader（PyGuitarPro 小节/结构位；缓存 run 内）。
- A2 skeleton check（指标/门/expected diff）。
- A3 `run_assessment --until skeleton`；V 默认系统带拼接。
- A4 expected `skeleton.json` 首次冻结（P 3 单元人工确认）。
- A5 report/review 扩展、`report.md`、失败详情。
- A6 review 渲染（page/contact/crop/annotations/skeleton_review.md）。
- A7 回归：P 3/3；hanabi 报告；yuai/stay smoke；ctest 全绿。

## 7. 分阶段任务（无时间估计）

| 阶段 | 交付 | 依赖/验收 |
|---|---|---|
| S0 | API 契约/`configs/skeleton.toml`/CLI `--until skeleton` 骨架 | 编译；未实现时错误可读 |
| S1 | preprocess + staff/TAB 线组 | 合成页/真实 P 页；线位误差 ≤1px |
| S2 | system 配对 + measure_split | 旧 system/bars 失败模式；假格=0 |
| S3 | meta + P0 marks + P1 marks（navigation/xN/simile/8va 只记录） | P 首页 expected；无把握 warning |
| S4 | printed_chain + 旧模板复用/holdout 校准 | 合成 0–9/多位数；P 页覆盖；不产假号 |
| S5 | crop + 线位相对坐标 + header 裁除 | M3 接口可消费；裁片非空 |
| S6 | multirest/结构记录 + warning | 不猜；sum(count) 可对账 |
| S7 | dump/review | 平铺文件；人眼可复核 |
| S8 | assessment `--until skeleton` + 指标/expected | P 3/3；hanabi 107 硬门；yuai/stay smoke |
| S9 | 文档/性能/回归 | ctest；README/spec 更新 |

## 8. 测试

合成页工厂（五线/TAB、小节线、反复/volta/nav、数字、拍号/调号、缺线/短末行）；P 真实
fixture 从 `assessment/` 读取；旧失败模式用例翻译为 Catch2；API 契约/abstain/dump 确定性/
裁片边界；assessment P 3 单元 measure_count、hanabi 报告、yuai/stay smoke；禁止真实 AI/网络。

## 9. 风险

| 风险 | 对策 |
|---|---|
| 旧模板尺度/字体漂移 | 按 deg 归一化 + holdout 校准；不足再补样本 |
| 反复/装饰线产生假小节 | 旧 bars 四类剔除；假格=0 门 |
| 印刷号/记号误检 | 旧模板 + 置信/原因码；无把握 printed=0/abstain |
| multirest 与 truth 口径不同 | 只记录 count；M4 展开；报告写口径 |
| V 拼页仍有 UI/缺段 | skeleton 只对 purify 页负责；hanabi 全曲门 blocked |
| 裁片缩放/性能 | 记录 crop_scaled；页面灰度一次；P 单页 ≤1s |

