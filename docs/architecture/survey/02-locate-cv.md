# 02 · 定位与视觉几何证据层审计（旧 Python v0）

- 审计对象：`archive/aiaomr-python-v0/`（下称"旧版"），只读。
- 审计日期：2026-11-12。审计人：audit-locate（task-2）。
- 证据口径：所有行号按当前归档快照计；行数用 `Measure-Object -Line` 实测；准确率/耗时只引用仓库内文档或测试的既有记录，未重新跑全量 pytest（任务要求）。
- 结论强度标注：**实测**（仓库内有数字+分母）/ **代码可判定**（读代码即可确定）/ **推断**（由代码结构推出，未跑）。

## 0. 一句话结论

旧版视觉层是"**几何定坐标、符号只出候选、判不准就弃权**"的可行骨架：page→system→measure→crop 的坐标链完整、可回溯，符号检测器（符头模板扫描、TAB 字形模板）在窄语料上精度很高；但它**没有干净的接口层**——阈值以像素/格混杂散落、跨层靠 `hints: dict[str, Any]` 传参、class-5 靠 `deg≤24` 布尔门控和事后补丁堆出来。C++ 重写应保留几何算法与坐标约定，重写接口与参数注册，丢弃 facade 链和三套灰度口径。

---

## 1. 模块清单与体量（Q1）

实测（`src/aiaomr/score/**`，只数 `.py`）：

| 范围 | 文件数 | 行数 | 备注 |
|---|---|---|---|
| `score/locate/**` 全部 | 52 | **8903** | 任务背景写"约 8200 行"，实测 8903（含 facade 与拆分后的实现模块） |
| `locate/staff/**` | 33 | **6121** | 背景写"staff/ 26 个文件"；26 是拆分前口径。现为 33 = `__init__` + 32 模块（heads/beams/stems/rests/accidentals/numbers 各自被拆成 2–4 个实现模块） |
| `locate/tab/**` | 9 | **1407** | 背景写 9 个文件，一致 |
| `locate/` 顶层（page/preprocess/system/ink/skeleton*/class5） | 10 | **1375** | — |
| `score/class5/**` | 7 | **1268** | scroll 355 / stitch 126 / align 348 / time_signature 121 / ink_read 101（实为 119，`Measure-Object` 不计末行）/ consensus 216 |
| `score/preprofile.py` | 1 | 315 | — |
| `cli/stage_input.py` / `stage_locate.py` / `stage_skeleton.py` | 3 | 250 / 263 / 279 | class-5 编排、定位编排、骨架编排 |

职责一句话（关键文件）：

| 文件 | 职责 | 关键常量归属 |
|---|---|---|
| `locate/preprocess.py` | 二值化阈值、行 run（谱线/TAB 线混在一起）、墨迹跨度 | `_ROW_MERGE_GAP`(:13)、`adaptive_cut`(:34)、`line_runs`(:62) |
| `locate/system.py` | **唯一**把五线组与 TAB 组配成 `System` 的地方 | `_TAB_GAP_MIN/MAX_DEG`(:25-26)、`_TAB_SPACING_RATIO`(:28) |
| `locate/page.py` | 一页→`Page`；每页一次 cut；填 headerX1；多页并行 | `_CHROMA_MAX`(:21)、`_PARALLEL_MIN_PAGES`(:24)、`_PAGE_FACTS_ATTR`(:27) |
| `locate/staff/lines.py` | 认五条等距线 + 谱线外短横加线 | `_SPACING_TOL`(:19)、`_LEDGER_*`(:25-35) |
| `locate/tab/lines.py` | 认 4/5/6 条 TAB 线 | `TAB_COUNTS`(:13)、`_TAB_SPACING_TOL`(:14) |
| `locate/tab/bars.py` | 在 TAB 带里找小节线、反复记号合并、系统首尾装饰 | `_BAR_COVERAGE`(:22)、`_REPEAT_GAP_DEG`(:27)、`_HEADER_REGION_RATIO`(:37) |
| `locate/staff/headers.py` | 谱号区右界 `headerX1`（谱号+调号+首系统拍号字形串） | `_HEADER_*`(:20-31) |
| `locate/staff/heads.py`(+`head_candidates/head_scan/head_templates/head_measure`) | 符头候选：解析椭圆多尺度多倾角模板 + `matchTemplate` | `head_templates.py:14-68`；`SCAN_TEMPLATE_INDICES`(:153) |
| `locate/staff/stems.py`(+`stem_detect/stem_columns/stem_model`) | 符干候选（按页厚度直方图） | `stems.py` 常量，见 `docs/detectors.md:100-103` |
| `locate/staff/beams.py`(+`beam_detect/beam_geometry/beam_layers`) | 横梁段/层/入射 | `docs/detectors.md:113-117` |
| `locate/staff/flags.py`(+`flag_hooks.py`) | 符尾钩数 | `docs/detectors.md:127-128` |
| `locate/staff/dots.py` | 附点 | `docs/detectors.md:151` |
| `locate/staff/rests.py`(+`rest_settle/rest_types/rest_video`) | 休止字形 | `docs/detectors.md:171-173` |
| `locate/staff/ties.py` | 连音线几何 | `docs/detectors.md:209-217` |
| `locate/staff/numbers.py`(+`numbers_chain.py`) | 印刷小节号链（M1/M2） | `numbers.py:34-45`，链校验 `numbers_chain.py:253/278` |
| `locate/staff/symbol_evidence.py` | 符号互相举证打分（pilot，**未接产品**） | `SUPPORT_WEIGHT`(:15) 等 6 个权重 |
| `locate/tab/digits.py`(+`digit_scan/digit_read`) | TAB 数字块/逐字形扫描、括号、刮弦斜线 | `digit_scan.py:198` 模板覆盖、`digit_read.py:19/72` |
| `locate/tab/glyphs.py`(+`glyph_svg.py`) | 字形切分/归一化/kNN/模板先验 | `glyphs.py:221 normalize`、`glyph_svg.py:42 load`；资产 `assets/glyphs/*.svg` |
| `locate/tab/slides.py` | 数字周围滑弦斜线 | `docs/detectors.md:334-342`（`HoughLinesP` 在 :47） |
| `locate/skeleton.py`(+`skeleton_const/templates/printed`) | 印刷号/拍号/调号/谱号/休止计数字形 | `skeleton_const.py:12-38`；入口 `skeleton_printed.py:190/256/286` |
| `locate/ink.py` | 灰度观测模型（纸色归一化+迟滞+质量门，P1a） | `INK_*`(:20-39) |
| `locate/class5.py` | class-5 UI 掩码、小节线闭合证据、裁片 deg 补丁 | `_UI_*`(:19-25)、`_WHITE_*`(:27-30)、`_BARLINE_*`(:32-41) |

