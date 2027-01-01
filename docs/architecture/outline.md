# AIAOMR 重构纲要（outline）

> 状态：Draft v0.2（2026-11-12）。详细审计、方案对比与风险见 [survey/survey.md](../archive/survey/survey.md) 与 [survey/](../archive/survey/README.md)；
> 冲突时以本文为准。目标：贝斯谱和其他有音高乐谱图片（**不含打击乐/鼓谱**）→ Guitar Pro 7/8（`.gp`）与 MusicXML 4.0，先做六层流水线（`recognition → purify → skeleton
> → measure → assemble → writers`），GUI 后置。

## 0. 摘要

图片经 **recognition** 判类型/版面，**purify** 按类净化，**skeleton** 读全局信息并切成干净小节图，
**measure** 机械读 TAB 与 staff 符号，**assemble** 拼装 canonical 乐谱模型（`ScoreDocument`/
`LayoutResult`），**writers** 用纯 C++ writer 写出 Guitar Pro 7/8 `.gp`（并可并列写 MusicXML 4.0）。

设计原则：

- **层间只暴露 API**：每层一个目录、一个 public 头；内部实现不跨层。
- **机械优先**：能确定读的不用 AI；AI 只做识别与（预留的）审核，失败可回落。
- **弃权显式**：判不准给 `Abstain{reason}`，不补音、不猜时值（assemble 拼装层缺证据时按默认
  时值/音高兜底并逐条标 lossy，见 §1.5b，不静默）。

本期以 TAB 读谱为主；五线谱符号由 staff 子阶段接入（已接：休止/符头/符干/横梁/符尾/附点/临时记号；
时值由这些 staff 符号推导，音高优先 TAB、TAB 缺列时由 staff 谱面音高换算），简谱暂不做。
AI 审核流程保留但不启用。
验收：`assessment/` 有 truth 的曲子跑通、每层可单测并导图、`.gp` 可打开。
不做：GUI、音频扒谱、纯五线谱、多乐器/多轨、GPU、实时处理、通用 OMR。

## 1. 项目结构

### 1.1 结构概述

```
recognition ─► purify ─► skeleton ─► measure ─► assemble ─► writers
```

- 每层一个目录，只暴露 public API；内部头文件不跨层。
- 层间只传值类型，无全局状态、无隐式共享文件；`cli/` 只编排，不含业务判断。
- `assemble` 在 measure 与 writers 之间：拥有 canonical 乐谱模型（`ScoreDocument`/`LayoutResult`）
  与拼装，允许读 `common`/`skeleton`/`measure` 的 public 值类型，不得 include `writers`。
- `writers` 是终点，只做目标格式写出（Guitar Pro 7/8 `.gp` 与 MusicXML 4.0），允许依赖 `common`/`assemble`，不再直接
  include `skeleton`/`measure`（不反向依赖）。
- 每层可单独替换/测试；测试替身通过同一 API 注入。
- 子目录 = 子域：同族至少 3 个文件且需要独立内部头/测试缝才建目录；父目录直接平铺的源文件
  不超过 15 个。`tools/check_layers.py` 强制平铺数、单文件空壳目录与跨层 include。
- 各层二级模块契约（职责/入口/依赖方向/坐标帧/证据归属/非职责）见
  [module_contracts.md](module_contracts.md)；measure 试点由 `tools/check_layers.py` 强制。

```
aiaomr/
├─ include/aiaomr/
│  ├─ common/  recognition/  purify/
│  └─ skeleton/  measure/  assemble/  writers/
├─ src/
│  ├─ recognition/{classify,layout,prompts,evidence}/
│  ├─ purify/{normalize,crop,deskew,mask,stitch,system,video,evidence,internal}/
│  ├─ skeleton/{api,system,meta,internal}/  # system 下再分 lines/marks/printed
│  ├─ measure/{api,staff,tab,audit,evidence,internal}/  # staff=beam/head/marks/rest/symbols
│  ├─ assemble/{layout,evidence}/           # layout=canonical 模型与拼装；evidence=只读 JSON/alignment 导出
│  ├─ writers/                              # GP7 (.gp) + MusicXML writer：api.cpp + gp7/ + musicxml.cpp + track_select.*
│  ├─ <layer>/tests/{unit,api,fixtures}/   # 每层旁边；diagnostics 等 opt-in 用例不进默认 ctest
│  └─ cli/{core,pipeline,review}/           # 参数/事件/IO、流水线编排、审核图渲染
├─ python/aiaomr_assess/                    # 评分/测试工具；truth 用纯 Python GP7 reader；alphaTab 1.9.0 仅 dev oracle
│  └─ {cli,core,truth,staff,measure,skeleton,report,harness}/
├─ assessment/{P,V,_template}/              # 测试语料；P|V/<instrument>/<unit>/；S 暂无评估单元
├─ tests/support/                           # 跨层测试头；integration/golden 测试按需新建
├─ assets/glyphs/                           # 冻结的 TAB 字形 SVG provenance（运行链不读）
├─ schemas/  docs/  configs/
└─ CMakeLists.txt
```

`common/` 提供跨层共享的纯工具：`common::gray_pixels`（全链路唯一灰度口径：RGB 亮度 Y；净化后各层共用）、
JSON/数值工具与 16×24 字形模板记录/解码（`common::GlyphTemplate`）；印刷数字 0-9 **模板数据**统一由
`src/common/glyph_match/digit_templates.cpp` 持有并以函数暴露 `common::GlyphTemplate` 记录，不进公共头。
各层不得再保存自己的灰度循环或模板副本。

- **模型训练/研究（设计稿，未实现）**：研究与训练已迁至同级仓库 `AIAOMR-research`；本仓
  [training_spec.md](../spec/training_spec.md) 仅为迁移指针。运行时公共模型（≥2 层消费）放
  `common/glyph_match`、单层模型留该层；训练代码/清单/数据/产物在研究仓；权重嵌入源码，产品运行链
  纯 C++、无 Python/sklearn 运行依赖；任务范围（如印刷数字排除拍号、X 为正类）由研究仓任务 README 定义。

