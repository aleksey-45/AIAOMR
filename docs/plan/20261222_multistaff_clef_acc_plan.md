# 多谱表（staff…staff+TAB）与谱号/调号/临时记号模板计划（2026-12-22）

状态：**待评审/待执行**（2026-12-23 按评审结论重写；未改代码/assessment）。范围：`recognition`→`writers`（目标轨与显式请求的其它轨）+ `tools/assessment`；视频/GUI 见
[20261221_video_ingest_and_sample_expansion.md](20261221_video_ingest_and_sample_expansion.md)；
不重做 head/rest B1。**本轮 writers 只写 GP5**；MusicXML 后置，不在本轮 WBS。

## 0. 目标与边界

支持每 system **N 个 staff + 1 个 TAB**（TAB 为最下方块），以及仅 staff 的 system：

- 有 TAB 时，目标轨 = TAB 上方**最近的 kept staff**，且必须是低音谱号的 bass 轨。
- 无 TAB 时，目标轨 = 唯一的 kept bass staff，或由 `*` 显式指定；否则报错。
- 其它 kept staff 是其它乐器轨；本期只支持 **treble/bass 的有音高轨道**。鼓/打击乐、alto/tenor/percussion 谱号不支持，只能 `~` 丢弃或报错。
- 默认保留所有合法 kept staff；`~` 行仅用于布局/归属/切割，随后丢弃。目标 `.gp5` 默认只写目标轨；其它轨被显式要求写时也必须进入 writers，不能只用 JSON dump 代替。
- 引入 canonical **track 容器**与**写谱音高**表示；同乐器默认建轨规则、谱号八度、乐器移调见 §3.2。非吉他/有音高轨本轮先经 **GP5** 写出（多轨 GP5 + 非吉他投影），**MusicXML 后置**。
- 谱号/调号/临时记号用 BLSME 统计模板匹配并进入真实评估。**模板资产与阈值选型不使用真实裁片**；真实整页只用于 T04/T14 的实验、回归和人工查看，不作为 truth，不用于模板/阈值选型。

## 1. 调查结论

### 1.1 多 staff 布局与目标选择

- songbook 页为 vocal 高音 + bass 低音 + 4 弦 TAB；intro 常 2 行、verse/chorus 3 行 → 同页有不同 system 行结构，全局 `rows` 不够。重复 staff 已合法（parade）；不加 `vocal`/`high_pitch` kind。
- 试跑 p7/p8：`--rows staff,staff,tab` → purify `declared_row_mismatch`、skeleton `layout_conflict`（purify wins）→ staff+staff、notes=0；不传 rows 时 high staff 拆成 staff-only system、`missing_tab_lines`（p7 14/p8 10 cell）；裁掉 high staff 后 p7 17/88/0、p8 16/89/0 → 缺多 staff 合并与目标选择。
- `SystemBand` 只有 first/second 两槽，`detect.cpp` 固定「1 staff + 1 TAB = 1 system」；`layout_rows` 只是 hint；measure 多 staff 走 `merge_staff_rows`，会合并两行，不能用于独立轨。
- **无 TAB 的 system 分组尚缺规则**：Hello 是 11 个 staff/system、每页 1–2 system，不能靠 TAB 锚点或“staff 前连续块”区分。T12 必须给出可验证的分组规则。
- 行切割/归属是独立难题：band/core 外框不能直接当行 crop；p3 中 Gtr.1 low hollow 到 y≈942、Bass high note 到 y≈944，而默认 Bass band 顶≈929，会切进 hollow（两行墨迹仅约 2px 缝）。需 per-row ink ownership 或等价边界；`~` 行也参与。

### 1.2 谱号/调号/临时记号现状

- `Clef` 仅 `kBass/kUnknown`；bass 靠 F 谱号几何（w1.2–3.2deg、h≥3.3deg+两点）；gClef 高 7.02–7.45deg，而 header band 仅 staff±0.7deg，会截断 → 需独立高谱号带。
- `ScoreMeta.clef/key` 全局取首 system 首 staff 行；`SystemRow` 有逐行但 `finalize_meta` 取首行 → 多轨首行 treble 会把目标 bass 轨带错。`ClefChange`/`KeySignature` 目前只有 measure，没有 staff/track 归属。
- 调号靠 `glyph_strokes/stroke_kinds` 数 ♯/♭，不认 ♮；key 尺寸门 1.8–3.0deg，小号比行内小。`major` 当前生产端恒为 true，无大小调证据。
- 临时记号：连通域候选 → size/aspect/area → 3 个旧二值模板（各 1，来自真实裁片）按 bbox 重采样 → 1px F1 门 `.82/.78/.86`+margin `.02`；♭ vs 八分休止复判。**旧真实裁片模板本轮必须删除，不再作为 fallback 或 A/B 保留依据。**

### 1.3 模板与匹配口径

- 9 个 BLSME 原型（`build/tmp/font_study/clef_acc_templates/`）：K=**2/2/1/2/2**（mean，max-min）；闭集最差 NCC .950/.941/.961/.921/.954；♭/bass < .95，全 ≥.95 最少 12；LOO 约 .86/.82/.94/.79/.86 → 仅闭集覆盖，非未见字体。
- 范围按 BLSME 五字体；**不为本书字体特调、不生成 book-derived 原型、不使用真实裁片资产**。
- 匹配统一用 **1px 容差 F1 + 谱线 mask**，不用裸 NCC 判“像不像”。模板/阈值证据须来自 BLSME 及其留出字体、尺度、退化合成样本；真实页只做回归，真实页性能不等同于 measured 证据。
- 阈值选型不使用真实裁片；T01 提供合成验证集，T24 记录 measured/derivation、owner、selection_method 并进 C4。

### 1.4 B1 的写法（照抄结构）

- 生成链 `font_templates.py` → `font_template_export.py` → `.inc`；head 6 个 soft-nibble+tight deg，rest 11 个 ASCII@deg17；每类 proposal 首位、verify 全 bank 取 max。
- 初筛松/复核紧；每类单独门+实测依据；几何 frame/size 与模板评分分开；阈值进 C4；B1 删旧模板/hook、无 fallback。clef/调号在 skeleton、accidental 在 measure → 共用数据/内核放 `common`。

### 1.5 评估计量缺口

- `clef_key_time_ok` 是二值结构门（非准确率）：只比全局 `meta.clef`、首个 `meta.key`（fifths+major）、首条/条数 time；`key_changes`、`clef_changes`、后续 time、逐行/逐轨都不比。仅 P 硬门，V 记录。
- expected 已有 `key_changes`（go_go_maniac 9 个）却不检查；`validate_expected` 只核首个 key。
- 现有 truth/expected 主要是单轨；其它轨 truth 尚缺；Hello 只作布局/切割压力样本，不要求完整转写。

### 1.6 轨道、音高与 GP5 写出现状

- `assemble::ScoreDocument` 单轨、单 header、单 `clef_transpose`；`Note` 只有 `string/fret`；无 Track 容器、无写谱音高、无 per-staff clef。`recognition::ImageProfile` 是页级单值 instrument/rows；`SystemRow`/`MeasureRow` 无 instrument/track/staff。
- 当前 GP5 writer 单轨、4–7 弦、仅目标 bass，track name 固定 `Bass`、`flags2=0x43`、channel 0/1 固定 fingered bass。GP5 格式本身有 `trackCount`/逐轨区段，可扩展多轨；但 `MeasureHeader` 的 key/time/barline/repeat 为跨轨共享，Track 只有 `clefTranspose`/`clefTransposeSecondary`，PyGuitarPro 模型中未见乐器半音移调字段；音符始终是 `string+fret`（音高 = 调弦 + fret）。
- 因此 GP5-only 下不能同时承诺“按印刷写谱的每轨调号/写谱移调记谱”和“回放正确”；必须先做 T05 格式 spike，再定投影。MusicXML 后置但 canonical 仍保留写谱数据。

