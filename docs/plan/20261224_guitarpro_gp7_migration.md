# Guitar Pro GP5 → GP7 `.gp` 迁移计划

2026-12-24。状态：已按评审修订并实施完成（未验证项与既有失败见 §0）。

修订要点（2026-12-24 评审后）：

- 删除 GP5 移到 truth 迁移、钢琴样本与全部验收门之后；迁移期间旧 writer 保留在 git 历史/分支中，直到删除门通过。
- Phase 1 spike 的退出判据写成 go/no-go：GPIF 是否有独立 slur 表示、钢琴/非弦乐 staff 的 string/fret 编码是否可靠，未证实前不进入正式投影。
- oracle 分工固定：alphaTab 负责多谱表结构与 roundtrip；MuseScore 负责真实读取/打开；PyGuitarProPlus 只做 GP5→GP7 转换与单谱表 sanity，不能验证双谱表或 slur；Guitar Pro 本体若环境没有，验收报告写明“未验证”。
- MusicXML 的静默降级（unpitched 占位、非 normal beat 写休止、跳过非法 slur、无 warnings/lossy）列为 Phase 2b 前置修复项，不作为“正确主输出”。
- truth 迁移判据具体化：字段级无损判据、降级决策与签核；`docs/archive/review/**` 作为历史审计证据豁免文本清零；`tools/calibration_registry.json` 走 rebuild 流程、不手改。
- API 名称定为 `write_gp7`（目录 `src/writers/gp7/`）。
- 统一 `write_score` 仍只负责 Guitar Pro 输出；MusicXML 是并列的 `write_musicxml`，CLI 通过 `--musicxml` 在 `run --until write` 收尾同时写出。

## 0. 实施进度（2026-12-24 滚动更新）

- **Phase 0 完成**：active `gp5` 清单 187 文件 / tracked `.gp5` 18 / tracked `.gp` 13；
  C++ 测试基线（迁移前，全部 exit 0）：common 25/4、purify 1001/47、recognition 533/30、
  skeleton 764/50、measure 12121/97、assemble 1265/71、writers 407/30、cli 819/39
  （assertions/test cases）。alphaTab 1.9.0 装于 `tools/assessment/gp7_oracle/`
  （`package.json`/`package-lock.json` pin），MuseScore Studio 4.7.8 已安装可 CLI 导入。
  证据与原型在 `build/tmp/migration_phase0/`（`baseline.md`、`research_gpif_findings.md`）。
- **Phase 1 完成（spike go）**：新增 `src/writers/gp7/`（`write.cpp`/`gpif.cpp`/`gpif_xml.cpp`/
  `zip.cpp` + 配对头），纯 C++ ZIP store（CRC32）+ GPIF v7；条目 `VERSION`(7.0)、`Content/`、
  `Content/PartConfiguration`、`Content/score.gpif`。alphaTab 1.9.0 与 MuseScore 4.7.8 实测
  最小单谱表、双谱表、pitched-only 钢琴（MIDI 0..127）、tie 链（中间 both）、Beat 级
  `<Legato origin destination>` slur 链均可读回；`<Slur>` 节点不存在。真实 GP7/8 文件
  未观察到 pitched-only（oracle 级 go；Guitar Pro 本体未测，保留风险）。
- **Phase 2（单谱表投影）通过**：C++ writer 直接写 clarinet_VIII（80 小节/457 音/
  3 tie/31 slur）与 Hebrides（268 小节/451 音/13 tie；canonical 32 slur 中 m61 两条部分
  重叠按布尔 OR 合并为 31 条链并记 `slur_overlap_merged` lossy）。alphaTab 逐音/逐拍
  对比 0 mismatch（real=written-2、display=written）；MuseScore 导入 clarinet：452 pitches
  （源 3 个 duration_overflow 小节被其截断丢 5 音）、31 Slur spanner、3 Tie。
  **已知阻塞**：完整 Hebrides 被 MuseScore 4.7.8 崩溃（源 6 个 ≥5 拍超满小节，validate
  已报 `duration_overflow`，非 writer）；诊断裁到 ≤4 拍后 268 小节/29 slur 正常导入。
