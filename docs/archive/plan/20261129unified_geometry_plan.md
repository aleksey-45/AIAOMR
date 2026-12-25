# V/P 统一几何方案（Phase 0：过拟合盘点 + 规格 + parity 计划）

状态：Phase 0（只读盘点，未改代码）。范围：`src/skeleton/**`、`src/measure/**`（staff/TAB）、`configs/skeleton.toml`、`configs/measure.toml`。
目标：停止“每加一首 V 就修一个特判”，把 P（清晰扫描/截图）与 V（视频截图）收敛为**同一套几何判定 + 成像域参数**。

---

## 0. 结论摘要

- 当前 V/P 差异被实现成了**两套阈值、两套模板、两套判据分支**，而不是“同一几何、不同成像参数”。最典型：
  - 印刷号：`[skeleton.video]` 一整套 V 专用尺度（字号带/合并/锚定/拆字/局部灰度），加 V 软模板（仅 digit 1）、`4→1` 形状特判、V 专用预滤。
  - TAB 字形：P 三曲 truth 反推软模板 + hanabi truth 反推软模板，两套分开（**标定集=评测集**）。
  - 多小节休止粗条：P 与 V 两套 coverage/run/thickness 门。
  - 页面结构：V 独有的 row-mode 行兜底、跨页按印刷号排序、视频 UI 竖线伪小节合并。
- 近几轮为个案加的 rescue（da_shi cell18/96/127/128、cell25/52/53、TAB 线恢复、multi-rest 收紧）多数是**在错误层打补丁**：几何阈值以语料分数（NCC/WZNCC 绝对值）或 px 绝对值表达，换曲/换分辨率即失效。
- Phase 0 建议：先建立“成像域参数”与“符号几何规格”两层模型（§2、§3），再按 §5 分阶段删除/合并；Phase 1 只做**低风险合并**（两套阈值合并为一套 + 参数化），并用 gallery P 逐字节基线与 V 冻结基线守住回归。

---

## 1. 过拟合点全量盘点

风险等级：H=换曲/换分辨率高概率复发；M=有复发可能；L=合理但可归一化。
“归一化方案”列给出目标单位：deg=五线间距；spacing=TAB 弦距；ratio=字形/线宽比；img=成像域参数。

### 1.1 skeleton：V-only 分支 / 特判

| # | 位置 | 当前作用 | 风险 | 为何过拟合 | 归一化/处置 |
|---|---|---|---|---|---|
| S1 | `src/skeleton/api.cpp:578-596`、`710-782` | `video_scale` 时把“窄伪格（≤3.0deg）+ 边界彩色 UI 竖线 + 格内无字形墨”并回相邻小节 | H | 判断依赖 px 常量与固定色度阈值（见 S2），且只有 V 路径调用；P/S 不经过 | 把“UI 竖线/播放头”识别上移到 purify（输出 UI mask/provenance），skeleton 只处理“已知非墨线”；若保留，阈值改 deg 且色度阈值由页面 UI 颜色统计得出（img） |
| S2 | `src/skeleton/api.cpp:624-632` | UI 伪小节常量：宽 ≤3deg、白/彩色比 0.5、字形墨比 0.01、边界搜索 ±2px、排除线行 ±3px、chroma 60/40、luma 170/110 | H | 全部 px/固定灰度常量，绑定 bilibili 进度线样式 | 移入 purify 的 UI 检测；色度/亮度阈值用页面内 UI 色聚类（img），px 搜索窗改 0.1deg |
| S3 | `src/skeleton/api.cpp:997-1102` | `recover_uncovered_rows`：在未被 system 覆盖的空档里容错补回整行，仅在 `page.system_origins` 非空（行模式跨帧合并页）时跑 | M | 依赖 purify 拼接证据的补丁；根因是 purify 打包/线组检测失败 | 根因修在 purify：行模式页必须输出完整 system 列表；本函数降级为 debug 开关，最终删除 |
| S4 | `src/skeleton/api.cpp:1130-1131`、`1194-1256` | `sort_systems = options.video_scale`：V 跨页收集全部行、按行首印刷号排序后再处理；P/S 按页顺序 | H | 页面顺序本应由 purify 的 system provenance/滚动顺序决定；用“读出来的印刷号”当排序 key 会把误读放大成结构错误 | purify 提供可靠 system 顺序（origins+排序）；skeleton 不再按内容排序；`filter_system_plan_keys`（下条）随之删除 |
| S5 | `configs/skeleton.toml:140-142`、`src/skeleton/system/printed_chain_check.cpp` | V 排序 key 合理性过滤：key > 中位数×4 丢弃；相邻跳变 > 中位跳变×6 记 warning | M | 为“印刷号误读导致行乱序”打的补丁，阈值是经验倍数 | 随 S4 删除；印刷号误读应作为 warning/abstain，不参与结构排序 |
| S6 | `src/skeleton/meta/meta.cpp:50-58` | V 的 header 回退带：`band_pad=max(0.35,1.2)deg`、`window=max(?,13.0)deg` | M | 固定 1.2/13.0deg 是视频模糊下的经验值；P 用另一套 | 统一用“谱表带 + 字形带”几何：pad=0.5deg、window=0.8×（本行谱线宽/内容宽度）；模糊只影响阈值高低，由 img 参数缩放 |
| S7 | `src/skeleton/meta/meta.cpp:78-80` | V 谱号高度门 ×0.88 | M | 视频压缩把谱号压到 3.29deg，硬编码 12% 放宽 | 改为“谱号高/谱表高”比例门（P/V 实测同分布），不按类给系数 |
| S8 | `src/skeleton/meta/meta.cpp:150-156` | V 谱号两点糊成一块：高度 ≤1.8× dot_max 时按两点计（weight=2） | M | 视频糊点特判；P 两点正常 | 用“面积/高宽比”判断“点对合并”而非类分支；对 P/V 同一判据 |
| S9 | `src/skeleton/meta/meta.cpp:93-96` 等 | 谱号列段宽度硬上限 `width_deg > 5.5`（字面量） | M | 魔法数、未配置化 | 改为题面表宽/deg 比例（如 ≤0.35×谱表宽） |
| S10 | `src/skeleton/meta/measure_signatures.cpp:153-161` | V 首格“拍号读不出时按结构组件再裁一次” | M | 视频粘连/模糊导致读数不过闸的补丁；P 不跑 | 拍号读取整体改为“结构优先 + 读数兜底”，两类同路径；仅保留 img（模糊→模板多尺度） |
| S11 | `src/skeleton/system/lines.cpp:163-176` | TAB 线恢复：`kRecoveryMinCoverage=0.55` 常量，宽扫灰度行补 4/5/6 连 TAB 组 | H | 为 da_shi 行模式页 10 个 cell 的 TAB 覆盖不足打的补丁；0.55 是绝对覆盖率 | 线覆盖率阈值改为“相对本页线行覆盖率分布”的自适应分位（如 ≥0.55×median 正常线覆盖），P/V 同公式；恢复逻辑保留但参数归一化 |
| S12 | `src/skeleton/system/printed_count.cpp:204-230` | 多小节粗条：V 用 coverage 0.40/run 0.30/thickness 0.35deg，P 用 0.50/0.50/0.20deg | H | 同一语义（粗条明显厚于谱线光栅）给了两套绝对值；M18 谱线光栅 0.20deg 骗过旧门后只把 V 门调高 | 统一为“粗条厚度 ≥ 3×本系统谱线光栅厚度（用实测线厚 px→deg）且 ≥1.5×字形笔画厚”，coverage/run 用同一套（0.45/0.45）；删除 video 组 |
| S13 | `src/skeleton/system/printed_count.cpp:53-107`、`kVideoCountSoftHex` | 计数大字 V 软模板（digit 1，hanabi 反推） | M | 每类/每曲补一个模板，标定集=评测集 | 用运行时可生成的多尺度/多笔画粗细模板渲染（见 §3.2），不为某数字/某曲加样本 |
| S14 | `src/skeleton/system/printed_number.cpp:47-95` | `fix_video_four_as_one`：V 下把“像 4”的窄字形改判 1 | H | 针对 da_shi 行模式页“21→24”的一次性规则 | 给 digit 1 建立正确模板 + 模板多尺度匹配；删除形状特判（P/V 同判据） |
| S15 | `src/skeleton/system/printed_number.cpp:128-132`、`179` | V 下先按 `scale.glyph_min_h_deg` 预滤；V 的 digit margin=0 | M | V 专用字号带 + V 不要求第一名分差 | 模板归一化后字号带统一为“数字高/谱线距 ∈ [0.35,2.2]”；margin 统一（如 0.03），不再按类置 0 |
| S16 | `src/skeleton/config.cpp:339-401`、`configs/skeleton.toml:166-198` | `[skeleton.video]` 21 个 V 专用键（字号带/合并间隙/锚定/局部灰度/拆字/计数粗条） | H | 两套参数表长期漂移；新增 V 曲时逐曲调参 | 合并为单表 `[skeleton.printed]` + `[skeleton.count]`；只保留“局部对比度阈值”这一成像域参数（由页面暗墨对比度估计，img） |
| S17 | `src/skeleton/system/printed_number.cpp:513-537`、`printed_chain.hpp:51-74` | `NumberScale` 按 `video_scale` 二选一填充（band/height/accept/merge/anchor/local_cut/split…） | H | 类分支进入核心读数逻辑 | 改为 `NumberScale` 由单一配置 + `ImagingParams{blur_px, contrast, line_thickness_deg}` 推导；删除 bool 分支 |
| S18 | `src/skeleton/system/printed_number.cpp:128`、`printed_count.cpp:156-157`、`197` | 注释/规则：V 才允许 digit 1、V 才走字号预滤/特殊 accept | M | “P 不会出现 1 开头计数”等语料假设 | 几何判据不假设语料出现集；digit 1 作为常规模板存在 |