关键判据的**唯一明细表**是 `docs/detectors.md`（506 行、约 200 个常量，机械校验 `tools/check_detector_docs.py`，见 `docs/detectors.md:3-5`）。`spec-v3.md` §5.2 只留索引（`docs/spec-v3.md:880-909`）。

---

## 2. 几何管线：page → system → measure → crop（Q2 前半）

### 2.1 坐标数据流（全部为图像像素坐标，原点左上，y 向下）

```
输入路径 list[str] + class
  │  load_rgb_image: exif_transpose → RGB；PNG 走 imagecodecs 快解（page.py:60-87）
  ▼
PIL.Image(RGB) ──detection_gray()──► arr: uint8[H,W]   # 彩色像素置 255（page.py:41-51）
  │                                    arr 只在定位/骨架阶段用，裁剪用原 RGB 图
  ├─ cut = adaptive_cut(arr)                     # 每页一次，P80-60 clamp[60,200]（preprocess.py:34-38）
  ├─ find_systems(arr, page_index, cut)          # 行 run → 五线组+TAB 组配对 → System[]（page.py:103）
  │     └─ line_runs(): 逐行 first/last 墨迹跨度、覆盖率>frac、厚度≤2.5×P25（preprocess.py:62-110）
  │     └─ pair_systems(): gap∈[2,20]·deg、TAB 线距>1.2×deg（system.py:53-84）
  │     └─ System: y0/y1=五线首末线 y；staffLines=5 条线 y；tabY0/tabY1；tabLines=n 条线 y（system.py:112-136）
  ├─ find_bars(arr, system, deg, cut)            # 小节线列 → MeasureBox[]（page.py:106）
  │     └─ bar_columns(): TAB 带内竖线覆盖>0.75 → 列聚簇 → 反复记号合并 → 首尾装饰剔除（tab/bars.py:40-74）
  │     └─ MeasureBox(index=页内序, printed=None, x0,x1,width)   # 全局 index 稍后重排（page.py:134-145）
  ├─ find_header_x1(arr, system, deg, cut)       # 谱号区右界；失败回退 headerX0+clamp(4deg,40,100)（page.py:108-117）
  ├─ Page(deg=median(system.deg))                # system.deg=(y1-y0)/4（contracts.py:46-48,87-90）
  └─ object.__setattr__(page,"_page_facts", PageFacts)   # arr/cut/dark/runs/extents/color（page.py:128-131）
  ▼
PageSet(pages, class, degGlobal=median(pages.deg))          # page.py:134-145
  ▼
measure/crop_plan.py::_band_of: top=y0-2deg, bottom=tabY1+1deg+1        # crop_plan.py:36-37,103-112
  ├─ 裁片横界 = 首盒 x0 .. 末盒 x1（小节边界切分）+ 可选谱号引用条 [headerX0,headerX1]（crop_plan.py:138-154,169-175）
  ├─ 缩放到 target_mp_min（默认 1.6MP），scale=sqrt(target/pixels)        # crop_plan.py:88-100,177
  ├─ Crop.box=[left,top,right,bottom]，deg=page_deg×scale，has_clef=True  # crop_plan.py:187-194
  └─ MeasureTask.hints={page,system,measures,stringCount,tabLines,deg,hasStrip,stripPx,part,parts}  # crop_plan.py:199-210
  ▼
cut[裁片像素] ──crop_layout()──► TabCropLayout(top_frac,bottom_frac,tab_fracs,strip_frac)  # tab/digit_read.py:139-170
  └─ scan_blocks_in_crop → DigitBlock(x_frac 裁片内比例, string=string_count-line_index)  # digit_read.py:49-69
  └─ 回页面坐标: page_x = crop.box[0] + x_crop/裁片宽×(box[2]-box[0])（见 detectors.md:102；实现在 score/tab/facts.py）
```

**坐标约定（必须原样移植）**：五线谱 `staffLines` 自上而下（contracts.py:70-72）；TAB `tabLines` 第 0 条 = 顶线 = **第 1 弦 = 最高音弦**（AGENTS.md:38；`digit_read.py:49-53` 用 `string = string_count - line_index` 换算为 IR 的"1 弦=最低音弦"）；`deg` 全仓唯一口径 `(bottom-top)/4`（contracts.py:46-48）；`MeasureBox` 与 `System.headerX0/X1` 是**页面绝对像素**，而 `DigitBlock.x_frac`、`TabCropLayout.*_frac` 是**裁片内比例**（两套坐标在同一函数链里混用，是最容易移植出错的接缝之一）。

### 2.2 五线谱符号证据链（输入/输出/判据要点）

统一输入：`arr`（检测灰度）+ `System` + `deg` + `cut`；统一原则：**只出候选，不出版音高/时值语义**（spec §2.1 :287，SP-06）。

| 符号 | 入口 | 输出 | 判据要点 |
|---|---|---|---|
| 谱线/加线 | `staff/lines.py:68/141` | `StaffGroup`、`LedgerLine` | 5 线等距 ±25%；加线区 0.4–8.5 格、单行段 1.5–3.0 格、厚度 0.06–0.17 格、相邻行重叠≥60%（:25-35） |
| headerX1 | `headers.py:87` | float 或 None | 首盒左端起 ≤10.5 格、谱线上下 0.5 格、抹线后 8 连通、**触及窗口右缘的截断块不算字形**（:108-111） |
| 符头 | `head_candidates.py:194` | `NoteHead(x,y,width,height,filled,score)[]` | 90 个解析椭圆模板（实心 36 + 空心环 36 + whole/minim 18）；候选中心带 ±2.5 格；模板分 0.70/空心 0.65；形状墨量 0.30–0.88；线/间网格容差 0.25 半格；x-NMS 0.8 格（`head_templates.py:14-68`） |
| 加线补扫 | `head_scan.py:203` + `head_candidates.py:263-267` | 追加符头 | 加线附近 x±1.0/y±0.8 格细条带；视频尺度（deg≤24）另有贴连救援 + header hollow 补扫 |
| 临时记号 | `accidentals.py` / `accidental_locator.py:213` | `AccidentalMark(kind∈{sharp,flat,natural,unknown},score,bbox)` | 符头左 0.0–1.3 格、y±0.75 格；结构竖笔 + 模板分数；认不准给 unknown（spec R-13 :276） |
| 符干 | `stems.py` / `stem_detect.py:307` | `Stem(x,top,bottom,thickness,direction,head_indices)` | 按页厚度直方图（中位线距倍数）+ 逐列暗行程合并；宽度取裁剪后行宽中位数（detectors.md:100-103） |
| 横梁 | `beams.py` / `beam_detect.py:291` | `Beam(x0,x1,top,bottom,stems,layer)` | 去线去干后 3×3 平滑；平行带斜率差≤0.30；白带证据分层（支撑≥0.30）；紧贴双梁按单层（detectors.md:113-116） |
| 符尾 | `flags.py:320` | `FlagMark(hooks,bbox,ink_bbox,stem)` | 自由端右侧窗口、钩数用"行段数 max / 列笔画层数 max"（detectors.md:127-128） |
| 附点 | `dots.py:313` | `DotMark(anchor,anchor_index,count=1)` | 独立小连通域 + 填充率≥0.50 + 左邻必须是头/休止/自身结构 + 符尾端头排除（detectors.md:151） |
| 休止 | `rests.py:343` → `rest_settle.py:47` | `RestMark(kind,hooks,dots)` | 候选生成不看符头；`settle_rests` 按类别做 rest-first/结构否决（detectors.md:171-173） |
| 连音 | `ties.py:148` | 后半符头下标 | 同 y≤0.30 格、间距 0.8–26 格、弧采样命中≥0.65（detectors.md:209-217） |
| 印刷号 | `numbers.py:136` → `numbers_chain.py:302` | `PrintedChain`（entries+reasons） | 五道闸：位置带/小节线锚定/字号/多位数合并/链校验；只做局部证据（spec S-06） |
| 骨架 | `skeleton.py:126` → `skeleton_cv.py:176` | `CvFacts`(timeSignature/keySignature/clef/printed/multiRest) | 16×24 归一化二值模板 + 模板分；调号靠竖笔配对（`skeleton_const.py:12-38`） |