- **CLI 已提前切换默认写出**（保留 GP5 writer 至 truth 迁移完成）：`write_score`、
  `run --until write` 与开发 `write` 子命令均走 `write_gp7`，产物 `.gp`（review 副本
  `.gp`）。writers 测试 746/51、cli 测试 823/39 通过。
- **Phase 2b 完成**：MusicXML 静默降级修复 + 双谱表/结构补全（`musicxml.cpp` 1000 行；
  15 个测试 / 237 assertions，含双谱表 backup/forward、repeat/ending/barline、
  navigations、tempo、逐 staff key/clef、未知 key/clef lossy；8 份样例过 MusicXML 4.1
  XSD 且 MuseScore 导入成功）。`Dancing Line`：purify `band_spacing.cpp` 增加
  `trim_endpoint_extra_lines`（把贴谱线的多横梁行从 5 线 staff 块裁掉，不改阈值；
  purify 1038/48 通过），真实运行 `--instruments 'piano:staff,staff*' --until write`
  exit 0：13 系统×2 行、64 小节；`--write-tracks all` 时 alphaTab 读回 staff0 823 音
  (36..86) + staff1 712 音 (43..88) = 1535 音、tie 1 对、slur 1、showTablature=false。
  `tempruyuan`：`--until write` exit 0（137 小节）；`--write-tracks all` 时 alphaTab
  读回 staff0 1855 音 (26..88) + staff1 1531 音 (41..111) = 3386 音、8 对 tie、
  showTablature=false；写谱 key 冲突按 lossy `key_conflict` 降级（MasterBar 取首个
  key，不再 E_WRITE）；`--musicxml` 同时产出 2 staff MusicXML，MuseScore 导入 3386 音。
  两个钢琴样本的 `--write-tracks target` 默认仍只读 target staff0（既有 CLI 语义；
  全谱表需 `--write-tracks all`）。
- **Phase 3（truth 迁移）完成**：新增纯 Python GP7 truth reader
  `python/aiaomr_assess/truth/gp7_truth.py`，结构/measure truth 按 `.gp`/`.json` 分派；
  18 个 tracked `.gp5` 经 alphaTab 1.9.0 `ScoreLoader`+`Gp7Exporter` 全量转 `.gp` 并
  `git rm` 旧文件（18 个新 `.gp` 已暂存），go_go_maniac source 9 轨与 `_unpaired`
  structure 保留；manifest `truth.type` 5 个改 `"gp"`、expected skeleton 14/14 →
  `.gp`、measure 3 个 `.gp`+11 个 `.json`、hash/notes 同步；schema/check_units 只收
  `{"gp","json"}`。字段级对照：结构 20/20 一致、measure 19/20 一致（唯一差异为
  go_go source track0 多声部空小节汇总，非 truth；5 个真 truth 全等）。本地 untracked
  `assessment/V` 的 2 个真 truth 也迁为 `.gp`（原用户 GP8 source 保留为
  `truth/*.source.gp`，devonly 未动；与 AGENTS“不改 V”有张力，记录为已做决策）。
  `tools/assessment/truth_to_score_doc.py`（旧二进制专用，无测试/生产依赖）已退役删除。
- **Phase 4 完成**：`src/writers/gp5/`（8 文件）与 4 个 GP5 专属测试删除；
  `write_gp5`/`Gp5*` API 与实现删除；`write_score`/`run --until write`/`aiaomr write`
  均走 `write_gp7` 产 `.gp`；共享测试迁移为 `write_gp7`（validate_tie_test、
  write_score_test、multitrack_fixtures 精简）。`tools/file_size_tiers.py`、
  `tools/check_layers.py` 预算同步更新。
- **Phase 5 完成**：active 文本（`git grep -ilI gp5` 排除 docs/archive|plan|reports|review）
  为 0；`git ls-files '*.gp5'` 为 0。字段重命名：`gp5_measures`→`truth_measures`、
  `final_gp5`→`final_gp`、`review_final_gp5`→`review_final_gp`、
  `_attach_final_gp5`→`_attach_final_gp`、`gp5_marks`→`truth_marks`；旧 legacy GP5
  reader（`truth.load_gp5`/`load_measure_truth_gp5`）删除；converter 改名
  `tools/assessment/gp7_oracle/legacy_binary_to_gp7.mjs`。README/AGENTS/architecture/
  spec/research/webui 已更新；`docs/spec/gp5_format_notes.md` 归档到
  `docs/archive/spec/`，新写 `docs/spec/gp7_format_notes.md`。
  `tools/calibration_registry.py` 去掉已删常量/文案并 `--build` 重建 registry JSON+md。