## 2. 已定决策

1. **不加新 RowKind**：布局仍是 `staff/tab/number`；目标仍是 bass 轨；其它轨由 track/staff 与 instrument 表达。
2. **行声明单权威**：CLI `--rows` 与 recognition 行检测产出同型 `RowPlan`；CLI 给出时 recognition 不再做行检测，不合并、不覆盖；无 CLI 时才由 recognition 给行计划。
3. **行数与目标**：每 system 1 个 TAB、最多 16 行；目标 = TAB 上方最近 kept bass staff；无 TAB 时唯一 kept bass staff 或 `*`；否则报错，不猜。旧单一 staff+TAB 的未知谱号兼容见 §5 未决项。
4. **只支持 treble/bass 有音高轨**：鼓/打击乐/其它谱号不写；其它 kept 轨必须有可解析的 instrument 与移调量；不接受 `unknown` 默认 0。
5. **默认按乐器建轨，但有边界**：同名 instrument 一轨；`keys`/`piano` 相邻两行合为一轨（两 staff）；同乐器多个独立声部/更多行必须显式 TrackId；不做更多启发式。canonical 使用 **Track→Staff→Note** 容器；Note 存写谱音高、可选 TAB 位置与 staff 归属。
6. **移调要做**：guitar/bass −12，vocal/keys/piano/trombone 0，trumpet −2，soprano sax −2，alto sax −9，tenor sax −14，baritone sax −21；`sax` 不允许无子类型/显式移调量的隐式默认。写谱→实音 = 加 `transpose_semitones`；T05 验证 GP5 投影。
7. **写出仅 GP5**：目标-only 默认保持单轨 `.gp5`（目标字节 golden 不变）；显式请求其它轨时写一份多轨 `.gp5`，非吉他轨也必须进 writers；不支持的能力明确 lossy/`E_WRITE`，不静默丢。MusicXML 后置，不新增 XML 依赖。
8. **GP5 首版按实音/实调投影**：canonical 保留写谱音高/写谱调号/移调；GP5 用实音与统一实调 key，避免伪造移调。GP5 不保留印刷移调记谱是已知取舍；格式 spike 若发现可行字段再修订。
9. **模板纪律**：只用 BLSME 生成资产；模板与阈值选型均不使用真实裁片；旧真实裁片模板删除，不保留；旧/新实现行为 A/B 只能作回归对照；真实页不用于选型。
10. **T14 先实验**：ownership 与 x-dependent 边界在同一批样本上对比；ownership 候选 = 行专属符号 ownership + 共享结构单列，不做纯连通域。实验通过后再写产品实现。
11. **评估**：拆 `clef_ok`/`key_ok`/`time_ok`、补 `clef_changes`/`key_changes`、逐 track/staff；P 硬门/V 记录不变；`key` 不可读不能记 0；`major` 本期不作为准确率项（生产端仍恒 true，列为已知限制）。

## 3. 设计

### 3.1 行声明、RowPlan、目标

**公共值与单权威**

- 公共值类型：`RowSpec { RowKind kind; Instrument instrument; optional<TrackId> track; RowDisposition disposition; bool target; }`；`SystemRowPattern { vector<RowSpec> rows; optional<page,system> binding; }`；`RowPlan { vector<SystemRowPattern> patterns; }`。
- CLI 与 recognition 行检测都产出 `RowPlan`，purify 只消费一份**有效 RowPlan**：
  - CLI 给出 `--rows` 时：recognition 不运行行检测；有效计划就是 CLI 计划，不用 AI 补齐/覆盖。
  - CLI 未给出时：effective plan 来自 recognition；AI 给 per-system rows，解析为同型 `RowPlan`。
  - 有效计划与 recognition 观察缓存分开：缓存不得固化 CLI rows；缓存键不因 CLI 声明改变，也不能以缓存里的 AI rows 覆盖 CLI。若 `--class` 未给，recognition 仍可做 P/V/S 分类，但不得再产出/采用 rows。
- pattern 绑定/匹配：pattern 可按页内 system 序号显式绑定（T11 语法，如 `@p.s:` 前缀）；未绑定的按 band 的行数 + 检测到的 kind 序列 + 块类型证据匹配。一个 band 命中多个规格不同的 pattern → 报歧义错误；无命中 → 按 kept/`~` 规则报缺失；不得用 AI 回退或取第一个。

**CLI 语法（替代纯逗号表）**

- token：`[~]kind[:instrument][@track][*]`；`;` 分隔 pattern；可在 pattern 前加 `@p.s:` 绑定页/页内 system 序（1 起）。行数上限 8→≥16。
- `~` 前缀 = 仅布局/匹配/归属/切割使用，随后丢弃（不进 skeleton 之后）；无 `~` 才保留。
- `@track` 显式 TrackId（同乐器多声部必须；也会使同一 track 的行按顺序构成 staff 0/1…）。
- `*` = 显式目标，最多一个，且必须落在 kept staff 上。
- 旧 `--rows staff,tab` 等无 `:`/`~`/`;` 形式仍兼容：解析为一个未绑定 pattern，等价 `kKeep/unknown/default track`；旧文件/旧 manifest 的 `rows` 保留读取。
- 本书示例（保留 verse 的 vocal）：`--rows "staff:bass,tab;staff:vocal,staff:bass,tab"`；丢弃 vocal：`--rows "staff:bass,tab;~staff:vocal,staff:bass,tab"`。若两个 pattern 只是 instrument 不同而行数/kind 相同，必须显式绑定或报歧义。
- Hello（只留目标）：`--rows "~staff:vocal,~staff:trumpet,~staff:alto_sax,~staff:trombone,~staff:keys,~staff:keys,~staff:piano,~staff:piano,~staff:guitar,staff:bass,~staff:drums"`；实际 sax 若为 tenor 须改 `tenor_sax`/给显式移调，不能把 `sax` 当默认中音。

**行匹配、`~`、目标与兼容**

- `~` 行缺失只 warning（布局提示可缺）；kept 行缺失仍 `declared_row_mismatch`。`~` 行全部参与分带/匹配/归属/切割，切完后才从 `ScoreSystem.rows` 及下游移除；内部临时保留只带 `kDrop`，不得进 measure/track/writers。
- 目标（有 TAB）：TAB 上方最近的 kept staff；必须 `clef==kBass` 且 `instrument==bass`；否则 `target_unknown`。`~` 行跳过，不看。若带 `*`，它必须就是该行；非 bass、非相邻、多个目标 → 报错。
- 目标（无 TAB）：恰有一个 kept bass staff → 它；多个 kept 有 `*` 则取 `*`，否则报错；`*` 必须 kept bass staff。无 kept bass 不猜。
- 省略 instrument 的目标行默认 `bass`；显式把目标声明成非 bass/unknown 与几何冲突时报错（不以 geometry 覆盖后悄悄算出错误八度）；旧单 staff+TAB 且 clef unknown 的兼容例外见 §5。
- 印刷的 8/8vb 谱号标记一律忽略，不做 8vb 检测/枚举；八度与移调只由 instrument 决定。目标 bass 固定 −12。
- 其它 kept staff：clef 必须 treble/bass；instrument 必须是可解析的有音高乐器（或 `other` + 显式 `transpose_semitones`）；`unknown` 不允许作为可写轨的最终状态；`drums` 等非有音高 instrument 必须 `~`，否则报错。目标选择不看其它行 instrument。

**purify 的 N-staff band**