### 1.2 图像识别层（recognition）

用 AI（VLM）判断图片类别、乐器、版面行结构，**不读音符**。

- 输入：原始图片；输出 `ImageProfile{class, instrument, strings, rows[], confidence}`。
- `class` 对应 P/V/S；`rows` 是**单个小节的垂直结构**（如 `staff`、`tab`、`number` 三类，自上而下）。TAB 的弦数是 tab 行内部属性。
- 低置信/未知返回 `Unknown`，由 CLI 要求 `--class`，不静默猜；AI 失败默认 `P` + warning。
- 调用按图片 sha256 + prompt/参数版本缓存，键含 `suffix.md` 内容 hash；Unknown/失败不缓存、临时
  文件原子改名。CLI 默认 `--provider deepseek`（无 key 回落 `P` + warning）；离线用
  `--provider stub --stub-path <file|dir>`（或 config `[recognition] stub_path`，相对 cwd）本地回放，
  测试不出网。非法 provider / stub 路径缺失为参数错误（退出码 3），`--class` 不跳过该校验
  （P0-12）。
- 内部模块：`classify/`（类别/乐器）与 `layout/`（行序列与顺序），两者共享同一次 VLM 结果。

### 1.3 输入净化层（purify）

按 class 选择流程；**模块按功能划分，不按 class 划分**。系统行/行带/deg/行结构归 purify（D1，
契约见 [purify_system_contract_spec.md](../spec/purify_system_contract_spec.md)），skeleton 只消费。

| class | 输入 | 主要步骤 | 输出 |
|---|---|---|---|
| P | 纯净图片 | 方向/EXIF、轻去噪、裁剪、系统行 | `systems[]`（系统条）+ 虚拟页元数据 |
| V | 视频截图/长图 | UI 遮罩、帧对齐、去重、拼接、系统行（可选重排） | `systems[]`（系统条）+ 虚拟页元数据 |
| S | 滚动条截图/长图 | 滚动区域检测、重叠对齐、拼接、系统行 | `systems[]`（系统条）+ 虚拟页元数据 |

- 其他 class 暂不定义。
- 共用模块：`normalize/`、`crop/`、`deskew/`、`mask/`、`stitch/`、`system/`、`evidence/`。
- 输出 `PurifiedSet{systems[], pages[], report}`；`systems[]` 是识别主交付（`PurifiedSystem`：系统图/掩码/page_rect/虚拟页几何 + `ScoreSystem` 的 band/core/deg/rows），`pages[]` 保留虚拟页元数据；缺省不保留页图，`compose_pages` 按需重建展示页。
  `detect_systems` 默认开启（`PurifyOptions` 与 CLI 默认 `true`）；`--detect-systems` 仅为兼容
  no-op，不提供 `--no-detect-systems`；`--restack` 只做系统条/虚拟页投影（不再拼整页/重排后再 Otsu）；
  `page_max_side_px` 仅用于 stitch/restack 虚拟页分组预算，不再缩放/切识别页。
- P/V/S 类画像（P 关去噪/去斜门默认 2°/预算 8192；V 默认系统带拼接+清 UI+允许缝隙/预算 5120；
  S 预算 5120）归 purify 的 `resolve_for_class()`；优先级：显式用户配置/CLI flag > 类画像 > 默认。
  CLI 只传 class 与显式 flag；`--stitch-domain` 可选（未传取 config），`--stitch-gaps` 已删除。
- 不读音符/TAB 数字、不做 measure 语义；行识别失败只记 warning，不阻断净化。
- 净化失败保留原图继续，并在 `report.warnings` 记录；不阻断。

### 1.4 骨架层（skeleton）

- 读重要信息：谱号、调号、拍号；不重要信息：BPM、作者、和弦标记。
- 预先处理小节重复记号、换拍号等，**不把原始结构暴露给下一层**。
- 系统行（band/core/deg/rows）由 purify 以 `PurifiedSet.systems` 系统条交付，skeleton **只消费**
  系统条，不读取 page 像素、不做整页行检测/系统配对；同页完整系统条在 skeleton 内重建临时页级
  灰度以保持页级 flatten/cut 口径（不保留 RGB 页面），在系统内定位印刷小节号、切分小节、切 header；
  CLI 以 `--window-systems` 按整页系统组原子分窗消费（页窗口流式化不再作用于 skeleton）。
- 只向下交付**裁切后的小节图**；全局信息与结构留在 `ScoreMeta`，最终交给输出层。
- 小节垂直结构按 `rows`（staff/tab/number，自上而下）记录：有效 `RowPlan`（recognition；
  `--rows` 覆盖）声明每行 kind/instrument/track/`~`/`*`；purify 按 per-system pattern
  定位/分组/绑定（歧义报错），`layout_rows` 仅保留 legacy 单 pattern 一致性提示（冲突记
  `layout_conflict`，以 purify 为准）。多 staff 行每行单独成裁片，TAB 的弦数属于 tab 行
  内部属性。T14 起 multi-staff 系统产出 per-row 清理裁剪图（`RowCrop`）与内部共享小节线
  （`shared_barlines`，header 区伪线由 skeleton 按 `max_header_right` 过滤）；T15 逐行解析
  track/staff/instrument/transpose/target 并用 `common::resolve_track_layout` 分组（keys/piano
  同轨 staff 0/1；目标 bass 每系统恰一；TAB 复用目标 track/staff；legacy 1 staff+TAB 兼容）；
  多 staff 不合并独立轨，目标/轨道冲突按稳定错误码硬失败（见 `skeleton_spec.md` §2/§7.1）。
  T20 起谱号支持 `kBass/kTreble/kUnknown`（逐行高谱号带检测；目标仍须 bass）；T20 结构
  修复后高谱号带 soft-NCC 在 F 路径返回 bass 时仍复检并覆盖假 bass（Hello vocal/trumpet/
  alto_sax/keys-top/piano-top=treble；guitar treble-8 仍 bass，已知 gap；见 T25 报告）。