### 2.3 TAB 符号证据链

| 符号 | 入口 | 输出 | 判据要点 |
|---|---|---|---|
| TAB 线组 | `tab/lines.py:28` | `TabGroup(start,count,top,bottom,spacing)` | 线数 4→5→6 依次试；线距容差 0.25；线距 >1.2×谱线距 |
| 小节线 | `tab/bars.py:40` | `MeasureBox[]` | TAB 带竖线覆盖>0.75；反复记号 `_REPEAT_GAP_DEG`=2 格 + 圆点落在 1.5/2.5 格；首尾 0.45×中位宽装饰剔除 |
| 数字块 | `digit_scan.py:368` → `digit_read.py:19` | `DigitBlock(x_frac,string,left,right,top,bottom,glyphs,tied)` | 灰度跨度≥8；带外扩 0.5 弦距；字形尺寸/面积门槛；两位合并 0.35 弦距；单块≤2 字形（detectors.md:229） |
| 逐字形 | `digit_read.py:72` | `DigitGlyph(x,left,right,string,width)` | 与块同扫描、不并块（供 R-20 补充 anchor） |
| 括号/连音 | `digit_scan.py:277 assemble_blocks` | `tied=True` | 左右括号各自剥离（detectors.md:230） |
| 滑弦斜线 | `tab/slides.py:152` | 斜率/长度/挂接 onset | 20°–75°、≥0.5 弦距、横向间隙≤1.2 弦距；块内重叠>50% 不算（detectors.md:239） |
| 字形分类 | `glyphs.py:154/221/258` + `glyph_svg.py:61` | 标签 0–9/X 或 abstain | 16×24 画布、σ=0.8、kNN k=5、accept 0.80/margin 0.02、±1 px 平移变体（detectors.md:233-235） |

**两条链的交汇点**是 `score/verify/onset_anchor.py`（R-20：TAB onset 页面 x 与符头 x 对账，Δx 偏置取中位）和 `score/tab/read.py::apply_machine_values`（机器值覆盖模型值，spec F-01）。审计范围内不展开，但 C++ 必须保留"TAB 是音符值主来源、五线谱只做音高对账"的分工。

---

### 2.4 失败路径与降级（写 outline 时容易被漏掉的一半）

旧版视觉层几乎不"报错退出"，而是把失败翻译成空结果或补充证据，下游再兜底：

- 一页没有任何系统：`find_systems` 返回 `[]`（system.py:104-106），`Page.systems=[]`、`deg=0`；只有 `stage_locate` 汇总后仍无系统才 `E_NO_SYSTEM` 阻断（stage_locate.py:275-278）。
- 找不到小节线：`find_bars` 返回 `[]`（tab/bars.py:68-69），`System.measures=[]`，headerX1 退化为整页宽（page.py:118-120）；该系统随后不会产生裁片（crop_plan.py:245-246）。
- headerX1 找不到字形：回退 `headerX0 + clamp(4×deg, 40, 100)`（page.py:112-114），这就是 gallery 上"谱号上半被当符头"的已知缺陷来源（headers.py:3-7；tests/score/locate/test_page.py:1-7）。
- 印刷号链任何异常：只发 `printed.chain.failed` warn，定位结果照用（stage_locate.py:158-167）；号链冲突只记 `gridUncertain`（stage_locate.py:105-128）。
- 多页并行任何异常：静默回退串行重算（page.py:188-197）——注意这会把"并行 bug"变成"只是慢"，测试必须显式断言走了并行（test_page.py:106）。
- 几何进程池起不来/预热失败：静默降级串行（geometry_jobs.py:57-71,146-166）。
- class-5 对齐/拼页/共识失败：一律 warn 不阻断（stage_input.py:127-134,235-251）。

**移植含义**：C++ 里"空结果"必须携带原因（`NoSystemBecause::NoLineRuns` 等），否则 outline 里"报警不阻断"的语义无法实现；旧版把原因丢在事件文本里，是弱契约。

## 3. 数据契约与隐式 hints（Q3）

`kernel/contracts.py`（pydantic，`extra="forbid"`，contracts.py:51-54）：

- `MeasureBox{index,printed,x0,x1,width}`：页面像素；`index` 是**页内显示小节序**，`_assemble_pageset` 再跨页统一重排（page.py:134-145）。class-5 插框时新框先写 `index=0`（class5.py:272），由同一处重排——**index 在一个阶段内被改写两次**。
- `System{id,page,y0,y1,staffLines[],tabY0,tabY1,tabLines[],measures[],headerX0,headerX1}`：`deg` 是 property（contracts.py:87-90）。
- `Page{path,width,height,deg,systems[]}`；`PageSet{pages,class,degGlobal}`（contracts.py:93-104）。
- `Crop{path,box[4],kind∈{system,reread,sheet},px,deg,has_clef:StrictBool}`（contracts.py:107-118）；`has_clef=False` 禁止送出（红线，AGENTS.md:48）。
- `MeasureTask{system,measures[],crop,hints:dict[str,Any],callId}`（contracts.py:121-128）——**hints 是整个视觉层唯一的跨层传参通道，且没有 schema**。

`hints` 实际键值（实测 grep 全仓 60 处）：