- `SystemBand` 扩为 N 个 staff 块 + 1 个 TAB 块；`detect` 把 TAB 前连续 staff 块合成一条 system；无 TAB 时用声明行数与间距/版本规则分组（T12 定并验收 Hello 11 行/1–2 system 页）。
- `match_declared_rows` 按 per-system `RowPlan` 匹配；保留 `missing_rows`/全页 fallback；旧 1 staff+1 TAB 路径保持等价。
- `RowLine`/内部行带带 instrument、track、disposition；`ScoreSystem.rows` 只输出 kept 行（以及其 track/staff 归属）。
- 行归属/切割见 §3.9，不放在 purify 之后补救。

### 3.2 轨道、staff、写谱音高与乐器移调

**轨道身份与默认分组**

- `TrackId` 是显式、跨页/跨 system 稳定的身份；Track 有 name、instrument、transposition、调弦/弦数等。目标轨由目标行所在的 Track 决定，不由 instrument 猜。
- 无显式 `@track` 时的默认：
  1. 每个可解析的 instrument 名建立一轨；
  2. `keys`、`piano` 的相邻两行同 instrument staff 可合为一轨、staff 0/1；
  3. 同 instrument 出现在多个独立声部、非相邻、超过两行，或需把同一乐器拆成两轨时，**必须显式 TrackId**；否则报歧义，不自动合并；
  4. `unknown` 不自动合并；kept 轨必须可解析为有音高 instrument（或 `other` + 显式移调）。
- 默认顺序按首次出现自上而下；目标轨唯一；track 可在某些 system 不存在（如 vocal 只在 verse）；缺席不得造成全局小节号重排，T18A 需给出缺席的明确表示（不伪装成休止/空小节）。

**写谱音高与移调**

- `Note` 以**写谱音高**为规范：`Pitch` 含 step/alter/octave（及可校验的 MIDI）；另带可选 `TabPosition {string,fret}`、`staff` 索引、NoteKind/ghost/slides。目标 TAB 轨以 TAB 声音事实为主，写谱音高由调弦/谱号/调号交叉校验；其它轨以写谱音高为主。
- 乐器移调表（`sounding_midi = written_midi + transpose_semitones`）：

| instrument | transpose_semitones | 说明 |
|---|---:|---|
| guitar, bass | −12 | 八度记谱 |
| vocal, keys, piano, trombone | 0 | 非移调 |
| trumpet, soprano_sax | −2 | Bb |
| alto_sax | −9 | Eb 大六度 |
| tenor_sax | −14 | Bb 大九度 |
| baritone_sax | −21 | Eb 大十三度 |
| drums | 无音高 | 本期只 `~` |

- `other` 与未知变体必须带显式 `transpose_semitones`；`unknown` 不默认 0。`sax` 不提供无信息的隐式移调；CLI 别名必须落到具体子类型或显式覆盖。key 的写谱→实调换算使用同一移调量；换调事件同样换算。
- 保留旧字段含义：`clef_transpose` 是谱号/八度显示参数，不是 sax/trumpet 的乐器移调；T18A 用独立 `transpose_semitones`。

**canonical 结构（T18A）**

- 曲级共享结构一份：title/artist/tabber/tempo、全局 measure 序列（index/time signatures/barline/repeat/ending）、navigation；time 是系统/曲级共享，不按轨各存真值。
- 每 Track：TrackHeader（id/name/instrument/transposition、弦数/调弦/fret/program 等）、staves（每 staff 的写谱 clef 与 key 变化）、per-staff 小节内容、effective clef/key 事件；目标轨索引。
- 每 Note：staff、写谱音高、可选 TAB 位置；拍/休止/tie/slur 等仍按轨内语义。`ScoreMeta` 的全局 clef/key/time 改为 per-staff clef/key + shared time；`Measure.clef` 单值改为 per-staff（或等价结构）。
- `ScoreDocument` 从单轨变为 track 容器；`score_doc.json` 不是 additive 字段变更，schema_version 升版，`from_json`/dump/validate/测试/golden 同步。目标-only 仍只输出一条轨，旧单轨 `.gp5` 字节保持。
- `ScoreMeta`、skeleton JSON、measure/assemble 投影、评估都按 track + staff 对齐；`instrument` 不唯一，不能用作 track 主键。

### 3.3 GP5-only 写出投影（本轮唯一目标格式）

**写轨选择与产物**

- CLI `--write-tracks target|all|<TrackId,...>`，默认 `target`。写轨选择进 pipeline 与 manifest（T11/T19B）；默认 target-only 不改变旧产出。
- `target`：单轨 `.gp5`，与现行为/字节 golden 对齐；只有目标 bass 时仍是今天的产物。
- `all` 或显式列表：一份多轨 `<out>/<song>.gp5`，包含被选中的轨（默认写轨时包含 target；显式不含 target 是否允许由 T11/T19B 统一约定，不可静默漏写）。不默认拆 per-track `.gp5`；MusicXML 不生成。
- 被选中轨若格式不能承载（如超界/双谱表未支持），返回明确 `E_WRITE` 或预声明 lossy；不得因“非吉他”在 pipeline 过滤掉，也不得静默少写一轨。

**GP5 投影规则**

- 写谱数据留在 canonical；GP5 writer 取**实音、实调**投影：非 TAB 轨 `sounding = written + transpose`；各轨写谱 key 换算为实调，写入唯一的全局 key；time/barline/repeat 沿用共享结构；跨轨实调或拍号不一致 → 报错，不能挑一轨覆盖。
- 目标 bass：TAB 的弦/品/调弦与旧 `clef_transpose/-12` 保持原样，写谱 key 即实调，target-only 字节 golden 不变。其它 TAB 轨同理按弦/品/调弦写，必要时处理 −12 八度。
- **不把印刷写谱移调记谱写进 GP5**：sax/trumpet 等按实音写谱面、实调写 key，回放正确，但谱面不是原印刷写谱；这是 GP5-only 的已知取舍。MusicXML 后置时再用 canonical 写谱数据 + `<transpose>` 保留原记谱。T05 若找到 GP5 可用的移调字段，再修订本节。
- Track 级 `clefTranspose/Secondary` 只作谱面/谱号显示参数，与乐器 `transpose_semitones` 分开；concert 谱面选哪个谱号由 T05 验证，不能影响回放。

**非吉他音高与多轨 GP5**

- GP5 音符仍为 `string+fret`；非吉他轨需定义**虚拟弦/调弦网格**→ string/fret 的确定性映射。候选为 7 弦、fret 0–36、tuning 0–127 的固定网格（理论上可覆盖 MIDI 0–127）；具体网格、音域/边界、和弦映射、调弦槽位由 T05 验证后在 T19D 固化。映射不可表示时 fail loud/lossy，不能静默改音。
- 非吉他轨 `flags2` 关闭 tablature、仅保留 notation（不沿用 `0x43`）；逐轨写 name、channel/port、GM program；当前 MIDI 通道表与 0/1 固定 bass program 需泛化；避免打击乐通道（channel%16==9）。
- 多轨 GP5 写 N 个 track block、共享量 header 一次、逐轨 measures/count；目标单轨保留并发字节不回归。用 PyGuitarPro 做多轨 roundtrip 语义核对，新增多轨 golden。
- **钢琴/keys 双谱表**：`clefTransposeSecondary` 可声明双谱表，但 GP5 `Note` 无 per-note staff，且当前模型无多 voice。T05 先验证一轨两 staff 是否可显示/归属；若不可行，必须在“拆两轨（与默认一轨冲突）”或“本期只支持单谱表其它轨”之间重评审，T19D 不先承诺双谱表。当前模型每 staff 仍只支持一个 voice，多 voice 不在本期。

**T05 格式 spike（准入门）**