### 1.2 skeleton：px / 绝对尺寸阈值（非 V 专用但会随分辨率失效）

| # | 位置 | 作用 | 归一化建议 |
|---|---|---|---|
| S19 | `configs/skeleton.toml:112-126`、`config.cpp:122-125,142-157,202-218,323-337` | `bar_cluster_gap_px`、`min_measure_width_px`、`max_crop_px`、`header_left_run_min_px`、`line_row_pad_px`、`mark_*_merge_px`、`count_bottom_clear_px`、`count_bar_row_pad_px`、`count_line_row_pad_px` | 凡 >3px 的改 deg（乘 system.deg）；≤3px 的保留 px 但注明是“抗锯齿/线宽余量”，并由 img.line_thickness_px 缩放 |
| S20 | `src/skeleton/api.cpp:400-520` | `polish_system_lines` ±2px 精修（注释称契约几何口径） | 可保留：这是“把线位拉回整数像素”，不是符号判据；但文档化并纳入 img 参数 |
| S21 | `src/skeleton/measure_split/measure_split.cpp:153-154` | 1px 细竖线丢弃（“真实小节线约 0.1deg 宽”） | 改“宽度 ≥ 0.5×本页典型小节线宽（deg）”相对判据，避免 4K/720p 差异 |
| S22 | `src/skeleton/crop/crop.cpp:192` | 装饰裁剪后“再吃 2px” | 保留（线宽余量），由 img.line_thickness 缩放 |
| S23 | `src/skeleton/meta/meta.cpp:232`、`measure_signatures.cpp:54-63` | header 窗口像素数、`line_row_pad_px`（默认 1） | pad 保留 px（线宽余量）；窗口统一 deg |

### 1.3 measure/tab：V-only 与语料反推模板

| # | 位置 | 当前作用 | 风险 | 处置 |
|---|---|---|---|---|
| M1 | `src/measure/tab/tab_glyph_templates.cpp:30-66` | P 软模板：来源 = `assessment/P/bass/{kletka,night_dancer,old_man_and_sea}` 的 **truth 反推字形标签**（每数字 3 个 k-means 变体） | H | 模板是“truth 拟合”的，换曲/换字体即偏；改为运行时可生成的多尺度/多粗细字形渲染模板（§3.2），truth 只用于验证 |
| M2 | `src/measure/tab/tab_glyph_templates.cpp:67-98` | V 软模板：来源 = `assessment/V/bass/hanabi` truth 反推，**标定集=评测集**（注释自认，无独立 V holdout） | H | 同 M1；删除 V 专用软模板，改为通用模板 + img（笔画粗细/模糊）变换 |
| M3 | `src/measure/tab/tab_glyphs.cpp:233-300`、`tab_glyphs.hpp:5,33` | `GlyphClassifier(video_scale)` 追加 V 软模板 + 64px 腐蚀 thin 模板 | M | 模板库按类分裂；统一模板库，thin/thick 由运行时形态学生成（已有 64px 腐蚀能力，改为对通用模板生成） |
| M4 | `configs/measure.toml:40-46`、`src/measure/config.cpp:111-121`、`tab_digits.cpp:239-282`、`tab_shapes.cpp:17-27` | V 专用数字块宽/高、括号高/宽/高带 | M | 改为“块高/弦距、块宽/字形高”比例；括号用“高/数字高、宽/数字高”比例，一套参数 |
| M5 | `src/measure/tab/tab_digits.cpp:14-17` | 注释承认“P 页 TAB 弦距 30/35/53px、V/hanabi 26px”，但阈值设计尽量用弦距 | L | 已是正确方向；补充“弦距估计置信度”与异常回退（若弦距 < 1.2×deg 或 > 2.2×deg 判异常） |

### 1.4 measure/staff：rescue 与语料分数阈值

| # | 位置 | 当前作用 | 风险 | 处置 |
|---|---|---|---|---|
| H1 | `src/measure/staff/head_scan.cpp:36-59` | WZNCC 门：`kSolidHeadWzMin=0.68`、`kWholeNoteWzMin=0.52`；注释标定区间来自 da_shi/gallery/hanabi 具体 cell 分数 | H | 分数绝对值与语料绑定；改为“同一模板族的形状残差归一化”（interior ink/ring white/hole ratio 等几何量），WZNCC 只做辅助证据 |
| H2 | `src/measure/staff/head_scan.cpp:46-50` | raw NCC 回退救援（`kSolidRescueNccMin=0.58`、`kSolidInteriorInkMin=0.85`）+ 与 WZNCC 并集 | H | 两套救援并集（cell96 回退教训）；统一成单一评审函数（模板分+几何证据），删除并集 |
| H3 | `src/measure/staff/head_scan.cpp:52-59`、`620-650` | 空心头救援：`kHollowRescueMinMeasuredAspect=1.2–2.6`（为 gallery cell7 假阳加的）、coverage/circularity/centroid 门 | M | 这些是“字形形状比”，方向正确；保留但移入模板族统一判据，不写具体 cell |
| H4 | `src/measure/staff/head_scan.cpp:229-275` | `refine_off_staff_solid_head`：±10px 搜索“椭圆内部墨≥0.80+外圈白≥0.45” | H | 为 da_shi printed137 列加的；实测该列无印刷符头（只有符干+梁），当前语料无正例→**死代码**；删除或改为“线外外推容差”通用规则（不搜索） |
| H5 | `src/measure/staff/head_scan.cpp:455-500`、`include/aiaomr/measure/api.hpp` NoteHeads `off_staff_*` | 谱线外放行：离谱外线 ≤2.5deg、证据≥0.78、容差 0.55deg | M | 方向可保留（合法加线音），但证据量应统一为几何比；删除 blob 搜索后只保留网格外推容差 |
| H6 | `src/measure/staff/rest_template_match.cpp:14-15`、`250-266` | 休止救援 `kRestRescueWzMin=0.82` + coverage/precision 兜底；注释“校准后调低” | M | 分数阈值与语料绑定；改为“覆盖率/精确率 + 形状权重”几何判据，WZNCC 仅辅助 |
| H7 | `src/measure/staff/staff_symbols.cpp:178-195` | `score_split_no_blank` 兜底：无 staff/tab 子图时按 `tab_lines` 从整格切 staff 带 | H | 根因是 skeleton 裁片契约（V row-mode 没给子图，da_shi cell96/88/123）；应在 skeleton 保证 P/V 都输出 staff/tab 子裁片，然后删除兜底 |
| H8 | `src/measure/staff/staff_symbols.cpp:389-404` | off-staff 容差档位（0.55deg）+ 证据门 | M | 参数已进 API（内部默认）；建议改为“线外每 step 容差 0.25deg，上限 1.0deg”的通用外推模型 |
| H9 | `src/measure/staff/beam_scan.cpp:208`、`227-231` | `abs(dx)<1.5px`、`+2px`、`stem_width=max(2.0, …)` | H | 符干量化到 1px 时梁厚 ratio 门失效（V 雨爱 86/126 对）；改“符干宽 ≥ 0.08deg”与“梁厚 ≥1.5×实测线宽”，px 只做下限保护 |
| H10 | `src/measure/staff/stem_scan.cpp:95-99`、`198`、`227` | 符干漂移/贴附/宽上限 px（`drift_px`、`attach_px`、`width_max_px`） | M | 改 deg（如 drift ≤0.15deg、attach ≤0.25deg、width ≤0.35deg） |
| H11 | `src/measure/staff/staff_common.hpp:30-35`、`rest_candidates.cpp:136-182`、`rest_config.cpp:77-90` | 谱线行容差 `tol_px=1.0`、`max_thickness=3`、休止行间隙 `hook_row_gap_px`、`line_row_pad_px` | M | 线宽余量保留 px 但乘 img.line_thickness_scale；`hook_row_gap_px` 改 deg |
| H12 | `src/measure/tab/tab_slides.cpp:29`、`244-253` | Hough 下限 px（`min_length_px`、`max_gap_px`） | M | 改 spacing 单位（已部分用 deg），统一为“≥0.5×弦距” |
| H13 | `src/measure/staff/connector_scan.cpp:16-21`、`67` | tie/slur 去谱线/去符干外扩 1px、弧厚 1–3px@deg17 假设 | M | 外扩/厚度改 deg（0.05–0.2deg），按实测线厚缩放 |