- 失败语义：purify 缺 systems 的页记 `skeleton_systems_missing` warning 并跳过（不回退整页行检测）；
  单系统失败记 warning 并跳过；所有页都没有可用系统才报错（`E_SKELETON_FAILED`，Error 拼入根因 warning）。

### 1.5 小节层（measure）

- 本期以 TAB 读谱为主；五线谱符号由 staff 子阶段读（休止/符头/符干/横梁/符尾/连线/临时记号/附点），
  assemble 用这些符号推导真实时值、对齐 TAB 列；音高优先来自 TAB，TAB 缺列时用 staff 谱面音高
  （谱号+调号+临时记号）换算弦/品；简谱暂不做。全部机械读谱；AI 审核默认关闭
  （当前 measure 读取路径不调用 AI/网络）。
- **TAB 读取只输出机械读数，不输出时值/Beat/小节自洽**：数字块扫描 → 字形分类 → 弦号/品位 →
  滑音斜线 → 按 x 分列 → 证据。`MeasureData.time_*` 只是 skeleton 拍号透传；时值、Beat、拍号
  自洽、TAB↔staff 对齐全部由 assemble 拼装层完成。TAB 判不准给 `Abstain{reason}`/原因码，不补音、不猜。
- 输入契约（A12-2）：四个 reader 只收 `skeleton::MeasureInput`；阶段入口
  `read_measure_cells`/`read_staff_cells` 在层内投影 `MeasureInput`/`MeasureNeighbor`；不读整页图
  或页面/全局结构。
- 输出：TAB 为 `TabColumn`/`TabNote`（弦号/品位/tied/mute/slide_in/slide_out）+ `Evidence`；
  staff 为 `StaffSymbols`（符头/符干/横梁/符尾/连线/滑音/临时记号/附点）；休止为 `RestData`。
  `MeasureData.columns` 为空表示本格没有 TAB 数字，不是 abstain。
- 多行小节按 `rows` 逐行读（T16/T17）：T16 目标链只读 `row.target` 的目标 staff 行
  （`StaffSymbols`，不合并），逐 kept staff 行另产 `StaffRowSymbols`（`StaffReadResult.rows`，
  非目标行失败隔离进 `row_failures`）；T17 `read_measure_rows` 对全部 kept staff 行独立读
  symbols+rests（`StaffRowsReadResult`，不读 TAB、不合并），供 assemble 非目标轨内容；
  休止由 `read_rests` 在 TAB 之后单独读（需 TAB 结果做 `tab_clear`、需 `StaffSymbols`
  否决与符头/符干重叠的候选）；TAB 行读数字。多 staff 行图在 T14/T15 后为清理后的
  `MeasureRow.image`（`keep_crop_sub_images=false` 也填），`staff_frame_offset` 为目标行
  `local_box` 原点。
  没有 TAB 行（`meta.string_count <= 0`）时 `columns=[]` + `tab_row_missing` warning，不是
  abstain；多小节休止格跳过 TAB/staff/rests 读取。audit 只读，仅在 dump/review 路径执行。
- 关键行为（P0 已落地）：0/1 条 TAB 线 → Error `missing_tab_lines`；TAB 线数与 meta 弦数不一致 →
  `Abstain{tab_strings_mismatch}`；整格不可扫 → `Abstain` + warning；单候选判不准只进 evidence
  reason；audit 只把 accepted evidence 当已解释墨迹，并统一换算到 `crop.image` 帧一次。

### 1.5b 拼装层（assemble）

- `assemble` 是终点前的模型层：拥有 canonical 多轨 `ScoreDocument`（`tracks[]`/`target`，
  v2 schema；T18A）与 `LayoutResult`，把
  measure 的 TAB/staff 读数拼装成乐谱语义（时值/Beat/对齐/音高/谱号/导航/连音/结构）；只消费
  `ScoreMeta`/`MeasureResult`/`StaffSymbols`/metadata 等 public 值，**不读页面图**，不 include `writers`。
  public 头是 `include/aiaomr/assemble/api.hpp`，源码在 `src/assemble/layout/`（拼装/校验；
  `tracks/{model,rows,validate}.cpp`）与
  `src/assemble/evidence/dump.cpp`（只读 JSON/alignment 导出）。
- 拼装：`assemble_layout` 填全局信息/多小节展开/每小节谱号/拍号/调号/反复/结尾、保留导航记号
  （`ScoreDocument.navigations`，沿用显示格 index 语义），并从 staff 符号推导 **真实时值**、按 x
  对齐 TAB 列、产出语义 slur span（`Measure.slurs`：`from_beat`/`to_beat` 为本小节 `beats` 闭区间
  下标，`kind` = `kSlur`/`kHammerOn`/`kPullOff`；端点发声音高后高=hammer-on、后低=pull-off，
  相等/未知=generic slur）：
  - 时值/休止来自 staff：符头填充（全/二分）、符干 + 梁层/符尾钩（八/十六/三十二分）、
    附点（符头/休止）、tie 延续、`RestData` 休止；多小节休止展开为整小节休止。
    时值读不出（实心无符干/双附点）时按四分音符兜底并记 `duration_defaulted`。
  - 音高优先 TAB（`TabColumn/TabNote`，滑音/闷音/tie 映射进模型）；TAB 没有该列时用
    staff 符头音高（谱号+调号+临时记号 → MIDI）按调弦换算弦/品，写警告不计 lossy。
    TAB 列与 staff 节奏事件做**保序、一对一**匹配（单调 DP），容差 0.75·deg；
    没有符头时值的孤儿列按默认四分音符补写并记 `column_no_head`，不再整列丢弃。
  - 对齐策略（唯一允许的补写）：符头没有数字是合法情况，写 `kEmpty` 占位（text "?"）；
    数字没有符头时按拍号网格补 1 拍（`beat_filled_for_orphan_column`）；补不进去（无拍号/
    与已有 beat 冲突/落在休止上）则丢弃并记 lossy。除此之外禁止任何时值猜测（不做比例缩放、
    不做非网格外推、不拿剩余 tick 反推）。`--dump` 输出 `writers/alignment.json`（逐列归属与丢弃原因）。
  - 不猜：符头时值读不出（如实心符头无符干）、双附点等直接不产 beat；合计缺口/超出分别记
    `duration_gap`/`duration_overflow`（保留 `duration_sum_mismatch` 聚合），由 `--strict` 拒绝。