- 合成资产（build/tmp，dev-only，不涉及真实裁片/模板）：
  1. 2–3 轨 GP5（bass + vocal/trumpet）：trackCount、逐轨区段、共享 header、channel/program/name、单轨 golden；
  2. 非吉他 notation-only + 虚拟 7 弦/品映射：PyGuitarPro 读回、音高换算、无 tab；
  3. clef primary/secondary + piano 两 staff：显示/归属/voice 能力；
  4. 多轨不同写谱调、移调与全局 key：是否能写移调记谱；否则确认 concert 投影；
  5. 多轨带 bass 时的 MIDI 通道/program 分配与 oracle 读回。
- 输出能力矩阵和投影建议；T19D/T19B 只按已验证能力实现，未验证项明确写出。

### 3.4 谱号

- `Clef` 增 `kTreble`；JSON/assemble/measure/CLI/review switch 与测试同步（T20/T18A/T16/T17 串行或由 T20 接管 switch）。
- 不识别 8vb 谱号：印刷 8 忽略；八度按 §3.2 移调表（bass/guitar −12，其它按乐器）。`kTreble` 用 gClef 模板，`kBass` 保留圆点对；模糊 → unknown。
- 高谱号带按 clef_max_height 推导（仅找谱号候选）；候选宽 1.2–3.2deg、高≥3.3deg；gClef/fClef 各 2 原型，proposal→verify 取 max；几何硬门与模板分评；谱号变化用同一分类器，bass box 包圆点。
- `SystemRow.clef` 是逐行证据；目标不被首行覆盖；T23 把有效 clef 传播到 per-staff/Measure；目标必须 bass；其它 kept staff 只支持 treble/bass，other/unknown 不写。
- 目标选择只依据几何 + 目标 bass 约束；旧单 staff+TAB 且 clef unknown 的兼容方案见 §5。

### 3.5 调号

- header/measure signature 候选沿用几何扫描；每个候选（key 尺寸带内）用 ♯/♭/♮ 模板分类（max + shape gates）；`stroke_kinds` 保留为几何证据/fallback，不先删。
- 数 sharp/flat 得 fifths；♮ 用于换调取消：先算取消再计新号；**解析失败 → 显式 unknown/无 key，不写 0**（0 是合法 C/Am，不能代表失败）。`key_cluster_glyph` 每 component 走模板；`accidental_has_following_notehead` 保留。
- 调号小号按 bbox 归一化；`key_min/max_height_deg` 按实际分布检查（不拍 px 常数）。写谱调号按轨道/谱表存；写→实调由 §3.2 移调量换算；GP5 用统一实调 key（T19D），MusicXML 后置时用写谱 key。
- `major` 当前生产端无证据、恒 true；本期不做 major 准确率声明；`key_ok` 比 fifths + `key_changes`。换调只记真实变化；courtesy/终止提醒不算 change；顺序/多余/缺失在 T03/T30 定并检查全 `key_changes`。

### 3.6 临时记号

- 候选/尺寸/关联/♭ vs 八分休止复判保留；模板改为 BLSME 新原型（♯1、♭2、♮2）：每类 proposal 初筛 → 全原型 verify 取 max；类别 margin 用 top vs second kind。
- 删除旧真实裁片模板及对应旧数据/分支；不保留旧模板 fallback，不以“旧真实裁片更好”决定保留。阈值不复用旧 `.82/.78/.86/.02`，按 BLSME 合成验证集/TP/FP 或可复核 derivation 重测；具名常量进 C4。
- `clef_acc_template_data.inc` 由 9 manifest 导出；clef 的 soft-nibble/加权 ZNCC 或 binary F1 先 A/B（T02 内核），acc/key 用 binary F1；共用内核放 common。目标与其它 staff 的读取均回归；bass 全页/现有 staff truth 不回归。

### 3.7 模板、合成验证集与 C4

- 模板全部来自 BLSME 生成；旧真实裁片模板删净。T01 同时生成合成验证集（留出字体/尺度/噪声/模糊/退化）供阈值 evidence；T24 记录范围、样本、owner、selection_method 与 C4 状态。
- 阈值只能用 measured（合成/BLSME 留出）或可复核 derivation；真实整页只做回归、人工查看、失败分析，不把其错误率称作 measured 分布，也不以本书表现调阈值。报告明确“真实页阈值性能未 measured”。
- 旧实现可作行为基线跑同一批真实页看 regression，但不得保留旧真实裁片资产或以此选模板；`--strict-evidence`、registry/evidence、px 不新增等纪律照旧。

### 3.8 评估

- `_clef_key_time_ok` 拆 `clef_ok`/`key_ok`/`time_ok`，保留合并 gate 兼容：clef 比各 staff/track 的 effective clef + 全部 `clef_changes`；key 比写谱 key（fifths，不含 major 准确率）+ 全部 `key_changes`；time 比 shared 的全部 time 条目；逐行/逐轨比较。P 硬门/V 记录语义不变；报告与 `gate_summary` 同步。
- `validate_expected` 核全 `key_changes`/`clef_changes`；key unknown 与 0 分开；courtesy 不计 change；缺测/重复/顺序按 T03/T30 定义并报错/失败。
- truth/expected 按 **TrackId + staff** 对齐，不按 instrument；track 缺席/存在需一致；GP5 实音/实调投影不替代 canonical 写谱比较。其它轨 truth 未补齐前，M2 只做结构、roundtrip、切分/事件覆盖验收，不宣称其它轨准确率。
- 为 songbook 结构建本地 dev-only 页（不提交），只检布局/谱号/调号/临时记号回归，不用于模板/字体/阈值选型，不以检测器输出为 truth。Hello 仅作行声明/切割压力样本，不要求本期完整转写。

### 3.9 行归属/切割：先做 T14E 实验

- 实验（build/tmp + docs/reports，不改产品代码）比较：
  - **O：per-row ink ownership**；候选为“行专属符号按所有权归属，共享结构（小节线等）单列并复制给需要的行/系统”；不做纯连通域 ownership，因为共享小节线/跨谱表符干梁/连音线会跨行。
  - **B：x-dependent 折线边界**作为基线。
- 样本：p3 紧邻 interleaving；p7/p8/p12（含/不含 `~` 行）；Hello 11 行且 1–2 system；钢琴/keys 双谱表（若可得）；加线/休止/跨行符号密集页；留出一页不参与调参。
- 指标：每行 crop 外来墨迹率/本行墨迹丢失率；目标音符/休止/临时记号/加线完整；小节线条数/measure 网格是否不变；跨行符号是否重复归属；p7 88/p8 89 notes、staff truth/P/V/S 回归；运行时。
- 判定：ownership 只有在密集样本降低串行且不丢本行符号、共享结构不坏时胜出；否则按结果选边界或“所有权 + 共享结构”的具体组合。结论报告后才能把 T14 写成产品实现；`~` 切后丢弃。产品验收至少覆盖 p3 的 Gtr.1 hollow / Bass high note 与 Hello 11 行切分。

## 4. 工作分解（WBS）与团队模式

**本节取代旧 P0–P5 粗阶段。当前只重写计划：不建共享 task、不开工、不改产品代码。** 确认后再按 T# 建 team task（一个 T# = 一个可独立验收任务，写 blocked_by/write scope）。

### 4.1 车道与顺序

- **L0 基础/资产**：T00 基线、T01 原型+合成验证、T02 共用内核、T03 评估计量、T04 压力页、T05 GP5 格式 spike。
- **L1 目标轨/轨道主链**：T10 行/轨/instrument/RowPlan → T11 CLI → T12 purify N-band → T13 匹配 → T14E 实验 → T14 行归属切割 → T15 skeleton 多行/目标 → T16 measure 目标 → T18A canonical 模型 → T18B assemble → T19 目标 GP5；T17 measure 其它轨、T19D GP5 多轨/非吉他、T19B 写轨集成。
- **L2 字形/C4**：T20 谱号 → T21 调号 → T23 per-track/staff meta；T22 临时记号并行；T24 C4/证据。
- **L3 评估/验收**：T30 expected/truth、T31 集成门禁/报告。