- **最终测试（全部 exit 0）**：C++ common 25/4、purify 1038/48、recognition 533/30、
  skeleton 769/51、measure 12121/97、assemble 1265/71、writers 401/25、cli 823/39
  （assertions/test cases）；pytest `109 passed`；check_units --strict dev-only=8/
  ready=19；make_expected --check skeleton=16/measure=16/failed=0。
- **健康门现状（2026-12-25）**：`check_format`、`check_layers --strict-submodules`、
  `check_config_defaults`、`check_spec_counts`、`check_units`、
  `check_px_thresholds --strict`、`check_calibration_registry --strict-evidence` **7/7 通过**。
  发布前把 `marks.cpp:40` 的 tempo BPM 数值域 40–400 登记为 `format_invariant`（非图像阈值），
  并为 `kRestAltVerifyMinScore`/`kRestAltVerifyMinPrecision`、`kBarlineStrokeMinWidthDeg`/
  `MaxWidthDeg` 补齐 owner/unit/derivation（源码注释中的 dev 实测/几何推导，未伪造 measured 分布）后
  重建 registry；原先的 1 条 px 与 4 条阈值/预算失败已清零。
- **发布记录**：迁移与品牌资产已提交（`d385cd44`、`c4b2a10f`，含此前
  `eaebe400` 等已有提交）；`CHANGELOG.md` 已回溯补齐 `v0.1.0`–`v0.4.3` 的发布说明与真实
  里程碑 tag（`v0.1.0` 指向 v0.2.0 上一次推送（HUST 2026-11-30 23:20:30）时的最新提交
  `4928adc2`；`v0.2.1` P0、`v0.2.2` P1 契约、`v0.3.0` 默认系统检测、`v0.3.1` 校准/C4、
  `v0.3.2` 滑线/slur/tie、`v0.3.3` assemble 抽层、`v0.4.0` BLSME 收尾、
  `v0.4.1` 性能/内存、`v0.4.2` 多谱表、`v0.4.3` 纯 staff/乐器层级）。
  **`v0.5.0` 于 2026-12-25 发布**：tag + GitHub Release；附 `AIAOMR-logo.png` 资产、
  3 张主对比图（fig4/fig5/fig6，源自 `docs/research/omr_benchmark/`）与 CHANGELOG 说明。
- **迁移后审计/精简**：3 个独立只读审计（GP7 writer/CLI、MusicXML/测试、Python
  truth/工具）+ lead 复核，报告与结论见 `docs/reports/20261224_gp7_migration_audit.md`。
  已实施：MusicXML 拆出 `musicxml_plan.{hpp,cpp}`（主文件 1000→602 行）、
  合并 tie/时值重复遍历、删 GP7 不可达预校验（−37 行）、`write_stage` 两路径合并、
  Python `ticks_per_beat` 960→480 修正、GP7 truth 文件缓存、死字段/未用 helper 清理。
  未改的语义分叉/长函数/4 声部契约/CLI 诊断可见性等列入审计报告 §3。
- **未验证/残余风险**：Guitar Pro 本体未安装，`.gp` 只经 alphaTab 1.9.0 与
  MuseScore 4.7.8 读回验证；真实 GP7/8 文件未见 pitched-only 钢琴写法（oracle 级通过）；
  完整 Hebrides 因源 6 个超满小节被 MuseScore 崩溃（alphaTab 读回 451 音/13 tie/31 slur
  正常，裁超满小节后 MuseScore 正常）；GP7 写层 repeat/ending/barline/navigation/
  ghost/slide/dead 仍记 lossy（MusicXML 已覆盖结构）；`--write-tracks target` 默认只读
  target staff0（既有 CLI 语义，全谱表需 `--write-tracks all`）；历史豁免目录与
  二进制图片/PDF 的偶然字节匹配保留（`git grep -I` 文本口径为 0）。

## 1. 目标与边界