### 1.5 测试/评估侧的语料绑定

| # | 位置 | 风险 | 处置 |
|---|---|---|---|
| T1 | `src/measure/tests/diagnostics/tab_assessment_test.cpp:36-143` | 用 `unit.video` 手动切 video_scale/clean_video_ui | 合理（成像域开关）；Phase 1 改为由 `ImagingParams` 推导，测试显式给参数 |
| T2 | `src/skeleton/tests/unit/printed_number_test.cpp:98-116`、`multirest_test.cpp:89-114` | 测试按 `video_scale=true/false` 覆盖两套逻辑 | 合并后改为“同一逻辑 + 不同 img 参数”的参数化用例 |
| T3 | `src/measure/tests/unit/test_head_scan_rescue.cpp` | 合成 fixture 覆盖 rescue；无真实 P/V parity 样本 | 补 §4 的 P/V 同符号 parity fixture |

---

## 2. 统一页面/符号几何规格（目标模型）

### 2.1 坐标与尺度

所有几何判定只允许三种单位：

1. **staff deg**：`deg = median(staff_lines[i+1]-staff_lines[i])`（skeleton 已有）。
2. **TAB spacing**：`spacing = median(tab_lines[i+1]-tab_lines[i])`（measure 已有）。
3. **无量纲 ratio**：符号尺寸/字形高、线宽/deg、面积/deg²。

禁止：直接用 px 表达“符号尺寸/位置/厚度”；px 只允许两类例外：
- 抗锯齿/线宽余量（≤3px，且乘 `img.line_thickness_scale`）；
- 整数网格取整（线位精修）。

### 2.2 成像域参数（P/V 唯一允许的差异）

每页/每系统估计一次，进入 `ImagingParams`（新内部结构，不进 public API）：

```
struct ImagingParams {
  double deg;                  // 谱线间距（px）
  double tab_spacing;          // TAB 弦距（px）
  double line_thickness_deg;   // 谱线光栅厚度（px→deg；P≈0.05–0.10，V≈0.15–0.20）
  double stroke_thickness_deg; // 符号笔画厚度（由字形统计）
  double blur_px;              // 边缘过渡宽度（梯度估计）
  double contrast;             // 墨/纸对比（0–1）
  double ui_mask_coverage;     // 页面中 UI 叠色/播放头比例（purify 提供）
  bool   local_contrast_cut;   // 是否用局部阈值（浅灰数字）
}
```

允许按类（P/V）不同的仅有：
- 是否启用 UI mask / local contrast cut（由 purify 的成像证据决定，而不是 `--class` 标签）；
- 模板渲染的笔画粗细/模糊核（由 `stroke_thickness_deg`、`blur_px` 生成）；
- 预处理（去 UI 色、局部二值化）。

**不允许**：两套阈值表、两套模板库、按语料/unit/cell 的条件分支。

### 2.3 符号几何规格（统一判据）

| 符号 | 规格（单位 deg/ratio） | 备注 |
|---|---|---|
| 实心符头 | 椭圆 (a,e)：a≈0.62–0.70deg，e≈0.785–0.807，角度 −35°；外形：内部墨 ≥0.85、外圈白 ≥0.5（附着时降权而非降门） | 模板仍多尺度匹配；几何比不随类变 |
| 空心符头 | 环内/外半轴比 0.55–0.58；墨环宽/高 1.2–2.6；洞圆度 ≥0.75、质心偏 ≤0.15deg | 现有值已是 ratio，保留 |
| 休止（4/8/16/32） | 模板归一化高 1.6–3.2deg、宽/高 0.4–1.2；coverage/precision 门固定；行/符干附着通过权重降权（WZNCC 权重 1/0.6/0.2） | 统一一套模板与权重 |
| 印刷号 | 数字高/deg ∈[0.35,2.2]，宽/高∈[0.12,0.90]，面积/deg²≥0.008；连接距离 ≤0.6deg、底边差 ≤0.15deg | P 实测 0.93–0.94，V 被模糊拉宽；用同一带 |
| 计数大字 | 高/deg ∈[0.7,3.2]；粗条厚 ≥3×`line_thickness_deg` 且 ≥1.5×`stroke_thickness_deg`；粗条覆盖率 ≥0.45、run ≥0.45、跨度内字形墨 ≤0.02 | 替换 P/V 两套粗条门 |
| 小节线/UI 竖线 | 真小节线宽 ≥0.5×本页线厚；UI 竖线由 purify UI mask 排除；伪格合并仅对“已确认 UI 竖线”生效 | 删除彩度 px 常量 |
| 谱号/拍号/调号 | 谱号高/谱表高 ∈[0.75,1.1]；点对面积/高比；拍号数字高/deg ∈[0.7,1.4]；窗口 = 内容宽/谱表宽比例 | 删除 ×0.88、1.8、5.5 等魔法数 |

### 2.4 页面几何

- 行顺序：由 purify 的 system provenance/滚动顺序决定；skeleton 不再用印刷号排序（印刷号只做校验 warning）。
- 行模式/跨帧合并：purify 输出完整 system 列表与 band；skeleton 不做空档补行。
- 裁片：每 system 必须输出 staff 子图、TAB 子图、staff_local_box、tab_lines（P/V 相同契约），measure/staff 不再做整格兜底切带。
- 行/格边界：barline 间距、measure 宽以 deg 表达；crop 内边距 0.5deg。

---

## 3. 统一实现方式（Phase 1–3 建议）

### 3.1 阈值表合并
- `[skeleton.video]` 与 `[skeleton.printed]/[skeleton.count]` 合并；保留 `NumberScale` 单表，字段全部 deg/ratio。
- `configs/measure.toml` 的 `video_*` 组并入 `[measure]` 单表；V 差异只保留 `local_contrast_cut`、`ui_mask` 两个 img 开关。
- 迁移期用“旧字段 → 新字段”映射，config_test 覆盖；删除未知键 warning。