关键路径（目标轨/M1）：`T00 → T10 → T11 → T12 → T13 → T14 → T15 → T16 → T18A → T18B → T19 → T31`。T14E 在 T04/T12 后并行、是 T14 准入门；T05 在 T00 后并行、是 T19D 准入门。T20→T21→T17→T19B 是 M2 路径；T23 与 T20/T21 串行；T19D 依赖 T05/T18A/T19；T24/T30→T31。

**里程碑**

- **M1 目标轨**：T00、T04、T14E、T10–T16、T18A、T18B、T19（T05 可并行）；只读目标 bass、其它行 `~` 丢。验收 p7/p8 目标 notes 对齐 88/89、p7/p12、staff truth、target-only GP5 golden；不验其它轨。
- **M2 其它轨 GP5**：T05 通过后 T17、T19D、T19B；T20/T21/T23 提供 treble/key/per-track meta；验收其它 kept 轨可读/可写、多轨 GP5 roundtrip、写轨选择、无静默漏轨。其它轨 truth 未就绪时只验结构/覆盖，不大包大揽准确率。
- **M3 字形质量/C4/评估**：T22、T24、T30、T31；key/acc/谱号逐轨门、C4、全量门禁。

### 4.2 任务表

写作用域均相对仓库根；`**` 表示子树。同一共享文件同时只允许一个 writer，按依赖串行。

| ID | 子任务（交付） | 依赖 | 写作用域 | 完成标准 |
|---|---|---|---|---|
| T00 | 基线冻结：HEAD、P/V/S、staff truth、target-only GP5 golden、health/测试、p7/p8/p12/hello 试跑命令与结果、性能基线 | — | `docs/reports/**`, `build/tmp/**` | 基线报告可复跑；不改 src/include |
| T01 | BLSME 9 原型资产（K=2/2/1/2/2；clef 2/2、acc 1/2/2；soft-nibble 或 ASCII、tight deg、proposal 标记）；`.inc` 导出；合成验证集（留出字体/尺度/噪声/退化）；闭集/LOO | — | `tools/font_templates.py`, `tools/font_template_export.py`, `include/aiaomr/common/glyph_templates/**`, `src/common/glyph_templates/**`, `docs/research/figures/blsme/**`, `docs/reports/**`, `build/tmp/**` | 数据可被 C++ 解码/无运行时字体；报覆盖/LOO + 合成集；无真实裁片；不改 matcher |
| T02 | 共用 glyph 匹配内核：soft 加权 ZNCC + binary F1；rest/acc 迁移复用；单测 | T01 | `include/aiaomr/common/glyph_match/**`, `src/common/glyph_match/**`, `src/measure/internal/template_match.*`, `src/measure/tests/**` | 旧 rest 行为等价；无重复实现；单测 |
| T03 | 评估计量：`clef_ok`/`key_ok`/`time_ok` 子项、`clef_changes`/`key_changes`、track/staff口径、报告、单测 | T00, T10 | `python/aiaomr_assess/core/**`, `python/aiaomr_assess/skeleton/**`, `python/aiaomr_assess/report/**`, `python/aiaomr_assess/tests/**` | 合并 gate 兼容；key/clef 可区分；全 key_changes 检查口径；P/V 语义不变；key unknown≠0 |
| T04 | 本地 dev-only 压力页：p3、p7/p8/p12、hello 11 行、Gtr.1 hollow/Bass high note、钢琴双谱表/密集页；坐标/裁剪记录；整页可用，不作模板/阈值/truth | T00 | `build/tmp/**`（不提交）, `docs/reports/**` | 可复现；不把检测器输出当 truth；原书不入库；不产真实裁片模板 |
| T05 | GP5-only 格式 spike：多轨、notation-only、虚拟弦/品、clef primary/secondary、channel/program、全局 key/移调；PyGuitarPro oracle；能力矩阵与投影建议 | T00 | `build/tmp/**`, `docs/reports/**` | 合成对照可复跑；明确支持/不支持/风险；不改产品代码；T19D/T19B 准入门 |
| T10 | 公共行元数据 + recognition：`Instrument` 子类型/移调表、`RowSpec{kind,instrument,track,disposition,target}`、`RowPlan`、`ImageProfile`/recognition schema、per-system rows、缓存与 CLI 分离；默认建轨规则数据支撑 | T00 | `include/aiaomr/common/row_spec.hpp`, `include/aiaomr/common/instrument.hpp`（或 common 相应头）, `include/aiaomr/recognition/api.hpp`, `src/recognition/**`, `src/recognition/tests/**`, `schemas/**` | 旧 rows 兼容；schema 升版；移调/roundtrip/默认分轨单测；CLI 计划无缓存污染设计 |
| T11 | CLI `--rows`（`~`、`:instrument`、`@track`、`*`、`;`、可选页/system 绑定、上限≥16）与 `--write-tracks`（target/all/ids）；help/错误；CLI 给出时跳过 recognition 行检测并下传；manifest 接入 | T10 | `src/cli/core/**`, `src/cli/pipeline/pipeline_stages.cpp`, `src/cli/tests/**`, `docs/spec/**` | 语法/错误/旧语法兼容；CLI rows 覆盖 AI 行检测测试；写轨参数解析；单测 |
| T12 | purify band：`SystemBand` N staff 块 + TAB/无 TAB；detect 连续 staff 合 system；**无 TAB 分组规则**与 Hello 验收；块类型证据 | T10 | `include/aiaomr/purify/api.hpp`, `src/purify/internal/system_band.hpp`, `src/purify/system/**`, `src/purify/tests/**` | p7/p8 一条 staff+staff+tab；hello 11 staff 正确成组、1–2 system/页可复现；旧 1+1 等价 |
| T13 | purify RowPlan/declared 匹配 + 元数据：单权威、per-system 绑定、歧义报错、instrument/track/disposition、`~` 缺失 warning、旧 rows 兼容 | T11, T12 | `include/aiaomr/purify/api.hpp`, `src/purify/system/layout.*`, `src/purify/api.cpp`, `src/purify/tests/**` | `--rows staff,staff,tab` 不再 `layout_conflict`/丢 TAB/notes=0；`~` 行参与布局；歧义/缺行按规则报错；旧 1+1 |
| T14E | 行归属实验：ownership（共享结构单列）vs x-dependent 边界；p3/p7/p8/p12/hello/钢琴双谱表；指标报告与 go/no-go | T04, T12 | `build/tmp/**`, `docs/reports/**` | 样本/指标可复跑；不写产品代码；给出选型与失败边界；p3/hello 证据 |
| T14 | 行归属/切割产品实现：per-row owned ink + 共享结构规则（按 T14E 结论）；行 crop；`~` 切后丢弃；外部陌生墨迹不进入本行 | T13, T14E | `src/purify/crop/**`, `src/purify/system/cut*`, `src/purify/tests/**` | p3：Bass crop 不含 Gtr.1 hollow、保留 Bass high note；小节网格/共享线不坏；`~` 不进 ScoreSystem；p7/p8 notes 不回归 |
| T15 | skeleton 多行：不合并独立轨；piano/keys 各 staff 独立读取、仅归同一 track，不压成单行；`SystemRow` 带 track/staff/instrument；目标选择（TAB 上方最近 kept bass / 无 TAB 唯一 kept bass / `*`）；layout 对齐；旧单 staff+TAB 兼容 | T11, T14 | `include/aiaomr/skeleton/api.hpp`, `src/skeleton/api/**`, `src/skeleton/tests/**` | p7/p8 目标可读；p7/p12 回归；目标不被首行覆盖；未知/非 bass 目标按规则；旧 1+1 等价；piano/keys 两 staff 仍可区分 |
| T16 | measure 目标轨：per-row `StaffSymbols`，bass+TAB 主链，多 staff 不合并；目标 bass 八度 −12；per-row clef/key/instrument 透传 | T15 | `include/aiaomr/measure/api.hpp`, `src/measure/**`（除 `staff/marks`）, `src/measure/tests/**` | p7 88 notes、p8 89 notes；staff truth 不回归；目标八度不变；不因首行/他轨覆盖 |
| T18A | canonical track/staff/pitch 模型：Track/TrackHeader/Staff/Pitch/Note；共享结构；写谱 pitch/key、`transpose_semitones`；目标轨；缺席小节语义；track 容器 JSON schema/校验/from_json | T16 | `include/aiaomr/assemble/api.hpp`, `src/assemble/layout/**`（模型/validate/score_meta）, `src/assemble/evidence/**`, `src/assemble/tests/**`, `schemas/**` | 容器/写谱+实音分离/移调/缺席/roundtrip 单测；schema 升版；旧单轨读写路径处理方案明确；target-only 可表达 |
| T18B | assemble per-track：目标及其它轨装配、header/track metadata、目标输出、旧单轨行为；与 T19 对接 | T18A, T16 | `include/aiaomr/assemble/api.hpp`, `src/assemble/layout/**`, `src/assemble/tests/**` | 目标 GP5 数据不变；per-track装配可导出；旧单轨路径不回归；不依赖 T17 |
| T17 | measure 其它轨：staff-only 无 TAB 的节奏/时值/tie/rest 路径，per-row；写谱音高+移调；treble/bass only；目标主链不受影响 | T16, T18A, T20, T21 | `src/measure/staff/**`（不改 `staff/marks/**`）, `src/measure/tests/**` | 非目标 staff 有完整事件；guitar −12/其它移调正确；不合并；无 TAB 路径；与 T22 并行只新增测试 |
| T19 | writers 目标轨：单轨 GP5、目标 header/track、旧字节 golden、writer 接口兼容 | T18B | `include/aiaomr/writers/api.hpp`, `src/writers/**`, `src/writers/tests/**` | golden 不变；target-only 仍可写；多轨容器不在本任务 |
| T19D | GP5 多轨 + 非吉他投影：trackCount N、逐轨区段/channel/program/name、notation-only、虚拟弦/品映射、全局实调 key、音域/fidelity/不支持边界；T05 能力矩阵落地 | T05, T18A, T19 | `include/aiaomr/writers/api.hpp`, `src/writers/gp5/**`, `src/writers/tests/**` | 多轨 golden + PyGuitarPro 往返；非吉他轨可写；超界/不支持 fail loud/lossy；单轨 golden 不回归；双谱表按 T05 结论 |
| T19B | 写轨选择与集成：`--write-tracks` 产物接线、all/ids、多轨 GP5 验收、target-only 默认不变、manifest；其它 kept 轨完整结果 | T11, T17, T19D, T23 | `src/cli/pipeline/**`, `src/cli/tests/**`, `docs/reports/**` | target-only 不变；all/显式轨写一份多轨 GP5；无静默漏轨；无对 JSON dump 依赖；roundtrip/CLI 集成 |
| T20 | 谱号：高谱号带、g/f 2×2 模板、`kTreble`、谱号变化；bass 圆点保留；忽略印刷 8vb；跨层 Clef switch/JSON/staff_pitch/review 同步 | T01, T02, T15, T18B | `include/aiaomr/skeleton/api.hpp`, `src/skeleton/meta/**`, `src/skeleton/api/**`, `src/skeleton/tests/**`, `src/assemble/layout/staff_pitch.*`, `src/assemble/evidence/dump.cpp`, `src/cli/review/**`, 对应测试 | plan_b treble；p7/p12 treble/bass；低音不回归；模糊 unknown；不新增 8vb；JSON/显示 switch 编译与测试 |
| T21 | 调号：♯/♭/♮ 模板分类、小号、♮/换调、unknown 非 0、stroke fallback；写谱调号；初始门 | T20, T01, T02 | `src/skeleton/meta/**`, `src/skeleton/tests/**` | 调号计数/♮/changes/unknown；单测；与 T20 串行；C4 后 |
| T22 | 临时记号：BLSME 5 原型 bank、proposal/verify、♭ vs 八分休止复判、阈值；删旧真实裁片模板/旧分支 | T01, T02 | `src/measure/staff/marks/**`, `src/measure/tests/**` | staff truth 不回归；旧真实裁片删净；新模板可读；原 A/B 仅行为回归；C4 后 |
| T23 | 逐行/逐轨 meta：per-staff clef/key/time（shared time）、per-track 有效 meta；目标轨 meta；JSON/assemble 投影 | T15, T18A, T20, T21 | `include/aiaomr/skeleton/api.hpp`, `src/skeleton/meta/**`, `src/skeleton/api/finalize.cpp`, `src/skeleton/api/json.cpp`, `src/skeleton/tests/**`, `include/aiaomr/assemble/api.hpp`, `src/assemble/evidence/**`, `src/assemble/tests/**` | 多轨/多 staff 各自 clef/key；目标不被首行覆盖；time shared；GP5 全局 key 边界明确；JSON |
| T24 | C4/px/证据：新阈值 measured/derivation（BLSME/合成集）、registry/freeze、owner/selection、报告；无真实裁片 | T20, T21, T22, T23 | `tools/calibration_registry.py`, `tools/calibration_evidence.py`, `docs/reports/**`, 对应阈值注释 | `--build`→`--strict-evidence`→`--freeze` 通过；px 不增；合成证据范围/未验证项；旧真实裁片不保留 |
| T30 | 评估 expected/truth：per track/staff、全 key/clef changes 校验、key unknown/major 边界、manifest row_specs、GP5 实调口径、单测 | T03, T10, T18A | `python/aiaomr_assess/core/**`, `python/aiaomr_assess/truth/**`, `python/aiaomr_assess/cli/cli_run.py`, `python/aiaomr_assess/tests/**` | expected 自洽；全 changes 检查；track/staff 对齐；旧单轨 truth 兼容；其它轨 truth 缺口显式 |
| T31 | 全量集成回归/门禁/报告/文档：M1/M2/M3 门、验收、未验证项、净行数；缺陷回路由对应 T# | T19B, T24, T30, T04 | `docs/reports/**`, `docs/architecture/**`, `docs/spec/**`（必要时） | 见 4.4；不改产品代码；报告含 GP5/模板证据/truth 缺口 |

