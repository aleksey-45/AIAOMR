# 二级模块契约（module contracts）

> 状态：A12-3（2026-12-16；A12-1 建表、A12-2 输入契约、A12-3 清零 legacy 边）。上级架构唯一权威是
> [outline.md](outline.md)；计划见
> [20261214_architecture_algorithm_plan.md](../archive/plan/20261214_architecture_algorithm_plan.md) 附录 T。
> 本文只定边界、数据流与坐标/证据归属，不改算法/阈值/JSON；实现细节以各层 spec 为准。
> 强制检查：`tools/check_layers.py`（ctest health）；一律严格模式、无 legacy 放行（见 §4）。
> 2026-12-21：提取 `assemble` 层并完成 P0–P3（canonical 模型/拼装归 assemble，writers 缩为
> 格式写出层；模型校验与格式范围校验拆分；`clef`/导航/slur span 入模型），见
> [20261221_assemble_layer_extraction.md](../archive/plan/20261221_assemble_layer_extraction.md)。
> 2026-12-24：Guitar Pro 输出迁移为 GP7 `.gp`（`write_gp7`），并新增 MusicXML 4.0 并列输出
> （`write_musicxml`）；旧二进制 writer/API 已删除，见
> [20261224_guitarpro_gp7_migration.md](../archive/plan/20261224_guitarpro_gp7_migration.md)。

## 1. 总则

- **层与依赖（六层单向）**：`recognition → purify → skeleton → measure → assemble → writers`
  （`common` 为共享值类型/工具，`cli` 只编排）。`assemble` 拥有 canonical 乐谱模型
  （`ScoreDocument`/`LayoutResult`）与拼装，允许依赖 `common`/`skeleton`/`measure`，不得 include
  `writers`；`writers` 是目标格式写出器（Guitar Pro 7/8 `.gp` 与 MusicXML 4.0），只依赖 `common`/`assemble`，不再直接
  include `skeleton`/`measure`。`cli` 允许集合包含上述各层。
- **二级模块 = 有独立职责/状态/决策的子域**，按目录归属（`src/<layer>/<module>/`）；归属与名称见各表。
  新增目录 = 新增模块：先改本文件 + 检查器白名单，再写代码；不得用“临时 helper 目录”绕过。
- **只允许单向依赖**：模块间是 DAG；叶子不互相 include；下层不反向依赖上层。共享低层 helper 放
  `shared`/层内 internal，不靠互相 include 复用。数据流方向 ≠ include 方向：下游可只读消费上游的
  public 值对象，但不 include 上游内部头（见 §3.2）。
- **一个入口**：跨模块只走该模块声明的入口（表“入口”列）或层 public API；每层只有一个 public 头
  `include/aiaomr/<layer>/api.hpp`，public 头不得 include 内部头。模块内部 TU 不对外暴露。
- **数据契约优先**：传值类型 + 显式投影（如 `skeleton::MeasureInput`、`MeasureNeighbor`）；
  不引入虚拟接口、adapter、注册表、兼容 overload、旧 helper/旧 serializer。能删旧路径就删，不加中间层。
- **不得跨模块 include 内部实现头**：允许的 shared 头由白名单登记；生产者不得 include `audit`/
  `evidence` 的内部头（只读 sink，见 §3.5）。
- **坐标帧/单位/证据归属写进契约**：谁产生、属于哪一帧、谁换算、谁只读，见 §3.4/§3.5。
- **非职责显式**：不属于本模块的判断不在这里做；`audit`/`evidence` 只读（不重新判定、不改阈值、
  不改输出）；`Abstain`/`Error` 语义按 outline §1.9，不猜。
- **离线训练/研究（设计稿，未实现）**：研究与训练已迁至同级仓库 `AIAOMR-research`；本仓
  [training_spec.md](../spec/training_spec.md) 仅为迁移指针。运行时公共模型（≥2 层消费）放
  `common/glyph_match`、单层模型留该层；训练代码/清单/数据/产物在研究仓；权重嵌入源码、纯 C++ 运行时、
  无 Python/sklearn 运行依赖；任务范围（如印刷数字排除拍号、X 为正类）由研究仓任务 README 定义。
- **强制**：层间 include、measure 子模块 include 白名单、evidence/audit 只读方向由
  `tools/check_layers.py` 静态检查；A12 只对 measure 强制子模块白名单（试点），其它层先落契约。

## 2. 全层二级模块表

“可依赖”是允许的模块方向；除 measure 外的子模块方向目前是契约约束，尚未逐条接检查器（§4）。
“主要文件”只列代表文件，完整清单以目录为准。

### 2.1 common（值类型/工具/审阅渲染）

| 模块 | 职责 | 入口 | 输入 → 输出 | 可依赖 | 不负责 | 主要文件 |
|---|---|---|---|---|---|---|
| `values` | 公共值/IO：`Result/Error`、`Image/Rect/PointF/Warning`、JSON/TOML、sha256、`RowKind`、`DumpOptions` | `common/api.hpp`；`gray_pixels` | 值/文件 → 通用值、JSON、错误 | 无（标准库/三方） | 业务判定、层策略 | `include/aiaomr/common/api.hpp`；`src/common/{error,image,json,config,row_kind,sha256}.cpp` |
| `review` | 审核画布/图元/overlay/annotations 的唯一渲染与写出 | `common::write_review`（`ReviewDoc`、`ReviewWriteOptions{images,annotations,append_annotations}`） | `ReviewPage/ReviewItem` → PNG + annotations | values | 生成判定/数据、决定 stage/layout | `src/common/review/{canvas,items,overlay,tint}.cpp`、`review_annotations.cpp`、`review_draw.*` |
| `glyph_match` | 跨层共享的字形匹配内核与印刷数字单字识别器 | `common::glyph_match` 函数与 `GlyphClassifier`（`aiaomr/common/glyph_match/glyph_match.hpp`） | 单字像素/模板记录 → 分数/匹配分数向量 | common 值类型/glyph_template | 号链纠错、块上下文 X 门控、阈值标定 | `src/common/glyph_match/{binary_f1,soft_zncc,digit_normalize,digit_templates,digit_classifier,printed_digit_matcher}.cpp` |

### 2.2 recognition（图片类别/乐器/行结构）