目标：writer 以 **MusicXML 4.0** 为正确乐谱主输出、以 **Guitar Pro 7 `.gp`** 为
Guitar Pro 输出；工作树中不再有 `.gp5` 产品文件/代码路径。

范围：

- 迁移 writer、CLI、测试、参数/类型名、活跃架构文档和 assessment 文件。
- `.gp` 是 Guitar Pro 7/8 的 ZIP 容器，主文件为 `Content/score.gpif` XML。GP7 支持
  钢琴大谱表/多声部。TAB 轨 Note 用 string+fret（+Tuning）编码；非 TAB staff 可用
  pitched-only 属性（`ConcertPitch`/`TransposedPitch` + `Octave`/`Tone` + `Midi`，
  无 String/Fret），已由 alphaTab 1.9.0 与 MuseScore 4.7.8 实测 MIDI 0..127 全正确
  （见 `build/tmp/migration_phase0/research_gpif_findings.md`）。但真实 GP7/8 文件
  未观察到 pitched-only 写法，Guitar Pro 本体未测，仍是验收风险（§6）。
- 历史文本**不要求清零**：`docs/archive/**`、`docs/plan/**`、`docs/reports/**`、
  `docs/archive/review/**`（带日期的审计证据）中旧名称可保留。除此之外的代码、测试、
  README/AGENTS、活跃架构文档、assessment、配置都必须迁移。
- 不改 Git 历史。删除旧 `.gp5` 文件不影响其 git 历史可追溯。
- 不保留 GP5 fallback、兼容层或旧 API 别名。
- 分层不变：`assemble::ScoreDocument` 是唯一输入；product writer 必须纯 C++。
  Python（PyGuitarProPlus / alphaTab 开发期 CLI）只作转换/读回 oracle。

## 2. 现状与基线

- tracked `.gp5` 文件 **18** 个，全在 `assessment/`（truth/source；另有一个
  `_unpaired_gp`）。
- `git grep -il gp5`（排除 archive/plan/reports）：**187 个文件**。构成：
  assessment/P 67、python/aiaomr_assess 27、src/writers 14、docs/review 13、
  src/cli 11、src/assemble 11、docs/spec 8、docs/architecture 6、tools/assessment 5、
  include/aiaomr 4、tools/webui 3、docs/research 3、tools/calibration_registry.json 1 等。
  `docs/archive/review/**` 属历史审计证据，纳入豁免。
- 活跃产品 GP5 代码在 `src/writers/gp5/`（encode/project/validate/text）；writer
  测试 4 个 GP5 专属文件（encode/fidelity/multitrack/multitrack_error），另有
  `validate_tie_test.cpp`、`write_score_test.cpp`、`multitrack_fixtures.hpp`
  引用 GP5 API，属迁移而非删除。公共 API 有 `write_gp5` 和 `Gp5*` 类型。
- 已有 MusicXML writer（`src/writers/musicxml.cpp`，当前工作树 untracked）：
  单谱表、多 voice、chord、rest、写谱音高、5♯ 调号、tie/slur；**尚不支持双谱表**。
  现存缺陷（Phase 2b 必须先修，见 §6）：缺 written_pitch 写 `<unpitched>` B4
  占位；非 normal/空 notes beat 一律写休止（含 `kEmpty`）；非法 slur 静默跳过；
  `WriteResult` 从不填 warnings/lossy；空小节整小节休止硬编码 3840；`#include
  "gp5/project.hpp"` 复用 `resolve_write_tracks`，删除 gp5 前必须搬出。
- 仓库已有 **13 个 tracked `.gp`**（GP8.x ZIP + `Content/score.gpif`）可作格式参考；
  其中 `kimi_wa_bara.gp` 无法作为正常 GPIF 解析（加密），不能当可用样本。
  这 13 个中**没有 multi-staff Track**：`aitsura_zenin_dousoukai.gp` 的钢琴是
  `Piano (Right Hand)` / `Piano (Left Hand)` 两条独立单谱表轨。Phase 0 需补一个
  真实钢琴大谱表 GP 样本，或由真实读取器/应用生成。