### 4.3 写作用域互斥与并发

- `include/aiaomr/skeleton/api.hpp`：**T15 → T20 → T23** 串行；`src/skeleton/meta/**`：**T20 → T21 → T23** 串行；`src/skeleton/api/json.cpp`：**T20 → T23** 串行。
- `include/aiaomr/purify/api.hpp`/`src/purify/api.cpp`：**T12 → T13 → T14** 串行；`src/purify/system/**` T12→T13。
- `include/aiaomr/measure/api.hpp` 归 T16；T17 只改 `src/measure/staff/**` 且不碰 `staff/marks/**`；T22 只改 `staff/marks/**`；`src/measure/tests/**` 同目录只新增各自测试文件，不改对方文件。
- `include/aiaomr/assemble/api.hpp`：**T18A → T18B → T23** 串行；`src/assemble/evidence/**`：**T18A → T20 → T23** 串行；`src/assemble/layout/staff_pitch.*` 归 T20（不得与 T18B 并行写）。
- `src/writers/**`：**T19 → T19D** 串行；`src/cli/pipeline/pipeline_stages.cpp`：**T11 → T19B** 串行；`src/cli/review/**` 归 T20。
- `src/common` 块：T01 `glyph_templates/`、T02 `glyph_match/`、T10 `row_spec.hpp`/`instrument.hpp`；T18A 的 Pitch 若置 common 由 T18A 负责；不并发改 `common/api.hpp`（由 T10/T18A 串行）。
- T05/T14E/T04 只写 `build/tmp/**`、`docs/reports/**`，不碰产品源；T24 独占 `tools/calibration_registry.py`/`calibration_evidence.py`；各任务只写自己的短报告，最终 T31 合并。
- 可并行起点：**T00、T01、T04**；T00 后 T03/T05/T10；T01/T02 后 T22；T10 后 T11/T12；T04/T12 后 T14E；T18A 后 T18B/T19D（T19D 等 T05/T19）；T19B 等 T17/T19D/T23。