| 模块 | 职责 | 入口 | 输入 → 输出 | 可依赖 | 不负责 | 主要文件 |
|---|---|---|---|---|---|---|
| `api` | 入口编排：class hint → cache → provider → parse → fallback；profile 校验/序列化 | `recognize`、`validate_profile`、`to_json/dump` | `Image` + `RecognizeOptions` → `ImageProfile` | classify、layout、evidence、config | 读谱/发音符、版面行切分（只给 rows 声明） | `src/recognition/{api,config}.cpp`、`recognize.hpp` |
| `classify` | VLM 客户端：prompt 渲染/存储、缩略图、请求、curl/stub transport、解析、缓存、provider 配置 | `request_classification*`、`load_stub_response` | 缩略图 + prompt → `ParsedResponse`；`ImageProfile` 缓存 | values、parse、transport | 版面/读谱判定、写产物 | `src/recognition/classify/**`（`client`、`request_builder`、`parse`、`cache`、`thumbnail`、`transport_*`、`prompt/*`） |
| `layout` | rows 序列校验（只提示、不自动去重）与保守回落 profile | `validate_rows`、`fallback_profile` | rows → warnings/错误；options → profile | api 类型 | 图像处理、TAB 弦数推断 | `src/recognition/layout/{rows,fallback}.{cpp,hpp}` |
| `evidence` | dump/serialize，只读 sink | `dump`、`to_json` | `ImageProfile` → JSON | values | 判定/改字段/缓存 | `src/recognition/evidence/{dump,serialize}.cpp` |
| `config` | TOML/JSON → `RecognizeOptions`，缺键/坏类型回退 | `load_options` | `Json` → `RecognizeOptions` | public 类型 | 调用 AI、判定 | `src/recognition/config.cpp` |

### 2.3 purify（净化/拼接/系统行）

| 模块 | 职责 | 入口 | 输入 → 输出 | 可依赖 | 不负责 | 主要文件 |
|---|---|---|---|---|---|---|
| `api/flows` | 入口编排；P/V/S 流程、系统条直供与 page_finalize（内容框/按需投影/mask/seams）；占用式批量与 P 流式（restack 虚拟页投影） | `purify`、`purify_owned`、`purify_append`、`purify_finish`、`compose_pages`、`to_json/dump/dump_window` | `Image(s)` + `ImageProfile` + `PurifyOptions` → `PurifiedSet{systems,pages metadata}` | normalize/crop/deskew/mask/stitch/system/video/evidence/config | 识谱/读符号、切小节、写 `.gp`/MusicXML | `src/purify/{api,p_flow,scroll_flow,video_flow,page_finalize}.cpp` |
| `normalize` | 方向/色彩统一/轻去噪 | `normalize_orientation`、`denoise`、color 内部入口 | `Image` → `Image` | values | 几何/系统/符号 | `src/purify/normalize/**` |
| `crop/deskew` | 内容框/滚动区；倾斜估计与转正；尺度归一 | `find_content_box`、`estimate_skew`、`rotate_to_level` | `Image` → `Rect`/角度/`Image` | values | 切小节、读谱 | `src/purify/crop/**`、`deskew/**` |
| `mask` | UI/滚动条掩码与 overlay 证据 | `mask_ui` 等 | `Image` → `Mask`/overlay | values、internal | 语义判定 | `src/purify/mask/**` |
| `stitch` | 帧序/去重/重叠/接缝/系统带拼接/切段 | `stitch_*`、`order_*`、`overlap` | 帧/页 → 系统条/虚拟页/mask/seams | internal、mask、system | 识谱；小节切分 | `src/purify/stitch/**`（`row/*`、`system/*`） |
| `system` | 乐谱行（系统）检测、按 rows 严格配对、ownership、直接系统条产出、restack 虚拟页投影 | `build_systems`、`recognize_page`、`apply_system_layout`、restack 投影 | 临时页/行声明 → `PurifiedSystem[]` + 虚拟页元数据 | detect/layout/apply/internal | 读符号、切小节 | `src/purify/system/**` |
| `video` | V/S 帧内清理、music ROI、帧准备、拼接规划 | video_flow 内部入口 | 帧 → 清理帧/ROI/规划 | mask、crop、deskew、stitch、normalize | 系统最终配对 | `src/purify/video/**` |
| `evidence` | dump/serialize，只读 sink；整批 dump 与逐窗 `dump_window`（页 PNG/stitch/annotations 追加） | `dump`、`dump_window`、`to_json` | `PurifiedSet`/窗口页 → JSON/PNG | values、mask、internal | 判定/改结果 | `src/purify/evidence/**` |
| `config` | TOML/JSON → `PurifyOptions` | `load_options` | `Json` → `PurifyOptions` | public 类型 | 调参策略/检测 | `src/purify/config.cpp` |

### 2.4 skeleton（全局信息/切小节/裁片）

| 模块 | 职责 | 入口 | 输入 → 输出 | 可依赖 | 不负责 | 主要文件 |
|---|---|---|---|---|---|---|
| `api` | 入口编排：系统窗口/页级归一化重建、系统计划、marks 映射、time 传播、header 安全裁切编排、目标/轨道解析（T15）、T14 row crop 消费、dump | `build_skeleton`、`SkeletonSession::append_window`、`dump` | `PurifiedSet.systems` + `SkeletonOptions` → `SkeletonResult` | split、meta、system、crop、projection、config | 读谱/判音符；整页行检测（purify 交付系统条）；页像素路径（T4 已删） | `src/skeleton/api/{build,page,system_plan,finalize,marks,header_cut,row_detect,ui_barline,json,measure_cell_rows,measure_cell_frame,targets}.cpp` |
| `projection` | A4 投影单源：`MeasureInput`/`MeasureNeighbor`、staff/TAB 页面 x/帧偏移 | `measure_crop_input`、`measure_neighbor`、`staff_frame_offset`、`staff_page_x`、`tab_page_frame`、`tab_page_x` | `MeasureCrop/MeasureRow` → 输入投影/几何 | api 类型 | 读图判定；页面 x 另算 | `src/skeleton/api/{measure_cell_frame,measure_cell_rows}.cpp` |
| `split` | measure box 切分与边界/尾格证据（不裁改内容） | `find_measure_boxes`（`internal/system_detect.hpp` 声明，`measure_split.cpp` 实现） | Gray + SystemCore → boxes | internal | 符号/时值判定 | `src/skeleton/measure_split.cpp` |
| `crop` | header 安全切线、框向墨/加线扩展、装饰裁除 | `safe_header_cut`、`expand_box_to_ink/ledger`、`clip_header` | Gray/box → 裁剪框 | internal | 读谱 | `src/skeleton/crop.cpp` |
| `meta` | 谱号/调号/拍号检测与传播、measure signature、meta 收口 | `detect_band_header`、`propagate_time_signatures`、measure signatures | 行带 + header → `ScoreMeta` 事件 | internal、system/common | 音符/符号 | `src/skeleton/meta/**` |
| `system` | 系统预处理；结构 marks（barline/repeat/ending/navigation）；printed 号链 | `detect_structure_marks`、printed chain/count | Gray + SystemCore → marks/printed | internal、system/common | 跨层/读谱 | `src/skeleton/system/**`（`marks/*`、`printed/*`） |
| `config` | TOML/JSON → `SkeletonOptions`（阈值默认/校验） | `load_options` | `Json` → `SkeletonOptions` | public 类型 | 检测逻辑 | `src/skeleton/config.cpp` |