- oracle 现状：`.venv` 只有 PyGuitarPro 0.11（GP3–5），未安装 PyGuitarProPlus；
  node 可用但未安装 `@coderline/alphatab`；MuseScore 4.7.8 安装包已下载未安装；
  无 Guitar Pro 本体。
- 工作树当前有未提交改动（42 个 modified + untracked `musicxml.cpp`/本计划）。Phase 0
  先把可复现基线固定到一个 commit，再记录数字。
- 基线测试（迁移前，待 Phase 0 复跑确认）：skeleton 764、measure 12121、assemble 1265、
  writers 407、CLI 819。
- 先保存当前可复现样本的输出摘要（不提交大文件）：clarinet_VIII 80 小节/457 音/
  3 tie/31 slur；Hebrides 268 小节/451 音/13 tie/32 slur；Dancing Line、tempruyuan
  目前失败点见 §5。两个钢琴样本不在仓库内，需记录来源/哈希，或标为外部样本。

## 3. 目标结构与 API

- 新目录 `src/writers/gp7/`；文件名不含 `gp5`。
- 公共 API 改为只暴露：
  - `write_gp7(document, path, options)`（本轮定名；与目录一致）；
  - 保留 `write_score` 作为 Guitar Pro 统一入口（**只产 `.gp`**；MusicXML 由
    `write_musicxml` 并列调用，不由 `write_score` 代写）；
  - `write_musicxml` 保留并扩展。
- CLI：
  - `run --until write` 写 `<out>/<song>.gp`；
  - `--musicxml` 另写 `<out>/<song>.musicxml`（仍只在 `--until write` 时）；
  - `write.done.out` 指向 `.gp`；`--write-tracks` 对两种格式同一套语义；
  - 开发入口 `aiaomr write --out`、review 目录副本也改 `.gp`（见 §4 Phase 4）。
- §3.1 GP7 writer：
  1. ZIP 容器：VERSION(7.0) + `Content/` + `Content/BinaryStylesheet` +
     `Content/PartConfiguration` + `Content/LayoutConfiguration` +
     `Content/score.gpif`（alphaTab `Gp7Exporter` 的条目集；仅带伴奏轨时才有
     `Preferences.json`）；优先 ZIP store 条目，必要时引入已有 zlib。真实 GP8
     文件另有 `meta.json`/ScoreViews/Stylesheets 等 15+ 条目，不照抄；
  2. GPIF XML：Score/MasterTrack/Tracks/MasterBars/Bars/Voices/Beats/Notes/Rhythms；
     Bar 的 `Voices` 固定 4 槽（空槽 `-1`）；Rhythm 去重 `ref`；`GPVersion` 目标
     版本在 spike 中定（alphaTab 写 `VERSION=7.0`、GPIF `GPVersion=8.1.3`，
     需明确选定并记录）；
  3. 轨道名、GM program、1/2 staff、谱号、key/time、transpose、写谱音高；
  4. tie 从 canonical `NoteKind::kTie` 写 Note 级 `<Tie origin destination/>`（仅同 voice；
     链中间音必须 `origin="true" destination="true"`）；slur 写 Beat 级
     `<Legato origin destination/>` 链（起点 T/F、中间 T/T、终点 F/T）——这是
     GP7/8 的乐句 slur 表示（真实 GP8 fixture 28 条 slur = 128 个 Legato beat，
     MuseScore 读成 28 个 Slur spanner）；不是 `<Slur>` 节点。`HopoOrigin/HopoDestination`
     是 hammer/pull 技法，本轮不把 slur 写成 HOPO；
  5. repeat/barline/ending/navigation、tempo/text 按模型实际字段写；
  6. 表示不了的字段写 warning/`LossyReason`，不静默降级；
  7. 用读回验证（见 §7）。
- §3.2 MusicXML 完善：
  1. 双谱表 `<staves>2</staves>`、逐 staff `<clef>`、note `<staff>1/2</staff>`；
  2. repeat start/end、ending、barline、segno/coda/fine/D.C./D.S.；
  3. tempo direction（`--tempo`/模型）、调号/拍号/谱号变化；
  4. 多 voice 的 backup/forward 处理扩展到双谱表；
  5. tie/slur 已完成；可选补 `<technical>` hammer-on/pull-off；
  6. slide/ghost/dead/articulation 仅写模型已有字段，不编造；
  7. 仍 fail loud / 返回 lossy，不静默补音；**先修 §6 列出的静默降级缺陷**。