| 键 | 写入点 | 读取点 | 缺省 |
|---|---|---|---|
| `page` | `crop_plan.py:200` | `bridges.py:63`、`class5.py:82`、`tab/facts.py:95`、`storage/geometry_measures.py:109` | 1 |
| `system` | `crop_plan.py:201` | 同上 | `task.system` |
| `measures`（页内 index 列表） | `crop_plan.py:202` | `measure/rhythm_review.py:108` | — |
| `stringCount` | `crop_plan.py:203`、`bridges.py:153` | `measure/read.py:69`、`convert.py:127` | 4 |
| `tabLines`（页面 y） | `crop_plan.py:204` | `score/tab/facts.py` 链 | — |
| `deg`（已×crop scale） | `crop_plan.py:205` | 几何读链 | — |
| `hasStrip` / `stripPx` | `crop_plan.py:206-207` | `bridges.py:80-81`、`tab/facts.py:104-105` | False/0 |
| `part` / `parts`（裁片拆分序） | `crop_plan.py:208-209` | 事件/审计 | — |
| `digits`（`{measure: [{string,tied}]}`） | `bridges.py:97-100` | `measure/convert.py:129` | — |
| `timeSignature` / `keySignature` / `tuning` | `bridges.py:145-153` | `measure/read.py:79-82` | 无 |
| `expectedBlockCount` / `alarmReread` / `clef` | 读链后处理 | `measure/read.py:74,93,103` | 无 |
| skeleton 的 `page/stringCount/callId/title` | `stage_skeleton.py:240-245` | `score/skeleton/read.py:143-169` | — |

**隐式契约风险**：① 同一键有两种坐标系（`tabLines` 是页面 y，而裁片内用 `TabCropLayout` 比例换算），靠调用方记约定；② `deg` 在 `crop_plan.py:192` 已乘 crop scale，class-5 又被 `fix_task_deg` 覆盖（class5.py:74-90），是"补丁的补丁"；③ `page` 从 1 开始、`System.page` 从 0 开始（page.py:125 vs crop_plan.py:200），跨层加减 1 全靠人工；④ 键缺失时静默用默认值（4 弦/1 页），错误输入不会报错只会读错。

## 4. 算法、性能、并发与缓存（Q4）

### 4.1 OpenCV 依赖清单（实测 grep）

`connectedComponentsWithStats`(16) / `connectedComponents`(2)、`matchTemplate`(3，`TM_CCOEFF_NORMED` 3 次、`TM_CCORR` 1 次)、`ellipse`(4，`shift=4` 亚像素)、`findContours`+`RETR_CCOMP`(2)、`fitLine`(2，preprofile 倾斜)、`HoughLinesP`(1，`tab/slides.py:47`)、`resize/medianBlur/GaussianBlur/erode/dilate/rectangle/fillPoly/drawContours/line`、`warpAffine`（preprofile.py:151）、`Laplacian`（preprofile.py:318）。

**移植风险最大的是**：`matchTemplate` 的 NCC（大模板会走 DFT 路径，跨版本近似不同）、`connectedComponentsWithStats` 的标签顺序（代码多处按 `labels == index` 遍历，不依赖顺序，但 `_boxes` 输出 overlay 顺序依赖）、`ellipse(..., shift=4)` 的亚像素栅格化、`fitLine(DIST_L2)` 的鲁棒拟合。

### 4.2 复杂度与实测耗时

- 符头扫描：90 个模板（base band 裁剪为 54 个，`head_templates.py:152-159`）× 每条带 `matchTemplate`，单系统 `read_system` **2.31–2.50 s**，一页 5 系统约 12 s（`docs/staff-pitch.md:85-101`，本机、4650×342、deg=35.5）。
- 定位整页：ND 4 页/27 系统/102 小节冷跑 **locate 2.19 s / skeleton 0.69 s / read 20.83 s**（`docs/current-state.md:429-437`，测量时机器约 44% 外部负载，作者自注）。
- preprofile 缩略图口径 **<0.3 s/页**；全分辨率 detection_gray 在 34 MP 页要 **4–7 s**，所以必须先降采样（preprofile.py:30-31）。
- class-5 4 帧帧对齐 **2.31 s → 1.44 s（缓存命中）**（current-state.md:437）；SWM 12 帧 offset 校验约 **15 s**（current-state.md:504）。
- 几何 read 证据位重复检测 **约 11 s/页**（current-state.md:525，P4 代价）。

### 4.3 并发结构（两套并存）

- **定位阶段：线程池按页**。`_locate_parallel` 用 `ThreadPoolExecutor(min(pages, cpu))`，理由"cv2/numpy 在 C 层释放 GIL"；任何异常静默回退串行（`page.py:170-197`）。并行与串行结果要求逐字段一致（`tests/score/locate/test_page.py:90-108` 有断言）。
- **几何重读阶段：spawn 进程池**。`geometry_jobs.py` 用 `ProcessPoolExecutor(mp_context=spawn)`，worker 数 = `min(tasks, max(2, cpu*3//4))`（20 核→15，:28-32）；`_init_worker` 里 `cv2.setNumThreads(1)` 并预导入 `rhythm_second_opinion`（:35-41）；input 阶段就 `prewarm()`，locate 结束前 `wait_ready()` 把启动成本藏进 locate（`stage_locate.py:57-66,192-218,294`；池启动+首波实测 **4.6–5.0 s**，geometry_jobs.py:3）；结果只保留 wanted 小节（:199-218）。失败一律静默降级串行。

### 4.4 缓存键（全部手工实现，键不一致就会读到错结果）

| 产物 | 缓存键 | 出处 |
|---|---|---|
| pageset | `inputSha256 + preprocessKey`，信封版本 2 | `cli/geometry_cache.py:101-123` |
| skeleton | `inputSha256 + layoutKey + preprocessKey`，版本 2 | :126-144 |
| 页面画像 | 同上，版本 1 | :196-210 |
| 印刷号链 | `inputSha + layoutKey + 版本 2 + videoScale` | :213-250 |
| 几何节奏读数 | `inputSha + timeSignatures + layoutKey` | :148-171 |
| TAB 证据 | `inputSha + layoutKey` | :174-193 |
| class-5 帧对齐 | `inputSha + 逐帧 sha`，版本 1 | `cli/stage_input.py:51-96` |
| class-5 拼页 | `inputSha + 逐帧 sha + 页 sha`，`STITCH_CACHE_VERSION=4` | stage_input.py:145-184 |

`layoutKey = sha256(pageset.model_dump_json())[:16]`（geometry_cache.py:41-44）——**缓存间接依赖 pydantic JSON 序列化的逐字节稳定性**。`preprocessKey = PREPROCESS_VERSION + ops sha`（:64-80），deskew/lowres 改像素后 pageset/skeleton 必须失效。