- **共享 barline 证据（B2）**：`split` 与 `system` 的结构 marks 共用
  `src/skeleton/internal/barline_evidence.{hpp,cpp}` 的竖线扫描/细线过滤/聚簇/反复圆点连通域；
  split 的带选择/右缘补线/尾格与 marks 的边界归类各自保留。必须差异只以显式参数表达
  （`BarScanSpec` 的带/覆盖比较符/深墨比/列间隙/细线过滤、圆点窗口与 `RepeatDotRowFrame`
  行基准），不在任一消费者复制算法。该头属 internal，不跨层、不作为跨模块入口。

- **T13–T15 多行/目标增量**：`split` 的 `find_measure_boxes(..., shared_barlines)`
  消费 T14 共享小节线（`ensure_plan_boxes` 先按系统 header `max_header_right()` 丢弃
  header 区内伪线，Hello page-01 8 格）；多 staff 行 `MeasureRow` 图像来自 T14
  `RowCrop`（`fill_multi_row_crops`），目标/bass 选择、keys/piano 同轨 staff 0/1、
   硬错误码与警告见 `skeleton_spec.md` §2/§7.1。`src/skeleton/api/targets.cpp` 是
  `common::resolve_track_layout` 的唯一 skeleton 调用点。
- **T20/T21/T23 签名增量**：`meta` 增 `kBass/kTreble` 高谱号带（T20）、调号模板/♮/换调
  （T21，`key_match.cpp`）；`api/finalize.cpp::propagate_effective_meta`（T23）把逐行
  `clef/key` 从 header+变化字形传播为生效值并回填 `SystemRow/MeasureRow`，输出
  `meta.tracks=[{track,staves:[{staff,clef,key,clef_changes,key_changes}]}]`；
  `time_signatures` 仍 shared；旧全局 `meta.clef/key/changes` 仅输出兼容视图（Python
  评分只读 `meta.tracks`）。
  **T20 结构修复（T25 同期）**：高谱号带 soft-NCC 在 F 路径返回 bass 时仍复检并覆盖假
  bass（无新阈值/constexpr；Hello vocal/trumpet/alto/keys-top/piano-top=treble，
  trombone/keys-bottom/piano-bottom/bass=bass；guitar treble-8 仍 bass，已知 gap）。

### 2.5 measure（TAB / staff 符号 / 休止 / 审计）

见 §3 的详细表与白名单。

### 2.6 assemble（canonical 乐谱模型 / 拼装）

`assemble` 是终点前的模型层：canonical 乐谱模型 `ScoreDocument`/`LayoutResult` 与拼装归本层；
只消费 `skeleton`/`measure` 的 public 值类型，不 include `writers`。public 头
`include/aiaomr/assemble/api.hpp` 声明模型类型（`DurationValue`/`Note`/`Beat`/`SlurSpan`/`Measure`/
`ScoreHeader`/`WriterMetadata`/`LossyReason`/`MeasureAlignment`/`ScoreDocument`/`LayoutResult` 等；
`Measure` 含每小节 `clef`/`slurs`，`ScoreDocument` 含 `navigations`）与下表入口。

| 模块 | 职责 | 入口 | 输入 → 输出 | 可依赖 | 不负责 | 主要文件 |
|---|---|---|---|---|---|---|
| `layout` | canonical 模型与拼装（T18A/T18B：`ScoreDocument.tracks/target`、per-track/per-staff Staff/StaffMeasure、`assemble_layout` 接受 T17 `staff_rows` 生成非目标轨内容）、rhythm（时值/对齐/事件/tie/slur span 与端点音高判定，逐行）、staff_pitch（谱面音高→弦/品，`kBass/kTreble`）、ticks、`validate_score`（只做模型不变量校验，支持 selected tracks）；只消费值对象 | `assemble_layout`、`validate_score`（`include/aiaomr/assemble/api.hpp`） | `SkeletonResult` + `MeasureResult` + `StaffSymbols` + `WriterMetadata` + 可选 `StaffRowSymbols[]` → `LayoutResult`/`ScoreDocument`/`ScoreValidation` | common、skeleton/measure public 类型、assemble 自身 | 读页面图/像素、识别判定、格式编码、格式可表示范围校验（归 `writers/gp7`/`musicxml`） | `src/assemble/layout/*`（`assemble.cpp`、`rhythm*`、`staff_pitch.*`、`score_meta.*`、`ticks.hpp`、`tracks/{model,rows,validate}.cpp`） |
| `evidence` | 模型 JSON/alignment 导出，只读 sink：`to_json(ScoreDocument)`（含 `clef`/`navigations`/`slurs` additive 字段）、`from_json`、`dump`、`dump_alignment` | `to_json`、`from_json`、`dump`、`dump_alignment` | `ScoreDocument`/`LayoutResult` → JSON/文件 | 自身（只读 sink）；模型值类型 | 判定/改结果；不 include 生产者内部头 | `src/assemble/evidence/dump.cpp` |

- **校验/格式归属**：`assemble::validate_score`（`src/assemble/layout/tracks/validate.cpp`，返回
  `ScoreValidation{errors,warnings,lossy_reasons,incomplete_beats}`）**只做模型不变量/合法性**：
  measures 空/超过 10000、measure.index 连续、`source_index` 单调、`time_beats`/`time_beat_type`、
  `key_fifths` -7..7、beat/note 结构、时值枚举合法、tie 前驱链、同拍同弦唯一、`slide_pending`、slur span 范围、
  空小节/空拍/计数、时值合计（`duration_sum_mismatch`/`duration_gap`/`duration_overflow`）。
  **GP7 格式范围**由 `src/writers/gp7/gpif.cpp::validate_gp7_format` 检查：`tempo` 30..320；
  旧单轨头部的 `tuning` 长度=弦数/严格递增/MIDI 0..127、`fret_count` 0..36、`clef_transpose` ±24；
  canonical 轨的 `program` 0..127（缺省需有 GM program）。投影层对每 bar 最多 4 声部
  （`beat.voice` 0..3）、TAB 轨缺 `tab`/`tab.string` 越界/实音越界、非 TAB 轨缺 `written_pitch`/
  实音越界、`key` 越界返回 `E_WRITE`。`write_gp7` 先跑 `validate_score` 的模型 errors（含轨
  `string_count`/`tuning` 一致性、`fret_count >= 0`、`key.fifths` -7..7、TAB 位置/实音范围等），
  再追加 GP7 格式 errors（模型错误在前、格式错误在后）。GP7 不设旧二进制的 7 轨上限/虚拟弦网格
  等限制（canonical/assemble 对目标 TAB 轨的 4..7 弦约束仍在）。