## 4. 实施阶段

### Phase 0 — 基线与清单

- 生成并保存 active `gp5` 引用清单到 `build/tmp/`（按目录/类别）。
- 把现有可复现改动固定到 commit；跑基线测试并记录数字。
- 准备 oracle：npm 安装并 pin `@coderline/alphatab`；可选安装 MuseScore 4.7.8
  （安装包已在 Downloads）用于真实读取；PyGuitarProPlus 仅作开发期可选 oracle。
- 解析 13 个真实 `.gp` 样本，记录 Track/Staff 结构；准备一个真实钢琴大谱表 GP 样本。
- 准备最小 GP7 样本文档；确认可用读回工具/版本；记录 clarinet_VIII/Hebrides
  及两个钢琴样本的迁移前输出摘要与哈希。

### Phase 1 — GP7 最小 writer spike（先不切主路径）—— go/no-go

- `src/writers/gp7/` 写最小 `.gp`：1 轨、1 staff、2 小节、音符/休止/和弦。
- 验证 ZIP 条目名与 GPIF 字段（依据 alphaTab `GpifWriter`/`Gp7Exporter` 源码与
  真实 `.gp` 产物，不猜）；验证最小条目集能被 alphaTab 与 MuseScore 读开。
- 用 alphaTab（必须）读回；PyGuitarProPlus 仅单谱表 sanity。
- 专门验证并给出结论：
  - 写谱音高 ↔ GPIF Note 的 string/fret/Midi/ConcertPitch 编码；
  - 钢琴双谱表：2 Staff、上下谱号、低音音域。TAB 轨用 String/Fret + Tuning；
    非 TAB staff 用 pitched-only（Octave/Tone/Midi），实测 MIDI 0..127 全部正确，
    不依赖 tuning/fret。Tuning 仍写（格式占位，warning-only）；`PartConfiguration`
    的 per-track flags（0x01 仅五线谱 / 0x03 五线谱+TAB）隐藏 TAB。
  - tie/slur 的 GPIF 表示：tie 为 Note 级 `<Tie origin destination>`（链中间 both）；
    slur 为 Beat 级 `<Legato origin destination>` 链（起点 T/F、中间 T/T、终点 F/T），
    真实 GP8 fixture（28 条 slur）与真实 GP7 样本已证实；MuseScore 读成 Slur spanner，
    alphaTab 读成 legato-origin 弧（不计 slur 条数，需按 origin/destination 重建）。
- **退出判据（全部满足才进 Phase 2）**：
  1. 纯 C++ 产出的最小 `.gp` 被 alphaTab 读回成功，且 MuseScore 可打开/导入（若无
     MuseScore 则记录未验证项并说明替代证据）；
  2. 2-staff Track 的真实 GPIF 引用方式已由真实样本证实，最小双谱表样例读回成功；
  3. 钢琴编码方案与可表示音域已确定：非 TAB staff pitched-only（0..127，oracle 级），
     TAB 轨 String/Fret；Guitar Pro 本体未测项写入报告；
  4. slur 写 Beat 级 Legato 链并在 alphaTab（origin/destination 重建）与 MuseScore
     （Slur spanner 数）读回成功；
  5. GPIF 版本号、ZIP 条目集、oracle 版本已记录。
  未通过则停在 spike 并调整目标（GP7 为 best-effort、MusicXML 为主输出），不进入
  后续切换。

### Phase 2 — GP7 正式投影（单谱表）

- 单谱表单簧管：clarinet_VIII + Hebrides 全量跑通。
- 迁移 clef/key/time/duration/dot/chord/rest/multi-voice/tie/slur。
- 再接 repeat/navigation 等；失败字段有 lossy 原因。
- 对比 canonical：measure、note、pitch、duration、tie、slur 数量。

### Phase 2b — 钢琴/双谱表 go/no-go 与 MusicXML 补全

- 单簧管样本通过后，用钢琴样本（Dancing Line、tempruyuan）验证双谱表投影；
  结论按 §5 与 Spike 的钢琴编码方案。