另有两个"非序列化状态"：`PageFacts` 挂在 `page._page_facts` 私有属性上（page.py:26-38,128-130），`--resume` 读回 JSON 时自然没有；号链刻意不用它而另算 plain-L 灰度（stage_locate.py:131-148）。

### 4.5 冷/热路径与 `--resume`

- 冷跑要解码、detection_gray、adaptive_cut、line_runs 各一次（page.py:90-131）；`PageFacts` 是"一次算完供画像/号链复用"的记忆化，但仍会为号链再算 plain-L（stage_locate.py:131-148）。
- 热路径靠四层缓存：pageset / 画像 / 号链 / 几何读数（§4.4）；`--resume` 时页图甚至可以只 `Image.open` 拿尺寸、像素延迟到 read 阶段（stage_locate.py:239-248）。
- 幂等键命中（同名命令重跑）会自动等价于 `--resume`（stage_locate.py:182-190）；ND 普通重跑 **27.5s→1.5s**、`--resume` warm **1.49s**（current-state.md:434-436）。
- 风险：缓存之间是"各自校验各自键"的手工约定，`preprocessKey` 只覆盖 deskew/lowres 的清单（geometry_cache.py:64-80）；一旦新增一个改像素的预处理而不升 `PREPROCESS_VERSION`，pageset 会静默复用旧坐标。

## 5. class-5 机械输入归一化边界（Q5）

**准入**：只在 `--class 5`（`stage_locate.py:75-102,289`；`page.locate(class5_closures=True)`，page.py:200-216）。class-3 路径不 import、不运行。

- **UI 掩码只作"无证据"**：彩色覆盖（通道极差≥28 且亮度≥110）、深色行（整行均值<70）、播放头（列覆盖≥0.45 且宽≤6 px）→ `UiProfile.mask`，**不改谱面像素**（class5.py:19-25,93-129；detectors.md:291）。
- **白控件**：近白≥250 + 低彩度≤16 + 面积≥300 px，且"页底中位≥250 的白底页不找白控件"（class5.py:27-30,132-146）。黄色半透明高亮**不算**遮挡证据。
- **小节线闭合**：谱表段竖线覆盖≥0.75、线宽≤0.40 格、TAB 段可见覆盖≤0.30、竖线 run 贯穿≥0.95、±2 格白控件覆盖≥0.45；只有距系统右端≤1.5 格且与末框差≥2 格的闭合才建 `MeasureBox`（class5.py:32-41,205-275）。`_staff_ink_right` 用谱线行最右墨迹（:170-179），避免 `measures[-1].x1` 自我循环。
- **裁片 deg 补丁**：class-5 单系统条带裁片按 4 格算高度导致 deg 放大 **59.8 倍**，`fix_task_deg` 用 pageset 谱线间距重写 `task.crop.deg`（class5.py:74-90；detectors.md:304）。这是"上游几何假设错误 → 下游打补丁"的典型案例。
- **帧对齐/去重**：先印刷号链（每帧最小可信号排序），否则用边界系统重叠图（顶/底行差≤0.6 格、≥2 个系统、位移≥3.0 格、墨块 IoU≥0.65）（align.py:24-32,283-333）；保留优先级 = 号可读>TAB 完整>单位多>墨迹多>靠后帧（:336-344）。
- **机械拼页**：按 `assembly.bands` 全宽裁切堆叠，白缝 40 px，**首带保留帧顶**让标题/♩=96 进骨架 header 裁片；≥5 帧改走图像级滚动拼页（stitch.py:24,72-142；scroll.py:275-319）。
- **已知边界（均有文档）**：① 只有打上花火第 1 页有真值，其余帧不算独立样本（detectors.md:286）；② 4 帧多帧一致性默认关闭：真实 13 带只有 3 带完整覆盖且 2 带为曲内重复段误配，开启后 107→84 小节（detectors.md:312；stage_input.py:36-38）；③ SWM 拼页 120 框完整，但纯几何 read 仅 **54/120 complete**（current-state.md:503,510）；④ 雨爱旧 5→6 帧 fallback 有 58 px 误差，为守 canonical page sha 未修（current-state.md:504）；⑤ `estimate_offsets` 对已冻结语料"没缺陷就返回 legacy"，保证逐字节不变（scroll.py:292-293）——兼容性优先于正确性。

## 6. 测试与真值（Q6）

- **fixtures 两类**：合成图工厂（`tests/fixtures/pages.py::page_with_systems/staff_page/one_system_page`，见 test_system.py:8、test_page.py:19）与真图冻结样本（`tests/fixtures/staff/` 5 系统裁片 + `manifest.json` 绝对坐标；`tests/fixtures/staff/gallery/export` 5 页 GP8 导出图）。
- **单测**：`tests/score/locate/**` 24 个文件约 2 千行，按检测器一族一文件（lines/heads/stems/beams/flags/dots/rests/ties/accidentals/numbers/headers/glyphs/digits/slides），另有 `test_pinned_cut.py` 锁"传 cut 不调 adaptive_cut"。
- **真图 golden/门**：
  - 五线谱音高：ND p1 51/51 音、15/15 盒、0/2 纯休止盒、0 abstain（`docs/staff-pitch.md:58-66`；测试 `tests/corpus/test_staff_pitch.py` 14 passed，49.1 s）。
  - 五线谱节奏：符干/横梁/符尾/附点/休止各 51/51、51/51、51/51、51/51、22/22（`docs/staff-rhythm.md:57-60`）——**单页样本**。
  - 骨架 CV：gallery 5 页 88 个印刷号读出 84、LOO 100%（detectors.md:58-59）；但测试门只断言 `>=74` 且 min=1/max=88（`tests/corpus/test_skeleton_cv.py:55-61`），**门比文档结论弱**。
  - TAB 机器读：ND 73/73、六兆年 127/127（current-state.md:382）。
  - class-5：花火 page1 88/88、bars 51/51、barErrors 0（detectors.md:306）；整曲 107/107+303/303、audit 0/0（current-state.md:512）。
  - 几何正确率口径：**28/28/0** = 雨爱 28 个 high/medium display 小节的 GT 验证，`acceptedWrong=0`（current-state.md:489,512,525）；配套 `read.parse` acceptedGeometry 67 / acceptedModel 3 / abstained 13、coverage 0.8434（current-state.md:489）。注意它是**验收门**不是准确率，样本是"非 complete 小节"的人工 GT，作者自己写明"盲读修正了 GT 的 8 处内容错误"（current-state.md:485）。
  - 已知回归：m55（beatLevel 105/107，后消失于 106/107，见 current-state.md:489 vs :512）；SWM d18（单八分旗读成 3 钩，接受为已知回归，current-state.md:516,524）。