- **模型新增（P3；T18A/T20 扩展）**：`ScoreDocument.tracks[]`（`Track{header,staves[],measures[]}`，
  canonical `schema_version=2`；旧 v1 单轨 from_json 迁移 target-only）；`Measure.clef`
  （`skeleton::Clef` `bass`/`treble`/`unknown`；多轨下 per-staff，见 T23）；
  `Measure.slurs`（`SlurSpan{from_beat,to_beat}` 为本小节 `beats` 闭区间下标，`kind` 为
  `kSlur`/`kHammerOn`/`kPullOff`；端点发声音高后高=hammer-on、后低=pull-off，相等/未知=generic
  slur）；`ScoreDocument.navigations`（`skeleton::NavigationMark`，沿用显示格 index 语义）。
  `Note.slur` bool 已删除；JSON 为 `measure.slurs: [{from_beat,to_beat,kind:"slur"|"hammerOn"|
  "pullOff"}]`、`measure.clef: "bass"|"unknown"`、`navigations: [{measure,kind}]`（`kind` =
  `segno`/`coda`/`fine`/`dc`/`ds`/`to_coda`）、`system_break_after: [显示小节号]`（升序，
  表示在该小节之后换行，不含末 system；空数组=无显式断行）。旧 JSON 的 `note.slur` 被忽略；缺新键按
  unknown/空/缺省读回。
- **dump/JSON**：模型 JSON/alignment 导出在 `src/assemble/evidence/dump.cpp`（只读 sink）；
  `--dump` 产物路径仍为 `writers/score_doc.json`、`writers/alignment.json`；`layer:"writers"`
  暂不改。
- **导航 lossy**：`assemble` 保留 `navigations`，不再产出 `navigation_dropped`；GP7 写层不写导航，
  由 `write_gp7` 追加等价 warning + `navigation_dropped` lossy（排在 `validate_score`
  lossy 之前、`write_score` 的装配 lossy 之后），strict 以“文件有损”拒绝；MusicXML 写出导航。
- **仍延后（未做）**：tuplet/连音、弱起/pickup、速度变化、bend/harmonic/vibrato/palm mute/slap/
  pop/accent/staccato/let ring 等技巧记号、歌词/和弦符号/力度/指法/排版/回放、多声部。

### 2.7 writers（GP7 + MusicXML）

`writers` 只做目标格式写出（Guitar Pro 7/8 `.gp` 与 MusicXML 4.0）：不负责拼装/对齐/时值推导/
模型不变量校验，负责格式可表示范围校验与编码；public 头
`include/aiaomr/writers/api.hpp` 保留 `WriteOptions`（`strict`、`tracks` 轨选择）、`WriteResult`
（`output_path`/`bytes`/`measures`/`tracks`/`incomplete_beats`/`warnings`/`lossy`/`lossy_reasons`）、
`ScoreWriteResult`、`write_gp7`、`write_musicxml` 与两个 `write_score` 重载
（`write_score(skeleton,...,staff_symbols,staff_rows)` 可由 CLI 传 T17 行；`write_score` 只产 `.gp`），
并 `#include "aiaomr/assemble/api.hpp"`（模型类型来自 assemble）。

| 模块 | 职责 | 入口 | 输入 → 输出 | 可依赖 | 不负责 | 主要文件 |
|---|---|---|---|---|---|---|
| `api` | 写出入口：`write_score` 调 `assemble::assemble_layout` 后走 `write_gp7`，合并装配/写层 lossy+warnings 与 strict；写出类型 `WriteOptions`/`WriteResult`/`ScoreWriteResult` | `write_score`（两个重载） | `SkeletonResult` + `MeasureResult` + `WriterMetadata`（或 `LayoutResult`）→ `.gp`/`WriteResult` | common、assemble、writers 自身 | 装配/对齐/节奏推导、模型不变量校验、读页面图、识别判定、写层外文件 | `src/writers/api.cpp`、`src/writers/track_select.*` |
| `gp7` | Guitar Pro 7/8 `.gp` 写出：`write.cpp` 校验/投影/strict/原子落盘；`gpif.cpp` 把 `ScoreDocument` 投影为 GPIF 值对象（TAB 轨 String/Fret、非 TAB pitched-only、Note 级 tie、Beat 级 Legato slur 链、多轨/双谱表/4 声部、共享 MasterBar Key、逐 staff clef、tempo；key 冲突/未知与 ghost/slide/dead/barline/repeat/navigation 记 lossy）；`gpif_xml.cpp` 生成 GPIF XML 与 `Content/PartConfiguration`；`zip.cpp` 纯 C++ ZIP store + CRC32。不判定 | `write_gp7`；内部 `project_gp7`/`validate_gp7_format`/`build_gpif`/`build_zip` | `ScoreDocument` + `WriteOptions.tracks` → `.gp` 文件/字节 | assemble 值类型、writers 自身 | 装配/对齐/模型不变量校验、读像素 | `src/writers/gp7/{write,gpif,gpif_xml,zip}.*` |
| `musicxml` | MusicXML 4.0 score-partwise 并列主输出：单/双谱表、多 voice backup/forward、tie/slur、逐 staff 调号/拍号/谱号、repeat/ending/barline、navigations、tempo direction、transpose、ghost/dead notehead 与 slide（未配对滑音记 `slide_unmatched` lossy）；缺 `written_pitch`/`kEmpty`/非法 slur 等 fail loud 或记 lossy + strict | `write_musicxml` | `ScoreDocument` + `WriteOptions.tracks` → `.musicxml` 文件/`WriteResult` | assemble 值类型、writers 自身 | 装配/对齐/模型不变量校验、读像素 | `src/writers/musicxml.cpp` |

- 旧的 `score_doc`（装配）与 `dump`（模型 JSON/alignment）已迁至 `src/assemble/layout/` 与
  `src/assemble/evidence/dump.cpp`；writers 不再直接 include `skeleton`/`measure`（经
  `aiaomr/assemble/api.hpp` 传递）；`aiaomr_writers` 不再直接 PUBLIC 链接 skeleton/measure。
- 校验归属：模型不变量在 `assemble::validate_score`；GP7 格式范围在
  `writers/gp7/gpif.cpp::validate_gp7_format`；`write_gp7` 的 errors 顺序为模型在前、格式在后。
- 语义投影：`SlideKind` 为语义枚举（非旧位值）；`DurationValue` 1..64 为乐理量；`Measure.slurs`
  的 kind 全部写 Beat 级 Legato 链（不写 Hopo*；端点 voice 不同/非法/重叠合并 lossy）；
  `ghost`/`slide`/`dead`/`barline`/`repeat`/`navigation` 由写层记 lossy；`Measure.clef` 按
  per-staff 写 `G2/F4`（未知仅 warning）；写谱 key 跨轨冲突记 `key_conflict`（不 `E_WRITE`）。
  格式细节见 [docs/spec/gp7_format_notes.md](../spec/gp7_format_notes.md)。

### 2.8 cli（编排 / 审阅发布）

