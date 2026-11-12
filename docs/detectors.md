# 检测器判据与调参值（spec §5.2 明细）

> `docs/spec-v3.md` §5.2 只保留登记规则与索引；**本文件是调参值的唯一明细表**。改判据的顺序：先改本文件（写清来源与回归样本）→ 再改代码常量 → 同步测试锁值。

> 来源口径：`推导` = 由几何/排版关系推出；`标定` = 从真图反例/标注集定值；`历史标定（来源待补）` = 2026-10 之前留下的值，后续按组补证据。本文件覆盖 `score/locate/**` 的全部模块级固定常量（`tools/check_detector_docs.py` 机械检查）；`score/staff/**` 的时值映射表不是检测器判据，不在此表。

<a id="lines"></a>

## 行分割与谱线

**回归样本**：`tests/score/locate/test_preprocess.py`、`test_system.py`、`test_lines.py`；四曲 locate 输出（`out/tmp/bench-base/*/pageset.json`）

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 五线谱上下外拓 | 2 格 deg | `measure/crop_plan.py::_STAFF_PAD_DEG`（RD-11） | 历史标定（来源待补） |
| TAB 上下外拓 | 1 格 deg | `measure/crop_plan.py::_TAB_PAD_DEG`（RD-11） | 历史标定（来源待补） |
| 行分割灰度阈值 | `clamp(P80 − 60, 60, 200)` | `score/locate/preprocess.py::adaptive_cut` | 推导 |
| 灰度观测模型（P1a） | 每页一次：64 px 块内 P90 纸色 + 中值去孤块 + 双线性上采样；`contrast=(paper−gray)/max(paper,1)`；强墨 `contrast≥0.45`、弱墨 `contrast≥0.25` 且 8 连通到强墨才保留（迟滞）；质量门 `contrastP99<0.15` / `strongFraction<5e-4` / `inkFraction<2e-3` → `bimodal=False` 不硬判；`normalized()=255−contrast·255`（旧灰度约定，低=墨），`cut=round(255·(1−weak))` | `score/locate/ink.py::INK_*` / `observe` / `InkObservation` | 文献初值 + 合成退化样本（亮度梯度/模糊/半透明水印/低对比/细笔画 FWHM）；**待标定**，未用 truth/评测调参，真实 class-5 尚未参与标定 |
| 谱线行合并间隔 | 2 px | `score/locate/preprocess.py::_ROW_MERGE_GAP` | 标定 |
| 谱线行覆盖率下限 | 0.60 | `score/locate/preprocess.py::line_runs` 默认参数（旧项目实测 0.72 会漏切） | 历史标定（来源待补） |
| 五线谱等距容差 | 0.25 | `score/locate/staff/lines.py::_SPACING_TOL` | 历史标定（来源待补） |
| 谱线外短横加线检测 | 区域：谱线外 0.4–8.5 格（下方在 TAB 首线前截断）；单行连续暗段长 1.5–3.0 格；纵向厚度 0.06–0.17 格且 ≥2 行；相邻行 x 区间重叠 ≥60% | `score/locate/staff/lines.py::_LEDGER_REGION_DEG`/`_LEDGER_INNER_GAP_DEG`/`_LEDGER_MIN_LENGTH_DEG`/`_LEDGER_MAX_LENGTH_DEG`/`_LEDGER_MIN_THICKNESS_DEG`/`_LEDGER_MAX_THICKNESS_DEG`/`_LEDGER_MIN_ROWS`/`_LEDGER_ROW_OVERLAP`（R-12） | 历史标定（来源待补） |
| TAB 线距下限 | >1.2×五线距 | `score/locate/system.py::_TAB_SPACING_RATIO` | 推导 |
| 五线组与 TAB 组间隔 | 2–20 deg | `score/locate/system.py::_TAB_GAP_MIN_DEG` / `_TAB_GAP_MAX_DEG` | 历史标定（来源待补） |

<a id="page"></a>

## 页面/系统/小节线

**回归样本**：`tests/score/locate/test_page.py`；Клетка m7/m19 回归（`tests/corpus/test_kletka_repeat_heads.py`）

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 拆分裁片引用条宽度（回退值） | 40–100 px（按 `4×deg` 取值后 clamp）；正常路径用谱号区字形串右缘，见下面两行 | `score/locate/page.py` | 标定 |
| 系统开头/结尾装饰判别 | 开头：首间隔 < 0.45×中位小节宽 → 最左侧是系统左框装饰，不产生小节盒，第一小节从系统边线开始；结尾：末间隔 < 0.45×中位小节宽 → 外侧是系统右框/终止线外框，去掉并取内线为最后一小节边界（终止双纵线合为一个边界）；中位宽用除候选间隔以外的间隔估；只作用于首/尾，中间窄间隔走多小节休止端头逻辑 | `score/locate/tab/bars.py::_HEADER_REGION_RATIO`/`_drop_system_start_decoration`/`_drop_system_end_decoration`（R-04） | 推导（中位小节宽比例） |
| 反复记号线距上限 | 2 deg | `score/locate/tab/bars.py::_REPEAT_GAP_DEG`（符号内部间距；Клетка 实测 0.77 deg，四首最小真小节 12.87 deg） | 历史标定（来源待补） |
| 反复记号圆点 | 外接框 ≤0.8 deg、面积 ≥6 px、落在 1.5 / 2.5 deg 两行（行容差 0.35 deg） | `score/locate/tab/bars.py::_REPEAT_DOT_*` | 标定 |
| 定位墨迹判据 | 检测用灰度只认**无彩**墨迹：RGB 通道差 > `_CHROMA_MAX`=40 的像素当白底（视频进度条/高亮底色/水印不是墨迹） | `score/locate/page.py::_CHROMA_MAX`（R-04 补充） | 标定（打上花火 m26 彩色进度条反例） |

<a id="header"></a>

## 谱号区

**回归样本**：`tests/score/locate/staff/test_headers.py`；Клетка m7/m19（截断字形块不计入）

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 谱号区右界（`headerX1`） | 第一个真实 `MeasureBox` 左端起：x 窗口 ≤10.5 格、y 带 = 五线谱首末线上下各 0.5 格；按 `staffLines` 中心 ±1 px 抹谱线行后做连通域，块面积 ≥0.02 格²；**右缘触及窗口右边界的块视为被截断的不完整字形，不参与字形串**（其右缘不可信，会把紧邻反复记号的首符头算进谱号区——Клетка m7/m19 回归）；从离系统边线 ≤2.0 格的字形开始，与下一个字形水平间隙 ≤1.1 格就并入（谱号+调号+首系统拍号）；串右缘 + 0.4 格 pad；找不到字形时回退上一行公式（不抛异常） | `score/locate/staff/headers.py::_HEADER_*`（R-12） | 标定（Клетка m7/m19：窗口右缘截断块不算完整字形） |

<a id="skeleton-cv"></a>

## 骨架机器读取（`score/locate/skeleton.py` facade + `skeleton_const.py` 常量 + `score/skeleton_cv.py`）

**回归样本**：`tests/corpus/test_skeleton_cv.py`（gallery 5 页非留出真图：88 个印刷小节号、9 个印刷拍号、5 个调号实例；四曲留出验证）；`tests/score/test_skeleton_cv.py`（纯函数单测）

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 印刷小节号字形带 | 谱表上方：离顶线 0.05–2.2 格；字形高 0.70–1.10 格、宽高比 0.10–0.85、面积 ≥0.008 格²；同编号数字间距 ≤0.35 格；锚点：首个显示小节在谱号区右缘 +0.8 格、其余在盒左缘 −0.2 格，窗口 2.0 格 | `skeleton_const.py::TEXT_*` | 标定（gallery 5 页 88 号 / 88 读出 84，LOO 100%） |
| 印刷数字模板 | 16×24 归一化画布二值模板（Times 衬线字体，88 个真图样本每类 ≥8）；模板分下限 0.75（LOO 100%，留 0.25 余量） | `skeleton_const.py::_TEXT_DIGITS_HEX` / `skeleton_const.py::TEXT_DIGIT_ACCEPT` | 标定（gallery 印刷小节号） |
| 拍号数字 | 头部最右一个"上下两半都有墨"的列段（宽 0.55–2.0 格、高 ≥3.2 格——高度把调号升降号排除、宽度把低音谱号排除），按第三谱线切成分子/分母；数字模板只收非留出样本 ≥3 的类（4：12 个、2：3 个），其余类 abstain；模板分下限 0.75 | `skeleton_const.py::_TIMESIG_DIGITS_HEX` / `skeleton_const.py::TIMESIG_*` | 标定（gallery 印刷拍号 4/4、2/2、2/4；四曲留出 4/4 全对） |
| 调号升降号计数 | 谱号（首条宽 ≥1.2 格、高 ≥3.3 格的字形）与拍号之间；竖笔 = 列墨量 ≥峰值 60% 的列簇（宽 0.06–0.40 格）；单竖笔=降号、双竖笔上下端差 ≤0.30 格=升号、错位 ≥0.40 格=还原号；出现还原号/混类/未知即 abstain；个数 → 大调名（1–7 升降号） | `skeleton_const.py::STROKE_*` / `skeleton_const.py::KEYSIG_*` | 标定（gallery 1♯/1♭/2♭；四曲留出 2♭/2♯/2♭/1♭ 全对） |
| 调号（class-5 视频尺度） | 仅 `read_skeleton_cv` 对 `--class 5` 传 `video_scale=True`：调号区段宽度上限从 2.2 格放宽到 `KEYSIG_VIDEO_RUN_MAX_W_DEG`=8.0 格——视频帧抗锯齿把相邻升降号粘成一个列 run（打上花火视频页 1 实测 5♯ 整组宽 5.06 格）；仍要求竖笔配对一致、无还原号/混类才采纳，否则 abstain 回退模型。class-3 路径不传该开关（行为不变） | `skeleton_const.py::KEYSIG_VIDEO_RUN_MAX_W_DEG`；`skeleton_printed.py::read_key_signature`；`skeleton_cv.py::read_skeleton_cv` | 样本：打上花火视频页 1（**1 页**，5♯ → BMajor，修前模型读成 C#Major/7♯）；合成竖笔合成用例 5♯/7♯/5♭/还原号；gallery 1♯/2♭ 与四曲留出回归不变。**回退条件**：class-3 任一调号读数变化、或 class-5 视频调号出现误判 → 移除 `video_scale` 分支 |
| 低音谱号 | 首条宽字形（≥1.2 格宽、≥3.3 格高）+ 右侧两个小圆点（高 ≤1.5 格）→ `bass`；缺圆点即 abstain（`clefTranspose` 仍为常量 −12） | `skeleton_const.py::CLEF_*` | 推导（F 谱号的双点特征） |
| 多小节休止条数 | 相邻显示小节的印刷小节号之差 >1 → 条数 = 差；该小节上方必须有大号计数字形确认（普通小节上方没有，防止把误读的印刷号当休止段）；末个显示小节无下一个号时直接用计数数字值（高 1.4–3.2 格、宽高比 0.35–1.05，按孔洞数与孔重心 ±0.18 收窄候选，模板分下限 0.45）；印刷号覆盖率 <0.75 时不推休止段，骨架阶段回退到结构模型读（每页一次调用） | `skeleton_const.py::COUNT_*` / `skeleton_cv.py::MULTIREST_MIN_COVERAGE` / `skeleton_cv.py::detect_multirest` | 标定（ND 1→6=5、14→22=8、30→38=8、86→89=3、末段计数 2；老人与海 12 段含末段 6） |

<a id="heads"></a>

## 符头

**回归样本**：`tests/score/locate/staff/test_heads.py`；ND p1 51/51（`tests/corpus/test_staff_pitch.py`）

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 符头模板扫描搜索带 | 基础带 = 五条谱线上下各 2.5 格（只限候选中心，模板窗口不裁剪）；带外由加线感知动态带补扫（见下面两行）；`find_noteheads` 支持 `exclude`（图像坐标 bbox 列表，候选中心落入即弃，供 R-19 rest-first 使用） | `score/locate/staff/heads.py::_BAND_PAD_DEG`（R-12） | 历史标定（来源待补） |
| 符头模板尺寸范围 | 候选外接框宽 0.7–1.6 格、高 0.5–1.6 格；模板按 0.5/0.55/0.6 倍宽、0.4/0.45/0.5 倍高、4 个倾角（−25/−15/−5/0°）生成 | `score/locate/staff/heads.py::_HEAD_*`（R-12） | 历史标定（来源待补） |
| 符头扫描模板集（base band） | 仅 **base band NCC 扫描**用 54/90：全部实心（索引 0–35）+ 全部空心（72–89，whole 6 + minim 12）；ledger 带/R-20 补扫、pitch、accept/NMS、heads/measure 均不变；`templates(deg)` 仍返回 90 | `score/locate/staff/head_templates.py::SCAN_TEMPLATE_INDICES`（R-12） | T29 实测：ND golden 逐字节等价、单 band 1.5–2.0×；22/19 激进裁剪因 Candidate 中心半像素变化改 `rhythm-geometry` sha，被等价门否决 || 符头线/间位置容差 | 0.25 半格（半格 = deg/2） | `score/locate/staff/heads.py::_GRID_TOL_HALF`（SP-02） | 历史标定（来源待补） |
| 符头模板分下限 | 0.70（低于即弃，不猜） | `score/locate/staff/heads.py::_NCC_MIN` | 历史标定（来源待补） |
| 符头形状校验 | 模板窗口内墨量占比 0.30–0.88、墨迹外接框高/宽跨度 ≥0.60、墨迹强度阈值 0.5 | `score/locate/staff/heads.py::_PATCH_*`（R-12） | 历史标定（来源待补） |
| 符头空心环宽 | 0.24 格 | `score/locate/staff/heads.py::_HEAD_RING_DEG` | 历史标定（来源待补） |
| 空心符头模板（whole/minim） | whole：外 1.60/1.72×0.98/1.00 格、内孔 0.72×0.76 格、倾角 −4/0/4°；minim：外 1.26/1.32×0.88/0.92 格、内孔 1.02×0.46 格（透镜孔）、倾角 −32/−28/−24°；另有"线从中间穿过"的在线变体（线厚 0.06 格）；两族模板分下限 0.65（实心与原空心环仍 0.70）；空心候选测量窗 1.9 格、宽度验收上限 2.1 格（实心仍 0.7–1.6 格） | `score/locate/staff/heads.py::_HOLLOW_*`（R-12） | 推导 |
| 符头峰值窗口 | 0.35 格（局部极大） | `score/locate/staff/heads.py::_HEAD_PEAK_WIN_DEG` | 历史标定（来源待补） |
| 实心/空心分差 | 两类最高分差 < 2% 判不准（`filled=None`） | `score/locate/staff/heads.py::_HEAD_FILL_MARGIN` | 历史标定（来源待补） |
| 符头去重 | (x,y) 双条件：同 x 且纵向错开 ≤0.4 格才当重复（和弦/八度同 x 保留）；旧 0.8 格 x 去重仅作兼容口径 | `score/locate/staff/heads.py::_ONSET_STACK_DX_DEG`/`_ONSET_STACK_DY_DEG`/`_NMS_DX_DEG`（R-12） | 历史标定（来源待补） |
| 加线感知动态带二次扫描 | 每条加线的局部条带：x ±1.0 格、候选中心 y ±0.8 格；ROI 另加模板半高；与基础带结果按 (x,y) 0.05 格容差去重、取最高分；x 向 NMS 0.8 格口径不变 | `score/locate/staff/heads.py::_LEDGER_SCAN_PAD_X_DEG`/`_LEDGER_SCAN_PAD_Y_DEG`/`_DEDUP_EPS_DEG`（R-12） | 历史标定（来源待补） |
| 临时记号定位窗口 | 符头外接框左边缘向左 0.0–1.3 格（近端 0.0：GP 导出的记号右缘贴符头；符头墨迹由"不与符头外接框重叠 + 不贴窗口边界"守卫排除）、y±0.75 格；块宽 0.15–1.2 格、高 0.35–1.6 格、面积 ≥0.03 格²、y 中心差 ≤0.45 格、与已检出符头间距 0.1 格；谱线行按横线跳过（左右各看 2 格）；窗口"背景亮度"取 90 分位（中位数会被紧贴的记号墨迹拉黑） | `score/locate/staff/accidentals.py::_ACCIDENTAL_*`（R-13、SP-05） | 推导 |
| 临时记号模板扫描 | 字形画布：锚点（字形右边缘、音高 y）左 1.55 / 右 0.20 / 上 1.95 / 下 1.60 格；谱线行忽略带 0.06 格 + 1 px；模板 3× 超采样、墨迹阈值 0.5；尺度 0.82–1.16、平移 ±0.2/±0.1/0 格 | `score/locate/staff/accidentals.py::_GLYPH_*`（R-13） | 标定 |
| 临时记号结构判据 | 字形高 2.0–3.4 格、宽 ≤1.35 格；竖笔列：高墨占比 ≥0.72、列合并 2 px、宽 0.06–0.40 格、列位置 −1.15～−0.05 格；两根竖笔对齐容差 0.30 格、错位判定 ≥0.40 格（1 根竖笔=降号、2 根齐平=升号、2 根上下错位=还原号）；NCC 下限 flat 0.42 / sharp 0.55 / natural 0.55 | `score/locate/staff/accidentals.py::_STROKE_*`、`_TALL_STROKE_RATIO`、`_*_NCC_MIN`（R-13） | 标定 |
| 临时记号模板几何 | flat 高 2.42 格、sharp 高 2.79 格、natural 高 2.70 格；竖笔/横笔/弧肚的相对坐标见模块常量（单位格） | `score/locate/staff/accidentals.py::_FLAT_SHAPE`、`_SHARP_SHAPE`、`_NATURAL_SHAPE`（R-13） | 历史标定（来源待补） |
| 补充 anchor 窗口宽度例外 | 邻头贴连污染时宽度上界 3.0 格、位置保留、宽度截回常规验收上界；高度/NCC/形状/线网格/实心空心不变；仅 merged_aware=True | `score/locate/staff/heads.py::_ONSET_MERGED_WIDTH_MAX_DEG`（R-12/R-20） | 历史标定（来源待补） |
| `_LOCAL_MAXIMA_SPARSE_MIN_PIXELS`（代码内常量，判据说明待补） | 200_000 | `head_scan.py::_LOCAL_MAXIMA_SPARSE_MIN_PIXELS` | 历史标定（来源待补） |