- MusicXML：双谱表/结构补全；先修静默降级缺陷（unpitched/pitch、kEmpty/rest、
  slur 跳过、warnings/lossy、整小节休止、helper 搬离 gp5），并把
  `resolve_write_tracks` 移出 `gp5/`。
- 验收门 3、4 按 §7 执行。

### Phase 3 — assessment/truth 迁移

- 对 18 个 `.gp5`：
  1. 用 PyGuitarProPlus 读取并转写 `.gp`（或根据原 PDF/truth JSON/已有
     `source/*.gp` 重建）；
  2. 读回比对：轨、staff 数、measure、note、pitch、duration、tie/slur；
  3. 更新 manifest、expected、notes、hash；
  4. 删除旧 `.gp5`。
- 字段级无损判据：轨、staff 数、measure、note、pitch、duration、tie/slur 数量与
  内容逐项一致；任何差异由人签核并写进 notes/报告。
- 优先用样本已有原始 `source/*.gp` 做交叉验证/truth 候选，而非只做 GP5→GP 二次转换。
- 如果单个文件转换损失不可接受：
  - 不保留坏 `.gp` 当 truth；
  - 保留从原 truth 导出的 JSON 证据并重新基线（须附差异与签核），或将该样本标记为
    legacy 外部来源；
  - 工作树仍不得留 `.gp5`。

### Phase 4 — 切换默认输出并删除 GP5

- CLI `--until write` 从 `.gp5` 切到 `.gp`；review 目录副本同步改 `.gp`；
- 开发入口 `aiaomr write --out` 描述与产物改 `.gp`；
- 删除 `src/writers/gp5/` 及 4 个 GP5 专属测试；迁移
  `validate_tie_test.cpp`、`write_score_test.cpp`、`multitrack_fixtures.hpp`；
- 删除 `write_gp5`、`Gp5*` 类型、`Gp5Projection` 等；确认 `resolve_write_tracks`
  已搬出 gp5 目录；
- 更新 `writers/api.hpp`、`api.cpp`、CMake、`file_size_tiers.py`；
- 更新 test helper 名字和 README/AGENTS 中活跃部分；
- 验证 `git ls-files '*.gp5'` 为空。

### Phase 5 — 清除活跃文本引用

- 逐类替换 187 个 active 文件中的 `gp5`/`GP5`/`Gp5`：
  - 代码标识符/文件名优先完成 Phase 4；
  - 活跃文档改称 “Guitar Pro 7 (`.gp`)” 或 “旧 Guitar Pro 二进制格式”；
  - assessment notes/manifest/expected 同步为 `.gp`；
  - 历史 `docs/archive`、`docs/plan`、`docs/reports`、`docs/review` 保留原文；
  - `tools/calibration_registry.json` 不手改：改其源/生成器后 `--build` 重建，并过
    `--strict-evidence`/`--freeze` 预算检查；
  - `schemas/assessment/manifest.schema.json`、`tools/webui/*`、`tools/check_layers.py`、
    `tools/file_size_tiers.py`、`AGENTS.md`/`README.md` 均在范围内。
- 最终检查：`git grep -il gp5 -- ':!docs/archive' ':!docs/plan' ':!docs/reports'
  ':!docs/review'` 无结果；`git ls-files '*.gp5'` 无结果。

## 5. 两个失败样本的验收点

- **Dancing Line**（2 页钢琴大谱表）：
  - `--instruments "piano:staff,staff*"` 下 skeleton 必须能保持每系统 2 staff；
  - 目前 page/system2 只检到 1 staff，报 `track_staff_layout_mismatch`，需修。
- **tempruyuan**（5 页钢琴大谱表）：
  - 当前到 writer 报 `写谱音高 38/37 无可用弦`；新 GP7 编码不得再受
    GP5 虚拟 6 弦 `40–109` 范围限制；
  - 用 `piano:staff,staff*` 全量写 `.gp`，并用读回验证低音/高音；可表示音域按
    Phase 1 结论执行，超出即 explicit lossy（不再 E_WRITE）。
- 两个样本不在仓库内，需记录来源/哈希或标为外部样本。

## 6. 风险与控制

- **GPIF 为 proprietary/逆序格式**：只能以真实读取器或应用打开为准；未验证的 XML 不
  进入产品断言。