| 模块 | 职责 | 入口 | 输入 → 输出 | 可依赖 | 不负责 | 主要文件 |
|---|---|---|---|---|---|---|
| `core` | 参数/配置合并、事件信封、IO、路径安全、计时 | `RunOptions`、事件/路径/IO 工具（`core/*`） | argv/TOML → options/events | common | 业务判定、读像素、编码 | `src/cli/core/**` |
| `pipeline` | `run`/`write` 编排：投影输入 → 调六层 public API → dump/review → 汇总事件；页窗口流水线（P/auto→P 流式、restack 在 `purify_finish` 后按窗、V/S/auto→V/S 批量后按窗、`--until purify` purify-only）；T11/`--rows` RowPlan 覆盖/`--write-tracks` 解析、T19B 写轨选择映射/`staff_rows` 读取与透传；measure_cells/staff_stage 只投影与映射 | `run_command`、`write_command`、`resolve_write_tracks`、`build_measure_cells` 等 | options + 输入 → 产物/事件/退出码 | core、各层 public API、review | 识别/判定/阈值/编码、以 `MeasureCrop` 做业务 | `src/cli/pipeline/**` |
| `review` | 审核图/annotations 的批量组装、V 行重排（整批与增量 `RowRelayoutReviewWriter`）与索引（渲染交 common::write_review） | `review_page*`、`RowRelayoutReviewWriter`、`review_items`、`review_index` | 值对象 + skeleton 坐标 helper → `ReviewDoc`/PNG | core、common、各层 public 值 | 独立重判/另算页面 x（用 skeleton 单源） | `src/cli/review/**` |
| `main` | 子命令入口（run/write/--version） | `main` | argv → exit code | core、pipeline | 业务 | `src/cli/main.cpp` |

**系统窗口流水线（2026-12-28 T3/T4，P/V/S/auto 全类）**：`--until purify|skeleton|staff|measure|write`
统一走 `WindowPipeline`，skeleton→measure 以 `PurifiedSet.systems` 的连续切片为窗口；CLI
`--window-systems N`（默认 8、合法 1–16）按**整页系统组原子收窗**（窗口可超过 N 条，不拆页）。
purify 每页临时检测/ownership 后直接产系统条，默认不保留页图；review/dump 通过
`purify::compose_pages` 从系统条按需投影整页（零系统页用 `keep_page_images` 的 page fallback）。
`--until purify` 仍按页流式审核；`--until recognition` 不保留解码页图、不净化。V/S 帧拼接与
restack 的虚拟页分组仍批量；页窗口大小 `window_pages` 只保留 API 批入口语义。

**时间性能 / 线程预算（2026-12-27 round 3）**：进程级并行预算统一由 `AIAOMR_THREADS` 控制
（默认 `min(hw, 8)`；评估 CLI `jobs>1` 时设 `AIAOMR_THREADS`：**jobs=4 取 3**，其它 jobs 仍 `8//jobs`；
**外层并行区内**（measure cell/pair、review/dump 输出并行）OpenCV 内部池临时收 1，join 后恢复；串行
decode/purify/skeleton/cross-measure tail 仍按预算并行）：
measure 单元格/相邻对与 staff 相邻对
并行（调用线程参与取任务）、review 输出页并行（`common::write_review` render+encode、`dump_crops`
裁片 PNG 并行）、以及 **OpenCV 内部线程池**（`common/image.cpp` 首次 decode/encode 时设置：显式
`AIAOMR_THREADS=n` 时 n≤1→1、否则 `min(hw, 8, 2n)`；默认 `min(hw, 8)`，避免 OpenCV 按硬件线程建池
在 jobs>1 时放大 CPU 而无 wall 收益）。`dump_layer_both` 对 layer JSON 只序列化一次再逐字节复制到
review/json；annotations 发布走 canonical 文本 splice 快路径（非 canonical/坏 JSON 回退旧解析合并）。
输出字节、事件字段/顺序与失败语义不变；22:16–22:50 干净窗口复测（T=3 72.63 s/712.78 s CPU vs base 125.16 s/
1300.26 s）与 `jobs=4` 线程默认决策见 `docs/archive/reports/20261227_perf_time_round3.md` §3.7；round 4 的
phase-aware 并行区/串行段预算（CPU −12.6~−17.4%、wall 中性）见 `docs/reports/20261228_perf_time_round4.md` §3。

## 3. measure 详细契约（A12 试点）

### 3.1 模块与入口