### 3.2 字形模板统一（TAB 数字、印刷号、计数）
- 用 **一套字形轮廓**（现有 16×24 二值模板 + 通用字形渲染）在运行时生成多尺度（0.8–1.2×）、多笔画（形态学 thick/thin）、多模糊（高斯 sigma 0.5–1.5px）变体；
- 模板相似度用 **归一化形状距离**（如 soft 余弦 + 覆盖率/精确率），阈值固定（0.7/0.05 量级），不按类调；
- 删除 P/V 软模板数据（或仅保留 dev oracle 用于生成），消除“标定集=评测集”。

### 3.3 WZNCC / rescue 统一
- 保留加权 ZNCC 作为**唯一模板评审分**，权重图由模板几何生成（已有）；门限以形状比表达：
  - 实心：interior ink ≥0.85、ring white ≥0.45（附着时 0.30）；
  - 空心：hole ratio、circularity、centroid 几何门；
  - 休止：coverage/precision + 权重分。
- 删除 raw NCC 回退并集（H2）、off-staff blob 搜索（H4）、V 专用 4→1（S14）等一次性规则。
- 若某条 rescue 规则在 P 与 V 的真实裁片上都没有正例，则删除并在 plan 记录。

### 3.4 结构归属
- 印刷号/UI 线/行顺序 → purify + skeleton 契约；
- 符号几何/模板 → measure/staff（统一判据）；
- 计数/印刷号读数 → skeleton/printed（单表 + img）。

---

## 4. V/P parity 验证计划（可执行）

### 4.1 Fixture 集（真实裁片，不改画样本）
从现有 CLI dump 收集并纳入 `tests/fixtures/parity/`（PNG + JSON）：
- P：`assessment/P/bass/staff_gallery` 的 88 格；V：`assessment/V/bass/hanabi` 69 格 + `da_shi_sui_xiong_kou` 188 格（17 图）。
- 每符号类抽样：实心/空心符头、4/8/16/32 分休止、印刷号 0–9、计数大字 1–2 位、小节线、TAB 数字 0–9、括号。
- 每个 fixture 记录：`deg`、`tab_spacing`、`line_thickness_deg`、`stroke_thickness_deg`、`blur_px`、`contrast`、期望符号几何（中心/尺寸/line_index/ratio）。

### 4.2 Parity 测试（三步）
1. **同判据 invariant**：对同一符号类，P 与 V fixture 必须命中同一条判据分支（代码埋点 `decision_id` 输出），且几何量（尺寸/中心/比例）在容差内（±0.15deg / ±3%）。
2. **成像变换等价**：把 P fixture 施加“V 成像变换”（降采样到 V 分辨率、加 3–4px 线厚、sigma≈1px 模糊、降低对比），同一套判据结果应与原 P 一致（允许符号级 ±1 个漏检）；反向把 V 做“去模糊/细线化”恢复，应回到 P 结果。
3. **语料级 parity 指标**：对每首 P/V 曲目输出按符号类的 precision/recall/几何分布（中位/四分位），比较 P vs V 分布（KS 检验/中位比），任何“按类阈值才成立”的符号必须列为 parity gap；CI 在任一语料/阈值变更时运行。

### 4.3 回归门
- `gallery P`：skeleton/measure/staff/rests 逐字节不变（Phase 1 允许“仅诊断字段”差异，需列出）。
- `hanabi` 与 `da_shi`（17 图）：skeleton systems/measures、measure notes/rests、staff heads 相对冻结基线不退化；heads 允许 ±0.5%。
- `measure tests`/`skeleton tests` 全过；新增 parity 测试必须包含 P 与 V 各至少一个真实 fixture。

### 4.4 验收标准（Phase 1 可执行部分）
- `grep` 全仓：`src/skeleton`、`src/measure` 中除 `ImagingParams` 外不再出现 `video_scale` 条件分支（允许 CLI/测试传参）；
- `configs` 不再存在 `[skeleton.video]` 与 `[measure].video_*` 键；单表键数减少 ≥30%；
- 统一表下 P/V 语料回归门通过；
- parity 测试报告：每符号类 P/V 几何中位比 ∈[0.9,1.1]，无仅靠类阈值才通过的符号（若存在需附理由）。

---

## 5. 分阶段删除/合并方案

### Phase 1（低风险，1 次提交量级）
- S16/S17 + configs：合并 skeleton 印刷号/计数参数为单表；`NumberScale` 去 bool，改由 `ImagingParams` 填默认；
- M4：合并 measure TAB video_* 到单表（仍允许 local cut 开关）；
- S12：统一多小节粗条判据为“相对线厚/笔画厚”一套门（用现 config 值做初值，再校准）；
- H9/H10/H11：beam/stem/rest 的 px 阈值改 deg，保留 ≤3px 线宽余量；
- 回归：P gallery 逐字节、V 冻结基线、config_test。

### Phase 2（中风险）
- M1/M2/M3 + S13/S14/S15：统一字形模板（运行时变体），删除 P/V 软模板与 4→1 特判；digit 1 用通用模板；
- S6–S10：header 判据统一（几何比 + blur 参数），删除 ×0.88/1.8/13.0/5.5 魔法数；
- H1/H2/H6：rescue 统一为 WZNCC+几何门，删除 raw 回退并集；
- 回归 + parity 测试 1/2 步。

### Phase 3（结构层，需 lead 确认）
- S3/S4/S5：purify 输出可靠行顺序后，删除 skeleton 跨页排序与行兜底；
- S1/S2：UI 竖线 mask 上移 purify，删除 skeleton 伪小节合并；
- H7：skeleton 保证 staff/tab 子裁片契约后，删除 `score_split_no_blank` 兜底；
- H4/H5：删除 off-staff blob 搜索（无正例），保留通用外推容差；
- 全量 parity 报告 + 性能回归（rescue/搜索删除后应提速）。

---

## 6. 风险与回滚

| 风险 | 缓解 |
|---|---|
| 合并阈值导致 P/V 回归 | 每 Phase 保留旧表做 A/B dump 对比；P gallery 逐字节门，V 冻结基线 diff 报告 |
| 模板统一后细笔画/浅灰数字漏检 | 运行时变体 + 局部对比度阈值；保留 V 成像参数开关 |
| purify 行顺序改动影响 skeleton | 先在 purify 加 provenance 排序测试，skeleton 侧保留 fallback 开关一阶段 |
| 删除 rescue 后个案复发 | 每个删除项先确认无真实正例（dump 证据）；保留 warning/abstain 记录，不静默 |
| 配置键删除破坏外部 config | 迁移映射 + 旧键 fallback warning，一版后移除 |

---

## 7. 关键 10 个过拟合点（摘要，按风险排序）

1. TAB 字形 P/V 两套软模板（**truth 反推、标定=评测**）：`src/measure/tab/tab_glyph_templates.cpp:30-98`。
2. `[skeleton.video]` 整套印刷号/计数 V 专用参数表：`configs/skeleton.toml:166-198`、`src/skeleton/config.cpp:339-401`。
3. 印刷号 V 专用 rescue：局部灰度 cut + 粘连拆字 + `4→1` 形状特判 + V 软模板：`printed_number.cpp:47-95,128-132,179,513-537`、`printed_count.cpp:53-107`。
4. 多小节休止粗条 P/V 两套门（coverage/run/thickness）：`printed_count.cpp:204-230`。
5. skeleton 视频 UI 伪小节合并（px+固定色度常量）：`src/skeleton/api.cpp:578-782`。
6. V 行模式兜底 + 按印刷号跨页排序：`api.cpp:997-1102,1130-1131,1194-1256`、`configs/skeleton.toml:140-142`。
7. measure TAB video_* 尺寸带（块/括号）：`configs/measure.toml:40-46`、`tab_digits.cpp:239-282`、`tab_shapes.cpp:17-27`。
8. staff 符头/休止 rescue 的语料校准分数门（WZNCC 0.68/0.52/0.82、raw NCC 0.58、off-staff blob）：`head_scan.cpp:36-59,229-275,455-500`、`rest_template_match.cpp:14-15`。
9. staff `score_split_no_blank` 整格切带兜底（根因 skeleton 裁片契约）：`staff_symbols.cpp:178-195`。
10. 分散 px 阈值（beam/stem/tab_slides/skeleton config）：`beam_scan.cpp:208,227-231`、`stem_scan.cpp:95-99,198,227`、`tab_slides.cpp:29,244-253`、`configs/skeleton.toml:112-163`。

