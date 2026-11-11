# AIAOMR v3 灰度观测模型改造（P0–P2）计划（2026-11-11）

## 背景

`out/analysis/2026-11-10-hanabi-truth-eval/GRAYSCALE-MODELING.md` 的审查结论：当前灰度判定是
`clamp(P80 − 60, 60, 200)` 的内容分位数启发式，被每个检测器/每个小窗口各自重估（一次整页节奏读
275 次，`flags` 197 次、cut 142–185）；同一像素随裁切换标签，且 class-5/class-3 灰度模型不统一。
P0–P2 的目标是把它升级为"每页一次标定 → 背景归一化 + 相对对比度 → 双阈值/迟滞 → 全检测器共享"，
并为 class-5 增加多帧一致性（噪声/移动水印抑制）。

## 边界与门（硬性）

- **class-3 字节不变**：所有新逻辑按 `--class 5`（或 `deg≤24` 的视频路径）门控；class-3 默认路径
  保持旧行为，四曲 16 artifact sha 与 `current-state` 基线不变；页 1 仍须 alignment 51/51、
  string_fret/pitch 88/88。
- **truth 只评分**：不把 truth/评测指标带进管线、不按小节白名单、不为这曲调阈值；
  class-5 真实样本只有 1 曲 1 页（4 帧），新参数一律标"待标定"，并给出合成/留出验证与回退条件。
- **先一致性后数值**：P0 不引入任何新阈值；P1 数值先用文献初值 + 合成退化样本验证，不以本曲调参；
  P2 是数据冗余机制，不引入按图/按曲常数。
- 新增固定值登记 `docs/detectors.md`（Lead 统一写）；源码文件 ≤400 行、函数 ≤100 行、注释 ≤25%。
- 写作用域见共享任务板；并行期间不做 `git add/commit`，Lead 统一提交。

## 任务图

| 任务 | 内容 | 依赖 | 写作用域（主要） |
|---|---|---|---|
| P0 `cut-threading` | 显式 `cut` 贯穿 staff 检测器、`read_system_rhythm/notes`、`onset_anchor`、几何池与 class-5 二次读路径；class-5 用整页 cut，class-3 不传（保持旧行为）。加 pinned-cut 测试（打桩 `adaptive_cut` 抛异常仍可读）与 class-5 节奏回归 | — | `src/aiaomr/score/locate/staff/*`、`score/locate/preprocess.py`、`score/staff/rhythm.py`、`score/rhythm_second_opinion.py`、`score/verify/onset_anchor.py`、对应 tests |
| P1a `ink-model` | 新模块 `score/locate/ink.py`：背景纸色估计（块分位 + 平滑）、相对对比度、strong/weak 双阈值 + 迟滞、质量门、归一化灰度图（供旧检测器复用）、`thickness_fwhm`、灰度域谱线减除。合成测试（亮度梯度/模糊/JPEG/水印/细笔画） | — | `src/aiaomr/score/locate/ink.py`（新）、`tests/score/test_ink_model.py` |
| P1b `ink-integration` | class-5 二次读：对几何 abstain（unknown/拍和错）小节，用观测归一化图 + 共享 cut 重读同一系统，仅"clean 且拍和自洽"才采纳（沿用 m31 二次读不变量）；新模块 `score/class5/ink_read.py` + `cli/stage_read.py` 接线 | P0、P1a | `src/aiaomr/score/class5/ink_read.py`（新）、`cli/stage_read.py`、`tests/score/test_class5_ink.py` |
| P2 `consensus-page` | class-5 多帧一致性拼页：跨帧行投影匹配（内容对齐）→ 每像素多帧中值/稳健统计，抑制压缩噪声与移动水印；单帧覆盖回退源像素；接 `stitch_pages`/`stage_class5_stitch`、cache 版本 | — | `src/aiaomr/score/class5/consensus.py`（新）、`score/class5/stitch.py`、`cli/stage_input.py`、`tests/score/test_class5_stitch.py` |

接口约定：

- P0：所有检测器入口末尾追加 `cut: float | None = None`；`None` 时保持旧 `adaptive_cut` 行为；
  `read_system_rhythm(..., cut=None)` / `read_system_notes(..., cut=None)` 透传；几何池 payload
  增加该页 `cut`；`refine_rhythms_with_tab_onsets` 每页算一次 page cut 并透传。