<a id="stems"></a>

## 符干

**回归样本**：`tests/score/locate/staff/test_stems.py`；ND p1 51/51 符干门

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 符干宽度判据 | 符干宽度取**裁剪后各行横向墨迹宽度的中位数**，不用连通块最大宽度：符干与符头/斜梁粘连时最大行宽会被污染成 5–39 px，中位数仍是符干本身（雨爱实测 1–2 px）；宽度下限允许 1 px（`max(1, round(0.08×deg))`），class-3 的 0.08–0.30 格上界不变 | `score/locate/staff/stem_detect.py::stem_width` / `find_stems` | 雨爱（deg≈13.25）：m13/m14 的 stem_missing 恢复；全页几何 clean 17→34/84；打上花火页几何不变 |
| 符干检测带与按页厚度 | 检测带 = 五线谱上下各 6 格（有 TAB 时下界让开 `tabY0` 以上 1.0 格）；厚度直方图只在五线上下各 1 格内统计横向暗段长度，范围 0.05–0.40 格，无众数时用 0.14 格 | `score/locate/staff/stems.py::_STEM_BAND_PAD_DEG`/`_STEM_TAB_PAD_DEG`/`_THICKNESS_HIST_DEG`/`_THICKNESS_HIST_PAD_DEG`/`_STEM_PAGE_THICKNESS_FALLBACK_DEG`（R-15） | 历史标定（来源待补） |
| TAB onset x-anchor | 同小节 onset = 数字块中心页面 x 单链聚类（相邻块 ≤0.35 格）；Δx 偏置 = 单弦 onset × ±1.5 格内唯一符头 1:1 配对中位数（样本 ≥3，否则 0）；命中半径 ±0.9 格；期望头数 = 不同弦数；`read_tab_facts` 的块字典带页面坐标 `x/xLeft/xRight`（`page_x = crop.left + crop_x / 裁片宽 × (crop.right − crop.left)`） | `score/verify/onset_anchor.py::_ONSET_*`、`score/tab/read.py::page_x_to_crop`/`crop_x_to_page`（R-20） | 推导 |
| 密集段补充 anchor（逐字形） | 某小节逐字形数 > 块覆盖字形数时，把 `scan_digit_glyphs` 的逐字形 x 当补充 anchor（仅作窗口搜索提示，不进主 anchor 证据；括号按 `_GLYPH_*` 数字字形范围过滤） | `score/locate/tab/digits.py::DigitGlyph`/`scan_digit_glyphs`、`score/verify/onset_anchor.py::onsets_of_glyphs`/`supplementary_onsets`（R-20） | 历史标定（来源待补） |

<a id="beams"></a>

## 横梁

**回归样本**：`tests/score/locate/staff/test_beams.py`；ND p1 51/51 横梁门 + gallery 节奏门

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 横梁候选生成 | 3×3 中值 + 3×3 高斯；宽度 ≥0.8 格；厚度 = 像素数/宽度，落在"中位符干厚 × 2.0–4.5"（本页两种梁厚 ≈2.4× 与 3.8×）；**不按斜率过滤**（大跳音程的梁实测斜率到 1.17，斜率不是梁的判据；细长斜笔画由厚度带/贴合挡掉）；只接 1 根符干的候选，整体斜率 >0.50 视为符尾（真梁连 ≥2 根干，单根干上的斜笔画是符尾）；候选必须是**平行带**（上/下沿最小二乘斜率差 ≤ `_BEAM_EDGE_SLOPE_TOL` = 0.30；真梁实测 ≤0.05、被谱线切碎的段 ≤0.17，符尾弯钩 0.44-0.94）；单层兜底要求候选宽 ≥2×厚（紧凑装饰是宽高相近的弯钩，不是梁）；去符干 = 抹掉横向段长度 ≤ 符干厚 + 0.12 格的笔画；**不做闭运算**（本页梁厚 0.5 格、叠层间隙 0.25 格，3×3 闭运算会把叠层粘成一块） | `score/locate/staff/beams.py::_BEAM_SMOOTH_KERNEL_PX`/`_BEAM_THICKNESS_RATIO`/`_BEAM_STEM_ERASE_DEG`/`_BEAM_MIN_ASPECT_RATIO`/`_BEAM_EDGE_SLOPE_TOL`/`_BEAM_SINGLE_SLOPE_MAX`（R-16） | 标定 |
| 横梁分层与合并 | **按列方向游程分层：黑带 = 梁层，白带 = 层间证据**（相邻黑带的缝 > `_BEAM_ROW_GAP_DEG` 格、扣除已知谱线行后仍为白；白带要出现在 ≥`_BEAM_WHITE_SUPPORT`（0.30）比例的列里才承认这条层边界，否则降为单层；被擦谱线行造成的缝桥接回同一层）；列方向没有白带证据就是单层，**不再按整段厚度倍数猜叠层**（普通单梁与紧贴双梁厚度差 <1.5 px；紧贴双梁按单层处理，属已知限制）；多层时每层厚度必须落在梁厚带内，最多 3 层；同一条梁线的碎段合并条件 = x 重叠 ≥50%（或缺口 ≤0.40 格）、每列中心高度差 ≤一个"期望梁厚"（=中位符干厚 × 3.5）、且合并厚度（像素数 / x 并集宽度）≤ 单层梁厚上限；符干间距 0.8–12 格；线方程归属容差 0.30 格、梁带 2.0 格（3 层叠梁的第三层实测离自由端 1.7 格，旧 1.2 格会漏） | `score/locate/staff/beams.py::_BEAM_ROW_GAP_DEG`/`_BEAM_WHITE_SUPPORT`/`_BEAM_MERGE_GAP_DEG`/`_BEAM_MERGE_OVERLAP`/`_BEAM_EXPECTED_THICKNESS_RATIO`/`_BEAM_MAX_LAYERS`/`_BEAM_GAP_DEG`/`_BEAM_ATTACH_TOL_DEG`/`_BEAM_BAND_DEG`（R-16） | 标定 |
| 横梁列方向分层与同层守卫 | 列方向按**白带证据**分层：`column_bands` 逐列切黑带（缝 > `_BEAM_ROW_GAP_DEG` 格才算新带；擦线行造成的缝桥接），`legal_layer_count` 从最高黑带数往下取第一条支撑 ≥ `_BEAM_WHITE_SUPPORT` 的层数（N=1 永远合法）；`column_stroke_layers` 只在该层数 ≥2 时输出层，证据不足返回空（单层）。跨谱线碎段合并厚度 = 两段像素数 / x 并集宽度；同 stem 中心线差 ≤ `_BEAM_SAME_LAYER_RATIO`（0.6）× 期望梁厚视为同一层、只记 x 更宽段 | `score/locate/staff/beam_layers.py::column_bands`/`legal_layer_count`/`column_stroke_layers`；`score/locate/staff/beams.py::_BEAM_WHITE_SUPPORT`/`_BEAM_SAME_LAYER_RATIO`；同层守卫 `beams.py::_guard_same_layer`（R-16） | 推导 |
| 短第二梁回收（R-16 补充，N2） | `layer_candidates` 单层兜底仍要求宽 ≥2×厚（`_BEAM_MIN_ASPECT_RATIO`=2.0，全局不动）；`find_beams` 第二遍只回收"紧邻同一符干既有主梁"的短层：宽 ≤ `_BEAM_HOOK_MAX_WIDTH_DEG`=1.25 格、宽/厚 ≥ `_BEAM_HOOK_MIN_ASPECT_RATIO`=1.50、厚度在中位符干厚×2.0–4.5、边缘斜率差 ≤ `_BEAM_EDGE_SLOPE_TOL`=0.30、只接 1 根符干，且该符干上已有主梁、层间白缝 ≤ `_BEAM_HOOK_MAX_ROW_GAP_DEG`=0.30 格（打上花火页 1 display m10/m12 实测短梁 36×18 px、宽/厚 1.91、白缝 9 px≈0.25 格；**Lead 约束的 0.12 格是段内桥接口径，会拒绝正样本，N2 报告已列偏差**）；无主梁可依附的孤立短块仍按旧规则拒绝；层号仍由 `layer_numbers` 按到符干自由端距离算（回收后为 layer 2） | `score/locate/staff/beam_geometry.py::BEAM_HOOK_*`（facade：`beams.py::_BEAM_HOOK_MAX_WIDTH_DEG`/`_BEAM_HOOK_MIN_ASPECT_RATIO`/`_BEAM_HOOK_MAX_ROW_GAP_DEG`）；`beam_detect.py::hook_beams`（R-16） | N1/N2 真图实测 |
| 短第二梁回收：样本与回退 | **正向非留出样本 0**：画廊 5 页 40 系统没有"附点八分+短第二梁 16th"变体（8 组附点八分+16th 都是完整双梁，已正确读 16th），四曲全量在 N1 补丁下 4/4 sha 全等、指标零变化；只有目标页 display m10/m12 两处（按页留出规则不算非留出）。按 Lead 决定作为"既有判据过严 bug 修复"例外接线。**回退条件**：四曲/画廊任一回归、全量 pytest 失败、或未来非留出样本证明该回收误判（短块被当梁导致时值错）→ 删除 `hook_beams` 第二遍调用与 `BEAM_HOOK_*` 三个常量。回归样本：`tests/score/locate/staff/test_beam_hooks.py`（11 条合成正/负）、`tests/corpus/test_hanabi_rhythm.py`（花火 m26/m28 真图门 + 画廊 bars14/15 完整双梁零回归）、四曲 `m4_four_song_gate.py` | `tests/score/locate/staff/test_beam_hooks.py`、`tests/corpus/test_hanabi_rhythm.py`；`out/tmp/n1/report.md`、`out/tmp/n2/gallery_baseline_before.json`（R-16 补充） | N1 诊断 + N2 验证 |

<a id="flags"></a>

## 符尾

**回归样本**：`tests/score/locate/staff/test_flags.py`；ND p1 40/40（`tests/corpus/test_staff_rhythm.py`）

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 符尾窗口与钩数 | 自由端右侧 0.05–1.40 格、上下各 1.80 格（窗口左边界再向符干外留 0.30 格，供函数在窗口里找到符干列）；谱线行（横向覆盖 ≥70% 宽，复用 `score/locate/staff/raster.py::LINE_ROW_COVERAGE`）整行忽略、符干自身列抹掉；一段钩：最小墨块 0.06 格²、最小宽 0.15 格、最小高 0.50 格（0.42 格小方点/圆点不是钩；真符尾钩高 1.0-1.3 格）、行合并 0.15 格；横向铺满窗口（>1.30 格宽）的扁平段是横梁/谱线残留，不算钩；最多 3 钩 | `score/locate/staff/flags.py::_FLAG_DX_DEG`/`_FLAG_WINDOW_DEG`/`_FLAG_DY_DEG`/`_FLAG_STEM_MARGIN_DEG`/`_FLAG_MIN_AREA_DEG2`/`_FLAG_MIN_WIDTH_DEG`/`_FLAG_MIN_HEIGHT_DEG`/`_FLAG_ROW_MERGE_DEG`/`_FLAG_MAX_HOOKS`（R-17） ；**跨刻印补充**：窗口朝符干一侧 = `_FLAG_FLAG_SIDE_RATIO` × 该符干长度；钩数在"贴自由端最大墨迹团"内用"行内横向段数 max / 纵向笔画层数 max"（谱线行桥接、每笔 ≥ `_FLAG_STROKE_MIN_ROWS_DEG=0.056` 格、笔画层数 ≥ `_FLAG_STROKE_SUPPORT_COLS_DEG=0.085` 格的支持；deg=35.5 时 =2 行/3 列）计数，单段=1、高<宽=横梁残片 0、认不出=None。常量：`_FLAG_FLAG_SIDE_RATIO=0.90`、`_FLAG_STROKE_MIN_ROWS=2`、`_FLAG_STROKE_SUPPORT_COLS=3` | 推导 |
| 符尾多钩支持（class-5 视频尺度） | 仅 `deg≤` `_FLAG_VIDEO_DEG_MAX`=24：双段行支持数占旗高 < `_FLAG_MULTI_SUPPORT_RATIO`=0.18 时按单钩处理（视频抗锯齿单钩实测占比 0.10–0.14；GP8 真多钩 ≥0.22）；class-3 不进入 | `flags.py::_FLAG_VIDEO_DEG_MAX` / `_FLAG_MULTI_SUPPORT_RATIO`；`flag_hooks.py::row_runs` / `column_layers` | 打上花火 m105/m22 实测（单钩误判 2/3 钩）；GP8 16/32 分标定+留出组不变 |
| `_FLAG_VIDEO_DEG_MAX` | 24.0 | `flags.py::_FLAG_VIDEO_DEG_MAX` | 视频尺度门控（与 `_VIDEO_RHYTHM_DEG_MAX` 同口径） |
| `_FLAG_MULTI_SUPPORT_RATIO` | 0.18 | `flags.py::_FLAG_MULTI_SUPPORT_RATIO` | 打上花火单钩双段行占比 0.10–0.14、GP8 真多钩 0.22–0.32，取 0.18 居中；无量纲 |
| `_FLAG_DY_DEG`（代码内常量，判据说明待补） | 1.80 | `flags.py::_FLAG_DY_DEG` | 历史标定（来源待补） |
| `_FLAG_FLAG_SIDE_RATIO`（代码内常量，判据说明待补） | 0.90 | `flags.py::_FLAG_FLAG_SIDE_RATIO` | 历史标定（来源待补） |
| `_FLAG_MAX_HOOKS`（代码内常量，判据说明待补） | 3 | `flags.py::_FLAG_MAX_HOOKS` | 历史标定（来源待补） |
| `_FLAG_MIN_AREA_DEG2`（代码内常量，判据说明待补） | 0.06 | `flags.py::_FLAG_MIN_AREA_DEG2` | 历史标定（来源待补） |
| `_FLAG_MIN_HEIGHT_DEG`（代码内常量，判据说明待补） | 0.50 | `flags.py::_FLAG_MIN_HEIGHT_DEG` | 历史标定（来源待补） |
| `_FLAG_MIN_WIDTH_DEG`（代码内常量，判据说明待补） | 0.15 | `flags.py::_FLAG_MIN_WIDTH_DEG` | 历史标定（来源待补） |
| `_FLAG_ROW_MERGE_DEG`（代码内常量，判据说明待补） | 0.15 | `flags.py::_FLAG_ROW_MERGE_DEG` | 历史标定（来源待补） |
| `_FLAG_STEM_MARGIN_DEG`（代码内常量，判据说明待补） | 0.30 | `flags.py::_FLAG_STEM_MARGIN_DEG` | 历史标定（来源待补） |
| `_FLAG_STROKE_MIN_ROWS_DEG`（代码内常量，判据说明待补） | 0.056 | `flags.py::_FLAG_STROKE_MIN_ROWS_DEG` | 历史标定（来源待补） |
| `_FLAG_STROKE_SUPPORT_COLS_DEG`（代码内常量，判据说明待补） | 0.085 | `flags.py::_FLAG_STROKE_SUPPORT_COLS_DEG` | 历史标定（来源待补） |
| `_FLAG_WINDOW_DEG`（代码内常量，判据说明待补） | 1.40 | `flags.py::_FLAG_WINDOW_DEG` | 历史标定（来源待补） |