### 建议直接删除（Phase 2/3 候选）
- `video_bold_one_shape` / `fix_video_four_as_one`（S14）——用正确 digit 1 模板替代。
- `kVideoCountSoftHex` 与 V 软模板库（M2/S13）——用运行时多尺度模板。
- P truth 反推的 `kSoftDigitHex` 变体（M1）——保留为 dev oracle，不进运行链。
- `refine_off_staff_solid_head` blob 搜索（H4）——当前语料无正例，删除。
- raw NCC 回退并集（H2）——WZNCC 统一后删除。
- `[skeleton.video]` 组与 measure `video_*` 尺寸键（S16/M4）——合并后删除。
- V 排序 key 过滤（S5）——随 S4 删除。

---

## 8. M1 parity 实测（2026-11-29，只读 fixed dump）

工具：`tools/assessment/parity_report.py`（只读 `build/tmp/eval_fixed` 的 skeleton/staff/measure/audit JSON 与裁片 PNG）。
产物：
- JSON/MD：`build/tmp/parity_geometry/parity_geometry.{json,md}`
- 证据副本：`assessment/review/20261129parity/evidence/parity_geometry.{json,md}`
- 复现：`.venv/Scripts/python.exe tools/assessment/parity_report.py --out build/tmp/parity_geometry --evidence-root assessment/review/20261129parity/evidence --json`
- 可重复：连续两次运行 JSON/MD sha256 相同（工具输出 `json_sha256`/`md_sha256`）。

样本：P_scan = kletka（65 cells / 17 systems / 3 pages）；V_video = hanabi（69 / 13 / 2）；
V_row = da_shi_sui_xiong_kou 新 17 图（188 / 45 / 6，skeleton warnings 109）。

### 8.1 关键无量纲分布（p10 / p50 / p90）

| 指标 | P_scan | V_video | V_row |
|---|---|---|---|
| deg（px） | 17/17/17 | 17/17/17 | 20/21/21 |
| staff_spacing/deg | 1.0/1.0/1.0 | 1.0/1.0/1.0 | 0.976/0.976/1.0 |
| tab_spacing/deg | 1.47/1.47/1.53 | 1.47/1.53/1.53 | 1.38/1.43/1.50 |
| line_thickness_deg | 0.059/0.059/0.059 | 0.059/0.059/0.059 | 0.095/0.143/0.150 |
| tab_line_coverage | 0.76/1.0/1.0 | 0.83/1.0/1.0 | 0.86/1.0/1.0 |
| notehead_height_deg | 0.82/0.94/1.12 | 0.82/1.06/1.18 | 0.85/1.00/1.10 |
| notehead_width_deg | 1.18/1.18/1.24 | 1.18/1.24/1.24 | 1.14/1.20/1.29 |
| stem_width_px | 2/2/3 | 2/3/4 | 2/3/3 |
| stem_width/deg | 0.118/0.118/0.176 | 0.118/0.176/0.235 | 0.095/0.143/0.150 |
| printed_digit_height_deg* | 0.39/0.88/0.88 (n=118) | 0.29/0.71/0.88 (n=288) | 0.14/0.43/0.95 (n=25) |
| ui_ratio（audit mask） | 0.0067/0.0076/0.0091 | 0/0/0 | 0/0/0.0042 |
| symbol_mask_ratio | 0.053/0.056/0.063 | 0.029/0.040/0.061 | 0.038/0.068/0.093 |
| contrast | 0.84/0.93/0.97 | 0.84/0.90/0.93 | 0.88/0.93/0.95 |

\* printed_digit_height_deg 是从谱表上方条带连通块反推的代理量（含少量非数字噪声），V_row 只有 25 个样本，
说明 V_row 的印刷号链覆盖率明显低于 P/V_video（188 cells 仅 25 个代理样本），代理量不宜当严格字号真值。

### 8.2 同一绝对阈值的 P/V 通过率（当前代码阈值反算）

| 阈值项 | 来源 | P_scan | V_video | V_row | spread | 结论 |
|---|---|---|---|---|---|---|
| 粗条厚度 ≤0.20deg（P） | printed_count.cpp:228 | 1.00 | 1.00 | 1.00 | 0 | 通过率一致，但 P 线厚 0.059（余量 3.4×）、V_row 0.143（余量 1.4×），V 再糊一点就会翻 |
| 粗条厚度 ≤0.35deg（V） | printed_count.cpp:227 | 1.00 | 1.00 | 1.00 | 0 | 同上；两套门语义重复 |
| TAB 线 coverage ≥0.85 | lines.cpp:163-166 | 0.825 | 0.868 | 0.908 | 0.083 | 一致（P 反而最低） |
| TAB 线 coverage ≥0.55（恢复） | lines.cpp:176 | 1.00 | 0.994 | 1.00 | 0.006 | 一致但阈值远离分布（p10≥0.76） |
| 印刷号字号 P 带 [0.35,2.60]deg | skeleton.toml:128-129 | 0.924 | 0.885 | 0.600 | 0.324 | **不一致（V_row 明显更低）** |
| 印刷号字号 V 带 [0.80,1.70]deg | skeleton.toml:169-170 | 0.788 | 0.455 | 0.160 | 0.628 | **严重不一致**；P 数字若按 V 预滤会被大量丢掉 |
| 符干宽 ≤2px | beam_scan.cpp:229-231 | 0.758 | 0.261 | 0.393 | 0.498 | **px 阈值语义不一致**；V 量化到 2–4px |
| ui_ratio ≤0.02 | audit（观测门） | 1.00 | 1.00 | 0.989 | 0.011 | 一致（P 的 ui mask 反而高于 V） |

### 8.3 parity 断言结果

| 断言 | P vs V_video | P vs V_row |
|---|---|---|
| staff_spacing/deg 与 1 的绝对差 ≤0.05 | PASS | PASS |
| tab_spacing/deg 中位比 ∈[0.9,1.1] | PASS（1.04） | PASS（0.97） |
| line_thickness_deg 绝对差 ≤0.10deg | PASS（0.00） | PASS（0.084） |
| notehead_height_deg 中位比 ∈[0.9,1.1] | **FAIL（1.125）** | PASS（1.063） |
| printed_digit_height_deg 中位比 ∈[0.75,1.25] | PASS（0.80） | **FAIL（0.486，代理量/链覆盖率问题）** |

### 8.4 最小 ImagingParams 字段集（观测 p50）

| 字段 | 单位 | 来源 | P_scan | V_video | V_row |
|---|---|---|---|---|---|
| deg | px | skeleton.systems[].deg | 17 | 17 | 21 |
| staff_spacing_px | px | staff 行间距 | 17 | 17 | 20.5 |
| tab_spacing_px | px | tab 行间距 / (tab_spacing·deg) | 25 | 26 | 30 |
| line_thickness_deg | deg | staff.png 厚线簇 / deg | 0.059 | 0.059 | 0.143 |
| stroke_thickness_deg | deg | stem 框宽 px / deg | 0.118 | 0.176 | 0.143 |
| blur_proxy | ratio | staff.png 线行中间灰度占比 | 0.86 | 0.94 | 0.002*（V_row 线行检测失败，代理量需换定义） |
| contrast | ratio | (paper_p90−ink_p10)/255 | 0.93 | 0.90 | 0.93 |
| ui_ratio | ratio | audit.mask_coverage.ui | 0.0076 | 0 | 0 |
| symbol_mask_ratio | ratio | audit.mask_coverage.symbol | 0.056 | 0.040 | 0.068 |

结论：**deg/staff_spacing/tab_spacing/contrast 已可直接作为 ImagingParams**；line_thickness_deg 与
stroke_thickness_deg 是 P/V 差异的主因（2.4× / 1.5×）；ui_ratio 不能再用 video_scale 标签区分
（本 dump 里 P 反而更高，说明 audit 的 UI mask 在 P 上有误报，需先修 mask 再谈归一化）；
blur_proxy 定义对 V_row 失效，需改用边缘梯度/线行覆盖率。