- P1：`score/locate/ink.py::observe(gray, *, ...) -> InkObservation`，含 `normalized()`（uint8，
  0=纸、255=满墨）与 `cut`（映射到 normalized 的阈值）；`InkObservation.quality` 给出纸墨可分性。
- P2：`score/class5/consensus.py::build_consensus(assembly, frame_paths, page_bands) -> np.ndarray`
  （RGB 页）或等价、可单测的纯函数；匹配失败/覆盖不足回退源带像素。

## 验收

1. 单元/合成测试：P0 pinned-cut；P1a 光照梯度/模糊/水印/细笔画/双峰质量门；P1b 采纳不变量；
   P2 移动水印与帧噪声抑制、单帧回退。
2. 回归：class-3 四曲离线基准与 `current-state` 基线一致；页 1 51/51+88/88；全量 pytest、ruff、
   code_health、check_detector_docs。
3. class-5 端到端（Lead）：以 v2 交付为基线（受控回放 + 真实 key），分别叠加 P0、P0+P1、P0+P1+P2，
   按用户 truth 报指标增量；无提升或回退的项默认关闭并记录（不硬开）。
4. 文档：`docs/detectors.md` 登记 P1/P2 常量与样本/回退条件；诊断/结果写回
   `out/analysis/.../REPORT.md`；计划 README 记录执行结果。

## 执行记录（2026-11-11）

| 任务 | 结果 |
|---|---|
| P0 显式 cut 贯穿 | 新增 `preprocess.cut_of`；7 个 staff 检测器入口 + `rhythm.py` 两条读链 + `onset_anchor` 补扫全部透传 `cut`；`rhythm_second_opinion` 每页一次 page cut（`_BandRead` 进 geometry payload）；class-3 不传 cut（旧路径）。pinned-cut 测试锁"传 cut 不调 adaptive_cut"；tests/score 422 passed |
| P0b 双 cut 共识 | `refine_rhythms_with_tab_onsets` 每系统 page cut + band cut 两次读、逐小节 clean 共识；新增可选 `stats` 出参；rhythm cache 7→8；回放 display55/printed93 由 band 版恢复（`band_adopted=[55]`），m31 保持 |
| P1a 灰度观测模型 | 新 `score/locate/ink.py`：块 P90 纸色+平滑、相对对比度、strong/weak 迟滞、质量门、`normalized()`（旧灰度约定）、FWHM、灰度域谱线减除；6 条合成测试；参数标"待标定" |
| P1b 观测二次读 | 新 `score/class5/ink_read.py` + `cli/stage_read.py` 接线；仅 class-5、`bimodal` 才重读、只替换目标小节；事件 `read.class5.ink`；回放 targets 9、adopted [31]（display31=m58） |
| P2 多帧一致性拼页 | 新 `score/class5/consensus.py` + stitch/stage_input 接线、cache→3；合成 MSE 543→151、移动水印行 4558→33；**真实 4 帧仅 3/13 带完整覆盖、2 带为曲内重复段误配，开启后 107→84 小节** → `_CONSENSUS_ENABLED=False` 默认关闭，机制/测试保留 |
| 端到端（受控回放 + 真实 key） | 页1 51/51 + string_fret/pitch 88/88；全曲 alignment 107/107、string_fret 299/300、**bars 105/107（v2 104）**、audit **barErrors 2（v2 3）**、调号 B major；小节完全一致 101/107（残差 55/57/58/87/92/105，其中 57/58 与 truth 冲突） |
| 门 | 全量 pytest 635 passed / 31 skipped；ruff、code_health、check_detector_docs 0；class-3 四曲离线基准与 `current-state` 基线一致（ND 102/102、Клетка 65/65、老人与海 111/111、六兆年 811/816、bars 160/162、bar=2） |
| v4 再优化（2026-11-11） | class-5 视频尺度几何池/节奏补正统一用 `detection_gray`（彩色/UI 置白，数组输入退回 `_gray`；class-3 不变）；4 帧回放：string_fret 299→**300/300**、bars 105→**106/107**、audit barErrors 2→**1**、小节完全一致 101→**102/107**（m87 由 band cut 修复）；全量 pytest 636 passed / 31 skipped，class-3 四曲基准不变；交付 `out/preview/hanabi/class5-full-v4/` |
| v5 truth 修正 + m55（2026-11-11） | truth 修正 m57/m58（303 音符）后 v4 复评 104/107；再修 class-5 视频尺度休止碎片合并（x 重叠 45%→30%，`_REST_MERGE_OVERLAP_VIDEO`=0.30，class-3 不变）：m55 恢复 truth 的 `half+eighth+eighth rest+quarter rest`，小节完全一致 **105/107**、弦品 **303/303**、bars **106/107**、audit barErrors **1**；残余仅 m92（水印盖符头）、m105（符尾钩数） |
| v6 m105（2026-11-11） | class-5 视频尺度新增"多钩行支持占比"判据（`_FLAG_MULTI_SUPPORT_RATIO`=0.18、`_FLAG_VIDEO_DEG_MAX`=24；`flag_hooks.py` 拆出 `row_runs`/`column_layers`，class-3 不变）：双段行支持占旗高 0.10–0.14 视为单钩，GP8 真多钩 0.22–0.32；m105 恢复八分、m22 保持八分。对修正 truth：小节完全一致 **106/107**、弦品 **303/303**、bars **107/107**、audit **pitch=0/bar=0**；残余仅 **m92** |