### 4.4 团队模式与完成门禁

- 确认开工后，每个 T# 建一个未认领 team task：`blocked_by`=本表依赖，`write_scopes`=本表作用域；一个任务一个 owner；完成前自查，完成后由 lead/verify 验收；不得顺手改作用域外文件或并任务。
- 每任务：改行为必须有对应单测/回归；`git diff --check`；阈值变更须 measured/derivation + owner + selection；px 不新增；报告写清未验证项；不删除已 calibrated 规则。
- T05/T14E 是实验：产出能力矩阵/选型与 go/no-go，不改产品源；未通过先回评审，不得直接写 T19D/T14 产品代码。
- T31 最终门禁：全部 C++ 测试、pytest、health 7/7、`check_layers`（默认+strict）、`check_format`、`check_config_defaults`、`check_spec_counts`、`check_px_thresholds --strict`、`check_calibration_registry --strict-evidence`、`git diff --check`。M1/M2 结束也各跑一次全量回归，不等 T31。
- 验收样本：既有 P/V/S 与 staff truth（符头/符干/横梁/附点/临时记号）不回归；p7/p8 目标 notes 对齐 bass-only 裁片（88/89 notes, failures=0）；p7/p12 treble/bass 有效；key/key_changes 子项；Hello 只验行声明/切割（Bass crop 不含 Gtr.1 hollow），不要求本期完整转写；M2 其它轨验写轨选择、多轨 GP5 往返/覆盖，真实准确率待 truth。
- 模板/阈值门禁：不出现真实裁片进入模板/阈值证据；旧真实裁片模板已删除；C4 evidence 覆盖合成集范围与真实页未 measured 项。
- **未确认前不开工、不建 team task、不改产品代码。**

## 5. 风险 / 未决

- **GP5-only 格式边界**：T05 未做前，不能承诺多轨非吉他、双谱表、所有移调记谱/回放同时满足。若要求 GP5 显示原印刷移调谱且回放正确，可能需后置 MusicXML 或改范围。非吉他虚拟弦/品映射的准确性和可读性需实测。
- **钢琴/keys 两 staff**：GP5 一轨两 staff 若无可靠表示，默认“两行一轨”与写出一致性冲突；T05 后需在“拆两轨/本期不支持双谱表其它轨/其它”中选一项。多 voice 不在本期。**后续结论（T25）**：选择一轨双谱表承载（仅非 TAB 2-staff、上 treble+下 bass、GP5 voice1=staff0/voice2=staff1、clefTranspose 0/12）；真实客户端显示/归属仍未验证，见 §6。
- **T14 ownership**：ownership 可能优于边界，但共享小节线/跨谱表/相连墨迹是硬点；p3 一例不足，必须看 T14E 分层结果；不改而造成 crop 丢墨或网格破坏。无 TAB 的 system 分组（T12）是独立风险，T14E 不覆盖。
- **行声明歧义**：同行数/同 kind 不同 instrument、跨页不同结构时，CLI pattern 不能在没有绑定/识别的情况下区分；必须显式绑定或报歧义，不能悄悄取第一条，也不能回退 AI（违背单权威）。
- **旧单 staff+TAB 兼容**：目标要求 clef==bass 后，旧路径若谱号被判 unknown 可能从“可读”收紧为 `target_unknown`。建议：唯一 kept staff + TAB 且无其它候选时仍选目标并 warning；多候选必须 bass。此项待 T15 前评审拍板。
- **未知/移调 instrument**：`sax` 泛称不隐含移调；sax/trumpet 等必须正确子类型或显式 `transpose_semitones`。`unknown` 不默认 0；未知/其它谱号轨若 kept 应报错，不能带错八度写出。
- **评估/truth**：其它轨没有 truth 时，M2 只能证明结构和写出，不证明识别正确；P/V/S 与 staff truth 是回归集，不是泛化证明。`major` 无生产证据，`key_changes` courtesy/顺序、缺测/重复需在 T03/T30 明确。旧 truth 单轨与多轨 expected 兼容要验。
- **模板/证据**：9 模板闭集最差 .921、LOO 偏低；只做 BLSME 不覆盖未见字体；无真实裁片用于选型意味着真实页阈值性能未 measured，可能出现过拟合/欠拟合。C4 需要合成集范围和未验证项诚实记录；不能把真实页回归称作 measured 分布。
- 本书为出版曲集：只用本地 dev-only 样本，不入库/公开；论文/公开数据需授权；Hello 等整页只用于压力/回归。
- 旧 `clef_key_time_ok` 的 P/V 语义与 formal 降级不变；`gate_summary` 需同步。性能（多轨、行 ownership、模板重扫）在 T19D/T31 记录，尚无硬预算。

## 6. 执行状态与未验证清单（T31 收尾，2026-12-23）

> 本节记录实际落地状态；任务表 §4.2 的依赖/作用域是开工计划，实现中的少量 additive
> 接口调整以代码与 `docs/spec/**` 为准。T21/T23/T24 在本文写作时仍待完成，其状态见 lead
> 最终 CP4 报告；本节未把未验证项写成通过。

### 6.1 已完成并验证（lead 构建）

- **M1 目标轨主链**：T10 RowPlan/Instrument → T11 CLI `--rows`/`--write-tracks` 解析 →
  T12 N-staff band/无 TAB 分组 → T13 RowPlan 消费/绑定/歧义 → T14 行归属/切割/RowCrop/
  shared_barlines → T15 skeleton 目标/轨道/多行 → T16 measure 目标行 + 逐行
  `StaffRowSymbols` → T18A canonical track 模型 → T18B/C consumer 非目标轨内容 →
  T19/T19D 目标/多轨 GP5 → T19B CLI 写轨选择 + T17 rows 传入。
- **M2**：T17 `read_measure_rows` 其它 kept 轨读取完成；T19D 多轨/非吉他投影完成；
  T19B `--write-tracks target|all|ids` 已接线并 e2e 验证；T22 临时记号 BLSME 替换完成；
  T20 高音谱号检测/逐行读取/treble 音高/序列化完成（skeleton 36/482 等，报告
  `20261223_t20_treble.md`）；**T25 后续**：T20 结构修复（F 返回 bass 时仍复检高谱号带
  soft-NCC 并覆盖假 bass，无新阈值/constexpr；Hello 逐行 vocal/trumpet/alto/keys-top/
  piano-top=treble，trombone/keys-bottom/piano-bottom/bass=bass，**guitar treble-8 仍
  bass 已知 gap**）；T25 writers 支持 keys/piano 非 TAB 2-staff 双谱表写出（voice1=
  staff0/voice2=staff1，clefTranspose 0/12，单谱表字节不变；报告
  `20261223_t25_writer_twostaff.md`）。
- **M3**：T03 签名子项（`clef_ok/key_ok/time_ok` + changes 明细）、T30 expected/truth
  per-track/staff 迁移与全量签名校验完成（pytest 104，报告 `20261223_t30_expected_truth.md`）；
  T21 调号模板/♮/换调（报告 `20261223_t21_key.md`；lead 最终：night_dancer/tenshi
  `key_changes=[]`，go_go 守门回退后残留 27 条）、T23 逐轨/逐 staff 有效 meta/
  `meta.tracks`（报告 `20261223_t23_effective_meta.md`；assemble 65/1127）已由 lead
  验证；最终 skeleton 45/711、assemble 65/1127、truth 5/5；T24 registry/C4 重建后
  `check_calibration_registry --strict-evidence` PASS（详见 CP3/CP4 报告）。