### 8.5 优先改造点（3–5 个，按证据强度）

| # | 位置 | 当前绝对阈值 | 建议归一化量 | 风险 |
|---|---|---|---|---|
| P1 | `src/skeleton/system/printed_number.cpp:128-132` + `configs/skeleton.toml:169-170` | V 预滤字号带 0.80–1.70deg（P 0.35–2.60deg） | `printed_digit_height_deg`；去掉 V 预滤，改用统一的“数字高/deg + 面积/长宽比”几何闸；V_row 印刷号链覆盖率问题另修（本 dump 188 cells 仅 25 个代理样本） | 中：去掉预滤后 1×6px 噪点会并入 token，需保留面积/连通域闸并做 P/V 回归 |
| P2 | `src/skeleton/system/printed_count.cpp:225-228` | 粗条厚 P 0.20 / V 0.35deg | `line_thickness_deg`（P 0.059、V_row 0.143）→ 改为“粗条厚 ≥3×实测线厚”单门；两套表合并 | 中：V_row 需 ≥0.43deg，真实粗条约 0.6deg 仍可过，但要 dump 复核；P 需保留 0.18deg 下限防 raster |
| P3 | `src/measure/staff/beam_scan.cpp:208,227-231` | `abs(dx)<1.5px`、`stem_width=max(2.0,…) px`、梁厚 ratio 以 px 为基准 | `stem_width_over_deg`（P 0.118、V_video 0.176、V_row 0.143）→ 改 0.08–0.15deg 挡位；px 只做 1px 下限保护 | 中：1px 量化导致 ±0.05deg 抖动，需保留 1px 下限 |
| P4 | `src/measure/staff/head_templates.*` + `head_scan.cpp:36-59` | 模板 a/e 族固定、WZNCC 0.68/0.52 语料校准门 | `notehead_height/width_deg` + 内部墨/环白几何比；notehead 高度 P vs V_video 中位比 1.125（V 偏大 12.5%，bbox 受线厚影响） | 中高：WZNCC 替换为几何比需要 P gallery 逐字节 + V 冻结基线回归 |
| P5 | `src/skeleton/api.cpp:591-782`（video_scale UI 伪小节合并） | px/彩度常量 + video_scale 条件 | `ui_ratio` + purify UI mask；本 dump 显示 P 的 ui mask 反而更高（0.0076 vs 0），说明当前 UI 判定与类无关，应删掉 video_scale 分支、改由 purify 提供 UI mask | 中：删分支影响 V 伪小节合并，需 kletka/hanabi/da_shi 三组 dump 回归 |

### 8.6 限制

- 印刷号字号是代理量（谱表上方连通块），只用于 P/V 趋势对比，不可当绝对真值；V_row 代理样本少本身是印刷号链覆盖问题的证据。
- blur_proxy 对 V_row 失效（line 行检测不到足够厚线簇），需换成边缘梯度/线行覆盖率。
- eval_fixed 每组只有 1 首曲子（P_scan/V_video/V_row 各一），parity 断言用于**组间中位对比**，不代表全语料分布；后续可加更多 P/V dump 扩样本。
- 工具只读 dump；不改变检测/配置；未 git commit。

## 9. M2 落地（2026-11-29，3 项低风险归一化）

### 9.1 改动

1. **印刷号字号带 P/V 共用**（`src/skeleton/system/printed_number.cpp`）
   - 删除 `tokens_from_glyphs` 里的 `video_scale` 专用字号预滤（原 V 带 0.80–1.70deg 直接丢候选）。
   - `number_scale` 不再按类填两套字号：统一 `glyph_min_h_deg = printed_glyph_min_height_deg (0.60)`、
     `glyph_max_h_deg = max(printed_glyph_max_height_deg, video_printed_glyph_max_height_deg) (1.70)`；
     长宽比/面积/模板分闸不变；宽搜带 0.35–2.60deg 只用于连通域候选。
   - 视频成像差异继续由局部灰度 cut、粘连拆分、`video_digit_accept` 处理。
   - 配置：`configs/skeleton.toml` 的 `video_printed_glyph_min/max_height_deg` 标注 deprecated（保留键兼容）。
2. **多小节粗条厚度门归一化**（`src/skeleton/system/printed_count.cpp`）
   - 新增 `measured_staff_line_thickness_deg`：沿 box 横向采样每条谱线中心的竖向暗 run，取中位/deg。
   - 厚度门 P/V 共用：`min_thickness = clamp(3 × line_thickness_deg, 0.15, 0.50)`；无样本时回退
     `count_bar_min_thickness_deg`。删除 `video_bar_min_thickness_deg` 分支（键保留兼容并标 deprecated）。
   - coverage/run 的 video/P 分支本项不动（只合并厚度门）。
3. **梁厚/符干宽 px 门归一化**（`src/measure/staff/beam_scan.cpp` + `include/aiaomr/measure/api.hpp` additive）
   - 新增 `Beams::min_pair_gap_deg{0.06}`、`stem_width_min_deg{0.08}`、`stem_width_max_deg{0.15}`。
   - 成对符干最小间距 `max(1px, min_pair_gap_deg*deg)`（原写死 1.5px）。
   - 符干宽 `clamp(stem_px/deg, 0.08, 0.15)`；梁厚换算 deg 后与 `stem_width_deg` 做
     `thickness_min_ratio/max_ratio` 闸（原以 `max(2.0, stem_px)` 为 px 基准）。
   - 合并相邻梁带时无单独 stem 样本：用 `clamp(2px/deg, 0.08, 0.15)` 作 deg 基准。

### 9.2 A/B（当前工作树，--until measure，三曲）

| unit | 指标 | 改前 | 改后 | dump JSON |
|---|---|---|---|---|
| P/kletka | systems/cells/printed/notes | 17/65/64/479 | 17/65/64/479 | skeleton/measure/staff **逐字节相同** |
| | heads/beams/flags/multi_rest | 480/238/0/65 | 480/238/0/65 | |
| V/hanabi | systems/cells/printed/notes | 13/69/68/248 | 13/69/68/248 | skeleton/measure/staff **逐字节相同** |
| | heads/beams/flags/multi_rest | 303/105/35/107 | 303/105/35/107 | |
| V/da_shi | systems/cells/printed/notes | 48/203/44/958 | 48/203/44/958 | skeleton/measure/staff **逐字节相同** |
| | heads/beams/flags/multi_rest | 1049/372/126/206 | 1049/372/126/206 | |

- 三曲全部 dump JSON 逐字节一致 → 归一化在现有样本上是**行为保持**重构（未引入 unit/cell 特判）。
- 注：Lead 记录 da_shi 45/188/958 是上一版工作树基线；当前树并发提交（purify/skeleton）后基线为
  48/203/958，本任务 A/B 是在同一工作树前后对比，结论不受影响。
- 测试：`aiaomr_skeleton_tests` 45 cases/287 assertions、`aiaomr_measure_tests` 44 cases/223
  assertions 全过；新增「粗条厚度门按实测谱线光栅厚度归一化（P/V 共用）」用例。
- spec 同步：`docs/spec/skeleton_spec.md`（印刷号统一字号带 + 粗条 3×线厚门）、
  `docs/spec/measure_spec.md`（梁/符干 deg 归一化）。

### 9.3 回滚
- 三项互不依赖：印刷号（printed_number.cpp+config 注释）、粗条（printed_count.cpp+spec）、
  梁/符干（beam_scan.cpp+api.hpp 字段）。各自可单独 revert 而不影响其它两项。

## 10. M3 落地（2026-11-29，measure TAB 尺寸带/括号归一化）

### 10.1 P/V 比例统计（fixed dump + tab.png；--until measure，P/kletka、V/hanabi、V/da_shi）