- 每小节谱号：`Measure.clef`（`skeleton::Clef`：`bass`/`treble`/`unknown`；T20 起 treble）
  从 `ScoreMeta.clef`/`clef_changes` 按显示格传播（多小节展开的物理小节同源）；T23 后
  per-staff 有效 clef/key 由 per-row 证据传播；GP7 写层按 per-staff `clef` 逐 bar 写
  `G2`/`F4`（`kUnknown` 按 `clef_transpose` 缺省并记 warning），调号在 `MasterBar` 跨轨
  共享（冲突/未知记 `key_conflict`/`key_unknown` lossy；见 [gp7_format_notes.md](../spec/gp7_format_notes.md) §3）。
- 模型校验：`validate_score`（`src/assemble/layout/tracks/validate.cpp`）只消费 `ScoreDocument`，返回
  `ScoreValidation{errors,warnings,lossy_reasons,incomplete_beats}`，**只做模型不变量/合法性**：
  measures 空/超过 10000、measure.index 连续、`source_index` 单调、`time_beats`/`time_beat_type`、
  `key_fifths` -7..7、beat/note 结构、时值枚举合法、tie 前驱链、同拍同弦唯一、`slide_pending`、slur span 范围、
  空小节/空拍/计数、时值合计（`duration_sum_mismatch`/`duration_gap`/`duration_overflow`）。
  模型校验另查轨的 `string_count`/`tuning` 一致性、`fret_count >= 0`、`key_fifths` -7..7、
  TAB `tab.string`/`fret` 范围与实音 0..127、每轨至少 1 个 staff。GP7 格式校验
  （`writers/gp7/gpif.cpp::validate_gp7_format`）追加：`tempo` 30..320；旧单轨头部 `tuning`
  长度=弦数/严格递增/MIDI 0..127、`fret_count` 0..36、`clef_transpose` ±24；canonical 轨
  `program` 0..127（缺省需有 GM program）。投影层另对每 bar 最多 4 声部（`beat.voice` 0..3）、
  TAB 轨缺 `tab`/`tab.string` 越界/实音越界、非 TAB 轨缺 `written_pitch`/实音越界、`key` 越界
  返回 `E_WRITE`。不再有 7 轨上限、虚拟 6 弦网格等旧二进制限制（目标 TAB 轨 4..7 弦约束在
  assemble）。判不准的 beat 用 `kEmpty` 占位（空 beat + text 标记），不补音/补休止，计入
  `incomplete_beats`。
- tie 状态机（P0-2）：tie 只能接**紧邻前一拍**同弦同品且非 dead 的音；休止/空拍清链，跨小节允许；
  和弦按音逐条判定；不满足时降普通音并记 `tie_dropped`，非法 tie 由 `validate_score` 报错
  （`write_gp7` 据此 `E_WRITE`）。
- 模型 JSON/alignment 导出（只读 sink）：`to_json(ScoreDocument)`/`from_json`/`dump`/`dump_alignment`
  在 `src/assemble/evidence/dump.cpp`；`--dump` 仍写 `writers/score_doc.json`、
  `writers/alignment.json`（路径/文件名不变）。T18A 起 canonical JSON `schema_version=2`
  （`tracks[]`/`target`/per-staff 模型；旧 v1 单轨 from_json 迁移 target-only）：
  `measure.clef`（`bass`/`treble`/`unknown`；T20 起 treble）、`measure.slurs`（`[{from_beat,to_beat,kind:"slur"|"hammerOn"|
  "pullOff"}]`）、`navigations`（`[{measure,kind}]`，`kind` =
  `segno`/`coda`/`fine`/`dc`/`ds`/`to_coda`）、`system_break_after`（显示小节号升序，
  末 system 不写）；`Note.slur` bool 已删除。旧 JSON 的 `note.slur` 被
  忽略、缺新键按 unknown/空/缺省读回；`layer:"writers"` 暂不改。
- 导航 lossy 归 writer：`assemble` 保留导航、不再产 `navigation_dropped`；GP7 写层不写导航，
  在 `write_gp7` 产出等价 warning + `navigation_dropped` lossy（排在 validation lossy 前；
  `write_score` 再把装配 lossy 放在最前），strict 以“文件有损”拒绝；MusicXML 写出导航。
- 仍延后（未做）：tuplet/连音、弱起/pickup、速度变化、bend/harmonic/vibrato/palm mute/slap/pop/
  accent/staccato/let ring 等技巧记号、歌词/和弦符号/力度/指法/排版/回放、多声部。

### 1.6 输出层（writers，GP7 + MusicXML）

- Guitar Pro 输出写 `.gp`（Guitar Pro 7/8 容器：ZIP store + `Content/score.gpif` GPIF XML），
  用 **纯 C++ writer**（`src/writers/gp7/`：`write.cpp` / `gpif.cpp` / `gpif_xml.cpp` / `zip.cpp`），
  运行时无 Python 依赖；格式细节见 [gp7_format_notes.md](../spec/gp7_format_notes.md)。