<a id="dots"></a>

## 附点

**回归样本**：`tests/score/locate/staff/test_dots.py`；ND p1 51/51；六兆年 m38 附点休止、m57 连音弧碎片反例

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 附点候选与左邻校验 | 独立小连通域（只去谱线行、不做结构掩膜）；面积 0.005–0.30 格²、边长 0.25–0.50 格、长宽比 0.5–2.0、填充率 ≥0.50（细弧碎片填充约 0.21）；点中心到左邻右缘 0.08–1.30 格、dy ≤0.55 格（休止锚点改按字形外接框纵向范围）；左邻必须是符头/休止或该点所属音符自己的 stem/beam/flag（结构→符头映射），否则丢弃；与符尾墨迹 bbox 外扩 0.12 格相交**且**紧贴被擦谱线行 ±1 px 的候选是跨线切断的符尾端头，丢弃；一个点只配一个锚点；**第二点禁用**（语料无双附点样本，恢复条件见 R-18） | `score/locate/staff/dots.py::_DOT_DX_DEG`/`_DOT_DY_DEG`/`_DOT_MIN_AREA_DEG2`/`_DOT_MAX_AREA_DEG2`/`_DOT_MAX_SIDE_DEG`/`_DOT_MIN_SIDE_DEG`/`_DOT_ASPECT`/`_DOT_LEFT_PAD_DEG`/`_DOT_FLAG_CLEAR_DEG`/`_DOT_LINE_ROW_PAD_PX`/`_DOT_FILL_MIN`（R-18） | 标定（m57 连音弧碎片填充 0.21 vs 真点 0.80） |
| `_DOT_ASPECT`（代码内常量，判据说明待补） | (0.5, 2.0) | `dots.py::_DOT_ASPECT` | 历史标定（来源待补） |
| `_DOT_DY_DEG`（代码内常量，判据说明待补） | 0.55 | `dots.py::_DOT_DY_DEG` | 历史标定（来源待补） |
| `_DOT_FILL_MIN`（代码内常量，判据说明待补） | 0.50 | `dots.py::_DOT_FILL_MIN` | 历史标定（来源待补） |
| `_DOT_FLAG_CLEAR_DEG`（代码内常量，判据说明待补） | 0.12 | `dots.py::_DOT_FLAG_CLEAR_DEG` | 历史标定（来源待补） |
| `_DOT_LEFT_PAD_DEG`（代码内常量，判据说明待补） | 0.08 | `dots.py::_DOT_LEFT_PAD_DEG` | 历史标定（来源待补） |
| `_DOT_LINE_ROW_PAD_PX`（代码内常量，判据说明待补） | 1 | `dots.py::_DOT_LINE_ROW_PAD_PX` | 历史标定（来源待补） |
| `_DOT_MAX_AREA_DEG2`（代码内常量，判据说明待补） | 0.30 | `dots.py::_DOT_MAX_AREA_DEG2` | 历史标定（来源待补） |
| `_DOT_MAX_SIDE_DEG`（代码内常量，判据说明待补） | 0.50 | `dots.py::_DOT_MAX_SIDE_DEG` | 历史标定（来源待补） |
| `_DOT_MIN_AREA_DEG2`（代码内常量，判据说明待补） | 0.005 | `dots.py::_DOT_MIN_AREA_DEG2` | 历史标定（来源待补） |
| `_DOT_MIN_SIDE_DEG`（代码内常量，判据说明待补） | 0.25 | `dots.py::_DOT_MIN_SIDE_DEG` | 历史标定（来源待补） |

<a id="rests"></a>

## 休止

**回归样本**：`tests/score/locate/staff/test_rests.py`；ND p1 22/22 休止字形门；六兆年 m31/m57 斜标负样本

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 休止检测带与尺寸 | 检测带 = 五线上下各 0.5 格（有 TAB 时下界再让开 `tabY0` 以上 1.0 格）；**只忽略已知谱线行（`staffLines` 中心 ±1 px）**，不用"整行覆盖"判据（多小节休止条本身能横跨大半个带）；字形高 1.0–3.6 格、宽 0.35–1.7 格、面积 ≥0.02 格² | `score/locate/staff/rests.py::_REST_BAND_PAD_DEG`/`_REST_TAB_PAD_DEG`/`_REST_LINE_ROW_PAD_PX`/`_REST_H_DEG`/`_REST_W_DEG`/`_REST_MIN_AREA_DEG2`（R-19） | 标定 |
| 休止碎片合并与两阶段裁决 | x 重叠 ≥45%（class-5 视频尺度 ≥30%：`_REST_MERGE_OVERLAP_VIDEO`=0.30、`_REST_VIDEO_DEG_MAX`=24，修 m55 点+斜钩碎片）、纵向间隙 ≤0.60 格；贴线容差 0.30 格；**跨出五线之外**（外扩 0.30 格）的块不是休止；**符干/带干符号**：连续 ≥3 列、每列墨迹（≤0.60 格间隙合并后）占块高 ≥80%、相邻列行程首尾差 0 px → 排除（八分音符的干+尾会被连成一块）。上下文排除（与符头净空 0.70 格、与符干/横梁净空 0.30 格）改由 `settle_rests` 按类别执行：`bar` 豁免；`rect_sits`/`rect_hangs` 只做结构否决、且优先于符头（rest-first 屏蔽框 = 其外接框，`rests.py::exclusion_boxes`）；`squiggle`/`hook` 只做符头否决；`unknown` 两者都做 | `score/locate/staff/rests.py::_REST_MERGE_OVERLAP`/`_REST_MERGE_GAP_DEG`/`_REST_LINE_SNAP_DEG`/`_REST_HEAD_CLEAR_DEG`/`_REST_STRUCTURE_CLEAR_DEG`/`_REST_INSIDE_PAD_DEG`/`_REST_STEM_MIN_COLUMNS`/`_REST_STEM_COLUMN_FILL`/`_REST_STEM_ALIGN_PX`（R-19） | 标定 |
| 休止类别判据 | `rect`：宽 0.8–1.6 格、高 0.18–0.60 格、填充 ≥0.82（整小节休止实测 0.845，其 bbox 含被擦谱线行）、宽高比 ≥1.8（半休止 41/19=2.16、全休止 40/21≈1.9，旧 2.0 漏全休止）；下沿贴**中线** = `rect_sits`、上沿贴**第 4 线** = `rect_hangs`，没贴到该贴的线（多为梁片）丢掉（本页半休止 41×19 px）；`squiggle`：高 ≥2.0 格且高宽比 ≥1.30（本页四分/附点四分休止 ~107 px 高）；`hook`：按最左墨迹相对主体左缘凸出 0.30 格的连续行段数数钩 1–3，同一钩的行段间隔 ≤2 行（本页八分休止 60 px 高）；`bar`：贯穿 ≥50% 盒宽、高 ≤2.5 格（本页休止条 627×69 px，含两端竖衬线）；**细直斜线**（滑弦/连音斜标）不是休止：主轴与水平 30–75°、墨迹到主轴 ≤0.12 格、长度 ≥0.9 格（六兆年 m31 的斜标 42×43 px、53° 曾被数成 2 钩 16 分休止，使小节假 overfilled）；认不准且宽 ≥0.60 格的给 `unknown`（更窄的竖条/旗笔画不是休止字形，直接丢） | `score/locate/staff/rests.py::_REST_RECT_W_DEG`/`_REST_RECT_H_DEG`/`_REST_RECT_FILL_MIN`/`_REST_RECT_ASPECT_MIN`/`_REST_SQUIGGLE_H_DEG`/`_REST_QUARTER_ASPECT_MIN`/`_REST_HOOK_PROTRUDE`/`_REST_HOOK_ROW_GAP_PX`/`_REST_BAR_WIDTH_RATIO`/`_REST_BAR_H_DEG`/`_REST_UNKNOWN_MIN_W_DEG`/`_REST_SLASH_ANGLE_DEG`/`_REST_SLASH_STRAIGHT_DEG`/`_REST_SLASH_MIN_LEN_DEG`（R-19） | 标定（六兆年 m31/m57 斜标、m38 附点休止） |
| `_REST_BAR_H_DEG`（代码内常量，判据说明待补） | 2.5 | `rests.py::_REST_BAR_H_DEG` | 历史标定（来源待补） |
| `_REST_BAR_WIDTH_RATIO`（代码内常量，判据说明待补） | 0.50 | `rests.py::_REST_BAR_WIDTH_RATIO` | 历史标定（来源待补） |
| `_REST_HOOK_PROTRUDE`（代码内常量，判据说明待补） | 0.30 | `rests.py::_REST_HOOK_PROTRUDE` | 历史标定（来源待补） |
| `_REST_HOOK_ROW_GAP_PX`（代码内常量，判据说明待补） | 2 | `rests.py::_REST_HOOK_ROW_GAP_PX` | 历史标定（来源待补） |
| `_REST_H_DEG`（代码内常量，判据说明待补） | (1.0, 3.6) | `rests.py::_REST_H_DEG` | 历史标定（来源待补） |
| `_REST_INSIDE_PAD_DEG`（代码内常量，判据说明待补） | 0.30 | `rests.py::_REST_INSIDE_PAD_DEG` | 历史标定（来源待补） |
| `_REST_LINE_ROW_PAD_PX`（代码内常量，判据说明待补） | 1 | `rests.py::_REST_LINE_ROW_PAD_PX` | 历史标定（来源待补） |
| `_REST_LINE_SNAP_DEG`（代码内常量，判据说明待补） | 0.30 | `rests.py::_REST_LINE_SNAP_DEG` | 历史标定（来源待补） |
| `_REST_MERGE_GAP_DEG`（代码内常量，判据说明待补） | 0.60 | `rests.py::_REST_MERGE_GAP_DEG` | 历史标定（来源待补） |
| `_REST_MERGE_OVERLAP_VIDEO` | 0.30 | `rests.py::_REST_MERGE_OVERLAP_VIDEO` | 打上花火视频 m55：点+斜钩实测约 30% x 重叠，45% 拒收导致拆成两个休止；class-3 仍用 0.45 |
| `_REST_VIDEO_DEG_MAX` | 24.0 | `rests.py::_REST_VIDEO_DEG_MAX` | 视频尺度门控（与 `_VIDEO_RHYTHM_DEG_MAX` 同口径） |
| `_REST_MIN_AREA_DEG2`（代码内常量，判据说明待补） | 0.02 | `rests.py::_REST_MIN_AREA_DEG2` | 历史标定（来源待补） |
| `_REST_QUARTER_ASPECT_MIN`（代码内常量，判据说明待补） | 1.30 | `rests.py::_REST_QUARTER_ASPECT_MIN` | 历史标定（来源待补） |
| `_REST_RECT_ASPECT_MIN`（代码内常量，判据说明待补） | 1.8 | `rests.py::_REST_RECT_ASPECT_MIN` | 历史标定（来源待补） |
| `_REST_RECT_FILL_MIN`（代码内常量，判据说明待补） | 0.82 | `rests.py::_REST_RECT_FILL_MIN` | 历史标定（来源待补） |
| `_REST_RECT_H_DEG`（代码内常量，判据说明待补） | (0.18, 0.60) | `rests.py::_REST_RECT_H_DEG` | 历史标定（来源待补） |
| `_REST_SLASH_ANGLE_DEG`（代码内常量，判据说明待补） | (30.0, 75.0) | `rests.py::_REST_SLASH_ANGLE_DEG` | 历史标定（来源待补） |
| `_REST_SLASH_MIN_LEN_DEG`（代码内常量，判据说明待补） | 0.9 | `rests.py::_REST_SLASH_MIN_LEN_DEG` | 历史标定（来源待补） |
| `_REST_SLASH_STRAIGHT_DEG`（代码内常量，判据说明待补） | 0.12 | `rests.py::_REST_SLASH_STRAIGHT_DEG` | 历史标定（来源待补） |
| `_REST_SQUIGGLE_H_DEG`（代码内常量，判据说明待补） | 2.0 | `rests.py::_REST_SQUIGGLE_H_DEG` | 历史标定（来源待补） |
| `_REST_STEM_ALIGN_PX`（代码内常量，判据说明待补） | 0 | `rests.py::_REST_STEM_ALIGN_PX` | 历史标定（来源待补） |
| `_REST_STEM_COLUMN_FILL`（代码内常量，判据说明待补） | 0.80 | `rests.py::_REST_STEM_COLUMN_FILL` | 历史标定（来源待补） |
| `_REST_STEM_MIN_COLUMNS`（代码内常量，判据说明待补） | 3 | `rests.py::_REST_STEM_MIN_COLUMNS` | 历史标定（来源待补） |
| `_REST_TAB_PAD_DEG`（代码内常量，判据说明待补） | 1.0 | `rests.py::_REST_TAB_PAD_DEG` | 历史标定（来源待补） |
| `_REST_UNKNOWN_MIN_W_DEG`（代码内常量，判据说明待补） | 0.60 | `rests.py::_REST_UNKNOWN_MIN_W_DEG` | 历史标定（来源待补） |
| `_REST_W_DEG`（代码内常量，判据说明待补） | (0.35, 1.7) | `rests.py::_REST_W_DEG` | 历史标定（来源待补） |

<a id="ties"></a>

## 连音