| 模块 | 路径（`src/measure/`） | 职责 | 入口 | 输入 → 输出 | 可依赖（白名单） | 不负责 | 主要文件 |
|---|---|---|---|---|---|---|---|
| `api`（api/readers） | `api/` | 唯一层入口与编排：单格 readers、整曲 cells（多小节休止/无 TAB/audit 调度/失败占位/相邻对）、TAB 列与证据装配、T16 逐行目标读取/StaffRowSymbols、T17 read_measure_rows、汇总/JSON | `read_measure`、`read_staff_symbols`、`read_staff_rows`、`read_rests`、`audit_measure`、`read_measure_cells`、`read_staff_cells`、`read_measure_rows`、`summarize`、`cell_failures_json`、`to_json(MeasureData/MeasureResult/StaffRowSymbols)` | `MeasureInput` + `MeasureContext`/options（+ `MeasureCellInput`/`StaffSymbols`）→ `MeasureData`/`MeasureResult`/`StaffReadResult`/`StaffRowsReadResult` 等 | 全部模块 | 不做检测判定（委托）；不读 `page/system/printed/header_clipped/tab_box`；不判时值/不拼 ScoreDocument | `api/{read_measure,cells,row_cells,tab_columns,tab_slide_binding,crop_input,json,summary,parallel_cells}.cpp`、`api/internal.hpp` |
| `config` | `config.cpp` | TOML/JSON → 读取/休止参数；缺键/坏类型回退默认 | `load_options`、`load_rest_options` | `Json` → `ReadOptions`/`RestOptions` | config（仅 public 类型） | 算法/阈值调参、检测 | `config.cpp` |
| `shared` | `internal.hpp`、`internal/`、`staff/{staff_common,staff_grid,wzncc}.*`；映射 TU：`staff/rest/rest_template_match.cpp`、`staff/marks/dot_scan.cpp` | 层内低层共享：裁片选图、TAB 线位校验、warning JSON、灰度/二值/谱线 mask、NoteGrid、加权 ZNCC、模板匹配内核、附点候选、rest 字形/名称、evidence 语义表与行帧 | `detail::{staff_input,tab_input,row_input,check_line_geometry,warning_json}`、`detail::templ::*`（含 `ShapeGate`/`passes`/`scan_line`）、`detail::staff::*`（含 `DotCandidate`）、`detail::wzncc::*`、`detail::rest::{kind_name,rest_prototypes,eighth_rest_glyph}` | 图/线位/几何/deg/模板 → 图、标量、校验/匹配结果 | shared | 业务判据；不产出 evidence/decision | `internal.hpp`、`internal/{image,evidence_semantics,row_frame,rest_kind,rest_glyph,template_match,dot_scan}.*`、`staff/{staff_common,staff_grid,wzncc}.*`、`staff/rest/rest_template_match.cpp`（shared 1px 形状内核）、`staff/marks/dot_scan.cpp`（选图实现暂在 `api/crop_input.cpp`） |
| `tab` | `tab/`（`digits/`） | TAB 数字块扫描、字形分类（0-9/括号/闷音）、弦号/品位、滑音斜线、TAB 线位/弦距几何 | `scan_tab_digits`、`detect_tab_slides`、`check_line_geometry` | TAB 读取图 + `tab_lines` + deg + options → `TabScan`/`TabBlock`/`TabSlide`/`LineGeometry` | tab、shared | 列分组/证据/Abstain（api 装）；不判时值/对齐 | `tab/**`（`tab_digits*`、`tab_slides*`、`geometry.cpp`、`digits/*`；单字分类器在 `common/glyph_match`） |
| `staff.head` | `staff/head/` | BLSME 符头：3 个 proposal 单模板初筛（`kProposalSolidNccMin=.53`/`kProposalHalfNccMin=.50`/`kProposalWholeNccMin=.35`）+ 6 原型复核（每类 2 个取 max NCC），资产 `kHeadClassFrames` 提供几何帧并与匹配图分离；`solid_enough` 拒绝空/低墨椭圆；候选复核/去重与具名检查评估；不落最终接受 | `find_template_noteheads`、`head_templates` | staff 墨图/二值/线位/deg/options → `RawNoteHead[]`（含 `traces`） | staff.head、shared | 最终接受/placement（symbols）、符干/梁/尾、休止 | `staff/head/{scan,candidate,decision,hollow,verify,head_templates}.*`、`head_prototype_data.inc`（compact 生成原型 + `kHeadClassFrames`） |
| `staff.rest` | `staff/rest/`、`staff/rest_internal.hpp` | 休止候选/结构签名、BLSME 模板流程（四/八/十六/三十二分：每类 1 proposal 初筛 + 同类 2–3 原型复核；长休止 quarter/eighth 共享 verify `.85/.775/.873`（task-39 重标定，无 eighth 专属）；16/32 short verify coverage `.90`、precision `.66`、score `.80`；匹配内核在 shared）、合并全/二/多小节条/附点；产出 `RestData`（含 evidence/warnings/trace/abstain） | `read_rests`（实现于 `rests.cpp`）、`match_rest_templates`、`merge_template_rests` | `MeasureInput` + `MeasureData` + `RestOptions` + `StaffSymbols*` + deg → `RestData` | staff.rest、shared | 符头/符干/梁/尾/临时记号本体；不改 TAB 结论 | `staff/rest/**`（`rests`、`rest_candidates`、`rest_template`/`rest_template_data.inc`、`rest_config`、`rest_dots`；共享评分内核 `rest_template_match.cpp` 归 shared；无 hook 派生） |
| `staff.beam` | `staff/beam/` | 从 stem 自由端检测横梁、分层/成对/跨 stem 合并；回写 `stem.beam_layers`、产出 `BeamMark` | `detect_beams` | 二值/`ink_float` + 线位 + stems + options → beams（+ stem 派生字段） | staff.beam、shared | 符干/符尾/符头；不判时值 | `staff/beam/{scan,band,pair,adaptive,beam_geometry}.*` |
| `staff.marks` | `staff/marks/` | 小节内临时记号（模板+关联）、附点关联、tie/slur 弧、staff 侧滑音斜线；产出标记与对应 evidence | `find_accidental_glyphs`/`associate_accidentals`、`detect_dots`（候选/实现在 shared `dot_scan`）、`detect_connectors`、`detect_staff_slides` | 二值/墨图 + 线位 + deg + options（+ heads/stems/beams/flags）→ `Accidental`/`DotMark`/`ConnectorMark`/`StaffSlide`/`Evidence` | staff.marks、shared | 符头/符干/梁/尾本体；休止；不判时值 | `staff/marks/{accidental_*,connector_scan,slide_scan,slide_lines,slide_fusion,mark_ink,geometry}.*`、`accidental_templates.*`（`dot_scan` 归 shared） |
| `staff.symbols` | `staff/symbols/`、`staff/cross_measure.cpp` | staff 编排：预处理 ink、逐行 head→stems→beams→flags→marks、关联/去重/精修，产出 `StaffSymbols`（evidence/warnings/traces/timings/counts）；T16 目标行只读 `row.target`（多行不合并）；`read_staff_rows` 逐 kept staff 行独立返回 row-local `StaffRowSymbols`（不合并）；跨小节 connector 按 (track,staff) 逐行补齐；T17 复用逐行入口读 symbols/rests | `read_staff_symbols`、`read_staff_rows`、`complete_cross_measure_connectors` | `MeasureInput` + `StaffSymbolOptions` + `MeasureNeighbor[]` → `StaffSymbols`/`StaffRowSymbols[]` | staff.symbols、staff.head、staff.rest、staff.beam、staff.marks、shared | 休止/审计/写文件；不读 TAB；不重判 head 候选（接受证据归属见 §3.5）；不做 track 级 Beat/时值 | `staff/symbols/**`、`staff/cross_measure.cpp` |
| `audit` | `audit/` | 残差墨迹审计：按帧把最终输出与 accepted evidence 映射为 mask，统计覆盖率/warnings；**只读** | `audit_measure` | `MeasureInput` + `MeasureData` + `RestData` + `StaffSymbols` + `AuditOptions` → `CoverageAudit` | audit、shared | 不重新检测/判定、不改阈值、不改输出；不把 rejected/diagnostic evidence 当已解释墨迹 | `audit/{audit,audit_mask*,audit_metrics,audit_frame}.*`（语义表/行帧在 shared `internal/evidence_semantics.hpp`、`internal/row_frame.hpp`） |
| `evidence` | `evidence/` | 只读导出/序列化：measure.json/staff.json/rests.json/audit.json、decision trace、annotations；不改结果 | `dump`、`dump_staff`、`dump_rests`、`dump_audits`、`to_json*` | 最终值对象 → JSON/文件 | evidence、audit、shared | 不判定/不重算/不补字段兼容壳；不 include 生产者内部头 | `evidence/{dump,staff_dump,rest_dump,audit_dump,trace_json}.*` |

### 3.2 目标依赖

```text
数据流（目标）：
  tab ─────────────────────────────► api（列/证据装配；Abstain）
  staff.head ─┐
  staff.rest ─┼─► staff.symbols（merge）──► StaffSymbols ─┐
  staff.beam ─┤                                              ├─► audit ──► evidence
  staff.marks ┘     api ─► MeasureData / RestData ──────────┘   （只读值对象；不 include 生产者内部头）

include 白名单（check_layers 强制；DAG）：
  api → 任意模块；config → config；
  tab / staff.head / staff.rest / staff.beam / staff.marks → 自己 + shared；
  staff.symbols → 自己 + staff.head/rest/beam/marks + shared；
  audit → 自己 + shared；evidence → 自己 + audit + shared；
  shared → shared。
```

- 叶子（`tab`、`staff.head/rest/beam/marks`）**不互相 include**；需要共用的模板/附点/语义 helper 抽到
  `shared`（或由 `symbols` 显式传参），不互相 include 内部头。
- `audit`/`evidence` 只消费 public 值对象与 `shared` 底层；`audit` 不 include `symbols` 内部头；
  `evidence` 可 include `audit` 的只读 helper，不反向。