- `writers` 只保留 GP7 writer 与 MusicXML writer（`src/writers/api.cpp`、`src/writers/gp7/`、
  `src/writers/musicxml.cpp`、`src/writers/track_select.*`）：不再负责拼装，也不直接
  include `skeleton`/`measure`；只依赖 `assemble`（+ common）。public 头
  `include/aiaomr/writers/api.hpp` 保留 `WriteOptions`/`WriteResult`/`ScoreWriteResult`、
  `write_gp7`、`write_musicxml` 与两个 `write_score` 重载（`write_score` 只产 `.gp`）；
  模型类型与 `assemble_layout`/`validate_score`/`to_json`/`dump*` 在 `aiaomr/assemble/api.hpp`。
- 轨道/谱表/声部：canonical 多轨（`WriteOptions.tracks` 选择：空=target-only；显式列表按
  TrackId 顺序、API 层去重保序（CLI 解析拒绝重复 id）；未知 id → `E_WRITE`；`all` 由 CLI 展开）；每轨 1..N 个 staff（双谱表 =
  同一 Track 两个 Staff；`PartConfiguration` 对非 TAB 轨隐藏 TAB）；每 bar 每 staff 最多 4 声部
  （`beat.voice` 0..3，超出 `E_WRITE`）。
- 音高/位置：TAB 轨（`string_count > 0`）Note 写 `String=tab.string-1`/`Fret`（`Tuning` 低→高）；
  非 TAB 轨写 pitched-only（`ConcertPitch`/`TransposedPitch`/`Octave`/`Tone`/`Midi`，实测
  MIDI 0..127，不受固定弦域限制）；移调写 `Track/Transpose`，实音 = 写谱 + 移调；
  非 TAB 轨缺调弦只写默认 `Tuning` 占位并记 warning。真实 GP7/8 文件未观察到 pitched-only，
  Guitar Pro 本体未测（未验证风险）。
- tie：canonical `NoteKind::kTie` 为延续音；投影为 Note 级 `<Tie origin/destination>` 链
  （同 track/staff/voice 紧邻前一拍同音高；休止/空拍清链，跨小节允许；中间音两者皆 true）；
  找不到前音记 `tie_unmatched` lossy。
- slur：Beat 级 `<Legato origin/destination>` 链（起点 T/F、中间 T/T、终点 F/T）；按端点 voice
  过滤区间内拍（中间夹其他 voice 的拍跳过）；所有 `SlurKind` 写 Legato、不写 `Hopo*`；端点
  voice 不同/区间内部重叠合并分别记 `slur_unrepresented`/`slur_overlap_merged` lossy；非法
  slur 范围由 `validate_score` 以 `E_WRITE` 拒绝，不进入投影（共享端点的相邻链是正常连续链）。
- 结构：每小节 `MasterBar.Key`（跨轨共享：取第一个已知 key，冲突记 `key_conflict`、缺失记
  `key_unknown` lossy；`fifths` -7..7）、`Time`、`Bars`（staff-major）；每 bar `Clef`（G2/F4）；
  `MasterTrack` tempo automation（`tempo` 30..320）；`beat.text` → `FreeText`；`kEmpty` 无音符
  + `FreeText` 标记，计入 `incomplete_beats`。
- 当前写层 lossy 清单（逐条 warning + `LossyReason{code,message}`，不静默）：`navigation_dropped`、
  `barline_unrepresented`、`repeat_unrepresented`（含 ending）、`ghost_unrepresented`、
  `slide_unrepresented`、`dead_note_unrepresented`、`tie_unmatched`、`key_unknown`/`key_conflict`、
  `slur_unrepresented`/`slur_overlap_merged`，以及 `validate_score` 的
  `empty_measure`/`incomplete_beat`/`duration_*`/`tie_dropped` 等；未知谱号、非 TAB 调弦占位仅
  warning。`WriteOptions.strict` 时任何 lossy 都在落盘前 `E_WRITE` 拒绝。
- 写出前校验与编码：`write_gp7` 先调 `assemble::validate_score`（模型不变量，selected tracks
  时按选择），再追加 `validate_gp7_format` 的格式 errors（模型错误在前、格式错误在后）；
  有 error 即 `E_WRITE`、不落盘。随后投影 → 聚合 lossy → strict → 生成 GPIF/ZIP →
  写 `<out>.gp.tmp` 再原子改名。
- 保真契约：`assemble_layout` 的 `lossy_reasons`、写层的 `navigation_dropped`/投影 lossy 与
  `validate_score` 检出项统一进 `WriteResult.lossy`/`lossy_reasons`（顺序：装配 → 写层
  `navigation_dropped` → 投影 lossy → `validate_score` lossy）；`write.done` 与
  `run.finished` 的 `lossy_reasons` 同为 `[{code,message}]` 数组（空数组也输出），且
  `run.finished(until=write)` 与 `write.done` 由同一写出摘要构造（`event_schema_spec.md` §4）；
  `--strict` 时有损即非 0 退出。
  T19B 起 `--write-tracks target|all|<ids>` 在 CLI 写阶段映射到 `WriteOptions.tracks`
  （target=默认路径；all=文档全部轨；ids 显式列表，未知 id `E_WRITE`）；非 target 选择时
  CLI 读 `read_measure_rows` 传入 `assemble_layout` 的非目标轨内容；默认 target 不读 T17 行。
  当前已知 strict 阻断项：缺拍号（V 视频 header 检测缺口）、TAB 数字无符头且无法按拍号补拍、
  时值读不出/合计不符、反复次数不可读（`repeat_count_defaulted`）、tie 无法接紧邻前拍同音
  （`tie_dropped`）、GP7 写不出的导航/反复/小节线/ghost/slide/dead、写谱 key 冲突。