- **e2e 证据**：Hello page-01（11 staff，无 TAB，显式 rows target row10）→ T14 shared
  barlines + T15 header-zone 过滤（丢弃 4/4 竖笔 513）→ 8 measures，无 `no_barlines`，
  target 0 noteheads；`--write-tracks "bass,trombone,keys"` → 3-track GP5 2129B，
  PyGuitarPro 读回 Bass/33、trombone/57、keys/4；`--write-tracks target` 与默认字节相同；
  未知 id `E_WRITE` exit2。p12（旋转页）T20 目标 20 measures、2-track GP5 2813B（key
  未知 16 留 T23/T21）；**T25 后 p12 仍 exit0 20 measures/2 tracks 2812B（非 truth）**。
  parade 2 staff 无 TAB 页 exit0（见 CP2 报告）。**T25 Hello `--write-tracks
  "keys,bass"`** exit0 → 2-track `hello.gp5` 1930B（sha `00f8d768…`），PyGuitarPro 读回
  keys clef 0/12/虚拟 7 弦/program4/notation-only（voice1 m1=2/m2=8 音、m3–8 空、voice2
  各小节休止）+ Bass TAB 4 弦 clef -12/12/program33 全休止；**仅部分可读**：m3–8 `%`
  一小节反复未展开为空、m1 whole-rest 读成 1920、4 处 duration_sum_mismatch/gap、6 处
  empty_measure lossy + 上下谱表 sum 1920≠3840 warning；结构写出 OK，不是 truth/准确率通过。
- **target-only GP5 最终基线**：T19D 当时 10/10 与 T19D 前逐字节相同仍成立；T21 key 修复后
  部分单元有意变化（night_dancer 6771→6767、slur_tie_slide_stress 5747→5783、da_shi
  12003→12021、tenshi 11263→11243、yuai 同尺寸 SHA 变化），最终基线改为
  `build/tmp/cp3_gp5/gp5_runs_summary.json`；不再以 `cp2_gp5_post_t19d` 为最终门。
- **测试/门禁**：C++ 8 套件 **354 cases / 16,459 assertions**（T25 后 lead 最终 skeleton
  46/717、writers 31/417；assemble 65/1,127、measure 97/12,121、cli 38/759 等）；
  truth **5/5**；pytest **104 passed**；
  `make_expected.py --check` 16/16；T24 registry 473 条（c4.4）/strict-evidence PASS/
  sample_refs 137（T25 +1）；health **7/7**；`check_layers --strict-submodules`、`check_format`、`check_config_defaults`、
  `check_spec_counts`（thresholds=120）、`check_px_thresholds --strict`、`git diff --check`
  均 PASS（详见 `docs/archive/reports/20261223_cp3_cp4_final.md`）。

### 6.2 明确未验证 / 缺口

- **p7/p8 整页来源未定位**：p7 88 / p8 89 notes 目标对齐、真实 2px 紧邻多 staff 页无法复现；
  p3 仅局部。不得把合成/局部结果当作其通过。
- **p12/parade 多 staff 归属/网格**：T14 ownership 的 C++ 真实页像素级 own_loss/foreign/
  runtime 未单独量（T14E 为 Python 参考标签，非 C++ 实测）；p12 brace-only 左界、真实
  multi-staff 多 system 页的 shared_barlines/header 过滤 e2e 仅部分可见（p12 旋转页
  e2e 已跑，parade 无 TAB 空占位）；`detect_structure_marks` 仍未消费 shared_barlines，
  多 staff 页的内部 barline marks/反复记号可能缺（未修）。
- **其它轨真实内容**：T17/T18B-Consumer/T19B 只验证合成多行读取/装配与 Hello 多轨写出的
  结构/可读性；无其它轨 truth，非目标轨真实识别准确率未验证。T19D 时多谱表 `E_WRITE`
  **T25 起已支持非 TAB 2-staff 双谱表**（上 treble+下 bass、`string_count=0`、voice1=
  staff0/voice2=staff1、clefTranspose 0/12；>2 staff/TAB 多谱表/谱号顺序不符仍 `E_WRITE`）；
  GP5 真实客户端大谱表渲染/归属、voice→staff 假设、钢琴跨 staff 真实读取未验证；
  Hello keys/bass 仅部分内容可读（反复 `%` 未展开、whole-rest 1920 残差等），不是准确率
  通过。GP5 无 per-track chromatic transpose，非目标轨按实音/实调写谱（已知取舍）。
- **treble/key**：T20 已加 treble 检测/读取/`staff_pitch`/dump/schema；T21 调号模板/♮/
  换调已实现（根因：符干被旧 header 链当第 3 枚 ♭；分类门与序列规则见
  `skeleton_spec.md` §3.2）；lead 最终验证 night_dancer/tenshi 额外 `key_changes` 清零，
  **go_go_maniac residual 27 条**（含 -5/-3/+3 假读与显示格索引偏移；首音临时号守门实测
  有害已回退，T21 报告 §7）；p12 system4 4♭深擦线只到 -1（非 truth 硬门）；无调号印刷保持
  unknown、不推断 C/Am。T23 per-track/staff 有效 clef/key 传播与 `meta.tracks` JSON 已
  实现并验证（legacy 合成/生效值/canonical dump/validate；canonical 首物理小节生效值 vs
  `meta.tracks` 首已知值的故意差异见 T23 报告 §5）；当前 expected 已迁移 per-track/staff，
  但 truth 只有 track 0，多轨 truth 对齐缺口显式。T24 registry/C4 重建后
  `check_calibration_registry --strict-evidence`、`check_config_defaults`（豁免 fields=224）、
  `check_spec_counts`（thresholds=120）均 PASS；T25 同期 T20 结构修复后 Hello 逐行
  treble/bass 如 §6.1，guitar treble-8 仍为 bass（已知 gap）；最终门禁见 CP3/CP4 报告。
- **rows/targets**：`rows[]` 行数/目标硬错误由单测覆盖；p7/p8 整页来源未定位使真实目标
  轨对齐未能验证；p12/Hello 仅 target 主链；评估 `clef_ok/key_ok` 多轨 truth 缺口未闭。
- **plan_b（guitar ready P）与 target=bass 决策（lead 2026-12-23 记录）**：T30 迁移后
  `plan_b` expected 的 track 为 `guitar`（treble 谱号 staff + TAB 的真实吉他谱），但
  T15 目标规则锁定 **target 必须 bass**（无 TAB 时唯一 bass / TAB 上方最近 kept staff
  必须 bass 或省略；`guitar`/keys/piano 等非 bass 目标报 `target_not_bass`/
  `target_unknown`）。因此当前 T15 产品链对 plan_b 会拒绝（target_unknown），不能把
  plan_b 当作 CP3 target-bass 通过样本；expected/truth 不改、不隐藏缺口。若后续要支持
  非 bass 目标的真实吉他谱，需单独立项评审“显式 `*` 允许非 bass 目标 / legacy guitar
  target 规则”，不在本轮暗改 T15 规则。其它 ready P 的 target 为 bass（除 plan_b）；
  dev-only synth 样本不作准确率证据。
- **性能**：多 staff ownership（整页 Otsu/CC/逐行 crop）、T17 额外行读取、T20 treble
  重扫、多轨 GP5 无 measured 预算/基准；仅记录墙钟事件，不作为硬门。
- **未提交状态**：本轮工作树改动未提交（HEAD `22c5bcc5` 为外部提交）；CP3/CP4 最终
  报告由 T31 产出，冻结/提交由 lead 执行。