- `api` 是入口编排，允许 include 全部模块（含 audit/evidence 的导出实现）；其它模块不得 include
  `api/internal.hpp`（`staff_input` 等低层 helper 在 `shared` 的 `internal.hpp` 声明）。

### 3.3 输入契约

- 单格 reader 统一收 `const skeleton::MeasureInput&`（A4 显式投影，不含 page/system/printed/
  header_clipped/tab_box）：`read_measure`、`read_staff_symbols`、`read_rests`、`audit_measure`；
  另带 `MeasureContext`/`ReadOptions`/`RestOptions`/`StaffSymbolOptions`/`AuditOptions` 与已产出的
  `MeasureData`/`StaffSymbols`。
- 阶段入口 `read_measure_cells(meta, window, inputs, options, staff_symbols)`、
  `read_staff_cells(meta, window, inputs, options)`、`read_measure_rows(meta, window, ...)`：
  `meta` 提供整曲目标轨/弦数等；`window` = 窗口 `MeasureCrop`（几何/数据）+
  `MeasureCropImages`（仅本窗口像素，与 measures 同下标；`rows` 与 `rows[]` 同下标）。
  measure 只按 `tools/check_layers.py` 白名单读 `MeasureCrop`/`MeasureRow` 几何字段（不读
  `page/system/printed/tab_box`，不读整页图）；像素只从窗口 `MeasureCropImages` 取，经
  `skeleton::measure_crop_input(crop, images)` 投影成 `MeasureInput` 一次；相邻对几何只经
  `skeleton::measure_neighbor`；`MeasureCellInput` 只承载阶段调度/透传（`time_*`、
  `multi_rest_count`）。窗口按页边界切：跨小节 tie/slur 只在同页同 system 的相邻对补检。
- CLI 只负责 `MeasureCellInput` 投影、窗口切片、失败映射与汇总事件，不把整 `MeasureCrop`
  交给单格 reader，不做多小节休止/无 TAB/audit 调度。
- measure 不读 `MeasureCrop.page/system/printed/header_clipped/tab_box`，不读整页图；页面 x 只用
  skeleton 单源 helper（§3.4）。单格 reader/helper 仍只收 `MeasureInput`/`MeasureNeighbor`。

### 3.4 坐标帧与单位

| 帧 | 原点 | 谁产生/持有 | 谁消费与换算 |
|---|---|---|---|
| page | 净化后整页 `image` 左上角 | skeleton：`MeasureCrop.box`（= 窗口 `MeasureCropImages.image` 左上角的页面坐标）、`MeasureRow.box`；`tab_box` 仅 review | assemble/review 用 `crop.box.x/y + 局部坐标`；**measure 不读页面坐标** |
| crop.image | 窗口 `MeasureCropImages.image` 左上角 | skeleton 裁片；measure 的 rests、多行合并后的 staff 符号、audit mask/metrics 都在此帧 | page = `crop.box + local`；audit 把各子帧偏移一次性换到本帧；review 只加 `crop.box`，不再加 `staff_local_box` |
| row | 行裁片（窗口 `MeasureCropImages.rows[i]` → `MeasureInput.row_images[i]`，缺图按 `row.local_box` 从 `crop.image` 现裁）左上角 | skeleton：`rows[].lines` 相对行图；`row.local_box` 相对 `crop.image` | 逐行读取器；多行合并按 `row.local_box.x/y` 平移回 crop.image；`keep=false` 不依赖行图 |
| staff_local | 窗口 `MeasureCropImages.staff_image` 或 `staff_local_box` 裁片（缺则 `image`）左上角 | 单 staff 行符号（`StaffSymbols`）在此帧 | `skeleton::staff_frame_offset/staff_page_x` 重建页面 x；多行（>1 可读 staff 行）合并后已回 crop.image（offset=0）；`shift_symbols_to_crop` 只用于 rests 对齐，不外泄 |
| TAB | 窗口 `MeasureCropImages.tab_image` 或 `tab_local_box` 裁片（缺则 `image`）左上角 | TAB evidence `box`、TAB 读取图；`TabColumn.x_ratio` 以该读取图宽归一（0..1） | `skeleton::tab_page_frame/tab_page_x` 重建页面 x（assemble/review）；**measure 不用页面宽/页高** |

- 单位：框/坐标 px；staff 几何阈值 `deg` = 五线谱相邻线间距 px；TAB 几何阈值 `tab_spacing`
  （= 相邻 TAB 弦线中位间距 px，`tab_spacing` 仅 `tab`/`shared` 计算）；角度 degree；`x_ratio` 0..1；
  tick/时值只在 assemble。新增阈值必须注明单位并进 options/默认值。

### 3.5 证据/决策归属与只读约束

| 模块 | 产出/决策 | evidence / decision 归属 |
|---|---|---|
| `tab` | 数字/滑音观测与原因码 | 只产观察（`TabBlock`/`TabSlide`）；由 `api`（`read_measure`/`tab_columns`）转成 public `Evidence`（`tab_digit/tab_tie/tab_mute/tab_slide` + 原因码）与 `TabColumn`；不写 `DecisionTrace` |
| `staff.head` | 符头候选 + 候选级具名检查评估 | 候选与 `head.check.*`（solid/hollow/whole）`DecisionTrace` 在此产生（`accepted` 由 symbols 回填）；最终接受/拒绝与 `head.placement.offstaff_tolerance` 由 `staff.symbols` 落定：accepted `notehead_score`（仅 extended 候选）与 rejected（`notehead_top_edge_fragment` 等）写进 `StaffSymbols.evidence` |
| `staff.rest` | 休止候选/结构签名/BLSME 模板匹配/合并 | 自己产出最终 `RestData` 的 `rests`/`evidence`（多为 rejected/diagnostic，如 `rest_near_note`、`rest_shape_unknown`、`rest_content_box_missing`）/`rest.*` `DecisionTrace`/`Abstain`；仅 `rest.check.tab_unavailable` 只观测（B1 2026-12-22 删除 `rest.template.extra_hook_gate`，16/32 改由 BLSME 整字形模板复核） |
| `staff.beam` / `staff.marks` | 梁/尾/临时记号/附点/连音弧/滑音斜线观测 | 由 `staff.symbols` 合并进 `StaffSymbols`（列表 + 必要 evidence/warnings）；无 `DecisionTrace` |
| `staff.symbols` | 合并/接受/去重/精修/多行合并/跨小节补检 | `StaffSymbols` 的唯一最终产出者（含 evidence、warnings、trace、timings/counts）；下游不得改 |
| `audit` | 只读审计 | 只产出 `CoverageAudit`（metrics + audit warnings）；只把 **accepted** evidence 当已解释墨迹；不改输入、不改阈值/判定、不补检测 |
| `evidence` | 只读序列化 | 只读最终值对象写 JSON/annotations/traces；不改值、不补兼容字段 |