- 入口边界（A5/T19B）：`write_score(skeleton, measures, metadata, out, options, staff_symbols={},
  staff_rows={})` 是产品唯一入口（`ScoreWriteResult{layout, write}`，`layout` 供 `--dump`）：
  先调 `assemble_layout`，再合并装配/写层 warnings 与 lossy（装配在前；写层 `navigation_dropped`
  → 投影 lossy → `validate_score` lossy），`lossy` 由合并后的列表重算，strict 时任一侧有损都在
  落盘前 `E_WRITE`。已有 `LayoutResult` 的调用方用 `write_score(layout, out, options)` 复用同一
  合并/strict 逻辑。`write_gp7(ScoreDocument, out, options)` 只校验/编码已装配文档（模型不变量 +
  GP7 格式校验；可写出 lossy 含 `navigation_dropped` 与 `validate_score` 的 `empty_measure` 等，
  不感知装配 lossy），供 `write` 子命令与 writer 测试使用。`write_musicxml` 是并列的
  MusicXML 4.0 写出（双谱表、repeat/ending/barline/navigation、tempo、逐 staff key/clef；
  缺 `written_pitch`/`kEmpty`/非法 slur 等 fail loud 或记 lossy，`strict` 同语义）。
- 产品写路径：`run --until write` = `assemble_layout` → `write_gp7`，写出 `<out>/<song>.gp`；
  `--musicxml` 时同次另写 `<out>/<song>.musicxml`（`--write-tracks` 对两种格式同语义）；
  `write` 子命令仍是 ScoreDocument JSON 的开发/测试旁路（产物 `.gp`）。全局信息由 CLI 显式
  提供：`--title/--artist/--tabber/--tempo/--tuning/--fret-count/--clef-transpose`（缺项按
  默认值并记 warning）。
- 产品链不依赖 Python/Node；alphaTab 1.9.0（`tools/assessment/gp7_oracle/`）与 MuseScore 4.7.8
  只作测试/评估的离线 oracle。写出先写 `<out>.gp.tmp` 再原子改名；
  失败返回 `E_WRITE`。

### 1.7 测试案例与人工审核

```
assessment/{P,V,S}/<instrument>/<song_ascii>/
  images/          # 输入
  truth/<song>.gp  # 真值（GP7/8；或 truth/<song>.json）
  expected/        # 中间图/JSON 期望（可选）
  manifest.json    # class、乐器、来源、许可、显示名
```

- `<instrument> ∈ {bass,piano,guitar,clarinet}`，与 `manifest.instrument` 一致；class 同理与第一层一致。
  当前 P：`bass` 19 + `piano/parade` + `guitar/plan_b`；V：`bass` 6（本地）；S 暂无。
- 路径与目录名**只用 ASCII**；曲名放 `manifest.json` 的显示名字段。
- 每首曲子独立目录（unit id 全局唯一）；有 truth 的才纳入准确率门。
- 测试分层：单测、API 契约、中间结果 golden、assessment 端到端。
- **每层都要能导出中间图像**：recognition 版面框、purify 前后对照/拼页、
  skeleton 谱行与小节裁片（含拼接后整行/小节）、measure 检测框与读数。
  统一 `--dump [DIR]` 写 `DIR/<layer>/`，供人工审核与图像 golden。

### 1.8 层间数据与状态

- 中间产物一律 JSON + 图像文件；文件名稳定、可排序、带 `schema_version`。
- 不传指针/句柄；每层只读输入、返回新值对象；缓存按 `输入 sha256 + 层版本 + 参数版本` 命名，损坏当 miss。
- 同一输入重复运行，稳定字段必须一致（时间/耗时/路径除外）。

### 1.9 错误与弃权

- 所有 API 返回 `Result<T>`；错误分 `InputError`、`ProcessingError`、`ToolError`。
- `Abstain` 只表示“判不准”，不表示失败；上层保留原因，不得改写成休止/空值。
- 日志走 stderr；stdout 只给 CLI 结果或 `--json` 事件流，方便后续 GUI。

## 2. 拟定 API

统一返回 `Result<T>`（`T` 或 `Error`），错误不抛异常；每层只暴露一个 public 头。

```cpp
enum class InputClass { P, V, S, Unknown };
struct ImageProfile { InputClass cls; Instrument inst; int strings; std::vector<RowKind> rows; double confidence; };
struct SkeletonResult { ScoreMeta meta; std::vector<MeasureCrop> measures; };
struct MeasureData { int index; int time_beats{0}; int time_beat_type{0};
                     std::vector<TabColumn> columns; std::vector<Evidence> evidence;
                     std::optional<Abstain> abstain; std::vector<Warning> warnings; };
                     // TAB 事实，不含 Beat/时值；Beat 由 assemble 的 assemble_layout 从 staff 符号推导

// assemble（include/aiaomr/assemble/api.hpp）：canonical 乐谱模型与拼装
struct ScoreDocument { ScoreHeader header; std::vector<Measure> measures;
                       std::vector<skeleton::NavigationMark> navigations; };
                                   // Measure=展开后的物理小节（Beat 列表 + clef + slurs），assemble 拼装阶段产出；
                                   // navigations 沿用显示格 index 语义（P3 additive，JSON schema 仍 1）
struct ScoreValidation { std::vector<std::string> errors; std::vector<std::string> warnings;
                         std::vector<LossyReason> lossy_reasons; int incomplete_beats{0}; };

ImageProfile recognize(const Image&, const RecognizeOptions&);
PurifiedSet purify(const Image&, const ImageProfile&, const PurifyOptions&);
Result<void> purify_append(PurifiedSet&, const Image&, const ImageProfile&, const PurifyOptions&);
                                  // 流式（仅 P）：逐页累加；CLI 边解码边净化，随即释放原图
SkeletonResult build_skeleton(const PurifiedSet&, const SkeletonOptions&);
Result<MeasureData> read_measure(const MeasureInput&, const MeasureContext&, const ReadOptions&);

// writers（include/aiaomr/writers/api.hpp）：Guitar Pro 7/8 (.gp) 与 MusicXML 4.0 写出，
// 只依赖 assemble（+ common）
struct WriteOptions { bool strict; std::vector<TrackId> tracks; };
                                    // strict=有损即 E_WRITE，不落盘；tracks 选择写出轨
Result<WriteResult> write_gp7(const ScoreDocument&, const std::filesystem::path&,
                              const WriteOptions& = {});
Result<WriteResult> write_musicxml(const ScoreDocument&, const std::filesystem::path&,
                                   const WriteOptions& = {});

// assemble：拼装与模型校验
Result<LayoutResult> assemble_layout(const SkeletonResult&, const MeasureResult&,
                                     const WriterMetadata&,
                                     const std::vector<StaffSymbols>& staff_symbols = {});
                                     // 推导 Beat/时值/对齐/谱号/导航/slur span；子集外内容进 lossy_reasons
ScoreValidation validate_score(const ScoreDocument&);
                                     // 模型不变量校验；GP7 格式范围由 writers/gp7 另查
```