**回归样本**：`tests/score/locate/staff/test_ties.py`；六兆年跨小节 tie 回放

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| `_INK_LEVEL`（代码内常量，判据说明待补） | 0.5 | `ties.py::_INK_LEVEL` | 历史标定（来源待补） |
| `_TIE_BASE_OFFSETS_DEG`（代码内常量，判据说明待补） | (0.20, 0.30, 0.40, 0.50, 0.60, 0.70) | `ties.py::_TIE_BASE_OFFSETS_DEG` | 历史标定（来源待补） |
| `_TIE_CURVATURE_DEG`（代码内常量，判据说明待补） | tuple(round(0.15 + 0.05 * index, 2) for index in range(18)) | `ties.py::_TIE_CURVATURE_DEG` | 历史标定（来源待补） |
| `_TIE_DY_DEG`（代码内常量，判据说明待补） | 0.30 | `ties.py::_TIE_DY_DEG` | 历史标定（来源待补） |
| `_TIE_MAX_GAP_DEG`（代码内常量，判据说明待补） | 26.00 | `ties.py::_TIE_MAX_GAP_DEG` | 标定（六兆年 m69 跨 3 拍长连音实测约 24 格；再长不认，防远处装饰弧误连） |
| `_TIE_MIN_GAP_DEG`（代码内常量，判据说明待补） | 0.80 | `ties.py::_TIE_MIN_GAP_DEG` | 历史标定（来源待补） |
| `_TIE_MIN_HIT`（代码内常量，判据说明待补） | 0.65 | `ties.py::_TIE_MIN_HIT` | 历史标定（来源待补） |
| `_TIE_SAMPLES`（代码内常量，判据说明待补） | 30 | `ties.py::_TIE_SAMPLES` | 历史标定（来源待补） |
| `_TIE_WINDOW_DEG`（代码内常量，判据说明待补） | 0.10 | `ties.py::_TIE_WINDOW_DEG` | 历史标定（来源待补） |

<a id="tab"></a>

## TAB 字形