- **测试体量**：全量 pytest **1492 用例 / 345.8 s**（current-state.md:439）；P4 后 845 passed / 31 skipped（current-state.md:526）。**没有端到端真页面 golden 门**是文档明列的 P0 缺口（current-state.md:407）。

### 6.1 测试盲区（移植验收要补的）

- **跨分辨率**：fixtures 混了 deg≈17（花火截图）与 deg≈35.5（ND 扫图），只有定性检查（current-state.md:479）；视频尺度 deg≈13–24 的判据基本只由 SWM/花火验证。
- **5/6 弦**：现有语料全是 4 弦（current-state.md:415），L-01 不会被现有测试抓到。
- **噪声负样本**：detectors.md:271 明写"页码/UI 数字在 class-3 语料没有样本（0<3），只记录不调参"；临时记号负样本仅 3 个（staff-pitch.md:99）。
- **端到端 golden**：文档自认"无端到端真页面 golden 门"是 P0 缺口（current-state.md:407）；
- **并行等价**：只有定位线程池有"并行==串行"断言（test_page.py:90-108），几何进程池没有等价的逐字节断言。

## 7. 问题清单（Q7）

编号 L-xx；P0=移植前必须解决，P1=移植中必须重写，P2=可延后/记录。

**P0**

- **L-01 P0｜TAB 只认 4 线，5/6 弦必有错**：`find_tab_group` 按 4→5→6 试，4 线条件对 5/6 线组的前 4 条线永远成立，因此 `TabGroup.count` 恒为 4（tab/lines.py:41-58）。文档也承认（current-state.md:415），但 detectors.md:227 仍登记 `{4,5,6}`。后续 `string = string_count - line_index`（digit_read.py:49-53）直接吃这个 count → 5/6 弦谱的弦号必然系统性偏移。**C++ 必须先修（改成尝试 6→5→4 或按线距连续性增长）再迁移。**
- **L-02 P0｜hints 字典是唯一跨层契约且无类型**：11+ 个键、两种坐标系、5 个静默默认值、写读分散在 6 个模块（见 §3 表）。C++ 应改成带单位的强类型 `MeasureHints` 结构体，禁止 `std::map<string, any>` 风格。
- **L-03 P0｜阈值散落，且大量绝对像素违背 spec R-03**：R-03 规定"行/列投影阈值必须以 deg 为单位，禁止绝对像素常量"（spec-v3.md:266）。实际存在 `_ROW_MERGE_GAP=2` px（preprocess.py:13）、`_COL_MERGE_GAP=3` px（tab/bars.py:24）、`_REPEAT_DOT_MIN_AREA=6` px²（:30）、`_MIN_GRAY_SPAN=8`（digit_scan.py）、`INK_BLOCK_PX=64`/`_FWHM_SCAN_PX=12`（ink.py:20-39）、class-5 全部 px 常量（class5.py:19-41）、scroll.py 全套 px（:23-43）、`_FLAG_STROKE_MIN_ROWS=2` 行（flags.py）。detectors.md 自己也在登记 px 值（detectors.md:19,36,37）。机械检查只查"模块级常量是否登记"，查不出"单位是否合规"（docs/detectors.md:3-5 + `tools/check_detector_docs.py`）。
- **L-04 P0｜class-5 裁片 deg 放大 59.8 倍靠事后补丁**：`crop_plan.py:192` 用 `deg*scale`，单系统条带高度被当 4 格 → `fix_task_deg` 覆盖（class5.py:74-90）。根因是"裁片 deg 的语义没有在契约里定义"。C++ 应把 `Crop.deg` 定义为"裁片内实测谱线间距"，并在裁片生成处算，而不是缩放页面 deg。

**P1**

- **L-05 P1｜缓存键依赖 pydantic JSON 逐字节**：`layout_key` = `sha256(pageset.model_dump_json())`（geometry_cache.py:41-44）。C++ 需要一个**规范化 JSON 序列化器**（固定字段序、固定浮点格式），否则跨实现/跨版本缓存永久 miss 或误命中。
- **L-06 P1｜三套灰度口径并存**：① `detection_gray`（彩色置白）用于定位/骨架；② 号链刻意用 plain L（stage_locate.py:131-148）；③ `ink.normalized()` 又给一套"255−contrast·255"旧约定（ink.py:57-59）。同一页三份灰度，任何一处改口径都会造成跨产物不一致。
- **L-07 P1｜adaptive_cut 重复实现**：`preprocess.py:34-38`、`skeleton.py:122-123`（`page_cut` 内联同一公式）、`class5.py:216` 再调一次；`preprofile.py` 亦复用。改阈值要改 3 处。
- **L-08 P1｜OpenCV 版本与浮点确定性**：`matchTemplate` NCC 的 DFT 路径、`connectedComponentsWithStats` 的标签顺序、`ellipse(shift=4)`、`fitLine` 都会跨版本产生 ±1 px 级差异；`cv2.setNumThreads(1)` 只在 worker 里设（geometry_jobs.py:39），主进程未设。C++ 必须"锁版本 + 单线程 + 固定实现"三件套。
- **L-09 P1｜私有属性承载整页事实**：`page._page_facts`（page.py:26-38,128-130）绕过 pydantic 字段、`--resume` 后消失、用完即丢（stage_locate.py:284-287）。行为随调用路径变化（画像 vs 号链要不同灰度），是最容易在 C++ 里漏掉的隐式状态。
- **L-10 P1｜两套并行模型**：定位线程池（page.py:170-197）+ 几何 spawn 进程池（geometry_jobs.py）；池的预热逻辑在 CLI 编排层（stage_locate.py:57-66），失败静默降级。C++ 里应统一成"阶段级并行策略"而不是让编排层管生命周期。
- **L-11 P1｜class-5 共识拼页默认值与文档相反**：stitch.py:8 文档写"`consensus` 打开时（默认）"，函数默认参数也是 True（stitch.py:72-73），但生产开关 `_CONSENSUS_ENABLED=False`（stage_input.py:36-38）。真实 4 帧开启后指标从 107 掉到 84（detectors.md:312），所以生产是对的、文档是错的；C++ 不要把这段"默认开、生产关"的代码原样搬。
- **L-12 P1｜facade 与实现双写**：`heads.py` 163 行全是 re-export（:15-163）；`digits.py` 50 行同理（:13-50）；`numbers.py` 把 `numbers_chain` 当 `_impl` 并把自身当只读上下文传进去（numbers.py:6-9,20-33）。这是 §5.2 文档锚点逼出来的结构，**不是设计**。C++ 不要复刻；改文档锚点。
- **L-13 P1｜符头模板扫描成本**：90 模板 × 多带，单系统 2.3–2.5 s，一页约 12 s、整本分钟级（staff-pitch.md:87-101）；base band 已裁到 54 张（T29，head_templates.py:152-159）。若 C++ 要让五线谱节奏进主路径，必须做金字塔/ROI 预筛，不能直接翻译。
- **L-14 P1｜视频尺度分支散落且无注册表**：`deg≤24` 门控出现在 flags/beams/rests/stems/dots/keysig/numbers/appearance 等 8+ 处（如 flags.py:128、rests.py:184、beams.py:301、skeleton_const.py:25、appearance_calibration.py），每处都配"class-3 不进入"注释。应集中成 `Profile{video_scale}` 或参数集，避免漏门控。
- **L-15 P1｜印刷号链双层结构**：`numbers.py` 常量 + `numbers_chain.py` 实现 + 通过"把 facade 当上下文传入"避免循环 import（numbers.py:6-9）。移植时直接做成一个模块。