约定：

- 输入对象由调用方持有，层内不保存引用；输出对象按值返回。
- `read_measure` 不修改 `MeasureCrop`，同一输入可重复读且结果确定。
- options 带默认值；生产配置从 TOML 读，测试可直接构造；API 版本写入中间 JSON。

测试/开发 API（不进生产链）：

```cpp
struct DumpOptions { path dir; bool images; bool json; };
void dump(const ImageProfile&, int page, const DumpOptions&);
void dump(const PurifiedSet&, const DumpOptions&);
void dump(const SkeletonResult&, const DumpOptions&);   // 含拼接后的谱行/小节图
void dump(const MeasureData&, const DumpOptions&);
void dump_staff(const std::vector<StaffSymbols>&, const DumpOptions&);   // staff.json
TestCase load_case(const path&);
CompareResult compare(const path& actual, const path& golden);
AssessmentReport run_assessment(const path& set_root, const AssessmentOptions&);
```

## 3. CLI 设计

简洁、可脚本化；GUI 以后只消费同一套命令/事件，不重写业务。

```bash
aiaomr run --input <图片|目录>... --out <目录>
  单个目录：按文件名自然序；多个文件：严格保持给定顺序（V 的帧序 = 内容序，不重排）
           [--song <ascii_name>] [--strings <4..12>]
           [--class auto|P|V|S] [--rows staff|tab|number,...]
           [--detect-systems] [--restack]
           [--until recognition|purify|skeleton|staff|measure|write]
           [--musicxml] [--write-tracks target|all|<TrackId,...>]
           [--dump [DIR]] [--review [--run-name <name>] [--review-root <dir>]
                            [--review-group single|P|V|S]] [--json]
           [--provider deepseek|stub] [--stub-path <file|dir>]

python tools/assessment/run_assessment.py --set assessment/P[/<instrument>] \
  [--instrument <inst[,inst]>] [--case <song_ascii>] \
  [--until measure] [--review-root <dir>] [--run-name <name>] [--report <json>]
  # 评估入口在 Python（读 truth/评分）；C++ CLI 只有 run/write 两个子命令

aiaomr write --score-doc <ScoreDocument JSON> --out <file.gp> [--dump [DIR]] [--repeat N] [--json]
  # 开发/测试旁路：不读图，直接驱动 native GP7 writer；产品路径仍是 run --until write（assemble 拼装 + GP7 编码）

aiaomr --version
```

- `--until` 停在指定层；`--dump` 导出该层及之前所有中间图/JSON。
- assessment 选择：`--set assessment/P` 选全类、`--set assessment/P/piano` 选单 instrument、`--set assessment/V/bass`；
  `--instrument` 逗号分隔可叠加；`--case` 按 unit id。manifest.instrument 与父目录不一致/重复 unit id
  报数据错误 2；review/out 仍写 `<root>/<class>/<unit>`。report 每 unit 带 `instrument`，
  `summary.by_instrument`/`gate_summary.by_instrument` 按 instrument 分组。
- 系统行检测默认开启（`detect_systems`）：purify 产出 `systems[]`/`systems.json`；`--detect-systems`
  仅为兼容 no-op，无 `--no-detect-systems`；`--restack` 仍显式开启重排。回滚=revert 默认切换
  提交（见系统行契约 spec §9.1）。
- `--dump --dump-level json` 只写 JSON：不渲染、不写 purify 整页 PNG 与 skeleton 裁片 PNG（A9）；
  `--review` 的审核图/annotations 由 review 发布点单独写出，与 dump 分级无关。
- `--dump --dump-level eval` 写 JSON + `measure_*.crop.png`（评估最小集），跳过 staff/tab 子图与整页图；
  `core`/`crops` 仍写全部 cell 裁片，`full` 写整页图。
- `--provider` 默认 `deepseek`（无 key 回落 `P` + warning）；`--provider stub` 必须带
  `--stub-path <file|dir>`（或 config `[recognition] stub_path`，相对 cwd）；非法 provider /
  stub 路径缺失为参数错误（退出码 3），`--class` 不跳过该校验（P0-12）。
- review 清理安全（P0-1）：`--review-root` 默认 `assessment/review`，只允许 `assessment/review`
  自身/子目录或 `build/tmp` 的严格子目录；`--review-group` 白名单 `single|P|V|S`；清理目标固定为
  `<root>/<group>/<song>` 且须为受控根严格子路径，非法即参数错误 3（不删任何内容）。