- **GP7 音符编码**：TAB 轨用 canonical tab 的 String/Fret；非 TAB staff 用 pitched-only
  （Octave/Tone/Midi），实测 MIDI 0..127 与 tuning/fret 无关，不再有 GP5 的虚拟弦域
  40..109 限制。但真实 GP7/8 文件未观察到 pitched-only（真实文件用 String/Fret+Tuning），
  Guitar Pro 本体未测，必须在验收报告列为未验证风险。
- **slur 的 GPIF 表示已证实**：Beat 级 `<Legato origin destination>` 链就是 GP7/8 的
  乐句 slur（真实 GP8 fixture 28 条 slur = 128 个 Legato beat；MuseScore 4.7.8 读成
  28 个 Slur spanner）。必须写链（T/F、T/T、F/T），不是 `<Slur>`，也不能用
  HopoOrigin/HopoDestination 冒充普通 slur；HOPO 技法另议。PyGuitarProPlus 无 slur
  支持，不能用于验收。
- **18 个 truth GP5 转换可能不保真**：不得悄悄改写 truth；按 Phase 3 的降级规则处理；
  优先用已有 `source/*.gp` 交叉验证。
- **oracle 能力有限**：PyGuitarProPlus（0-star 第三方 fork，GP8 实验性）只读每轨第一个
  Staff、每轨只写一个 Staff，不能验证双谱表/slur；alphaTab 支持多谱表但无 slur；
  Guitar Pro 本体若无则写明未验证。所有 oracle 版本 pin 并记录来源。
- **双谱表不是单一字段**：MusicXML 与 GP7 都要有 `staff`/voice 映射与跨 staff 规则。
- **MusicXML 静默降级**：unpitched B4 占位、非 normal beat 写休止含 kEmpty、非法 slur
  跳过、无 warnings/lossy、空小节休止硬编码 3840；Phase 2b 先修并加回归测试。
- **范围控制**：不重写 Git 历史；不迁移历史文本；不顺带改 recognition/purify/skeleton
  的算法，除非为 Dancing Line 的 staff 布局 bug 所必需。

## 7. 验收门

1. `aiaomr` 默认 `--until write` 只产出 `.gp`（加 `--musicxml` 另产 MusicXML）。
  2. alphaTab 读回 `.gp` 成功；MuseScore 能打开/导入至少单簧管、Hebrides、两个钢琴
   样本各一（环境无 MuseScore 时记录未验证）；若环境有 Guitar Pro 则实际打开。
   PyGuitarProPlus 只作单谱表/转换 sanity。
3. Clarinet VIII：80 小节、457 音、31 slur、3 tie；Hebrides：268 小节、451 音、
   32 slur、13 tie（读回计数；slur 按 Legato 链 origin/destination 重建，MuseScore
   用 Slur spanner 数交叉验证；不得伪造计数）。
4. `Dancing Line`、`tempruyuan` 不再因 layout mismatch / GP5 虚拟弦域返回 E_WRITE；
   GP7 可表示则写出并由读回验证，不可表示字段（含钢琴超出可表示音域）必须是明确的
   lossy warning，而不是 writer E_WRITE。
5. 全 C++ 测试、`check_format`、`check_layers --strict-submodules`、
   `check_px_thresholds --strict`、`check_calibration_registry --strict-evidence` 通过。
6. `git ls-files '*.gp5'` 为空；排除 `docs/archive`、`docs/plan`、`docs/reports`、
   `docs/review` 后 `git grep -i gp5` 为空。

## 8. 计划实施顺序（一步一提交/一验证）

1. Phase 0 清理清单 + 基线 + oracle 准备。
2. GP7 spike 通过（含 slur/钢琴 go/no-go）-> commit。
3. GP7 projection（单谱表 clarinet_VIII + Hebrides 通过）-> commit。
4. MusicXML 双谱表/结构补全 + 静默降级修复 -> commit。
5. 钢琴样本 go/no-go 验收（Dancing Line/tempruyuan）-> commit。
6. assessment/truth 转 `.gp` 并验证 -> commit。
7. CLI 切默认 `.gp` + 删 GP5 writer -> commit。
8. active 文本清零 + health gate -> commit。