**P2**

- **L-16 P2｜文档自认的待接线项**：谱线厚度上限"原 `locate.max_line_thickness_px` 键已删除，当前用 2.5×P25 动态代理"（detectors.md:416，自认 X2 待修）。
- **L-17 P2｜未接线/负结果能力**：X 符头/tuplet/多声部明确不接线（detectors.md:242-250）；`symbol_evidence.py` pilot 未接产品（current-state.md:514）；head-anchored 顺序检出 pilot 无新增召回（current-state.md:523）。移植时**不要**把这些当既有能力。
- **L-18 P2｜窄样本过拟合**：class-5 页 1 单页真值、staff 单页 51 音、SWM 单曲、骨架 gallery 5 页；多份文档明写"未用真值调参/待标定"（detectors.md:18,503,506；staff-pitch.md:99-104）。C++ 的回归门必须沿用"样本数<3 不接线"的纪律（detectors.md:242-250）。
- **L-19 P2｜被跳过的休止与裁片切分**：`_groups_of` 按 `index` 连续段切裁片（crop_plan.py:115-135），多小节休止段会被切开；`skip_measures` 与 `hasStrip` 的交互没有测试锁（crop_plan.py:157-226）。
- **L-20 P2｜坐标与编号的 ±1 手工约定**：`page` 1 基 vs `System.page` 0 基；`chain.entries.page` 0 基而报告 1 基（stage_locate.py:108-111）；class-5 插框 `index=0`（class5.py:272）。C++ 用强类型 `PageIndex/SystemId/MeasureIndex` 区分。

## 8. 旧文档与代码不一致（单列）

1. **TAB 线数**：detectors.md:227 与 `tab/lines.py:13` 登记 `{4,5,6}`，实际恒得 4；只有 current-state.md:415 承认这个 bug。文档两处互相矛盾。
2. **五线谱音高接线状态**：spec §2.11 SP-07 写"已接为 verify 的 A2 独立对账证据"（spec-v3.md:540）；但 `docs/staff-pitch.md:103` 和 `current-state.md:402` 都写"仍未接线"。代码实测**已接线**：`score/verify/pitch_evidence.py:38 staff_pitch_evidence` 被 `cli/stage_verify.py:135,145` 调用并写 `judgements.staffPitch`。旧文档过期。
3. **class-5 共识拼页默认值**：`score/class5/stitch.py:8` 写"默认打开"，生产 `stage_input.py:36-38` 默认 False（详见 L-11）。
4. **legacy 体量**：`legacy/README.md:11` 写 `spec-staff.md` 429 行，实测 **332 行**；写 staff 目录"13 个文件约 1776 行"，实测 13 个文件 **1524 行**。
5. **R-03 与 detectors.md 冲突**：spec 禁止绝对像素常量（spec-v3.md:266），detectors.md 却大量登记 px 值（如 :19 `_ROW_MERGE_GAP=2 px`、:36 圆点面积 6 px、:37 圆点外接框 0.8 deg 混用）。规范与判据表不一致，先改哪边没有定论。
6. **几何正确率两代数字混用**：current-state.md §9 的"2/7 逐拍正确"（:323）与 §16-19 的"28/28/0"（:489）是不同任务/不同尺子（§9 是废弃的时值层，§16 是 P3a-2 的 GT 验收），文档没有在 §9 标注"已被取代"，容易被误读成同一指标。
7. **骨架门与文档数字不一致**：detectors.md:58 声称 88 号读出 84、LOO 100%；测试门只断言 `>=74`（`tests/corpus/test_skeleton_cv.py:59`），门槛低于文档结论。
8. **"staff/ 26 个文件" vs 实际 33**：任务背景口径（26）与当前快照（33，含 facade 拆分）不一致，写 outline 时按 33 引用。

## 9. 保留 / 重写 / 丢弃（Q8）

### 9.1 保留（算法与约定原样移植）

- **坐标语义**：`staffLines` 自上而下、TAB 顶线 = 第 1 弦 = 最高音弦、`deg=(bottom-top)/4`、MeasureBox/Crop 页面像素 + `DigitBlock.x_frac` 裁片比例。这是全仓最值钱的约定（contracts.py:46-48,70-72；AGENTS.md:38）。
- **page→system→measure 三段式**：行 run → 五线组/TAB 组唯一配对（system.py）→ 小节线（tab/bars.py）→ headerX1（headers.py）。配对只在 system.py 的规矩必须保留。
- **符号检测的三种手法**：① 解析几何模板 + NCC 滑窗（符头/临时记号/骨架字形，不依赖字体文件）；② 结构判据（符干列行程、横梁平行带/白带、符尾钩计数）；③ TAB 字形归一化 + kNN（SVG 资产、单套刻印字体）。
- **弃权优先**：`unknown`/`abstain` + 原因码是这套系统的核心资产（rests 的 unknown、beam 的 conflict、digits 的 abstain、skeleton 的 abstain 回退模型）。C++ 用 `std::variant<Value, Abstain{reason}>` 表达，不要用 optional 吞掉原因。
- **证据与像素分离**：class-5 UI 掩码只作"无证据"、闭合只写证据、不改像素（class5.py:1-5）；这条哲学必须保留。

### 9.2 重写（接口与工程结构）

- **vision 模块切分**（建议 5 个 target，依赖单向）：
  `vision/core`（ImageView、RGB/Gray、EXIF、彩色掩码、binarize、line-runs、deg/坐标类型）→ `vision/layout`（staff/tab 组、System、bars、headerX1、ledger）→ `vision/symbols`（heads/stems/beams/flags/dots/rests/ties/accidentals 各自纯函数）→ `vision/skeleton`（glyph templates + 骨架读数）→ `vision/class5`（UI 掩码/闭合/align/stitch）。`geometry_evidence` 单独一 target（onset anchor、evidence graph），只依赖 core+layout。