- `--review` 生成人工审核材料，只给人看、不参与评分；每个单元目录里**图/md 在根、JSON 在 `json/` 子目录**：
  `run_assessment.py` 写 `assessment/review/<class>/<song>/`，`run --review` 写
  `assessment/review/single/<song>/`（review 根目录平铺；run 只增量替换目标单元，其它单元保留，不建时间戳子目录）。
  recognition 只写 `json/page_XXX.profile.json`（无图片），
  review 图只输出 `--until` 停下的最后一个环节（`page_XXX.<stage>.review.png` +
  `json/annotations.<stage>.review.json`，不写 mask.png、不写中间环节图/JSON）；
  annotations 的 `layer` 是真实 stage（purify/skeleton/staff/measure）。
- `--json` 时 stdout 一行一个事件，信封固定 `{"event","schema_version":1,"data"}`；事件名、字段表、
  `lossy`/`review_errors` 口径、兼容策略与退出码以 [docs/spec/event_schema_spec.md](../spec/event_schema_spec.md)
  为唯一规范来源。实际事件：`run.started`、`recognition.done`、`purify.done`、`skeleton.started/done`、
  `staff.done`、`measure.started/done`、`write.started/done`、`review.render`、`review.write_failed`、
  `run.finished`；失败发 `run.failed`；默认 human 摘要；stderr 日志。`aiaomr write --json` 只发
  `write.started`/`write.done`/`run.failed`（无 `run.finished`）。
  `review.render` / `run.finished.review_render_ms` 只在显式 `--review` 且实际渲染时输出；
  `write.done`/`run.finished` 的 `lossy_reasons` 同为 `[{code,message}]` 数组（空也输出）；
  `--until recognition` 的 `run.finished` 也带 `song`（A10 统一）。
  review 写/移动/复制/index 失败发 `review.write_failed`，`run.finished.review_errors` 列出
  `[{stage,operation,message}]`（空数组也输出）；`--review` 且 `review_errors` 非空时退出码 2。
  `staff.done` 额外带 `timings_ms`（preprocess/prefilter/template_solid/template_hollow_small/template_hollow_large/candidates/postprocess/stems/accidentals/dots/connectors）、`counts`（thresholded/local_max/verified/hollow_checked）与 `cells_ms`（每格读图耗时分布）；这些只是性能观测，不参与判定。
- 退出码：0 成功（含 help/version）；1 输入/处理失败；2 写出/工具失败（含 `--strict` 拒绝，
  以及 `--review` 下 review 写/复制/index 失败即 `review_errors` 非空）；
  3 参数错误（含 CLI11 解析/缺必填/未知选项/非法枚举/无子命令/非法 review 路径；语义参数错误
  发 `run.failed` 且 `code=E_BAD_ARGUMENTS`，CLI11 解析失败与无子命令不发事件；完整表见
  [event_schema_spec.md](../spec/event_schema_spec.md) §5）。
- 评估入口是 `python tools/assessment/run_assessment.py`（薄包装 `python -m aiaomr_assess`）；开发时
  `run --until skeleton --dump` 人工看图。
- `aiaomr write` 只给测试/调试：从 `ScoreDocument` JSON 写 `.gp`，用于在
  staff 节奏推导之外手工构造文档做编码测试。
  用 truth 回归 native writer（见 `docs/spec/gp7_format_notes.md` §7）。
- 配置文件 `configs/<layer>.toml`（`recognition/purify/skeleton/measure`）；`--config` 可覆盖；未知键报错；
  recognition 支持 `[recognition] stub_path`（P0-12）；purify 的 P/V/S 类画像只在层内
  `resolve_for_class()`（见 purify_spec §5.1），CLI 不再保存第二份类策略。
- GUI 接入时只读 `--json` 事件与产物路径，不解析 human 输出。

## 4. 技术栈

| 部分 | 选型 |
|---|---|
| 核心 | **C++20**；CMake ≥3.25 + vcpkg；OpenCV、libcurl + nlohmann/json、toml++、CLI11 |
| 平台 | Windows/MSVC 为主，Linux GCC/Clang 可构建 |
| 测试 | Catch2（C++ unit/API）；pytest（assessment/契约） |
| 容器 | 默认 `vector`/`array`；有序用 `map`；纯查找用 `unordered_*`；禁用/慎用 `vector<bool>`、`valarray`、`list`；详见 AGENTS §3.3 |
| 输出 | **C++ native GP7 `.gp` writer + MusicXML 4.0 writer**；alphaTab/MuseScore 仅 dev 测试 oracle（不进运行链） |
| 约束 | 不用 GPU；测试默认离线（`--provider stub --stub-path ...`，assessment 用 `AIAOMR_ASSESS_STUB_DIR` 的 auto+stub）；Python 只用于 assessment/测试工具 |

- 构建：`cmake --preset dev-ninja`，测试 `ctest`；Python 侧 `pytest`。
- 性能初值：单页 P 类 ≤2s（不含 AI），V/S 按帧数线性；内存 ≤1GB。
- 成本：AI 只在 recognition（及预留审核）调用；按图 sha 缓存，重复运行不计费。

## 5. 验收与里程碑

| 阶段 | 交付 | 验收 |
|---|---|---|
| M0 | 目录/API 骨架、common 类型、assessment 骨架、CLI 解析 | 编译通过；空层可串起来；`--version` |
| M1 | recognition + purify（P 类） | P 类干净图能输出 `PurifiedSet`；dump 可看 |
| M2 | skeleton（P 类） | 小节切分/编号/裁切可用；中间图可复核 |
| M3 | measure（TAB + staff 子阶段） | TAB 机械读谱输出 `MeasureData`；staff 子阶段读休止/符头/符干/横梁；abstain 正确 |
| M4 | assemble + writers + 端到端 | assessment 曲目写出 `.gp`（并可 `--musicxml`）；alphaTab/MuseScore oracle 读回验证通过 |
| M5 | V/S 类净化、五线谱接入 | V/S 样本跑通；五线谱作为后续扩展 |