**回归样本**：`tests/score/locate/tab/test_glyphs.py`；六兆年 128/128 块（`tests/corpus/test_tab_machine.py`）、m34/m146 括号与连音弧块（`tests/corpus/test_t4_symbols.py`）

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| TAB 线数 | {4,5,6} | `score/locate/tab/lines.py::TAB_COUNTS` | 历史标定（来源待补） |
| TAB 等距容差 | 0.25 | `score/locate/tab/lines.py::_TAB_SPACING_TOL` | 历史标定（来源待补） |
| TAB 数字扫描 | 灰度跨度 ≥8；带外扩 0.5 弦距；字形宽 0.15–0.80、高 0.45–1.00、面积 ≥0.03 弦距²；两位合并间隙 0.35；定弦容差 0.5 弦距；单块字形数 ≤2 | `score/locate/tab/digits.py::_*`（不抹弦线，只用线位置定弦） | 历史标定（来源待补） |
| TAB 括号品数 | 细窄字形宽 ≤0.35 弦距、高 0.85–1.60 弦距（高度把矮窄的品数 `1` 排除）；左右括号**各自**剥离：剥到任一个就标 `tied`，另一个被裁片边界/合并吃掉也不影响（六兆年 m34 左括号被 headerX1 派生边界切掉）；括号不计字形数 | `score/locate/tab/digits.py::_PAREN_*`、`score/locate/tab/digit_scan.py::_PAREN_*` | 标定（六兆年 m34 `(9)`；ND m72 `(3)` 右括号高 0.89 弦距） |
| 滑弦斜线剔除（C1e） | 同弦候选里，高度 < 同弦中位高 × `_SLIDE_MAX_HEIGHT_RATIO`=0.82 且宽 ≥ 高 × `_SLIDE_MIN_WIDTH_RATIO`=0.90 → 判为 `/`/`\` 滑弦斜线，在并块前剔除；防止斜线与 `11` 连成 3 字形组被 `_MAX_GLYPHS` 整组丢弃（打上花火第 1 页 m19） | `score/locate/tab/digit_scan.py::drop_slide_marks`、`score/locate/tab/digit_scan.py::_SLIDE_MAX_HEIGHT_RATIO`、`score/locate/tab/digit_scan.py::_SLIDE_MIN_WIDTH_RATIO` | C1e 真图：m19 TAB `2 4 11 9` 中 `/` 高 0.72 弦距 vs 数字 0.92；修后 page1 note 88/88、audit=0 |
| 字形切分尺寸 | 宽 0.12–0.90 弦距、高 0.45–1.05 弦距、面积 ≥0.025 弦距²；**局部投票擦线**：线厚=裁片线行暗列纵向行程 20 分位（实测参数；无墨退化 1 px），只在线行 ±1 行走廊擦「列向行程 < `_LINE_KEEP_RUN_RATIO`(3.0)×线厚」的像素，数字竖笔画保留，**不做闭运算**；每块 1–2 个字形 | `score/locate/tab/glyphs.py::_GLYPH_*`、`_LINE_KEEP_RUN_RATIO`（R-14） | 标定 |
| 字形归一化 | 等比 letterbox 到 16×24 画布、高斯 σ=0.8、余弦相似度 | `score/locate/tab/glyphs.py::_CANVAS_WIDTH`/`_CANVAS_HEIGHT`/`_BLUR_SIGMA`（R-14） | 推导 |
| 字形库投票 | kNN k=5（类内 top-k 相似度均值）、每类 ≥3 样本、accept score 0.80、accept margin 0.02；不足 → abstain。比对前对归一化画布做 **±1 px 平移变体（9 个）**，每个样本取变体间最大相似度再入类均值：抗 1 px 分割抖动（m34 普通 `9` 的 bbox 宽 33 vs 邻居 32，归一分母 16/32→16/33，旧口径 0.800 压线 abstain） | `score/locate/tab/glyphs.py::_KNN_K`/`_MIN_SAMPLES_PER_CLASS`/`_ACCEPT_SCORE`/`_ACCEPT_MARGIN`/`_translation_variants`（R-14） | 标定（六兆年 m34/m146） |
| 字形库清理 | 类 medoid 相似度 <0.55 的样本删除（一轮）；类样本 ≤3 不动 | `score/locate/tab/glyphs.py::_CLEAN_MEDOID_SIMILARITY`（R-14） | 历史标定（来源待补） |
| 字形标签集 | `0`–`9` 与 `X`（闷音/哑音）：同一分类链；X 是闷音占位（只记品数槽位、没有音高，dead_note） | `score/locate/tab/glyphs.py::DIGIT_LABELS`/`MUTE_LABEL`（R-14） | 历史标定（来源待补） |
| 字形模板资产 | `assets/glyphs/*.svg`（GP 导出谱面共用的刻印字体；标签来自真值审计后的干净字形，X 来自真实闷音样本）；单套、不做字体判定 | `score/locate/tab/glyph_svg.py::DATA_DIR`（R-14） | 历史标定（来源待补） |
| 字形模板渲染 | SVG 画布 `100×100`、渲染高 `64 px`；每类加 3 个笔画粗细先验（阈值 0.25/0.35/0.50：0.70 会把细笔画蚀掉、类内相似度低，把 kNN 类均值拖到 accept 边界） | `score/locate/tab/glyph_svg.py::SVG_CANVAS`/`RENDER_HEIGHT`、`glyphs.py::GlyphLibrary.add_priors`（R-14） | 标定（六兆年 m34/m146） |
| 数字周围斜线 | 角度 20°–75°、长度 ≥0.5 弦距、到数字横向间隙 ≤1.2 弦距；线段与数字块重叠 >50% 不算 | `score/locate/tab/slides.py::_SLIDE_*`（R-11） | 历史标定（来源待补） |
| TAB 数字墨迹包含 | 干净单字形当模板；模板墨迹被覆盖 ≥0.90 即认数字（多余墨迹不扣分）；尺寸上限 3.0×2.2 格、面积 0.80 格²；同域多数字 NMS 0.5 格 | `score/locate/tab/digits.py::_TEMPLATE_*` | 推导 |

### 未接线的符号族（样本门槛未达标，T4a/T4d）

样本数口径见 `out/tmp/t0/table2_symbols.md`（T0 普查）：**留出页（gallery）的样本不算非留出**。

| 符号族 | 非留出真图样本 | 决定 |
|---|---|---|
| X 符头（五线谱上的闷音符头） | 2（六兆年 m12/m45；TAB 块机器标签 2 个 mute 与真值一致） | **不接线**（2 < 3）；读小节仍按可疑小节走模型复核 |
| tuplet（三/五/六连音） | 0（四曲逐拍 tick 无异常；gallery 的 107 拍是留出页） | **不接线**，只留证据 |
| 多声部 | 0（四曲 + gallery 的 alphaTab maxVoices 全为 1） | **不接线**（无需求） |

<a id="printed-numbers"></a>

## 印刷小节号链（`score/locate/staff/numbers.py`，M1）

**回归样本**：`tests/score/locate/staff/test_numbers.py`（合成图五道闸 + 负样本）；
`tests/corpus/test_measure_numbers.py`（ND/Клетка/六兆年/老人与海 + 打上花火页 1，只报告/轻断言）。
真图实测（M1）：打上花火页 1 号链 `1,17..23,25..33,45..51`（16/2/12 休止计数全部排除）；
四曲首页各自读出印刷号链，ND 首页 `1,6,7,8,...`（见报告）。

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 位置带 | 号**底边**在五线谱最上线以上 **0.35–3.0 格**（计划写 0.5，但四曲/花火实测 0.45–0.51 会卡边界，下界放到 0.35）；宽搜带 0.2–3.6 用于记录 `number_off_staff` | `score/locate/staff/numbers.py::_NUMBER_BAND_*`、`_NUMBER_SEARCH_*`、`_LINE_ROW_PAD_PX` | M1 真图实测 |
| 小节线锚定 | 号中心距锚点：非首小节 `abs(x−box.x0) ≤0.5 格`；每系统首小节印在谱号区右侧，给 `[headerX1−0.5, headerX1+4.0]` 格窗口；一条线只配一个号 | `_NUMBER_ANCHOR_TOL_DEG`、`_NUMBER_FIRST_WINDOW_DEG` | M1（花火首号 x=headerX1+3.3 格；ND/Клетка +0.6 格） |
| 字形/字号 | 0–9 模板（复用 `skeleton.TEXT_DIGITS`，accept 0.75）；单字高 **0.6–1.0 格**、宽高比 0.12–0.90、面积 ≥0.008 格²；多位数字同底边 y（≤0.15 格）、同高（≤10%）、字距 ≤0.6 格、1–4 位、非 0 开头 | `_NUMBER_GLYPH_*`、`_NUMBER_MERGE_*`、`_NUMBER_MAX_DIGITS`、`_NUMBER_DIGIT_ACCEPT` | M1；负样本：花火 `16/2/12`（高 2.3–2.6 格大号休止计数）、速度/排练大号数字 |
| 链校验 | 页码序严格递增；相邻差 >1 只记**待解释跳变**（M2 用休止条证据确认），不级联丢后续号；遇到回退时丢"孤立大跳变"而不是丢后面的正常号（如误收 96 不毁 1/17/18）；重复/倒序记 `number_chain_broken` | `score/locate/staff/numbers.py::_chain_checked` | M1 + Lead 风险 #3 |
| 结构对账 | `后系统首号 − 前系统首号 == 前系统小节框数`（有休止条时交给 M2 加 count）；不等记 `number_vs_count_mismatch`（保留号不猜） | `_structure_checked` | M1 |
| 原因码 | `number_off_staff`/`number_no_barline`/`number_size_out_of_band`/`number_chain_broken`/`number_vs_count_mismatch` | `REASON_*` | 计划 M1 |
| 判据常量总表 | 上表所有数值常量（位置带/锚定/字号/分组/链校验） | `score/locate/staff/numbers.py::_*` | M1 |

**负样本清单（M1 实测，≥3/类除页码外）**：速度/排练大号数字（ND 首页 5、老人与海 3 个系统级大号）；TAB 品数（四曲所有 TAB 带，位置带外）；多小节休止大号计数（花火 `16/2/12` 三处，字号带外）；连音/技巧数字（六兆年 `(9)` 等，TAB 带内）；页码/UI——class-3 非留出语料**没有样本（0<3）**，按样本门槛只记录、不为其调参。

**多小节休止反推（M2，`numbers.py::multirest_from_chain`/`merge_multirest`）**：

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 反推成立条件 | 相邻两个**可信**号（前者小节上方有休止计数大号字形证据）+ 中间仅一条休止条 → `count = 号差`；页首/页末单边号不反推 | `score/locate/staff/numbers.py::multirest_from_chain`（RD-12/AS-05） | 打上花火页1：1→17 反推 16、23→25 反推 2、33→45 反推 12 |
| 合并策略 | **只补既有 multiRest 的缺段**（从零不建，避免改四曲行为）；同段条数冲突保留旧值、发 `skeleton.multirest_conflict` warn | `merge_multirest` | M2；冲突只报警不阻断 |
| 证据落点 | 链报告/`gridUncertain` 写 `printed-chain.json` 与 `printed.chain` 事件，不进 judgements（保护干净基线）；装配端 A7/A9 对账在 `IR.judgements` | `cli/stage_locate.py`/`cli/stage_skeleton.py`/`score/assemble.py` | M2/M3 |

<a id="class5-input"></a>

## class-5 播放器截图输入净化（`score/locate/class5.py`，C1）

只由 `--class 5` 的 locate 路径调用（`stage_locate.py`）；class-3 路径不 import、不运行，四曲 16 sha 以此为准。
**样本限制**：class-5 只有打上花火第 1 页（sys01–04，帧 1/2 的 4 条 guidance 带）有真值；其余帧同页但不算独立样本。
按计划门槛，本组判据只对第 1 页接线，回退条件见行内。

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| UI 画像/掩码 | 彩色覆盖：通道极差 ≥ `_UI_COLOR_SPREAD_MIN`=28 且亮度 ≥ `_UI_COLOR_VALUE_MIN`=110；深色条：整行灰度均值 < `_UI_DARK_ROW_MAX`=70（按整行均值判，不要求行覆盖率）；播放头：整列近白占比 ≥ `_UI_PLAYHEAD_MIN_COVER`=0.45 且列宽 ≤ `_UI_PLAYHEAD_MAX_WIDTH_PX`=6 px。掩码只记"无证据"，**不改谱面像素、不参与音符/时值** | `score/locate/class5.py::_UI_*`、`ui_profile` | C1 帧 1/4 实测（黄高亮彩色占比 p1=0.158；播放头/水印/标题条覆盖） |
| 小节线闭合 | 谱表段竖线墨迹覆盖 ≥ `_BARLINE_MIN_STAFF_COVER`=0.75、线宽 ≤ `_BARLINE_MAX_THICKNESS_DEG`=0.40 格；TAB 段可见覆盖 ≤ `_BARLINE_TAB_VISIBLE_MAX`=0.30；竖线墨迹 run 必须贯穿整组谱表线（`_BARLINE_STAFF_RUN_MIN`=0.95，符干从第 2 条线起会被拒）；TAB 横线带内候选列 ±`_BARLINE_WHITE_SEARCH_DEG`=2.0 格窗的白控件覆盖 ≥ `_BARLINE_WHITE_COVER_MIN`=0.45 才算"被遮挡"。**一条竖线只闭合一次**，只写证据（`class5.json`、`class5.ui` 事件），不猜音符 | `class5.py::_BARLINE_*`、`barline_closures` | 打上花火 4 帧：sys7 右端 x≈2475 谱表 cover=1.0/TAB 0.09–0.17/白控件 0.497 → 唯一闭合；sys12 x=2009 符干（run 从第 2 线起、超底线）与黄高亮底衬均被拒 |
| 白控件闭合的消费方 | 只有距系统右端 ≤ `_BARLINE_RIGHT_EDGE_TOL_DEG`=1.5 格、且与最后小节框宽度 ≥ `_BARLINE_MIN_NEW_MEASURE_DEG`=2.0 格的闭合才建 `MeasureBox(index=0)`；在 `page.locate(..., class5_closures=True)` 的 `_assemble_pageset` 之前调用，全局编号仍由唯一编号点重排。帧对齐的内部 locate 不传该开关 | `class5.py::close_measure_boxes`；`score/locate/page.py::locate`；`cli/stage_locate.py` | 整曲拼页 68→69 格（sys7 补出 display39/印刷 66）；class-3 路径 `class5_closures` 默认 False，16 sha 不变 |
| 白色不透明控件 | 近白：min RGB ≥ `_WHITE_CTRL_MIN_VALUE`=250；低彩度：通道极差 ≤ `_WHITE_CTRL_MAX_CHROMA`=16；成块面积 ≥ `_WHITE_CTRL_MIN_AREA_PX`=300 px；**页底 median ≥ `_WHITE_BACKDROP_MAX`=250 的白底页不找白控件**。白控件只当"无证据"，不改谱面像素；黄色半透明高亮**不算**遮挡证据（旧掩码把它算进去导致符干假闭合） | `score/locate/class5.py::_WHITE_*`、`white_control_mask` | 打上花火 4 帧实测：右下角水印填充 253 vs 页底 243；sys7 x≈2474–2476 TAB 被该水印压到 0.09–0.17 |
| 视频尺度印刷号 | 仅 `read_printed_chain(video_scale=True)`（class 5）：字号带 0.95–1.45 格（实测数字高 1.12–1.24 格）、位置带下界 0.30 格、多位数字合并 0.80 格/高差 25%/底边差 0.25 格、数字 accept 0.62、锚点容差 0.65 格。视频尺度下先按字号带预滤连通域再分组（1×6 px 斑点不能毁掉整号）；号链按页自算冷色 UI 掩码（`text_ui_mask`：彩色且 B≥R 的播放头/冷色覆盖当"无证据"，黄色高亮底衬下被染色的印刷墨迹不剔）。**不收 TAB 品数/速度数字**：搜索带仍只在五线谱最上线以上，且位置带/字号带排除休止计数大号（2.5 格） | `score/locate/staff/numbers.py::_NUMBER_VIDEO_*` 与 video_scale 分支；`class5.py::text_ui_mask` | C1 第 1 页 sys01–04 真图门 24/24；整曲链 1..107 含 66/72/104（72 斑点预滤、104 蓝播放头粘连拆分） |
| 拼页（class-5 整曲） | 按 `PageAssembly.bands` 逐带全宽裁切、顺序堆叠；白缝 `_GAP_PX`=40 px（页首/带间/页尾）；**首带保留帧顶**（上界 0，其余带 `band_top..band_bottom`），让标题条/`♩=96` 进骨架 header 裁片。只做机械裁切粘贴，不改谱面像素 | `score/class5/stitch.py::_GAP_PX`、`stitch_pages`；`cli/stage_input.py::stage_class5_stitch` | 打上花火 4 帧：13 系统拼页 2560×5374；tempo 由 120（defaulted）恢复 `♩=96`（read） |
| 图像级滚动拼页（≥5 帧） | 仅 `frames≥5` 且偏移可靠时启用：中央区域二值行投影 → 相邻帧归一化相关求纵向位移；无重叠内容时用图像谱线组间距把后帧首系统接在前帧末系统之后；重叠区按"最小墨迹行"选白缝硬切（单源，不做像素混合）；`STITCH_CACHE_VERSION`=4。偏移不可靠或帧数<5 继续走 `PageAssembly.bands` 旧路径 | `score/class5/scroll.py::estimate_offsets/stitch_scroll`；`score/class5/stitch.py` | 雨爱 7 帧：旧路径 23 系统/152 小节 → **17 系统/85 小节**，重复系统/黑边消失；打上花火 4 帧仍走旧路径，页 1 验收不变 |
| 多小节休止条竖向位置 | `bar` 休止条只画在谱表行带 `staffLines[0]..[-1]` 或 TAB 行带内；落在这两带之外边距的细长墨线（谱线抗锯齿残留/连音弧）不是休止条 | `score/locate/staff/rests.py::_bar_vertical_ok`、`find_rests` | 打上花火整曲拼页 sys4 m48：谱表上方 6 px、2 px 厚、318 px 宽的残留墨线曾被判成假多小节休止，导致该小节整段进模型兜底；修复后几何读回 half+eighth+dottedQuarter |
| class-5 多小节休止（整曲） | 计数字形只给"这里有休止条"的证据（`read_count_glyph present`），条数用印刷号链差求（段首自己号→下一可信号；缺号用前后号夹）；class-5 且号链覆盖 ≥ `MULTIREST_MIN_COVERAGE`=0.75 时跳过 structure 模型调用；任何来源的段都要过"计数字形存在"闸（补格后模型 row7m5/count6 假段被拒）。`skeleton.source.multiRest=count_glyph` | `cli/stage_skeleton.py::_apply_count_multirest`；`score/skeleton_cv.py::count_glyph_boxes`/`multirest_from_counts`/`chain_coverage_ok` | 整曲 4 段 (display 1/8/17/45，计数 16/2/12/12) → 69+38=107 小节；页 1 3 段；class-3 分支不变 |
| class-5 节奏补正只补可疑 | TAB 补充窗口重读只覆盖"不干净"的小节（`status!="ok"` 或拍和不自洽）；干净小节保留基础几何读数，避免重读时休止被判 unknown 反而推进模型兜底 | `score/rhythm_second_opinion.py::refine_rhythms_with_tab_onsets`/`_clean` | 打上花火整曲页 m31（display15）：基础读 eighth 休止、补充窗口重读 unknown；修复后不再整小节兜底 |
| 视频尺度短梁像素下限 | 低 deg（≤ `_BEAM_HOOK_VIDEO_DEG_MAX`=24）：短梁宽度上限用 `max(1.25 格, `_BEAM_HOOK_MAX_WIDTH_RATIO`=2.2×厚度)`，层间白缝上限用 `max(0.30 格, `_BEAM_HOOK_VIDEO_GAP_MIN_PX`=14 px)`，**短梁厚度下限降到 `_BEAM_HOOK_VIDEO_MIN_THICKNESS_PX`=2.5 px**（视频第二道梁只有 3 px，主梁 11 px）；class-3（deg≈35.5）不走该分支 | `score/locate/staff/beams.py::_BEAM_HOOK_MAX_WIDTH_RATIO`/`_BEAM_HOOK_VIDEO_*`；`beam_detect.py::hook_beams` | C1d：d13 缺的第二道短梁（x610–627、3 px 厚）被收回，m29/m31 的 16 分修正；class-3 门 4/4 sha 不变 |
| class-5 读数合并（C1b） | 仅 `input_class==5` 生效，class-3 继续 `merge_suspicious`（字节级不变）。几何可疑原因 ⊆ `{block_abstain, onset_beat_mismatch}` 且无 sum/rhythm/tie 原因 → **保留几何时值/tie 骨架**，模型只提供块值（弦/品）：模型音符拍数 ≥ 几何发声拍数时逐拍换值（模型漏读静默后半时跳过静默拍消费），并刷新 tie 后半复制值；仍缺"空拍"→ 退回模型整读；sum/rhythm/tie 类原因 → 模型整读。原因列表为空 → 原样保留几何 | `score/read_merge.py::enabled`/`merge_class5_reads`；`cli/stage_read.py` 的 `read.class5.merge` 事件（hybrid 与 model 两条路径都接） | C1b/C1c 真图门：打上花火页 1 `string_fret 78→79（C1b）→82/88（C1c）`、`bars_add_up 46→49/51`、`alignment 51/51`、`multiRest` 仍 16/2/12；合成用例 `tests/score/test_class5_merge.py` 12 条 |
| class-5 视频尺度节奏补正（C1c） | 仅 `deg≤` `_VIDEO_RHYTHM_DEG_MAX`=24（class-3 deg≈35.5 不进入）：①用 TAB anchor 走 R-20 **补充窗口**补回被"符头+附点粘连/基础带弃用"漏掉的符头（打上花火页 1 d6 的附点四分实测）；②tie 后半 + 无横梁 + `flag_hooks:3` 时按八分处理（视频帧 tie 弧穿过符干自由端被符尾计数误判成 16/32 分，d7 实测），`_VIDEO_TIE_FLAG_HOOKS`=3；③重建 rhythm cache 供 verify 复用；④**整页二次读**：系统带裁切的 `adaptive_cut` 与整页可能差 1 个灰度级，把八分休止判成 `rest_unknown`（打上花火视频页 1 m31 实测：带内 cut=185 判 unknown、整页 cut=184 判 eighth）——只对 `rest_unknown` 的小节用整页灰度重读同一系统，**仅当重读 `status=ok` 且拍和自洽才采纳**，否则保留原读（不猜时值） | `score/rhythm_second_opinion.py::refine_rhythms_with_tab_onsets`；`cli/stage_read.py` class-5 分支 | 样本：打上花火视频页 1 m31（**1 小节**，修前走模型兜底拍和 5280；修后几何读+模型块值，拍和 3840 与 truth 一致）+ 合成 band/整页二次读用例；class-3 不进该分支。**回退条件**：class-3 任一读数变化、或视频尺度出现"整页读覆盖带读反而更差"的留出样本 → 移除 ④ |
| class-5 裁片 deg 校正（C1d） | class-5 单系统条带裁片的 `crop_plan` 会把 crop 高度当 4 格（实测 **59.8 倍**），导致 `build_reads` 的 onset 配对/贴梁容差被放大；`fix_task_deg(pageset, tasks)` 用 pageset 谱线间距重写 `task.crop.deg`（仅 class-5） | `score/locate/class5.py::fix_task_deg`；`cli/stage_read.py` | C1d：d7 末附点四分音符恢复、m22 由 0→3 音符；页 1 指标跃到 82→87/88 |
| class-5 超薄第二道短梁（C1d） | 视频帧第二道短梁只有 3 px 厚（主梁 11 px），低于全局梁厚下限 6 px；低 deg 分支短梁厚度下限降到 `_BEAM_HOOK_VIDEO_MIN_THICKNESS_PX`=2.5 px（其余宽度/白缝条件同 C1c） | `score/locate/staff/beams.py::_BEAM_HOOK_VIDEO_MIN_THICKNESS_PX`；`beam_detect.py::hook_beams` | C1d：d13/d15 缺的短梁收回，m29/m31 的 16 分与求和修正；class-3 门 4/4 sha 不变 |
| class-5 页 1 收尾结果（C1d/C1e） | 目标 `string_fret ≥86/88、audit barErrors≤1` **达标并修满**：C1e 滑弦斜线剔除后 `string_fret 88/88`、`bars_add_up 51/51`、`audit barErrors=0`、`alignment 51/51`、`multiRest` 16/2/12、`printed` 51 非空；剩 **1 个 note 值差**（m19 的 tie 链块值，已知限制，未猜） | `out/tmp/c1d/run`（IR/events/audit）；`out/tmp/c1d/diagnose_d7.py`/`d13_segments.py`；样本限制：仅第 1 页有真值，其余帧同页不算独立样本；回退条件：class-3 四曲 16 sha 任一变化、页 1 指标低于 C1c（82/88）或误配 tie/deg 证据 → 回退 C1d 的 deg 校正/薄梁下限 | C1d 真图门（2026-11-09） |
| class-5 剩余缺口（C1c 记录 → C1d 收尾） | C1c 中间值 `string_fret 82/88、barErrors=2`（m22 d7 / m29 d13 / m31 d15）；C1d 用「裁片 deg 校正 + 超薄第二梁」把 m22/m29/m31 全部修正，页 1 到 **87/88、bars 51/51、barErrors=0**，仅余 1 个 note 值差（m19 tie 链块值，已知限制，未猜） | `out/tmp/c1c/run`（C1c 中间）、`out/tmp/c1d/run`（C1d 收尾）、`out/tmp/c1c/diagnose.py`/`symbols.py`；回退条件：class-3 四曲 16 sha 任一变化、页 1 指标低于 C1c（82/88）或 tie/deg 证据被误用 → 回退 C1d 两项 | C1c→C1d 诊断（2026-11-09） |

| class-5 灰度路径统一（v4） | class-5 视频尺度（deg≤24）的几何池与节奏补正先做彩色/UI 置白（`detection_gray`）再算 page cut / band cut；class-3（deg≈35.5）仍走 plain L；数组输入（测试/回放）自动退回旧 `_gray` | `score/rhythm_second_opinion.py::_bands_iter` / `refine_rhythms_with_tab_onsets`；`score/locate/page.py::detection_gray` | 打上花火 4 帧回放：band cut 185→186、m87 的 band 版变 clean 并被双 cut 共识采纳；string_fret 299→300/300、bars 105→106、audit barErrors 2→1；class-3 四曲基准不变 |
| class-5 双 cut 共识（P0b） | 每系统 page cut 与旧 band cut 两次读、逐小节 clean 共识（page clean 留 page；page 不 clean 且 band clean 采纳 band；都 clean 不同留 page 记 disagreement；都不 clean 留 page）；整页 rest_unknown 二次读保留 | `score/rhythm_second_opinion.py::refine_rhythms_with_tab_onsets`；cache 版本 8 | 打上花火回放 `band_adopted=[49,55]`（m87/m58 类）、m31 保持；pinned-cut 测试锁"传 cut 不调 adaptive_cut" |
| class-5 灰度观测二次读（P1b） | 仅 class-5；每页 `observe(gray)` 一次，质量门 `bimodal=False` 整页跳过；对几何 abstain/sum 不齐的目标小节所在系统，用 `normalized()` + `cut=obs.cut` 重读同一系统，仅 `status=ok & sumMatches` 才替换目标小节，其余原样 | `score/locate/ink.py`；`score/class5/ink_read.py::refine_with_ink`；`cli/stage_read.py` 事件 `read.class5.ink` | 真实 4 帧回放：targets 9、adopted `[31]`（display31=m58 补齐为拍和自洽的 tie 链）；quality `bimodal=True, inkFraction=0.0914, contrastP99=1.0`；**样本只有 1 曲 1 页，参数待标定**；回退：页 1 或四曲降级 → stage_read 去掉调用；observe 前已做彩色/UI 置白（`detection_gray`，测试锁深色彩色覆盖不被当墨；player_ui 案例 observe weak self-F1 0.80 vs legacy 0.44） |
| class-5 多帧一致性拼页（P2，默认关闭） | 4 帧行墨量投影互相关求位移 + 列墨量投影一致度验证 → 完整覆盖带取 RGB 中值；覆盖不足/分数低/尺寸不符回退来源帧；`stitch_pages(..., consensus=)`；`STITCH_CACHE_VERSION`=4；生产 `_CONSENSUS_ENABLED=False` | `score/class5/consensus.py`；`score/class5/stitch.py`；`cli/stage_input.py`；常量 `DEFAULT_MIN_SCORE`=0.90 / `DEFAULT_MIN_AGREEMENT`=0.85 / `DEFAULT_MIN_SAMPLES`=2 / `_FAINT_MARGIN`=0.25 / `_PROFILE_SMOOTH`=3 | 合成 4 帧：整页 MSE 543→151、移动水印行 4558→33（机制成立）；真实 4 帧：13 带仅 3 带完整覆盖且 2 带为**曲内重复段误配**（列一致度 0.957 vs 真同系统 0.996），开启后逐页评测从 107 小节掉到 84 → **默认关闭**；开启需 align 侧跨帧系统映射/更强内容验证；真实内容模拟（ND 页 1 → 4 帧）假匹配 score 中位 0.994/agreement 0.930，**19/37 过默认阈值** → 盲匹配不可靠（CASES-AND-DOCS.md） |

**回退条件**：class-3 四曲 16 sha 出现任何变化、或 class-5 第 1 页 UI 掩码误盖谱面/小节线闭合产生假闭合、或后续非留出 class-5 页面证伪 → 移除 `stage_locate` 的 class5 分支（`_class5_evidence`/`video_scale`）即可完全回退。

**帧对齐/去重判据（C2，`score/class5/align.py`）**：

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 印刷号优先 | 帧按每帧最小可信号排序（`_order_frames`）；同号系统按 keep 打分去重（`_keeper_score`） | `align.py::_order_frames`/`_keeper_score` | C2；号缺失时按输入顺序兜底 |
| 谱线匹配容差 | 系统谱线顶/底行位置差 ≤ `_SYSTEM_MATCH_TOL_DEG`=0.6 格，且至少 `_MIN_SYSTEM_MATCHES`=2 条匹配 | `_SYSTEM_MATCH_TOL_DEG`、`_MIN_SYSTEM_MATCHES` | C2 合成+真实 4 帧 |
| 重叠位移下限 | 帧边界系统位移绝对值 ≥ `_MIN_OVERLAP_SHIFT_DEG`=3.0 格，防止"同版式不同页"0 位移误合并 | `_MIN_OVERLAP_SHIFT_DEG` | C2 |
| 系统墨迹块 IoU | 去重前同系统墨迹块 IoU ≥ `_PATCH_MIN_IOU`=0.65 | `_PATCH_MIN_IOU` | C2 |
| 系统带外扩 | 系统带上下各扩 `_BAND_MARGIN_DEG`=4.0 格，保证裁片含印刷号/休止计数 | `_BAND_MARGIN_DEG` | C2 |
| 产物/事件 | `class5-align.json`（pages/dedupe/frameOrder/orderSource/warnings）；`class5.align.done`/`class5.align.failed` | `cli/stage_input.py::stage_class5_align` | C2；仅 `--class 5` 生效，失败只 warning |




<a id="techniques"></a>

## 滑弦与其他

**回归样本**：`tests/score/locate/tab/test_slides.py`；六兆年 slides 30 处回放

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| `_SLIDE_LINK_GAP_DEG`（代码内常量，判据说明待补） | 1.20 | `slides.py::_SLIDE_LINK_GAP_DEG` | 历史标定（来源待补） |
| `_SLIDE_MAX_ANGLE_DEG`（代码内常量，判据说明待补） | 75.0 | `slides.py::_SLIDE_MAX_ANGLE_DEG` | 历史标定（来源待补） |
| `_SLIDE_MIN_ANGLE_DEG`（代码内常量，判据说明待补） | 20.0 | `slides.py::_SLIDE_MIN_ANGLE_DEG` | 历史标定（来源待补） |
| `_SLIDE_MIN_LENGTH_DEG`（代码内常量，判据说明待补） | 0.50 | `slides.py::_SLIDE_MIN_LENGTH_DEG` | 历史标定（来源待补） |
| `_SLIDE_SELF_OVERLAP`（代码内常量，判据说明待补） | 0.50 | `slides.py::_SLIDE_SELF_OVERLAP` | 历史标定（来源待补） |

<a id="route"></a>

## 路由与 AI 决策层判据（T5/T6）

**回归样本**：`tests/score/test_ai_router.py`、`tests/measure/test_route_prompt.py`、`tests/score/test_integrate.py`、`tests/measure/test_correction_prompt.py`；退化集 A/B 产物 `out/tmp/t5-ab/`（12 页默认 vs 路由逐页一致）

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 干净页短路（route 0 调用） | class==3；1.6 MP ≤ 像素 ≤ 200 MP；\\|skew\\| ≤ 1.0°；彩色比例 ≤ 0.003；噪声 ≤ 0.05；staff/tab 线组置信度 ≥ 0.5 | `score/ai_router.py::CLEAN_MP_MIN`/`CLEAN_MP_MAX`/`CLEAN_SKEW_MAX_DEG`/`CLEAN_COLOR_MAX`/`CLEAN_NOISE_MAX`/`CLEAN_LINE_CONFIDENCE_MIN`（AI-03） | T5 实测（干净页 color≤0.0016、线组≥0.95；退化页 color_bars 0.0205、player_ui 0.0044、scan_noise 0.18、tilt/low_res 线组 0） |
| 路由闭集 | `OperationRegistry` 11 个 opId：`normalize.*`/`locate.*`/`read.*`/`reject.*`（见 `default_ops`） | `score/route.py::OperationRegistry`（AI-07） | T1 登记 |
| 路由请求 op 组合约束 | requested_ops 先过 `requires`（前置必须更早出现；未知 opId、pre-locate 操作非法）；缺前置的 `read.model_all` 按 `fallback` 换 `read.tab_geometry`；其余缺前置按注册表顺序递归补齐/重排；补全后仍非法回落默认路由（confidence 0.0）；发生 fallback 时 confidence=0.5，reasons/warnings 记 `requested_ops_completed`/`requested_ops_fallback` | `score/route.py::OperationRegistry`/`_REQUESTED_FALLBACK_CONFIDENCE`（AI-07） | 2026-11-10 审查第 3 批 |
| 路由请求重试/缓存 | 重试 ≤1（共 2 次）；缓存键 = 输入 SHA + `route-2`；`images=()`；输出上限 600 tokens | `measure/route.py::_MAX_ATTEMPTS`/`_ROUTE_MAX_TOKENS`（RD-16） | 规格 §2.12 |
| 整合/纠错请求 | `images=()` 文本请求；字段闭集 `{duration,dots,rest,string,fret,tieFromPrevious,mute}`（mute 自 correction-2 起）；重试 ≤1；缓存 `correction-3`；输出上限 800 tokens | `measure/correction.py::_MAX_ATTEMPTS`/`_CORRECTION_MAX_TOKENS`/`Correction`（RD-16） | 规格 §2.12 |
| correction 采纳不变量 | 按小节原子分组：tick 和 == 有效拍号、TAB 块数+同弦一致、tie 双向配对（证据按 onset+原始读）、`rest=True ⇒ notes 为空`、mute 需配对块 mute/X 证据、string/fret 范围；不通过整组拒绝、原读保留 | `score/integrate.py::apply_corrections`（F-05） | 规格 §2.5 |
| correction 与机器值覆盖顺序 | `string/fret/mute` 在 `apply_machine_values` 之前生效；机器值存在时以机器值为准，correction 只在机器弃权块真正进入 IR（TAB 定音） | `cli/stage_verify.py` 顺序 + `score/tab/read.py::apply_machine_values`（F-01/RD-14） | I2 实测 |

<a id="prelocate"></a>

## pre-locate 画像与机械操作（I3）

**回归样本**：`tests/score/test_preprocess.py`（含真实退化页 `out/tmp/degraded/input_1/tilt_2_5deg.png` → 7 系统/21 小节）；干净四曲 16 产物 sha 对照 `out/tmp/bench-final/run`

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 画像缩略图口径 | 长边 ≤1600 px 缩略图上量 skew/color/blur/noise（全分辨率 detection_gray 在 34MP 页要 4–7s）；`blur/noise` 是**缩略图口径**，只用于相对比较 | `score/preprofile.py::PREPROFILE_MAX_EDGE`=1600 | I3 实测（缩略图 <0.3s/页） |
| 倾斜估计（带符号） | 长条连通域碎片逐条 `cv2.fitLine` 取带符号角、中位；过滤：宽 ≥0.02×页宽、高 ≤0.35×宽、面积 ≥0.3×宽、≥30 像素、\\|角\\| ≤10°；<0.2° 当 0 | `score/preprofile.py::_LINE_MIN_WIDTH_RATIO`=0.02、`score/preprofile.py::_LINE_MAX_HEIGHT_RATIO`=0.35、`score/preprofile.py::_LINE_MIN_AREA_RATIO`=0.3、`score/preprofile.py::_LINE_MIN_POINTS`=30、`score/preprofile.py::_SKEW_MAX_DEG`=10.0、`score/preprofile.py::_SKEW_DEADBAND_DEG`=0.2 | I3 实测：真实退化页估计 2.51°（真值 2.50°）；`line_runs` 倾斜页 0 条、`principal_axis` 无方向，均不可复用 |
| 倾斜精化 | 粗估角 ±0.12°、步长 0.01°，按"旋转后 `line_runs` 条数/总跨度"取最大（实测峰值 −2.50°） | `score/preprofile.py::_REFINE_SPAN_DEG`=0.12、`score/preprofile.py::_REFINE_STEP_DEG`=0.01、`score/preprofile.py::_refine_skew_deg` | I3 实测：角误差 >0.04° 时 locate 掉到 0–1 系统；精化后 7 系统 |
| deskew 触发 | `1.0° < |skew| ≤ 5.0°` 才旋转，角度 = −skew，`PIL rotate(BICUBIC, expand=True, 白底)`；干净页严格 no-op（不触发不写文件/不发事件） | `score/preprofile.py::DESKEW_TRIGGER_DEG`=1.0、`score/preprofile.py::DESKEW_MAX_ANGLE_DEG`=5.0、`score/preprofile.py::_deskew` | I3 实测 |
| lowres 触发 | `MP < 1.6` 且**整页高度 ≥800 px**（横条/单谱表裁片不放大：裁片自带 `crop.target_mp_min` 上采样）→ LANCZOS 升到 1.6MP（宽高取 ceil 保证 ≥1.6MP） | `score/preprofile.py::LOWRES_TRIGGER_MP`=1.6、`score/preprofile.py::LOWRES_TARGET_MP`=1.6、`score/preprofile.py::_LOWRES_MIN_PAGE_HEIGHT`=800、`score/preprofile.py::_upscale` | 计划默认；**已知能力边界**：20% 下采样页（1.39MP）上采样后 locate 仍 0（五条谱线已糊），实测可定位下限约 ≥3.1MP、≤2.2MP 不可 |
| 机械操作 opId | `normalize.deskew`、`normalize.lowres`（pre-locate 条件触发，不进 route AI 闭集） | `score/preprofile.py::OP_DESKEW`="normalize.deskew"、`score/preprofile.py::OP_LOWRES`="normalize.lowres" | I3 登记（规格 §2.12） |
| 预处理指纹 | 版本 `preprocess.json` 记 `PREPROCESS_VERSION`、源 sha、逐页 op/角度/尺寸；`--resume` 且 `pageset.json` 存在时跳过 | `score/preprofile.py::PREPROCESS_VERSION`="1"、`cli/helpers.py::PREPROCESS_MANIFEST` | I3 |

<a id="delivery"></a>

## 交付品质判据（T8）

**回归样本**：`tests/test_events.py`、`tests/test_cli.py` 的 delivery 断言；四曲 bench `out/tmp/bench-t8a/run` 实测 confidence

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| confidence 公式 | `clamp01(0.50*audit + 0.30*(1 − 可疑/小节数) + 0.20*(1 − min(报警数,20)/20))`，四位小数；未交付 = 0；不设阻断阈值 | `cli/delivery.py::_DELIVERY_*`（spec §7/§10.7） | T8 实测：ND 0.55、Клетка 0.72、六兆年 0.5426（审计不可用口径）/0.2926（真 alphaTab、bar=1）、老人与海 0.67 |
| 审计因子 | 通过 = 1.0；不可用 = 0.5（中性）；未通过 = 0.0 | `cli/delivery.py::audit_factor` | T8 |
| 交付口径 | `status=ok` 且 `.gp5` 存在 → delivered=true（审计失败只加 `E_AUDIT` warning、降置信度）；`--strict` 审计失败与阻断/中断 → delivered=false | `cli/run.py`/`cli/control.py`/`cli/stage_output.py`（spec §7 交付策略） | T8 |
| 复检阈值 | `delivery.review_threshold` 默认 0.50（`configs/default.toml`，0–1）；`needsReview = 未交付 或 confidence < 阈值`，只作建议、不阻断/不改退出码；兜底常量 `_DEFAULT_REVIEW_THRESHOLD=0.50` | `cli/delivery.py::_DEFAULT_REVIEW_THRESHOLD`（spec §5.1/§7/§10.7） | I4 实测（六兆年真审计 0.2926 → needsReview=true） |

<a id="misc"></a>

## 其他（measure/score/kernel/writers 等）

**回归样本**：见对应 R 条与单测；本组多为跨层约定（编码/记账/预算），由各自模块测试锁值

| 判据 | 值 | 出处 | 来源 |
|---|---|---|---|
| 节奏复审裁片抹白 | TAB 带从"TAB 顶线上方 0.50 格"起整片抹白；谱号区/五线谱带/谱表下方加线不得抹；没有 TAB 带时整片保留 | `measure/rhythm_review.py::_RHYTHM_REVIEW_TAB_MASK_PAD_DEG`（AD-06） | 历史标定（来源待补） |
| A1 节奏第二意见读数带 | 几何节奏读数按系统把页图裁到谱线上下各 8 格（有 TAB 带时下界截到 `tabY0` 前一行）；任务数 >2 时按系统分进程并行（进程数 = min(系统数, CPU 数)），≤2 时本进程串行 | `score/rhythm_second_opinion.py::_SECOND_OPINION_BAND_DEG`/`_SECOND_OPINION_SERIAL_TASKS`（AD-09） | 推导 |
| 临时记号配符头 | 字形中心与符头中心 dy ≤0.45 格、横向在符头左 0.05–1.55 格内、一个字形只配一个符头（取最近） | `score/staff/read.py::_ACCIDENTAL_MATCH_*`（SP-05） | 历史标定（来源待补） |
| 低音谱号最下线 | 书写音高 G2（MIDI 43）、`clefTranspose = −12` | `score/staff/pitch.py::_BASS_CLEF_BOTTOM_STEP`（SP-03） | 历史标定（来源待补） |
| 几何读数 onset↔拍配对 | 按 x 顺序对齐 onset 与发声拍；TAB 数字与符头的**系统 x 偏置**取各组差值中位数，个别拍偏离中位偏置超过 `BLOCK_BEAT_DX_DEG`=0.9 格即记未配（不猜） | `score/geometry_measures.py::BLOCK_BEAT_DX_DEG`（RD-14） | 历史标定（来源待补） |
| 读数模式切换阈值 | 几何可疑比例 > `MODEL_FALLBACK_RATIO`=0.50 或输入类别 ≠3 时，整首退回模型逐小节读（坏输入兜底口径见 spec §7） | `score/route.py::MODEL_FALLBACK_RATIO`（RD-14；`cli/stage_read.py` re-export） | 历史标定（来源待补） |
| 几何读数滑弦挂接 | 斜线挂到哪个 onset 的 x 容差 `SLIDE_ATTACH_DX_DEG`=0.60 格；括号连音块上的斜线不算滑音 | `score/geometry_measures.py::SLIDE_ATTACH_DX_DEG`（RD-15） | 历史标定（来源待补） |
| 几何读数 onset 聚类 | 同小节内 TAB 块按 x 单链聚类，相邻块间距 ≤ `_ONSET_CLUSTER_DX_DEG`=0.35 格算同一 onset（R-20 口径） | `score/verify/onset_anchor.py::_ONSET_CLUSTER_DX_DEG`（RD-14；`geometry_measures.build_reads` 调 `onsets_of_blocks`） | 历史标定（来源待补） |
| TAB 机器读 | `read_tab_facts(reads=None)`：SVG 模板 + 几何弦号直接出每块 `(弦号, 品数/X/tied)`；不做模型调用，也不做 medoid 清理；可疑块 = 模板 abstain / 字形数与块不符。装配前 `apply_machine_values` 用机器值覆盖模型 fret/digit/pitch（abstain 保留模型值，不猜；闷音 X → dead_note: fret=0、pitch=None；连音后半无块时继承前音） | `score/tab/read.py::read_tab_facts`/`apply_machine_values`（R-14） | 历史标定（来源待补） |
| TAB 盲读复读（旧逐小节读图，已停用） | 旧路径：候选 = A8b 报警小节 + 机器模板 abstain 所在小节 + 模型 unreadable 小节；沿用原小节裁片（含谱号区、不再放大），提示词带拍号/调弦 + **几何块数（claim/expected）**，**不带上一次读数**（盲读）；采纳条件 = 复读音数与机器块数一致。**2026-11-08（T6）起生产路径改为单曲一次文本"整合/纠错"**（`measure/prompts/correction.md`，只给机器候选与证据），旧函数保留未接线 | `score/tab/reread.py`、`cli/reread.py`（旧）、`cli/reread.py::integrate_corrections`（新） | 历史标定（来源待补） |
| 调号映射 | 骨架调号（`BbMajor`/`F#Minor`/`Bbm`）→ PyGuitarPro 属性名（`BMajorFlat`/`FMinorSharp`/`BMinorFlat`）；映射不了 → validate 报 `E_BUILD_VALIDATE` | `writers/gp5/writer.py::_gp_key_name`（§4.3） | 历史标定（来源待补） |
| 音符最终化（T2） | 去重 → unreadable 隔离 → 全曲 tie 链接（跨 read）→ tie 双向校验；纯函数无事件，cli 从报告发 `read.duplicates` / `finalize.tieBroken`（warn） | `score/finalize_notes.py::finalize_notes`（RD-17） | 推导 |
| TAB 连音一致性（T2 起） | 机器改值**不再**自行断 tie（只保留标记）；断链/重链与双向校验统一交 `finalize_notes`，配不上则清掉并记 `finalize.tieBroken` | `score/finalize_notes.py::finalize_notes`（RD-17）；`score/tab/apply.py` 只改值 | 推导 |
| 多小节休止结构读 | 每页 contact sheet 目标 1.2 MP；每行上沿 9 deg、下沿 1 deg；行=系统，模型返回（行，行内显示小节，条数）；输出上限 800 tokens（`_STRUCTURE_MAX_TOKENS`） | `measure/structure.py::_TOP_PAD_DEG` / `_BOTTOM_PAD_DEG` / `_TARGET_MP` / `_STRUCTURE_MAX_TOKENS`（RD-12） | 历史标定（来源待补） |
| 骨架头部 / 调号窄图输出上限 | 1500 / 600 tokens（固定常量，不按小节数估） | `measure/global_facts.py::_SKELETON_MAX_TOKENS` / `_KEYSIG_MAX_TOKENS` | 历史标定（来源待补） |
| GP5 文本编码 | `cp936` | `writers/gp5/writer.py::ENCODING` | 历史标定（来源待补） |
| 记账精度 | 0.0001 | `kernel/config.py::_MONEY_QUANT` | 历史标定（来源待补） |
| 成本账本精度（E） | 四位小数字符串；`cnyPer8 = cny×8/IR 小节数`；`_CNY_QUANT`=0.0001、`_ZERO_CNY`=0.0000；谷价/峰价双账本 | `cli/budget.py::_CNY_QUANT`/`_ZERO_CNY`/`money_text`/`per8_text`（spec §8.2） | 推导 |
| 模型名 / 重试次数 | `deepseek-flash` / 2 / 5 | `providers/deepseek_flash/caps.py` | 历史标定（来源待补） |
| 谱线厚度上限 | 25 px | **待接线**：原 `locate.max_line_thickness_px` 键已删除；当前代码仍用 `2.5×P25` 动态代理，修复方案见 `docs/threshold-audit.md` X2 | 标定 |
| `_BAR_COVERAGE`（代码内常量，判据说明待补） | 0.75 | `bars.py::_BAR_COVERAGE` | 历史标定（来源待补） |
| `_COL_MERGE_GAP`（代码内常量，判据说明待补） | 3 | `bars.py::_COL_MERGE_GAP` | 历史标定（来源待补） |
| `_REPEAT_DOT_MAX_DEG`（代码内常量，判据说明待补） | 0.8 | `bars.py::_REPEAT_DOT_MAX_DEG` | 历史标定（来源待补） |
| `_REPEAT_DOT_MIN_AREA`（代码内常量，判据说明待补） | 6 | `bars.py::_REPEAT_DOT_MIN_AREA` | 历史标定（来源待补） |
| `_REPEAT_DOT_ROWS_DEG`（代码内常量，判据说明待补） | (1.5, 2.5) | `bars.py::_REPEAT_DOT_ROWS_DEG` | 历史标定（来源待补） |
| `_REPEAT_DOT_ROW_TOL_DEG`（代码内常量，判据说明待补） | 0.35 | `bars.py::_REPEAT_DOT_ROW_TOL_DEG` | 历史标定（来源待补） |
| `_BAND_PAD_DEG`（代码内常量，判据说明待补） | 0.50 | `digit_scan.py::_BAND_PAD_DEG` | 历史标定（来源待补） |
| `_GLYPH_MAX_HEIGHT_DEG`（代码内常量，判据说明待补） | 1.00 | `digit_scan.py::_GLYPH_MAX_HEIGHT_DEG` | 历史标定（来源待补） |
| `_GLYPH_MAX_WIDTH_DEG`（代码内常量，判据说明待补） | 0.80 | `digit_scan.py::_GLYPH_MAX_WIDTH_DEG` | 历史标定（来源待补） |
| `_GLYPH_MIN_AREA_DEG2`（代码内常量，判据说明待补） | 0.03 | `digit_scan.py::_GLYPH_MIN_AREA_DEG2` | 历史标定（来源待补） |
| `_GLYPH_MIN_HEIGHT_DEG`（代码内常量，判据说明待补） | 0.45 | `digit_scan.py::_GLYPH_MIN_HEIGHT_DEG` | 历史标定（来源待补） |
| `_GLYPH_MIN_WIDTH_DEG`（代码内常量，判据说明待补） | 0.15 | `digit_scan.py::_GLYPH_MIN_WIDTH_DEG` | 历史标定（来源待补） |
| `_MAX_GLYPHS`（代码内常量，判据说明待补） | 2 | `digit_scan.py::_MAX_GLYPHS` | 历史标定（来源待补） |
| `_MAX_STRING_DIST_DEG`（代码内常量，判据说明待补） | 0.50 | `digit_scan.py::_MAX_STRING_DIST_DEG` | 历史标定（来源待补） |
| `_MERGE_GAP_DEG`（代码内常量，判据说明待补） | 0.35 | `digit_scan.py::_MERGE_GAP_DEG` | 历史标定（来源待补） |
| `_MIN_GRAY_SPAN`（代码内常量，判据说明待补） | 8 | `digit_scan.py::_MIN_GRAY_SPAN` | 历史标定（来源待补） |
| `_PAREN_MAX_HEIGHT_DEG`（代码内常量，判据说明待补） | 1.60 | `digit_scan.py::_PAREN_MAX_HEIGHT_DEG` | 历史标定（来源待补） |
| `_PAREN_MAX_WIDTH_DEG`（代码内常量，判据说明待补） | 0.35 | `digit_scan.py::_PAREN_MAX_WIDTH_DEG` | 历史标定（来源待补） |
| `_TEMPLATE_MAX_AREA_DEG2`（代码内常量，判据说明待补） | 0.80 | `digit_scan.py::_TEMPLATE_MAX_AREA_DEG2` | 历史标定（来源待补） |
| `_TEMPLATE_MAX_HEIGHT_DEG`（代码内常量，判据说明待补） | 2.20 | `digit_scan.py::_TEMPLATE_MAX_HEIGHT_DEG` | 历史标定（来源待补） |
| `_TEMPLATE_MAX_WIDTH_DEG`（代码内常量，判据说明待补） | 3.00 | `digit_scan.py::_TEMPLATE_MAX_WIDTH_DEG` | 历史标定（来源待补） |
| `_TEMPLATE_MIN_COVERAGE`（代码内常量，判据说明待补） | 0.90 | `digit_scan.py::_TEMPLATE_MIN_COVERAGE` | 历史标定（来源待补） |
| `_TEMPLATE_NMS_DEG`（代码内常量，判据说明待补） | 0.50 | `digit_scan.py::_TEMPLATE_NMS_DEG` | 历史标定（来源待补） |
| `_BAND_PAD_DEG`（代码内常量，判据说明待补） | _impl._BAND_PAD_DEG | `digits.py::_BAND_PAD_DEG` | 历史标定（来源待补） |
| `_GLYPH_MAX_HEIGHT_DEG`（代码内常量，判据说明待补） | _impl._GLYPH_MAX_HEIGHT_DEG | `digits.py::_GLYPH_MAX_HEIGHT_DEG` | 历史标定（来源待补） |
| `_GLYPH_MAX_WIDTH_DEG`（代码内常量，判据说明待补） | _impl._GLYPH_MAX_WIDTH_DEG | `digits.py::_GLYPH_MAX_WIDTH_DEG` | 历史标定（来源待补） |
| `_GLYPH_MIN_AREA_DEG2`（代码内常量，判据说明待补） | _impl._GLYPH_MIN_AREA_DEG2 | `digits.py::_GLYPH_MIN_AREA_DEG2` | 历史标定（来源待补） |
| `_GLYPH_MIN_HEIGHT_DEG`（代码内常量，判据说明待补） | _impl._GLYPH_MIN_HEIGHT_DEG | `digits.py::_GLYPH_MIN_HEIGHT_DEG` | 历史标定（来源待补） |
| `_GLYPH_MIN_WIDTH_DEG`（代码内常量，判据说明待补） | _impl._GLYPH_MIN_WIDTH_DEG | `digits.py::_GLYPH_MIN_WIDTH_DEG` | 历史标定（来源待补） |
| `_MAX_GLYPHS`（代码内常量，判据说明待补） | _impl._MAX_GLYPHS | `digits.py::_MAX_GLYPHS` | 历史标定（来源待补） |
| `_MAX_STRING_DIST_DEG`（代码内常量，判据说明待补） | _impl._MAX_STRING_DIST_DEG | `digits.py::_MAX_STRING_DIST_DEG` | 历史标定（来源待补） |
| `_MERGE_GAP_DEG`（代码内常量，判据说明待补） | _impl._MERGE_GAP_DEG | `digits.py::_MERGE_GAP_DEG` | 历史标定（来源待补） |
| `_MIN_GRAY_SPAN`（代码内常量，判据说明待补） | _impl._MIN_GRAY_SPAN | `digits.py::_MIN_GRAY_SPAN` | 历史标定（来源待补） |
| `_PAREN_MAX_HEIGHT_DEG`（代码内常量，判据说明待补） | _impl._PAREN_MAX_HEIGHT_DEG | `digits.py::_PAREN_MAX_HEIGHT_DEG` | 历史标定（来源待补） |
| `_PAREN_MAX_WIDTH_DEG`（代码内常量，判据说明待补） | _impl._PAREN_MAX_WIDTH_DEG | `digits.py::_PAREN_MAX_WIDTH_DEG` | 历史标定（来源待补） |
| `_TEMPLATE_MAX_AREA_DEG2`（代码内常量，判据说明待补） | _impl._TEMPLATE_MAX_AREA_DEG2 | `digits.py::_TEMPLATE_MAX_AREA_DEG2` | 历史标定（来源待补） |
| `_TEMPLATE_MAX_HEIGHT_DEG`（代码内常量，判据说明待补） | _impl._TEMPLATE_MAX_HEIGHT_DEG | `digits.py::_TEMPLATE_MAX_HEIGHT_DEG` | 历史标定（来源待补） |
| `_TEMPLATE_MAX_WIDTH_DEG`（代码内常量，判据说明待补） | _impl._TEMPLATE_MAX_WIDTH_DEG | `digits.py::_TEMPLATE_MAX_WIDTH_DEG` | 历史标定（来源待补） |
| `_TEMPLATE_MIN_COVERAGE`（代码内常量，判据说明待补） | _impl._TEMPLATE_MIN_COVERAGE | `digits.py::_TEMPLATE_MIN_COVERAGE` | 历史标定（来源待补） |
| `_TEMPLATE_NMS_DEG`（代码内常量，判据说明待补） | _impl._TEMPLATE_NMS_DEG | `digits.py::_TEMPLATE_NMS_DEG` | 历史标定（来源待补） |
| `_ACCEPT_MARGIN`（代码内常量，判据说明待补） | 0.02 | `glyphs.py::_ACCEPT_MARGIN` | 历史标定（来源待补） |
| `_ACCEPT_SCORE`（代码内常量，判据说明待补） | 0.80 | `glyphs.py::_ACCEPT_SCORE` | 历史标定（来源待补） |
| `_BLUR_SIGMA`（代码内常量，判据说明待补） | 0.8 | `glyphs.py::_BLUR_SIGMA` | 历史标定（来源待补） |
| `_CANVAS_HEIGHT`（代码内常量，判据说明待补） | 24 | `glyphs.py::_CANVAS_HEIGHT` | 历史标定（来源待补） |
| `_GLYPH_MAX_HEIGHT_DEG`（代码内常量，判据说明待补） | 1.05 | `glyphs.py::_GLYPH_MAX_HEIGHT_DEG` | 历史标定（来源待补） |
| `_GLYPH_MAX_WIDTH_DEG`（代码内常量，判据说明待补） | 0.90 | `glyphs.py::_GLYPH_MAX_WIDTH_DEG` | 历史标定（来源待补） |
| `_GLYPH_MIN_AREA_DEG2`（代码内常量，判据说明待补） | 0.025 | `glyphs.py::_GLYPH_MIN_AREA_DEG2` | 历史标定（来源待补） |
| `_GLYPH_MIN_HEIGHT_DEG`（代码内常量，判据说明待补） | 0.45 | `glyphs.py::_GLYPH_MIN_HEIGHT_DEG` | 历史标定（来源待补） |
| `_GLYPH_MIN_WIDTH_DEG`（代码内常量，判据说明待补） | 0.12 | `glyphs.py::_GLYPH_MIN_WIDTH_DEG` | 历史标定（来源待补） |
| `_LINE_KEEP_RUN_RATIO`（代码内常量，判据说明待补） | 3.0 | `glyphs.py::_LINE_KEEP_RUN_RATIO` | 历史标定（来源待补） |
| `_MIN_SAMPLES_PER_CLASS`（代码内常量，判据说明待补） | 3 | `glyphs.py::_MIN_SAMPLES_PER_CLASS` | 历史标定（来源待补） |
| `_HEADER_BAND_PAD_DEG`（代码内常量，判据说明待补） | 0.5 | `headers.py::_HEADER_BAND_PAD_DEG` | 历史标定（来源待补） |
| `_HEADER_END_PAD_DEG`（代码内常量，判据说明待补） | 0.4 | `headers.py::_HEADER_END_PAD_DEG` | 历史标定（来源待补） |
| `_HEADER_JOIN_GAP_DEG`（代码内常量，判据说明待补） | 1.1 | `headers.py::_HEADER_JOIN_GAP_DEG` | 历史标定（来源待补） |
| `_HEADER_LINE_ROW_PAD_PX`（代码内常量，判据说明待补） | 1 | `headers.py::_HEADER_LINE_ROW_PAD_PX` | 历史标定（来源待补） |
| `_HEADER_MAX_DEG`（代码内常量，判据说明待补） | 10.5 | `headers.py::_HEADER_MAX_DEG` | 历史标定（来源待补） |
| `_HEADER_MIN_AREA_DEG2`（代码内常量，判据说明待补） | 0.02 | `headers.py::_HEADER_MIN_AREA_DEG2` | 历史标定（来源待补） |
| `_HEADER_START_GAP_DEG`（代码内常量，判据说明待补） | 2.0 | `headers.py::_HEADER_START_GAP_DEG` | 历史标定（来源待补） |
| `_PARALLEL_MIN_PAGES`（代码内常量，判据说明待补） | 2 | `page.py::_PARALLEL_MIN_PAGES` | 历史标定（来源待补） |
| `_PAGE_FACTS_ATTR`（Page 上挂 PageFacts 的私有属性名，T6 页级事实复用） | `"_page_facts"` | `page.py::_PAGE_FACTS_ATTR` | T6（2026-11-09） |
| `_TAB_GAP_MAX_DEG`（代码内常量，判据说明待补） | 20.0 | `system.py::_TAB_GAP_MAX_DEG` | 历史标定（来源待补） |
| 关系节点匹配阈值（P0/S-REL-2） | `T_MATCH`=0.3；bbox 模式权重 = class-aware IoU × 检测分，IoU 低于此值不配对；最大权二分（纯 Python Hungarian） | `score/metrics/matching.py::T_MATCH`（spec-structural-scoring §5.1.1） | 初值：位置重叠 ≥30% 才考虑同一符号的保守下限；**无真实关系 GT 校准，待标定** |
| 关系指标操作点（P0/S-REL-2） | `DEFAULT_THRESHOLD`=0.0（accept-all 主操作点，非检测阈值）；`PROBING_THRESHOLDS`=(0.0, 0.5, 1.0)（accept-all / 固定工作点 / accept-perfect 锚点，另加自动扫描点） | `score/metrics/relations.py::DEFAULT_THRESHOLD`/`PROBING_THRESHOLDS`（spec-structural-scoring §5.1.2/§5.1.3） | 指标口径（不是检测判据；阈值扫描必须报 ≥3 点） |
| ECE 校准门槛（P0/S-REL-13） | `ECE_MIN_SAMPLES`=100（10 箱 × 每箱 ≥10）、`ECE_BINS`=10；样本不足 `ece=null`/`not_calibrated` | `score/metrics/artifact.py::ECE_MIN_SAMPLES`/`ECE_BINS`（spec-structural-scoring §4.2） | 初值：可靠性图常规分箱；四曲/两页样本不足，只报排序分 |
| 关系 artifact 体积上限（P0） | `MATCHING_ITEM_LIMIT`=50：`unmatchedDetections[]`/`unmatchedTruth[]` 清单截断条数，截断时写 `*Truncated` 标志 | `score/metrics/artifact.py::MATCHING_ITEM_LIMIT`（spec-structural-scoring §5.1.3） | 工程常量（非检测阈值），防止单页 artifact 过大 |
| 关系图 tie 重建（P1） | `TIE_RECONSTRUCT_DY_DEG`=0.30、`TIE_RECONSTRUCT_GAP_DEG`=(0.80, 26.00)：从 tie 后半符头重建 from 端的同高/间距判据，与 R-21 `ties.py::_TIE_DY_DEG`/`_TIE_MIN_GAP_DEG`/`_TIE_MAX_GAP_DEG` 同值；只有几何候选唯一才建边 | `score/structure/candidates.py::TIE_RECONSTRUCT_DY_DEG`/`TIE_RECONSTRUCT_GAP_DEG`（spec-structural-scoring §1.3 `tie` 边） | 沿用 R-21 历史标定（判据同值，非新阈值） |
| 符号图运行时上限（P1） | `MAX_NODES_PER_SYSTEM`=800、`MAX_EDGES_PER_SYSTEM`=1600：单系统节点/边上限，超限截断并记 `truncated`/abstain | `score/structure/graph.py::MAX_NODES_PER_SYSTEM`/`MAX_EDGES_PER_SYSTEM`（spec-structural-scoring §8 图运行时边界） | 实测单系统最大 156 nodes/140 edges（雨爱）→ 5–11× 余量；无超限样本，按余量取整 |
| 结构候选视频尺度上限（P1） | `VIDEO_SCALE_DEG_MAX`=24.0：class-5 视频尺度才传整页 cut（与读链 `_VIDEO_RHYTHM_DEG_MAX`、flags/beams 的 24.0 同值） | `score/structure/pages.py::VIDEO_SCALE_DEG_MAX`（spec-structural-scoring §7） | 沿用 R-17/C1d class-5 判据（同值，非新阈值） |
| 结构 dump 版本（P1） | `DUMP_VERSION`=1：`structure-{corpus}.json` 的 nodes/edges 契约或截断口径变了就 +1 | `score/structure/dump.py::DUMP_VERSION` | 产物版本（非阈值） |
| 梁组级层数投票（P2/S-REL-4） | `BEAM_GROUP_OVERLAP_RATIO`=0.5（两梁 x 重叠 ≥ min(跨度)×该比例才算平行同组）；`BEAM_GROUP_LAYER_GAP_DEG`=(0.5, 2.0)（平行梁中心 y 差在该带内算同组相邻层，格）；`BEAM_GROUP_END_TOL_DEG`=0.45（梁段 x 端点离符干 ≤ 该值算覆盖，补偿视频尺度端点裁剪；合法部分梁缺口是整根符干间距 ~3 格，远大于容差）+ **互补覆盖规则**（合并组恰由两个"各一根梁"的初始子组构成时，两梁互为补齐层、覆盖组内全部符干——端点裁剪把同一梁组的两层各切到一根符干的精确形态） | `score/structure/beam_groups.py::BEAM_GROUP_OVERLAP_RATIO`/`BEAM_GROUP_LAYER_GAP_DEG`/`BEAM_GROUP_END_TOL_DEG`（spec-structural-scoring §5.1.2「P2 组级层数投票口径」） | **单样本初值，待更多页标定**：雨爱 class-5 真图（deg=13.25）端点裁剪有两种形态——① `[1,1]` 两单梁组（m13：需补 7.5px=0.57 格）走互补规则；② `[2,1]` 组（m15/m21/m49：主梁端点需补 4px=0.30 格，而另一梁左端距 stem 7.5px 不可补）走 0.45 容差（5.96px，落在 [4,7.5) px 中段）。全 dump 分类 uniform 144 / legal_mixture 32 / conflict 1；花火 dump 无合并组（38/36/0）。**回退条件**：花火 page1 指标下降或 ND 标注梁层准确率下降 → 退回逐干入射计数（本判据只在 class-5 接线） |


| 视频尺度符干列组（P3a-R1） | STEM_VIDEO_DEG_MAX=24.0；STEM_ATTACH_RELAX_DX_DEG=1.10；STEM_CORE_LENGTH_RATIO=1.5；STEM_WIDE_ROW_FACTOR=2.0 | `score/locate/staff/stem_columns.py::STEM_VIDEO_DEG_MAX` 等（P3a-R1；stems.py re-export 旧名） | 雨爱 class-5 真图：短第二梁/斜梁残端并入符干列组曾把符干心拉偏 13px、整根拒（stem_missing 24→3）；二次配对覆盖 dx 0.87–1.02 格（m14/17/19/23/31/41/42/46/48/57/59/61/66/74/75）；class-3 deg35.5 不进门控。回退：花火 page1/audit 或 class-3 16 sha 不满足 |
| 视频尺度 16 分休止（P3a-R2） | _REST_SIXTEENTH_H_DEG=(2.1,2.9)、_REST_SIXTEENTH_W_DEG=(0.85,1.55)、_REST_SIXTEENTH_FILL_MAX=0.45、_REST_BULB_MIN_AREA_PX=8、_REST_BULB_MAX_AREA_PX=90、_REST_BULB_ASPECT_MAX=1.8 | `score/locate/staff/rests.py::_REST_SIXTEENTH_H_DEG` 等（P3a-R2；class-5 deg≤24 门控） | 正样本：雨爱 m20/43/70 的"两圆点+斜干"16 分休止（m20/m43 修后 32/32 complete）；负样本：m20 x1899 符干碎片、m33 三处 y99 符干/弧线碎片不命中；class-3 同形状仍走 squiggle。回退条件同上 |
| 视频尺度 16 分休止常量（P3a-R2 续） | 值见上表 | ``rests.py::_REST_SIXTEENTH_W_DEG`` | 同上一行 |
| 视频尺度 16 分休止常量（P3a-R2 续） | 值见上表 | ``rests.py::_REST_SIXTEENTH_FILL_MAX`` | 同上一行 |
| 视频尺度 16 分休止常量（P3a-R2 续） | 值见上表 | ``rests.py::_REST_BULB_MIN_AREA_PX`` | 同上一行 |
| 视频尺度 16 分休止常量（P3a-R2 续） | 值见上表 | ``rests.py::_REST_BULB_MAX_AREA_PX`` | 同上一行 |
| 视频尺度 16 分休止常量（P3a-R2 续） | 值见上表 | ``rests.py::_REST_BULB_ASPECT_MAX`` | 同上一行 |

| 视频尺度部分分层回收（P3a2-beam） | BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX=24.0 | `score/locate/staff/beam_geometry.py::BEAM_PARTIAL_LAYER_VIDEO_DEG_MAX`（eams.py re-export） | 雨爱 deg13.25/花火 deg17 上短第二梁组主梁少带列被丢弃会把组首音读成 quarter（m77/m79/m35 overfilled→complete，P2 组级 (1,2,2) legal_mixture）；class-3 deg≈35.5 走旧分支保 16 sha。回退：花火 page1 88/88 或 class-3 16 sha 任一变化 |

| 视频尺度附点（P3a2） | _DOT_VIDEO_DEG_MAX=24.0；_DOT_MAX_SIDE_VIDEO_DEG=0.60 | `score/locate/staff/dots.py::_DOT_VIDEO_DEG_MAX`、`score/locate/staff/dots.py::_DOT_MAX_SIDE_VIDEO_DEG` | 视频尺度符头/附点尺寸不同，沿用 deg≤24 门控（与 flags/beam/stem 同域）；class-3 不走该分支。回退：花火 page1 88/88 或 class-3 16 sha 任一变化 |

| 视频尺度休止符/符干列（P3a2-fix） | REST_VIDEO_DEG_MAX=24.0、REST_BULB_AREA_PX=(6,140)、REST_BULB_SIZE_PX=(4,16)、REST_BULB_GAP_DY_DEG=(0.8,1.9)、REST_BULB_GAP_DX_DEG=0.6、REST_BULB_STEM_INK_MIN=35、REST_BULB_W_DEG=(1.1,1.9)、REST_BULB_H_DEG=(2.2,3.1)、REST_VIDEO_QUARTER_H_DEG=3.1、REST_VIDEO_QUARTER_W_DEG=0.95、REST_VIDEO_QUARTER_FILL_MAX=0.36；STEM_COL_LONG_RUN_OVERLAP=0.5 | `score/locate/staff/rest_video.py`、`score/locate/staff/stem_columns.py::STEM_COL_LONG_RUN_OVERLAP`（
ests.py/stems.py 调用） | 视频尺度（雨爱 deg13.25/花火 deg17）粘连 16 分休止（两圆点+斜干）与符干列长行程合并的判据；class-3 deg≈35.5 不进门控。回退：花火 page1 88/88 或 class-3 16 sha 任一变化 |
| 视频尺度休止字形（P4-SWM） | `REST_VIDEO_EIGHTH_H_DEG`=(1.50,1.75)、`REST_VIDEO_EIGHTH_W_DEG`=(0.95,1.30)、`REST_VIDEO_EIGHTH_FILL`=(0.36,0.50)、`REST_VIDEO_S_DEG`=(2.85,3.20)、`REST_VIDEO_S_W_DEG`=(1.00,1.30)、`REST_VIDEO_S_FILL`=(0.33,0.43)、`REST_VIDEO_S_SLOPE_MAX`=0.12、`REST_VIDEO_S_RESID_MIN`=0.14 | ``score/locate/staff/rest_video.py::REST_VIDEO_EIGHTH_H_DEG``、``rest_video.py::REST_VIDEO_EIGHTH_W_DEG``、``rest_video.py::REST_VIDEO_EIGHTH_FILL``、``rest_video.py::REST_VIDEO_S_DEG``、``rest_video.py::REST_VIDEO_S_W_DEG``、``rest_video.py::REST_VIDEO_S_FILL``、``rest_video.py::REST_VIDEO_S_SLOPE_MAX``、``rest_video.py::REST_VIDEO_S_RESID_MIN`` | Stay With Me（class-5 deg14.75）实测：S 形四分休止此前被当 16 分（h≈2.92–3.05、w≈1.08–1.15、右缘 |slope|≈0.04），八分休止 1px 左凸被抗锯齿压到 0.20 格；class-3 真图反例锁定；雨爱 quarter rest（slope +0.27~0.30）/16th rest 不受影响。`video_quarter_rest` 签名已改为 `(glyph, deg)`（唯一调用点 rests.py）。 |
| 视频尺度符头补扫（P4-SWM） | `HEAD_RESCUE_DEG_MAX`=24.0、`HEAD_RESCUE_NEIGHBOR_DY_DEG`=0.35、`HEAD_RESCUE_NEIGHBOR_DX_DEG`=(0.85,3.0) | ``score/locate/staff/head_candidates.py::HEAD_RESCUE_DEG_MAX``、``head_candidates.py::HEAD_RESCUE_NEIGHBOR_DY_DEG``、``head_candidates.py::HEAD_RESCUE_NEIGHBOR_DX_DEG`` | header 区 hollow-only 补扫（SWM d10 低音 half 头，sys2 x207.5）与贴连 16 分对补头（SWM d6，x1201 被邻头撑宽 1–2px 丢检）；全页 head 计数 delta 仅 +2（雨爱/花火 0），谱号/降号区 0 假头；class-3 不走该分支。 |
| class-5 拍号检测（P4-SWM-time） | `TIMESIG_VIDEO_DEG_MAX`=24.0、`TIMESIG_BAND_PAD_DEG`=0.7、`TIMESIG_BOX_OFFSET_MIN_DEG`=-0.2、`TIMESIG_BOX_OFFSET_MAX_DEG`=2.0、`TIMESIG_DIGITS`=("2","4")、`TIMESIG_VALID_BEATS`=(2,4)、`TIMESIG_VALID_BEAT_TYPES`=(4,) | ``score/class5/time_signature.py::TIMESIG_VIDEO_DEG_MAX``、``time_signature.py::TIMESIG_BAND_PAD_DEG``、``time_signature.py::TIMESIG_BOX_OFFSET_MIN_DEG``、``time_signature.py::TIMESIG_BOX_OFFSET_MAX_DEG``、``time_signature.py::TIMESIG_DIGITS``、``time_signature.py::TIMESIG_VALID_BEATS``、``time_signature.py::TIMESIG_VALID_BEAT_TYPES`` | Stay With Me（class-5 deg14.75）实测：拍号事件 box 域 [(25,2,4),(26,4,4),(63,2,4),(64,4,4)]（box63=display66 第二处 2/4）；雨爱/花火页 0 事件；仅识别分子分母两位都有模板的拍号，其它拍号不猜（保持 4/4 期望 → underfilled/abstain）。class-3 不扫描。 |
| 形态宽分布自校准（P4-adaptive） | `APPEARANCE_VIDEO_DEG_MAX`=24.0、`APPEARANCE_MIN_SAMPLES`=8、`APPEARANCE_MAD_TO_SIGMA`=1.4826、`APPEARANCE_SOFT_SIGMA`=3.0、`APPEARANCE_EXTREME_SIGMA`=6.0、`APPEARANCE_MIN_SIGMA_RATIO`=0.05 | ``score/locate/staff/appearance_calibration.py::APPEARANCE_VIDEO_DEG_MAX``、``appearance_calibration.py::APPEARANCE_MIN_SAMPLES``、``appearance_calibration.py::APPEARANCE_MAD_TO_SIGMA``、``appearance_calibration.py::APPEARANCE_SOFT_SIGMA``、``appearance_calibration.py::APPEARANCE_EXTREME_SIGMA``、``appearance_calibration.py::APPEARANCE_MIN_SIGMA_RATIO`` | class-5 deg≤24 按页/系统鲁棒统计（median/MAD→sigma、p05/p95）；宽支撑带 = max(物理下界, min(prior.low, p05−6σ)) .. min(物理上界, max(prior.high, p95+6σ))；soft() 只做召回/排序不作接受门；样本<8 回落固定 prior；class-3 不校准走原窄带。PRIORS（center/low/high/physical_low/physical_high，格）：stem_thickness(0.16,0.08,0.30,0.03,0.60)、stem_length_spacing(3.6,3.0,5.8,1.20,12.0)、head_width(1.30,1.05,1.75,0.60,3.20)、head_height(1.02,0.75,1.55,0.30,2.60)、beam_thickness(0.60,0.20,1.10,0.08,2.60)、dot_side(0.42,0.25,0.60,0.12,1.20)、rest_bulb_area_deg2(0.08,0.02,0.30,0.004,1.40)、flag_hook_height(1.60,0.60,3.20,0.15,5.00)。实测量（有头 stem 长度 median 3.60–3.63 格、p05 3.10–3.24；beam 厚跨字体 .47–.88 → 必须自校准）。行为接线当前只在 stem 长度软验证（其余家族观测/软排序）。 |