### 3.6 非职责（measure 全层/各模块）

- **TAB 读取不产 Beat/时值/小节自洽**：`read_measure` 只输出 `TabColumn`/`TabNote`（弦号/品位/
  tied/mute/slide）与 `Evidence`；`MeasureData.time_*` 只是 skeleton 拍号透传。时值/Beat/
  TAB↔staff 对齐由 assemble 的 `assemble_layout` 从 `StaffSymbols`/`RestData` 推导；休止读取和
  TAB 读取是两路独立结果（`RestData` 单独产出，只在 `read_rests` 内消费 TAB 做 `tab_clear`）。
- 不判时值/Beat/小节自洽、不做 TAB↔staff 对齐、不展开多小节休止、不写 `ScoreDocument`/`.gp`（assemble/writers）。
- 不读整页图、不重算页面/系统/小节布局、不切小节、不读 header/printed；这些归 skeleton。
- 不在检测中改阈值/加样本特判；阈值只来自 options/默认值（config 只读参数，不决定判定）。
- 不补音/不猜：判不准走 `Abstain{reason}`/原因码 evidence/`Warning`；`Error` 只表示失败。
- 不调用 AI/网络、不写 `out/`；只有 `evidence` 写层 dump。

### 3.7 A12 迁移结果与清零验收

- **A12-2 迁移结果（以合入代码为准）**：四个单格 reader 仍只收 `MeasureInput`；
  `read_measure_cells`/`read_staff_cells`/`read_measure_rows` 收 `ScoreMeta` + 窗口
  `MeasureCropWindow`，在层内投影 `MeasureInput`/`MeasureNeighbor`；CLI 只切片/映射；跨小节
  相邻对只走 `MeasureNeighbor`。页窗口流式化（2026-12-27）后阶段入口按白名单读窗口
  `MeasureCrop` 几何字段；像素一律来自窗口 `MeasureCropImages`（整曲 `SkeletonResult` 不含像素）。
- **旧路径清零验收（已达成）**：`measure_crop_input`/`measure_neighbor` 只在 `api/cells.cpp`
  （投影入口）；四个 reader 与 staff helper 全收 `MeasureInput`，无 `const MeasureCrop&` 旧
  reader/adapter；页面 x 无重复重建
  （统一 `skeleton::staff_page_x/tab_page_x`）；`MeasureCellInput` 若被 `MeasureInput` 取代则删
  （当前仍承载 `time_*`/`multi_rest_count`，保留到对应字段单源）。
  `staff_input/tab_input/row_input` 声明已在 `shared` 的 `internal.hpp`，实现暂留
  `api/crop_input.cpp`（纯选图；后续移 `shared`，当前不是 include 违规）。
- **A12-3 legacy 清零（已达成，0 条 legacy 边）**：9 条旧边去向：
  1. `evidence/rest_dump.cpp → staff/rest_internal.hpp`：`kind_name` 移到 shared
     `internal/rest_kind.hpp`；`kind_index` 删除（`rests.cpp` 直接用 `RestKind` 枚举序，`kUnknown` 已先拦）。
  2. `marks/accidental_scan.cpp → rest/rest_template.hpp`：`RestGlyphTemplate`/`rest_prototypes`/
     `eighth_rest_glyph` 声明移到 shared `internal/rest_glyph.hpp`（BLSME 定义/数据仍在 staff.rest；
     `eighth_rest_glyph` 返回 eighth proposal）。
  3. `marks/accidental_scan.cpp → rest/rest_template_match.hpp`（2 条 include）：模板匹配内核移到
     shared `internal/template_match.hpp`，命名空间 `detail::templ`；实现 `staff/rest/rest_template_match.cpp`
     保留原路径并按 shared 映射（C4 registry 行引用锁定）。
  4. `rest/rest_dots.cpp → marks/dot_scan.hpp`：`DotCandidate`/`collect_dot_candidates`/`detect_dots`
     声明移到 shared `internal/dot_scan.hpp`；实现 `staff/marks/dot_scan.cpp` 保留原路径并按 shared 映射。
  5. `rests.cpp`/`heads.cpp → audit/evidence_semantics.hpp`：语义表移到 shared
     `internal/evidence_semantics.hpp`。
  6. `rests.cpp`/`merge.cpp`/`staff_symbols.cpp → audit/row_frame.hpp`：行帧 helper 移到 shared
     `internal/row_frame.hpp`。
  迁移后 audit 是纯只读 sink、evidence 不 include 生产者内部头；`--strict-submodules` 与默认模式均 exit 0。
- **共享核心路径映射**：`rest_template_match.cpp`、`dot_scan.cpp` 与 `rest_template_data.inc` 不搬目录，
  以稳定 C4 calibration registry 的 constexpr/源码行引用；两者由 `MEASURE_SHARED_SOURCES` 显式归属
  shared（不按目录名猜）。`head_prototype_data.inc` 是 staff.head 的生成资产（同目录 include，不归
  shared）；这两个 `.inc` 均不参与 C4 constexpr/px 阈值扫描（生成资产/几何 frame，不是阈值）。
  新增共享 helper 一律放 `internal/`，不再加映射例外。

## 4. 检查器规则与严格模式

`tools/check_layers.py`（只读；ctest health `health_layers`）在 A7 层间 include/行数/预算/布局之外新增：

1. **measure 子模块 include 白名单**（§3.1/§3.2）：把 `src/measure/**` 每个内部 include 解析到源/目标
   模块（`MEASURE_SUBMODULE_ALLOWED`）；白名单外失败；源/目标落在未登记目录也失败（fail-closed）。
   共享核心实现 TU 由 `MEASURE_SHARED_SOURCES` 映射 shared；无 legacy allowlist、无豁免放行。
2. **evidence/audit 只读方向（全层）**：`src/<layer>/evidence/` 与 `src/measure/audit/` 是只读 sink；
   允许入边 = 自身 + 同层 `api/`/`api.cpp` 入口（measure 的 `audit` 另允许 `evidence/`）；
   其它同层模块 include 即失败。覆盖 recognition/purify/measure/assemble 的 evidence（assemble 的
   模型 JSON/alignment 导出在 `src/assemble/evidence/dump.cpp`）；skeleton/writers 无独立 evidence
   目录，暂不纳入。
3. **单一严格模式**：默认与 `--strict-submodules`（兼容保留的 no-op 旗标）行为一致——任一越界/只读
   违规 exit 1，`ctest health`/`health_layers` 用默认模式。`MEASURE_SUBMODULE_LEGACY_ALLOWLIST`、
   legacy/stale 放行分支已删除；**不得重新引入绕过**。当前树 measure 内部 include 边 **149 条**，
   全部符合白名单；9 条旧边的迁移记录见 §3.7 与计划附录 T。
4. **TODO（A12 后续）**：其它层子模块 include DAG 尚未接检查器（先按本表契约评审）；CLI `review`
   的页面 x 单源/重判只靠契约与测试；入口函数级（而非 include 级）约束不在静态检查内。