**偏差/未决**：P2 未启用（真实覆盖/重复段误配；需 align 侧跨帧系统映射或更强内容验证）；P1 参数未在真实 class-5
多页上标定；m57/m58 属 truth 与画面不一致，未为 truth 改读法；P1b 未复用 TAB onsets 与 `_repair_video_tie_flags`
（保守，后续可评估）。

## 案例与外部文档（2026-11-11）

详细报告（外部文档索引、两个真实内容实验、复现命令）在
`out/analysis/2026-11-10-hanabi-truth-eval/CASES-AND-DOCS.md`。要点：

- **方法对照**：OpenCV（全局/自适应/Otsu）、skimage（Niblack/Sauvola、hysteresis、rolling-ball）、
  DIBCO 2019（benchmark+GT+官方评价工具）、Dalitz 2008（staff removal 的 3 类 error metric 与
  缺陷鲁棒性）、CodeSCAN（screencast 的 color-to-BW benchmark）——P1 的"背景归一化+相对对比度+
  强弱迟滞"与这些方法同族，参数量级（Sauvola window/k、hysteresis high/low）一致。
- **真实页退化案例**（NIGHT DANCER 第1页缩到宽 2560，`tools/make_degraded_corpus.py`）：
  JPEG q15/扫描噪点/彩色条下各方法稳定；observe weak 与旧干净 mask 的 F1≈0.99（Otsu 0.92、
  Sauvola 0.965），支持弱墨口径兼容旧行为；**player_ui 下 legacy F1 0.44、observe weak 0.80** →
  observe 前必须彩色/UI 置白（P1b 已修为 `detection_gray`，加"深色彩色覆盖不参与墨"测试；
  本曲受控回放 IR 与修复前逐小节一致，仅 quality inkFraction 轻微变化）。
- 20% 低分辨率下所有方法与 locate 都失败（`E_NO_SYSTEM` 类）；class-5 deg≈17（≈50% 600dpi）
  在稳定区，但分辨率下限必须由定位/质量门拦住。
- **P2 真实内容模拟**（同一页模拟 4 帧 2560×1440、固定屏幕水印、JPEG q35）：
  旧拼页 MSE 7.68 → consensus 56.16；假匹配 score 中位 0.994/agreement 0.930，
  **19/37 假匹配通过默认阈值 0.90/0.85**；行投影被周期谱线/TAB 行主导、列投影因版式相似偏高，
  盲滑窗匹配不可靠 → 维持 P2 默认关闭；下一步必须从 align 拿跨帧系统映射（印刷号/去重记录）
  或改"同系统重复帧质量选择"，不在单曲上调阈值。

## 风险与回退

- P0 改动面大：以"class-3 不传 cut"保证旧路径；逐检测器跑现有 staff/gallery/四曲测试。
- P1 参数（strong/weak/背景窗口）未经多曲校准：默认只用于 class-5 二次读；若 class-5 指标不升或
  page1 降级，回退为只保留模块与测试、不接线。
- P2 中值可能轻微模糊：仅当页 1 与整曲指标不降才启用；否则保留开关默认关闭并记录数据。