- **纯函数签名**：`DetectResult<Head> detect_heads(const GrayView&, const SystemGeometry&, const DetectParams&)`；输入不读文件、不持状态、不写盘；head_scan 的模板缓存用显式 `TemplateSet` 传入而不是 `@lru_cache` 全局（head_templates.py:111）。
- **参数注册表**：`struct DetectorParam {id, unit(deg|px|ratio|count), value, source, samples, doc_ref}`，由 TOML/生成头文件在编译期生成；CI 里跑"代码常量 ↔ docs 表 ↔ 测试锁值"三方一致性检查（旧版 `tools/check_detector_docs.py` 的等价物），并**强制 unit 字段**，禁止 px 默认值。L-03 的直接对策。
- **并行粒度**：阶段级固定策略——locate/skeleton 按页（线程）、rhythm/read 按系统（线程池，C++ 不需要 process pool）、class-5 帧画像按帧；所有 merge 按稳定 key（page,system,measure）排序后归并，禁止依赖完成顺序。全局 `cv::setNumThreads(1)`，并行由自己的 `parallel_for` 控制。
- **确定性契约**：① 锁 OpenCV 精确版本（vcpkg 固定 baseline），NCC 不走 DFT 分支（模板尺寸限幅或自写相关）；② 所有舍入显式声明——**注意 Python `round()` 是银行家舍入，`std::round` 不是**，`int(round(x))` 的地方要用 `std::nearbyint`/`llround` 并按旧行为验证；③ `np.percentile` 默认线性插值、`np.median` 取中位两数均值，需在 C++ 里显式复刻；④ 连通域只按 `(y,x,area)` 排序后使用，不用 OpenCV 标签顺序；⑤ 规范化 JSON（字段序、浮点格式化、无 NaN）作为缓存键输入。
- **颜色/灰度统一**：只保留一条 `detection_gray`（彩色置白）与一条 `plain L`，在 API 上命名区分（`DetectionGray` / `Luma`），其它旧灰度约定（ink.normalized）删除。
- **class-5 归一化独立成阶段**：`NormalizeResult{frame_order, dedupe, bands, stitch_mode, warnings}` 显式产物，UI 掩码与闭合作为"证据 + 置信"输出，而不是 `deg≤24` 散落布尔。

### 9.3 丢弃

- 全部 facade/re-export 层（heads.py、digits.py、numbers.py 的 re-export 段）与 `_PAGE_FACTS_ATTR` 私有属性通道。
- `ink.py::normalized()` 旧灰度约定与三处 `adaptive_cut` 复制实现。
- `_CONSENSUS_ENABLED` 死开关与 consensus 生产路径（机制可留实验 target，默认不编入产品）。
- `symbol_evidence.py` 作为产品代码（保留为 dev-only 分析工具）；`_fast_png_image` 的 imagecodecs 特例（C++ 用 libspng 直接解）。
- 5/6 弦 bug 的旧逻辑（L-01）。

### 9.4 给 `doc/architecture/survey.md` 的 5 条输入建议

1. **数据契约先行**：把 `Page/System/MeasureBox/Crop/MeasureTask` 的字段名、单位、坐标系、基数（0/1 基）、生命周期（哪些阶段可写）写成 outline 的 §数据模型，再谈模块。旧版所有难移植的问题都能追到"契约没写清"（L-02/L-04/L-09/L-20）。
2. **视觉层分 5 个 target + 1 个证据 target**，依赖严格单向；检测器函数只吃 `view + geometry + params`，禁止读全局状态；弃权用 variant 表达。
3. **参数注册表 + 单位强制**：每个常量带 `unit` 与 `doc_ref`，CI 三方一致；像素常量必须写明"为什么不能用格"（对应 L-03 与 spec R-03 的冲突要先在 outline 里裁决）。
4. **并行与确定性写进架构**：阶段级 parallel_for + 全局单线程 OpenCV + 规范化 JSON 缓存键 + 舍入/插值策略表；porting 验收门用旧版 `corpus/` 做逐页 JSON 等价比对（不要只看最终 gp5）。
5. **class-5 是一等输入类别，不是 locate 的补丁**：Normalize（帧对齐/去重/拼页/UI 证据）产出显式结构，locate 只吃归一化后的页；`deg` 在裁片契约里定义为"裁片内实测值"，从根上消掉 L-04。

### 9.5 建议的移植里程碑（按风险排序，供 outline 排期）

1. **M1 坐标与契约**：core（ImageView/Luma/DetectionGray/deg/坐标类型）+ layout（line runs、staff/tab 组、System、bars、headerX1）。验收：`corpus/` 四曲 pageset 与旧版逐页 JSON 等价（允许 float 容差 0，先按旧舍入复刻）。
2. **M2 TAB 证据**：digits/括号/滑弦 + 字形模板（SVG→PNG 资产）+ 弦号映射（**先修 L-01**）。验收：ND 73/73、六兆年 127/127 对拍。
3. **M3 骨架**：印刷号/拍号/调号/多小节休止（含视频尺度分支集中化）。验收：gallery 88 号、四曲留出、花火 16/2/12。
4. **M4 五线谱符号**：heads→stems→beams→flags→dots→rests→ties 顺序接线；每族先移植"候选+弃权原因"，再接时值。验收：ND p1 51/51、51/51 组件门。
5. **M5 class-5 归一化**：align/stitch/scroll（先把"legacy 兼容门"翻译成显式选项，而不是隐式返回旧结果）+ UI 证据。验收：花火 4 帧 13 系统、SWM 30 系统/120 框。
6. **M6 并行与缓存**：阶段级并行 + 规范化 JSON 键；验收：冷/热耗时与旧版同量级，重跑产物 sha 不变。

## 10. 未验证 / 存疑（供 Lead 判断）

- 未重跑任何测试；文中准确率、耗时全部转引旧版 docs/测试注释，未独立复算。
- `score/locate/**` 实测 8903 行与任务背景"约 8200 行"不符；`staff/` 实测 33 文件与背景"26"不符（拆分口径差异，见 §1）。
- 任务范围里的 `legacy/geometry/**` 不在 `archive/aiaomr-python-v0/src/aiaomr/legacy/`，而在仓库归档根的 `legacy/geometry/`（`legacy/README.md:1-20`）；本报告只做了体量与 README 对照，未逐行审旧几何算法（它是被废弃的另一条路线）。
- class-5 的 `consensus.py` 只读了文档与调用点，未逐行读 216 行实现（生产默认关闭，优先级低）。
- 5/6 弦 bug 的结论是"代码可判定"（未用 5/6 弦真图复现）；现有语料全是 4 弦。
- "OpenCV 版本间不确定性"是推断（基于 `matchTemplate`/`fitLine` 的已知实现差异），未做跨版本 A/B。