| 指标 | P_scan | V_video | V_row |
|---|---|---|---|
| 数字块高 / tab spacing（p10/p50/p90） | 0.769/0.800/0.800 | 0.885/0.885/0.923 | 0.800/0.833/0.862 |
| 数字块宽 / tab spacing | 0.500/0.520/0.520 | 0.577/0.615/0.654 | 0.533/0.567/0.586 |
| 块宽/字形高（aspect） | 0.65（p10–p90 同） | 0.625/0.696/0.739 | 0.640/0.680/0.708（两位粘连块 max≈1.46） |
| 括号高 / 数字字形高 | 无样本 | 1.000/1.043/1.250 | 1.000/1.280/1.333 |
| 括号宽 / 数字字形高 | 无样本 | 0.375/0.391/0.417 | 0.281/0.327/0.400（max≈0.44） |

结论：P/V 数字字形在 TAB 弦距归一后基本同尺度（高 0.77–0.92×spacing、宽 0.50–0.65×spacing、
aspect 0.62–0.74）；V_row 的差异主要来自两位粘连块与视频线厚，不需要两套尺寸表。
括号高/数字高 1.00–1.33，宽≤0.44×数字高；但“宽/数字高”与品数 “1” 的窄实心干重叠，宽度仍用
弦距比例更稳。

### 10.2 统一比例带与实现

- `src/measure/tab/tab_digits.cpp`：
  - 数字块尺寸带改为 P/V 共用 `configs/measure.toml [measure]` 的比例：宽 `0.25–0.80×spacing`、
    高 `0.68–1.00×spacing`；新增无量纲 aspect 带 `宽/高 ∈ [0.20,1.60]`。
  - 删除 `video_scale ? thresholds.video_scale.block_* : digits.block_*` 分支；`video_*` 键不再读取。
- `src/measure/tab/tab_shapes.cpp`：括号判据统一为 `高 ∈ [0.80,1.45]×spacing`、`宽 ≤0.32×spacing`
  （删除 video 分支；P/V 同一判据）。理由：括号高/数字高 1.0–1.33（数字≈0.85×spacing），
  而宽度用弦距比例避免把窄品数“1”误剥成括号。
- `include/aiaomr/measure/api.hpp`：`TabDigits` 默认值改为统一带（0.25/0.68）；
  `VideoScale` 字段注释标 deprecated（保留字段与配置解析以兼容 config_test/旧配置）。
- `configs/measure.toml`：`[measure]` 块宽/高下限改为 0.25/0.68；`video_*` 五个键全部标
  deprecated（不再参与判定；键数不变）。
- `src/measure/tests/api/config_test.cpp`：默认值断言同步 0.25/0.68。
- `docs/spec/measure_spec.md`：新增 §3.1.1 统一比例带、更新 §3.4（video_scale 只保留 V 软模板/
  薄笔画等成像域差异）。

### 10.3 A/B（--until measure，dump JSON）

| unit | cells / columns / notes | dump JSON |
|---|---|---|
| P/kletka | 65 / 479 / 479 → **不变** | skeleton/measure/staff **逐字节相同** |
| V/hanabi | 69 / 248 / 248 → **不变** | 逐字节相同 |
| V/da_shi | 203 / 958 / 958 → **不变**（systems 48） | 逐字节相同 |

- 三曲全部 dump JSON 逐字节一致 → 统一比例带在现有语料上是行为保持；da_shi 不低于
  Lead 记录的 45/188/958（当前树并发提交后基线为 48/203/958，A/B 同树前后完全一致）。
- 测试：`aiaomr_measure_tests` 44 cases/223 assertions 全过；`ctest` 7/7 passed。
- 回滚：tab_digits/tab_shapes 与 config 值/默认值/测试/spec 均为独立改动，可单独 revert。

## 11. M4 落地（2026-11-29，staff 符头模板/WZNCC 门归一化）

### 11.1 模板尺度与数量

- `src/measure/staff/head_templates.*`：模板全部用 staff spacing（deg）表达（a=半长轴 deg，
  `width=2a`、`height=2a·sqrt(1-e²)`），a/e/角度/孔径比沿用真实符头实测分布：
  实心 a 0.62/0.66/0.70deg、e 0.785/0.807；二分 a 0.68/0.72、e 0.785/0.807；
  全音符 a 0.89/0.95/1.01、e 0.848/0.872。
- 默认仍为完整 **16 模板**（保证 gallery/P 硬门逐字节不变）；新增
  `StaffSymbolOptions::NoteHeads::compact_templates`（默认 false，回滚开关），true 时聚类为
  **8 模板**（实心 5 + 二分 2 + 全音符 1：去掉最重复的 a/e 组合）。
- A/B（compact 模式，staff 裁片直读 probe，相对同 probe 默认）：kletka 480→480、
  gallery 646→643、hanabi 320→320、da_shi 1141→1140、stay 726→724、yuai 470→471；
  即 ≤3/曲 的轻微召回差异，systems/measures/TAB notes 不变。默认 off，未接入 toml（避免改变
  现有配置契约；需要时用 API 选项开启）。

### 11.2 WZNCC 门相对化

- `head_scan.cpp`：新增 `relative_wz_min(scratch, family, fallback)`：
  取本页已确认（raw NCC 过本族硬门）符头的 WZNCC 中位 × **0.85** 作主门，
  clamp 到 **[0.50, 绝对 fallback]**（实心 0.68 / 全音符 0.52）；样本 <16 时用绝对 fallback。
  绝对门只作 fallback/上界，不再唯一门。
- 已确认符头的 WZNCC 同时写入 `HeadScanScratch.confirmed_wz`（按族累积）作标定与诊断；
  raw 通过的检测判定保持旧逻辑不变。
- 救援符头分数进 dump：staff.json evidence `notehead_score`，label `raw=… wz=…`；
  raw 通过符头不写额外 evidence（P/kletka、gallery staff JSON 逐字节不变）。

### 11.3 A/B（6 曲，--until measure，默认 compact=false）

| unit | systems/cells/notes | heads | measure.json | staff.json |
|---|---|---|---|---|
| P/kletka | 17/65/479 → 不变 | 480 → 不变 | 逐字节相同 | **逐字节相同** |
| P/staff_gallery | 23/88/640 → 不变 | 648 → 不变 | 同上 | **逐字节相同** |
| V/hanabi | 13/69/248 → 不变 | 303 → 不变 | 同上 | 逐字节相同 |
| V/da_shi | 48/203/958 → 不变 | 1049 → 不变 | 同上 | 仅 +74 条 `notehead_score` evidence（救援头诊断） |
| V/stay_with_me | 30/120/640 → 不变 | 691 → 不变 | 同上 | 仅 +9 条 `notehead_score` |
| V/yuai | 16/83/402 → 不变 | 469 → 不变 | 同上 | 仅 +12 条 `notehead_score` |

结论：相对 WZNCC 门在 6 曲上**行为保持**（所有计数不变）；staff.json 差异仅为救援头诊断
evidence（可解释、可回滚）。da_shi systems/measures/notes 48/203/958 未退化；P/kletka 与
staff_gallery 的 staff/measure JSON 逐字节不变。

### 11.4 测试/spec/回滚
- `aiaomr_measure_tests` 44 cases/223 assertions、`aiaomr_skeleton_tests` 46 cases/289
  assertions、`ctest` 7/7 全过。
- `docs/spec/measure_spec.md` §4 更新：deg 模板、16/8 模板切换、相对 WZNCC 门公式、
  evidence `notehead_score`。
- 回滚：模板数量开关（compact_templates=false 回 16 模板）；相对门样本不足自动回退绝对门；
  evidence 新增不影响任何 gate。

## 12. M5 落地（2026-11-29，staff rescue 死代码删除 + stem px→deg）

### 12.1 删除死代码
- 删除 `head_scan.cpp` 的 `refine_off_staff_solid_head`（候选 ±6/10px 搜索“椭圆内部墨≥0.80+
  外圈白≥0.45”）。该函数为早期个别高音列加的特判，当前 6 曲无正例；删除后 off-staff 只保留
  **deg 外推 + 几何证据**路径（`off_staff_tol_deg`/`off_staff_min_evidence` 已在 staff_symbols）。
  不再有对应开关/语料名注释。
- A/B 影响：da_shi heads 1049→1048、stay 691→690（各 1 个原本仅由 blob 搜索救回的弱候选，
  systems/cells/notes 均不变）；P/kletka、gallery、hanabi 完全不变。

### 12.2 stem px→deg
- `stem_scan.cpp` 的 drift/attach/width 阈值本就走 `options.drift_max_deg / attach_gap_deg /
  width_max_deg × deg`（已归一，非固定 px）；本次把最后一个固定 `gap_px=3` 改为
  `gap_deg{0.15}`（API additive，旧 `gap_px` 标记 deprecated/保留兼容），内部
  `gap_px = max(1, round(gap_deg × deg))`。
- A/B：stay stems 674→673、flags 155→154；yuai beams 99→96、flags 78→79（deg 13–15 时
  gap≈2px 而非旧固定 3px 的差异，可解释）；P/kletka+gallery+hanabi 不变；da_shi notes 958 不变。
- 剩余 px 清单（staff 内）：
  | 位置 | 用途 | 处理 |
  |---|---|---|
  | `head_scan` WZNCC ±2px 局部对齐、模板 bbox pad ±2/3px、椭圆 mask pad | 抗锯齿/亚像素对齐，非语义阈值 | 保留（imaging/AA） |
  | `stem_scan` `probe_max +2`、`max(2, …)` 下限 | 扫描窗像素余量/下限 | 保留（≤2px AA 余量） |
  | `staff_symbols` `first_tab_row-2` band 分隔、band 边界 clamp | 裁片结构分隔/抗锯齿 | 保留（结构像素） |
  | `beam_scan` `lead+2`、`max(2,…)` 等 | 不在 M5 写作用域，仍属扫描窗像素余量 | 记录，后续可并入 ImagingParams |
  | `staff_common/rest` `*_px` 配置 | 谱线行/断口像素余量 | 保留（≤3px AA/结构） |

### 12.3 测试/spec
- `aiaomr_measure_tests` 44 cases/223 assertions、`aiaomr_skeleton_tests` 46/289、`ctest` 7/7。
- `docs/spec/measure_spec.md` staff/beam 段更新：off-staff 无 blob 搜索；stem gap_deg。
- 回滚：blob 删除不可逆但影响仅 2 个弱候选（已记录）；gap 转换可通过 `gap_deg` 调回固定
  `gap_px`（字段保留，读取处可恢复）。

## 13. M6 落地（2026-11-29，skeleton UI 伪小节合并去 video_scale）

### 13.1 改法
- `skeleton/api.cpp::ensure_plan_boxes`：删除 `if (options.video_scale)` 才调用
  `sanitize_ui_barline_boxes` 的类分支，改为**所有谱面无条件调用**；函数签名新增
  `const purify::Mask* page_mask` 与 `content`。
- 判据（与窄格/字形几何闸叠加，仍要求格宽 <3deg 且格内中性墨 <1%）：
  - **mask 主证据**：mask 可用（非空且页 content UI 覆盖率 ≥ `kUiMaskPageCoverageMin=0.0002`）
    时，计算伪格左/右边界列 ±搜索半径的 mask 比例与格内 mask 比例；要求边界列 ≥
    `kUiMaskBoundaryMin=0.20` 且格内 ≥ `kUiMaskBoxCoverageMin=0.01`，按左右哪侧 mask 比例
    高决定并入前/后小节。
  - **几何 fallback**：mask 不可用/覆盖为 0 时退回原彩色暗像素边界判据（彩色暗像素 ≥0.5），
    与旧 V 路径同一几何，不按 P/V 类标签分支。
- 合并/警告语义、warning code/message 文本全部不变（A/B 逐字节保持）；注释去掉类/语料名。
- 干净谱面（P 页 mask 全 0 且无彩色暗像素）两条路径都 no-op。

### 13.2 A/B（同 purify 状态下 M5 旧调用 vs M6，6 曲）
| unit | systems/cells/notes | skeleton.json | measure.json |
|---|---|---|---|
| P/kletka | 17/65/479 | 逐字节相同 | 逐字节相同 |
| P/staff_gallery | 23/88/640 | 逐字节相同 | 逐字节相同 |
| V/hanabi | 13/69/248 | 逐字节相同 | 逐字节相同 |
| V/da_shi | 48/203/958 | 逐字节相同 | 逐字节相同 |
| V/stay_with_me | 30/120/640 | 逐字节相同 | 逐字节相同 |
| V/yuai | 16/83/402 | 逐字节相同 | 逐字节相同 |

方法：同一 purify 代码（含并发中的 V 前置清理 WIP）下，临时构建“旧 `video_scale` 门 + 几何”
变体生成基线，再构建 M6 变体，两侧 skeleton/measure JSON 全等（证据 build/tmp/task63_ab.json）。
由于 mask 路径与旧几何路径在 6 曲给出相同合并决策，M6 对现有输出是行为保持的。

### 13.3 测试/限制/回滚
- `aiaomr_skeleton_tests` 46 cases/289 assertions、`ctest` 7/7 全过（purify tests 需由并发
  task-62 重新构建后可用，构建一次后通过）。
- 限制：CLI 仅在 `--dump/--review` 时保留 purify 页 mask（`cli` prepare_purify_options，
  每页 1B/px 内存），不在 M6 写作用域；因此**普通生产运行 V 走几何 fallback**（与旧 V 行为
  相同、类分支已删），只有 dump/review/A-B 走 mask 主证据。若要让生产也用 mask，需另立任务
  在 cli 常开 `keep_page_mask`（内存成本需评估）。
- 回滚：恢复 `ensure_plan_boxes` 的 `if (options.video_scale)` 调用即可回到旧行为；mask 阈值
  三个常量可单独调。

## 14. M7 落地（2026-11-29，skeleton 页序/max_pages/crop 拒绝）

- **系统排序去类驱动**：`api.cpp` 的 `sort_systems = options.video_scale` 改为
  `options.system_sort_printed`（运行期选项，默认 false）。有序页输入默认按页序逐页处理，
  `systems[].page` 单调；旧滚动视频显式设 true 才跨页按印刷号排序。A/B 6 曲
  systems/cells/notes 与改动前一致，page 序列全部单调（kletka/gallery 0..2、da_shi 0..16 等）。
- **max_pages 不静默截断**：超过 `options.max_pages` 直接返回 `kSkeletonFailed`
  （消息含输入页数/上限），不再 warning+break 后输出前 N 页；既有语料页数均 <64，A/B 不变。
- **页不可用可见化**：`page_invalid`/`no_content` 跳过路径改记 `page_dropped`
  （含 page index 与原因），上层可统计丢页并升级 degraded。
- **crop 超限拒绝**：`measure_cells.cpp` 的 `crop_scaled`（警告后不缩放）改为
  `measure_crop_too_large` + 返回 false 拒绝该格，不再输出超限原尺寸裁片。
- **少量 px 常量注释归一**：`api.cpp` 的 `min_gap=max(8,0.7×band 中位高)` 标注 8px 为
  抗锯齿下限、0.7 为内容比例；`0.25×gap` 标注无量纲重叠比例；`crop.cpp` 的 `(x1-x0)/80`
  为横向密度比例（80 为最小目标像素数）。这些不是类驱动阈值，保留但标明单位。
- **剩余 video_scale 分支清单（审计）**：
  - `meta.cpp`：header band_pad×1.2 / window 13 / clef 宽高×0.88 —— **成像域**（V 模糊/线厚/
    字重差异），暂保留，注释标明为 imaging envelope；
  - `meta/measure_signatures.cpp`：first-measure 判断与 soft-template 偏好仍受 video_scale
    影响 —— **半类驱动**，留待后续按模板分数/几何归一，不在 M7 改（会影响 V 硬门）；
  - `api.cpp` 的 header/measure 检测阈值传参：部分成像域（V 模糊），保留；
  - `config.cpp` 仍解析 `video_scale`（CLI 按 class 设置），作为成像域开关保留。
- `page_scope`/`frame_order` manifest：当前 skeleton 无这些字段/消费者，标 **deprecated/未接线**，
  有序语义由 purify 的 `preserve_input_pages` + skeleton 页序默认保证。
- 测试：skeleton tests 46/289、ctest 7/7（构建曾因并发 measure/skeleton 接口不一致短暂失败，
  修复后通过）；未 commit。
